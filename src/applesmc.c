/*
 * applesmc.c - Fan control daemon for Apple Computers
 *
 * macfand - Mac Fan Control Daemon
 * Copyright (C) 2022 Aaron Blakely <aaron@ephasic.org>
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <dirent.h>
#include <assert.h>
#include <unistd.h>
#include <math.h>

#include "util.h"
#include "config.h"
#include "control.h"
#include "applesmc.h"


#include <errno.h>
#include <ctype.h>
#include <time.h>

#ifndef DMI_SYS_VENDOR_FILE
#define DMI_SYS_VENDOR_FILE "/sys/class/dmi/id/sys_vendor"
#endif
#ifndef DMI_PRODUCT_NAME_FILE
#define DMI_PRODUCT_NAME_FILE "/sys/class/dmi/id/product_name"
#endif

static int path_join(char *out, size_t size, const char *base, const char *name)
{
    if (!out || !base || !name || size == 0) return 0;
    size_t base_len = strlen(base), name_len = strlen(name);
    if (size < 2 || base_len > size - 2 || name_len > size - base_len - 2) return 0;
    memcpy(out, base, base_len);
    out[base_len] = '/';
    memcpy(out + base_len + 1, name, name_len + 1);
    return 1;
}

static int read_int(const char *path, int *out)
{
    char buf[64], *end;
    size_t used = 0;
    long val;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    while (used < sizeof(buf) - 1) {
        ssize_t n = read(fd, buf + used, sizeof(buf) - 1 - used);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { close(fd); return 0; }
        if (n == 0) break;
        used += (size_t)n;
    }
    int close_error = close(fd);
    if (!used || used == sizeof(buf) - 1 || close_error || memchr(buf, '\0', used)) return 0;
    buf[used] = 0;
    errno = 0;
    val = strtol(buf, &end, 10);
    if (end == buf || errno || val < INT_MIN || val > INT_MAX) return 0;
    while (isspace((unsigned char)*end)) end++;
    if (*end) return 0;
    *out = (int)val;
    return 1;
}

static int attr(char *path, const char *base, const char *fmt, int n)
{
    char name[64];
    snprintf(name, sizeof(name), fmt, n);
    return path_join(path, PATH_MAX, base, name);
}

static int hwmon_name_is(const char *base, const char *expected)
{
    char path[PATH_MAX], name[64];
    if (!path_join(path, sizeof(path), base, "name")) return 0;
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    int ok = fgets(name, sizeof(name), fp) != NULL;
    fclose(fp);
    if (!ok) return 0;
    name[strcspn(name, "\r\n")] = 0;
    return strcmp(name, expected) == 0;
}

int applesmc_path_valid(const struct applesmc *smc)
{
    struct stat st;
    return smc && smc->path[0] && smc->hwmon_identity_valid &&
        hwmon_name_is(smc->path, smc->macsmc_readonly ? "macsmc_hwmon" : APPLESMC_ID) && stat(smc->path, &st) == 0 &&
        st.st_dev == smc->hwmon_dev && st.st_ino == smc->hwmon_ino;
}

int countFans(char *basePath)
{
    int count = 0;
    char path[PATH_MAX];
    for (int i = 1; i <= MAXFANS; i++)
        if (attr(path, basePath, "fan%d_min", i) && access(path, R_OK) == 0)
            count++;
    return count;
}

static int read_dmi_line(const char *path, char *out, size_t size)
{
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    int ok = fgets(out, size, fp) != NULL;
    if (ok && !strchr(out, '\n') && !strchr(out, '\r') && !feof(fp)) ok = 0;
    if (fclose(fp)) ok = 0;
    if (!ok) return 0;
    size_t len = strcspn(out, "\r\n");
    out[len] = '\0';
    return len > 0;
}

int detect_apple_model(char *model_id, size_t model_id_size)
{
    static const char *const prefixes[] = {
        "MacBookPro", "MacBookAir", "MacBook", "Macmini", "MacPro", "iMacPro", "iMac", "Xserve"
    };
    char vendor[64], product[64];
    if (!model_id || model_id_size == 0) return 0;
    model_id[0] = '\0';
    if (!read_dmi_line(DMI_SYS_VENDOR_FILE, vendor, sizeof(vendor)) ||
        !read_dmi_line(DMI_PRODUCT_NAME_FILE, product, sizeof(product))) return 0;
    if (strcmp(vendor, "Apple Inc.") && strcmp(vendor, "Apple Computer, Inc.")) return 0;
    bool recognized = false;
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++)
        if (!strncmp(product, prefixes[i], strlen(prefixes[i]))) recognized = true;
    if (!recognized) return 0;
    for (const unsigned char *p = (const unsigned char *)product; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
              (*p >= '0' && *p <= '9') || *p == ',' || *p == '.' ||
              *p == '_' || *p == '-')) return 0;
    if (strlcpy(model_id, product, model_id_size) >= model_id_size) {
        model_id[0] = '\0';
        return 0;
    }
    return 1;
}

int find_applesmc(struct applesmc *smc)
{
    DIR *dir = opendir(HWMON_DIR);
    struct dirent *ent;
    char base[PATH_MAX], legacy[PATH_MAX], path[PATH_MAX];
    smc->hwmon_identity_valid = false;
    smc->fans = calloc(MAXFANS, sizeof(*smc->fans));
    smc->sensors = calloc(MAX_SENSOR_INVENTORY, sizeof(*smc->sensors));
    if (!dir || !smc->fans || !smc->sensors) {
        fprintf(stderr, "Cannot allocate or discover applesmc\n");
        if (dir) closedir(dir);
        free(smc->fans); free(smc->sensors);
        smc->fans = NULL; smc->sensors = NULL;
        return -1;
    }
    while ((ent = readdir(dir))) {
        if (strncmp(ent->d_name, "hwmon", 5)) continue;
        if (!path_join(base, sizeof(base), HWMON_DIR, ent->d_name) ||
            !path_join(legacy, sizeof(legacy), base, "device")) continue;
        const char *selected = NULL;
        if (hwmon_name_is(base, APPLESMC_ID) && countFans(base)) selected = base;
        else if (hwmon_name_is(legacy, APPLESMC_ID) && countFans(legacy)) selected = legacy;
        if (!selected) continue;
        strlcpy(smc->path, selected, sizeof(smc->path));
        break;
    }
    closedir(dir);
    if (!smc->path[0]) {
        fprintf(stderr, "Cannot find applesmc fan interface\n");
        goto fail;
    }
    struct stat identity;
    if (stat(smc->path, &identity) < 0) {
        perror("Cannot identify applesmc hwmon device");
        goto fail;
    }
    smc->hwmon_dev = identity.st_dev;
    smc->hwmon_ino = identity.st_ino;
    smc->hwmon_identity_valid = true;
    for (int i = 1; i <= MAXFANS; i++) {
        int lo, hi;
        if (!attr(path, smc->path, "fan%d_min", i) || !read_int(path, &lo)) continue;
        if (!attr(path, smc->path, "fan%d_max", i) || !read_int(path, &hi) ||
            lo < 0 || hi <= lo) {
            fprintf(stderr, "Invalid fan %d bounds\n", i);
            goto fail;
        }
        /* Profiles currently index fans by contiguous hardware IDs. */
        if (i != smc->fan_cnt + 1) {
            fprintf(stderr, "Non-contiguous fan numbering; refusing control\n");
            goto fail;
        }
        struct fan *fan = &smc->fans[smc->fan_cnt++];
        fan->id = i;
        fan->min_rpm = lo;
        fan->max_rpm = hi;
        attr(fan->input_path, smc->path, "fan%d_input", i);
        attr(fan->out_path, smc->path, "fan%d_target", i);
        attr(fan->manual_path, smc->path, "pwm%d_enable", i);
        if (access(fan->out_path, F_OK) == 0 && access(fan->manual_path, F_OK) == 0) {
            fan->auto_mode = 2;
        } else {
            attr(fan->out_path, smc->path, "fan%d_output", i);
            attr(fan->manual_path, smc->path, "fan%d_manual", i);
            fan->auto_mode = 0;
        }
        if (access(fan->out_path, W_OK) || access(fan->manual_path, W_OK)) {
            fprintf(stderr, "Fan %d control attributes unavailable\n", i);
            goto fail;
        }
        int mode;
        if (!read_int(fan->manual_path, &mode) || mode != fan->auto_mode) {
            fprintf(stderr, "Fan %d is not in firmware automatic mode; refusing ownership\n", i);
            goto fail;
        }
    }
    if (!smc->fan_cnt) {
        fprintf(stderr, "No fans found\n");
        goto fail;
    }
    return 0;
