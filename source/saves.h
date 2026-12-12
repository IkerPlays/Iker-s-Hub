/* Copies of the save data of installed games. */
#pragma once
#include "app.h"

void save_backup(u64 titleId, const char *name);
/* A silent copy before something that could lose the save.
   1 copied, 0 there is none, -1 it could not be copied. */
int save_keep(u64 titleId, const char *suffix);
void save_restore(u64 titleId, const char *name);
void save_delete_backup(u64 titleId, const char *name);

/* Extra data: a second place where many games keep their progress. It has no
   commit, so what is there is always copied first and put back if it fails. */
void extdata_backup(u64 titleId, const char *name);
void extdata_restore(u64 titleId, const char *name);
void extdata_delete_backup(u64 titleId, const char *name);
