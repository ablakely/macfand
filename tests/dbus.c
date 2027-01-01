#define _GNU_SOURCE
#define _XOPEN_SOURCE 700
#include <string.h>
#include <math.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <signal.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/stat.h>
#include <systemd/sd-bus.h>
#include "applesmc.h"
#include "dbus_api.h"
#include "util.h"

#ifndef MACFAND_VERSION
#define MACFAND_VERSION "unknown"
#endif

static sd_bus *server_bus;
static _Atomic int server_done;
static _Atomic int polkit_authorized = 1;
static _Atomic int polkit_delay_us;
static _Atomic int polkit_calls;
static _Atomic int polkit_hold;
static _Atomic int release_policy_calls;
static _Atomic int deferred_policy_count_public;
static _Atomic int thermal_state_signals;
static _Atomic int emergency_state_signals;
static _Atomic int healthy_state_signals;
static _Atomic int fan_fault_signals;
static _Atomic int fault_diagnostic_active;
static _Atomic int fault_diagnostic_restore;
static _Atomic int fault_diagnostic_recovered;
static _Atomic int polkit_emergency_mode;
static volatile sig_atomic_t reload_signal_seen;
static sd_bus_message *deferred_policy_calls[8];
static int deferred_policy_count;

static void test_reload_signal(int sig)
{
    if (sig == SIGHUP) reload_signal_seen++;
}

