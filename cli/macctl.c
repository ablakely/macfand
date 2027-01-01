#define _GNU_SOURCE
#include "power_profile.h"
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-login.h>

#define BUS_NAME "org.maccontrol.Macfand1"
#define OBJECT_PATH "/org/maccontrol/Macfand1"
#define INTERFACE "org.maccontrol.Macfand1"
#define PLATFORM_BUS_NAME "org.maccontrol.Maccontrold1"
#define PLATFORM_OBJECT_PATH "/org/maccontrol/Maccontrold1"
#define PLATFORM_INTERFACE "org.maccontrol.Maccontrold1"
#define CALL_TIMEOUT_USEC (2ULL * 1000000ULL)
#define MUTATION_TIMEOUT_USEC (40ULL * 1000000ULL)
#define STATUS_MAX 4096
#define PLATFORM_REPLY_MAX (1024U * 1024U)
#define ERROR_MAX 512
#define VERSION_MAX 128
#define API_MAX 32
#define CAPABILITY_MAX 64
#define CAPABILITY_COUNT_MAX 128
#define SENSOR_COUNT_MAX 256
#define FAN_COUNT_MAX 32
#define PROFILE_COUNT_MAX 32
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

struct platform_status {
    bool available;
    char daemon_version[VERSION_MAX];
    char api_version[API_MAX];
    char error_name[ERROR_MAX];
    char error_message[ERROR_MAX];
    char *capabilities_json;
    char *results_json;
};

struct sensor_reading {
    int channel;
    char key[CAPABILITY_MAX];
    double celsius;
    bool valid;
    uint64_t age_usec;
};

struct fan_reading {
    int id;
    int requested_rpm;
    int actual_rpm;
    int minimum_rpm;
    int maximum_rpm;
    bool rpm_valid;
    bool controlled;
    bool telemetry_seen;
    uint64_t rpm_age_usec;
};

struct thermal_sample {
    uint64_t monotonic_usec;
    double maximum_celsius;
    bool valid;
    bool emergency;
};

struct json_cursor {
    const unsigned char *current;
    const unsigned char *end;
    unsigned int depth;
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

static void json_skip_space(struct json_cursor *cursor)
{
    while (cursor->current < cursor->end &&
           (*cursor->current == ' ' || *cursor->current == '\t' ||
            *cursor->current == '\r' || *cursor->current == '\n'))
        cursor->current++;
}

static bool json_parse_value(struct json_cursor *cursor);

static bool json_parse_string(struct json_cursor *cursor)
{
    if (cursor->current == cursor->end || *cursor->current++ != '"') return false;
    while (cursor->current < cursor->end) {
        unsigned char ch = *cursor->current++;
        if (ch == '"') return true;
        if (ch < 0x20) return false;
        if (ch != '\\') continue;
        if (cursor->current == cursor->end) return false;
        ch = *cursor->current++;
        if (ch == '"' || ch == '\\' || ch == '/' || ch == 'b' ||
            ch == 'f' || ch == 'n' || ch == 'r' || ch == 't') continue;
        if (ch != 'u' || cursor->end - cursor->current < 4) return false;
        for (int i = 0; i < 4; i++) {
            ch = *cursor->current++;
            if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
                  (ch >= 'A' && ch <= 'F'))) return false;
        }
    }
    return false;
}

static bool json_parse_number(struct json_cursor *cursor)
{
    const unsigned char *start = cursor->current;
    if (cursor->current < cursor->end && *cursor->current == '-') cursor->current++;
    if (cursor->current == cursor->end) return false;
    if (*cursor->current == '0') {
        cursor->current++;
        if (cursor->current < cursor->end &&
            *cursor->current >= '0' && *cursor->current <= '9') return false;
    } else {
        if (*cursor->current < '1' || *cursor->current > '9') return false;
        while (cursor->current < cursor->end &&
               *cursor->current >= '0' && *cursor->current <= '9')
            cursor->current++;
    }
    if (cursor->current < cursor->end && *cursor->current == '.') {
        cursor->current++;
        if (cursor->current == cursor->end ||
            *cursor->current < '0' || *cursor->current > '9') return false;
        while (cursor->current < cursor->end &&
               *cursor->current >= '0' && *cursor->current <= '9')
            cursor->current++;
    }
    if (cursor->current < cursor->end &&
        (*cursor->current == 'e' || *cursor->current == 'E')) {
        cursor->current++;
        if (cursor->current < cursor->end &&
            (*cursor->current == '+' || *cursor->current == '-'))
            cursor->current++;
        if (cursor->current == cursor->end ||
            *cursor->current < '0' || *cursor->current > '9') return false;
        while (cursor->current < cursor->end &&
               *cursor->current >= '0' && *cursor->current <= '9')
            cursor->current++;
    }
    return cursor->current > start;
}

static bool json_parse_container(struct json_cursor *cursor, unsigned char close,
                                 bool object)
{
    if (++cursor->depth > 32) return false;
    cursor->current++;
    json_skip_space(cursor);
    if (cursor->current < cursor->end && *cursor->current == close) {
        cursor->current++;
        cursor->depth--;
        return true;
    }
    for (;;) {
        if (object) {
            if (!json_parse_string(cursor)) return false;
            json_skip_space(cursor);
            if (cursor->current == cursor->end || *cursor->current++ != ':')
                return false;
            json_skip_space(cursor);
        }
        if (!json_parse_value(cursor)) return false;
        json_skip_space(cursor);
        if (cursor->current == cursor->end) return false;
        if (*cursor->current == close) {
            cursor->current++;
            cursor->depth--;
            return true;
        }
        if (*cursor->current++ != ',') return false;
        json_skip_space(cursor);
    }
}

static bool json_parse_value(struct json_cursor *cursor)
{
    json_skip_space(cursor);
    if (cursor->current == cursor->end) return false;
    switch (*cursor->current) {
    case '"': return json_parse_string(cursor);
    case '{': return json_parse_container(cursor, '}', true);
    case '[': return json_parse_container(cursor, ']', false);
    case 't':
        if (cursor->end - cursor->current < 4 ||
            memcmp(cursor->current, "true", 4)) return false;
        cursor->current += 4;
        return true;
    case 'f':
        if (cursor->end - cursor->current < 5 ||
            memcmp(cursor->current, "false", 5)) return false;
        cursor->current += 5;
        return true;
    case 'n':
        if (cursor->end - cursor->current < 4 ||
            memcmp(cursor->current, "null", 4)) return false;
        cursor->current += 4;
        return true;
    default: return json_parse_number(cursor);
    }
}