fail:
    free(smc->fans); free(smc->sensors);
    smc->fans = NULL; smc->sensors = NULL;
    smc->fan_cnt = smc->sensor_cnt = 0;
    smc->path[0] = 0;
    smc->hwmon_identity_valid = false;
    return -1;
}

/* PR #20 (DrFedarov) reported a distinct macsmc_hwmon device and
 * parenthesized SMC labels. Start with read-only discovery: fanN_target
 * reads the requested RPM, NOT a trustworthy manual/automatic indicator.
 * Never fall back to this path from the daemon until ownership is qualified. */
int find_macsmc_hwmon_readonly(struct applesmc *smc)
{
    if (!smc || smc->fans || smc->sensors || smc->path[0]) return -1;
    smc->macsmc_readonly = true;
    DIR *dir = opendir(HWMON_DIR);
    if (!dir) return -1;
    struct dirent *ent;
    char base[PATH_MAX], path[PATH_MAX];
    int matches = 0;
    while ((ent = readdir(dir))) {
        if (strncmp(ent->d_name, "hwmon", 5) ||
            !path_join(base, sizeof(base), HWMON_DIR, ent->d_name) ||
            !hwmon_name_is(base, "macsmc_hwmon")) continue;
        matches++;
        if (matches == 1) strlcpy(smc->path, base, sizeof(smc->path));
    }
    int close_error = closedir(dir);
    if (matches != 1 || close_error) goto fail;
    struct stat identity;
    if (stat(smc->path, &identity) < 0) goto fail;
    smc->hwmon_dev = identity.st_dev;
    smc->hwmon_ino = identity.st_ino;
    smc->hwmon_identity_valid = true;
    smc->fans = calloc(MAXFANS, sizeof(*smc->fans));
    smc->sensors = calloc(MAX_SENSOR_INVENTORY, sizeof(*smc->sensors));
    if (!smc->fans || !smc->sensors) goto fail;
    /* Inventory all reported fan minima, rejecting holes and overflow rather
     * than silently ignoring an attribute with a high numeric index. */
    DIR *fan_dir = opendir(smc->path);
    if (!fan_dir) goto fail;
    int inventory_count = 0, inventory_bad = 0;
    bool seen[MAXFANS + 1] = {0};
    while ((ent = readdir(fan_dir))) {
        const char *name = ent->d_name;
        size_t len = strlen(name);
        if (len < 8 || strncmp(name, "fan", 3) || strcmp(name + len - 4, "_min"))
            continue;
        char *end;
        errno = 0;
        long id = strtol(name + 3, &end, 10);
        if (errno || !isdigit((unsigned char)name[3]) ||
            strcmp(end, "_min") || id <= 0 || id > MAXFANS || seen[id]) {
            inventory_bad = 1;
            break;
        }
        seen[id] = true;
        inventory_count++;
    }
    if (closedir(fan_dir) || inventory_bad || !inventory_count) goto fail;
    for (int i = 1; i <= inventory_count; i++) {
        if (!seen[i]) goto fail;
        int lo, hi, actual, target;
        if (!attr(path, smc->path, "fan%d_min", i)) goto fail;
        if (!read_int(path, &lo) ||
            !attr(path, smc->path, "fan%d_max", i) || !read_int(path, &hi) ||
            lo <= 0 || hi <= lo) goto fail;
        struct fan *fan = &smc->fans[smc->fan_cnt];
        fan->id = i;
        fan->min_rpm = lo;
        fan->max_rpm = hi;
        if (!attr(fan->input_path, smc->path, "fan%d_input", i) ||
            !read_int(fan->input_path, &actual) || actual < 0 || actual > hi ||
            !attr(fan->out_path, smc->path, "fan%d_target", i) ||
            !read_int(fan->out_path, &target) || target < 0 || target > hi)
            goto fail;
        fan->actual_rpm = actual;
        fan->actual_valid = true;
        /* Target observation is not proof of ownership. */
        fan->last_target = target;
        smc->fan_cnt++;
    }
    if (!smc->fan_cnt || !applesmc_path_valid(smc)) goto fail;
    return 0;
fail:
    fprintf(stderr, "Incomplete or ambiguous macsmc_hwmon inventory; no fan writes attempted\n");
    free(smc->fans); free(smc->sensors);
    smc->fans = NULL; smc->sensors = NULL;
    smc->fan_cnt = smc->sensor_cnt = 0;
    smc->path[0] = 0;
    smc->hwmon_identity_valid = false;
    return -1;
}

