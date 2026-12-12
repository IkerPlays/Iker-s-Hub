#include "net.h"
#include "core/util.h"
#include "fsutil.h"
#include "i18n.h"
#include "ui.h"

#include <curl/curl.h>
#include <malloc.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define SOC_ALIGN 0x1000
#define SOC_SIZE  0x100000
#define TEXT_MAX  (4 * 1024 * 1024)

static u32 *socBuffer;
static bool ready, socReady, sslReady;
/* one transfer at a time: the TLS library is not set up for more */
static LightLock netLock;
static int waiting; /* transfers with interface that want the network */
static int quick;   /* small background requests that want it */
static int awake;
static bool stopping;

bool net_init(void)
{
    LightLock_Init(&netLock);
    socBuffer = memalign(SOC_ALIGN, SOC_SIZE);
    if (!socBuffer || R_FAILED(socInit(socBuffer, SOC_SIZE))) return false;
    socReady = true;
    /* Mbed TLS takes its randomness from the SSL service. */
    if (R_FAILED(sslcInit(0))) return false;
    sslReady = true;
    ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    return ready;
}

static CURL *kept; /* net_fetch_tagged's, so TLS is set up only once */

void net_exit(void)
{
    if (kept) curl_easy_cleanup(kept);
    kept = NULL;
    if (ready) curl_global_cleanup();
    if (sslReady) sslcExit();
    if (socReady) socExit();
    free(socBuffer);
}

bool net_connected(void)
{
    u32 status = 0;
    if (R_FAILED(acInit())) return true; /* cannot tell: let the request try */
    Result result = ACU_GetWifiStatus(&status);
    acExit();
    return R_FAILED(result) || status != 0;
}

typedef struct {
    FILE *file;
    char *text;
    size_t length;
    const char *title, *label;
    uint64_t done, total;
    uint64_t offset; /* bytes of the file that were already there */
    char *serverName;
    size_t serverNameSize;
    bool (*cancelled)(void);
    void (*progress)(uint64_t done, uint64_t total);
    bool yields; /* a long download: gives way to small requests too */
} Transfer;

static size_t on_data(char *data, size_t size, size_t count, void *user)
{
    Transfer *t = user;
    size_t n = size * count;
    if (t->file) {
        if (fwrite(data, 1, n, t->file) != n) return 0;
    } else {
        if (t->length + n > TEXT_MAX) return 0;
        char *grown = realloc(t->text, t->length + n + 1);
        if (!grown) return 0;
        t->text = grown;
        memcpy(t->text + t->length, data, n);
        t->text[t->length + n] = 0;
    }
    if (!t->file) t->length += n;
    return n;
}

static size_t on_header(char *data, size_t size, size_t count, void *user)
{
    Transfer *t = user;
    size_t n = size * count;
    if (!t->serverName || n < 21 || n > 600) return n;
    if (strncasecmp(data, "content-disposition:", 20)) return n;
    char line[601];
    memcpy(line, data, n);
    line[n] = 0;
    char *name = strstr(line, "filename=");
    if (!name) return n;
    name += 9;
    bool quoted = *name == '"';
    if (quoted) name++;
    name[strcspn(name, quoted ? "\"\r\n" : ";\r\n")] = 0;
    snprintf(t->serverName, t->serverNameSize, "%s", name);
    sanitize_filename(t->serverName);
    return n;
}

static int on_progress(void *user, curl_off_t total, curl_off_t now, curl_off_t ut, curl_off_t un)
{
    (void)ut; (void)un;
    Transfer *t = user;
    t->done = t->offset + (uint64_t)now;
    t->total = total > 0 ? t->offset + (uint64_t)total : 0;
    return 0;
}

bool net_busy(void)
{
    return __atomic_load_n(&waiting, __ATOMIC_SEQ_CST) > 0 || __atomic_load_n(&quick, __ATOMIC_SEQ_CST) > 0;
}

void net_keep_awake(bool on)
{
    int count = __atomic_add_fetch(&awake, on ? 1 : -1, __ATOMIC_SEQ_CST);
    aptSetSleepAllowed(count <= 0);
}

static void configure(CURL *curl, const char *url, Transfer *t, char *detail)
{
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "IkersHub/" APP_VERSION);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_CAINFO, CA_BUNDLE);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 65536L);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, detail);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, t);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, t);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, t);
}

static bool give_way(void)
{
    return __atomic_load_n(&waiting, __ATOMIC_SEQ_CST) > 0 || __atomic_load_n(&stopping, __ATOMIC_SEQ_CST);
}

