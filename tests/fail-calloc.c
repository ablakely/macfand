#include <stddef.h>
#include <limits.h>
#include <stdlib.h>

void *__real_calloc(size_t count, size_t size);

static unsigned calls;
static unsigned fail_at;

void test_fail_calloc_on(unsigned nth_call)
{
    calls = 0;
    fail_at = nth_call;
}

void test_fail_calloc_off(void)
{
    calls = 0;
    fail_at = 0;
}

void *__wrap_calloc(size_t count, size_t size)
{
    if (!fail_at) {
        const char *value = getenv("MACFAND_FAIL_CALLOC_AT");
        if (value && *value) {
            char *end = NULL;
            unsigned long parsed = strtoul(value, &end, 10);
            if (end && !*end && parsed <= UINT_MAX) fail_at = (unsigned)parsed;
        }
    }
    calls++;
    if (fail_at && calls == fail_at) return NULL;
    return __real_calloc(count, size);
}
