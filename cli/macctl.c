#define _GNU_SOURCE
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <systemd/sd-bus.h>

#define BUS_NAME "org.maccontrol.Macfand1"
#define OBJECT_PATH "/org/maccontrol/Macfand1"
#define INTERFACE "org.maccontrol.Macfand1"
#define CALL_TIMEOUT_USEC (2ULL * 1000000ULL)
#define STATUS_MAX 4096
#define ERROR_MAX 512
#define VERSION_MAX 128
#define API_MAX 32
#define CAPABILITY_MAX 64
#define CAPABILITY_COUNT_MAX 128
#define SENSOR_COUNT_MAX 256
#ifndef MACCTL_VERSION
#define MACCTL_VERSION "unknown"
#endif

struct component_status {
    bool available;
    char daemon_version[VERSION_MAX];
    char api_version[API_MAX];
    char status[STATUS_MAX];
    char capabilities[CAPABILITY_COUNT_MAX][CAPABILITY_MAX];
    size_t capability_count;
    char error_name[ERROR_MAX];
    char error_message[ERROR_MAX];
    bool observed_time_valid;
    uint64_t observed_monotonic_usec;
};

struct sensor_reading {
    int channel;
    char key[CAPABILITY_MAX];
    double celsius;
    bool valid;
    uint64_t age_usec;
};

static int json_string(FILE *out, const char *value)
{
    static const char hex[] = "0123456789abcdef";
    if (fputc('"', out) == EOF) return -1;
    for (const unsigned char *p = (const unsigned char *)value; *p; p++) {
        switch (*p) {
        case '"': if (fputs("\\\"", out) == EOF) return -1; break;
        case '\\': if (fputs("\\\\", out) == EOF) return -1; break;
        case '\b': if (fputs("\\b", out) == EOF) return -1; break;
        case '\f': if (fputs("\\f", out) == EOF) return -1; break;
        case '\n': if (fputs("\\n", out) == EOF) return -1; break;
        case '\r': if (fputs("\\r", out) == EOF) return -1; break;
        case '\t': if (fputs("\\t", out) == EOF) return -1; break;
        default:
            if (*p < 0x20) {
                if (fprintf(out, "\\u00%c%c", hex[*p >> 4], hex[*p & 0xf]) < 0) return -1;
            } else if (fputc(*p, out) == EOF) return -1;
        }
    }
    return fputc('"', out) == EOF ? -1 : 0;
}

static void copy_error(struct component_status *status, const sd_bus_error *error,
                       const char *fallback_name, const char *fallback_message)
{
    const char *name = error && error->name ? error->name : fallback_name;
    const char *message = error && error->message ? error->message : fallback_message;
    snprintf(status->error_name, sizeof(status->error_name), "%s", name ? name : "unknown");
    snprintf(status->error_message, sizeof(status->error_message), "%s",
             message ? message : "request failed");
}

static bool parse_observation_time(const char *json, uint64_t *observed)
{
    const char *field = strstr(json, "\"observation_age_usec\":");
    if (!field) return false;
    field += strlen("\"observation_age_usec\":");
    if (!strncmp(field, "null", 4)) return false;
    if (*field < '0' || *field > '9') return false;

    errno = 0;
    char *end = NULL;
    uint64_t age = strtoull(field, &end, 10);
    if (errno || end == field || (*end != ',' && *end != '}')) return false;
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0 || now.tv_sec < 0 || now.tv_nsec < 0)
        return false;
    if ((uint64_t)now.tv_sec > UINT64_MAX / 1000000ULL) return false;
    uint64_t current = (uint64_t)now.tv_sec * 1000000ULL + (uint64_t)now.tv_nsec / 1000ULL;
    if (age > current) return false;
    *observed = current - age;
    return true;
}

static int call_method(sd_bus *bus, const char *method, sd_bus_message **reply,
                       sd_bus_error *error)
{
    sd_bus_message *call = NULL;
    int r = sd_bus_message_new_method_call(bus, &call, BUS_NAME, OBJECT_PATH,
                                            INTERFACE, method);
    if (r >= 0) r = sd_bus_call(bus, call, CALL_TIMEOUT_USEC, error, reply);
    sd_bus_message_unref(call);
    return r;
}

static int open_system_bus(sd_bus **bus)
{
#ifdef MACCTL_TEST_SESSION_BUS
    return sd_bus_open_user(bus);
#else
    return sd_bus_open_system(bus);
#endif
}

