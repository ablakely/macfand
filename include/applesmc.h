/*
 * applesmc.h - Fan control daemon for Apple Computers
 *
 * macfand - Mac Fan Control Daemon
 * Copyright (C) 2022 Aaron Blakely <aaron@ephasic.org>
*/

#ifndef APPLESMC_H
#define APPLESMC_H


#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include "config.h"
#define THERMAL_HISTORY_CAPACITY MAX_HISTORY_SAMPLES
/* Bounds on actual channels, not their numeric sysfs indices. External
 * slots are reserved independently for every configured fan target. */
#define MAX_HWMON_SENSOR_CHANNELS 512
#define MAX_EXTERNAL_SENSOR_CHANNELS (MAXFANS * MAX_TARGETS)
#define MAX_SENSOR_INVENTORY (MAX_HWMON_SENSOR_CHANNELS + MAX_EXTERNAL_SENSOR_CHANNELS)

struct sensor
{
    int id;
    bool blacklisted;
    char key[SENSKEY_MAXLEN];
    char name[50];
    char fname[PATH_MAX];
    char hwmon_path[PATH_MAX];
    char provider_name[64];
    char runtime_status_path[PATH_MAX];
    dev_t hwmon_dev;
    ino_t hwmon_ino;
    float value;
    bool valid;
    bool external_hwmon;
    bool power_supply_sensor;
    bool hwmon_identity_valid;
    bool require_runtime_active;
    uint64_t last_valid_usec;
};

struct fan
{
    int  id;
    char out_path[PATH_MAX];
    char input_path[PATH_MAX];
    char manual_path[PATH_MAX];
    int  speed;
    int actual_rpm;
    bool actual_valid;
    uint64_t actual_last_valid_usec;
    int last_target;
    bool target_valid;
    float control_temp;
    bool control_temp_valid;
    bool emergency_latched;
    int min_rpm, max_rpm;
    int auto_mode;
    bool manual_owned;
    float sensor_avg;
    int sensor_key_count;
    char sensor_keys[MAX_TARGETS][SENSKEY_MAXLEN];
    bool sensor_key_valid[MAX_TARGETS];
};

struct thermal_sample
{
    uint64_t timestamp_usec;
    float temperature_max;
    bool valid;
    bool emergency;
};

enum macfand_profile
{
    MACFAND_PROFILE_CONFIGURED = 0,
    MACFAND_PROFILE_APPLE_AUTOMATIC,
    MACFAND_PROFILE_QUIET,
    MACFAND_PROFILE_BALANCED,
    MACFAND_PROFILE_PERFORMANCE,
    MACFAND_PROFILE_MAXIMUM_COOLING
};

enum macfand_control_fault_reason
{
    MACFAND_FAULT_NONE = 0,
    MACFAND_FAULT_MODE_READ,
    MACFAND_FAULT_MODE_UNEXPECTED,
    MACFAND_FAULT_MODE_WRITE,
    MACFAND_FAULT_TARGET_WRITE,
    MACFAND_FAULT_RESTORE_WRITE,
    MACFAND_FAULT_DEVICE_IDENTITY
};

struct applesmc
{
    char   path[PATH_MAX];
    dev_t  hwmon_dev;
    ino_t  hwmon_ino;
    bool   hwmon_identity_valid;
    bool   macsmc_readonly; /* experimental discovery only; never acquire fans */
    char   detected_model_id[64];
    char   profile_model_id[32];
    int    sensor_cnt;
    int    fan_cnt;
    float  temp_avg;
    float  temp_max;
    int    active_sensors;
    bool   emergency;
    bool   control_fault;
    enum macfand_control_fault_reason control_fault_reason;
    int    control_fault_fan_id;
    int    emergency_temp;
    uint64_t observation_usec;
    bool observation_time_valid;
    enum macfand_profile profile;
    struct thermal_sample history[THERMAL_HISTORY_CAPACITY];
    unsigned history_next;
    unsigned history_count;
    unsigned history_capacity;
    
    struct sensor *sensors;
    struct fan *fans;
    struct mfdconfig *defaults;
};

int countFans(char *basePath);
int applesmc_path_valid(const struct applesmc *smc);
int detect_apple_model(char *model_id, size_t model_id_size);
int find_applesmc(struct applesmc *smc);
int find_macsmc_hwmon_readonly(struct applesmc *smc);
int scan_sensors(struct applesmc *smc, struct mfdconfig cfg);
void read_sensors(struct applesmc *smc, struct mfdconfig cfg);

#endif
