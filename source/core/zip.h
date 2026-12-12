/* Minimal ZIP extraction (stored and deflate). Portable. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Return true to cancel. */
typedef bool (*ZipProgress)(void *ctx, const char *name, uint64_t done, uint64_t total);

bool zip_extract(const char *zipPath, const char *destDir, ZipProgress progress, void *ctx,
                 char *error, size_t errorSize);
