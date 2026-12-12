#ifndef MACFAND_DBUS_API_H
#define MACFAND_DBUS_API_H
#include <systemd/sd-bus.h>
struct applesmc;
int macfand_bus_open(sd_bus **bus, struct applesmc *smc);
int macfand_bus_process(sd_bus *bus, uint64_t timeout_usec);
#endif
