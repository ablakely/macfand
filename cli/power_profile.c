#include "power_profile.h"

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <systemd/sd-bus.h>

#define PROFILE_NAME_MAX 64U
#define PROFILE_COUNT_MAX 16U

struct profile_provider {
    const char *name;
    const char *path;
    const char *interface;
};

static const struct profile_provider providers[] = {
    {"org.freedesktop.UPower.PowerProfiles",
     "/org/freedesktop/UPower/PowerProfiles",
     "org.freedesktop.UPower.PowerProfiles"},
    {"net.hadess.PowerProfiles", "/net/hadess/PowerProfiles",
     "net.hadess.PowerProfiles"}
};

static bool valid_profile_name(const char *name)
{
    if (!name || !*name || strlen(name) > PROFILE_NAME_MAX) return false;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
              (*p >= '0' && *p <= '9') || *p == '-' || *p == '_')) return false;
    return true;
}

static int call(sd_bus *bus, const struct profile_provider *provider,
                const char *member, const char *signature,
                const char *property, sd_bus_message **reply,
                bool interactive)
{
    sd_bus_message *request = NULL;
    int r = sd_bus_message_new_method_call(bus, &request, provider->name,
        provider->path, "org.freedesktop.DBus.Properties", member);
    if (r >= 0) r = sd_bus_message_set_auto_start(request, 0);
    if (r >= 0 && !strcmp(member, "Set"))
        r = sd_bus_message_set_allow_interactive_authorization(request,
                                                               interactive);
    if (r >= 0) {
        if (!strcmp(member, "Set")) {
            r = sd_bus_message_append(request, "ss", provider->interface,
                                      property);
            if (r >= 0) r = sd_bus_message_open_container(request, 'v', "s");
            if (r >= 0) r = sd_bus_message_append(request, "s", signature);
            if (r >= 0) r = sd_bus_message_close_container(request);
        } else {
            r = sd_bus_message_append(request, "ss", provider->interface,
                                      property);
        }
    }
    if (r >= 0) r = sd_bus_call(bus, request, 2000000U, NULL, reply);
    sd_bus_message_unref(request);
    if (r < 0) return r;
    return 0;
}

static int get_active(sd_bus *bus, const struct profile_provider *provider,
                      char active[PROFILE_NAME_MAX + 1U])
{
    sd_bus_message *reply = NULL;
    int r = call(bus, provider, "Get", "ActiveProfile", "ActiveProfile",
                 &reply, false);
    if (r < 0) return r;
    r = sd_bus_message_enter_container(reply, 'v', "s");
    const char *value = NULL;
    if (r > 0) r = sd_bus_message_read(reply, "s", &value);
    if (r > 0 && (!valid_profile_name(value) ||
                  strlen(value) >= PROFILE_NAME_MAX + 1U)) r = -EBADMSG;
    if (r > 0) strcpy(active, value);
    sd_bus_message_unref(reply);
    return r > 0 ? 0 : (r < 0 ? r : -EBADMSG);
}

static int profile_is_advertised(sd_bus *bus,
                                 const struct profile_provider *provider,
                                 const char *requested, bool *found)
{
    sd_bus_message *reply = NULL;
    int r = call(bus, provider, "Get", "Profiles", "Profiles", &reply,
                 false);
    if (r < 0) return r;
    r = sd_bus_message_enter_container(reply, 'v', "aa{sv}");
    if (r > 0) r = sd_bus_message_enter_container(reply, 'a', "a{sv}");
    size_t count = 0U;
    char seen[PROFILE_COUNT_MAX][PROFILE_NAME_MAX + 1U] = {{0}};
    while (r > 0) {
        r = sd_bus_message_enter_container(reply, 'a', "{sv}");
        if (r <= 0) break;
        char profile[PROFILE_NAME_MAX + 1U] = {0};
        int entry;
        while ((entry = sd_bus_message_enter_container(reply, 'e', "sv")) > 0) {
            const char *key = NULL;
            entry = sd_bus_message_read(reply, "s", &key);
            if (entry > 0 && !strcmp(key, "Profile")) {
                entry = sd_bus_message_enter_container(reply, 'v', "s");
                const char *value = NULL;
                if (entry > 0) entry = sd_bus_message_read(reply, "s", &value);
                if (entry > 0 && valid_profile_name(value))
                    strcpy(profile, value);
                else if (entry >= 0) entry = -EBADMSG;
                if (entry > 0) entry = sd_bus_message_exit_container(reply);
            } else if (entry > 0) {
                entry = sd_bus_message_skip(reply, "v");
            }
            if (entry > 0) entry = sd_bus_message_exit_container(reply);
            if (entry < 0) break;
        }
        if (entry < 0) { r = entry; break; }
        r = sd_bus_message_exit_container(reply);
        if (r < 0) break;
        if (!profile[0]) { r = -EBADMSG; break; }
        if (count >= PROFILE_COUNT_MAX) { r = -E2BIG; break; }
        for (size_t i = 0; i < count; i++)
            if (!strcmp(profile, seen[i])) { r = -EBADMSG; break; }
        if (r < 0) break;
        strcpy(seen[count++], profile);
        if (!strcmp(profile, requested)) *found = true;
        r = 1;
    }
    if (r >= 0) r = sd_bus_message_exit_container(reply);
    if (r >= 0) r = sd_bus_message_exit_container(reply);
    sd_bus_message_unref(reply);
    return r < 0 ? r : 0;
}

