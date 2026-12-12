#include <stdio.h>
#include <time.h>
#include <stdint.h>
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
        "{\"fan_count\":%d,\"sensor_count\":%d,\"active_sensors\":%d,\"temperature_max_c\":%s,\"emergency\":%s}",
        smc->fan_cnt, smc->sensor_cnt, smc->active_sensors, temp,
        smc->emergency ? "true" : "false");
    if (n < 0 || (size_t)n >= sizeof(json)) return sd_bus_reply_method_errorf(m, "org.maccontrol.Macfand1.Error.Internal", "status formatting failed");
    return sd_bus_reply_method_return(m, "s", json);
}

static int method_capabilities(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)userdata; (void)ret_error;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r < 0) return r;
    r = sd_bus_message_open_container(reply, 'a', "s");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "fan.control");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "fan.actual-rpm");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "sensor.temperature");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "thermal.emergency-override");
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(m), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int method_fans(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    struct applesmc *smc = userdata;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r < 0) return r;
    r = sd_bus_message_open_container(reply, 'a', "(iiiiibb)");
    for (int i = 0; r >= 0 && i < smc->fan_cnt; i++) {
        struct fan *f = &smc->fans[i];
        r = sd_bus_message_open_container(reply, 'r', "iiiiibb");
        if (r >= 0) r = sd_bus_message_append(reply, "iiiiibb", f->id, f->speed, f->actual_rpm,
                                               f->min_rpm, f->max_rpm, f->actual_valid, f->manual_owned);
        if (r >= 0) r = sd_bus_message_close_container(reply);
    }
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(m), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int method_sensors(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    struct applesmc *smc = userdata;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r < 0) return r;
    struct timespec now = {0};
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0) now = (struct timespec){0};
    uint64_t now_usec = (uint64_t)now.tv_sec * 1000000U + (uint64_t)now.tv_nsec / 1000U;
    r = sd_bus_message_open_container(reply, 'a', "(isdbt)");
    if (r < 0) {
        sd_bus_message_unref(reply);
        return sd_bus_reply_method_errorf(m, "org.maccontrol.Macfand1.Error.Internal", "could not build sensor reply");
    }
    for (int i = 0; r >= 0 && i < smc->sensor_cnt; i++) {
        struct sensor *s = &smc->sensors[i];
        uint64_t age = s->last_valid_usec && now_usec >= s->last_valid_usec ? now_usec - s->last_valid_usec : UINT64_MAX;
        r = sd_bus_message_open_container(reply, 'r', "isdbt");
        if (r >= 0) r = sd_bus_message_append(reply, "isdbt", s->id, s->key, (double)s->value, s->valid, age);
        if (r >= 0) r = sd_bus_message_close_container(reply);
    }
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(m), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static const sd_bus_vtable vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("GetVersion", "", "ss", method_version, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetStatus", "", "s", method_status, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetCapabilities", "", "as", method_capabilities, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetFans", "", "a(iiiiibb)", method_fans, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetSensors", "", "a(isdbt)", method_sensors, SD_BUS_VTABLE_UNPRIVILEGED),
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
    unsigned int dispatched;
    /* Bound callback work so a busy client cannot starve thermal polling. */
    for (dispatched = 0; dispatched < 32; dispatched++) {
        r = sd_bus_process(bus, NULL);
        if (r < 0) return r;
        if (r == 0) break;
    }
    /* Yield briefly when continuously busy; the monotonic control deadline is independent. */
    if (dispatched == 32 && timeout_usec > 1000) timeout_usec = 1000;
    return sd_bus_wait(bus, timeout_usec);
}