static int on_quiet_progress(void *user, curl_off_t total, curl_off_t now, curl_off_t ut, curl_off_t un)
{
    Transfer *t = user;
    on_progress(user, total, now, ut, un);
    if (t->progress) t->progress(t->done, t->total);
    if (give_way()) return 1;
    if (t->yields && __atomic_load_n(&quick, __ATOMIC_SEQ_CST) > 0) return 1;
    return t->cancelled && t->cancelled();
}

/* ---- partial downloads ---- */

/* The link a .part belongs to is kept next to it: a different link starts over. */
static void sidecar(char *out, size_t size, const char *part)
{
    snprintf(out, size, "%s.url", part);
}

void net_discard(const char *part)
{
    char note[PATH_LEN + 8];
    sidecar(note, sizeof(note), part);
    remove(part);
    remove(note);
}

static uint64_t file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (uint64_t)st.st_size : 0;
}

static bool open_part(Transfer *t, const char *url, const char *part)
{
    char note[PATH_LEN + 8], saved[URL_LEN + 2] = "";
    sidecar(note, sizeof(note), part);
    FILE *f = fopen(note, "rb");
    if (f) {
        size_t n = fread(saved, 1, sizeof(saved) - 1, f);
        saved[n] = 0;
        fclose(f);
    }
    t->offset = strcmp(saved, url) ? 0 : file_size(part);
    if (!t->offset) {
        net_discard(part);
        f = fopen(note, "wb");
        if (f) {
            fputs(url, f);
            fclose(f);
        }
    }
    t->done = t->offset;
    t->total = 0;
    t->file = fopen(part, t->offset ? "ab" : "wb");
    if (!t->file) return false;
    setvbuf(t->file, NULL, _IOFBF, 256 * 1024);
    return true;
}

/* What a finished curl transfer means for a partial download. */
static NetResult judge(CURL *curl, CURLcode result, const char *detail, char *error, size_t errorSize)
{
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (result == CURLE_OK) return NET_OK;
    snprintf(error, errorSize, "%s", detail[0] ? detail : curl_easy_strerror(result));
    if (result == CURLE_ABORTED_BY_CALLBACK) return NET_INTERRUPTED;
    if (result == CURLE_WRITE_ERROR) {
        snprintf(error, errorSize, "%s", tr(STR_NO_SPACE));
        return NET_FAILED;
    }
    if (result == CURLE_HTTP_RETURNED_ERROR && status >= 400 && status < 500 &&
        status != 408 && status != 429)
        return NET_FAILED;
    return NET_RETRY;
}

/* The server would not continue from where the file was. */
static bool cannot_resume(CURL *curl, CURLcode result)
{
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    return result == CURLE_RANGE_ERROR || result == CURLE_BAD_DOWNLOAD_RESUME || status == 416;
}

/* A resumed file must end up exactly as long as it should. */
static bool right_size(const Transfer *t, const char *part, uint64_t expected)
{
    if (!t->offset) return true;
    uint64_t wanted = expected ? expected : t->total;
    return !wanted || file_size(part) == wanted;
}

NetResult net_resume_quiet(const char *url, const char *part, uint64_t expected,
                           bool (*cancelled)(void), void (*progress)(uint64_t done, uint64_t total),
                           char *error, size_t errorSize)
{
    if (!ready || !net_connected()) {
        snprintf(error, errorSize, "%s", tr(STR_NO_WIFI));
        return NET_RETRY;
    }
    for (int attempt = 0;; attempt++) {
        Transfer t = { .cancelled = cancelled, .progress = progress, .yields = true };
        if (!open_part(&t, url, part)) {
            snprintf(error, errorSize, "%s", part);
            return NET_FAILED;
        }
        if (progress) progress(t.offset, expected);
        /* everything arrived last time, only the last step was missing */
        if (expected && t.offset == expected) {
            fclose(t.file);
            return NET_OK;
        }
        CURL *curl = curl_easy_init();
        if (!curl) {
            fclose(t.file);
            return NET_RETRY;
        }
        char detail[CURL_ERROR_SIZE] = "";
        configure(curl, url, &t, detail);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_quiet_progress);
        curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE, (curl_off_t)t.offset);
        LightLock_Lock(&netLock);
        CURLcode result = give_way() || __atomic_load_n(&quick, __ATOMIC_SEQ_CST) > 0
            ? CURLE_ABORTED_BY_CALLBACK : curl_easy_perform(curl);
        LightLock_Unlock(&netLock);
        bool written = !fclose(t.file);
        NetResult outcome = judge(curl, result, detail, error, errorSize);
        bool restart = t.offset && (cannot_resume(curl, result) ||
                                    (outcome == NET_OK && !right_size(&t, part, expected)));
        curl_easy_cleanup(curl);
        if (restart && !attempt) {
            net_discard(part);
            continue;
        }
        if (outcome == NET_OK && !written) {
            snprintf(error, errorSize, "%s", tr(STR_NO_SPACE));
            outcome = NET_FAILED;
        }
        return outcome;
    }
}

