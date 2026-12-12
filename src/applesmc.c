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
    int n = snprintf(out, size, "%s/%s", base, name);
    return n >= 0 && (size_t)n < size;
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

static int smc_name(const char *base)
{
    char path[PATH_MAX], name[64];
    if (!path_join(path, sizeof(path), base, "name")) return 0;
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    int ok = fgets(name, sizeof(name), fp) != NULL;
    fclose(fp);
    if (!ok) return 0;
    name[strcspn(name, "\r\n")] = 0;
    return strcmp(name, APPLESMC_ID) == 0;
}

int applesmc_path_valid(const struct applesmc *smc)
{
    struct stat st;
    return smc && smc->path[0] && smc->hwmon_identity_valid &&
        smc_name(smc->path) && stat(smc->path, &st) == 0 &&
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
    smc->sensors = calloc(MAXSENSORS, sizeof(*smc->sensors));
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
        if (smc_name(base) && countFans(base)) selected = base;
        else if (smc_name(legacy) && countFans(legacy)) selected = legacy;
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

int scan_sensors(struct applesmc *smc, struct mfdconfig cfg)
{
    smc->sensor_cnt = 0;
    for (int i = 1; i <= MAXSENSORS; i++) {
        char path[PATH_MAX], label[64];
        if (!attr(path, smc->path, "temp%d_input", i) || access(path, R_OK)) continue;
        struct sensor *s = &smc->sensors[smc->sensor_cnt];
        memset(s, 0, sizeof(*s));
        s->id = i;
        strlcpy(s->fname, path, sizeof(s->fname));
        attr(path, smc->path, "temp%d_label", i);
        FILE *fp = fopen(path, "r");
        if (!fp) continue;
        int ok = fgets(label, sizeof(label), fp) != NULL;
        fclose(fp);
        if (!ok) continue;
        label[strcspn(label, "\r\n")] = 0;
        if (!*label || strlen(label) >= sizeof(s->key)) continue;
        strlcpy(s->key, label, sizeof(s->key));
        for (int j = 0; j < cfg.blacklist_cnt; j++)
            if (!strcmp(s->key, cfg.blacklist[j])) s->blacklisted = true;
        for (int j = 0; j < cfg.profile->defaultcfg->blacklist_cnt; j++)
            if (!strcmp(s->key, cfg.profile->defaultcfg->blacklist[j])) s->blacklisted = true;
        for (int j = 0; j < MAXSENSORS; j++) {
            if (cfg.profile->sensordesc[j].id[0] && !strcmp(s->key, cfg.profile->sensordesc[j].id)) {
                strlcpy(s->name, cfg.profile->sensordesc[j].desc, sizeof(s->name));
                break;
            }
        }
        printf("%d: %s - %s%s\n", i, s->key, *s->name ? s->name : "???",
               s->blacklisted ? " (ignored)" : "");
        smc->sensor_cnt++;
    }
    if (!smc->sensor_cnt) {
        fprintf(stderr, "No sensors detected\n");
        return -1;
    }
    return 0;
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
        s->valid = !s->blacklisted && read_int(s->fname, &raw) && raw > 0 && raw <= 120000;
        s->value = s->valid ? raw / 1000.0f : NAN;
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
