#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "applesmc.h"
#include "control.h"

int main(int argc, char **argv)
{
    assert(argc == 3);
    struct applesmc smc = {0};
    struct modelProfile profile = {0};
    struct mfdconfig defaults = {0}, cfg = {0};
    profile.defaultcfg = &defaults;
    cfg.profile = &profile;
    cfg.emergency_temp = 90;
    profile.fanctrl[0] = (struct fan_ctrl){
        .sensor_cnt = 1, .floor = 40, .ceiling = 80, .min_speed = 2000, .max_speed = 6000
    };
    strcpy(profile.fanctrl[0].sensors[0], "HIGH");
    profile.fanctrl[1] = profile.fanctrl[0];
    strcpy(profile.fanctrl[1].sensors[0], "coretemp:Package id 0");
    assert(find_applesmc(&smc) == 0);
    assert(smc.fan_cnt == 2);
    if (!strcmp(argv[2], "reject")) {
        assert(scan_sensors(&smc, cfg) < 0);
        assert(smc.sensor_cnt == 0);
        assert(!smc.fans[0].manual_owned && !smc.fans[1].manual_owned);
    } else {
        assert(scan_sensors(&smc, cfg) == 0);
        assert(smc.sensor_cnt == 105);
        for (int i = 0; i < 103; i++) assert(smc.sensors[i].id == i + 1);
        assert(smc.sensors[103].id == 4096 && !strcmp(smc.sensors[103].key, "HIGH"));
        assert(smc.sensors[104].id == 8192 && smc.sensors[104].external_hwmon);
        read_sensors(&smc, cfg);
        assert(smc.active_sensors == 105 && smc.temp_max == 95.0f);
        assert(smc.fans[0].sensor_avg == 95.0f && smc.fans[1].sensor_avg == 60.0f);
        calc_fan(&smc, cfg);
        assert(smc.emergency && smc.fans[0].speed == 6000 && smc.fans[1].speed == 6000);
        char path[PATH_MAX];
        assert(snprintf(path, sizeof(path), "%s/temp4096_input", argv[1]) < (int)sizeof(path));
        assert(unlink(path) == 0);
        read_sensors(&smc, cfg);
        calc_fan(&smc, cfg);
        assert(smc.emergency && smc.fans[0].speed == 6000);
        assert(smc.fans[1].speed == 4000);
        assert(!smc.sensors[103].valid && !smc.fans[0].sensor_key_valid[0]);
        /* A later discovery must not silently omit the missing channel. */
        assert(scan_sensors(&smc, cfg) < 0 && smc.sensor_cnt == 0);
    }
    free(smc.sensors);
    free(smc.fans);
    puts("sensor inventory fixture PASS");
    return 0;
}
