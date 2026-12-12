/* FBI's "remote install" protocol (sendurls.py, servefiles.py): a PC connects
   to port 5000, sends a 4-byte big-endian length and the links, one per line,
   and waits for one byte back. */
#include "app.h"
#include "core/util.h"
#include "i18n.h"
#include "net.h"
#include "ui.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#define PORT 5000
#define MAX_PAYLOAD (32 * 1024)

static void screen(const char *address)
{
    ui_begin();
    ui_top();
    ui_title(ICON_RECEIVE, tr(STR_RECEIVE));
    ui_panel(16, 58, 368, 156);
    ui_text_wrap(30, 66, 340, 0.5f, COL_TEXT, tr(STR_RECEIVE_HELP));
    ui_text_center(200, 134, 0.95f, COL_ACCENT, address);
    ui_text_center(200, 172, 0.5f, COL_DIM, "5000");
    ui_bottom();
    ui_panel(24, 50, 272, 110);
    u64 beat = osGetTime() / 250;
    for (int i = 0; i < 3; i++)
        ui_round(128 + i * 24, 86, 16, 16, 8, (int)(beat % 3) == i ? COL_ACCENT : COL_DIM);
    ui_text_center(160, 120, 0.5f, COL_DIM, "...");
    ui_tabs(tr(STR_BACK), NULL);
    ui_end();
}

/* Reads exactly n bytes; false on error, timeout (10 s without data) or B. */
static bool read_all(int fd, void *out, size_t n, const char *address)
{
    size_t got = 0;
    u64 last = osGetTime();
    while (got < n) {
        ssize_t r = recv(fd, (char *)out + got, n - got, 0);
        if (r > 0) {
            got += (size_t)r;
            last = osGetTime();
            continue;
        }
        if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) return false;
        screen(address);
        hidScanInput();
        if (g_quit || (hidKeysDown() & KEY_B) || osGetTime() - last > 10000) return false;
    }
    return true;
}

static void handle(int client, const char *address)
{
    u32 length = 0;
    if (!read_all(client, &length, 4, address)) return;
    length = ntohl(length);
    if (!length || length > MAX_PAYLOAD) return;
    char *payload = calloc(1, length + 1);
    if (!payload || !read_all(client, payload, length, address)) {
        free(payload);
        return;
    }
    static char urls[32][URL_LEN];
    int count = 0;
    for (char *line = strtok(payload, "\r\n"); line && count < 32; line = strtok(NULL, "\r\n")) {
        /* like FBI, a link without a scheme means http */
        int n = snprintf(urls[count], URL_LEN, "%s%s", strstr(line, "://") ? "" : "http://", line);
        if (n < URL_LEN && url_is_http(urls[count])) count++;
    }

    if (count) {
        char text[600];
        size_t used = snprintf(text, sizeof(text), "%s\n", tr(STR_DOWNLOAD_Q));
        for (int i = 0; i < count && i < 4 && used < sizeof(text); i++)
            used += snprintf(text + used, sizeof(text) - used, "%.90s\n", urls[i]);
        if (count > 4 && used < sizeof(text)) snprintf(text + used, sizeof(text) - used, "+%d", count - 4);
        if (ui_confirm(tr(STR_RECEIVE), text)) {
            for (int i = 0; i < count && !g_quit; i++)
                if (!fetch_and_handle(urls[i], false)) break;
        }
    } else {
        ui_error(tr(STR_BAD_URL));
    }
    u8 ack = 0;
    send(client, &ack, 1, 0);
    free(payload);
}

void screen_receive(void)
{
    if (!net_connected()) {
        ui_error(tr(STR_NO_WIFI));
        return;
    }
    int server = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    struct sockaddr_in own = { 0 };
    own.sin_family = AF_INET;
    own.sin_port = htons(PORT);
    own.sin_addr.s_addr = gethostid();
    char address[32];
    snprintf(address, sizeof(address), "%s", inet_ntoa(own.sin_addr));

    int reuse = 1;
    if (server >= 0) setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    if (server < 0 || bind(server, (struct sockaddr *)&own, sizeof(own)) || listen(server, 2)) {
        ui_error("socket 5000");
        if (server >= 0) close(server);
        return;
    }
    fcntl(server, F_SETFL, fcntl(server, F_GETFL, 0) | O_NONBLOCK);

    while (!g_quit) {
        screen(address);
        hidScanInput();
        u32 down = hidKeysDown();
        if ((down & KEY_B) || ui_tab_touched(down) == 1) break;
        int client = accept(server, NULL, NULL);
        if (client < 0) continue;
        fcntl(client, F_SETFL, fcntl(client, F_GETFL, 0) | O_NONBLOCK);
        handle(client, address);
        close(client);
    }
    close(server);
}