static int read_line(const char *path, char *out, size_t size)
{
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    int ok = fgets(out, (int)size, fp) != NULL;
    if (ok && !strchr(out, '\n') && !strchr(out, '\r') && !feof(fp)) ok = 0;
    if (fclose(fp)) ok = 0;
    if (!ok) return 0;
    out[strcspn(out, "\r\n")] = '\0';
    return 1;
}

/* Enumerate actual directory entries. Sparse/high numerical indices are
 * legal; never infer channel count from the highest index. */
enum channel_attr { CHANNEL_INPUT = 1, CHANNEL_LABEL = 2 };
struct temp_channel { int index; unsigned attrs; };

static int compare_channels(const void *a, const void *b)
{
    const struct temp_channel *x = a, *y = b;
    return (x->index > y->index) - (x->index < y->index);
}

/* Return 1 for a valid temperature channel attribute, 0 for unrelated
 * attributes, -1 for malformed channel names. Reject noncanonical indices. */
static int parse_channel_attr(const char *name, int *index, unsigned *kind)
{
    if (strncmp(name, "temp", 4)) return 0;
    const char *suffix = strrchr(name, '_');
    if (!suffix || (strcmp(suffix, "_input") && strcmp(suffix, "_label"))) return 0;
    const char *digits = name + 4;
    if (digits >= suffix || *digits < '1' || *digits > '9') return -1;
    int n = 0;
    for (const char *p = digits; p < suffix; p++) {
        if (*p < '0' || *p > '9' || n > (INT_MAX - (*p - '0')) / 10) return -1;
        n = n * 10 + (*p - '0');
    }
    *index = n;
    *kind = !strcmp(suffix, "_input") ? CHANNEL_INPUT : CHANNEL_LABEL;
    return 1;
}

