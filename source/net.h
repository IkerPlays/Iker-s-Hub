#pragma once
#include "app.h"

bool net_init(void);
void net_exit(void);
bool net_connected(void);

/* true while something that goes first is using or waiting for the network. */
bool net_busy(void);
/* Keeps the console awake while there is a transfer or an install. Counted. */
void net_keep_awake(bool on);

/* For background threads: no interface, and they give way (interrupted) when
   the app needs the network or is closing. size may be NULL. */
bool net_fetch_quiet(const char *url, char **out, size_t *size, bool *interrupted);

/* For something asked for again and again (the catalog): the connection stays
   open, and nothing is sent back while the tag still matches. tag goes in with
   the one already known ("" = none) and comes out with the new one. One thread
   at a time. */
typedef enum { FETCH_FAILED, FETCH_INTERRUPTED, FETCH_SAME, FETCH_NEW } FetchResult;
FetchResult net_fetch_tagged(const char *url, char *tag, size_t tagSize, char **out);
/* An empty POST whose answer does not matter. */
void net_post_quiet(const char *url);

typedef enum { NET_OK, NET_INTERRUPTED, NET_RETRY, NET_FAILED } NetResult;

/* Downloads url into the file part, going on from what is already there. It
   also gives way to net_fetch_quiet. expected = 0 when the size is unknown. */
NetResult net_resume_quiet(const char *url, const char *part, uint64_t expected,
                           bool (*cancelled)(void), void (*progress)(uint64_t done, uint64_t total),
                           char *error, size_t errorSize);
/* Removes a partial download. */
void net_discard(const char *part);

/* Makes every background transfer stop, before joining its thread. */
void net_stop_background(void);

/* Both show progress and can be cancelled with B. A download cut by the network
   is resumed the next time the same link is asked for. */
bool net_get_text(const char *url, const char *title, char **out, char *error, size_t errorSize);
/* serverName receives the Content-Disposition file name, or "". */
bool net_download(const char *url, const char *path, const char *label, char *serverName,
                  size_t serverNameSize, char *error, size_t errorSize);