static bool json_object_valid(const char *json)
{
    struct json_cursor cursor = {
        .current = (const unsigned char *)json,
        .end = (const unsigned char *)json + strlen(json),
    };
    json_skip_space(&cursor);
    if (cursor.current == cursor.end || *cursor.current != '{' ||
        !json_parse_value(&cursor)) return false;
    json_skip_space(&cursor);
    return cursor.current == cursor.end;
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

static bool message_consumed(const sd_bus_message *message)
{
    return sd_bus_message_at_end((sd_bus_message *)message, 1) > 0;
}

static bool api_major_valid(const char *version)
{
    if (!version || !version[0]) return false;
    for (const unsigned char *p = (const unsigned char *)version; *p; p++)
        if (*p < '0' || *p > '9') return false;
    errno = 0;
    char *end = NULL;
    unsigned long major = strtoul(version, &end, 10);
    return !errno && end && !*end && major > 0 && major <= UINT32_MAX;
}

static bool parse_observation_time(const char *json, uint64_t *observed)
{
    struct json_cursor cursor = {
        .current = (const unsigned char *)json,
        .end = (const unsigned char *)json + strlen(json),
    };
    json_skip_space(&cursor);
    if (cursor.current == cursor.end || *cursor.current++ != '{') return false;
    uint64_t age = 0;
    bool found = false;
    for (;;) {
        json_skip_space(&cursor);
        const unsigned char *key_start = cursor.current;
        if (!json_parse_string(&cursor)) return false;
        size_t key_size = (size_t)(cursor.current - key_start);
        static const char age_key[] = "\"observation_age_usec\"";
        bool is_age = key_size == sizeof(age_key) - 1 &&
                      !memcmp(key_start, age_key, sizeof(age_key) - 1);
        json_skip_space(&cursor);
        if (cursor.current == cursor.end || *cursor.current++ != ':') return false;
        json_skip_space(&cursor);
        if (is_age) {
            if (found) return false;
            found = true;
            if (cursor.current == cursor.end || *cursor.current < '0' ||
                *cursor.current > '9') return false;
            age = 0;
            do {
                unsigned int digit = *cursor.current++ - '0';
                if (age > (UINT64_MAX - digit) / 10) return false;
                age = age * 10 + digit;
            } while (cursor.current < cursor.end && *cursor.current >= '0' &&
                     *cursor.current <= '9');
        } else if (!json_parse_value(&cursor)) {
            return false;
        }
        json_skip_space(&cursor);
        if (cursor.current == cursor.end) return false;
        if (*cursor.current == '}') {
            cursor.current++;
            break;
        }
        if (*cursor.current++ != ',') return false;
    }
    json_skip_space(&cursor);
    if (cursor.current != cursor.end || !found) return false;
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

static int platform_call(sd_bus *bus, const char *method,
                         sd_bus_message **reply, sd_bus_error *error)
{
    sd_bus_message *call = NULL;
    int r = sd_bus_message_new_method_call(bus, &call, PLATFORM_BUS_NAME,
        PLATFORM_OBJECT_PATH, PLATFORM_INTERFACE, method);
    if (r >= 0) r = sd_bus_call(bus, call, CALL_TIMEOUT_USEC, error, reply);
    sd_bus_message_unref(call);
    return r;
}

static int json_message_value(FILE *out, sd_bus_message *message,
                              unsigned int depth)
{
    if (depth > 32U) return -E2BIG;
    char type = 0;
    const char *contents = NULL;
    int r = sd_bus_message_peek_type(message, &type, &contents);
    if (r <= 0) return r < 0 ? r : -ENODATA;
    switch (type) {
    case 's':
    case 'o':
    case 'g': {
        const char *value = NULL;
        r = sd_bus_message_read_basic(message, type, &value);
        if (r < 0 || !value) return r < 0 ? r : -EBADMSG;
        return json_string(out, value);
    }
    case 'b': {
        int value = 0;
        r = sd_bus_message_read_basic(message, type, &value);
        if (r < 0) return r;
        return fputs(value ? "true" : "false", out) == EOF ? -EIO : 0;
    }
    case 'y': {
        uint8_t value = 0;
        r = sd_bus_message_read_basic(message, type, &value);
        if (r < 0) return r;
        return fprintf(out, "%u", (unsigned int)value) < 0 ? -EIO : 0;
    }
    case 'n': {
        int16_t value = 0;
        r = sd_bus_message_read_basic(message, type, &value);
        if (r < 0) return r;
        return fprintf(out, "%d", (int)value) < 0 ? -EIO : 0;
    }
    case 'q': {
        uint16_t value = 0;
        r = sd_bus_message_read_basic(message, type, &value);
        if (r < 0) return r;
        return fprintf(out, "%u", (unsigned int)value) < 0 ? -EIO : 0;
    }
    case 'i': {
        int32_t value = 0;
        r = sd_bus_message_read_basic(message, type, &value);
        if (r < 0) return r;
        return fprintf(out, "%" PRId32, value) < 0 ? -EIO : 0;
    }
    case 'u': {
        uint32_t value = 0;
        r = sd_bus_message_read_basic(message, type, &value);
        if (r < 0) return r;
        return fprintf(out, "%" PRIu32, value) < 0 ? -EIO : 0;
    }
    case 'x': {
        int64_t value = 0;
        r = sd_bus_message_read_basic(message, type, &value);
        if (r < 0) return r;
        return fprintf(out, "%" PRId64, value) < 0 ? -EIO : 0;
    }
    case 't': {
        uint64_t value = 0;
        r = sd_bus_message_read_basic(message, type, &value);
        if (r < 0) return r;
        return fprintf(out, "%" PRIu64, value) < 0 ? -EIO : 0;
    }
    case 'd': {
        double value = 0.0;
        r = sd_bus_message_read_basic(message, type, &value);
        if (r < 0) return r;
        if (!isfinite(value))
            return fputs("null", out) == EOF ? -EIO : 0;
        return fprintf(out, "%.17g", value) < 0 ? -EIO : 0;
    }
    case 'v': {
        if (!contents) return -EBADMSG;
        r = sd_bus_message_enter_container(message, 'v', contents);
        if (r <= 0) return r < 0 ? r : -EBADMSG;
        r = json_message_value(out, message, depth + 1U);
        if (r >= 0) r = sd_bus_message_exit_container(message);
        return r;
    }
    case 'a': {
        if (!contents) return -EBADMSG;
        bool object = contents[0] == '{';
        r = sd_bus_message_enter_container(message, 'a', contents);
        if (r < 0) return r;
        if (fputc(object ? '{' : '[', out) == EOF) return -EIO;
        bool first = true;
        while ((r = sd_bus_message_peek_type(message, &type, &contents)) > 0) {
            if (!first && fputc(',', out) == EOF) return -EIO;
            first = false;
            if (object) {
                r = sd_bus_message_enter_container(message, 'e', contents);
                if (r <= 0) return r < 0 ? r : -EBADMSG;
                r = json_message_value(out, message, depth + 1U);
                if (r >= 0 && fputc(':', out) == EOF) r = -EIO;
                if (r >= 0) r = json_message_value(out, message, depth + 1U);
                if (r >= 0) r = sd_bus_message_exit_container(message);
            } else {
                r = json_message_value(out, message, depth + 1U);
            }
            if (r < 0) return r;
        }
        if (r < 0) return r;
        if (fputc(object ? '}' : ']', out) == EOF) return -EIO;
        return sd_bus_message_exit_container(message);
    }
    case 'r': {
        r = sd_bus_message_enter_container(message, 'r', contents);
        if (r <= 0) return r < 0 ? r : -EBADMSG;
        if (fputc('[', out) == EOF) return -EIO;
        bool first = true;
        while ((r = sd_bus_message_peek_type(message, &type, &contents)) > 0) {
            if (!first && fputc(',', out) == EOF) return -EIO;
            first = false;
            r = json_message_value(out, message, depth + 1U);
            if (r < 0) return r;
        }
        if (r < 0) return r;
        if (fputc(']', out) == EOF) return -EIO;
        return sd_bus_message_exit_container(message);
    }
    default:
        return -EOPNOTSUPP;
    }
}

static int platform_reply_json(sd_bus_message *reply, char **json)
{
    char *buffer = calloc(PLATFORM_REPLY_MAX + 1U, 1U);
    if (!buffer) return -ENOMEM;
    FILE *stream = fmemopen(buffer, PLATFORM_REPLY_MAX + 1U, "w");
    if (!stream) {
        int saved_errno = errno;
        free(buffer);
        return -saved_errno;
    }
    int r = json_message_value(stream, reply, 0U);
    if (r >= 0 && !message_consumed(reply)) r = -EBADMSG;
    long end = ftell(stream);
    if ((end < 0 || ferror(stream)) && r >= 0)
        r = ferror(stream) ? -E2BIG : -EIO;
    int close_result = fclose(stream);
    if (close_result != 0 && r >= 0) r = -EIO;
    if (r >= 0 && (uint64_t)end > PLATFORM_REPLY_MAX) r = -E2BIG;
    if (r >= 0) {
        *json = strndup(buffer, (size_t)end);
        if (!*json) r = -ENOMEM;
    }
    free(buffer);
    return r;
}

static int session_display_bus_name(char **name, char *error_message,
                                    size_t error_message_size)
{
    char *session_id = NULL;
#ifdef MACCTL_TEST_SESSION_BUS
    const char *test_session = getenv("XDG_SESSION_ID");
    if (test_session && *test_session) session_id = strdup(test_session);
    else {
        snprintf(error_message, error_message_size,
                 "XDG_SESSION_ID is required for the session display test");
        return -EINVAL;
    }
#else
    int r = sd_pid_get_session(getpid(), &session_id);
    if (r < 0) {
        snprintf(error_message, error_message_size,
                 "Unable to identify the caller's logind session");
        return r;
    }
#endif
    size_t length = session_id ? strnlen(session_id, 65U) : 0U;
    if (!length || length > 64U) {
        free(session_id);
        snprintf(error_message, error_message_size,
                 "The caller's session identifier is missing or too long");
        return -EINVAL;
    }
    static const char hex[] = "0123456789abcdef";
    static const char prefix[] =
        "org.maccontrol.Maccontrold.Session.S_";
    size_t prefix_size = sizeof(prefix) - 1U;
    char *result = malloc(prefix_size + length * 2U + 1U);
    if (!result) {
        free(session_id);
        snprintf(error_message, error_message_size,
                 "Unable to allocate the session bus name");
        return -ENOMEM;
    }
    memcpy(result, prefix, prefix_size);
    for (size_t i = 0; i < length; i++) {
        unsigned char byte = (unsigned char)session_id[i];
        result[prefix_size + i * 2U] = hex[byte >> 4];
        result[prefix_size + i * 2U + 1U] = hex[byte & 0x0fU];
    }
    result[prefix_size + length * 2U] = '\0';
    free(session_id);
    *name = result;
    return 0;
}

static int report_session_display_error(bool json, const char *name,
                                         const char *message)
{
    if (json) {
        printf("{\"schema_version\":1,\"session_display\":{\"available\":false,\"error\":{\"name\":");
        json_string(stdout, name ? name :
                    "org.freedesktop.DBus.Error.Failed");
        fputs(",\"message\":", stdout);
        json_string(stdout, message ? message : "session display query failed");
        fputs("}}}\n", stdout);
    } else {
        fprintf(stderr, "macctl: session display topology unavailable: %s\n",
                message ? message : "session display query failed");
    }
    return 1;
}

static int display_session_topology(bool json)
{
    char *bus_name = NULL;
    char error_message[ERROR_MAX] = {0};
    int r = session_display_bus_name(&bus_name, error_message,
                                    sizeof(error_message));
    if (r < 0)
        return report_session_display_error(json,
            "org.maccontrol.Maccontrold.Session.Error.InvalidSession",
            error_message);

    sd_bus *bus = NULL;
    sd_bus_message *call = NULL, *reply = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    r = sd_bus_open_user(&bus);
    if (r >= 0)
        r = sd_bus_message_new_method_call(bus, &call, bus_name,
            "/org/maccontrol/Maccontrold/Session",
            "org.maccontrol.Maccontrold.Session1", "GetDisplayTopology");
    if (r >= 0)
        r = sd_bus_call(bus, call, CALL_TIMEOUT_USEC, &error, &reply);
    free(bus_name);
    sd_bus_message_unref(call);
    if (r < 0) {
        int result = report_session_display_error(json,
            error.name ? error.name :
                "org.freedesktop.DBus.Error.ServiceUnknown",
            error.message ? error.message : strerror(-r));
        sd_bus_error_free(&error);
        sd_bus_message_unref(reply);
        sd_bus_unref(bus);
        return result;
    }

    char *topology = NULL;
    r = platform_reply_json(reply, &topology);
    if (r < 0) {
        int result = report_session_display_error(json,
            "org.maccontrol.Maccontrold.Session.Error.InvalidReply",
            "GetDisplayTopology returned an invalid or oversized response");
        free(topology);
        sd_bus_error_free(&error);
        sd_bus_message_unref(reply);
        sd_bus_unref(bus);
        return result;
    }
    if (json) {
        printf("{\"schema_version\":1,\"session_display\":{\"available\":true,\"api_major\":1,\"topology\":%s}}\n",
               topology);
    } else {
        printf("Session display topology (API 1):\n%s\n", topology);
    }
    free(topology);
    sd_bus_error_free(&error);
    sd_bus_message_unref(reply);
    sd_bus_unref(bus);
    return ferror(stdout) ? 1 : 0;
}

static void platform_error_json(FILE *out, const sd_bus_error *error,
                                const char *fallback)
{
    const char *name = error && error->name ? error->name :
                       "org.freedesktop.DBus.Error.Failed";
    const char *message = error && error->message ? error->message : fallback;
    fputs("{\"error\":{\"name\":", out);
    json_string(out, name);
    fputs(",\"message\":", out);
    json_string(out, message ? message : "platform query failed");
    fputs("}}", out);
}

static int open_system_bus(sd_bus **bus);
static void set_error(char *name, size_t name_size, char *message,
                      size_t message_size, const char *error_name,
                      const char *error_message);

static int request_profile(const char *profile, char *selected, size_t selected_size,
                           char *error_name, size_t error_name_size,
                           char *error_message, size_t error_message_size)
{
    sd_bus *bus = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *call = NULL, *reply = NULL;
    int r = open_system_bus(&bus);
    if (r < 0) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  "org.freedesktop.DBus.Error.NoServer", strerror(-r));
        return -1;
    }
    r = sd_bus_message_new_method_call(bus, &call, BUS_NAME, OBJECT_PATH,
                                       INTERFACE, "SetProfile");
    if (r >= 0) r = sd_bus_message_append(call, "s", profile);
    if (r >= 0)
        r = sd_bus_call(bus, call, MUTATION_TIMEOUT_USEC, &error, &reply);
    if (r < 0) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  error.name ? error.name : "org.freedesktop.DBus.Error.Failed",
                  error.message ? error.message : "profile request failed");
        r = -1;
        goto done;
    }
    const char *effective = NULL;
    r = sd_bus_message_read(reply, "s", &effective);
    if (r <= 0 || !effective || !effective[0] ||
        strlen(effective) >= selected_size || !message_consumed(reply)) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  "org.maccontrol.Macfand1.Error.InvalidReply",
                  "SetProfile returned an invalid response");
        r = -1;
        goto done;
    }
    strcpy(selected, effective);
    r = 0;