static int collect_status(struct component_status *status)
{
    sd_bus *bus = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = open_system_bus(&bus);
    if (r < 0) {
        copy_error(status, NULL, "org.freedesktop.DBus.Error.NoServer", strerror(-r));
        return 0;
    }

    r = call_method(bus, "GetVersion", &reply, &error);
    if (r < 0) {
        copy_error(status, &error, "org.freedesktop.DBus.Error.Failed", "GetVersion failed");
        goto unavailable;
    }
    const char *daemon_version = NULL, *api_version = NULL;
    r = sd_bus_message_read(reply, "ss", &daemon_version, &api_version);
    if (r <= 0 || !daemon_version || !api_version ||
        strlen(daemon_version) >= sizeof(status->daemon_version) ||
        strlen(api_version) >= sizeof(status->api_version)) {
        copy_error(status, NULL, "org.maccontrol.Macfand1.Error.InvalidReply",
                   "GetVersion returned an invalid response");
        goto unavailable;
    }
    strcpy(status->daemon_version, daemon_version);
    strcpy(status->api_version, api_version);
    sd_bus_message_unref(reply);
    reply = NULL;
    sd_bus_error_free(&error);

    r = call_method(bus, "GetStatus", &reply, &error);
    if (r < 0) {
        copy_error(status, &error, "org.freedesktop.DBus.Error.Failed", "GetStatus failed");
        goto unavailable;
    }
    const char *json = NULL;
    r = sd_bus_message_read(reply, "s", &json);
    if (r <= 0 || !json || strlen(json) >= sizeof(status->status) ||
        json[0] != '{' || json[strlen(json) - 1] != '}') {
        copy_error(status, NULL, "org.maccontrol.Macfand1.Error.InvalidReply",
                   "GetStatus returned an invalid response");
        goto unavailable;
    }
    strcpy(status->status, json);
    status->observed_time_valid = parse_observation_time(
        status->status, &status->observed_monotonic_usec);
    sd_bus_message_unref(reply);
    reply = NULL;
    sd_bus_error_free(&error);

    r = call_method(bus, "GetCapabilities", &reply, &error);
    if (r < 0) {
        copy_error(status, &error, "org.freedesktop.DBus.Error.Failed", "GetCapabilities failed");
        goto unavailable;
    }
    r = sd_bus_message_enter_container(reply, 'a', "s");
    if (r <= 0) {
        copy_error(status, NULL, "org.maccontrol.Macfand1.Error.InvalidReply",
                   "GetCapabilities returned an invalid response");
        goto unavailable;
    }
    const char *capability = NULL;
    while ((r = sd_bus_message_read(reply, "s", &capability)) > 0) {
        if (status->capability_count == CAPABILITY_COUNT_MAX || !capability ||
            strlen(capability) >= CAPABILITY_MAX) {
            copy_error(status, NULL, "org.maccontrol.Macfand1.Error.InvalidReply",
                       "capability response exceeds client limits");
            goto unavailable;
        }
        strcpy(status->capabilities[status->capability_count++], capability);
    }
    if (r < 0 || sd_bus_message_exit_container(reply) < 0) {
        copy_error(status, NULL, "org.maccontrol.Macfand1.Error.InvalidReply",
                   "GetCapabilities could not be decoded");
        goto unavailable;
    }
    status->available = true;
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    sd_bus_unref(bus);
    return 0;

unavailable:
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    sd_bus_unref(bus);
    return 0;
}

