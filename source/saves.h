/* Copies of the save data of installed games. */
#pragma once
#include "app.h"

void save_backup(u64 titleId, const char *name);
void save_restore(u64 titleId, const char *name);
void save_delete_backup(u64 titleId, const char *name);