done:
    sd_bus_message_unref(call);
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    sd_bus_unref(bus);
    return r;
}

static int request_reload(bool *accepted, char *error_name,
                          size_t error_name_size, char *error_message,
                          size_t error_message_size)
{
    sd_bus *bus = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = open_system_bus(&bus);
    if (r < 0) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  "org.freedesktop.DBus.Error.NoServer", strerror(-r));
        return -1;
    }
    sd_bus_message *call = NULL;
    r = sd_bus_message_new_method_call(bus, &call, BUS_NAME, OBJECT_PATH,
                                       INTERFACE, "RequestReload");
    if (r >= 0)
        r = sd_bus_call(bus, call, MUTATION_TIMEOUT_USEC, &error, &reply);
    sd_bus_message_unref(call);
    if (r < 0) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  error.name ? error.name : "org.freedesktop.DBus.Error.Failed",
                  error.message ? error.message : "reload request failed");
        goto fail;
    }
    int result;
    r = sd_bus_message_read(reply, "b", &result);
    if (r <= 0 || (result != 0 && result != 1) || !message_consumed(reply)) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  "org.maccontrol.Macfand1.Error.InvalidReply",
                  "RequestReload returned an invalid response");
        goto fail;
    }
    *accepted = result;
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    sd_bus_unref(bus);
    return 0;
