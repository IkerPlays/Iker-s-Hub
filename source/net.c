#include "net.h"
#include "core/util.h"
#include "i18n.h"
#include "ui.h"

#include <curl/curl.h>
#include <malloc.h>
#include <strings.h>

#define SOC_ALIGN 0x1000
#define SOC_SIZE  0x100000
#define TEXT_MAX  (4 * 1024 * 1024)

static u32 *socBuffer;
static bool ready, socReady, sslReady;
/* one transfer at a time: the TLS library is not set up for more */
static LightLock netLock;
static int waiting; /* transfers with interface that want the network */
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

void net_exit(void)
{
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
    char *serverName;
    size_t serverNameSize;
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
    t->length += t->file ? 0 : n;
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
    t->done = (uint64_t)now;
    t->total = total > 0 ? (uint64_t)total : 0;
    return 0;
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

static bool perform(const char *url, Transfer *t, char *error, size_t errorSize)
{
    if (!ready || !net_connected()) {
        snprintf(error, errorSize, "%s", tr(STR_NO_WIFI));
        return false;
    }
    CURL *curl = curl_easy_init();
    CURLM *multi = curl_multi_init();
    if (!curl || !multi) {
        if (curl) curl_easy_cleanup(curl);
        if (multi) curl_multi_cleanup(multi);
        snprintf(error, errorSize, "curl");
        return false;
    }
    char detail[CURL_ERROR_SIZE] = "";
    configure(curl, url, t, detail);
    __atomic_add_fetch(&waiting, 1, __ATOMIC_SEQ_CST);
    LightLock_Lock(&netLock);
    curl_multi_add_handle(multi, curl);

    /* closing the lid must not cut the connection */
    aptSetSleepAllowed(false);
    ui_progress_begin();
    CURLcode result = CURLE_FAILED_INIT;
    bool cancelled = false;
    for (;;) {
        int running = 0;
        if (curl_multi_perform(multi, &running) != CURLM_OK) break;
        CURLMsg *message;
        int left;
        while ((message = curl_multi_info_read(multi, &left)))
            if (message->msg == CURLMSG_DONE) result = message->data.result;
        if (!running) break;
        if (ui_progress(t->title, t->label, t->done, t->total)) {
            cancelled = true;
            break;
        }
        curl_multi_wait(multi, NULL, 0, 30, NULL);
    }
    curl_multi_remove_handle(multi, curl);
    curl_easy_cleanup(curl);
    curl_multi_cleanup(multi);
    aptSetSleepAllowed(true);
    LightLock_Unlock(&netLock);
    __atomic_sub_fetch(&waiting, 1, __ATOMIC_SEQ_CST);

    if (cancelled) {
        snprintf(error, errorSize, "%s", tr(STR_CANCELLED));
        return false;
    }
    if (result != CURLE_OK) {
        snprintf(error, errorSize, "%s", detail[0] ? detail : curl_easy_strerror(result));
        return false;
    }
    return true;
}

static bool give_way(void)
{
    return __atomic_load_n(&waiting, __ATOMIC_SEQ_CST) > 0 || __atomic_load_n(&stopping, __ATOMIC_SEQ_CST);
}

static int on_quiet_progress(void *user, curl_off_t total, curl_off_t now, curl_off_t ut, curl_off_t un)
{
    (void)user; (void)total; (void)now; (void)ut; (void)un;
    return give_way();
}

void net_stop_background(void)
{
    __atomic_store_n(&stopping, true, __ATOMIC_SEQ_CST);
}

bool net_fetch_quiet(const char *url, char **out, bool *interrupted)
{
    Transfer t = { 0 };
    char detail[CURL_ERROR_SIZE] = "";
    *out = NULL;
    *interrupted = false;
    if (!ready) return false;
    CURL *curl = curl_easy_init();
    if (!curl) return false;
    configure(curl, url, &t, detail);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_quiet_progress);
    LightLock_Lock(&netLock);
    CURLcode result = give_way() ? CURLE_ABORTED_BY_CALLBACK : curl_easy_perform(curl);
    LightLock_Unlock(&netLock);
    curl_easy_cleanup(curl);
    *interrupted = result == CURLE_ABORTED_BY_CALLBACK;
    if (result != CURLE_OK || !t.text) {
        free(t.text);
        return false;
    }
    *out = t.text;
    return true;
}

bool net_get_text(const char *url, const char *title, char **out, char *error, size_t errorSize)
{
    Transfer t = { .title = title, .label = url };
    *out = NULL;
    if (!perform(url, &t, error, errorSize) || !t.text) {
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
    t.file = fopen(part, "wb");
    if (!t.file) {
        snprintf(error, errorSize, "%s", part);
        return false;
    }
    setvbuf(t.file, NULL, _IOFBF, 256 * 1024);
    bool ok = perform(url, &t, error, errorSize);
    if (fclose(t.file) && ok) {
        snprintf(error, errorSize, "SD");
        ok = false;
    }
    if (ok) {
        remove(path);
        if (rename(part, path)) {
            snprintf(error, errorSize, "%s", path);
            ok = false;
        }
    }
    if (!ok) remove(part);
    return ok;
}
