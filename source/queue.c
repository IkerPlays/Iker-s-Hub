#include "queue.h"
#include "config.h"
#include "core/util.h"
#include "fsutil.h"
#include "i18n.h"
#include "install.h"
#include "net.h"
#include "ui.h"

#include <strings.h>
#include <sys/stat.h>

#include "cJSON.h"

#define MAX_JOBS 32
#define MAX_TRIES 6
#define QUEUE_PATH APP_DIR "/queue.json"

/* The main thread is the only one that adds and removes jobs; the download
   thread only changes the state of one. Both under the lock. */
static Job jobs[MAX_JOBS];
static int jobCount;
static uint32_t nextSerial = 1;
static uint32_t activeSerial, cancelSerial;
static LightLock lock;
static Thread worker;
static bool stopping;

static int by_serial(uint32_t serial)
{
    for (int i = 0; i < jobCount; i++)
        if (jobs[i].serial == serial) return i;
    return -1;
}

static void part_of(const Job *job, char *out, size_t size)
{
    snprintf(out, size, "%s.part", job->path);
}

/* ---- the list on the SD card ---- */

static void save(void)
{
    cJSON *list = cJSON_CreateArray();
    for (int i = 0; i < jobCount; i++) {
        const Job *job = &jobs[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", job->id);
        cJSON_AddStringToObject(o, "name", job->name);
        cJSON_AddStringToObject(o, "version", job->version);
        cJSON_AddStringToObject(o, "format", job->format);
        if (job->skip[0]) cJSON_AddStringToObject(o, "skip", job->skip);
        cJSON_AddStringToObject(o, "url", job->url);
        cJSON_AddStringToObject(o, "path", job->path);
        cJSON_AddNumberToObject(o, "size", (double)job->size);
        cJSON_AddItemToArray(list, o);
    }
    char *text = cJSON_Print(list);
    if (text) write_file_atomic(QUEUE_PATH, text);
    cJSON_free(text);
    cJSON_Delete(list);
}

static const char *json_text(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}

static void load(void)
{
    jobCount = 0;
    char *text = read_file_text(QUEUE_PATH, 128 * 1024);
    cJSON *list = text ? cJSON_Parse(text) : NULL;
    const cJSON *o;
    cJSON_ArrayForEach(o, list) {
        if (jobCount >= MAX_JOBS) break;
        Job *job = &jobs[jobCount];
        memset(job, 0, sizeof(*job));
        utf8_copy(job->id, sizeof(job->id), json_text(o, "id"));
        utf8_copy(job->name, sizeof(job->name), json_text(o, "name"));
        utf8_copy(job->version, sizeof(job->version), json_text(o, "version"));
        utf8_copy(job->format, sizeof(job->format), json_text(o, "format"));
        utf8_copy(job->skip, sizeof(job->skip), json_text(o, "skip"));
        utf8_copy(job->url, sizeof(job->url), json_text(o, "url"));
        utf8_copy(job->path, sizeof(job->path), json_text(o, "path"));
        const cJSON *size = cJSON_GetObjectItemCaseSensitive(o, "size");
        if (cJSON_IsNumber(size) && size->valuedouble > 0) job->size = (uint64_t)size->valuedouble;
        if (!job->id[0] || !url_is_http(job->url) || strncmp(job->path, "sdmc:/", 6)) continue;
        job->serial = nextSerial++;
        jobCount++;
    }
    cJSON_Delete(list);
    free(text);
}

/* ---- the download thread ---- */

static bool cancelled(void)
{
    return __atomic_load_n(&cancelSerial, __ATOMIC_SEQ_CST) == activeSerial ||
           __atomic_load_n(&stopping, __ATOMIC_SEQ_CST);
}

static void progress(uint64_t done, uint64_t total)
{
    LightLock_Lock(&lock);
    int i = by_serial(activeSerial);
    if (i >= 0) {
        jobs[i].done = done;
        jobs[i].total = total ? total : jobs[i].size;
    }
    LightLock_Unlock(&lock);
}

static bool take(Job *out)
{
    bool found = false;
    u64 now = osGetTime();
    LightLock_Lock(&lock);
    for (int i = 0; i < jobCount && !found; i++) {
        if (jobs[i].state != JOB_QUEUED || jobs[i].retryAt > now) continue;
        jobs[i].state = JOB_ACTIVE;
        activeSerial = jobs[i].serial;
        *out = jobs[i];
        found = true;
    }
    LightLock_Unlock(&lock);
    return found;
}

static void count_download(const char *id)
{
    char url[URL_LEN + 96];
    size_t n = strlen(g_config.server);
    while (n && g_config.server[n - 1] == '/') n--;
    snprintf(url, sizeof(url), "%.*s/api/downloaded?id=%s", (int)n, g_config.server, id);
    net_post_quiet(url);
}

static uint64_t size_of(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (uint64_t)st.st_size : 0;
}

static void download(const Job *job)
{
    char part[PATH_LEN], error[96] = "";
    part_of(job, part, sizeof(part));
    NetResult result;
    uint64_t before = size_of(part);
    bool connected = net_connected();
    /* a CIA needs room twice: the file and the installed title */
    uint64_t needed = job->size > before ? job->size - before : 0;
    if (!strcmp(job->format, "cia")) needed += job->size;
    if (!connected) {
        result = NET_RETRY;
        snprintf(error, sizeof(error), "%s", tr(STR_NO_WIFI));
    } else if (job->size && fs_free_space() < needed + 1024 * 1024) {
        result = NET_FAILED;
        snprintf(error, sizeof(error), "%s", tr(STR_NO_SPACE));
    } else {
        net_keep_awake(true);
        result = net_resume_quiet(job->url, part, job->size, cancelled, progress, error, sizeof(error));
        net_keep_awake(false);
    }
    bool advanced = size_of(part) > before;

    bool removed;
    LightLock_Lock(&lock);
    int i = by_serial(job->serial);
    removed = i < 0;
    if (!removed) {
        Job *live = &jobs[i];
        snprintf(live->error, sizeof(live->error), "%s", error);
        if (result == NET_OK) {
            live->state = JOB_DOWNLOADED;
        } else if (result == NET_FAILED) {
            live->state = JOB_FAILED;
        } else {
            live->state = JOB_QUEUED;
            live->retryAt = osGetTime() + 300;
            if (result == NET_RETRY) {
                /* being offline is not an attempt; getting further starts over */
                if (advanced) live->tries = 0;
                if (connected && ++live->tries >= MAX_TRIES) live->state = JOB_FAILED;
                live->retryAt = osGetTime() + 5000;
            }
        }
    }
    activeSerial = 0;
    LightLock_Unlock(&lock);
    if (removed) net_discard(part);
    else if (result == NET_OK) count_download(job->id);
}

static void run(void *arg)
{
    (void)arg;
    static Job job;
    while (!__atomic_load_n(&stopping, __ATOMIC_SEQ_CST)) {
        if (!net_busy() && take(&job)) download(&job);
        else svcSleepThread(200 * 1000 * 1000LL);
    }
}

/* ---- main thread ---- */

static void activity(char *out, size_t size)
{
    out[0] = 0;
    LightLock_Lock(&lock);
    int waiting = 0;
    for (int i = 0; i < jobCount; i++) {
        const Job *job = &jobs[i];
        if (job->state == JOB_ACTIVE && job->total)
            snprintf(out, size, "%u%%  %s", (unsigned)(job->done * 100 / job->total), job->name);
        else if (job->state == JOB_ACTIVE)
            snprintf(out, size, "... %s", job->name);
        if (job->state == JOB_QUEUED) waiting++;
    }
    if (!out[0] && waiting) snprintf(out, size, "%d %s", waiting, tr(STR_QUEUED));
    LightLock_Unlock(&lock);
}

void queue_start(void)
{
    LightLock_Init(&lock);
    stopping = false;
    load();
    ui_set_activity(activity);
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    worker = threadCreate(run, NULL, 128 * 1024, priority + 1, -2, false);
}

void queue_stop(void)
{
    __atomic_store_n(&stopping, true, __ATOMIC_SEQ_CST);
    net_stop_background();
    if (!worker) return;
    threadJoin(worker, U64_MAX);
    threadFree(worker);
    worker = NULL;
}

int queue_count(void) { return jobCount; }

bool queue_get(int index, Job *out)
{
    LightLock_Lock(&lock);
    bool ok = index >= 0 && index < jobCount;
    if (ok) *out = jobs[index];
    LightLock_Unlock(&lock);
    return ok;
}

int queue_find(const char *id)
{
    for (int i = 0; i < jobCount; i++)
        if (!strcmp(jobs[i].id, id)) return i;
    return -1;
}

static bool any(JobState a, JobState b)
{
    bool found = false;
    LightLock_Lock(&lock);
    for (int i = 0; i < jobCount; i++)
        if (jobs[i].state == a || jobs[i].state == b) found = true;
    LightLock_Unlock(&lock);
    return found;
}

bool queue_busy(void) { return any(JOB_QUEUED, JOB_ACTIVE); }
bool queue_pending(void) { return any(JOB_DOWNLOADED, JOB_DOWNLOADED); }

void queue_remove(uint32_t serial)
{
    char part[PATH_LEN] = "";
    LightLock_Lock(&lock);
    int i = by_serial(serial);
    if (i >= 0) {
        /* the thread deletes what it is writing; anything else is deleted here */
        if (serial == activeSerial) __atomic_store_n(&cancelSerial, serial, __ATOMIC_SEQ_CST);
        else part_of(&jobs[i], part, sizeof(part));
        memmove(&jobs[i], &jobs[i + 1], (--jobCount - i) * sizeof(Job));
    }
    LightLock_Unlock(&lock);
    if (part[0]) net_discard(part);
    save();
}

void queue_retry(uint32_t serial)
{
    LightLock_Lock(&lock);
    int i = by_serial(serial);
    if (i >= 0 && jobs[i].state == JOB_FAILED) {
        jobs[i].state = JOB_QUEUED;
        jobs[i].tries = 0;
        jobs[i].retryAt = 0;
        jobs[i].error[0] = 0;
    }
    LightLock_Unlock(&lock);
}

static bool path_in_use(const char *path, const char *id)
{
    for (int i = 0; i < jobCount; i++)
        if (strcmp(jobs[i].id, id) && !strcasecmp(jobs[i].path, path)) return true;
    return installed_path_taken(path, id);
}

/* The same file as last time, so downloading again replaces what you have. */
static void destination(const Item *item, bool cia, char *out, size_t size)
{
    const Installed *old = installed_find(item->id);
    if (!cia && old && !strcmp(old->format, "3dsx") && old->path[0]) {
        snprintf(out, size, "%s", old->path);
        return;
    }
    char safe[96];
    utf8_copy(safe, sizeof(safe), item->name);
    sanitize_filename(safe);
    if (!safe[0]) snprintf(safe, sizeof(safe), "%s", item->id);
    const char *ext = cia ? "cia" : "3dsx";
    snprintf(out, size, "%s/%s.%s", cia ? DOWNLOAD_DIR : "sdmc:/3ds", safe, ext);
    if (!cia && !fs_exists(out)) {
        /* copied by hand into its own folder */
        char nested[256];
        snprintf(nested, sizeof(nested), "sdmc:/3ds/%s/%s.3dsx", safe, safe);
        if (fs_exists(nested)) snprintf(out, size, "%s", nested);
    }
    /* two different things with the same name do not share a file */
    if (path_in_use(out, item->id))
        snprintf(out, size, "%s/%s-%.8s.%s", cia ? DOWNLOAD_DIR : "sdmc:/3ds", safe, item->id, ext);
}

bool queue_add(const Item *item, bool cia)
{
    const Download *file = cia ? &item->cia : &item->dsx;
    if (!file->url[0]) {
        ui_error(tr(STR_NO_DOWNLOAD));
        return false;
    }
    int i = queue_find(item->id);
    if (i >= 0) {
        Job job;
        queue_get(i, &job);
        if (!strcmp(job.url, file->url)) {
            queue_retry(job.serial); /* only does something if it had failed */
            return true;
        }
        queue_remove(job.serial); /* a newer version, or the other format */
    }
    if (jobCount >= MAX_JOBS) {
        ui_error(tr(STR_QUEUE_FULL));
        return false;
    }
    Job job = { .size = file->size };
    utf8_copy(job.id, sizeof(job.id), item->id);
    utf8_copy(job.name, sizeof(job.name), item->name);
    utf8_copy(job.version, sizeof(job.version), item->version);
    utf8_copy(job.skip, sizeof(job.skip), item->skip);
    snprintf(job.format, sizeof(job.format), "%s", cia ? "cia" : "3dsx");
    snprintf(job.url, sizeof(job.url), "%s", file->url);
    destination(item, cia, job.path, sizeof(job.path));
    LightLock_Lock(&lock);
    job.serial = nextSerial++;
    jobs[jobCount++] = job;
    LightLock_Unlock(&lock);
    save();
    return true;
}

void queue_poll(void)
{
    static Job job;
    bool found = false;
    LightLock_Lock(&lock);
    for (int i = 0; i < jobCount && !found; i++)
        if (jobs[i].state == JOB_DOWNLOADED) {
            job = jobs[i];
            found = true;
        }
    LightLock_Unlock(&lock);
    if (!found) return;

    char part[PATH_LEN];
    part_of(&job, part, sizeof(part));
    bool cia = !strcmp(job.format, "cia");
    if (!fs_replace(part, job.path)) {
        LightLock_Lock(&lock);
        int i = by_serial(job.serial);
        if (i >= 0) {
            jobs[i].state = JOB_FAILED;
            snprintf(jobs[i].error, sizeof(jobs[i].error), "SD");
        }
        LightLock_Unlock(&lock);
        return;
    }
    net_discard(part);

    Installed entry = { 0 };
    utf8_copy(entry.id, sizeof(entry.id), job.id);
    utf8_copy(entry.name, sizeof(entry.name), job.name);
    utf8_copy(entry.version, sizeof(entry.version), job.version);
    utf8_copy(entry.format, sizeof(entry.format), job.format);
    utf8_copy(entry.skip, sizeof(entry.skip), job.skip);
    bool ok = true;
    if (cia) {
        ok = install_cia(job.path, &entry.titleId);
        if (!ok || g_config.deleteCia) remove(job.path);
    } else {
        utf8_copy(entry.path, sizeof(entry.path), job.path);
    }
    if (ok) installed_put(&entry);
    queue_remove(job.serial);
    if (!ok) return;

    char text[160];
    snprintf(text, sizeof(text), "%s: %s", tr(STR_DONE), job.name);
    ui_toast(text);
    if (cia && is_own_title(entry.titleId)) {
        ui_message(job.name, tr(STR_RESTART));
        aptSetChainloaderToSelf();
        g_quit = true;
    }
}

/* ---- the screen ---- */

static const char *state_name(const Job *job)
{
    switch (job->state) {
    case JOB_ACTIVE: return tr(STR_DOWNLOADING);
    case JOB_DOWNLOADED: return tr(STR_INSTALLING);
    case JOB_FAILED: return tr(STR_ERROR);
    default: return tr(STR_QUEUED);
    }
}

static void row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    (void)ctx;
    Job job;
    if (!queue_get(i, &job)) return;
    snprintf(label, ln, "%s", job.name);
    if (job.state == JOB_ACTIVE && job.total)
        snprintf(right, rn, "%u%%", (unsigned)(job.done * 100 / job.total));
    else
        snprintf(right, rn, "%s", state_name(&job));
    *marked = job.state == JOB_FAILED;
}