static int enumerate_temp_channels(const char *base, struct temp_channel *channels)
{
    DIR *dir = opendir(base);
    if (!dir) return -1;
    int count = 0;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) count = -1;
            break;
        }
        int index;
        unsigned kind;
        int result = parse_channel_attr(entry->d_name, &index, &kind);
        if (result < 0) { count = -1; break; }
        if (!result) continue;
        int n = 0;
        while (n < count && channels[n].index != index) n++;
        if (n == count) {
            if (count == MAX_HWMON_SENSOR_CHANNELS) { count = -1; break; }
            channels[count++] = (struct temp_channel){index, 0};
        }
        channels[n].attrs |= kind;
    }
    if (closedir(dir)) count = -1;
    if (count >= 0) qsort(channels, (size_t)count, sizeof(*channels), compare_channels);
    return count;
}

/* A label must be a complete, nonempty line, without embedded NUL/control
 * characters or truncation. This is metadata only, never a temperature read. */
static int read_sensor_label(const char *path, char *out, size_t size)
{
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    size_t used = 0;
    int ch, valid = 1;
    while ((ch = fgetc(fp)) != EOF && ch != '\n') {
        if (ch < 32 || ch == 127 || used + 1 >= size) { valid = 0; break; }
        out[used++] = (char)ch;
    }
    if (ch == '\n' && fgetc(fp) != EOF) valid = 0;
    if (ferror(fp)) valid = 0;
    if (fclose(fp)) valid = 0;
    out[used] = '\0';
    return valid && used > 0;
}

static int external_provider_supported(const char *provider)
{
    static const char *const providers[] = {"coretemp", "k10temp", "zenpower", "amdgpu", "radeon"};
    for (size_t i = 0; i < sizeof(providers) / sizeof(providers[0]); i++)
        if (!strcmp(provider, providers[i])) return 1;
    return 0;
}

