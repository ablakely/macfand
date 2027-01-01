/*
 * control.c - Fan control daemon for Apple Computers
 *
 * macfand - Mac Fan Control Daemon
 * Original macfanctld: Copyright (C) 2010 Mikael Strom
 * SPDX-License-Identifier: GPL-3.0-or-later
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
#include <time.h>

#include "util.h"
#include "config.h"
#include "control.h"
#include "logger.h"
#include "applesmc.h"


#include <errno.h>
#include <ctype.h>

static int read_mode(const char *path, int *mode)
{
    FILE *fp = fopen(path, "r");
    char value[32], *end;
    if (!fp) return 0;
    size_t used = fread(value, 1, sizeof(value) - 1, fp);
    int read_error = ferror(fp);
    int extra = fgetc(fp);
    if (fclose(fp)) read_error = 1;
    if (!used || read_error || extra != EOF || memchr(value, '\0', used)) return 0;
    value[used] = '\0';
    errno = 0;
    long parsed = strtol(value, &end, 10);
    if (errno || end == value || parsed < INT_MIN || parsed > INT_MAX) return 0;
    while (isspace((unsigned char)*end)) end++;
    if (*end) return 0;
    *mode = (int)parsed;
    return 1;
}

static int write_int(const char *path, int value)
{
    char buf[32];
    int len = snprintf(buf, sizeof(buf), "%d\n", value);
    int fd = open(path, O_WRONLY);
    if (fd < 0) { perror(path); return 0; }
    ssize_t n;
    do { n = write(fd, buf, (size_t)len); } while (n < 0 && errno == EINTR);
    int ok = n == len;
    if (!ok) fprintf(stderr, "Failed to write %s\n", path);
    if (close(fd)) { perror(path); ok = 0; }
    return ok;
}

int restore_fans(struct applesmc *smc)
{
    if (smc->macsmc_readonly) return -1; /* no unqualified restore writes */
    int failed = 0;
    for (int i = 0; i < smc->fan_cnt; i++) {
        struct fan *f = &smc->fans[i];
        if (!f->manual_owned) continue;
        if (!applesmc_path_valid(smc)) {
            fprintf(stderr, "Fan %d control device identity changed; refusing firmware-mode write\n", f->id);
            smc->control_fault_reason = MACFAND_FAULT_DEVICE_IDENTITY;
            smc->control_fault_fan_id = f->id;
            failed = 1;
            continue;
        }
        if (write_int(f->manual_path, f->auto_mode)) f->manual_owned = false;
        else {
            fprintf(stderr, "Fan %d remains marked manually owned; firmware mode restore failed\n", f->id);
            smc->control_fault_reason = MACFAND_FAULT_RESTORE_WRITE;
            smc->control_fault_fan_id = f->id;
            failed = 1;
        }
    }
    if (failed) smc->control_fault = true;
    return failed ? -1 : 0;
}

int adjust(struct applesmc *smc, struct mfdconfig cfg)
{
    read_sensors(smc, cfg);
    calc_fan(smc, cfg);
    if (smc->profile == MACFAND_PROFILE_APPLE_AUTOMATIC) return 0;
    return set_fan(smc, cfg);
}

