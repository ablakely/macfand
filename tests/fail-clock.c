#define _GNU_SOURCE
#include <errno.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

int __real_clock_gettime(clockid_t clock_id, struct timespec *time);

int __wrap_clock_gettime(clockid_t clock_id, struct timespec *time)
{
    const char *failure_file = getenv("MACFAND_FAIL_CLOCK_FILE");
    if (failure_file && access(failure_file, F_OK) == 0) {
        errno = EIO;
        return -1;
    }
    return __real_clock_gettime(clock_id, time);
}
