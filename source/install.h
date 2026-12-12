#pragma once
#include "app.h"

/* Installs a CIA from the SD card, showing progress and errors itself.
   *titleId receives the installed title. */
bool install_cia(const char *path, uint64_t *titleId);
bool is_own_title(uint64_t titleId);