fail:
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    sd_bus_unref(bus);
    return -1;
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
        !daemon_version[0] || !api_version[0] ||
        !api_major_valid(api_version) ||
        strlen(daemon_version) >= sizeof(status->daemon_version) ||
        strlen(api_version) >= sizeof(status->api_version) ||
        !message_consumed(reply)) {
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
        !message_consumed(reply) ||
        !json_object_valid(json)) {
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
    if (r < 0 || sd_bus_message_exit_container(reply) < 0 ||
        !message_consumed(reply)) {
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

static void platform_status_free(struct platform_status *status)
{
    free(status->capabilities_json);
    free(status->results_json);
    status->capabilities_json = NULL;
    status->results_json = NULL;
}

static void print_platform_component_json(const struct platform_status *status)
{
    if (!status->available) {
        fputs("{\"availability\":\"unavailable\",\"daemon_version\":null,\"api_major\":null,\"capabilities\":null,\"results\":null,\"error\":{\"name\":",
              stdout);
        json_string(stdout, status->error_name[0] ? status->error_name :
            "org.freedesktop.DBus.Error.ServiceUnknown");
        fputs(",\"message\":", stdout);
        json_string(stdout, status->error_message[0] ? status->error_message :
            "maccontrold is unavailable");
        fputs("}}", stdout);
        return;
    }
    char *end = NULL;
    errno = 0;
    unsigned long api = strtoul(status->api_version, &end, 10);
    if (errno || end == status->api_version || !end || *end ||
        api > UINT32_MAX) {
        fputs("{\"availability\":\"unavailable\",\"error\":{\"name\":\"org.maccontrol.Maccontrold1.Error.InvalidReply\",\"message\":\"invalid API major\"}}",
              stdout);
        return;
    }
    fputs("{\"availability\":\"available\",\"daemon_version\":", stdout);
    json_string(stdout, status->daemon_version);
    printf(",\"api_major\":%lu,\"capabilities\":%s,\"results\":%s}",
        api, status->capabilities_json ? status->capabilities_json : "null",
        status->results_json ? status->results_json : "{}");
}

static int print_platform_command(const char *command,
                                  const char *operation,
                                  const struct platform_status *status,
                                  bool json)
{
    if (json) {
        fputs("{\"schema_version\":1,\"components\":{\"maccontrold\":",
              stdout);
        print_platform_component_json(status);
        fputs("}}\n", stdout);
    } else if (!status->available) {
        printf("maccontrold: unavailable\nError: %s: %s\n",
               status->error_name, status->error_message);
    } else {
        printf("maccontrold: available (version %s, API %s)\n",
               status->daemon_version, status->api_version);
        if (status->capabilities_json)
            printf("Capabilities: %s\n", status->capabilities_json);
        if (status->results_json)
            printf("%s %s observations: %s\n", command, operation,
                   status->results_json);
    }
    return (!status->available || ferror(stdout)) ? 1 : 0;
}

static const char *const *platform_methods_for(const char *command,
                                                const char *operation,
                                                size_t *count)
{
    static const char *const status_methods[] = {
        "GetPlatform", "GetGraphicsDevices", "GetPowerStatus",
        "GetDisplayStatus", "GetPowerProfileStatus", "GetCpuPowerStatus",
        "GetPolicyOwnershipStatus"
    };
    static const char *const gpu_methods[] = { "GetGraphicsDevices" };
    static const char *const power_methods[] = {
        "GetPowerStatus", "GetPowerProfileStatus"
    };
    static const char *const battery_methods[] = { "GetPowerStatus" };
    static const char *const display_methods[] = { "GetDisplayStatus" };
    static const char *const cpu_methods[] = {
        "GetCpuPowerStatus", "GetPolicyOwnershipStatus"
    };
    if (!strcmp(command, "status") || !strcmp(command, "diagnostics")) {
        *count = sizeof(status_methods) / sizeof(status_methods[0]);
        return status_methods;
    }
    if (!strcmp(command, "info")) {
        *count = 1U;
        return &status_methods[0];
    }
    if (!strcmp(command, "gpu") &&
        (!strcmp(operation, "status") || !strcmp(operation, "list"))) {
        *count = sizeof(gpu_methods) / sizeof(gpu_methods[0]);
        return gpu_methods;
    }
    if (!strcmp(command, "power")) {
        if (!strcmp(operation, "profiles")) {
            *count = 1U;
            return &power_methods[1];
        }
        if (strcmp(operation, "status")) return NULL;
        *count = sizeof(power_methods) / sizeof(power_methods[0]);
        return power_methods;
    }
    if (!strcmp(command, "battery")) {
        *count = sizeof(battery_methods) / sizeof(battery_methods[0]);
        return battery_methods;
    }
    if (!strcmp(command, "display") || !strcmp(command, "keyboard")) {
        *count = sizeof(display_methods) / sizeof(display_methods[0]);
        return display_methods;
    }
    if (!strcmp(command, "cpu")) {
        *count = sizeof(cpu_methods) / sizeof(cpu_methods[0]);
        return cpu_methods;
    }
    return NULL;
}

static int collect_platform_status(struct platform_status *status,
                                   const char *const *methods,
                                   size_t method_count)
{
    sd_bus *bus = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = open_system_bus(&bus);
    if (r < 0) {
        set_error(status->error_name, sizeof(status->error_name),
                  status->error_message, sizeof(status->error_message),
                  "org.freedesktop.DBus.Error.NoServer", strerror(-r));
        return 0;
    }
    r = platform_call(bus, "GetVersion", &reply, &error);
    if (r < 0) {
        set_error(status->error_name, sizeof(status->error_name),
                  status->error_message, sizeof(status->error_message),
                  error.name ? error.name : "org.freedesktop.DBus.Error.Failed",
                  error.message ? error.message : "GetVersion failed");
        goto done;
    }
    const char *daemon_version = NULL, *api_version = NULL;
    r = sd_bus_message_read(reply, "ss", &daemon_version, &api_version);
    if (r <= 0 || !daemon_version || !daemon_version[0] || !api_version ||
        !api_major_valid(api_version) ||
        strlen(daemon_version) >= sizeof(status->daemon_version) ||
        strlen(api_version) >= sizeof(status->api_version) ||
        !message_consumed(reply)) {
        set_error(status->error_name, sizeof(status->error_name),
                  status->error_message, sizeof(status->error_message),
                  "org.maccontrol.Maccontrold1.Error.InvalidReply",
                  "GetVersion returned an invalid response");
        goto done;
    }
    strcpy(status->daemon_version, daemon_version);
    strcpy(status->api_version, api_version);
    status->available = true;
    sd_bus_message_unref(reply);
    reply = NULL;
    sd_bus_error_free(&error);

    r = platform_call(bus, "GetCapabilities", &reply, &error);
    if (r >= 0) {
        r = platform_reply_json(reply, &status->capabilities_json);
        if (r < 0) {
            status->capabilities_json = strdup("null");
        }
    } else {
        status->capabilities_json = strdup("null");
    }
    sd_bus_message_unref(reply);
    reply = NULL;
    if (!status->capabilities_json) {
        set_error(status->error_name, sizeof(status->error_name),
                  status->error_message, sizeof(status->error_message),
                  "org.freedesktop.DBus.Error.NoMemory", strerror(errno));
        status->available = false;
        goto done;
    }
    sd_bus_error_free(&error);

    size_t results_size = 0U;
    FILE *results = open_memstream(&status->results_json, &results_size);
    if (!results) {
        set_error(status->error_name, sizeof(status->error_name),
                  status->error_message, sizeof(status->error_message),
                  "org.freedesktop.DBus.Error.NoMemory", strerror(errno));
        status->available = false;
        goto done;
    }
    fputc('{', results);
    for (size_t i = 0; i < method_count; i++) {
        if (i) fputc(',', results);
        json_string(results, methods[i]);
        fputc(':', results);
        r = platform_call(bus, methods[i], &reply, &error);
        if (r < 0) {
            platform_error_json(results, &error, "method call failed");
        } else {
            char *method_json = NULL;
            r = platform_reply_json(reply, &method_json);
            if (r < 0) {
                fprintf(results, "{\"error\":{\"name\":\"org.maccontrol.Maccontrold1.Error.InvalidReply\",\"message\":\"invalid %s response\"}}",
                        methods[i]);
            } else {
                fputs(method_json, results);
            }
            free(method_json);
        }
        sd_bus_message_unref(reply);
        reply = NULL;
        sd_bus_error_free(&error);
        if (ferror(results)) break;
    }
    fputc('}', results);
    if (fclose(results) != 0 || results_size > 8U * 1024U * 1024U) {
        free(status->results_json);
        status->results_json = NULL;
        set_error(status->error_name, sizeof(status->error_name),
                  status->error_message, sizeof(status->error_message),
                  "org.maccontrol.Maccontrold1.Error.InvalidReply",
                  "platform observations exceed client limits");
        status->available = false;
    }
done:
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
    if (r < 0 || sd_bus_message_exit_container(reply) < 0 ||
        !message_consumed(reply)) goto invalid;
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

static void set_error(char *name, size_t name_size, char *message,
                      size_t message_size, const char *error_name,
                      const char *error_message)
{
    snprintf(name, name_size, "%s", error_name);
    snprintf(message, message_size, "%s", error_message);
}

static int read_fan_rows(sd_bus_message *reply, struct fan_reading *fans,
                         size_t *count, bool telemetry, char *error_name,
                         size_t error_name_size, char *error_message,
                         size_t error_message_size)
{
    const char *array_type = telemetry ? "(iibt)" : "(iiiiibb)";
    int r = sd_bus_message_enter_container(reply, 'a', array_type);
    if (r <= 0) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  "org.maccontrol.Macfand1.Error.InvalidReply",
                  "fan method returned an invalid response");
        return -1;
    }
    while ((r = sd_bus_message_enter_container(reply, 'r',
                                                telemetry ? "iibt" : "iiiiibb")) > 0) {
        int id, requested = 0, rpm = 0, minimum = 0, maximum = 0;
        int valid = 0, controlled = 0;
        uint64_t age = UINT64_MAX;
        if (telemetry)
            r = sd_bus_message_read(reply, "iibt", &id, &rpm, &valid, &age);
        else
            r = sd_bus_message_read(reply, "iiiiibb", &id, &requested, &rpm,
                                    &minimum, &maximum, &valid, &controlled);
        if (r <= 0 || id <= 0 || (valid != 0 && valid != 1) ||
            (valid && rpm < 0) ||
            (!telemetry && (minimum < 0 || maximum <= minimum)) ||
            (!telemetry && controlled != 0 && controlled != 1)) {
            set_error(error_name, error_name_size, error_message, error_message_size,
                      "org.maccontrol.Macfand1.Error.InvalidReply",
                      "fan method returned a malformed row or invalid hardware limits");
            return -1;
        }
        size_t index = 0;
        while (index < *count && fans[index].id != id) index++;
        if (index == *count) {
            if (telemetry) {
                set_error(error_name, error_name_size, error_message, error_message_size,
                          "org.maccontrol.Macfand1.Error.InvalidReply",
                          "fan telemetry contains an unknown fan ID");
                return -1;
            }
            if (*count >= FAN_COUNT_MAX) {
                set_error(error_name, error_name_size, error_message, error_message_size,
                          "org.maccontrol.Macfand1.Error.InvalidReply",
                          "fan response exceeds client limits");
                return -1;
            }
            fans[index].id = id;
            (*count)++;
        } else if (!telemetry) {
            set_error(error_name, error_name_size, error_message, error_message_size,
                      "org.maccontrol.Macfand1.Error.InvalidReply",
                      "fan list contains a duplicate fan ID");
            return -1;
        }
        if (telemetry) {
            if (fans[index].telemetry_seen) {
                set_error(error_name, error_name_size, error_message, error_message_size,
                          "org.maccontrol.Macfand1.Error.InvalidReply",
                          "fan telemetry contains a duplicate fan ID");
                return -1;
            }
            fans[index].telemetry_seen = true;
            fans[index].actual_rpm = rpm;
            fans[index].rpm_valid = valid;
            fans[index].rpm_age_usec = age;
        } else {
            fans[index].requested_rpm = requested;
            fans[index].actual_rpm = rpm;
            fans[index].minimum_rpm = minimum;
            fans[index].maximum_rpm = maximum;
            fans[index].rpm_valid = valid;
            fans[index].controlled = controlled;
        }
        r = sd_bus_message_exit_container(reply);
        if (r < 0) return -1;
    }
    if (r < 0 || sd_bus_message_exit_container(reply) < 0 ||
        !message_consumed(reply)) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  "org.maccontrol.Macfand1.Error.InvalidReply",
                  "fan method response could not be decoded");
        return -1;
    }
    return 0;
}

