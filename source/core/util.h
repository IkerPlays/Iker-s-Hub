/* Portable helpers: no libctru, so they can be tested on a PC. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Compares "v1.2.3"-style versions number by number. <0, 0 or >0. */
int version_compare(const char *a, const char *b);
bool url_is_http(const char *url);
/* A safe file name from the last part of a URL; "download.bin" if none. */
void url_filename(const char *url, char *out, size_t size);
/* Replaces characters FAT does not allow. */
void sanitize_filename(char *name);
bool has_extension(const char *name, const char *ext);
/* Reads the title id and version from a CIA file. */
bool cia_read_info(const char *path, uint64_t *titleId, uint16_t *version);