void calc_fan(struct applesmc *smc, struct mfdconfig cfg)
{
    /* Keep the historical fallback, while allowing validated model-specific
     * profile thresholds and explicit administrator overrides. */
    int emergency_temp = cfg.emergency_temp > 0 ? cfg.emergency_temp :
        (cfg.profile && cfg.profile->defaultcfg && cfg.profile->defaultcfg->emergency_temp > 0
            ? cfg.profile->defaultcfg->emergency_temp : 90);
    int emergency_hysteresis = cfg.temp_hysteresis >= 0 && cfg.temp_hysteresis <= 10
        ? cfg.temp_hysteresis : 0;
    smc->emergency_temp = emergency_temp;
    smc->emergency = !isfinite(smc->temp_max) || smc->temp_max >= emergency_temp;
    for (int i = 0; i < smc->fan_cnt; i++) {
        struct fan *f = &smc->fans[i];
        const struct fan_ctrl *c = &cfg.fanctrl[i], *p = &cfg.profile->fanctrl[i];
        int lo = c->min_speed > 0 ? c->min_speed : p->min_speed;
        int hi = c->max_speed > 0 ? c->max_speed : p->max_speed;
        lo = lo > f->min_rpm ? lo : f->min_rpm;
        hi = hi > 0 && hi < f->max_rpm ? hi : f->max_rpm;
        int use_avg = c->active && (c->sensor_cnt > 0 || c->use_avgctrl)
            ? c->use_avgctrl : p->use_avgctrl;
        int floor = use_avg ? (cfg.temp_avg_floor > 0 ? cfg.temp_avg_floor : cfg.profile->defaultcfg->temp_avg_floor)
                            : (c->floor > 0 ? c->floor : p->floor);
        int ceil = use_avg ? (cfg.temp_avg_ceiling > 0 ? cfg.temp_avg_ceiling : cfg.profile->defaultcfg->temp_avg_ceiling)
                           : (c->ceiling > 0 ? c->ceiling : p->ceiling);
        float temp = use_avg ? smc->temp_avg : f->sensor_avg;
        int emergency = !isfinite(temp) || !isfinite(smc->temp_max) ||
            smc->temp_max >= emergency_temp || temp >= emergency_temp;
        /* Emergency cooling stays latched through small threshold crossings.
         * Invalid observations remain fail-hot and cannot clear the latch. */
        if (emergency) f->emergency_latched = true;
        else if (f->emergency_latched) {
            float release_temp = (float)(emergency_temp - emergency_hysteresis);
            if (temp < release_temp && smc->temp_max < release_temp)
                f->emergency_latched = false;
            else
                emergency = true;
        }
        if (emergency || floor >= ceil || lo > hi) {
            smc->emergency = true;
            if (!isfinite(temp)) f->control_temp_valid = false;
            f->speed = f->max_rpm;
            continue;
        }
        if (cfg.temp_hysteresis > 0 && f->control_temp_valid &&
            fabsf(temp - f->control_temp) < cfg.temp_hysteresis)
            temp = f->control_temp;
        f->control_temp = temp;
        f->control_temp_valid = true;
        if (smc->profile == MACFAND_PROFILE_MAXIMUM_COOLING) {
            f->speed = f->max_rpm;
            continue;
        }
        float t = (temp - floor) / (ceil - floor);
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        /* Preserve hardware-reported integer bounds in double precision. A
         * float conversion of INT_MAX rounds upward and can overflow when
         * converted back to int on an extreme but syntactically valid ABI. */
        double interpolated = (double)lo + (double)t * ((double)hi - (double)lo);
        int target = interpolated <= lo ? lo :
                     interpolated >= hi ? hi : (int)(interpolated + 0.5);
        if (smc->profile == MACFAND_PROFILE_QUIET)
            target = lo + (int)lroundf((target - lo) * 0.75f);
        else if (smc->profile == MACFAND_PROFILE_PERFORMANCE)
            target += (int)lroundf((hi - target) * 0.25f);
        /* Ordinary increases may be smoothed; emergency paths bypass this. */
        if (f->target_valid && target > f->last_target && cfg.rampup_step > 0) {
            int increase = target - f->last_target;
            if (increase > cfg.rampup_step)
                target = f->last_target + cfg.rampup_step;
        }
        if (f->target_valid && target < f->last_target) {
            int decrease = f->last_target - target;
            if (cfg.rampdown_deadband > 0 && decrease < cfg.rampdown_deadband)
                target = f->last_target;
            else if (cfg.rampdown_step > 0 && decrease > cfg.rampdown_step)
                target = f->last_target - cfg.rampdown_step;
        }
        if (target < f->min_rpm) target = f->min_rpm;
        if (target > f->max_rpm) target = f->max_rpm;
        f->speed = target;
    }
    unsigned capacity = cfg.history_samples < 0 ? 0U : (unsigned)cfg.history_samples;
    if (capacity > THERMAL_HISTORY_CAPACITY) capacity = THERMAL_HISTORY_CAPACITY;
    if (smc->history_capacity != capacity)
        smc->history_count = smc->history_next = 0;
    smc->history_capacity = capacity;
    if (!capacity) {
        smc->history_count = smc->history_next = 0;
        return;
    }
    if (smc->history_next >= capacity) smc->history_next %= capacity;
    struct timespec now = {0};
    int timestamp_valid = clock_gettime(CLOCK_MONOTONIC, &now) == 0;
    struct thermal_sample *sample = &smc->history[smc->history_next];
    sample->timestamp_usec = (uint64_t)now.tv_sec * 1000000U + (uint64_t)now.tv_nsec / 1000U;
    sample->valid = timestamp_valid && smc->active_sensors > 0 && isfinite(smc->temp_max);
    sample->temperature_max = sample->valid ? smc->temp_max : NAN;
    sample->emergency = smc->emergency;
    smc->history_next = (smc->history_next + 1) % capacity;
    if (smc->history_count < capacity) smc->history_count++;
}