static int external_hwmon_matches(const struct applesmc *smc, const char *hwmon_path,
                                  const char *provider, const char *label,
                                  struct sensor *sensor)
{
    char path[PATH_MAX], name[64], found_label[128];
    if (!external_provider_supported(provider) || !strcmp(provider, APPLESMC_ID) ||
        !strcmp(hwmon_path, smc->path) ||
        !path_join(path, sizeof(path), hwmon_path, "name") ||
        !read_line(path, name, sizeof(name)) || strcmp(name, provider)) return 0;
    int label_matches = 0;
    struct sensor selected = {0};
    struct temp_channel channels[MAX_HWMON_SENSOR_CHANNELS];
    int count = enumerate_temp_channels(hwmon_path, channels);
    if (count < 0) return -1;
    for (int n = 0; n < count; n++) {
        int index = channels[n].index;
        if (!(channels[n].attrs & CHANNEL_LABEL)) continue;
        if (!attr(path, hwmon_path, "temp%d_label", index) ||
            !read_sensor_label(path, found_label, sizeof(found_label))) return -1;
        if (strcmp(found_label, label)) continue;
        if (++label_matches > 1) return -1;
        if (!(channels[n].attrs & CHANNEL_INPUT) ||
            !attr(selected.fname, hwmon_path, "temp%d_input", index) ||
            access(selected.fname, R_OK)) return -1;
        selected.id = index;
    }
    if (label_matches != 1) return 0;
    strlcpy(selected.hwmon_path, hwmon_path, sizeof(selected.hwmon_path));
    strlcpy(selected.provider_name, provider, sizeof(selected.provider_name));
    struct stat identity;
    if (stat(hwmon_path, &identity) < 0) return 0;
    selected.hwmon_dev = identity.st_dev;
    selected.hwmon_ino = identity.st_ino;
    selected.hwmon_identity_valid = true;
    if (!strcmp(provider, "amdgpu") || !strcmp(provider, "radeon")) {
        selected.require_runtime_active = true;
        if (!path_join(selected.runtime_status_path, sizeof(selected.runtime_status_path),
                       hwmon_path, "device/power/runtime_status")) return 0;
    }
    sensor->id = selected.id;
    strlcpy(sensor->fname, selected.fname, sizeof(sensor->fname));
    strlcpy(sensor->hwmon_path, selected.hwmon_path, sizeof(sensor->hwmon_path));
    strlcpy(sensor->provider_name, selected.provider_name, sizeof(sensor->provider_name));
    strlcpy(sensor->runtime_status_path, selected.runtime_status_path,
            sizeof(sensor->runtime_status_path));
    sensor->hwmon_dev = selected.hwmon_dev;
    sensor->hwmon_ino = selected.hwmon_ino;
    sensor->hwmon_identity_valid = selected.hwmon_identity_valid;
    sensor->require_runtime_active = selected.require_runtime_active;
    return 1;
}

static int external_power_supply_matches(const char *supply_name, struct sensor *sensor)
{
    char candidate[PATH_MAX], type_path[PATH_MAX], type[64], temp_path[PATH_MAX];
    if (!supply_name || !*supply_name || !strcmp(supply_name, ".") || !strcmp(supply_name, ".."))
        return 0;
    for (const unsigned char *p = (const unsigned char *)supply_name; *p; p++)
        if (!isalnum(*p) && *p != '_' && *p != '-' && *p != '.') return 0;
    if (!path_join(candidate, sizeof(candidate), POWERSUPPLY_DIR, supply_name) ||
        !path_join(type_path, sizeof(type_path), candidate, "type") ||
        !read_line(type_path, type, sizeof(type)) || !*type ||
        !path_join(temp_path, sizeof(temp_path), candidate, "temp") || access(temp_path, R_OK))
        return 0;
    struct stat identity;
    if (stat(candidate, &identity) < 0) return 0;
    strlcpy(sensor->fname, temp_path, sizeof(sensor->fname));
    strlcpy(sensor->hwmon_path, candidate, sizeof(sensor->hwmon_path));
    strlcpy(sensor->provider_name, type, sizeof(sensor->provider_name));
    sensor->hwmon_dev = identity.st_dev;
    sensor->hwmon_ino = identity.st_ino;
    sensor->hwmon_identity_valid = true;
    sensor->power_supply_sensor = true;
    return 1;
}

/* Resolve exactly one configured <hwmon name>:<temperature label>. If more
 * than one device matches, do not guess which physical source the user meant. */
static int resolve_external_hwmon(struct applesmc *smc, const char *identifier,
                                  struct sensor *sensor)
{
    const char *colon = strchr(identifier, ':');
    char provider[SENSKEY_MAXLEN], candidate[PATH_MAX];
    if (!colon || colon == identifier || !colon[1] ||
        (size_t)(colon - identifier) >= sizeof(provider)) return 0;
    memcpy(provider, identifier, (size_t)(colon - identifier));
    provider[colon - identifier] = '\0';
    if (!strcmp(provider, "power_supply")) {
        const char *supply_end = strrchr(colon + 1, ':');
        if (!supply_end || strcmp(supply_end + 1, "temp") || supply_end == colon + 1) return 0;
        char supply_name[SENSKEY_MAXLEN];
        size_t length = (size_t)(supply_end - (colon + 1));
        if (length >= sizeof(supply_name)) return 0;
        memcpy(supply_name, colon + 1, length);
        supply_name[length] = '\0';
        return external_power_supply_matches(supply_name, sensor);
    }
    DIR *dir = opendir(HWMON_DIR);
    if (!dir) return 0;
    int matches = 0;
    struct sensor selected = {0};
    struct dirent *entry;
    for (;;) {
        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            if (errno) matches = -1;
            break;
        }
        if (strncmp(entry->d_name, "hwmon", 5) ||
            !path_join(candidate, sizeof(candidate), HWMON_DIR, entry->d_name)) continue;
        struct sensor found = {0};
        int result = external_hwmon_matches(smc, candidate, provider, colon + 1, &found);
        if (result < 0) { matches = -1; break; }
        if (result > 0) {
            selected = found;
            if (++matches > 1) break;
        }
    }
    if (closedir(dir)) matches = -1;
    if (matches != 1) return 0;
    sensor->id = selected.id;
    strlcpy(sensor->fname, selected.fname, sizeof(sensor->fname));
    strlcpy(sensor->hwmon_path, selected.hwmon_path, sizeof(sensor->hwmon_path));
    strlcpy(sensor->provider_name, selected.provider_name, sizeof(sensor->provider_name));
    strlcpy(sensor->runtime_status_path, selected.runtime_status_path,
            sizeof(sensor->runtime_status_path));
    sensor->hwmon_dev = selected.hwmon_dev;
    sensor->hwmon_ino = selected.hwmon_ino;
    sensor->hwmon_identity_valid = selected.hwmon_identity_valid;
    sensor->require_runtime_active = selected.require_runtime_active;
    return 1;
}