static int send_policy_reply(sd_bus_message *m)
{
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

static void release_deferred_policy(void)
{
    if (!atomic_exchange(&release_policy_calls, 0)) return;
    for (int i = 0; i < deferred_policy_count; i++) {
        assert(send_policy_reply(deferred_policy_calls[i]) >= 0);
        sd_bus_message_unref(deferred_policy_calls[i]);
    }
    deferred_policy_count = 0;
    atomic_store(&deferred_policy_count_public, 0);
}

struct profile_reply_tracker {
    _Atomic int replies;
    _Atomic int busy_errors;
    _Atomic int unavailable_errors;
};

static int profile_reply(sd_bus_message *reply, void *userdata, sd_bus_error *error)
{
    (void)error;
    struct profile_reply_tracker *tracker = userdata;
    const sd_bus_error *method_error = sd_bus_message_get_error(reply);
    if (method_error && method_error->name &&
        !strcmp(method_error->name, "org.maccontrol.Macfand1.Error.Busy"))
        atomic_fetch_add(&tracker->busy_errors, 1);
    if (method_error && method_error->name &&
        !strcmp(method_error->name, "org.maccontrol.Macfand1.Error.AuthorizationUnavailable"))
        atomic_fetch_add(&tracker->unavailable_errors, 1);
    atomic_fetch_add(&tracker->replies, 1);
    return 0;
}

static int thermal_state_changed(sd_bus_message *message, void *userdata, sd_bus_error *error)
{
    (void)userdata; (void)error;
    int emergency;
    const char *health, *profile;
    assert(sd_bus_message_read(message, "bss", &emergency, &health, &profile) > 0);
    assert(health && profile);
    if (emergency && !strcmp(health, "emergency")) atomic_fetch_add(&emergency_state_signals, 1);
    if (!emergency && !strcmp(health, "healthy")) atomic_fetch_add(&healthy_state_signals, 1);
    if (!strcmp(health, "fan-control-fault")) atomic_fetch_add(&fan_fault_signals, 1);
    atomic_fetch_add(&thermal_state_signals, 1);
    return 0;
}

static int thermal_fault_changed(sd_bus_message *message, void *userdata, sd_bus_error *error)
{
    (void)userdata; (void)error;
    int active, fan_id;
    const char *reason;
    assert(sd_bus_message_read(message, "bis", &active, &fan_id, &reason) > 0);
    if (active) {
        assert(fan_id == 1);
        if (!strcmp(reason, "target-write")) atomic_fetch_add(&fault_diagnostic_active, 1);
        else if (!strcmp(reason, "firmware-restore")) atomic_fetch_add(&fault_diagnostic_restore, 1);
        else assert(0 && "unexpected stable control fault reason");
    } else {
        assert(fan_id == 0 && !strcmp(reason, "none"));
        atomic_fetch_add(&fault_diagnostic_recovered, 1);
    }
    return 0;
}

static int check_authorization(sd_bus_message *m, void *userdata, sd_bus_error *error)
{
    (void)error;
    int emergency_mode = atomic_load(&polkit_emergency_mode);
    struct applesmc *smc = userdata;
    if (emergency_mode == 1) smc->emergency = true;
    if (emergency_mode == 2) smc->emergency = false;
    if (emergency_mode == 3) {
        smc->control_fault = true;
        smc->control_fault_reason = MACFAND_FAULT_TARGET_WRITE;
        smc->control_fault_fan_id = 1;
    }
    if (emergency_mode == 4) {
        smc->control_fault = false;
        smc->control_fault_reason = MACFAND_FAULT_NONE;
        smc->control_fault_fan_id = 0;
    }
    assert(!strcmp(sd_bus_message_get_signature(m, true), "(sa{sv})sa{ss}us"));
    /* Verify the daemon asks PolicyKit about this exact D-Bus caller and
     * action, rather than authorizing a process identity or another action. */
    const char *subject_kind = NULL, *entry_key = NULL, *subject_name = NULL;
    const char *action = NULL, *cancel_id = NULL;
    uint32_t flags = 0;
    assert(sd_bus_message_enter_container(m, 'r', "sa{sv}") > 0);
    assert(sd_bus_message_read(m, "s", &subject_kind) > 0);
    assert(!strcmp(subject_kind, "system-bus-name"));
    assert(sd_bus_message_enter_container(m, 'a', "{sv}") > 0);
    assert(sd_bus_message_enter_container(m, 'e', "sv") > 0);
    assert(sd_bus_message_read(m, "s", &entry_key) > 0);
    assert(!strcmp(entry_key, "name"));
    assert(sd_bus_message_enter_container(m, 'v', "s") > 0);
    assert(sd_bus_message_read(m, "s", &subject_name) > 0);
    assert(subject_name && subject_name[0] == ':');
    assert(sd_bus_message_exit_container(m) > 0);
    assert(sd_bus_message_exit_container(m) > 0);
    assert(sd_bus_message_exit_container(m) > 0);
    assert(sd_bus_message_exit_container(m) > 0);
    assert(sd_bus_message_read(m, "s", &action) > 0);
    assert(!strcmp(action, "org.maccontrol.macfand.manage"));
    const char *detail_key = NULL, *detail_value = NULL;
    assert(sd_bus_message_enter_container(m, 'a', "{ss}") > 0);
    assert(sd_bus_message_read(m, "{ss}", &detail_key, &detail_value) == 0);
    assert(sd_bus_message_exit_container(m) > 0);
    assert(sd_bus_message_read(m, "us", &flags, &cancel_id) > 0);
    assert(flags == 1 && cancel_id && !cancel_id[0]);
    atomic_fetch_add(&polkit_calls, 1);
    int delay = atomic_load(&polkit_delay_us);
    if (delay) usleep((useconds_t)delay);
    if (atomic_load(&polkit_hold)) {
        assert(deferred_policy_count < 8);
        deferred_policy_calls[deferred_policy_count++] = sd_bus_message_ref(m);
        atomic_store(&deferred_policy_count_public, deferred_policy_count);
        return 1;
    }
    return send_policy_reply(m);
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
    while (!atomic_load(&server_done)) {
        assert(macfand_bus_process(server_bus, 100000) >= 0);
        release_deferred_policy();
    }
    return NULL;
}

int main(void)
{
    assert(signal(SIGHUP, test_reload_signal) != SIG_ERR);
    char fixture_dir[] = "/tmp/macfand-dbus-XXXXXX";
    assert(mkdtemp(fixture_dir));
    char fan_mode_path[PATH_MAX], fan_mode_failure[PATH_MAX];
    snprintf(fan_mode_path, sizeof(fan_mode_path), "%s/pwm1_enable", fixture_dir);
    snprintf(fan_mode_failure, sizeof(fan_mode_failure), "%s/unwritable", fixture_dir);
    char device_name_path[PATH_MAX];
    snprintf(device_name_path, sizeof(device_name_path), "%s/name", fixture_dir);
    FILE *device_name_file = fopen(device_name_path, "w");
    assert(device_name_file && fputs("applesmc\n", device_name_file) >= 0 && fclose(device_name_file) == 0);
    FILE *fan_mode_file = fopen(fan_mode_path, "w");
    assert(fan_mode_file && fputs("1\n", fan_mode_file) >= 0 && fclose(fan_mode_file) == 0);
    struct fan fans[2] = {{.id=1,.speed=2100,.actual_rpm=2000,.min_rpm=1000,.max_rpm=6000,.actual_valid=true,.actual_last_valid_usec=1,.manual_owned=false},
                          {.id=2,.speed=3200,.actual_rpm=-1,.min_rpm=1500,.max_rpm=6500,.actual_valid=false}};
    fans[0].sensor_key_count = 2;
    strcpy(fans[0].sensor_keys[0], "TCXC");
    strcpy(fans[0].sensor_keys[1], "TG0D");
    fans[0].sensor_key_valid[0] = true;
    static struct sensor sensors[105] = {{.id=1,.valid=true,.value=61.5f,.last_valid_usec=1},
        {.id=3,.valid=false,.value=NAN,.last_valid_usec=1}, {.id=4,.valid=false,.value=NAN},
        {.id=0,.valid=true,.value=25.5f,.last_valid_usec=1,.power_supply_sensor=true}};
    strcpy(sensors[0].key, "TCXC"); strcpy(sensors[1].key, "TG0D");
    strcpy(sensors[3].key, "power_supply:BAT0:temp");
    for (int i = 4; i < 105; i++) {
        sensors[i].id = 1000 + i;
        snprintf(sensors[i].key, sizeof(sensors[i].key), "S%d", i);
        sensors[i].value = NAN;
    }
    struct applesmc smc = { .fan_cnt=2, .sensor_cnt=105, .active_sensors=2, .temp_max=61.5f,
                            .emergency_temp=90,
                            .observation_usec=1, .observation_time_valid=true,
                            .detected_model_id="MacBookPro11,5", .profile_model_id="macbookpro11,5",
                            .fans=fans, .sensors=sensors };
    strlcpy(smc.path, fixture_dir, sizeof(smc.path));
    struct stat device_stat;
    assert(stat(fixture_dir, &device_stat) == 0);
    smc.hwmon_dev = device_stat.st_dev;
    smc.hwmon_ino = device_stat.st_ino;
    smc.hwmon_identity_valid = true;
    smc.history_count = smc.history_next = 2;
    smc.history_capacity = THERMAL_HISTORY_CAPACITY;
    smc.history[0] = (struct thermal_sample){.timestamp_usec=10,.temperature_max=55.0f,.valid=true};
    smc.history[1] = (struct thermal_sample){.timestamp_usec=20,.temperature_max=NAN,.valid=false,.emergency=true};
    sd_bus *service = NULL, *duplicate = NULL, *client = NULL;
    int service_open_result = macfand_bus_open(&service, &smc);
    if (service_open_result < 0)
        fprintf(stderr, "macfand_bus_open failed: %s\n", strerror(-service_open_result));
    assert(service_open_result >= 0);
    macfand_bus_publish_state(service, &smc); /* establish initial event baseline */
    server_bus = service;
    assert(sd_bus_add_object_vtable(server_bus, NULL, "/org/freedesktop/PolicyKit1/Authority",
                                    "org.freedesktop.PolicyKit1.Authority", polkit_vtable, &smc) >= 0);
    assert(sd_bus_request_name(server_bus, "org.freedesktop.PolicyKit1", 0) >= 0);
    pthread_t thread;
    assert(pthread_create(&thread, NULL, serve, NULL) == 0);
    assert(macfand_bus_open(&duplicate, &smc) < 0);
    assert(sd_bus_open_system(&client) >= 0);
    assert(sd_bus_match_signal(client, NULL, NULL, "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "ThermalStateChanged", thermal_state_changed, NULL) >= 0);
    assert(sd_bus_match_signal(client, NULL, NULL, "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "ThermalFaultChanged", thermal_fault_changed, NULL) >= 0);
    sd_bus_message *reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetVersion", NULL, &reply, "") >= 0);
    const char *daemon, *api;
    assert(sd_bus_message_read(reply, "ss", &daemon, &api) > 0);
    assert(!strcmp(daemon, MACFAND_VERSION) && !strcmp(api, "1"));
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
    const char *status;
    assert(sd_bus_message_read(reply, "s", &status) > 0);
    assert(strstr(status, "\"fan_count\":2"));
    assert(strstr(status, "\"emergency_temp_c\":90"));
    assert(strstr(status, "\"emergency\":false"));
    assert(strstr(status, "\"control_fault\":false"));
    assert(strstr(status, "\"control_fault_reason\":\"none\""));
    assert(strstr(status, "\"observation_age_usec\":") && !strstr(status, "\"observation_age_usec\":null"));
    assert(strstr(status, "\"model_id\":\"MacBookPro11,5\""));
    assert(strstr(status, "\"profile_model_id\":\"macbookpro11,5\""));
    sd_bus_message_unref(reply); reply = NULL;
    smc.observation_time_valid = false;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
    assert(sd_bus_message_read(reply, "s", &status) > 0);
    assert(strstr(status, "\"observation_age_usec\":null"));
    sd_bus_message_unref(reply); reply = NULL;
    smc.observation_time_valid = true;
    smc.detected_model_id[0] = '\0';
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
    assert(sd_bus_message_read(reply, "s", &status) > 0);
    assert(strstr(status, "\"model_id\":null"));
    assert(strstr(status, "\"profile_model_id\":\"macbookpro11,5\""));
    sd_bus_message_unref(reply); reply = NULL;
    strlcpy(smc.detected_model_id, "Model\"\\Line\nBreak", sizeof(smc.detected_model_id));
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
    assert(sd_bus_message_read(reply, "s", &status) > 0);
    assert(strstr(status, "\"model_id\":\"Model\\\"\\\\Line\\u000aBreak\""));
    strlcpy(smc.profile_model_id, "profile\\\"\tname", sizeof(smc.profile_model_id));
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
    assert(sd_bus_message_read(reply, "s", &status) > 0);
    assert(strstr(status, "\"profile_model_id\":\"profile\\\\\\\"\\u0009name\""));
    sd_bus_message_unref(reply); reply = NULL;
    strlcpy(smc.profile_model_id, "macbookpro11,5", sizeof(smc.profile_model_id));
    strlcpy(smc.detected_model_id, "MacBookPro11,5", sizeof(smc.detected_model_id));

    const char *methods[] = {"GetCapabilities", "GetFans", "GetFanTelemetry", "GetFanSensors", "GetSensors", "GetHistory"};
    const char *signatures[] = {"as", "a(iiiiibb)", "a(iibt)", "a(isb)", "a(isdbt)", "a(tdbb)"};
    for (int i=0; i<6; i++) {
        int call_result = sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
            "org.maccontrol.Macfand1", methods[i], NULL, &reply, "");
        if (call_result < 0) fprintf(stderr, "%s failed: %s\n", methods[i], strerror(-call_result));
        assert(call_result >= 0);
        assert(!strcmp(sd_bus_message_get_signature(reply, true), signatures[i]));
        sd_bus_message_unref(reply); reply = NULL;
    }
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetCapabilities", NULL, &reply, "") >= 0);
    assert(sd_bus_message_enter_container(reply, 'a', "s") > 0);
    const char *expected_capabilities[] = {
        "fan.control", "fan.actual-rpm", "fan.actual-rpm-freshness", "fan.sensor-groups",
        "sensor.temperature", "sensor.observation-age", "sensor.external-hwmon",
        "sensor.power-supply-temperature",
        "thermal.emergency-override",
        "thermal.history", "fan.profile-selection", "config.reload", "fan.diagnostic-events"
    };
    unsigned capability_counts[sizeof(expected_capabilities) / sizeof(expected_capabilities[0])] = {0};
    const char *capability;
    while (sd_bus_message_read(reply, "s", &capability) > 0)
        for (size_t i = 0; i < sizeof(expected_capabilities) / sizeof(expected_capabilities[0]); i++)
            if (!strcmp(capability, expected_capabilities[i])) capability_counts[i]++;
    for (size_t i = 0; i < sizeof(capability_counts) / sizeof(capability_counts[0]); i++)
        assert(capability_counts[i] == 1);
    assert(sd_bus_message_exit_container(reply) > 0);
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetFanTelemetry", NULL, &reply, "") >= 0);
    assert(sd_bus_message_enter_container(reply, 'a', "(iibt)") > 0);
    int telemetry_id, telemetry_rpm, telemetry_valid;
    uint64_t telemetry_age;
    assert(sd_bus_message_enter_container(reply, 'r', "iibt") > 0);
    assert(sd_bus_message_read(reply, "iibt", &telemetry_id, &telemetry_rpm,
                               &telemetry_valid, &telemetry_age) > 0);
    assert(telemetry_id == 1 && telemetry_rpm == 2000 && telemetry_valid && telemetry_age < UINT64_MAX);
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "iibt") > 0);
    assert(sd_bus_message_read(reply, "iibt", &telemetry_id, &telemetry_rpm,
                               &telemetry_valid, &telemetry_age) > 0);
    assert(telemetry_id == 2 && !telemetry_valid && telemetry_age == UINT64_MAX);
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_exit_container(reply) > 0);
    sd_bus_message_unref(reply); reply = NULL;
    uint64_t saved_tach_time = fans[0].actual_last_valid_usec;
    fans[0].actual_last_valid_usec = 0; /* valid current read, but no usable monotonic timestamp */
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetFanTelemetry", NULL, &reply, "") >= 0);
    assert(sd_bus_message_enter_container(reply, 'a', "(iibt)") > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "iibt") > 0);
    assert(sd_bus_message_read(reply, "iibt", &telemetry_id, &telemetry_rpm,
                               &telemetry_valid, &telemetry_age) > 0);
    assert(telemetry_id == 1 && telemetry_valid && telemetry_age == UINT64_MAX);
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "iibt") > 0);
    assert(sd_bus_message_read(reply, "iibt", &telemetry_id, &telemetry_rpm,
                               &telemetry_valid, &telemetry_age) > 0);
    assert(telemetry_id == 2 && !telemetry_valid && telemetry_age == UINT64_MAX);
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_exit_container(reply) > 0);
    sd_bus_message_unref(reply); reply = NULL;
    fans[0].actual_last_valid_usec = saved_tach_time;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetFanSensors", NULL, &reply, "") >= 0);
    assert(sd_bus_message_enter_container(reply, 'a', "(isb)") > 0);
    int mapped_fan, available;
    const char *mapped_sensor;
    assert(sd_bus_message_enter_container(reply, 'r', "isb") > 0);
    assert(sd_bus_message_read(reply, "isb", &mapped_fan, &mapped_sensor, &available) > 0);
    assert(mapped_fan == 1 && !strcmp(mapped_sensor, "TCXC") && available);
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "isb") > 0);
    assert(sd_bus_message_read(reply, "isb", &mapped_fan, &mapped_sensor, &available) > 0);
    assert(mapped_fan == 1 && !strcmp(mapped_sensor, "TG0D") && !available);
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_exit_container(reply) > 0);
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetProfiles", NULL, &reply, "") >= 0);
    assert(!strcmp(sd_bus_message_get_signature(reply, true), "as"));
    assert(sd_bus_message_enter_container(reply, 'a', "s") > 0);
    const char *profile_name;
    const char *expected_profiles[] = {"configured", "apple-automatic", "quiet", "balanced", "performance", "maximum-cooling"};
    for (size_t i = 0; i < sizeof(expected_profiles) / sizeof(expected_profiles[0]); i++)
        assert(sd_bus_message_read(reply, "s", &profile_name) > 0 && !strcmp(profile_name, expected_profiles[i]));
    assert(sd_bus_message_exit_container(reply) > 0);
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "unsupported") < 0);
    sd_bus_error invalid_profile_error = SD_BUS_ERROR_NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", &invalid_profile_error, NULL, "s",
        "this-profile-identifier-is-longer-than-the-bound") < 0);
    assert(invalid_profile_error.name && !strcmp(invalid_profile_error.name,
        "org.maccontrol.Macfand1.Error.InvalidArgument"));
    sd_bus_error_free(&invalid_profile_error);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "i", 42) < 0);
    atomic_store(&polkit_authorized, 0);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "apple-automatic") < 0);
    sd_bus_error reload_auth_error = SD_BUS_ERROR_NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "RequestReload", &reload_auth_error, NULL, "") < 0);
    assert(reload_auth_error.name && !strcmp(reload_auth_error.name,
        "org.maccontrol.Macfand1.Error.NotAuthorized"));
    sd_bus_error_free(&reload_auth_error);
    assert(reload_signal_seen == 0);
    atomic_store(&polkit_authorized, 1);
    int reload_requested = 0;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "RequestReload", NULL, &reply, "") >= 0);
    assert(sd_bus_message_read(reply, "b", &reload_requested) > 0 && reload_requested);
    sd_bus_message_unref(reply); reply = NULL;
    assert(reload_signal_seen == 1);
    /* Firmware handoff is both authorized and checked against the synthetic
     * modern applesmc mode attribute. A failed handoff must not publish the
     * requested profile. */
    fans[0].manual_owned = true;
    fans[0].auto_mode = 2;
    strlcpy(fans[0].manual_path, fan_mode_path, sizeof(fans[0].manual_path));
    assert(mkdir(fan_mode_failure, 0700) == 0);
    strlcpy(fans[0].manual_path, fan_mode_failure, sizeof(fans[0].manual_path));
    sd_bus_error handoff_error = SD_BUS_ERROR_NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", &handoff_error, NULL, "s", "apple-automatic") < 0);
    assert(handoff_error.name && !strcmp(handoff_error.name,
        "org.maccontrol.Macfand1.Error.HardwareUnavailable"));
    sd_bus_error_free(&handoff_error);
    assert(smc.profile == MACFAND_PROFILE_CONFIGURED && fans[0].manual_owned);
    for (int i = 0; i < 100 && !atomic_load(&fault_diagnostic_restore); i++) {
        int processed = sd_bus_process(client, NULL);
        assert(processed >= 0);
        if (!processed) sd_bus_wait(client, 10000);
    }
    assert(atomic_load(&fault_diagnostic_restore) > 0);
    assert(rmdir(fan_mode_failure) == 0);
    strlcpy(fans[0].manual_path, fan_mode_path, sizeof(fans[0].manual_path));
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "apple-automatic") >= 0);
    assert(!fans[0].manual_owned);
    fan_mode_file = fopen(fan_mode_path, "r");
    assert(fan_mode_file);
    int restored_mode = 0;
    assert(fscanf(fan_mode_file, "%d", &restored_mode) == 1 && fclose(fan_mode_file) == 0);
    assert(restored_mode == 2);
    smc.control_fault = false; /* clear the intentionally injected restore fault for later cases */
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
    assert(sd_bus_message_read(reply, "s", &status) > 0);
    assert(strstr(status, "\"profile\":\"apple-automatic\""));
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "configured") >= 0);
    sd_bus_message_unref(reply); reply = NULL;
    atomic_store(&polkit_emergency_mode, 1);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "configured") >= 0);
    sd_bus_message_unref(reply); reply = NULL;
    for (int i = 0; i < 100 && !atomic_load(&emergency_state_signals); i++) {
        int processed = sd_bus_process(client, NULL);
        assert(processed >= 0);
        if (!processed) sd_bus_wait(client, 10000);
    }
    assert(atomic_load(&emergency_state_signals) > 0);
    atomic_store(&polkit_emergency_mode, 2);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "configured") >= 0);
    sd_bus_message_unref(reply); reply = NULL;
    for (int i = 0; i < 100 && !atomic_load(&healthy_state_signals); i++) {
        int processed = sd_bus_process(client, NULL);
        assert(processed >= 0);
        if (!processed) sd_bus_wait(client, 10000);
    }
    assert(atomic_load(&healthy_state_signals) > 0);
    int healthy_before_fan_fault = atomic_load(&healthy_state_signals);
    atomic_store(&polkit_emergency_mode, 3);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "configured") >= 0);
    sd_bus_message_unref(reply); reply = NULL;
    for (int i = 0; i < 100 && !atomic_load(&fan_fault_signals); i++) {
        int processed = sd_bus_process(client, NULL);
        assert(processed >= 0);
        if (!processed) sd_bus_wait(client, 10000);
    }
    assert(atomic_load(&fan_fault_signals) > 0);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
    assert(sd_bus_message_read(reply, "s", &status) > 0);
    assert(strstr(status, "\"control_fault\":true"));
    assert(strstr(status, "\"control_fault_fan_id\":1"));
    assert(strstr(status, "\"control_fault_reason\":\"target-write\""));
    sd_bus_message_unref(reply); reply = NULL;
    for (int i = 0; i < 100 && !atomic_load(&fault_diagnostic_active); i++) {
        int processed = sd_bus_process(client, NULL);
        assert(processed >= 0);
        if (!processed) sd_bus_wait(client, 10000);
    }
    assert(atomic_load(&fault_diagnostic_active) > 0);
    atomic_store(&polkit_emergency_mode, 4);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "configured") >= 0);
    sd_bus_message_unref(reply); reply = NULL;
    for (int i = 0; i < 100 && atomic_load(&healthy_state_signals) == healthy_before_fan_fault; i++) {
        int processed = sd_bus_process(client, NULL);
        assert(processed >= 0);
        if (!processed) sd_bus_wait(client, 10000);
    }
    assert(atomic_load(&healthy_state_signals) > healthy_before_fan_fault);
    assert(atomic_load(&fault_diagnostic_restore) > 0);
    assert(atomic_load(&fault_diagnostic_recovered) > 0);
    atomic_store(&polkit_emergency_mode, 0);
    const char *named_profiles[] = {"quiet", "balanced", "performance", "maximum-cooling"};
    for (size_t i = 0; i < sizeof(named_profiles) / sizeof(named_profiles[0]); i++) {
        assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
            "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", named_profiles[i]) >= 0);
        sd_bus_message_unref(reply); reply = NULL;
        assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
            "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
        char expected_status[64];
        snprintf(expected_status, sizeof(expected_status), "\"profile\":\"%s\"", named_profiles[i]);
        assert(sd_bus_message_read(reply, "s", &status) > 0 && strstr(status, expected_status));
        sd_bus_message_unref(reply); reply = NULL;
    }
    for (int i = 0; i < 100 && atomic_load(&thermal_state_signals) < 4; i++) {
        int processed = sd_bus_process(client, NULL);
        assert(processed >= 0);
        if (!processed) sd_bus_wait(client, 10000);
    }
    assert(atomic_load(&thermal_state_signals) >= 4); /* each profile change is observable */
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
    atomic_store(&polkit_delay_us, 100000);
    int prior_policy_calls = atomic_load(&polkit_calls);
    for (int i = 0; i < 100 && atomic_load(&polkit_calls) == prior_policy_calls; i++)
        nanosleep(&(struct timespec){.tv_nsec=10000000}, NULL);
    assert(atomic_load(&polkit_calls) > prior_policy_calls);
    nanosleep(&(struct timespec){.tv_nsec=400000000}, NULL);
    atomic_store(&polkit_delay_us, 0);
    int prior_reload_signal = reload_signal_seen;
    atomic_store(&polkit_delay_us, 100000);
    prior_policy_calls = atomic_load(&polkit_calls);
    assert(sd_bus_open_system(&abandoned) >= 0);
    assert(sd_bus_message_new_method_call(abandoned, &request, "org.maccontrol.Macfand1",
        "/org/maccontrol/Macfand1", "org.maccontrol.Macfand1", "RequestReload") >= 0);
    assert(sd_bus_call_async(abandoned, NULL, request, NULL, NULL, 30ULL * 1000000ULL) >= 0);
    assert(sd_bus_flush(abandoned) >= 0);
    sd_bus_message_unref(request);
    sd_bus_close(abandoned);
    sd_bus_unref(abandoned);
    for (int i = 0; i < 100 && atomic_load(&polkit_calls) == prior_policy_calls; i++)
        nanosleep(&(struct timespec){.tv_nsec=10000000}, NULL);
    assert(atomic_load(&polkit_calls) > prior_policy_calls);
    nanosleep(&(struct timespec){.tv_nsec=400000000}, NULL);
    atomic_store(&polkit_delay_us, 0);
    assert(reload_signal_seen == prior_reload_signal);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
    assert(sd_bus_message_read(reply, "s", &status) > 0);
    assert(strstr(status, "\"profile\":\"configured\""));
    sd_bus_message_unref(reply); reply = NULL;

    /* Enforce four pending requests per sender and eight daemon-wide. */
    struct profile_reply_tracker tracker = {0};
    sd_bus *second_client = NULL;
    sd_bus *third_client = NULL;
    assert(sd_bus_open_system(&second_client) >= 0);
    assert(sd_bus_open_system(&third_client) >= 0);
    atomic_store(&polkit_hold, 1);
    for (int i = 0; i < 10; i++) {
        sd_bus *request_bus = i < 5 ? client : i < 9 ? second_client : third_client;
        sd_bus_message *profile_call = NULL;
        assert(sd_bus_message_new_method_call(request_bus, &profile_call, "org.maccontrol.Macfand1",
            "/org/maccontrol/Macfand1", "org.maccontrol.Macfand1", "SetProfile") >= 0);
        assert(sd_bus_message_append(profile_call, "s", "configured") >= 0);
        assert(sd_bus_call_async(request_bus, NULL, profile_call, profile_reply, &tracker,
                                 30ULL * 1000000ULL) >= 0);
        sd_bus_message_unref(profile_call);
    }
    assert(sd_bus_flush(client) >= 0);
    assert(sd_bus_flush(second_client) >= 0);
    assert(sd_bus_flush(third_client) >= 0);
    for (int i = 0; i < 1000 &&
         (atomic_load(&deferred_policy_count_public) < 8 || atomic_load(&tracker.busy_errors) < 2); i++) {
        int processed = sd_bus_process(client, NULL);
        assert(processed >= 0);
        processed = sd_bus_process(second_client, NULL);
        assert(processed >= 0);
        processed = sd_bus_process(third_client, NULL);
        assert(processed >= 0);
        if (!processed) sd_bus_wait(client, 10000);
    }
    assert(atomic_load(&deferred_policy_count_public) == 8);
    assert(atomic_load(&tracker.busy_errors) == 2);
    atomic_store(&polkit_hold, 0);
    atomic_store(&release_policy_calls, 1);
    for (int i = 0; i < 2000 && atomic_load(&tracker.replies) < 10; i++) {
        int processed = sd_bus_process(client, NULL);
        assert(processed >= 0);
        processed = sd_bus_process(second_client, NULL);
        assert(processed >= 0);
        processed = sd_bus_process(third_client, NULL);
        assert(processed >= 0);
        if (!processed) sd_bus_wait(client, 10000);
    }
    assert(atomic_load(&tracker.replies) == 10);
    assert(atomic_load(&tracker.busy_errors) == 2);
    sd_bus_unref(second_client);
    sd_bus_unref(third_client);

