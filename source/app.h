#pragma once
#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif
#ifndef DEFAULT_SERVER
#define DEFAULT_SERVER "https://ikershub.netlify.app"
#endif

#define APP_REPO      "IkerPlays/Iker-s-Hub"
#define APP_DIR       "sdmc:/3ds/IkersHub"
#define DOWNLOAD_DIR  APP_DIR "/downloads"
#define CONFIG_PATH   APP_DIR "/config.json"
#define INSTALLED_PATH APP_DIR "/installed.json"
#define FAVORITES_PATH APP_DIR "/favorites.json"
#define CA_BUNDLE     "romfs:/cacert.pem"
#define PATH_LEN      1024
#define URL_LEN       768

/* Where the .3dsx is running from, "" for a CIA. */
extern char g_selfPath[256];

/* Set when the system asks the app to close. Every screen loop checks it. */
extern bool g_quit;

/* screens */
void screen_store(int type);             /* 0 = games, 1 = apps */
void screen_file_manager(void);
void screen_browser(const char *start);
void screen_titles(void);
void screen_qr(void);
void screen_receive(void);
void screen_settings(void);
void screen_startup_updates(void);

/* The catalog is refreshed in the background (store.c). */
void store_start(void);            /* loads the saved copy and asks for a new one */
void store_refresh(bool announce); /* announce = show the pop-up when it arrives */
bool store_home_idle(void *ctx);   /* true when store_home has something to do */
void store_home(void);
void store_stop(void);
/* The pick of the week: its name, or NULL; and its page. */
const char *store_featured(void);
void screen_featured(void);
/* true when the link was a page of the catalog, and it has been shown */
bool store_open_link(const char *url);
void self_update(bool quiet);

/* The same check in the background, when the app starts (updater.c). */
void update_check_start(void);
bool update_check_ready(void);   /* update_check_poll has something to do */
void update_check_poll(void);    /* main thread: asks about the new version */
void update_check_stop(void);

/* Downloads a link typed, scanned or received, then installs it if it is a CIA.
   ask: confirm before installing. */
bool fetch_and_handle(const char *url, bool ask);
