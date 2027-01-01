#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#include <math.h>
#include <stdint.h>
#include <systemd/sd-bus.h>

#define BUS_NAME "org.maccontrol.Macfand1"
#define OBJECT_PATH "/org/maccontrol/Macfand1"
#define INTERFACE "org.maccontrol.Macfand1"
#define PLATFORM_BUS_NAME "org.maccontrol.Maccontrold1"
#define PLATFORM_OBJECT_PATH "/org/maccontrol/Maccontrold1"
#define PLATFORM_INTERFACE "org.maccontrol.Maccontrold1"
#define SESSION_OBJECT_PATH "/org/maccontrol/Maccontrold/Session"
#define SESSION_INTERFACE "org.maccontrol.Maccontrold.Session1"
#define PROFILE_BUS_NAME "org.freedesktop.UPower.PowerProfiles"
#define PROFILE_OBJECT_PATH "/org/freedesktop/UPower/PowerProfiles"
#define PROFILE_INTERFACE "org.freedesktop.UPower.PowerProfiles"

static char active_power_profile[32] = "balanced";

static int get_session_display_topology(sd_bus_message *call, void *userdata,
                                        sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(call, &reply);
    unsigned step = 0;
#define MOCK_STEP(expr) do { if (r >= 0) r = (expr); if (r < 0) goto failed; step++; } while (0)
    MOCK_STEP(sd_bus_message_open_container(reply, 'a', "{sv}"));
    MOCK_STEP(sd_bus_message_open_container(reply, 'e', "sv"));
    MOCK_STEP(sd_bus_message_append(reply, "s", "outputs"));
    MOCK_STEP(sd_bus_message_open_container(reply, 'v', "a(sa{sv})"));
    MOCK_STEP(sd_bus_message_open_container(reply, 'a', "(sa{sv})"));
    MOCK_STEP(sd_bus_message_open_container(reply, 'r', "sa{sv}"));
    MOCK_STEP(sd_bus_message_append(reply, "s", "eDP-1"));
    MOCK_STEP(sd_bus_message_open_container(reply, 'a', "{sv}"));
    MOCK_STEP(sd_bus_message_close_container(reply));
    MOCK_STEP(sd_bus_message_close_container(reply));
    MOCK_STEP(sd_bus_message_close_container(reply));
    MOCK_STEP(sd_bus_message_close_container(reply));
    MOCK_STEP(sd_bus_message_close_container(reply));
    MOCK_STEP(sd_bus_message_open_container(reply, 'e', "sv"));
    MOCK_STEP(sd_bus_message_append(reply, "s", "gtk-window-scaling-factor"));
    MOCK_STEP(sd_bus_message_open_container(reply, 'v', "u"));
    MOCK_STEP(sd_bus_message_append(reply, "u", 2U));
    MOCK_STEP(sd_bus_message_close_container(reply));
    MOCK_STEP(sd_bus_message_close_container(reply));
    MOCK_STEP(sd_bus_message_open_container(reply, 'e', "sv"));
    MOCK_STEP(sd_bus_message_append(reply, "s", "provider-state"));
    MOCK_STEP(sd_bus_message_open_container(reply, 'v', "s"));
    MOCK_STEP(sd_bus_message_append(reply, "s", "fresh"));
    MOCK_STEP(sd_bus_message_close_container(reply));
    MOCK_STEP(sd_bus_message_close_container(reply));
    MOCK_STEP(sd_bus_message_open_container(reply, 'e', "sv"));
    MOCK_STEP(sd_bus_message_append(reply, "s", "snapshot-age-usec"));
    MOCK_STEP(sd_bus_message_open_container(reply, 'v', "t"));
    MOCK_STEP(sd_bus_message_append(reply, "t", (uint64_t)1000U));
    MOCK_STEP(sd_bus_message_close_container(reply));
    MOCK_STEP(sd_bus_message_close_container(reply));
    MOCK_STEP(sd_bus_message_close_container(reply));
    MOCK_STEP(sd_bus_send(sd_bus_message_get_bus(call), reply, NULL));
    sd_bus_message_unref(reply);
#undef MOCK_STEP
    /* The reply was sent explicitly; tell sd-bus not to synthesize an error. */
    return 1;
failed:
    fprintf(stderr, "session display mock failed at step %u: %s\n", step,
            strerror(-r));
    sd_bus_message_unref(reply);
    return r;
}

