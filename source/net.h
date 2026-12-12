#pragma once
#include "app.h"

bool net_init(void);
void net_exit(void);
bool net_connected(void);

/* Both show progress and can be cancelled with B. */
bool net_get_text(const char *url, const char *title, char **out, char *error, size_t errorSize);
/* serverName receives the Content-Disposition file name, or "". */
bool net_download(const char *url, const char *path, const char *label, char *serverName,
                  size_t serverNameSize, char *error, size_t errorSize);
