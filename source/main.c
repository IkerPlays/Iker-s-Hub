#include "app.h"
#include "config.h"
#include "fsutil.h"
#include "i18n.h"
#include "net.h"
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
    ui_round(176, 50, 48, 48, 9, RGB(0xfa, 0xf7, 0xe8));
    ui_icon(ICON_GAME, 200, 74, 40, COL_ACCENT);
    ui_text_center(200, 108, 0.95f, COL_TEXT, "Iker's Hub");
    ui_text_center(200, 142, 0.5f, COL_DIM, tr(STR_TAGLINE));
    char free_[48], size[24];
    ui_format_size(fs_free_space(), size, sizeof(size));
    snprintf(free_, sizeof(free_), "%s: %s", tr(STR_FREE), size);
    ui_text_center(200, 162, 0.44f, COL_DIM, free_);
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
    installed_load();
    if (!net_init()) ui_error("net_init");

    if (g_config.checkOnStart && net_connected()) self_update(true);
    if (!g_quit) store_start();

    int sel = 0;
    while (!g_quit) {
        UiGrid grid = { .choices = { { tr(STR_GAMES), ICON_GAME }, { tr(STR_APPS), ICON_APPS },
                                     { tr(STR_FILE_MANAGER), ICON_FOLDER }, { tr(STR_SETTINGS), ICON_GEAR } },
                        .count = 4, .sel = sel, .exitLabel = tr(STR_EXIT), .top = home_top,
                        .idle = store_home_idle };
        int choice = ui_grid(&grid);
        if (choice == UI_GRID_IDLE) {
            sel = grid.sel;
            store_home();
            continue;
        }
        if (choice < 0) break;
        sel = choice;
        switch (sel) {
        case 0: screen_store(0); break;
        case 1: screen_store(1); break;
        case 2: screen_file_manager(); break;
        case 3: screen_settings(); break;
        }
    }

    store_stop();
    net_exit();
    amExit();
    romfsExit();
    ui_exit();
    gfxExit();
    return 0;
}
