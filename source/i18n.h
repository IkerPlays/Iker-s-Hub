#pragma once

typedef enum {
#define S(id, es, en) STR_##id,
#include "strings.def"
#undef S
    STR_COUNT
} StringId;

void i18n_set(int lang); /* 0 = es, 1 = en */
int i18n_get(void);
const char *tr(StringId id);