#ifdef MACFAND_TEST_AUTH_TIMEOUT
    /* Hold the fake PolicyKit reply past the short test timeout. */
    struct profile_reply_tracker timeout_tracker = {0};
    atomic_store(&polkit_hold, 1);
    sd_bus_message *timeout_call = NULL;
    assert(sd_bus_message_new_method_call(client, &timeout_call, "org.maccontrol.Macfand1",
        "/org/maccontrol/Macfand1", "org.maccontrol.Macfand1", "SetProfile") >= 0);
    assert(sd_bus_message_append(timeout_call, "s", "configured") >= 0);
    assert(sd_bus_call_async(client, NULL, timeout_call, profile_reply, &timeout_tracker,
                             5ULL * 1000000ULL) >= 0);
    sd_bus_message_unref(timeout_call);
    assert(sd_bus_flush(client) >= 0);
    for (int i = 0; i < 1000 && atomic_load(&deferred_policy_count_public) != 1; i++) {
        int processed = sd_bus_process(client, NULL);
        assert(processed >= 0);
        if (!processed) sd_bus_wait(client, 10000);
    }
    assert(atomic_load(&deferred_policy_count_public) == 1);
    for (int i = 0; i < 1000 && atomic_load(&timeout_tracker.replies) == 0; i++) {
        int processed = sd_bus_process(client, NULL);
        assert(processed >= 0);
        if (!processed) sd_bus_wait(client, 10000);
    }
    assert(atomic_load(&timeout_tracker.replies) == 1);
    assert(atomic_load(&timeout_tracker.unavailable_errors) == 1);
    atomic_store(&polkit_hold, 0);
    atomic_store(&release_policy_calls, 1);
    for (int i = 0; i < 1000 && atomic_load(&deferred_policy_count_public) != 0; i++)
        nanosleep(&(struct timespec){.tv_nsec=1000000}, NULL);
    assert(atomic_load(&deferred_policy_count_public) == 0);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", NULL, &reply, "s", "configured") >= 0);
    sd_bus_message_unref(reply); reply = NULL;
