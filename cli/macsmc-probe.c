/* Read-only integration probe for PR #20. No control functions are linked. */
#include <stdio.h>
#include <stdlib.h>
#include "applesmc.h"

int main(void)
{
    struct applesmc smc = {0};
    struct modelProfile profile = {0};
    struct mfdconfig defaults = {0}, cfg = {0};
    cfg.profile = &profile;
    profile.defaultcfg = &defaults;
    char model[64];
    printf("Model: %s\n", detect_apple_model(model, sizeof(model)) ? model : "unverified");
    puts("Read-only macsmc_hwmon discovery; no fan mode or target changes.");
    if (find_macsmc_hwmon_readonly(&smc) < 0) return 1;
    printf("hwmon: %s\n", smc.path);
    for (int i = 0; i < smc.fan_cnt; i++) {
        const struct fan *fan = &smc.fans[i];
        printf("Fan %d: min %d max %d actual %d observed target %d RPM; mode unknown\n",
            fan->id, fan->min_rpm, fan->max_rpm, fan->actual_rpm, fan->last_target);
    }
    int result = scan_sensors(&smc, cfg);
    if (result == 0) printf("Sensor channels: %d\n", smc.sensor_cnt);
    free(smc.fans);
    free(smc.sensors);
    return result < 0 ? 1 : 0;
}
