/* Downloads from the catalog, one after another in the background. */
#pragma once
#include "app.h"
#include "core/catalog_parse.h"

typedef enum { JOB_QUEUED, JOB_ACTIVE, JOB_DOWNLOADED, JOB_FAILED } JobState;

typedef struct {
    uint32_t serial;
    char id[48], name[96], version[48], format[8];
    char skip[48];   /* see Installed */
    char url[URL_LEN];
    char path[256];  /* where the file ends up */
    uint64_t size;   /* 0 = unknown */
    uint64_t done, total;
    JobState state;
    char error[96];
    int tries;
    u64 retryAt;
} Job;

void queue_start(void); /* brings back what was left last time */
void queue_stop(void);

/* false when it cannot be queued; the reason has been shown */
bool queue_add(const Item *item, bool cia);
int queue_count(void);
bool queue_get(int index, Job *out);
/* index of the item's job, or -1 */
int queue_find(const char *id);
void queue_remove(uint32_t serial);
void queue_retry(uint32_t serial);
/* something is waiting to be downloaded or being downloaded */
bool queue_busy(void);
/* a download has finished and queue_poll has to take it in */
bool queue_pending(void);
/* Main thread only, where no screen is in the middle of anything: places the
   file and installs it. */
void queue_poll(void);
void screen_queue(void);