static int collect_fans(struct fan_reading *fans, size_t *count,
                        char *error_name, size_t error_name_size,
                        char *error_message, size_t error_message_size)
{
    sd_bus *bus = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = open_system_bus(&bus);
    if (r < 0) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  "org.freedesktop.DBus.Error.NoServer", strerror(-r));
        return 0;
    }
    const char *methods[] = {"GetFans", "GetFanTelemetry"};
    for (size_t i = 0; i < sizeof(methods) / sizeof(methods[0]); i++) {
        r = call_method(bus, methods[i], &reply, &error);
        if (r < 0) {
            set_error(error_name, error_name_size, error_message, error_message_size,
                      error.name ? error.name : "org.freedesktop.DBus.Error.Failed",
                      error.message ? error.message : "fan query failed");
            goto done;
        }
        if (read_fan_rows(reply, fans, count, i == 1, error_name, error_name_size,
                          error_message, error_message_size) < 0) goto done;
        sd_bus_message_unref(reply);
        reply = NULL;
        sd_bus_error_free(&error);
    }
    for (size_t i = 0; i < *count; i++) {
        if (!fans[i].telemetry_seen) {
            set_error(error_name, error_name_size, error_message, error_message_size,
                      "org.maccontrol.Macfand1.Error.InvalidReply",
                      "fan telemetry omitted a known fan ID");
            break;
        }
    }