static int external_hwmon_identity_valid(const struct sensor *sensor)
{
    struct stat identity;
    char path[PATH_MAX], provider[64];
    if (!sensor->hwmon_identity_valid || stat(sensor->hwmon_path, &identity) < 0 ||
        identity.st_dev != sensor->hwmon_dev || identity.st_ino != sensor->hwmon_ino)
        return 0;
    if (sensor->power_supply_sensor)
        return path_join(path, sizeof(path), sensor->hwmon_path, "type") &&
            read_line(path, provider, sizeof(provider)) &&
            !strcmp(provider, sensor->provider_name) &&
            path_join(path, sizeof(path), sensor->hwmon_path, "temp") && access(path, R_OK) == 0;
    if (!path_join(path, sizeof(path), sensor->hwmon_path, "name") ||
        !read_line(path, provider, sizeof(provider)) || strcmp(provider, sensor->provider_name))
        return 0;
    return 1;
}

static int external_gpu_runtime_active(const struct sensor *sensor)
{
    char status[32];
    return !sensor->require_runtime_active ||
        (sensor->runtime_status_path[0] && read_line(sensor->runtime_status_path, status, sizeof(status)) &&
         !strcmp(status, "active"));
}

static int read_external_hwmon(struct applesmc *smc, struct sensor *sensor, int *raw)
{
    if (!external_hwmon_identity_valid(sensor)) {
        struct sensor rebound = {0};
        strlcpy(rebound.key, sensor->key, sizeof(rebound.key));
        strlcpy(rebound.name, sensor->name, sizeof(rebound.name));
        rebound.blacklisted = sensor->blacklisted;
        rebound.external_hwmon = true;
        rebound.power_supply_sensor = sensor->power_supply_sensor;
        rebound.last_valid_usec = sensor->last_valid_usec;
        if (!resolve_external_hwmon(smc, sensor->key, &rebound)) {
            sensor->hwmon_identity_valid = false;
            return 0;
        }
        sensor->id = rebound.id;
        strlcpy(sensor->fname, rebound.fname, sizeof(sensor->fname));
        strlcpy(sensor->hwmon_path, rebound.hwmon_path, sizeof(sensor->hwmon_path));
        strlcpy(sensor->provider_name, rebound.provider_name, sizeof(sensor->provider_name));
        strlcpy(sensor->runtime_status_path, rebound.runtime_status_path,
                sizeof(sensor->runtime_status_path));
        sensor->hwmon_dev = rebound.hwmon_dev;
        sensor->hwmon_ino = rebound.hwmon_ino;
        sensor->hwmon_identity_valid = rebound.hwmon_identity_valid;
        sensor->require_runtime_active = rebound.require_runtime_active;
        sensor->power_supply_sensor = rebound.power_supply_sensor;
    }
    if (!external_gpu_runtime_active(sensor) || !read_int(sensor->fname, raw)) return 0;
    return 1;
}

/* Downstream PR #20 reports labels such as "GPU Die Temperature (TG0D)".
 * Match only an explicit four-character suffix, preserving case. Other
 * labels are literal identifiers, not guessed SMC keys. */
static int macsmc_sensor_key(const char *label, char *key, size_t size)
{
    size_t len = strlen(label);
    if (len >= 6 && label[len - 6] == '(' && label[len - 1] == ')') {
        const char *p = label + len - 5;
        int valid = 1;
        for (int j = 0; j < 4; j++)
            if (!isalnum((unsigned char)p[j])) valid = 0;
        if (valid && size >= 5) {
            memcpy(key, p, 4);
            key[4] = 0;
            return 1;
        }
    }
    return strlcpy(key, label, size) < size;
}

