/* A tiny web server: it shows one page where files are chosen, and saves what
   it sends. Only while this screen is open, and only with the code on it. */
#include "phone.h"
#include "app.h"
#include "config.h"
#include "core/http.h"
#include "core/util.h"
#include "fsutil.h"
#include "i18n.h"
#include "install.h"
#include "net.h"
#include "ui.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PHONE_PORT
#define PHONE_PORT 8000
#endif
#ifndef RECEIVED_DIR
#define RECEIVED_DIR APP_DIR "/received"
#endif
#define HEAD_MAX 4096
#define CHUNK (32 * 1024)
#define TIMEOUT_MS 15000
#define MAX_WRONG 5

typedef struct {
    char address[32];
    char code[8];
    char last[128];  /* the file that arrived last */
    char cia[PATH_LEN];
    int files, wrong;
    int connections, requests; /* what reached the console, to see where it stops */
    char seen[48];
} Server;

static const char PAGE[] =
    "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>Iker's Hub</title><style>body{font-family:sans-serif;background:#14161f;color:#eee;max-width:420px;margin:30px auto;padding:0 16px}"
    "input,button{font-size:18px;width:100%;box-sizing:border-box;margin:8px 0;padding:12px;border-radius:10px;border:0}"
    "button{background:#6646d9;color:#fff}progress{width:100%}</style>"
    "<h1>Iker's Hub</h1><p id=t>Enviar archivos a la 3DS</p>"
    "<input id=c inputmode=numeric maxlength=4 placeholder='C\xc3\xb3" "digo de la 3DS'><input id=f type=file multiple>"
    "<button id=b>Enviar</button><progress id=p value=0 max=1></progress><p id=s></p><script>"
    "const es=navigator.language.startsWith('es');if(!es){t.textContent='Send files to the 3DS';c.placeholder='Code on the 3DS';b.textContent='Send'}"
    "b.onclick=async()=>{b.disabled=true;let ok=0;for(const x of f.files){s.textContent=x.name;"
    "const r=await new Promise(done=>{const q=new XMLHttpRequest();q.open('PUT','/upload?code='+encodeURIComponent(c.value)+'&name='+encodeURIComponent(x.name));"
    "q.upload.onprogress=e=>p.value=e.loaded/e.total;q.onload=()=>done(q.status);q.onerror=()=>done(0);q.send(x)});"
    "if(r!=200){s.textContent=r==403?(es?'C\xc3\xb3" "digo incorrecto':'Wrong code'):(es?'No se pudo enviar ':'Could not send ')+x.name;break}"
    "ok++;s.textContent=(es?'Enviados: ':'Sent: ')+ok}b.disabled=false}</script>";

static int sendError, sendSteps; /* shown on screen: where a reply stopped, if it did */

static bool send_all(int fd, const char *data, size_t n)
{
    u64 last = osGetTime();
    while (n) {
        ssize_t sent = send(fd, data, n, 0);
        if (sent > 0) {
            sendSteps++;
            data += sent;
            n -= (size_t)sent;
            last = osGetTime();
        } else if ((errno != EAGAIN && errno != EWOULDBLOCK) || osGetTime() - last > TIMEOUT_MS) {
            sendError = errno ? errno : -1;
            return false;
        } else {
            svcSleepThread(5 * 1000 * 1000LL);
        }
    }
    return true;
}

/* The console may drop what is still unsent when a socket is closed at once,
   so it is sent in one piece and the other side is given time to take it. */
