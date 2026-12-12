#pragma once
#include "app.h"
#include "core/catalog_parse.h"

typedef struct {
    int lang;
    bool checkOnStart;
    bool deleteCia;
    bool devbuilds;
    int refresh; /* seconds between checks of the catalog; 0 = only on entering */
    int theme;
    char music[128]; /* "off", "tune:N", "sd:*" or "sd:file" */
    int musicVolume; /* 0-100 */
    bool sounds;
    char server[URL_LEN];
} Config;

extern Config g_config;

void config_load(void);
void config_save(void);

/* What has been installed from the catalog, to notice new versions. */
typedef struct {
    char id[48];
    char name[96];
    char version[48];
    char format[8];
    uint64_t titleId;
    char path[256];
    char skip[48]; /* the newer version that was turned down by choosing an older one */
} Installed;

void installed_load(void);
Installed *installed_find(const char *id);
void installed_put(const Installed *entry);
void installed_remove(const char *id);
void installed_remove_title(uint64_t titleId);
/* true when another entry's file is at path */
bool installed_path_taken(const char *path, const char *id);
/* false when the title or file is no longer on the console */
bool installed_present(const Installed *entry);

void favorites_load(void);
bool favorite_is(const char *id);
void favorite_toggle(const char *id);

/* Writes a file in one step: a temporary file, then a rename. */
bool write_file_atomic(const char *path, const char *text);
char *read_file_text(const char *path, size_t max);
