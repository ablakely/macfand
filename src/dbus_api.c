#include <stdio.h>
#include <math.h>
#include <time.h>
#include <stdint.h>
#include <stdlib.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include <systemd/sd-bus.h>
#include "applesmc.h"
#include "control.h"
#include "dbus_api.h"

#define BUS_NAME "org.maccontrol.Macfand1"
#define OBJECT_PATH "/org/maccontrol/Macfand1"
#define INTERFACE "org.maccontrol.Macfand1"
#define POLKIT_ACTION "org.maccontrol.macfand.manage"
#ifndef MACFAND_VERSION
#define MACFAND_VERSION "unknown"
#endif
#define PROFILE_COUNT 6
#define MAX_PENDING_PROFILE_REQUESTS 8
#define MAX_PENDING_PROFILE_REQUESTS_PER_SENDER 4
#ifndef MACFAND_POLKIT_TIMEOUT_USEC
#define MACFAND_POLKIT_TIMEOUT_USEC (30ULL * 1000000ULL)
#endif

struct profile_request {
    sd_bus_message *call;
    sd_bus_slot *auth_slot;
    sd_bus_slot *owner_check_slot;
    sd_bus_slot *owner_slot;
    struct applesmc *smc;
    char sender[256];
    char profile[32];
    bool reload_request;
    bool authorization_ready;
    bool authorized;
    bool authorization_unavailable;
    uint64_t ready_generation;
    struct profile_request *next;
};
static unsigned pending_profile_requests;
static struct profile_request *profile_requests;
static uint64_t dispatch_generation;
static const char *const profile_names[PROFILE_COUNT] = {
    "configured", "apple-automatic", "quiet", "balanced", "performance", "maximum-cooling"
};
static bool published_state_valid;
static bool published_emergency;
static const char *published_health;
static enum macfand_profile published_profile;
static bool published_fault_valid;
static bool published_fault;
static int published_fault_fan_id;
static enum macfand_control_fault_reason published_fault_reason;

static const char *profile_name(enum macfand_profile profile)
{
    return profile >= MACFAND_PROFILE_CONFIGURED && profile <= MACFAND_PROFILE_MAXIMUM_COOLING
        ? profile_names[profile] : "configured";
}

static const char *fault_reason_name(enum macfand_control_fault_reason reason)
{
    switch (reason) {
    case MACFAND_FAULT_NONE: return "none";
    case MACFAND_FAULT_MODE_READ: return "mode-read";
    case MACFAND_FAULT_MODE_UNEXPECTED: return "mode-unexpected";
    case MACFAND_FAULT_MODE_WRITE: return "mode-write";
    case MACFAND_FAULT_TARGET_WRITE: return "target-write";
    case MACFAND_FAULT_RESTORE_WRITE: return "firmware-restore";
    case MACFAND_FAULT_DEVICE_IDENTITY: return "device-identity";
    default: return "unknown";
    }
}

static int json_quote(char *dst, size_t size, const char *src)
{
    static const char hex[] = "0123456789abcdef";
    size_t used = 0;
    if (!size) return -1;
    dst[used++] = '"';
    for (const unsigned char *p = (const unsigned char *)src; *p; p++) {
        char escaped[6];
        const char *text = escaped;
        size_t len = 1;
        if (*p == '"' || *p == '\\') {
            escaped[0] = '\\'; escaped[1] = (char)*p; len = 2;
        } else if (*p < 0x20) {
            escaped[0] = '\\'; escaped[1] = 'u'; escaped[2] = '0'; escaped[3] = '0';
            escaped[4] = hex[*p >> 4]; escaped[5] = hex[*p & 0xf]; len = 6;
        } else escaped[0] = (char)*p;
        if (len >= size - used) return -1;
        memcpy(dst + used, text, len);
        used += len;
    }
    if (used + 2 > size) return -1;
    dst[used++] = '"';
    dst[used] = '\0';
    return 0;
}