static void top(void *ctx, int sel)
{
    (void)ctx;
    ui_title(ICON_DOWNLOAD, tr(STR_DOWNLOADS));
    Job job;
    if (sel < 0 || !queue_get(sel, &job)) return;
    ui_panel(16, 60, 368, 154);
    ui_text_fit(30, 72, 340, 0.6f, COL_TEXT, job.name);
    ui_text_fit(30, 96, 340, 0.45f, COL_DIM, job.version);
    ui_bar(30, 122, 340, job.done, job.total);
    char amount[64] = "", a[24], b[24];
    ui_format_size(job.done, a, sizeof(a));
    if (job.total) {
        ui_format_size(job.total, b, sizeof(b));
        snprintf(amount, sizeof(amount), "%s / %s", a, b);
    } else if (job.done) {
        snprintf(amount, sizeof(amount), "%s", a);
    }
    ui_text(30, 148, 0.5f, COL_TEXT, amount);
    ui_text_right(370, 148, 0.5f, job.state == JOB_FAILED ? COL_RED : COL_ACCENT, state_name(&job));
    if (job.error[0]) ui_text_wrap(30, 170, 340, 0.42f, COL_DIM, job.error);
}

static Icon icon(void *ctx, int i)
{
    (void)ctx; (void)i;
    return ICON_DOWNLOAD;
}

static bool idle(void *ctx)
{
    (void)ctx;
    return queue_pending();
}

void screen_queue(void)
{
    int sel = 0;
    while (!g_quit) {
        UiList list = { .title = tr(STR_DOWNLOADS), .hint = tr(STR_HINT_MENU), .count = queue_count(),
                        .sel = sel, .row = row, .icon = icon, .top = top, .idle = idle };
        u32 key = ui_list_run(&list);
        sel = list.sel;
        if (key == KEY_B || key == 0) return;
        if (key == UI_IDLE) {
            queue_poll();
            continue;
        }
        Job job;
        if (key != KEY_A || !queue_get(sel, &job)) continue;
        const char *options[2];
        int ids[2], count = 0;
        if (job.state == JOB_FAILED) { ids[count] = 1; options[count++] = tr(STR_RETRY); }
        ids[count] = 0;
        options[count++] = tr(STR_CANCEL_DOWNLOAD);
        int choice = ui_menu(job.name, options, count);
        if (choice < 0) continue;
        if (ids[choice] == 1) queue_retry(job.serial);
        else queue_remove(job.serial);
    }
}
