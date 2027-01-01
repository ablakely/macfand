#include <stdlib.h>
#include <string.h>
#include "applesmc.h"

int main(void)
{
    struct applesmc smc = {0};
    int result = find_applesmc(&smc);
    if (result != 0 && (smc.fans != NULL || smc.sensors != NULL || smc.fan_cnt != 0))
        return 2;
    if (result == 0) {
        struct mfdconfig cfg = {0};
        int sensor_result = scan_sensors(&smc, cfg);
        free(smc.fans);
        free(smc.sensors);
        return sensor_result == 0 ? 3 : 1;
    }
    free(smc.fans);
    free(smc.sensors);
    return result == 0 ? 0 : 1;
}
