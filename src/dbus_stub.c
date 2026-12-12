#include <stddef.h>
#include "dbus_api.h"

int macfand_bus_open(sd_bus **bus, struct applesmc *smc)
{
    (void)smc;
    if (bus) *bus = NULL;
    return -1;
}

int macfand_bus_process(sd_bus *bus, uint64_t timeout_usec)
{
    (void)bus;
    (void)timeout_usec;
    return -1;
}

void macfand_bus_close(sd_bus *bus)
{
    (void)bus;
}

void macfand_bus_publish_state(sd_bus *bus, const struct applesmc *smc)
{
    (void)bus;
    (void)smc;
}
