#include "app.h"
#include "config.h"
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
    ui_rect(0, 0, 400, 4, COL_ACCENT);
    ui_text_center(200, 76, 1.4f, COL_TEXT, "Iker's Hub");
    ui_text_center(200, 126, 0.55f, COL_DIM, "Iker's Studio");
    ui_text_center(200, 214, 0.45f, COL_DIM, "v" APP_VERSION);
}

static void home_row(void *ctx, int i, char *label, size_t ln, char *right, size_t rn, bool *marked)
{
    (void)ctx; (void)right; (void)rn; (void)marked;
    static const StringId names[] = { STR_GAMES, STR_APPS, STR_FILE_MANAGER, STR_SETTINGS };
    snprintf(label, ln, "%s", tr(names[i]));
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

    if (g_config.checkOnStart && net_connected()) {
        self_update(true);
        if (!g_quit) screen_startup_updates();
    }

    int sel = 0;
    while (!g_quit) {
        UiList list = { .title = "Iker's Hub", .hint = tr(STR_HINT_HOME), .count = 4, .sel = sel,
                        .row = home_row, .top = home_top };
        u32 key = ui_list_run(&list);
        sel = list.sel;
        if (key == KEY_START || key == 0) break;
        if (key != KEY_A) continue;
        switch (sel) {
        case 0: screen_store(0); break;
        case 1: screen_store(1); break;
        case 2: screen_file_manager(); break;
        case 3: screen_settings(); break;
        }
    }

    net_exit();
    amExit();
    romfsExit();
    ui_exit();
    gfxExit();
    return 0;
}