int scan_sensors(struct applesmc *smc, struct mfdconfig cfg)
{
    if (!smc || !smc->sensors || !cfg.profile || !cfg.profile->defaultcfg) {
        fprintf(stderr, "Cannot scan sensors without initialized hwmon and profile state\n");
        return -1;
    }
    smc->sensor_cnt = 0;
    int discovered_sources = 0;
    struct temp_channel channels[MAX_HWMON_SENSOR_CHANNELS];
    int count = enumerate_temp_channels(smc->path, channels);
    if (count <= 0 || !applesmc_path_valid(smc)) goto incomplete;
    for (int n = 0; n < count; n++) {
        int i = channels[n].index;
        char path[PATH_MAX], label[256];
        if (channels[n].attrs != (CHANNEL_INPUT | CHANNEL_LABEL) ||
            !attr(path, smc->path, "temp%d_input", i) || access(path, R_OK))
            goto incomplete;
        struct sensor *s = &smc->sensors[smc->sensor_cnt];
        memset(s, 0, sizeof(*s));
        s->id = i;
        s->value = NAN;
        strlcpy(s->fname, path, sizeof(s->fname));
        if (!attr(path, smc->path, "temp%d_label", i) ||
            !read_sensor_label(path, label, smc->macsmc_readonly ? sizeof(label) : SENSKEY_MAXLEN))
            goto incomplete;
        if (smc->macsmc_readonly) {
            if (!macsmc_sensor_key(label, s->key, sizeof(s->key))) goto incomplete;
            printf("macsmc label %d: %s\n", i, label);
        } else strlcpy(s->key, label, sizeof(s->key));
        for (int j = 0; j < cfg.blacklist_cnt; j++)
            if (!strcmp(s->key, cfg.blacklist[j])) s->blacklisted = true;
        for (int j = 0; j < cfg.profile->defaultcfg->blacklist_cnt; j++)
            if (!strcmp(s->key, cfg.profile->defaultcfg->blacklist[j])) s->blacklisted = true;
        for (int j = 0; j < MAX_PROFILE_SENSOR_DESCRIPTIONS; j++) {
            if (cfg.profile->sensordesc[j].id[0] && !strcmp(s->key, cfg.profile->sensordesc[j].id)) {
                strlcpy(s->name, cfg.profile->sensordesc[j].desc, sizeof(s->name));
                break;
            }
        }
        printf("%d: %s - %s%s\n", i, s->key, *s->name ? s->name : "???",
               s->blacklisted ? " (ignored)" : "");
        smc->sensor_cnt++;
        discovered_sources++;
    }
    for (int fan = 0; fan < smc->fan_cnt; fan++) {
        const struct fan_ctrl *control = cfg.fanctrl[fan].active &&
            (cfg.fanctrl[fan].sensor_cnt > 0 || cfg.fanctrl[fan].use_avgctrl)
                ? &cfg.fanctrl[fan] : &cfg.profile->fanctrl[fan];
        if (control->use_avgctrl) continue;
        for (int target = 0; target < control->sensor_cnt && target < MAX_TARGETS; target++) {
            const char *identifier = control->sensors[target];
            if (!strchr(identifier, ':')) continue;
            int present = 0;
            for (int i = 0; i < smc->sensor_cnt; i++)
                if (!strcmp(smc->sensors[i].key, identifier)) present = 1;
            if (present) continue;
            if (smc->sensor_cnt >= MAX_SENSOR_INVENTORY) goto incomplete;
            struct sensor *sensor = &smc->sensors[smc->sensor_cnt];
            memset(sensor, 0, sizeof(*sensor));
            sensor->external_hwmon = true;
            sensor->value = NAN;
            strlcpy(sensor->key, identifier, sizeof(sensor->key));
            for (int j = 0; j < cfg.blacklist_cnt; j++)
                if (!strcmp(sensor->key, cfg.blacklist[j])) sensor->blacklisted = true;
            for (int j = 0; j < cfg.profile->defaultcfg->blacklist_cnt; j++)
                if (!strcmp(sensor->key, cfg.profile->defaultcfg->blacklist[j])) sensor->blacklisted = true;
            for (int j = 0; j < MAX_PROFILE_SENSOR_DESCRIPTIONS; j++)
                if (cfg.profile->sensordesc[j].id[0] &&
                    !strcmp(sensor->key, cfg.profile->sensordesc[j].id)) {
                    strlcpy(sensor->name, cfg.profile->sensordesc[j].desc, sizeof(sensor->name));
                    break;
                }
            if (resolve_external_hwmon(smc, identifier, sensor)) {
                discovered_sources++;
                printf("External sensor %s - %s%s\n", sensor->key,
                       *sensor->name ? sensor->name : "???", sensor->blacklisted ? " (ignored)" : "");
            } else {
                printf("External sensor %s unavailable; mapped fans will fail hot\n", sensor->key);
            }
            smc->sensor_cnt++;
        }
    }
    if (!discovered_sources || !applesmc_path_valid(smc)) goto incomplete;
    return 0;
incomplete:
    smc->sensor_cnt = 0;
    fprintf(stderr, "Incomplete applesmc sensor inventory; refusing fan control\n");
    return -1;
}

