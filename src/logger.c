/*
 * logger.c - Fan control daemon for Apple Computers
 *
 * macfand - Mac Fan Control Daemon
 * Copyright (C) 2022 Aaron Blakely <aaron@ephasic.org>
*/

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <unistd.h>

#include "util.h"
#include "config.h"
#include "control.h"
#include "logger.h"
#include "applesmc.h"

static void describe_temperature(char *out, size_t size, float value, bool valid, int usef)
{
    if (!valid || !isfinite(value))
        snprintf(out, size, "N/A");
    else
        snprintf(out, size, "%.0f%c", usef ? ctof(value) : value, usef ? 'F' : 'C');
}

static void print_sensor(const char *key, float value, bool valid, int color, int usef)
{
    char temp_text[32];
    describe_temperature(temp_text, sizeof(temp_text), value, valid, usef);
    printf("\t%s%s = %s%s", color ? "\033[1;36m" : "", key, temp_text,
           color ? "\033[0m" : "");
}

void logger(struct applesmc *smc, struct mfdconfig cfg, int fancy, int usef)
{
    /* Append complete frames. Cursor rewinds cannot safely account for
     * wrapped lines or changing inventories. Color only a real terminal. */
    int color = fancy && isatty(STDOUT_FILENO);
    if (cfg.log_level <= 0) return;
    for (int j = 0; j < smc->fan_cnt; j++) {
        const struct fan_ctrl *fan_config = cfg.fanctrl[j].active &&
            (cfg.fanctrl[j].sensor_cnt > 0 || cfg.fanctrl[j].use_avgctrl)
                ? &cfg.fanctrl[j] : &cfg.profile->fanctrl[j];
        float control_temp = fan_config->use_avgctrl ? smc->temp_avg : smc->fans[j].sensor_avg;
        char temp_text[32], actual_text[32];
        describe_temperature(temp_text, sizeof(temp_text), control_temp, true, usef);
        if (smc->fans[j].actual_valid)
            snprintf(actual_text, sizeof(actual_text), "%d RPM", smc->fans[j].actual_rpm);
        else
            snprintf(actual_text, sizeof(actual_text), "N/A");
        printf("%sFan %d [%s]: Target %d RPM / Actual %s / Control temp: %s%s\n",
               color ? "\033[1;33m" : "", j+1,
               cfg.profile->fandesc[j].desc[0] ? cfg.profile->fandesc[j].desc : "Unknown",
               smc->fans[j].speed, actual_text, temp_text, color ? "\033[0m" : "");
        for (int k = 0; k < fan_config->sensor_cnt && k < MAX_TARGETS; k++) {
            bool found = false;
            for (int i = 0; i < smc->sensor_cnt; i++) {
                const struct sensor *sensor = &smc->sensors[i];
                if (strcmp(sensor->key, fan_config->sensors[k]) || sensor->blacklisted) continue;
                print_sensor(sensor->key, sensor->value, sensor->valid, color, usef);
                found = true;
            }
            if (!found) print_sensor(fan_config->sensors[k], NAN, false, color, usef);
        }
        printf("\n");
    }
    if (cfg.log_level > 1) {
        printf("Sensors:\n");
        for (int j = 0; j < smc->sensor_cnt; j++) {
            const struct sensor *sensor = &smc->sensors[j];
            if (sensor->blacklisted) continue;
            print_sensor(sensor->key, sensor->value, sensor->valid, color, usef);
            printf("\n");
        }
    }
    fflush(stdout);
}