static int find_provider(sd_bus *bus, const struct profile_provider **provider)
{
    for (size_t i = 0; i < sizeof(providers) / sizeof(providers[0]); i++) {
        sd_bus_error error = SD_BUS_ERROR_NULL;
        sd_bus_message *request = NULL;
        sd_bus_message *reply = NULL;
        int owned = sd_bus_message_new_method_call(bus, &request,
            "org.freedesktop.DBus", "/org/freedesktop/DBus",
            "org.freedesktop.DBus", "NameHasOwner");
        if (owned >= 0) owned = sd_bus_message_set_auto_start(request, 0);
        if (owned >= 0)
            owned = sd_bus_message_append(request, "s", providers[i].name);
        if (owned >= 0)
            owned = sd_bus_call(bus, request, 300000U, &error, &reply);
        sd_bus_message_unref(request);
        int has_owner = 0;
        if (owned >= 0) owned = sd_bus_message_read(reply, "b", &has_owner);
        sd_bus_message_unref(reply);
        sd_bus_error_free(&error);
        if (owned < 0) return owned;
        if (has_owner) { *provider = &providers[i]; return 0; }
    }
    return -ENXIO;
}

int macctl_set_power_profile(const char *requested_profile)
{
    if (!valid_profile_name(requested_profile)) {
        fprintf(stderr, "macctl: invalid power profile name\n");
        return 2;
    }
    sd_bus *bus = NULL;
#ifdef MACCTL_TEST_SESSION_BUS
    int r = sd_bus_open_user(&bus);
#else
    int r = sd_bus_open_system(&bus);
#endif
    const struct profile_provider *provider = NULL;
    if (r >= 0) r = find_provider(bus, &provider);
    if (r < 0) {
        fprintf(stderr, "macctl: power profile provider unavailable: %s\n",
                strerror(-r));
        sd_bus_unref(bus);
        return 1;
    }

    char active[PROFILE_NAME_MAX + 1U] = {0};
    bool requested_advertised = false, active_advertised = false;
    r = get_active(bus, provider, active);
    if (r >= 0) r = profile_is_advertised(bus, provider, requested_profile,
                                           &requested_advertised);
    if (r >= 0) r = profile_is_advertised(bus, provider, active,
                                           &active_advertised);
    if (r < 0 || !active_advertised || !requested_advertised) {
        fprintf(stderr, "macctl: power profile validation failed%s\n",
                r < 0 ? ": malformed or unavailable provider response"
                      : ": profile is not advertised");
        sd_bus_unref(bus);
        return 1;
    }
    if (!strcmp(active, requested_profile)) {
        printf("Active power profile: %s\n", active);
        sd_bus_unref(bus);
        return ferror(stdout) ? 1 : 0;
    }

    sd_bus_message *reply = NULL;
    r = call(bus, provider, "Set", requested_profile, "ActiveProfile",
             &reply, true);
    sd_bus_message_unref(reply);
    if (r >= 0) {
        memset(active, 0, sizeof(active));
        r = get_active(bus, provider, active);
        if (r >= 0 && strcmp(active, requested_profile)) r = -EREMOTEIO;
    }
    sd_bus_unref(bus);
    if (r < 0) {
        fprintf(stderr, "macctl: power profile request failed: %s\n",
                strerror(-r));
        return 1;
    }
    printf("Active power profile: %s\n", active);
    return ferror(stdout) ? 1 : 0;
}