/* ---- transfers with a progress screen ---- */

static CURLcode run(CURL *curl, CURLM *multi, Transfer *t, bool *cancelled)
{
    CURLcode result = CURLE_FAILED_INIT;
    curl_multi_add_handle(multi, curl);
    ui_progress_begin();
    for (;;) {
        int running = 0;
        if (curl_multi_perform(multi, &running) != CURLM_OK) break;
        CURLMsg *message;
        int left;
        while ((message = curl_multi_info_read(multi, &left)))
            if (message->msg == CURLMSG_DONE) result = message->data.result;
        if (!running) break;
        if (ui_progress(t->title, t->label, t->done, t->total)) {
            *cancelled = true;
            break;
        }
        curl_multi_wait(multi, NULL, 0, 30, NULL);
    }
    curl_multi_remove_handle(multi, curl);
    return result;
}

/* part = NULL to keep the answer in memory, else download into that file. */
static bool perform(const char *url, const char *part, Transfer *t, char *error, size_t errorSize)
{
    if (!ready || !net_connected()) {
        snprintf(error, errorSize, "%s", tr(STR_NO_WIFI));
        return false;
    }
    CURLM *multi = curl_multi_init();
    if (!multi) {
        snprintf(error, errorSize, "curl");
        return false;
    }
    __atomic_add_fetch(&waiting, 1, __ATOMIC_SEQ_CST);
    LightLock_Lock(&netLock);
    /* closing the lid must not cut the connection */
    net_keep_awake(true);

    bool ok = false;
    for (int attempt = 0;; attempt++) {
        if (part && !open_part(t, url, part)) {
            snprintf(error, errorSize, "%s", part);
            break;
        }
        CURL *curl = curl_easy_init();
        if (!curl) {
            if (part) fclose(t->file);
            snprintf(error, errorSize, "curl");
            break;
        }
        char detail[CURL_ERROR_SIZE] = "";
        configure(curl, url, t, detail);
        if (part) curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE, (curl_off_t)t->offset);
        bool cancelled = false;
        CURLcode result = run(curl, multi, t, &cancelled);
        bool written = !part || !fclose(t->file);
        NetResult outcome = judge(curl, result, detail, error, errorSize);
        bool restart = part && t->offset && !cancelled &&
            (cannot_resume(curl, result) || (outcome == NET_OK && !right_size(t, part, 0)));
        curl_easy_cleanup(curl);
        if (restart && !attempt) {
            net_discard(part);
            continue;
        }
        if (cancelled) {
            snprintf(error, errorSize, "%s", tr(STR_CANCELLED));
        } else if (outcome == NET_OK && !written) {
            snprintf(error, errorSize, "%s", tr(STR_NO_SPACE));
            outcome = NET_FAILED;
        }
        ok = !cancelled && outcome == NET_OK;
        /* a cut connection keeps what arrived; a cancel or a refusal does not */
        if (part && !ok && (cancelled || outcome == NET_FAILED)) net_discard(part);
        break;
    }

    net_keep_awake(false);
    LightLock_Unlock(&netLock);
    __atomic_sub_fetch(&waiting, 1, __ATOMIC_SEQ_CST);
    curl_multi_cleanup(multi);
    return ok;
}

void net_stop_background(void)
{
    __atomic_store_n(&stopping, true, __ATOMIC_SEQ_CST);
}

bool net_fetch_quiet(const char *url, char **out, size_t *size, bool *interrupted)
{
    Transfer t = { 0 };
    char detail[CURL_ERROR_SIZE] = "";
    *out = NULL;
    *interrupted = false;
    if (size) *size = 0;
    if (!ready) return false;
    CURL *curl = curl_easy_init();
    if (!curl) return false;
    configure(curl, url, &t, detail);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_quiet_progress);
    /* a long download sees this and steps aside */
    __atomic_add_fetch(&quick, 1, __ATOMIC_SEQ_CST);
    LightLock_Lock(&netLock);
    CURLcode result = give_way() ? CURLE_ABORTED_BY_CALLBACK : curl_easy_perform(curl);
    LightLock_Unlock(&netLock);
    __atomic_sub_fetch(&quick, 1, __ATOMIC_SEQ_CST);
    curl_easy_cleanup(curl);
    *interrupted = result == CURLE_ABORTED_BY_CALLBACK;
    if (result != CURLE_OK || !t.text) {
        free(t.text);
        return false;
    }
    *out = t.text;
    if (size) *size = t.length;
    return true;
}

