#include <string.h>
#include <assert.h>
#include <pthread.h>
#include <unistd.h>
#include <systemd/sd-bus.h>
#include "applesmc.h"
#include "dbus_api.h"

static sd_bus *server_bus;
static volatile int server_done;
static void *client_traffic(void *arg)
{
    (void)arg;
    sd_bus *client = NULL;
    assert(sd_bus_open_system(&client) >= 0);
    for (int i=0; i<100; i++) {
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
    while (!server_done) { sd_bus_process(server_bus, NULL); sd_bus_wait(server_bus, 100000); }
    return NULL;
}

int main(void)
{
    struct applesmc smc = { .fan_cnt=2, .sensor_cnt=4, .active_sensors=1, .temp_max=61.5f };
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
    sd_bus_message_unref(reply);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "NoSuchMethod", NULL, &reply, "") < 0);
    for (int i=0; i<500; i++) {
        assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
            "org.maccontrol.Macfand1", "GetVersion", NULL, &reply, "") >= 0);
        sd_bus_message_unref(reply); reply = NULL;
    }
    sd_bus_unref(client); client = NULL;
    assert(sd_bus_open_system(&client) >= 0); /* reconnect a client after disconnect */
    pthread_t clients[4];
    for (int i=0; i<4; i++) assert(pthread_create(&clients[i], NULL, client_traffic, NULL) == 0);
    for (int i=0; i<4; i++) pthread_join(clients[i], NULL);
    sd_bus_unref(client); server_done = 1; pthread_join(thread, NULL); sd_bus_unref(service);
    return 0;
}