void read_sensors(struct applesmc *smc, struct mfdconfig cfg)
{
    struct timespec now;
    int timestamp_valid = clock_gettime(CLOCK_MONOTONIC, &now) == 0;
    uint64_t sample_usec = timestamp_valid
        ? (uint64_t)now.tv_sec * 1000000U + (uint64_t)now.tv_nsec / 1000U : 0;
    smc->observation_usec = sample_usec;
    smc->observation_time_valid = timestamp_valid;
    float sum = 0;
    smc->active_sensors = 0;
    smc->temp_max = NAN;
    for (int i = 0; i < smc->sensor_cnt; i++) {
        struct sensor *s = &smc->sensors[i];
        int raw;
        int read_ok = s->external_hwmon ? read_external_hwmon(smc, s, &raw) : read_int(s->fname, &raw);
        float temperature = read_ok ? (s->power_supply_sensor ? raw / 10.0f : raw / 1000.0f) : NAN;
        s->valid = !s->blacklisted && read_ok && isfinite(temperature) &&
            temperature > 0.0f && temperature <= 120.0f;
        s->value = s->valid ? temperature : NAN;
        if (!s->valid) continue;
        if (timestamp_valid) s->last_valid_usec = sample_usec;
        sum += s->value;
        smc->active_sensors++;
        if (!isfinite(smc->temp_max) || s->value > smc->temp_max)
            smc->temp_max = s->value;
    }
    smc->temp_avg = smc->active_sensors ? sum / smc->active_sensors : NAN;
    for (int i = 0; i < smc->fan_cnt; i++) {
        struct fan *fan = &smc->fans[i];
        fan->actual_valid = read_int(fan->input_path, &fan->actual_rpm) &&
            fan->actual_rpm >= 0 && fan->actual_rpm <= fan->max_rpm;
        if (fan->actual_valid && timestamp_valid) fan->actual_last_valid_usec = sample_usec;
    }
    for (int i = 0; i < smc->fan_cnt; i++) {
        const struct fan_ctrl *c = cfg.fanctrl[i].active &&
            (cfg.fanctrl[i].sensor_cnt > 0 || cfg.fanctrl[i].use_avgctrl)
                ? &cfg.fanctrl[i] : &cfg.profile->fanctrl[i];
        float peak = NAN;
        int matched = 0;
        int group_count = c->sensor_cnt;
        if (group_count < 0) group_count = 0;
        if (group_count > MAX_TARGETS) group_count = MAX_TARGETS;
        smc->fans[i].sensor_key_count = group_count;
        memset(smc->fans[i].sensor_keys, 0, sizeof(smc->fans[i].sensor_keys));
        memset(smc->fans[i].sensor_key_valid, 0, sizeof(smc->fans[i].sensor_key_valid));
        for (int j = 0; j < group_count; j++) {
            strlcpy(smc->fans[i].sensor_keys[j], c->sensors[j],
                    sizeof(smc->fans[i].sensor_keys[j]));
            int found = 0, all_valid = 1;
            for (int k = 0; k < smc->sensor_cnt; k++) {
                struct sensor *s = &smc->sensors[k];
                if (!strcmp(c->sensors[j], s->key)) {
                    found = 1;
                    if (!s->valid) all_valid = 0;
                    else if (!isfinite(peak) || s->value > peak) peak = s->value;
                }
            }
            /* Duplicate labels are one logical key: use the hottest sample,
             * but fail hot if any duplicate observation is unavailable. */
            if (found && all_valid) {
                smc->fans[i].sensor_key_valid[j] = true;
                matched++;
            }
        }
        /* Missing required targets must not silently reduce cooling. */
        smc->fans[i].sensor_avg = matched == c->sensor_cnt ? peak : NAN;
    }
}