done:
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    sd_bus_unref(bus);
    return 0;
}

static int print_fans(const struct fan_reading *fans, size_t count,
                      const char *error_name, const char *error_message, bool json)
{
    if (error_name[0]) {
        if (json) {
            fputs("{\"schema_version\":1,\"fans\":null,\"error\":{\"name\":", stdout);
            json_string(stdout, error_name);
            fputs(",\"message\":", stdout);
            json_string(stdout, error_message);
            fputs("}}\n", stdout);
        } else printf("Fans unavailable: %s: %s\n", error_name, error_message);
        return ferror(stdout) ? 1 : 0;
    }
    if (json) {
        fputs("{\"schema_version\":1,\"fans\":[", stdout);
        for (size_t i = 0; i < count; i++) {
            const struct fan_reading *fan = &fans[i];
            if (i) putchar(',');
            printf("{\"id\":%d,\"requested_rpm\":%d,\"actual_rpm\":",
                   fan->id, fan->requested_rpm);
            if (fan->rpm_valid) printf("%d", fan->actual_rpm);
            else fputs("null", stdout);
            printf(",\"minimum_rpm\":%d,\"maximum_rpm\":%d,\"rpm_valid\":%s,\"manual_control\":%s,\"rpm_age_usec\":",
                   fan->minimum_rpm, fan->maximum_rpm, fan->rpm_valid ? "true" : "false",
                   fan->controlled ? "true" : "false");
            if (fan->rpm_age_usec == UINT64_MAX) fputs("null", stdout);
            else printf("%" PRIu64, fan->rpm_age_usec);
            putchar('}');
        }
        fputs("]}\n", stdout);
    } else {
        if (!count) puts("No controllable fans were reported.");
        for (size_t i = 0; i < count; i++) {
            const struct fan_reading *fan = &fans[i];
            printf("Fan %d: requested %d RPM, ", fan->id, fan->requested_rpm);
            if (fan->rpm_valid) printf("actual %d RPM", fan->actual_rpm);
            else printf("actual RPM unavailable");
            printf(" (limits %d-%d RPM, %s, ", fan->minimum_rpm, fan->maximum_rpm,
                   fan->controlled ? "manual control owned" : "firmware control");
            if (fan->rpm_age_usec == UINT64_MAX) puts("age unavailable)");
            else printf("age %" PRIu64 " usec)\n", fan->rpm_age_usec);
        }
    }
    return ferror(stdout) ? 1 : 0;
}

static int collect_profiles(char profiles[PROFILE_COUNT_MAX][CAPABILITY_MAX],
                            size_t *count, char *error_name, size_t error_name_size,
                            char *error_message, size_t error_message_size)
{
    sd_bus *bus = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = open_system_bus(&bus);
    if (r < 0) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  "org.freedesktop.DBus.Error.NoServer", strerror(-r));
        return 0;
    }
    r = call_method(bus, "GetProfiles", &reply, &error);
    if (r < 0) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  error.name ? error.name : "org.freedesktop.DBus.Error.Failed",
                  error.message ? error.message : "GetProfiles failed");
        goto done;
    }
    r = sd_bus_message_enter_container(reply, 'a', "s");
    if (r <= 0) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  "org.maccontrol.Macfand1.Error.InvalidReply",
                  "GetProfiles returned an invalid response");
        goto done;
    }
    const char *profile = NULL;
    while ((r = sd_bus_message_read(reply, "s", &profile)) > 0) {
        if (!profile || strlen(profile) >= CAPABILITY_MAX || *count >= PROFILE_COUNT_MAX) {
            set_error(error_name, error_name_size, error_message, error_message_size,
                      "org.maccontrol.Macfand1.Error.InvalidReply",
                      "GetProfiles response exceeds client limits");
            *count = 0;
            goto done;
        }
        strcpy(profiles[(*count)++], profile);
    }
    if (r < 0 || sd_bus_message_exit_container(reply) < 0 ||
        !message_consumed(reply)) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  "org.maccontrol.Macfand1.Error.InvalidReply",
                  "GetProfiles response could not be decoded");
        *count = 0;
    }
done:
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    sd_bus_unref(bus);
    return 0;
}

static int print_profiles(char profiles[PROFILE_COUNT_MAX][CAPABILITY_MAX],
                          size_t count, const char *error_name,
                          const char *error_message, bool json)
{
    if (error_name[0]) {
        if (json) {
            fputs("{\"schema_version\":1,\"profiles\":null,\"error\":{\"name\":", stdout);
            json_string(stdout, error_name);
            fputs(",\"message\":", stdout);
            json_string(stdout, error_message);
            fputs("}}\n", stdout);
        } else printf("Profiles unavailable: %s: %s\n", error_name, error_message);
        return ferror(stdout) ? 1 : 0;
    }
    if (json) {
        fputs("{\"schema_version\":1,\"profiles\":[", stdout);
        for (size_t i = 0; i < count; i++) {
            if (i) putchar(',');
            json_string(stdout, profiles[i]);
        }
        fputs("]}\n", stdout);
    } else {
        if (!count) puts("No thermal profiles are available.");
        for (size_t i = 0; i < count; i++) puts(profiles[i]);
    }
    return ferror(stdout) ? 1 : 0;
}