typedef struct { char text[96]; } Tag;

static size_t on_tag(char *data, size_t size, size_t count, void *user)
{
    Tag *tag = user;
    size_t n = size * count;
    if (n > 5 && !strncasecmp(data, "etag:", 5)) {
        const char *from = data + 5, *end = data + n;
        while (from < end && *from == ' ') from++;
        while (end > from && (end[-1] == '\r' || end[-1] == '\n' || end[-1] == ' ')) end--;
        /* one too long to keep is as good as none */
        size_t length = (size_t)(end - from);
        if (length < sizeof(tag->text)) {
            memcpy(tag->text, from, length);
            tag->text[length] = 0;
        }
    }
    return n;
}

FetchResult net_fetch_tagged(const char *url, char *tag, size_t tagSize, char **out)
{
    Transfer t = { 0 };
    char detail[CURL_ERROR_SIZE] = "", header[128];
    Tag got = { "" };
    *out = NULL;
    if (!ready) return FETCH_FAILED;
    if (!kept) kept = curl_easy_init();
    else curl_easy_reset(kept); /* keeps the open connection */
    if (!kept) return FETCH_FAILED;
    configure(kept, url, &t, detail);
    curl_easy_setopt(kept, CURLOPT_XFERINFOFUNCTION, on_quiet_progress);
    curl_easy_setopt(kept, CURLOPT_HEADERFUNCTION, on_tag);
    curl_easy_setopt(kept, CURLOPT_HEADERDATA, &got);
    curl_easy_setopt(kept, CURLOPT_TIMEOUT, 30L);
    struct curl_slist *headers = NULL;
    if (tag[0]) {
        snprintf(header, sizeof(header), "If-None-Match: %s", tag);
        headers = curl_slist_append(NULL, header);
        curl_easy_setopt(kept, CURLOPT_HTTPHEADER, headers);
    }
    __atomic_add_fetch(&quick, 1, __ATOMIC_SEQ_CST);
    LightLock_Lock(&netLock);
    CURLcode result = give_way() ? CURLE_ABORTED_BY_CALLBACK : curl_easy_perform(kept);
    LightLock_Unlock(&netLock);
    __atomic_sub_fetch(&quick, 1, __ATOMIC_SEQ_CST);
    long status = 0;
    curl_easy_getinfo(kept, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);

    if (result == CURLE_OK && status == 304) {
        free(t.text);
        return FETCH_SAME;
    }
    if (result != CURLE_OK || !t.text) {
        free(t.text);
        return result == CURLE_ABORTED_BY_CALLBACK ? FETCH_INTERRUPTED : FETCH_FAILED;
    }
    snprintf(tag, tagSize, "%s", got.text);
    *out = t.text;
    return FETCH_NEW;
}

void net_post_quiet(const char *url)
{
    Transfer t = { 0 };
    char detail[CURL_ERROR_SIZE] = "";
    if (!ready) return;
    CURL *curl = curl_easy_init();
    if (!curl) return;
    configure(curl, url, &t, detail);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, "");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_quiet_progress);
    __atomic_add_fetch(&quick, 1, __ATOMIC_SEQ_CST);
    LightLock_Lock(&netLock);
    if (!give_way()) curl_easy_perform(curl);
    LightLock_Unlock(&netLock);
    __atomic_sub_fetch(&quick, 1, __ATOMIC_SEQ_CST);
    curl_easy_cleanup(curl);
    free(t.text);
}

bool net_get_text(const char *url, const char *title, char **out, char *error, size_t errorSize)
{
    Transfer t = { .title = title, .label = url };
    *out = NULL;
    if (!perform(url, NULL, &t, error, errorSize) || !t.text) {
        free(t.text);
        return false;
    }
    *out = t.text;
    return true;
}

bool net_download(const char *url, const char *path, const char *label, char *serverName,
                  size_t serverNameSize, char *error, size_t errorSize)
{
    char part[PATH_LEN];
    snprintf(part, sizeof(part), "%s.part", path);
    if (serverName && serverNameSize) serverName[0] = 0;
    Transfer t = { .title = tr(STR_DOWNLOADING), .label = label,
                   .serverName = serverName, .serverNameSize = serverNameSize };
    if (!perform(url, part, &t, error, errorSize)) return false;
    if (!fs_replace(part, path)) {
        snprintf(error, errorSize, "%s", path);
        return false;
    }
    net_discard(part);
    return true;
}
