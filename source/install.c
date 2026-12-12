#include "install.h"
#include "core/util.h"
#include "i18n.h"
#include "net.h"
#include "saves.h"
#include "ui.h"

#define CHUNK (128 * 1024)

bool is_own_title(uint64_t titleId)
{
    u64 own = 0;
    if (envIsHomebrew()) return false;
    return R_SUCCEEDED(APT_GetProgramID(&own)) && own == titleId;
}

/* Only games, apps, demos, updates, DLC and DSiWare. Never system titles. */
static bool allowed(uint64_t titleId)
{
    u32 high = (u32)(titleId >> 32);
    return high == 0x00040000 || high == 0x00040002 || high == 0x0004000E ||
           high == 0x0004008C || high == 0x00048004;
}

typedef enum { COPY_OK, COPY_CANCELLED, COPY_FAILED } CopyResult;

static CopyResult write_cia(const char *path, FS_MediaType media, Result *code)
{
    FILE *file = fopen(path, "rb");
    u8 *buffer = malloc(CHUNK);
    Handle cia = 0;
    CopyResult outcome = COPY_FAILED;
    uint64_t total = 0, done = 0;
    *code = 0;
    if (!file || !buffer || fseek(file, 0, SEEK_END)) goto out;
    total = (uint64_t)ftell(file);
    rewind(file);
    *code = AM_StartCiaInstall(media, &cia);
    if (R_FAILED(*code)) goto out;

    ui_progress_begin();
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    while (done < total) {
        size_t n = fread(buffer, 1, CHUNK, file);
        if (!n) break;
        u32 written = 0;
        *code = FSFILE_Write(cia, &written, done, buffer, (u32)n, 0);
        if (R_FAILED(*code) || written != n) break;
        done += n;
        if (ui_progress(tr(STR_INSTALLING), name, done, total)) {
            outcome = COPY_CANCELLED;
            break;
        }
    }
    if (done == total) {
        *code = AM_FinishCiaInstall(cia);
        outcome = R_SUCCEEDED(*code) ? COPY_OK : COPY_FAILED;
    } else {
        AM_CancelCIAInstall(cia);
    }
out:
    if (file) fclose(file);
    free(buffer);
    return outcome;
}

bool install_cia(const char *path, uint64_t *titleId)
{
    uint64_t id = 0;
    if (!cia_read_info(path, &id, NULL)) {
        ui_error(tr(STR_BAD_CIA));
        return false;
    }
    if (!allowed(id)) {
        ui_error(tr(STR_NOT_ALLOWED));
        return false;
    }
    if (titleId) *titleId = id;
    FS_MediaType media = (id >> 32) & 0x8000 ? MEDIATYPE_NAND : MEDIATYPE_SD;

    net_keep_awake(true);
    aptSetHomeAllowed(false);
    Result code = 0;
    CopyResult result = write_cia(path, media, &code);

    if (result == COPY_FAILED && !is_own_title(id)) {
        u64 wanted = id;
        AM_TitleInfo info;
        if (R_SUCCEEDED(AM_GetTitleInfo(media, 1, &wanted, &info)) &&
            ui_confirm(tr(STR_INSTALLING), tr(STR_REINSTALL_Q))) {
            /* deleting takes the save with it: without a copy, nothing is touched */
            if (media == MEDIATYPE_SD && save_keep(id, tr(STR_BEFORE_REINSTALL)) < 0) {
                ui_error(tr(STR_NO_SPACE));
            } else {
                code = AM_DeleteTitle(media, id);
                if (R_SUCCEEDED(code)) result = write_cia(path, media, &code);
            }
        }
    }
    aptSetHomeAllowed(true);
    net_keep_awake(false);

    if (result == COPY_CANCELLED) ui_message(tr(STR_INSTALLING), tr(STR_CANCELLED));
    if (result == COPY_FAILED) {
        char text[96];
        snprintf(text, sizeof(text), "CIA: 0x%08lX", (unsigned long)code);
        ui_error(text);
    }
    return result == COPY_OK;
}