static int collect_sensors(struct sensor_reading *sensors, size_t *count,
                           char *error_name, size_t error_name_size,
                           char *error_message, size_t error_message_size)
{
    sd_bus *bus = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = open_system_bus(&bus);
    if (r < 0) {
        snprintf(error_name, error_name_size, "%s", "org.freedesktop.DBus.Error.NoServer");
        snprintf(error_message, error_message_size, "%s", strerror(-r));
        return 0;
    }
    r = call_method(bus, "GetSensors", &reply, &error);
    if (r < 0) {
        snprintf(error_name, error_name_size, "%s",
                 error.name ? error.name : "org.freedesktop.DBus.Error.Failed");
        snprintf(error_message, error_message_size, "%s",
                 error.message ? error.message : "GetSensors failed");
        goto done;
    }
    r = sd_bus_message_enter_container(reply, 'a', "(isdbt)");
    if (r <= 0) {
        snprintf(error_name, error_name_size, "%s", "org.maccontrol.Macfand1.Error.InvalidReply");
        snprintf(error_message, error_message_size, "%s", "GetSensors returned an invalid response");
        goto done;
    }
    while ((r = sd_bus_message_enter_container(reply, 'r', "isdbt")) > 0) {
        int channel;
        const char *key = NULL;
        double celsius;
        int valid;
        uint64_t age;
        r = sd_bus_message_read(reply, "isdbt", &channel, &key, &celsius, &valid, &age);
        if (r <= 0 || !key || strlen(key) >= CAPABILITY_MAX ||
            *count >= SENSOR_COUNT_MAX || (valid != 0 && valid != 1)) {
            snprintf(error_name, error_name_size, "%s", "org.maccontrol.Macfand1.Error.InvalidReply");
            snprintf(error_message, error_message_size, "%s", "GetSensors response exceeds client limits or is malformed");
            goto done;
        }
        struct sensor_reading *sensor = &sensors[(*count)++];
        sensor->channel = channel;
        strcpy(sensor->key, key);
        sensor->celsius = celsius;
        sensor->valid = valid;
        sensor->age_usec = age;
        r = sd_bus_message_exit_container(reply);
        if (r < 0) goto invalid;
    }
    if (r < 0 || sd_bus_message_exit_container(reply) < 0) goto invalid;
    goto done;

invalid:
    snprintf(error_name, error_name_size, "%s", "org.maccontrol.Macfand1.Error.InvalidReply");
    snprintf(error_message, error_message_size, "%s", "GetSensors response could not be decoded");
    *count = 0;
done:
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    sd_bus_unref(bus);
    return 0;
}

static int print_sensors(const struct sensor_reading *sensors, size_t count,
                         const char *error_name, const char *error_message, bool json)
{
    if (error_name[0]) {
        if (json) {
            fputs("{\"schema_version\":1,\"sensors\":null,\"error\":{\"name\":", stdout);
            json_string(stdout, error_name);
            fputs(",\"message\":", stdout);
            json_string(stdout, error_message);
            fputs("}}\n", stdout);
        } else {
            printf("Sensors unavailable: %s: %s\n", error_name, error_message);
        }
        return ferror(stdout) ? 1 : 0;
    }
    if (json) {
        fputs("{\"schema_version\":1,\"sensors\":[", stdout);
        for (size_t i = 0; i < count; i++) {
            const struct sensor_reading *sensor = &sensors[i];
            if (i) putchar(',');
            printf("{\"channel\":%d,\"key\":", sensor->channel);
            json_string(stdout, sensor->key);
            fputs(",\"celsius\":", stdout);
            if (sensor->valid && isfinite(sensor->celsius)) printf("%.3f", sensor->celsius);
            else fputs("null", stdout);
            printf(",\"valid\":%s,\"age_usec\":", sensor->valid ? "true" : "false");
            if (sensor->age_usec == UINT64_MAX) fputs("null", stdout);
            else printf("%" PRIu64, sensor->age_usec);
            putchar('}');
        }
        fputs("]}\n", stdout);
    } else {
        if (!count) puts("No temperature sensors are configured.");
        for (size_t i = 0; i < count; i++) {
            const struct sensor_reading *sensor = &sensors[i];
            printf("%s (channel %d): ", sensor->key, sensor->channel);
            if (sensor->valid && isfinite(sensor->celsius)) printf("%.1f C", sensor->celsius);
            else printf("unavailable");
            if (sensor->age_usec == UINT64_MAX) puts(" (age unavailable)");
            else printf(" (age %" PRIu64 " usec)\n", sensor->age_usec);
        }
    }
    return ferror(stdout) ? 1 : 0;
}