#endif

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
    assert(sensor_id == 3 && !valid && isnan(temperature) && age > 0 && age < UINT64_MAX);
    /* unavailable stale data remains nonnumeric while last-good age stays visible */
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "isdbt") > 0);
    assert(sd_bus_message_read(reply, "isdbt", &sensor_id, &sensor_key, &temperature, &valid, &age) > 0);
    assert(sensor_id == 4 && !valid && isnan(temperature) && age == UINT64_MAX);
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "isdbt") > 0);
    assert(sd_bus_message_read(reply, "isdbt", &sensor_id, &sensor_key, &temperature, &valid, &age) > 0);
    assert(sensor_id == 0 && !strcmp(sensor_key, "power_supply:BAT0:temp") && valid && temperature == 25.5);
    assert(sd_bus_message_exit_container(reply) > 0);
    for (int i = 4; i < 105; i++) {
        char expected_key[32];
        snprintf(expected_key, sizeof(expected_key), "S%d", i);
        assert(sd_bus_message_enter_container(reply, 'r', "isdbt") > 0);
        assert(sd_bus_message_read(reply, "isdbt", &sensor_id, &sensor_key, &temperature, &valid, &age) > 0);
        assert(sensor_id == 1000 + i && !strcmp(sensor_key, expected_key) &&
               !valid && isnan(temperature) && age == UINT64_MAX);
        assert(sd_bus_message_exit_container(reply) > 0);
    }
    assert(sd_bus_message_enter_container(reply, 'r', "isdbt") == 0);
    /* never-valid sensor is unavailable, not zero degrees */
    sd_bus_message_unref(reply); reply = NULL;
    uint64_t saved_sensor_time = sensors[0].last_valid_usec;
    sensors[0].last_valid_usec = 0;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetSensors", NULL, &reply, "") >= 0);
    assert(sd_bus_message_enter_container(reply, 'a', "(isdbt)") > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "isdbt") > 0);
    assert(sd_bus_message_read(reply, "isdbt", &sensor_id, &sensor_key, &temperature, &valid, &age) > 0);
    assert(sensor_id == 1 && valid && temperature == 61.5 && age == UINT64_MAX);
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "isdbt") > 0);
    assert(sd_bus_message_read(reply, "isdbt", &sensor_id, &sensor_key, &temperature, &valid, &age) > 0);
    assert(sensor_id == 3 && !valid && isnan(temperature) && age > 0 && age < UINT64_MAX);
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "isdbt") > 0);
    assert(sd_bus_message_read(reply, "isdbt", &sensor_id, &sensor_key, &temperature, &valid, &age) > 0);
    assert(sensor_id == 4 && !valid && isnan(temperature) && age == UINT64_MAX);
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "isdbt") > 0);
    assert(sd_bus_message_read(reply, "isdbt", &sensor_id, &sensor_key, &temperature, &valid, &age) > 0);
    assert(sensor_id == 0 && !strcmp(sensor_key, "power_supply:BAT0:temp") && valid && temperature == 25.5);
    assert(sd_bus_message_exit_container(reply) > 0);
    for (int i = 4; i < 105; i++) {
        char expected_key[32];
        snprintf(expected_key, sizeof(expected_key), "S%d", i);
        assert(sd_bus_message_enter_container(reply, 'r', "isdbt") > 0);
        assert(sd_bus_message_read(reply, "isdbt", &sensor_id, &sensor_key, &temperature, &valid, &age) > 0);
        assert(sensor_id == 1000 + i && !strcmp(sensor_key, expected_key) &&
               !valid && isnan(temperature) && age == UINT64_MAX);
        assert(sd_bus_message_exit_container(reply) > 0);
    }
    assert(sd_bus_message_enter_container(reply, 'r', "isdbt") == 0);
    assert(sd_bus_message_exit_container(reply) > 0);
    sensors[0].last_valid_usec = saved_sensor_time;
    sd_bus_message_unref(reply); reply = NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetHistory", NULL, &reply, "") >= 0);
    assert(sd_bus_message_enter_container(reply, 'a', "(tdbb)") > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "tdbb") > 0);
    uint64_t sample_time;
    double sample_temp;
    int sample_valid, sample_emergency;
    assert(sd_bus_message_read(reply, "tdbb", &sample_time, &sample_temp, &sample_valid, &sample_emergency) > 0);
    assert(sample_time == 10 && sample_valid && sample_temp == 55.0 && !sample_emergency);
    assert(sd_bus_message_exit_container(reply) > 0);
    assert(sd_bus_message_enter_container(reply, 'r', "tdbb") > 0);
    assert(sd_bus_message_read(reply, "tdbb", &sample_time, &sample_temp, &sample_valid, &sample_emergency) > 0);
    assert(sample_time == 20 && !sample_valid && isnan(sample_temp) && sample_emergency);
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
    sd_bus_error auth_error = SD_BUS_ERROR_NULL;
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "SetProfile", &auth_error, NULL, "s", "quiet") < 0);
    assert(auth_error.name && !strcmp(auth_error.name,
        "org.maccontrol.Macfand1.Error.AuthorizationUnavailable"));
    sd_bus_error_free(&auth_error);
    assert(sd_bus_call_method(client, "org.maccontrol.Macfand1", "/org/maccontrol/Macfand1",
        "org.maccontrol.Macfand1", "GetStatus", NULL, &reply, "") >= 0);
    sd_bus_message_unref(reply); /* authority loss does not affect read-only service availability */
    sd_bus_unref(client);
    atomic_store(&server_done, 1);
    pthread_join(thread, NULL);
    sd_bus_unref(service);
    assert(unlink(fan_mode_path) == 0);
    assert(unlink(device_name_path) == 0);
    assert(rmdir(fixture_dir) == 0);
    return 0;
}