void macfand_bus_publish_state(sd_bus *bus, const struct applesmc *smc)
{
    if (!bus || !smc) return;
    int fault_fan_id = smc->control_fault ? smc->control_fault_fan_id : 0;
    enum macfand_control_fault_reason fault_reason = smc->control_fault
        ? smc->control_fault_reason : MACFAND_FAULT_NONE;
    const char *health = smc->control_fault ? "fan-control-fault" :
                         !smc->active_sensors ? "sensor-unavailable" :
                         smc->emergency ? "emergency" : "healthy";
    if (published_state_valid && (published_emergency != smc->emergency ||
        published_profile != smc->profile || strcmp(published_health, health)))
        (void)sd_bus_emit_signal(bus, OBJECT_PATH, INTERFACE, "ThermalStateChanged", "bss",
            smc->emergency, health, profile_name(smc->profile));
    if (published_fault_valid && (published_fault != smc->control_fault ||
        published_fault_fan_id != fault_fan_id || published_fault_reason != fault_reason))
        (void)sd_bus_emit_signal(bus, OBJECT_PATH, INTERFACE, "ThermalFaultChanged", "bis",
            smc->control_fault, fault_fan_id, fault_reason_name(fault_reason));
    published_state_valid = true;
    published_emergency = smc->emergency;
    published_profile = smc->profile;
    published_health = health;
    published_fault_valid = true;
    published_fault = smc->control_fault;
    published_fault_fan_id = fault_fan_id;
    published_fault_reason = fault_reason;
}

static int method_version(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)userdata; (void)ret_error;
    return sd_bus_reply_method_return(m, "ss", MACFAND_VERSION, "1");
}

static int method_status(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    const struct applesmc *smc = userdata;
    char json[1024], temp[32], age[32], model[390], profile_model[198];
    struct timespec now = {0};
    if (smc->observation_time_valid && clock_gettime(CLOCK_MONOTONIC, &now) == 0) {
        uint64_t now_usec = (uint64_t)now.tv_sec * 1000000U + (uint64_t)now.tv_nsec / 1000U;
        if (now_usec >= smc->observation_usec)
            snprintf(age, sizeof(age), "%llu", (unsigned long long)(now_usec - smc->observation_usec));
        else snprintf(age, sizeof(age), "null");
    } else snprintf(age, sizeof(age), "null");
    if (smc->active_sensors) snprintf(temp, sizeof(temp), "%.2f", smc->temp_max);
    else snprintf(temp, sizeof(temp), "null");
    if (smc->detected_model_id[0]) {
        if (json_quote(model, sizeof(model), smc->detected_model_id) < 0)
            return sd_bus_reply_method_errorf(m, "org.maccontrol.Macfand1.Error.Internal", "model identifier is too long");
    } else snprintf(model, sizeof(model), "null");
    if (json_quote(profile_model, sizeof(profile_model), smc->profile_model_id) < 0)
        return sd_bus_reply_method_errorf(m, "org.maccontrol.Macfand1.Error.Internal", "profile model identifier is too long");
    int n = snprintf(json, sizeof(json),
        "{\"model_id\":%s,\"profile_model_id\":%s,\"fan_count\":%d,\"sensor_count\":%d,\"active_sensors\":%d,\"temperature_max_c\":%s,\"observation_age_usec\":%s,\"emergency_temp_c\":%d,\"emergency\":%s,\"control_fault\":%s,\"control_fault_fan_id\":%d,\"control_fault_reason\":\"%s\",\"profile\":\"%s\"}",
        model, profile_model, smc->fan_cnt, smc->sensor_cnt, smc->active_sensors, temp, age,
        smc->emergency_temp,
        smc->emergency ? "true" : "false",
        smc->control_fault ? "true" : "false",
        smc->control_fault ? smc->control_fault_fan_id : 0,
        smc->control_fault ? fault_reason_name(smc->control_fault_reason) : "none",
        profile_name(smc->profile));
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
    if (r >= 0) r = sd_bus_message_append(reply, "s", "fan.actual-rpm-freshness");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "fan.sensor-groups");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "sensor.temperature");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "sensor.observation-age");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "sensor.external-hwmon");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "sensor.power-supply-temperature");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "thermal.emergency-override");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "thermal.history");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "fan.profile-selection");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "config.reload");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "fan.diagnostic-events");
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(m), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static void profile_request_free(struct profile_request *pending)
{
    if (!pending) return;
    struct profile_request **cursor = &profile_requests;
    while (*cursor && *cursor != pending) cursor = &(*cursor)->next;
    if (*cursor) *cursor = pending->next;
    sd_bus_slot_unref(pending->auth_slot);
    sd_bus_slot_unref(pending->owner_check_slot);
    sd_bus_slot_unref(pending->owner_slot);
    sd_bus_message_unref(pending->call);
    if (pending_profile_requests) pending_profile_requests--;
    free(pending);
}

