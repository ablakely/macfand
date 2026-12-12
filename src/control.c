/*
 * control.c - Fan control daemon for Apple Computers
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
#include "logger.h"
#include "applesmc.h"


#include <errno.h>

static int write_int(const char *path, int value)
{
    char buf[32];
    int len = snprintf(buf, sizeof(buf), "%d\n", value);
    int fd = open(path, O_WRONLY);
    if (fd < 0) { perror(path); return 0; }
    ssize_t n = write(fd, buf, len);
    int ok = n == len;
    if (!ok) fprintf(stderr, "Failed to write %s\n", path);
    if (close(fd)) { perror(path); ok = 0; }
    return ok;
}

int restore_fans(struct applesmc *smc)
{
    int failed = 0;
    for (int i = 0; i < smc->fan_cnt; i++) {
        struct fan *f = &smc->fans[i];
        if (!f->manual_owned) continue;
        if (write_int(f->manual_path, f->auto_mode)) f->manual_owned = false;
        else {
            fprintf(stderr, "Fan %d remains marked manually owned; firmware mode restore failed\n", f->id);
            failed = 1;
        }
    }
    return failed ? -1 : 0;
}

int adjust(struct applesmc *smc, struct mfdconfig cfg)
{
    read_sensors(smc, cfg);
    calc_fan(smc, cfg);
    return set_fan(smc, cfg);
}

void calc_fan(struct applesmc *smc, struct mfdconfig cfg)
{
    smc->emergency = !isfinite(smc->temp_max) || smc->temp_max >= 90;
    for (int i = 0; i < smc->fan_cnt; i++) {
        struct fan *f = &smc->fans[i];
        const struct fan_ctrl *c = &cfg.fanctrl[i], *p = &cfg.profile->fanctrl[i];
        int lo = c->min_speed > 0 ? c->min_speed : p->min_speed;
        int hi = c->max_speed > 0 ? c->max_speed : p->max_speed;
        lo = lo > f->min_rpm ? lo : f->min_rpm;
        hi = hi > 0 && hi < f->max_rpm ? hi : f->max_rpm;
        int use_avg = c->active ? c->use_avgctrl : p->use_avgctrl;
        int floor = use_avg ? (cfg.temp_avg_floor > 0 ? cfg.temp_avg_floor : cfg.profile->defaultcfg->temp_avg_floor)
                            : (c->floor > 0 ? c->floor : p->floor);
        int ceil = use_avg ? (cfg.temp_avg_ceiling > 0 ? cfg.temp_avg_ceiling : cfg.profile->defaultcfg->temp_avg_ceiling)
                           : (c->ceiling > 0 ? c->ceiling : p->ceiling);
        float temp = use_avg ? smc->temp_avg : f->sensor_avg;
        int emergency = !isfinite(temp) || !isfinite(smc->temp_max) || smc->temp_max >= 90;
        if (emergency || floor >= ceil || lo > hi) {
            smc->emergency = true;
            f->speed = f->max_rpm;
            continue;
        }
        float t = (temp - floor) / (ceil - floor);
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        int target = (int)lroundf(lo + t * (hi - lo));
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
}

int set_fan(struct applesmc *smc, struct mfdconfig cfg)
{
    (void)cfg;
    for (int i = 0; i < smc->fan_cnt; i++) {
        struct fan *f = &smc->fans[i];
        if (!f->manual_owned) {
            /* Mark ownership before writing in case a short write changed the mode. */
            f->manual_owned = true;
            if (!write_int(f->manual_path, 1)) goto fail;
        }
        if (!write_int(f->out_path, f->speed)) goto fail;
        f->last_target = f->speed;
        f->target_valid = true;
    }
    return 0;
fail:
    if (restore_fans(smc) < 0)
        fprintf(stderr, "Fan control failed; one or more fans could not be returned to firmware\n");
    else
        fprintf(stderr, "Fan control failed; returned control to firmware\n");
    return -1;
}