static void reply(int fd, const char *status, const char *type, const char *body)
{
    static char out[4096];
    int n = snprintf(out, sizeof(out),
                     "HTTP/1.1 %s\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %u\r\n"
                     "Cache-Control: no-store\r\nConnection: close\r\n\r\n%s",
                     status, type, (unsigned)strlen(body), body);
    if (n <= 0 || n >= (int)sizeof(out) || !send_all(fd, out, (size_t)n)) return;
    shutdown(fd, SHUT_WR);
    char sink[64];
    u64 start = osGetTime();
    /* until it closes its side, or a moment has passed */
    while (osGetTime() - start < 1000) {
        ssize_t got = recv(fd, sink, sizeof(sink), 0);
        if (!got || (got < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) break;
        svcSleepThread(10 * 1000 * 1000LL);
    }
}

static void draw(const Server *s, uint64_t done, uint64_t total, const char *receiving)
{
    char line[96];
    ui_begin();
    ui_top();
    ui_title(ICON_RECEIVE, tr(STR_PHONE));
    ui_panel(16, 58, 368, 156);
    ui_text_wrap(30, 66, 340, 0.48f, COL_TEXT, tr(STR_PHONE_HELP));
    snprintf(line, sizeof(line), "http://%s:%d", s->address, PHONE_PORT);
    ui_text_center(200, 122, 0.68f, COL_ACCENT, line);
    snprintf(line, sizeof(line), "%s: %s", tr(STR_CODE), s->code);
    ui_text_center(200, 156, 0.82f, COL_TEXT, line);
    snprintf(line, sizeof(line), "%d / %d  send %d err %d  %s", s->connections, s->requests, sendSteps,
             sendError, s->seen);
    ui_text_center(200, 198, 0.38f, COL_DIM, line);
    ui_bottom();
    ui_panel(16, 30, 288, 150);
    if (receiving) {
        ui_text_fit(30, 46, 260, 0.52f, COL_TEXT, receiving);
        ui_bar(30, 90, 260, done, total);
        char a[24], b[24];
        ui_format_size(done, a, sizeof(a));
        ui_format_size(total, b, sizeof(b));
        snprintf(line, sizeof(line), "%s / %s", a, b);
        ui_text_center(160, 112, 0.48f, COL_DIM, line);
    } else if (s->files) {
        snprintf(line, sizeof(line), "%s: %d", tr(STR_RECEIVED), s->files);
        ui_text_center(160, 56, 0.6f, COL_GREEN, line);
        ui_text_fit(30, 92, 260, 0.45f, COL_TEXT, s->last);
        ui_text_center(160, 130, 0.42f, COL_DIM, "SD:/3ds/IkersHub/received/");
    } else {
        ui_text_center(160, 92, 0.52f, COL_DIM, tr(STR_WAITING));
    }
    ui_tabs(tr(STR_BACK), s->cia[0] ? tr(STR_INSTALL) : NULL);
    ui_end();
}

/* Waits a moment for data; false when the connection is over or B is pressed. */
static int receive(int fd, const Server *s, void *out, size_t size, u64 *last,
                   uint64_t done, uint64_t total, const char *name)
{
    for (;;) {
        ssize_t n = recv(fd, out, size, 0);
        if (n > 0) {
            *last = osGetTime();
            return (int)n;
        }
        if (!n || (errno != EAGAIN && errno != EWOULDBLOCK)) return -1;
        draw(s, done, total, name);
        hidScanInput();
        if (g_quit || (hidKeysDown() & KEY_B) || osGetTime() - *last > TIMEOUT_MS) return -1;
    }
}

static void upload(int client, Server *s, const HttpRequest *request, const char *extra, size_t have)
{
    char temp[PATH_LEN], path[PATH_LEN];
    mkdir(RECEIVED_DIR, 0777);
    fs_join(temp, sizeof(temp), RECEIVED_DIR, "incoming.tmp");
    if (!request->name[0] || !request->hasLength) {
        reply(client, "400 Bad Request", "text/plain", "name");
        return;
    }
    if (request->length >= 0xFFFFFFFFULL || request->length + 1024 * 1024 > fs_free_space()) {
        reply(client, "507 Insufficient Storage", "text/plain", "space");
        return;
    }
    FILE *out = fopen(temp, "wb");
    u8 *buffer = malloc(CHUNK);
    uint64_t done = have < request->length ? have : request->length;
    bool ok = out && buffer && fwrite(extra, 1, (size_t)done, out) == done;
    u64 last = osGetTime(), drawn = 0;
    net_keep_awake(true);
    while (ok && done < request->length) {
        uint64_t left = request->length - done;
        int n = receive(client, s, buffer, left < CHUNK ? (size_t)left : CHUNK, &last,
                        done, request->length, request->name);
        ok = n > 0 && fwrite(buffer, 1, (size_t)n, out) == (size_t)n;
        if (ok) done += (uint64_t)n;
        if (osGetTime() - drawn > 100) {
            drawn = osGetTime();
            draw(s, done, request->length, request->name);
            hidScanInput();
            if (g_quit || (hidKeysDown() & KEY_B)) ok = false;
        }
    }
    net_keep_awake(false);
    if (out && fclose(out)) ok = false;
    free(buffer);
    /* never over a file that is already there */
    ok = ok && fs_unique(RECEIVED_DIR, request->name, path, sizeof(path)) && !rename(temp, path);
    if (!ok) {
        remove(temp);
        reply(client, "500 Internal Server Error", "text/plain", "failed");
        return;
    }
    s->files++;
    snprintf(s->last, sizeof(s->last), "%s", request->name);
    if (has_extension(path, ".cia")) snprintf(s->cia, sizeof(s->cia), "%s", path);
    reply(client, "200 OK", "text/plain", "ok");
}

/* One request that has arrived whole, up to the empty line. */
static void serve(int client, Server *s, char *head, size_t used, char *end)
{
    HttpRequest request;
    *end = 0;
    s->requests++;
    snprintf(s->seen, sizeof(s->seen), "%.40s", head);
    for (char *c = s->seen; *c; c++)
        if (*c == '\r' || *c == '\n') *c = 0;
    if (!http_parse(head, &request)) {
        reply(client, "400 Bad Request", "text/plain", "request");
    } else if (!strcmp(request.method, "GET") && !strcmp(request.path, "/")) {
        reply(client, "200 OK", "text/html", PAGE);
    } else if (!strcmp(request.method, "PUT") && !strcmp(request.path, "/upload")) {
        if (strcmp(request.code, s->code)) {
            s->wrong++;
            reply(client, "403 Forbidden", "text/plain", "code");
        } else {
            const char *body = end + 4;
            upload(client, s, &request, body, (size_t)(head + used - body));
        }
    } else {
        /* favicon and the like */
        reply(client, "404 Not Found", "text/plain", "?");
    }
}

/* Browsers open a second connection that says nothing for a while (and may
   never use it), so several are kept at once and none is waited for. */
#define CLIENTS 8
#define IDLE_MS 20000

typedef struct {
    int fd;
    size_t used;
    u64 last;
    char head[HEAD_MAX + 1];
} Client;

static void drop(Client *c)
{
    if (c->fd >= 0) close(c->fd);
    c->fd = -1;
}

static void pump(Client *c, Server *s)
{
    ssize_t n = recv(c->fd, c->head + c->used, HEAD_MAX - c->used, 0);
    if (n > 0) {
        c->used += (size_t)n;
        c->last = osGetTime();
        c->head[c->used] = 0;
        char *end = strstr(c->head, "\r\n\r\n");
        if (end) {
            serve(c->fd, s, c->head, c->used, end);
            drop(c);
        } else if (c->used >= HEAD_MAX) {
            drop(c);
        }
    } else if (!n || (errno != EAGAIN && errno != EWOULDBLOCK)) {
        drop(c);
    } else if (osGetTime() - c->last > IDLE_MS) {
        drop(c);
    }
}

void screen_phone(void)
{
    if (!net_connected()) {
        ui_error(tr(STR_NO_WIFI));
        return;
    }
    Server s = { 0 };
    int server = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    struct sockaddr_in own = { 0 };
    own.sin_family = AF_INET;
    own.sin_port = htons(PHONE_PORT);
    own.sin_addr.s_addr = gethostid();
    snprintf(s.address, sizeof(s.address), "%s", inet_ntoa(own.sin_addr));
    snprintf(s.code, sizeof(s.code), "%04u", (unsigned)((svcGetSystemTick() >> 4) % 10000));

    int reuse = 1;
    if (server >= 0) setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    if (server < 0 || bind(server, (struct sockaddr *)&own, sizeof(own)) || listen(server, 4)) {
        ui_error("socket 8000");
        if (server >= 0) close(server);
        return;
    }
    fcntl(server, F_SETFL, fcntl(server, F_GETFL, 0) | O_NONBLOCK);

    static Client clients[CLIENTS];
    for (int i = 0; i < CLIENTS; i++) clients[i].fd = -1;

    while (!g_quit) {
        draw(&s, 0, 0, NULL);
        hidScanInput();
        u32 down = hidKeysDown();
        int tab = ui_tab_touched(down);
        if ((down & KEY_B) || tab == 1) break;
        if (s.cia[0] && ((down & KEY_Y) || tab == 2)) {
            if (install_cia(s.cia, NULL)) {
                if (g_config.deleteCia) remove(s.cia);
                ui_message(tr(STR_INSTALL), tr(STR_DONE));
            }
            s.cia[0] = 0;
            continue;
        }
        if (s.wrong >= MAX_WRONG) {
            /* someone is guessing */
            ui_error(tr(STR_TOO_MANY));
            break;
        }
        int client;
        while ((client = accept(server, NULL, NULL)) >= 0) {
            int free = -1;
            for (int i = 0; i < CLIENTS && free < 0; i++)
                if (clients[i].fd < 0) free = i;
            if (free < 0) {
                close(client);
                continue;
            }
            fcntl(client, F_SETFL, fcntl(client, F_GETFL, 0) | O_NONBLOCK);
            clients[free] = (Client){ .fd = client, .last = osGetTime() };
            s.connections++;
        }
        for (int i = 0; i < CLIENTS; i++)
            if (clients[i].fd >= 0) pump(&clients[i], &s);
        svcSleepThread(10 * 1000 * 1000LL);
    }
    for (int i = 0; i < CLIENTS; i++) drop(&clients[i]);
    close(server);
}