static int print_json(const struct component_status *status)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0 || now.tv_sec < 0 || now.tv_nsec < 0) {
        fprintf(stderr, "macctl: cannot read monotonic clock: %s\n", strerror(errno));
        return 1;
    }
    uint64_t now_usec = (uint64_t)now.tv_sec * 1000000ULL + (uint64_t)now.tv_nsec / 1000ULL;
    if (printf("{\"schema_version\":1,\"generated_monotonic_usec\":%" PRIu64
               ",\"components\":{\"macfand\":{\"availability\":\"%s\"",
               now_usec, status->available ? "available" : "unavailable") < 0)
        return 1;
    if (status->available) {
        char *end = NULL;
        errno = 0;
        unsigned long api = strtoul(status->api_version, &end, 10);
        if (errno || end == status->api_version || *end || api > UINT32_MAX) {
            fprintf(stderr, "macctl: invalid macfand API version\n");
            return 1;
        }
        if (fputs(",\"daemon_version\":", stdout) == EOF ||
            json_string(stdout, status->daemon_version) < 0 ||
            printf(",\"api_major\":%lu,\"observed_monotonic_usec\":", api) < 0) return 1;
        if (status->observed_time_valid) {
            if (printf("%" PRIu64, status->observed_monotonic_usec) < 0) return 1;
        } else if (fputs("null", stdout) == EOF) return 1;
        if (fputs(",\"capabilities\":[", stdout) == EOF) return 1;
        for (size_t i = 0; i < status->capability_count; i++) {
            if (i && fputc(',', stdout) == EOF) return 1;
            if (json_string(stdout, status->capabilities[i]) < 0) return 1;
        }
        if (fputs("],\"status\":", stdout) == EOF ||
            fputs(status->status, stdout) == EOF || fputc('}', stdout) == EOF)
            return 1;
    } else {
        if (fputs(",\"daemon_version\":null,\"api_major\":null,\"observed_monotonic_usec\":null,\"capabilities\":[],\"error\":{\"name\":",
                  stdout) == EOF || json_string(stdout, status->error_name) < 0 ||
            fputs(",\"message\":", stdout) == EOF ||
            json_string(stdout, status->error_message) < 0 ||
            fputs("}},\"maccontrold\":{\"availability\":\"unavailable\",\"daemon_version\":null,\"api_major\":null,\"observed_monotonic_usec\":null,\"capabilities\":[],\"error\":{\"name\":\"org.freedesktop.DBus.Error.ServiceUnknown\",\"message\":\"maccontrold service is not implemented in this build\"}}}}\n", stdout) == EOF)
            return 1;
        return ferror(stdout) ? 1 : 0;
    }
    if (fputs(",\"maccontrold\":{\"availability\":\"unavailable\",\"daemon_version\":null,\"api_major\":null,\"observed_monotonic_usec\":null,\"capabilities\":[],\"error\":{\"name\":\"org.freedesktop.DBus.Error.ServiceUnknown\",\"message\":\"maccontrold service is not implemented in this build\"}}}}\n", stdout) == EOF)
        return 1;
    return 0;
}

static int print_human(const struct component_status *status)
{
    if (!status->available) {
        printf("macfand: unavailable\nError: %s: %s\n", status->error_name,
               status->error_message);
        puts("maccontrold: unavailable (service is not implemented in this build)");
        return 0;
    }
    printf("macfand: available (version %s, API %s)\n", status->daemon_version,
           status->api_version);
    puts("maccontrold: unavailable (service is not implemented in this build)");
    printf("Observation time: ");
    if (status->observed_time_valid)
        printf("monotonic %" PRIu64 " usec\n", status->observed_monotonic_usec);
    else
        puts("unavailable");
    printf("Status: %s\nCapabilities:", status->status);
    for (size_t i = 0; i < status->capability_count; i++)
        printf("\n  %s", status->capabilities[i]);
    putchar('\n');
    return ferror(stdout) ? 1 : 0;
}

static void usage(FILE *out)
{
    fputs("Usage: macctl status [--json]\n"
          "       macctl info [--json]\n"
          "       macctl sensors [--json]\n"
          "       macctl --help\n"
          "       macctl --version\n", out);
}

int main(int argc, char **argv)
{
    bool json = false;
    bool sensors_command = false;
    if (argc == 2 && !strcmp(argv[1], "--help")) {
        usage(stdout);
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--version")) {
        puts("macctl " MACCTL_VERSION);
        return 0;
    }
    if ((argc < 2 || argc > 3) ||
        (strcmp(argv[1], "status") && strcmp(argv[1], "info") &&
         strcmp(argv[1], "sensors")) ||
        (argc == 3 && strcmp(argv[2], "--json"))) {
        usage(stderr);
        return 2;
    }
    json = argc == 3;
    sensors_command = !strcmp(argv[1], "sensors");

    if (sensors_command) {
        struct sensor_reading sensors[SENSOR_COUNT_MAX] = {0};
        size_t count = 0;
        char error_name[ERROR_MAX] = {0};
        char error_message[ERROR_MAX] = {0};
        collect_sensors(sensors, &count, error_name, sizeof(error_name),
                        error_message, sizeof(error_message));
        return print_sensors(sensors, count, error_name, error_message, json);
    }

    struct component_status status = {0};
    collect_status(&status);
    return json ? print_json(&status) : print_human(&status);
}
