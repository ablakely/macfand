#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "applesmc.h"
#include "control.h"

int main(int argc, char **argv)
{
    assert(argc == 2);
    struct applesmc smc = {0}, legacy = {0};
    struct modelProfile profile = {0};
    struct mfdconfig cfg = {0}, defaults = {0};
    cfg.profile = &profile;
    profile.defaultcfg = &defaults;
    /* The normal daemon must not discover the experimental backend. */
    assert(find_applesmc(&legacy) < 0);
    assert(!strcmp(argv[1], "good") ? find_macsmc_hwmon_readonly(&smc) == 0 :
                                     find_macsmc_hwmon_readonly(&smc) < 0);
    if (!strcmp(argv[1], "good")) {
        assert(smc.macsmc_readonly && smc.fan_cnt == 1);
        assert(smc.fans[0].actual_valid && smc.fans[0].last_target == 1400);
        assert(!smc.fans[0].manual_owned && !smc.fans[0].target_valid);
        assert(scan_sensors(&smc, cfg) == 0 && smc.sensor_cnt == 2);
        assert(!strcmp(smc.sensors[0].key, "TG0D"));
        assert(!strcmp(smc.sensors[1].key, "CPU proximity"));
        smc.fans[0].speed = 2000;
        assert(set_fan(&smc, cfg) < 0);
        smc.fans[0].manual_owned = true; /* even accidental ownership cannot write */
        assert(restore_fans(&smc) < 0);
        free(smc.fans);
        free(smc.sensors);
    }
    return 0;
}
