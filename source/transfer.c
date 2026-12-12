/* A link typed, scanned or received: download it and do the right thing. */
#include "app.h"
#include "config.h"
#include "core/util.h"
#include "fsutil.h"
#include "i18n.h"
#include "install.h"
#include "net.h"
#include "ui.h"

bool fetch_and_handle(const char *url, bool ask)
{
    if (!url_is_http(url)) {
        ui_error(tr(STR_BAD_URL));
        return false;
    }
    /* the QR of a page on the web opens it here, with nothing to download */
    if (store_open_link(url)) return true;
    char name[256], serverName[256] = "", temp[PATH_LEN], path[PATH_LEN], error[300];
    url_filename(url, name, sizeof(name));
    fs_join(temp, sizeof(temp), DOWNLOAD_DIR, "incoming.tmp");
    if (!net_download(url, temp, name, serverName, sizeof(serverName), error, sizeof(error))) {
        ui_error(error);
        return false;
    }
    if (serverName[0]) utf8_copy(name, sizeof(name), serverName);

    uint64_t id = 0;
    bool isCia = cia_read_info(temp, &id, NULL);
    bool is3dsx = !isCia && has_extension(name, ".3dsx");
    if (isCia && !has_extension(name, ".cia") && strlen(name) + 5 < sizeof(name))
        strcat(name, ".cia");

    /* an app you already have is replaced, like an update; other files never */
    bool placed;
    if (isCia || is3dsx) {
        fs_join(path, sizeof(path), is3dsx ? "sdmc:/3ds" : DOWNLOAD_DIR, name);
        placed = !fs_is_dir(path) && fs_replace(temp, path);
    } else {
        placed = fs_unique(DOWNLOAD_DIR, name, path, sizeof(path)) && !rename(temp, path);
    }
    if (!placed) {
        remove(temp);
        ui_error(name);
        return false;
    }

    if (isCia && (!ask || ui_confirm(name, tr(STR_INSTALL_Q)))) {
        if (!install_cia(path, NULL)) return false;
        if (g_config.deleteCia) remove(path);
        ui_message(name, tr(STR_DONE));
        return true;
    }
    char text[PATH_LEN + 64];
    snprintf(text, sizeof(text), "%s\n%s", tr(STR_SAVED_AT), path);
    ui_message(tr(STR_DONE), text);
    return true;
}
