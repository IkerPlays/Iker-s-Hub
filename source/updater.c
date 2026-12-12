/* Iker's Hub updating itself from its GitHub releases. */
#include "app.h"
#include "config.h"
#include "core/util.h"
#include "fsutil.h"
#include "i18n.h"
#include "install.h"
#include "net.h"
#include "ui.h"

static void update_3dsx(const Download *dsx)
{
    char temp[PATH_LEN], error[300];
    fs_join(temp, sizeof(temp), DOWNLOAD_DIR, "update.3dsx");
    if (!net_download(dsx->url, temp, "Iker's Hub", NULL, 0, error, sizeof(error))) {
        ui_error(error);
        return;
    }
    const char *self = g_selfPath[0] ? g_selfPath : "sdmc:/3ds/IkersHub.3dsx";
    if (!fs_replace(temp, self)) {
        ui_error(self);
        return;
    }
    ui_message("Iker's Hub", tr(STR_RESTART_3DSX));
    g_quit = true;
}

static void update_cia(const Download *cia)
{
    char path[PATH_LEN], error[300];
    fs_join(path, sizeof(path), DOWNLOAD_DIR, "IkersHub-update.cia");
    if (!net_download(cia->url, path, "Iker's Hub", NULL, 0, error, sizeof(error))) {
        ui_error(error);
        return;
    }
    uint64_t id = 0;
    if (!cia_read_info(path, &id, NULL) || !is_own_title(id)) {
        remove(path);
        ui_error(tr(STR_BAD_CIA));
        return;
    }
    bool ok = install_cia(path, NULL);
    remove(path);
    if (!ok) return;
    ui_message("Iker's Hub", tr(STR_RESTART));
    aptSetChainloaderToSelf();
    g_quit = true;
}

#define STACK_SIZE (128 * 1024)
#define RETRIES 3
#define AGAIN_MS (30 * 60 * 1000) /* while the app stays open */

/* "latest" skips pre-releases, so devbuilds need the full list */
static const char *releases_url(void)
{
    return g_config.devbuilds
        ? "https://api.github.com/repos/" APP_REPO "/releases?per_page=10"
        : "https://api.github.com/repos/" APP_REPO "/releases/latest";
}

static void offer(const char *json, bool quiet)
{
    char tag[48];
    Download cia, dsx;
    bool ok = release_parse(json, tag, sizeof(tag), &cia, &dsx);
    const Download *wanted = envIsHomebrew() ? &dsx : &cia;
    if (!ok || !wanted->url[0]) {
        if (!quiet) ui_error(tr(STR_NO_RELEASE));
        return;
    }
    if (version_compare(tag, APP_VERSION) <= 0) {
        if (!quiet) ui_message("Iker's Hub " APP_VERSION, tr(STR_UP_TO_DATE));
        return;
    }
    char title[80];
    snprintf(title, sizeof(title), "Iker's Hub %s", tag);
    if (!ui_confirm(title, tr(STR_UPDATE_APP_Q))) return;
    if (envIsHomebrew()) update_3dsx(wanted);
    else update_cia(wanted);
}

void self_update(bool quiet)
{
    char *json = NULL, error[300] = "";
    if (!net_connected()) {
        if (!quiet) ui_error(tr(STR_NO_WIFI));
        return;
    }
    if (!net_get_text(releases_url(), tr(STR_CHECKING), &json, error, sizeof(error))) {
        if (!quiet) ui_error(strstr(error, "404") ? tr(STR_NO_RELEASE) : error);
        return;
    }
    offer(json, quiet);
    free(json);
}

/* ---- in the background ---- */

static char mentioned[48];

/* A newer version found while the app is in use: said once, without a pop-up. */
static void mention(const char *json)
{
    char tag[48], text[128];
    Download cia, dsx;
    if (!release_parse(json, tag, sizeof(tag), &cia, &dsx)) return;
    if (!(envIsHomebrew() ? &dsx : &cia)->url[0]) return;
    if (version_compare(tag, APP_VERSION) <= 0 || !strcmp(tag, mentioned)) return;
    snprintf(mentioned, sizeof(mentioned), "%s", tag);
    snprintf(text, sizeof(text), "%s %s", tr(STR_APP_UPDATE_TOAST), tag);
    ui_toast(text);
}

static Thread checker;
static char *checkJson;
static bool checkDone, checkInterrupted, checkWanted;
static int checkFailures;
static u64 checkAt;
static bool later;        /* the first check is done: the next ones only mention it */

static void check(void *arg)
{
    net_fetch_quiet(arg, &checkJson, NULL, &checkInterrupted);
    __atomic_store_n(&checkDone, true, __ATOMIC_SEQ_CST);
}

static bool check_finished(void)
{
    return checker && __atomic_load_n(&checkDone, __ATOMIC_SEQ_CST);
}

static bool check_due(void)
{
    return checkWanted && !checker && osGetTime() >= checkAt;
}

bool update_check_ready(void) { return check_finished() || check_due(); }

static void check_launch(void)
{
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    checkDone = false;
    checkWanted = false;
    checker = threadCreate(check, (void *)releases_url(), STACK_SIZE, priority + 1, -2, false);
}

void update_check_start(void)
{
    checkWanted = true;
    checkFailures = 0;
    checkAt = 0;
    check_launch();
}

void update_check_stop(void)
{
    checkWanted = false;
    net_stop_background();
    if (!checker) return;
    threadJoin(checker, U64_MAX);
    threadFree(checker);
    checker = NULL;
    free(checkJson);
    checkJson = NULL;
}

void update_check_poll(void)
{
    if (check_finished()) {
        threadJoin(checker, U64_MAX);
        threadFree(checker);
        checker = NULL;
        char *json = checkJson;
        checkJson = NULL;
        if (json) {
            if (later) mention(json);
            else {
                offer(json, true);
                /* already asked about: it is not mentioned again */
                Download cia, dsx;
                release_parse(json, mentioned, sizeof(mentioned), &cia, &dsx);
            }
            free(json);
            later = true;
            checkFailures = 0;
            checkWanted = true;
            checkAt = osGetTime() + AGAIN_MS;
        } else if (checkInterrupted) {
            checkWanted = true;
            checkAt = osGetTime() + 500;
        } else if (++checkFailures < RETRIES) {
            checkWanted = true;
            checkAt = osGetTime() + 8000;
        }
    }
    if (check_due()) check_launch();
}
