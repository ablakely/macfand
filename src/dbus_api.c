#include <stdio.h>
#include <systemd/sd-bus.h>
#include "applesmc.h"
#include "dbus_api.h"

#define BUS_NAME "org.maccontrol.Macfand1"
#define OBJECT_PATH "/org/maccontrol/Macfand1"
#define INTERFACE "org.maccontrol.Macfand1"

static int method_version(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)userdata; (void)ret_error;
    return sd_bus_reply_method_return(m, "ss", "1.1.0b", "1");
}

static int method_status(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    const struct applesmc *smc = userdata;
    char json[256], temp[32];
    if (smc->active_sensors) snprintf(temp, sizeof(temp), "%.2f", smc->temp_max);
    else snprintf(temp, sizeof(temp), "null");
    int n = snprintf(json, sizeof(json),
        "{\"fan_count\":%d,\"sensor_count\":%d,\"active_sensors\":%d,\"temperature_max_c\":%s}",
        smc->fan_cnt, smc->sensor_cnt, smc->active_sensors, temp);
    if (n < 0 || (size_t)n >= sizeof(json)) return sd_bus_reply_method_errorf(m, "org.maccontrol.Macfand1.Error.Internal", "status formatting failed");
    return sd_bus_reply_method_return(m, "s", json);
}

static const sd_bus_vtable vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("GetVersion", "", "ss", method_version, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetStatus", "", "s", method_status, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

int macfand_bus_open(sd_bus **bus, struct applesmc *smc)
{
    int r = sd_bus_open_system(bus);
    if (r < 0) return r;
    r = sd_bus_add_object_vtable(*bus, NULL, OBJECT_PATH, INTERFACE, vtable, smc);
    if (r < 0) { sd_bus_unref(*bus); *bus = NULL; return r; }
    r = sd_bus_request_name(*bus, BUS_NAME, 0);
    if (r < 0) { sd_bus_unref(*bus); *bus = NULL; return r; }
    return r;
}

int macfand_bus_process(sd_bus *bus, uint64_t timeout_usec)
{
    int r;
    /* Bound callback work so a busy client cannot starve thermal polling. */
    for (unsigned int dispatched = 0; dispatched < 32; dispatched++) {
        r = sd_bus_process(bus, NULL);
        if (r < 0) return r;
        if (r == 0) break;
    }
    return sd_bus_wait(bus, timeout_usec);
}