int set_fan(struct applesmc *smc, struct mfdconfig cfg)
{
    (void)cfg;
    if (smc->macsmc_readonly) {
        fprintf(stderr, "macsmc_hwmon fan control is not qualified; refusing writes\n");
        smc->control_fault = true;
        smc->control_fault_reason = MACFAND_FAULT_MODE_UNEXPECTED;
        return -1;
    }
    smc->control_fault = false;
    smc->control_fault_reason = MACFAND_FAULT_NONE;
    smc->control_fault_fan_id = 0;
    for (int i = 0; i < smc->fan_cnt; i++) {
        struct fan *f = &smc->fans[i];
        if (!applesmc_path_valid(smc)) {
            smc->control_fault_reason = MACFAND_FAULT_DEVICE_IDENTITY;
            smc->control_fault_fan_id = f->id;
            fprintf(stderr, "Fan %d control device identity changed; refusing fan writes\n", f->id);
            goto fail;
        }
        if (!f->manual_owned) {
            int mode;
            if (!read_mode(f->manual_path, &mode)) {
                smc->control_fault_reason = MACFAND_FAULT_MODE_READ;
                smc->control_fault_fan_id = f->id;
                fprintf(stderr, "Fan %d mode is unreadable; refusing to acquire it\n", f->id);
                goto fail;
            }
            if (mode != f->auto_mode) {
                smc->control_fault_reason = MACFAND_FAULT_MODE_UNEXPECTED;
                smc->control_fault_fan_id = f->id;
                fprintf(stderr, "Fan %d is not firmware-controlled; refusing to acquire it\n", f->id);
                goto fail;
            }
            /* Mark ownership before writing in case a short write changed the mode. */
            f->manual_owned = true;
            if (!write_int(f->manual_path, 1)) {
                smc->control_fault_reason = MACFAND_FAULT_MODE_WRITE;
                smc->control_fault_fan_id = f->id;
                goto fail;
            }
        } else {
            int mode;
            if (!read_mode(f->manual_path, &mode)) {
                smc->control_fault_reason = MACFAND_FAULT_MODE_READ;
                smc->control_fault_fan_id = f->id;
                fprintf(stderr, "Fan %d mode is unreadable; stopping manual control\n", f->id);
                goto fail;
            }
            if (mode != 1) {
                f->manual_owned = false;
                smc->control_fault_reason = MACFAND_FAULT_MODE_UNEXPECTED;
                smc->control_fault_fan_id = f->id;
                fprintf(stderr, "Fan %d manual ownership changed externally\n", f->id);
                goto fail;
            }
        }
        if (!write_int(f->out_path, f->speed)) {
            smc->control_fault_reason = MACFAND_FAULT_TARGET_WRITE;
            smc->control_fault_fan_id = f->id;
            goto fail;
        }
        f->last_target = f->speed;
        f->target_valid = true;
    }
    smc->control_fault = false;
    smc->control_fault_reason = MACFAND_FAULT_NONE;
    smc->control_fault_fan_id = 0;
    return 0;
fail:
    smc->control_fault = true;
    if (restore_fans(smc) < 0)
        fprintf(stderr, "Fan control failed; one or more fans could not be returned to firmware\n");
    else
        fprintf(stderr, "Fan control failed; returned control to firmware\n");
    return -1;
}
