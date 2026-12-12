#include <string.h>
#include <math.h>
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <systemd/sd-bus.h>
#include "applesmc.h"
#include "dbus_api.h"

static sd_bus *server_bus;
static _Atomic int server_done;

static void *client_traffic(void *arg)
{
    (void)arg;
    sd_bus *client = NULL;
    assert(sd_bus_open_system(&client) >= 0);
    for (int i=0; i<1000; i++) {
        sd_bus_message *reply = NULL;
        assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
            "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
        sd_bus_message_unref(reply);
    }
    sd_bus_unref(client);
    return NULL;
}

static void *serve(void *arg)
{
    (void)arg;
    while (!atomic_load(&server_done)) assert(macfand_bus_process(server_bus, 100000) >= 0);
    return NULL;
}

int main(void)
{
    struct fan fans[2] = {{.id=1,.speed=2100,.actual_rpm=2000,.min_rpm=1000,.max_rpm=6000,.actual_valid=true,.manual_owned=true},
                          {.id=2,.speed=3200,.actual_rpm=-1,.min_rpm=1500,.max_rpm=6500,.actual_valid=false}};
    struct sensor sensors[2] = {{.id=1,.valid=true,.value=61.5f,.last_valid_usec=1}, {.id=3,.valid=false,.value=NAN}};
    strcpy(sensors[0].key, "TCXC"); strcpy(sensors[1].key, "TG0D");
    struct applesmc smc = { .fan_cnt=2, .sensor_cnt=2, .active_sensors=1, .temp_max=61.5f,
                            .fans=fans, .sensors=sensors };
    sd_bus *service = NULL, *duplicate = NULL, *client = NULL;
    assert(macfand_bus_open(&service, &smc) >= 0);
    server_bus = service;
    pthread_t thread;
    assert(pthread_create(&thread, NULL, serve, NULL) == 0);
    assert(macfand_bus_open(&duplicate, &smc) < 0);
    assert(sd_bus_open_system(&client) >= 0);
    sd_bus_message *reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetVersion", NULL, &reply, "") >= 0);
    const char *daemon, *api;
    assert(sd_bus_message_read(reply, "ss", &daemon, &api) > 0);
    assert(daemon[0] && !strcmp(api, "1"));
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
    const char *status;
    assert(sd_bus_message_read(reply, "s", &status) > 0);
    assert(strstr(status, "\"fan_count\":2"));
    assert(strstr(status, "\"emergency\":false"));
    sd_bus_message_unref(reply); reply = NULL;

    const char *methods[] = {"GetCapabilities", "GetFans", "GetSensors"};
    const char *signatures[] = {"as", "a(iiiiibb)", "a(isdbt)"};
    for (int i=0; i<3; i++) {
        assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
            "org.maccontrol.Macfand1", methods[i], NULL, &reply, "") >= 0);
        assert(!strcmp(sd_bus_message_get_signature(reply, true), signatures[i]));
        sd_bus_message_unref(reply); reply = NULL;
    }
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetSensors", NULL, &reply, "") >= 0);
    assert(sd_bus_message_enter_container(reply, 'a', "(isdbt)") > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "isdbt") > 0);
    int sensor_id, valid;
    const char *sensor_key;
    double temperature;
    uint64_t age;
    assert(sd_bus_message_read(reply, "isdbt", &sensor_id, &sensor_key, &temperature, &valid, &age) > 0);
    assert(sensor_id == 1 && valid && age < UINT64_MAX && temperature > 61.0);
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "isdbt") > 0);
    assert(sd_bus_message_read(reply, "isdbt", &sensor_id, &sensor_key, &temperature, &valid, &age) > 0);
    assert(sensor_id == 3 && !valid && age == UINT64_MAX);
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "NoSuchMethod", NULL, &reply, "") < 0);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetVersion", NULL, &reply, "s", "unexpected") < 0);
    for (int i=0; i<2000; i++) {
        assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
            "org.maccontrol.Macfand1", "GetVersion", NULL, &reply, "") >= 0);
        sd_bus_message_unref(reply); reply = NULL;
    }
    sd_bus_unref(client); client = NULL;
    assert(sd_bus_open_system(&client) >= 0);
    pthread_t clients[4];
    for (int i=0; i<4; i++) assert(pthread_create(&clients[i], NULL, client_traffic, NULL) == 0);
    for (int i=0; i<4; i++) pthread_join(clients[i], NULL);
    sd_bus_unref(client);
    atomic_store(&server_done, 1);
    pthread_join(thread, NULL);
    sd_bus_close(service);
    sd_bus_unref(service);
    service = NULL;
    assert(macfand_bus_open(&service, &smc) >= 0); /* service reconnect and re-register */
    server_bus = service;
    atomic_store(&server_done, 0);
    assert(pthread_create(&thread, NULL, serve, NULL) == 0);
    assert(sd_bus_open_system(&client) >= 0);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetVersion", NULL, &reply, "") >= 0);
    sd_bus_message_unref(reply);
    sd_bus_unref(client);
    atomic_store(&server_done, 1);
    pthread_join(thread, NULL);
    sd_bus_unref(service);
    return 0;
}
