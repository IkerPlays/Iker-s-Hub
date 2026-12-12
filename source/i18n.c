#include "i18n.h"

static const char *const table[2][STR_COUNT] = {
    {
#define S(id, es, en) es,
#include "strings.def"
#undef S
    },
    {
#define S(id, es, en) en,
#include "strings.def"
#undef S
    },
};

static int current = 0;

void i18n_set(int lang)
{
    current = lang == 1 ? 1 : 0;
}

int i18n_get(void)
{
    return current;
}

const char *tr(StringId id)
{
    return table[current][id];
}