static int profile_caller_owner_changed(sd_bus_message *signal, void *userdata,
                                        sd_bus_error *ret_error)
{
    (void)ret_error;
    struct profile_request *pending = userdata;
    const char *name, *old_owner, *new_owner;
    if (sd_bus_message_read(signal, "sss", &name, &old_owner, &new_owner) < 0) return 0;
    (void)old_owner;
    if (!strcmp(name, pending->sender) && !*new_owner)
        profile_request_free(pending); /* cancels the pending PolicyKit call without mutation */
    return 0;
}

static int profile_owner_checked(sd_bus_message *reply, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    struct profile_request *pending = userdata;
    const char *owner = NULL;
    int r = sd_bus_message_read(reply, "s", &owner);
    pending->authorization_ready = true;
    pending->authorized = r >= 0 && owner && !strcmp(owner, pending->sender);
    pending->authorization_unavailable = r < 0;
    pending->ready_generation = dispatch_generation;
    return 0;
}

static int profile_authorized(sd_bus_message *reply, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    struct profile_request *pending = userdata;
    int authorized = 0, challenge = 0;
    if (sd_bus_message_is_method_error(reply, NULL) > 0) {
        pending->authorization_ready = true;
        pending->authorization_unavailable = true;
        pending->ready_generation = dispatch_generation;
        return 0;
    }
    int r = sd_bus_message_enter_container(reply, 'r', "bba{ss}");
    if (r > 0) {
        r = sd_bus_message_read(reply, "bb", &authorized, &challenge);
        sd_bus_message_exit_container(reply);
    }
    if (r < 0 || !authorized) {
        pending->authorization_ready = true;
        pending->authorized = false;
        pending->ready_generation = dispatch_generation;
        return 0;
    }
    /* Revalidate that the caller's unique bus name still exists after Polkit returns. */
    sd_bus_message *owner_check = NULL;
    r = sd_bus_message_new_method_call(sd_bus_message_get_bus(pending->call), &owner_check,
        "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner");
    if (r >= 0) r = sd_bus_message_append(owner_check, "s", pending->sender);
    if (r >= 0) r = sd_bus_call_async(sd_bus_message_get_bus(pending->call), &pending->owner_check_slot,
        owner_check, profile_owner_checked, pending, 5ULL * 1000000ULL);
    sd_bus_message_unref(owner_check);
    if (r < 0) {
        pending->authorization_ready = true;
        pending->authorized = false;
        pending->ready_generation = dispatch_generation;
    }
    return 0;
}

