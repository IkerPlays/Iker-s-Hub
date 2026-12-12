#include "app.h"
#include "audio.h"
#include "config.h"
#include "fsutil.h"
#include "i18n.h"
#include "images.h"
#include "net.h"
#include "queue.h"
#include "ui.h"

#include <sys/stat.h>

/* QR decoding and curl need more than the default stack. */
u32 __stacksize__ = 256 * 1024;

bool g_quit = false;
char g_selfPath[256] = "";

static void home_top(void *ctx, int sel)
{
    (void)ctx; (void)sel;
    ui_dots(24);
    ui_panel(16, 34, 368, 150);
    ui_round(172, 46, 56, 56, 12, COL_ACCENT);
    ui_round(176, 50, 48, 48, 9, g_theme->paper);
    ui_icon(ICON_GAME, 200, 74, 40, COL_ACCENT);
    ui_text_center(200, 108, 0.95f, COL_TEXT, "Iker's Hub");
    const char *featured = store_featured();
    ui_text_center(200, featured ? 137 : 142, 0.5f, COL_DIM, tr(STR_TAGLINE));
    char free_[48], size[24];
    ui_format_size(fs_free_space(), size, sizeof(size));
    snprintf(free_, sizeof(free_), "%s: %s", tr(STR_FREE), size);
    ui_text_center(200, featured ? 153 : 162, 0.44f, COL_DIM, free_);
    if (featured) {
        char text[160];
        snprintf(text, sizeof(text), "\xe2\x98\x85 %s: %s", tr(STR_FEATURED), featured);
        ui_text_fit(32, 168, 336, 0.44f, COL_ACCENT, text);
    }
    ui_dots(194);
    ui_text_right(384, 204, 0.55f, COL_TEXT, "Ver. " APP_VERSION);
    ui_text(16, 206, 0.45f, COL_DIM, "Iker's Studio");
}

int main(int argc, char **argv)
{
    if (argc > 0 && argv && argv[0] && !strncmp(argv[0], "sdmc:/", 6))
        snprintf(g_selfPath, sizeof(g_selfPath), "%s", argv[0]);

    osSetSpeedupEnable(true);
    gfxInitDefault();
    ui_init();
    romfsInit();
    amInit();
    hidSetRepeatParameters(20, 5);

    mkdir("sdmc:/3ds", 0777);
    mkdir(APP_DIR, 0777);
    mkdir(DOWNLOAD_DIR, 0777);
    config_load();
    if (audio_init()) audio_apply();
    installed_load();
    favorites_load();
    if (!net_init()) ui_error("net_init");

    queue_start();
    images_start();
    store_start();
    /* none of this waits: the menu is there at once */
    if (g_config.checkOnStart) update_check_start();

    int sel = 0;
    while (!g_quit) {
        char downloads[48];
        if (queue_count()) snprintf(downloads, sizeof(downloads), "%s (%d)", tr(STR_DOWNLOADS), queue_count());
        else snprintf(downloads, sizeof(downloads), "%s", tr(STR_DOWNLOADS));
        UiGrid grid = { .choices = { { tr(STR_GAMES), ICON_GAME }, { tr(STR_APPS), ICON_APPS },
                                     { tr(STR_FILE_MANAGER), ICON_FOLDER }, { downloads, ICON_DOWNLOAD },
                                     { tr(STR_SETTINGS), ICON_GEAR }, { tr(STR_FEATURED), ICON_STAR } },
                        .count = store_featured() ? 6 : 5, .sel = sel, .exitLabel = tr(STR_EXIT), .top = home_top,
                        .idle = store_home_idle };
        int choice = ui_grid(&grid);
        if (choice == UI_GRID_IDLE) {
            sel = grid.sel;
            store_home();
            continue;
        }
        if (choice < 0) {
            if (!g_quit && queue_busy() && !ui_confirm("Iker's Hub", tr(STR_EXIT_BUSY_Q))) continue;
            break;
        }
        sel = choice;
        switch (sel) {
        case 0: screen_store(0); break;
        case 1: screen_store(1); break;
        case 2: screen_file_manager(); break;
        case 3: screen_queue(); break;
        case 4: screen_settings(); break;
        case 5: screen_featured(); break;
        }
    }

    queue_stop();
    store_stop();
    images_stop();
    update_check_stop();
    audio_exit();
    net_exit();
    amExit();
    romfsExit();
    ui_exit();
    gfxExit();
    return 0;
}