static int collect_history(struct thermal_sample *samples, size_t *count,
                           char *error_name, size_t error_name_size,
                           char *error_message, size_t error_message_size)
{
    sd_bus *bus = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    int r = open_system_bus(&bus);
    if (r < 0) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  "org.freedesktop.DBus.Error.NoServer", strerror(-r));
        return 0;
    }
    r = call_method(bus, "GetHistory", &reply, &error);
    if (r < 0) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  error.name ? error.name : "org.freedesktop.DBus.Error.Failed",
                  error.message ? error.message : "GetHistory failed");
        goto done;
    }
    r = sd_bus_message_enter_container(reply, 'a', "(tdbb)");
    if (r <= 0) {
        set_error(error_name, error_name_size, error_message, error_message_size,
                  "org.maccontrol.Macfand1.Error.InvalidReply",
                  "GetHistory returned an invalid response");
        goto done;
    }
    while ((r = sd_bus_message_enter_container(reply, 'r', "tdbb")) > 0) {
        uint64_t timestamp;
        double temperature;
        int valid, emergency;
        r = sd_bus_message_read(reply, "tdbb", &timestamp, &temperature,
                                &valid, &emergency);
        if (r <= 0 || *count >= 60 || (valid != 0 && valid != 1) ||
            (emergency != 0 && emergency != 1)) {
            set_error(error_name, error_name_size, error_message, error_message_size,
                      "org.maccontrol.Macfand1.Error.InvalidReply",
                      "GetHistory response exceeds client limits or is malformed");
            *count = 0;
            goto done;
        }
        samples[*count] = (struct thermal_sample){
            .monotonic_usec = timestamp,
            .maximum_celsius = temperature,
            .valid = valid,
            .emergency = emergency,
        };
        (*count)++;
        r = sd_bus_message_exit_container(reply);
        if (r < 0) goto invalid;
    }
    if (r < 0 || sd_bus_message_exit_container(reply) < 0 ||
        !message_consumed(reply)) goto invalid;
    goto done;
invalid:
    set_error(error_name, error_name_size, error_message, error_message_size,
              "org.maccontrol.Macfand1.Error.InvalidReply",
              "GetHistory response could not be decoded");
    *count = 0;
done:
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    sd_bus_unref(bus);
    return 0;
}

static int print_diagnostics(const struct component_status *status,
                             const struct platform_status *platform,
                             const struct thermal_sample *samples, size_t count,
                             const char *history_error_name,
                             const char *history_error_message, bool json)
{
    if (!status->available) {
        if (json) {
            fputs("{\"schema_version\":1,\"macfand\":null,\"error\":{\"name\":", stdout);
            json_string(stdout, status->error_name);
            fputs(",\"message\":", stdout);
            json_string(stdout, status->error_message);
            fputs("},\"maccontrold\":", stdout);
            print_platform_component_json(platform);
            fputs("}\n", stdout);
        } else {
            printf("macfand diagnostics unavailable: %s: %s\n",
                   status->error_name, status->error_message);
            print_platform_command("diagnostics", "status", platform, false);
        }
        return ferror(stdout) ? 1 : 0;
    }
    if (json) {
        fputs("{\"schema_version\":1,\"macfand\":{\"status\":", stdout);
        fputs(status->status, stdout);
        if (history_error_name[0]) {
            fputs(",\"history\":null,\"history_error\":{\"name\":", stdout);
            json_string(stdout, history_error_name);
            fputs(",\"message\":", stdout);
            json_string(stdout, history_error_message);
            fputs("}},\"maccontrold\":", stdout);
            print_platform_component_json(platform);
            fputs("}\n", stdout);
            return ferror(stdout) ? 1 : 0;
        }
        fputs(",\"history\":[", stdout);
        for (size_t i = 0; i < count; i++) {
            if (i) putchar(',');
            printf("{\"monotonic_usec\":%" PRIu64 ",\"maximum_celsius\":",
                   samples[i].monotonic_usec);
            if (samples[i].valid && isfinite(samples[i].maximum_celsius))
                printf("%.3f", samples[i].maximum_celsius);
            else fputs("null", stdout);
            printf(",\"valid\":%s,\"emergency\":%s}",
                   samples[i].valid ? "true" : "false",
                   samples[i].emergency ? "true" : "false");
        }
        fputs("]},\"maccontrold\":", stdout);
        print_platform_component_json(platform);
        fputs("}\n", stdout);
    } else {
        printf("macfand version %s (API %s)\nStatus: %s\n",
               status->daemon_version, status->api_version, status->status);
        if (history_error_name[0]) {
            printf("Thermal history unavailable: %s: %s\n",
                   history_error_name, history_error_message);
        } else {
            printf("Thermal history samples: %zu\n", count);
            for (size_t i = 0; i < count; i++) {
                printf("  monotonic %" PRIu64 ": ", samples[i].monotonic_usec);
                if (samples[i].valid && isfinite(samples[i].maximum_celsius))
                    printf("%.1f C", samples[i].maximum_celsius);
                else printf("unavailable");
                printf("%s\n", samples[i].emergency ? " (emergency)" : "");
            }
        }
        print_platform_command("diagnostics", "status", platform, false);
    }
    return ferror(stdout) ? 1 : 0;
}

static int select_profile(const char *profile)
{
    char profiles[PROFILE_COUNT_MAX][CAPABILITY_MAX] = {{0}};
    size_t count = 0;
    char error_name[ERROR_MAX] = {0};
    char error_message[ERROR_MAX] = {0};
    if (!profile || !profile[0] || strlen(profile) >= 32) {
        fprintf(stderr, "macctl: profile identifier must be 1..31 bytes\n");
        return 2;
    }
    collect_profiles(profiles, &count, error_name, sizeof(error_name),
                     error_message, sizeof(error_message));
    if (error_name[0]) {
        fprintf(stderr, "macctl: cannot list profiles: %s: %s\n",
                error_name, error_message);
        return 1;
    }
    bool advertised = false;
    for (size_t i = 0; i < count; i++)
        if (!strcmp(profile, profiles[i])) advertised = true;
    if (!advertised) {
        fprintf(stderr, "macctl: unsupported profile '%s' (use 'macctl fan profiles')\n",
                profile);
        return 2;
    }
    char selected[CAPABILITY_MAX] = {0};
    error_name[0] = error_message[0] = '\0';
    if (request_profile(profile, selected, sizeof(selected),
                        error_name, sizeof(error_name),
                        error_message, sizeof(error_message)) < 0) {
        fprintf(stderr, "macctl: profile request failed: %s: %s\n",
                error_name, error_message);
        return 1;
    }
    if (strcmp(profile, selected)) {
        fprintf(stderr, "macctl: daemon selected unexpected profile '%s'\n", selected);
        return 1;
    }
    printf("Active fan profile: %s\n", selected);
    return ferror(stdout) ? 1 : 0;
}

static int reload_configuration(void)
{
    bool accepted = false;
    char error_name[ERROR_MAX] = {0};
    char error_message[ERROR_MAX] = {0};
    if (request_reload(&accepted, error_name, sizeof(error_name),
                       error_message, sizeof(error_message)) < 0) {
        fprintf(stderr, "macctl: reload request failed: %s: %s\n",
                error_name, error_message);
        return 1;
    }
    if (!accepted) {
        fprintf(stderr, "macctl: macfand did not accept the reload request\n");
        return 1;
    }
    puts("Configuration reload request accepted by macfand.");
    return ferror(stdout) ? 1 : 0;
}

static bool reserved_component(const char *command, const char **service)
{
    if (!strcmp(command, "overview")) {
        *service = "mac-overview";
        return true;
    }
    return false;
}

static int print_json(const struct component_status *status,
                      const struct platform_status *platform)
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
            fputs("}},\"maccontrold\":", stdout) == EOF)
            return 1;
        print_platform_component_json(platform);
        fputs("}}\n", stdout);
        return ferror(stdout) ? 1 : 0;
    }
    fputs(",\"maccontrold\":", stdout);
    print_platform_component_json(platform);
    fputs("}}\n", stdout);
    return 0;
}