static const sd_bus_vtable session_display_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("GetDisplayTopology", "", "a{sv}",
                  get_session_display_topology, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

static int session_display_bus_name(char *buffer, size_t buffer_size)
{
    const char *session = getenv("XDG_SESSION_ID");
    static const char hex[] = "0123456789abcdef";
    static const char prefix[] = "org.maccontrol.Maccontrold.Session.S_";
    size_t length = session ? strnlen(session, 65U) : 0U;
    size_t prefix_size = sizeof(prefix) - 1U;
    if (!length || length > 64U || buffer_size < prefix_size + length * 2U + 1U)
        return -1;
    memcpy(buffer, prefix, prefix_size);
    for (size_t i = 0; i < length; i++) {
        unsigned char byte = (unsigned char)session[i];
        buffer[prefix_size + i * 2U] = hex[byte >> 4];
        buffer[prefix_size + i * 2U + 1U] = hex[byte & 0x0fU];
    }
    buffer[prefix_size + length * 2U] = '\0';
    return 0;
}

static int get_power_active(sd_bus *bus, const char *path,
                            const char *interface, const char *property,
                            sd_bus_message *reply, void *userdata,
                            sd_bus_error *error)
{
    (void)bus; (void)path; (void)interface; (void)property;
    (void)userdata; (void)error;
    return sd_bus_message_append(reply, "s", active_power_profile);
}

static int set_power_active(sd_bus *bus, const char *path,
                            const char *interface, const char *property,
                            sd_bus_message *value, void *userdata,
                            sd_bus_error *error)
{
    (void)bus; (void)path; (void)interface; (void)property; (void)userdata;
    const char *profile = NULL;
    int r = sd_bus_message_read(value, "s", &profile);
    if (r <= 0 || !profile) return -EINVAL;
    if (getenv("MACCTL_PROFILE_DENY")) {
        sd_bus_error_set_const(error, "org.freedesktop.DBus.Error.AccessDenied",
                               "mock profile authorization denied");
        return -EACCES;
    }
    if (strcmp(profile, "balanced") && strcmp(profile, "performance") &&
        strcmp(profile, "power-saver")) return -EINVAL;
    if (getenv("MACCTL_PROFILE_MISMATCH"))
        strcpy(active_power_profile, "balanced");
    else
        strcpy(active_power_profile, profile);
    return 1;
}

static int get_power_profiles(sd_bus *bus, const char *path,
                              const char *interface, const char *property,
                              sd_bus_message *reply, void *userdata,
                              sd_bus_error *error)
{
    (void)bus; (void)path; (void)interface; (void)property;
    (void)userdata; (void)error;
    static const char *profiles[] = {"balanced", "performance", "power-saver"};
    size_t profile_count = sizeof(profiles) / sizeof(profiles[0]);
    if (getenv("MACCTL_PROFILE_DUPLICATE")) profile_count++;
    int r = sd_bus_message_open_container(reply, 'a', "a{sv}");
    for (size_t i = 0; r >= 0 && i < profile_count; i++) {
        const char *name = i < 3U ? profiles[i] : profiles[0];
        const char *property = getenv("MACCTL_PROFILE_MALFORMED") && i == 0U
            ? "Driver" : "Profile";
        r = sd_bus_message_open_container(reply, 'a', "{sv}");
        if (r >= 0) r = sd_bus_message_open_container(reply, 'e', "sv");
        if (r >= 0) r = sd_bus_message_append(reply, "s", property);
        if (r >= 0) r = sd_bus_message_open_container(reply, 'v', "s");
        if (r >= 0) r = sd_bus_message_append(reply, "s", name);
        if (r >= 0) r = sd_bus_message_close_container(reply);
        if (r >= 0) r = sd_bus_message_close_container(reply);
        if (r >= 0) r = sd_bus_message_close_container(reply);
    }
    if (r >= 0) r = sd_bus_message_close_container(reply);
    return r;
}

static const sd_bus_vtable power_profile_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_WRITABLE_PROPERTY("ActiveProfile", "s", get_power_active,
                    set_power_active, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("Profiles", "aa{sv}", get_power_profiles, 0,
                    SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_VTABLE_END
};

static int get_version(sd_bus_message *call, void *userdata, sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    if (getenv("MACCTL_EMPTY_VERSION"))
        return sd_bus_reply_method_return(call, "ss", "", "1");
    if (getenv("MACCTL_BAD_API_VERSION"))
        return sd_bus_reply_method_return(call, "ss", "test-version", "1beta");
    return sd_bus_reply_method_return(call, "ss", "test-version", "1");
}

static int get_status(sd_bus_message *call, void *userdata, sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    if (getenv("MACCTL_TRAILING_STATUS_FIELD"))
        return sd_bus_reply_method_return(call, "ss",
            "{\"model_id\":\"MacBookProTest\",\"observation_age_usec\":1000}",
            "unexpected");
    if (getenv("MACCTL_AGE_IN_STRING"))
        return sd_bus_reply_method_return(call, "s",
            "{\"model_id\":\"text \\\"observation_age_usec\\\":999999999\",\"diagnostic\":{\"observation_age_usec\":888888888},\"observation_age_usec\":1000}");
    if (getenv("MACCTL_MALFORMED_STATUS"))
        return sd_bus_reply_method_return(call, "s", "{\"model_id\":}");
    return sd_bus_reply_method_return(call, "s",
        "{\"model_id\":\"MacBookProTest\",\"observation_age_usec\":1000}");
}

static int get_capabilities(sd_bus_message *call, void *userdata, sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(call, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "s");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "fan.control");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "sensor.temperature");
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(call), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int get_sensors(sd_bus_message *call, void *userdata, sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(call, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "(isdbt)");
    if (r >= 0) r = sd_bus_message_open_container(reply, 'r', "isdbt");
    if (r >= 0) r = sd_bus_message_append(reply, "isdbt", 1, "TC0P", 55.5, 1, (uint64_t)1000);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'r', "isdbt");
    if (r >= 0) r = sd_bus_message_append(reply, "isdbt", 0, "power_supply:BAT0:temp", NAN, 0, UINT64_MAX);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(call), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int get_fans(sd_bus_message *call, void *userdata, sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(call, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "(iiiiibb)");
    if (r >= 0) r = sd_bus_message_open_container(reply, 'r', "iiiiibb");
    int first_id = getenv("MACCTL_BAD_FAN_ID") ? 0 : 1;
    int first_max = getenv("MACCTL_BAD_FAN_BOUNDS") ? 1000 : 6000;
    if (r >= 0) r = sd_bus_message_append(reply, "iiiiibb", first_id, 3200, 3180, 2000, first_max, 1, 1);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'r', "iiiiibb");
    if (r >= 0) r = sd_bus_message_append(reply, "iiiiibb", 2, 2800, 0, 1800, 5500, 0, 1);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0 && getenv("MACCTL_TRAILING_FAN_FIELD"))
        r = sd_bus_message_append(reply, "i", 7);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(call), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int get_fan_telemetry(sd_bus_message *call, void *userdata, sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(call, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "(iibt)");
    if (r >= 0) r = sd_bus_message_open_container(reply, 'r', "iibt");
    if (r >= 0) r = sd_bus_message_append(reply, "iibt", 1, 3180, 1, (uint64_t)2000);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (!getenv("MACCTL_MISSING_FAN_TELEMETRY")) {
        if (r >= 0) r = sd_bus_message_open_container(reply, 'r', "iibt");
        int second_id = getenv("MACCTL_DUPLICATE_FAN_TELEMETRY") ? 1 : 2;
        if (r >= 0) r = sd_bus_message_append(reply, "iibt", second_id, 0, 0, UINT64_MAX);
        if (r >= 0) r = sd_bus_message_close_container(reply);
    }
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(call), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int get_profiles(sd_bus_message *call, void *userdata, sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    static const char *profiles[] = {
        "configured", "apple-automatic", "quiet", "balanced",
        "performance", "maximum-cooling"
    };
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(call, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "s");
    for (size_t i = 0; r >= 0 && i < sizeof(profiles) / sizeof(profiles[0]); i++)
        r = sd_bus_message_append(reply, "s", profiles[i]);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(call), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int get_history(sd_bus_message *call, void *userdata, sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(call, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "(tdbb)");
    if (r >= 0) r = sd_bus_message_open_container(reply, 'r', "tdbb");
    if (r >= 0) r = sd_bus_message_append(reply, "tdbb", (uint64_t)123456, 61.25, 1, 0);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'r', "tdbb");
    if (r >= 0) r = sd_bus_message_append(reply, "tdbb", (uint64_t)124456, NAN, 0, 1);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(call), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int set_profile(sd_bus_message *call, void *userdata, sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    const char *profile = NULL;
    int r = sd_bus_message_read(call, "s", &profile);
    if (r <= 0 || !profile) return -1;
    if (!strcmp(profile, "maximum-cooling")) {
        sd_bus_error_set_const(error, "org.maccontrol.Macfand1.Error.NotAuthorized",
                               "mock authorization denied");
        return -EACCES;
    }
    return sd_bus_reply_method_return(call, "s", profile);
}

static int request_reload(sd_bus_message *call, void *userdata, sd_bus_error *error)
{
    (void)userdata;
    static unsigned int request_count;
    if (request_count++ > 0) {
        sd_bus_error_set_const(error, "org.maccontrol.Macfand1.Error.NotAuthorized",
                               "mock authorization denied");
        return -EACCES;
    }
    return sd_bus_reply_method_return(call, "b", 1);
}

static int platform_version(sd_bus_message *call, void *userdata,
                            sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    return sd_bus_reply_method_return(call, "ss", "platform-test", "1");
}

static int platform_capabilities(sd_bus_message *call, void *userdata,
                                 sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(call, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "s");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "platform.dmi");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "cpu.rapl-read");
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(call), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int platform_empty_array(sd_bus_message *call, const char *signature)
{
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(call, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', signature);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(call), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int platform_properties(sd_bus_message *call, void *userdata,
                               sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    return platform_empty_array(call, "{sv}");
}

static int platform_identity(sd_bus_message *call, void *userdata,
                             sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(call, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "{sv}");
    if (r >= 0) r = sd_bus_message_open_container(reply, 'e', "sv");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "model_id");
    if (r >= 0) r = sd_bus_message_open_container(reply, 'v', "s");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "MacBookPro11,5");
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'e', "sv");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "memory_bytes");
    if (r >= 0) r = sd_bus_message_open_container(reply, 'v', "t");
    if (r >= 0) r = sd_bus_message_append(reply, "t", (uint64_t)17179869184ULL);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(call), reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int platform_graphics(sd_bus_message *call, void *userdata,
                             sd_bus_error *error)
{
    (void)userdata;
    (void)error;
    if (getenv("MACCTL_PLATFORM_OVERSIZED")) {
        sd_bus_message *reply = NULL;
        int r = sd_bus_message_new_method_return(call, &reply);
        if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "(sa{sv})");
        char id[900];
        memset(id, 'x', sizeof(id) - 1U);
        id[sizeof(id) - 1U] = '\0';
        for (unsigned int i = 0; r >= 0 && i < 1400U; i++) {
            r = sd_bus_message_open_container(reply, 'r', "sa{sv}");
            if (r >= 0) r = sd_bus_message_append(reply, "s", id);
            if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "{sv}");
            if (r >= 0) r = sd_bus_message_close_container(reply);
            if (r >= 0) r = sd_bus_message_close_container(reply);
        }
        if (r >= 0) r = sd_bus_message_close_container(reply);
        if (r >= 0) r = sd_bus_send(sd_bus_message_get_bus(call), reply, NULL);
        sd_bus_message_unref(reply);
        return r;
    }
    return platform_empty_array(call, "(sa{sv})");
}

