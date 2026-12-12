/*
 * logger.c - Fan control daemon for Apple Computers
 *
 * macfand - Mac Fan Control Daemon
 * Copyright (C) 2022 Aaron Blakely <aaron@ephasic.org>
*/

#include <stdio.h>
#include <string.h>
#include <math.h>

#include "util.h"
#include "config.h"
#include "control.h"
#include "logger.h"
#include "applesmc.h"

int printedNewLines = 0;

void logger(struct applesmc *smc, struct mfdconfig cfg, int fancy, int usef)
{
    int i, j, k;
    float sensor_avg = 0.0;

    if (fancy == 1)
    {
        if (printedNewLines == 0)
        {
            for (i = 0; i < smc->fan_cnt*2; i++)
                printf("\n");

            printedNewLines = 1;
        }

        printf("\033[s\033[%dA", smc->fan_cnt*2);
    }

    if (cfg.log_level > 0)
    {
        for (j = 0; j < smc->fan_cnt; j++)
        {
            const struct fan_ctrl *fan_config = cfg.fanctrl[j].active &&
                (cfg.fanctrl[j].sensor_cnt > 0 || cfg.fanctrl[j].use_avgctrl)
                    ? &cfg.fanctrl[j] : &cfg.profile->fanctrl[j];
            sensor_avg = fan_config->use_avgctrl ? smc->temp_avg : smc->fans[j].sensor_avg;
            char temp_text[32];
            if (!isfinite(sensor_avg))
                snprintf(temp_text, sizeof(temp_text), "N/A");
            else
                snprintf(temp_text, sizeof(temp_text), "%.0f%c", usef ? ctof(sensor_avg) : sensor_avg, usef ? 'F' : 'C');
            char actual_text[32];
            if (smc->fans[j].actual_valid)
                snprintf(actual_text, sizeof(actual_text), "%d RPM", smc->fans[j].actual_rpm);
            else
                snprintf(actual_text, sizeof(actual_text), "N/A");
            if (fancy == 1)
                printf("\033[u\033[0m\033[1;33mFan %d [%s]: Target %d RPM / Actual %s / Control temp: %s\033[u\033[0m\n", j+1, (cfg.profile->fandesc[j].desc[0] ? cfg.profile->fandesc[j].desc : "Unknown"), smc->fans[j].speed, actual_text, temp_text);
            else
                printf("Fan %d [%s]: Target %d RPM / Actual %s / Control temp: %s\n", j+1, (cfg.profile->fandesc[j].desc[0] ? cfg.profile->fandesc[j].desc : "Unknown"), smc->fans[j].speed, actual_text, temp_text);

            for (k = 0; k < fan_config->sensor_cnt; k++)
            {
                for (i = 0; i < smc->sensor_cnt; i++)
                {
                    if (strcmp(smc->sensors[i].key, fan_config->sensors[k]) == 0 && smc->sensors[i].blacklisted != true)
                    {
                        if (!smc->sensors[i].valid)
                        {
                            printf("\t%s = N/A", smc->sensors[i].key);
                        }
                        else if (fancy == 1)
                        {
                            if (usef == 1)
                            {
                                printf("\t\033[1;36m%s = %.0fF\033[0m", smc->sensors[i].key, ctof(smc->sensors[i].value));
                            }
                            else
                            {
                                printf("\t\033[1;36m%s = %.0fC\033[0m", smc->sensors[i].key, smc->sensors[i].value);
                            }
                        }
                        else
                        {
                            if (usef == 1)
                            {
                                printf("\t%s = %.0fF", smc->sensors[i].key, ctof(smc->sensors[i].value));
                            }
                            else
                            {
                                printf("\t%s = %.0fC", smc->sensors[i].key, smc->sensors[i].value);
                            }
                        }
                    }
                }
            }
            printf("\n");
        }

        if (fancy == 1)
            printf("\033[u\033[0m");
    }
    
    if (cfg.log_level > 1)
    {
        printf("Sensors:");
        for (j = 0; j < smc->sensor_cnt; j++)
        {
            if (smc->sensors[j].blacklisted == true)
                continue;
            
            if (fancy == 1)
            {
                if (usef == 1)
                {
                    printf("\033[u\033[0m\033[1;33m\t%s = %.0fF\033[0m", smc->sensors[j].key, ctof(smc->sensors[j].value));
                }
                else
                {
                    printf("\033[u\033[0m\033[1;33m\t%s = %.0fC\033[0m", smc->sensors[j].key, smc->sensors[j].value);
                }
                
            } else 
            {
                if (usef == 1)
                {
                    printf("\t%s=%.0fF", smc->sensors[j].key, ctof(smc->sensors[j].value));
                }
                else
                {
                    printf("\t%s=%.0fC", smc->sensors[j].key, smc->sensors[j].value);
                }
            }
        }

        printf("\n");
    }

    fflush(stdout);
}
