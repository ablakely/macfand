/*
 *  macfand - Mac Fan Control Daemon
 *  Copyright (C) 2022 Aaron Blakely <aaron@ephasic.org>
 */

#ifndef CONFIG_H_
#define CONFIG_H_

#include <stdbool.h>
#include <limits.h>

#define MAX_EXCLUDE		20
#define MAX_TARGETS     10

#ifndef HWMON_DIR
#define HWMON_DIR		"/sys/class/hwmon"
#endif
#ifndef POWERSUPPLY_DIR
#define POWERSUPPLY_DIR	"/sys/class/power_supply"
#endif
#define APPLESMC_ID		"applesmc"
#define SENSKEY_MAXLEN	64
#define MAXFANS         18
#define MAX_PROFILE_SENSOR_DESCRIPTIONS      100
#define MAX_HISTORY_SAMPLES 60
#define MAX_POLLING_INTERVAL_SECONDS 60
#define MACHINESDIR     "/usr/share/macfand/machines"

#define max(a,b)	(a > b ? a : b)
#define min(a,b)	(a < b ? a : b)

struct fan_ctrl
{
    int num;
    char sensors[MAX_TARGETS][SENSKEY_MAXLEN];
    int floor;
    int ceiling;
    int use_avgctrl;
    int active;
    int min_speed;
    int max_speed;
    int sensor_cnt;
};

struct mfdconfig
{
    char   *modelID;
    char   profileDir[PATH_MAX];
    int    log_level;
    int    temp_avg_floor;
    int    temp_avg_ceiling;
    bool   use_avgctrl;
    int    pollingInterval;
    int    rampdown_deadband;
    int    rampdown_step;
    int    rampup_step;
    int    temp_hysteresis;
    int    emergency_temp;
    int    history_samples;
    bool   valid;
    char   blacklist[MAX_EXCLUDE][SENSKEY_MAXLEN];
    int    blacklist_cnt;
    struct fan_ctrl fanctrl[MAXFANS];
    struct modelProfile *profile;
};

struct modelProfile
{
    struct sensor_desc
    {
        char id[SENSKEY_MAXLEN];
        char desc[500];
    } sensordesc[MAX_PROFILE_SENSOR_DESCRIPTIONS];

    struct fan_desc
    {
        int  num;
        char desc[500];
    } fandesc[MAXFANS];

    struct fan_ctrl fanctrl[MAXFANS];
    struct mfdconfig *defaultcfg;
};

struct mfdconfig read_cfg(struct mfdconfig config, char *file);
struct modelProfile *read_profile(struct mfdconfig inscfg, char *modelID);

#endif /* CONFIG_H_ */