static int platform_policy_status(sd_bus_message *call, void *userdata,
                                  sd_bus_error *error)
{
    (void)userdata;
    if (getenv("MACCTL_POLICY_UNSUPPORTED")) {
        sd_bus_error_set_const(error,
            "org.maccontrol.Maccontrold1.Error.Unsupported",
            "no policy service provider is available");
        return -EOPNOTSUPP;
    }
    return platform_properties(call, NULL, NULL);
}

static const sd_bus_vtable vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("GetVersion", "", "ss", get_version, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetStatus", "", "s", get_status, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetCapabilities", "", "as", get_capabilities, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetSensors", "", "a(isdbt)", get_sensors, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetFans", "", "a(iiiiibb)", get_fans, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetFanTelemetry", "", "a(iibt)", get_fan_telemetry, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetProfiles", "", "as", get_profiles, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetHistory", "", "a(tdbb)", get_history, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetProfile", "s", "s", set_profile, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestReload", "", "b", request_reload, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

static const sd_bus_vtable platform_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("GetVersion", "", "ss", platform_version, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetCapabilities", "", "as", platform_capabilities, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetPlatform", "", "a{sv}", platform_identity, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetGraphicsDevices", "", "a(sa{sv})", platform_graphics, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetPowerStatus", "", "a{sv}", platform_properties, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetDisplayStatus", "", "a{sv}", platform_properties, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetPowerProfileStatus", "", "a{sv}", platform_properties, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetCpuPowerStatus", "", "a{sv}", platform_properties, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetPolicyOwnershipStatus", "", "a{sv}", platform_policy_status, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

int main(void)
{
    sd_bus *bus = NULL;
    int r = sd_bus_open_user(&bus);
    if (r < 0) return 1;
    r = sd_bus_add_object_vtable(bus, NULL, OBJECT_PATH, INTERFACE, vtable, NULL);
    if (r >= 0) r = sd_bus_request_name(bus, BUS_NAME, 0);
    if (r >= 0 && getenv("MACCTL_MOCK_MACCONTROLD"))
        r = sd_bus_add_object_vtable(bus, NULL, PLATFORM_OBJECT_PATH,
                                     PLATFORM_INTERFACE, platform_vtable, NULL);
    if (r >= 0 && getenv("MACCTL_MOCK_MACCONTROLD"))
        r = sd_bus_request_name(bus, PLATFORM_BUS_NAME, 0);
    if (r >= 0 && getenv("MACCTL_MOCK_SESSION_DISPLAY")) {
        char name[256];
        if (session_display_bus_name(name, sizeof(name)) < 0)
            r = -EINVAL;
        else
            r = sd_bus_add_object_vtable(bus, NULL, SESSION_OBJECT_PATH,
                SESSION_INTERFACE, session_display_vtable, NULL);
        if (r >= 0) r = sd_bus_request_name(bus, name, 0);
    }
    if (r >= 0 && getenv("MACCTL_MOCK_POWER_PROFILES")) {
        const char *name = PROFILE_BUS_NAME;
        const char *path = PROFILE_OBJECT_PATH;
        const char *interface = PROFILE_INTERFACE;
        if (getenv("MACCTL_MOCK_LEGACY_PROFILE")) {
            name = "net.hadess.PowerProfiles";
            path = "/net/hadess/PowerProfiles";
            interface = "net.hadess.PowerProfiles";
        }
        r = sd_bus_add_object_vtable(bus, NULL, path, interface,
                                     power_profile_vtable, NULL);
        if (r >= 0) r = sd_bus_request_name(bus, name, 0);
    }
    if (r < 0) {
        sd_bus_unref(bus);
        return 1;
    }
    for (;;) {
        r = sd_bus_process(bus, NULL);
        if (r < 0) break;
        if (r == 0) {
            r = sd_bus_wait(bus, UINT64_MAX);
            if (r < 0) break;
        }
    }
    sd_bus_unref(bus);
    return r < 0 ? 1 : 0;
}