static int print_human(const struct component_status *status,
                       const struct platform_status *platform)
{
    if (!status->available) {
        printf("macfand: unavailable\nError: %s: %s\n", status->error_name,
               status->error_message);
        print_platform_command("status", "status", platform, false);
        return 0;
    }
    printf("macfand: available (version %s, API %s)\n", status->daemon_version,
           status->api_version);
    print_platform_command("status", "status", platform, false);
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
          "       macctl gpu|power|battery|display|keyboard|cpu [--json]\n"
          "       macctl display topology [--json]\n"
          "       macctl gpu list [--json]\n"
          "       macctl power profiles [--json]\n"
          "       macctl power profile NAME\n"
          "       macctl fan status [--json]\n"
          "       macctl fan profiles [--json]\n"
          "       macctl fan profile NAME\n"
          "       macctl fan reload\n"
          "       macctl diagnostics [--json]\n"
          "       macctl --help\n"
          "       macctl --version\n", out);
}

int main(int argc, char **argv)
{
    bool json = false;
    bool sensors_command = false;
    bool fans_command = false;
    bool profiles_command = false;
    bool diagnostics_command = false;
    if (argc == 2 && !strcmp(argv[1], "--help")) {
        usage(stdout);
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--version")) {
        puts("macctl " MACCTL_VERSION);
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "power") &&
        !strcmp(argv[2], "profile")) {
        if (argc != 4 || strcmp(argv[2], "profile")) {
            usage(stderr);
            return 2;
        }
        return macctl_set_power_profile(argv[3]);
    }
    if (argc >= 3 && !strcmp(argv[1], "display") &&
        !strcmp(argv[2], "topology")) {
        if (argc == 3) return display_session_topology(false);
        if (argc == 4 && !strcmp(argv[3], "--json"))
            return display_session_topology(true);
        usage(stderr);
        return 2;
    }
    if (argc >= 2 && (!strcmp(argv[1], "gpu") || !strcmp(argv[1], "power") ||
        !strcmp(argv[1], "battery") || !strcmp(argv[1], "display") ||
        !strcmp(argv[1], "keyboard") || !strcmp(argv[1], "cpu"))) {
        bool platform_json = false;
        const char *operation = "status";
        if (argc == 3 && !strcmp(argv[2], "--json")) {
            platform_json = true;
        } else if (argc == 3 &&
                   (!strcmp(argv[2], "status") ||
                    (!strcmp(argv[1], "gpu") && !strcmp(argv[2], "list")) ||
                    (!strcmp(argv[1], "power") && !strcmp(argv[2], "profiles")))) {
            operation = argv[2];
        } else if (argc == 4 && !strcmp(argv[3], "--json") &&
                   (!strcmp(argv[2], "status") ||
                    (!strcmp(argv[1], "gpu") && !strcmp(argv[2], "list")) ||
                    (!strcmp(argv[1], "power") && !strcmp(argv[2], "profiles")))) {
            operation = argv[2];
            platform_json = true;
        } else if (argc != 2) {
            usage(stderr);
            return 2;
        }
        size_t method_count = 0U;
        const char *const *methods = platform_methods_for(argv[1], operation,
                                                           &method_count);
        if (!methods || method_count == 0U) {
            usage(stderr);
            return 2;
        }
        struct platform_status platform = {0};
        (void)collect_platform_status(&platform, methods, method_count);
        int result = print_platform_command(argv[1], operation, &platform,
                                            platform_json);
        platform_status_free(&platform);
        return result;
    }
    if (argc >= 2) {
        const char *service = NULL;
        if (reserved_component(argv[1], &service)) {
            fprintf(stderr, "macctl: %s commands are unavailable; %s is not implemented\n",
                    argv[1], service);
            return 1;
        }
    }
    if (argc >= 3 && !strcmp(argv[1], "fan") &&
        (!strcmp(argv[2], "status") || !strcmp(argv[2], "profiles") ||
         !strcmp(argv[2], "profile") || !strcmp(argv[2], "reload"))) {
        if (!strcmp(argv[2], "reload")) {
            if (argc != 3) {
                usage(stderr);
                return 2;
            }
            return reload_configuration();
        }
        if (!strcmp(argv[2], "profile")) {
            if (argc != 4) {
                usage(stderr);
                return 2;
            }
            return select_profile(argv[3]);
        }
        if (argc > 4 || (argc == 4 && strcmp(argv[3], "--json"))) {
            usage(stderr);
            return 2;
        }
        fans_command = !strcmp(argv[2], "status");
        profiles_command = !strcmp(argv[2], "profiles");
        json = argc == 4;
    } else if ((argc < 2 || argc > 3) ||
               (strcmp(argv[1], "status") && strcmp(argv[1], "info") &&
                strcmp(argv[1], "sensors") && strcmp(argv[1], "diagnostics")) ||
               (argc == 3 && strcmp(argv[2], "--json"))) {
        usage(stderr);
        return 2;
    } else {
        json = argc == 3;
    }
    sensors_command = !strcmp(argv[1], "sensors");
    diagnostics_command = !strcmp(argv[1], "diagnostics");

    if (sensors_command) {
        struct sensor_reading sensors[SENSOR_COUNT_MAX] = {0};
        size_t count = 0;
        char error_name[ERROR_MAX] = {0};
        char error_message[ERROR_MAX] = {0};
        collect_sensors(sensors, &count, error_name, sizeof(error_name),
                        error_message, sizeof(error_message));
        return print_sensors(sensors, count, error_name, error_message, json);
    }
    if (fans_command) {
        struct fan_reading fans[FAN_COUNT_MAX] = {0};
        size_t count = 0;
        char error_name[ERROR_MAX] = {0};
        char error_message[ERROR_MAX] = {0};
        collect_fans(fans, &count, error_name, sizeof(error_name),
                     error_message, sizeof(error_message));
        return print_fans(fans, count, error_name, error_message, json);
    }
    if (profiles_command) {
        char profiles[PROFILE_COUNT_MAX][CAPABILITY_MAX] = {{0}};
        size_t count = 0;
        char error_name[ERROR_MAX] = {0};
        char error_message[ERROR_MAX] = {0};
        collect_profiles(profiles, &count, error_name, sizeof(error_name),
                         error_message, sizeof(error_message));
        return print_profiles(profiles, count, error_name, error_message, json);
    }
    if (diagnostics_command) {
        struct component_status status = {0};
        struct platform_status platform = {0};
        struct thermal_sample samples[60] = {0};
        size_t count = 0;
        char error_name[ERROR_MAX] = {0};
        char error_message[ERROR_MAX] = {0};
        collect_status(&status);
        size_t method_count = 0U;
        const char *const *methods = platform_methods_for("diagnostics", "status",
                                                            &method_count);
        (void)collect_platform_status(&platform, methods, method_count);
        if (status.available)
            collect_history(samples, &count, error_name, sizeof(error_name),
                            error_message, sizeof(error_message));
        int result = print_diagnostics(&status, &platform, samples, count,
                                       error_name, error_message, json);
        platform_status_free(&platform);
        return result;
    }

    struct component_status status = {0};
    struct platform_status platform = {0};
    collect_status(&status);
    size_t method_count = 0U;
    const char *const *methods = platform_methods_for(argv[1], "status",
                                                       &method_count);
    (void)collect_platform_status(&platform, methods, method_count);
    int result = json ? print_json(&status, &platform)
                      : print_human(&status, &platform);
    platform_status_free(&platform);
    return result;
}