static void profile_requests_commit(void)
{
    struct profile_request *pending = profile_requests;
    while (pending) {
        struct profile_request *next = pending->next;
        if (pending->authorization_ready && pending->ready_generation < dispatch_generation) {
            if (!pending->authorized)
                sd_bus_reply_method_errorf(pending->call,
                    pending->authorization_unavailable ? "org.maccontrol.Macfand1.Error.AuthorizationUnavailable" :
                                                         "org.maccontrol.Macfand1.Error.NotAuthorized",
                    pending->authorization_unavailable ? "authorization service timed out or failed" :
                                                         "profile change was not authorized");
            else if (pending->reload_request) {
                if (kill(getpid(), SIGHUP) < 0)
                    sd_bus_reply_method_errorf(pending->call,
                        "org.maccontrol.Macfand1.Error.Internal", "could not queue configuration reload");
                else
                    sd_bus_reply_method_return(pending->call, "b", 1);
            } else if (!strcmp(pending->profile, "apple-automatic")) {
                if (restore_fans(pending->smc) < 0) {
                    macfand_bus_publish_state(sd_bus_message_get_bus(pending->call), pending->smc);
                    sd_bus_reply_method_errorf(pending->call, "org.maccontrol.Macfand1.Error.HardwareUnavailable",
                                               "could not return every fan to firmware control");
                } else {
                    pending->smc->profile = MACFAND_PROFILE_APPLE_AUTOMATIC;
                    macfand_bus_publish_state(sd_bus_message_get_bus(pending->call), pending->smc);
                    sd_bus_reply_method_return(pending->call, "s", pending->profile);
                }
            } else {
                static const enum macfand_profile profiles[PROFILE_COUNT] = {
                    MACFAND_PROFILE_CONFIGURED, MACFAND_PROFILE_APPLE_AUTOMATIC,
                    MACFAND_PROFILE_QUIET, MACFAND_PROFILE_BALANCED,
                    MACFAND_PROFILE_PERFORMANCE, MACFAND_PROFILE_MAXIMUM_COOLING
                };
                for (size_t i = 0; i < PROFILE_COUNT; i++)
                    if (!strcmp(pending->profile, profile_names[i])) {
                        pending->smc->profile = profiles[i];
                        break;
                    }
                macfand_bus_publish_state(sd_bus_message_get_bus(pending->call), pending->smc);
                sd_bus_reply_method_return(pending->call, "s", pending->profile);
            }
            profile_request_free(pending);
        }
        pending = next;
    }
}

static int method_get_profiles(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)userdata; (void)ret_error;
    return sd_bus_reply_method_return(m, "as", PROFILE_COUNT,
                                      profile_names[0], profile_names[1], profile_names[2],
                                      profile_names[3], profile_names[4], profile_names[5]);
}

