#pragma once
#include "app.h"

void fs_join(char *out, size_t size, const char *dir, const char *name);
bool fs_exists(const char *path);
bool fs_is_dir(const char *path);
/* dir/name, or dir/name (2)... when taken. Never overwrites. */
bool fs_unique(const char *dir, const char *name, char *out, size_t size);
/* Moves from over to, keeping the old file if it cannot be done. Also works
   on the running .3dsx. */
bool fs_replace(const char *from, const char *to);
bool fs_remove_tree(const char *path);
/* Copies a file or folder with progress; false on error or cancel. */
bool fs_copy_tree(const char *from, const char *to);
uint64_t fs_free_space(void);
