#include <string.h>
#include <math.h>
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>
#include <systemd/sd-bus.h>
#include "applesmc.h"
#include "dbus_api.h"

static sd_bus *server_bus;
static _Atomic int server_done;
static _Atomic int polkit_authorized = 1;
static _Atomic int polkit_delay_us;
static _Atomic int polkit_calls;

static int check_authorization(sd_bus_message *m, void *userdata, sd_bus_error *error)
{
    (void)userdata; (void)error;
    assert(!strcmp(sd_bus_message_get_signature(m, true), "(sa{sv})sa{ss}us"));
    atomic_fetch_add(&polkit_calls, 1);
    int delay = atomic_load(&polkit_delay_us);
    if (delay) usleep((useconds_t)delay);
    sd_bus_message *reply = NULL;
    assert(sd_bus_message_new_method_return(m, &reply) >= 0);
    assert(sd_bus_message_open_container(reply, 'r', "bba{ss}") >= 0);
    assert(sd_bus_message_append(reply, "bb", atomic_load(&polkit_authorized), 0) >= 0);
    assert(sd_bus_message_open_container(reply, 'a', "{ss}") >= 0);
    assert(sd_bus_message_close_container(reply) >= 0);
    assert(sd_bus_message_close_container(reply) >= 0);
    int r = sd_bus_send(server_bus, reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static const sd_bus_vtable polkit_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("CheckAuthorization", "(sa{sv})sa{ss}us", "(bba{ss})",
                  check_authorization, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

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
    struct fan fans[2] = {{.id=1,.speed=2100,.actual_rpm=2000,.min_rpm=1000,.max_rpm=6000,.actual_valid=true,.manual_owned=false},
                          {.id=2,.speed=3200,.actual_rpm=-1,.min_rpm=1500,.max_rpm=6500,.actual_valid=false}};
    struct sensor sensors[2] = {{.id=1,.valid=true,.value=61.5f,.last_valid_usec=1}, {.id=3,.valid=false,.value=NAN}};
    strcpy(sensors[0].key, "TCXC"); strcpy(sensors[1].key, "TG0D");
    struct applesmc smc = { .fan_cnt=2, .sensor_cnt=2, .active_sensors=1, .temp_max=61.5f,
                            .fans=fans, .sensors=sensors };
    sd_bus *service = NULL, *duplicate = NULL, *client = NULL;
    assert(macfand_bus_open(&service, &smc) >= 0);
    server_bus = service;
    assert(sd_bus_add_object_vtable(server_bus, NULL, "/org/freedesktop/PolicyKit1/Authority",
                                    "org.freedesktop.PolicyKit1.Authority", polkit_vtable, NULL) >= 0);
    assert(sd_bus_request_name(server_bus, "org.freedesktop.PolicyKit1", 0) >= 0);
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
        "org.maccontrol.Macfand1", "GetProfiles", NULL, &reply, "") >= 0);
    assert(!strcmp(sd_bus_message_get_signature(reply, true), "as"));
    assert(sd_bus_message_enter_container(reply, 'a', "s") > 0);
    const char *profile_name;
    assert(sd_bus_message_read(reply, "s", &profile_name) > 0 && !strcmp(profile_name, "configured"));
    assert(sd_bus_message_read(reply, "s", &profile_name) > 0 && !strcmp(profile_name, "apple-automatic"));
    assert(sd_bus_message_exit_container(reply) > 0);
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "unsupported") < 0);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "i", 42) < 0);
    atomic_store(&polkit_authorized, 0);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "apple-automatic") < 0);
    atomic_store(&polkit_authorized, 1);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "apple-automatic") >= 0);
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
    assert(sd_bus_message_read(reply, "s", &status) > 0);
    assert(strstr(status, "\"profile\":\"apple-automatic\""));
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "configured") >= 0);
    sd_bus_message_unref(reply); reply = NULL;

    /* Disconnect while policy evaluation is pending: no later mutation is allowed. */
    sd_bus *abandoned = NULL;
    sd_bus_message *request = NULL;
    assert(sd_bus_open_system(&abandoned) >= 0);
    assert(sd_bus_message_new_method_call(abandoned, &request, "org.maccontrol.Macfand1",
        "/org/maccontrol/Macfand1", "org.maccontrol.Macfand1", "SetProfile") >= 0);
    assert(sd_bus_message_append(request, "s", "apple-automatic") >= 0);
    assert(sd_bus_call_async(abandoned, NULL, request, NULL, NULL, 30ULL * 1000000ULL) >= 0);
    assert(sd_bus_flush(abandoned) >= 0);
    sd_bus_message_unref(request);
    sd_bus_close(abandoned);
    sd_bus_unref(abandoned);
    atomic_store(&polkit_delay_us, 200000);
    int prior_policy_calls = atomic_load(&polkit_calls);
    for (int i = 0; i < 100 && atomic_load(&polkit_calls) == prior_policy_calls; i++)
        nanosleep(&(struct timespec){.tv_nsec=10000000}, NULL);
    assert(atomic_load(&polkit_calls) > prior_policy_calls);
    nanosleep(&(struct timespec){.tv_nsec=400000000}, NULL);
    atomic_store(&polkit_delay_us, 0);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
    assert(sd_bus_message_read(reply, "s", &status) > 0);
    assert(strstr(status, "\"profile\":\"configured\""));
    sd_bus_message_unref(reply); reply = NULL;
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
    macfand_bus_close(service);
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