static int authorize_mutation(sd_bus_message *m, void *userdata, const char *profile,
                              bool reload_request)
{
    int r;
    const char *sender = sd_bus_message_get_sender(m);
    if (!sender || strlen(sender) >= sizeof(((struct profile_request *)0)->sender))
        return sd_bus_reply_method_errorf(m, "org.maccontrol.Macfand1.Error.InvalidArgument",
                                          "caller identity is unavailable");
    unsigned sender_pending = 0;
    for (struct profile_request *request = profile_requests; request; request = request->next)
        if (!strcmp(request->sender, sender)) sender_pending++;
    if (sender_pending >= MAX_PENDING_PROFILE_REQUESTS_PER_SENDER ||
        pending_profile_requests >= MAX_PENDING_PROFILE_REQUESTS)
        return sd_bus_reply_method_errorf(m, "org.maccontrol.Macfand1.Error.Busy",
                                          "too many profile authorizations are pending");

    struct profile_request *pending = calloc(1, sizeof(*pending));
    if (!pending)
        return sd_bus_reply_method_errorf(m, "org.maccontrol.Macfand1.Error.Internal",
                                          "could not allocate authorization request");
    pending_profile_requests++;
    pending->next = profile_requests;
    profile_requests = pending;
    pending->call = sd_bus_message_ref(m);
    pending->smc = userdata;
    pending->reload_request = reload_request;
    if (profile) strcpy(pending->profile, profile);
    strcpy(pending->sender, sender);
    r = sd_bus_match_signal(sd_bus_message_get_bus(m), &pending->owner_slot,
        "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
        "NameOwnerChanged", profile_caller_owner_changed, pending);
    if (r < 0) {
        profile_request_free(pending);
        return sd_bus_reply_method_errorf(m, "org.maccontrol.Macfand1.Error.Internal",
                                          "could not track caller lifetime");
    }

    sd_bus_message *auth = NULL;
    r = sd_bus_message_new_method_call(sd_bus_message_get_bus(m), &auth,
        "org.freedesktop.PolicyKit1", "/org/freedesktop/PolicyKit1/Authority",
        "org.freedesktop.PolicyKit1.Authority", "CheckAuthorization");
    if (r >= 0) r = sd_bus_message_open_container(auth, 'r', "sa{sv}");
    if (r >= 0) r = sd_bus_message_append(auth, "s", "system-bus-name");
    if (r >= 0) r = sd_bus_message_open_container(auth, 'a', "{sv}");
    if (r >= 0) r = sd_bus_message_open_container(auth, 'e', "sv");
    if (r >= 0) r = sd_bus_message_append(auth, "s", "name");
    if (r >= 0) r = sd_bus_message_open_container(auth, 'v', "s");
    if (r >= 0) r = sd_bus_message_append(auth, "s", sd_bus_message_get_sender(m));
    if (r >= 0) r = sd_bus_message_close_container(auth);
    if (r >= 0) r = sd_bus_message_close_container(auth);
    if (r >= 0) r = sd_bus_message_close_container(auth);
    if (r >= 0) r = sd_bus_message_close_container(auth);
    if (r >= 0) r = sd_bus_message_append(auth, "s", POLKIT_ACTION);
    if (r >= 0) r = sd_bus_message_open_container(auth, 'a', "{ss}");
    if (r >= 0) r = sd_bus_message_close_container(auth);
    if (r >= 0) r = sd_bus_message_append(auth, "us", 1U, "");
    if (r >= 0) r = sd_bus_call_async(sd_bus_message_get_bus(m), &pending->auth_slot, auth,
                                      profile_authorized, pending, MACFAND_POLKIT_TIMEOUT_USEC);
    sd_bus_message_unref(auth);
    if (r < 0) {
        profile_request_free(pending);
        return sd_bus_reply_method_errorf(m, "org.maccontrol.Macfand1.Error.AuthorizationUnavailable",
                                          "authorization service unavailable");
    }
    return 1;
}

static int method_set_profile(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    const char *profile = NULL;
    int r = sd_bus_message_read(m, "s", &profile);
    if (r < 0 || !profile || strnlen(profile, 32) >= 32)
        return sd_bus_reply_method_errorf(m, "org.maccontrol.Macfand1.Error.InvalidArgument",
                                          "profile identifier is invalid");
    bool supported = false;
    for (size_t i = 0; i < PROFILE_COUNT; i++)
        if (!strcmp(profile, profile_names[i])) supported = true;
    if (!supported)
        return sd_bus_reply_method_errorf(m, "org.maccontrol.Macfand1.Error.Unsupported",
                                          "profile is not available on this daemon");
    return authorize_mutation(m, userdata, profile, false);
}

