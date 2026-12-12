#ifndef MACFAND_DBUS_API_H
#define MACFAND_DBUS_API_H
#include <stdint.h>
#ifdef WITH_DBUS
#include <systemd/sd-bus.h>
#else
typedef struct sd_bus sd_bus;
#endif
struct applesmc;
int macfand_bus_open(sd_bus **bus, struct applesmc *smc);
int macfand_bus_process(sd_bus *bus, uint64_t timeout_usec);
void macfand_bus_close(sd_bus *bus);
void macfand_bus_publish_state(sd_bus *bus, const struct applesmc *smc);
#endif