static int method_request_reload(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    return authorize_mutation(m, userdata, NULL, true);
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

static int method_fan_telemetry(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    const struct applesmc *smc = userdata;
    struct timespec now = {0};
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0) now = (struct timespec){0};
    uint64_t now_usec = (uint64_t)now.tv_sec * 1000000U + (uint64_t)now.tv_nsec / 1000U;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r < 0) return r;
    r = sd_bus_message_open_container(reply, 'a', "(iibt)");
    for (int i = 0; r >= 0 && i < smc->fan_cnt; i++) {
        const struct fan *fan = &smc->fans[i];
        uint64_t age = fan->actual_last_valid_usec && now_usec >= fan->actual_last_valid_usec
            ? now_usec - fan->actual_last_valid_usec : UINT64_MAX;
        r = sd_bus_message_open_container(reply, 'r', "iibt");
        if (r >= 0) r = sd_bus_message_append(reply, "iibt", fan->id, fan->actual_rpm,
                                               fan->actual_valid, age);
        if (r >= 0) r = sd_bus_message_close_container(reply);
    }
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(m), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int method_fan_sensors(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    const struct applesmc *smc = userdata;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r < 0) return r;
    r = sd_bus_message_open_container(reply, 'a', "(isb)");
    for (int i = 0; r >= 0 && i < smc->fan_cnt; i++) {
        const struct fan *fan = &smc->fans[i];
        int count = fan->sensor_key_count;
        if (count < 0) count = 0;
        if (count > MAX_TARGETS) count = MAX_TARGETS;
        for (int j = 0; r >= 0 && j < count; j++) {
            r = sd_bus_message_open_container(reply, 'r', "isb");
            if (r >= 0) r = sd_bus_message_append(reply, "isb", fan->id,
                fan->sensor_keys[j], fan->sensor_key_valid[j]);
            if (r >= 0) r = sd_bus_message_close_container(reply);
        }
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

static int method_history(sd_bus_message *m, void *userdata, sd_bus_error *ret_error)
{
    (void)ret_error;
    const struct applesmc *smc = userdata;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r < 0) return r;
    unsigned capacity = smc->history_capacity;
    if (capacity > THERMAL_HISTORY_CAPACITY) capacity = THERMAL_HISTORY_CAPACITY;
    unsigned count = smc->history_count < capacity ? smc->history_count : capacity;
    r = sd_bus_message_open_container(reply, 'a', "(tdbb)");
    for (unsigned i = 0; r >= 0 && i < count; i++) {
        unsigned index = (smc->history_next + capacity - count + i) % capacity;
        const struct thermal_sample *sample = &smc->history[index];
        r = sd_bus_message_open_container(reply, 'r', "tdbb");
        if (r >= 0) r = sd_bus_message_append(reply, "tdbb", sample->timestamp_usec,
            sample->valid ? (double)sample->temperature_max : NAN, sample->valid, sample->emergency);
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
    SD_BUS_METHOD("GetFanTelemetry", "", "a(iibt)", method_fan_telemetry, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetFanSensors", "", "a(isb)", method_fan_sensors, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetSensors", "", "a(isdbt)", method_sensors, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetHistory", "", "a(tdbb)", method_history, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetProfiles", "", "as", method_get_profiles, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetProfile", "s", "s", method_set_profile, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestReload", "", "b", method_request_reload, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("ThermalStateChanged", "bss", 0),
    SD_BUS_SIGNAL("ThermalFaultChanged", "bis", 0),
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
    published_state_valid = false;
    published_fault_valid = false;
    return r;
}

int macfand_bus_process(sd_bus *bus, uint64_t timeout_usec)
{
    int r;
    unsigned int dispatched;
    dispatch_generation++;
    /* Bound callback work so a busy client cannot starve thermal polling. */
    for (dispatched = 0; dispatched < 32; dispatched++) {
        r = sd_bus_process(bus, NULL);
        if (r < 0) return r;
        if (r == 0) {
            profile_requests_commit();
            break;
        }
    }
    /* Yield briefly when continuously busy; the monotonic control deadline is independent. */
    if (dispatched == 32 && timeout_usec > 1000) timeout_usec = 1000;
    return sd_bus_wait(bus, timeout_usec);
}

void macfand_bus_close(sd_bus *bus)
{
    struct profile_request *pending = profile_requests;
    while (pending) {
        struct profile_request *next = pending->next;
        if (sd_bus_message_get_bus(pending->call) == bus)
            profile_request_free(pending);
        pending = next;
    }
    sd_bus_unref(bus);
    published_state_valid = false;
    published_fault_valid = false;
}
