/*
 * config.c - Configuration File Parser
 *
 * macfand - Fan control daemon for Apple Computers
 * Original macfanctld: Copyright (C) 2010 Mikael Strom
 * macfand modifications: Aaron Blakely <aaron@ephasic.org>
 * SPDX-License-Identifier: GPL-3.0-or-later
**/

#include <stdio.h>
#include <stdlib.h>
#include <libconfig.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <dirent.h>
#include <assert.h>
#include <unistd.h>
#include <stdint.h>
#include <inttypes.h>
#include <math.h>

#include "util.h"
#include "config.h"
#include "control.h"

static int copy_sensor_identifier(char dst[SENSKEY_MAXLEN], const char *src)
{
    if (!src || !*src || strlen(src) >= SENSKEY_MAXLEN) return 0;
    memcpy(dst, src, strlen(src) + 1);
    return 1;
}

static int copy_sensor_key(char dst[SENSKEY_MAXLEN], const char *src,
                           const char keys[][SENSKEY_MAXLEN], int count)
{
    if (!copy_sensor_identifier(dst, src)) return 0;
    for (int i = 0; i < count; i++)
        if (!strcmp(keys[i], src)) return 0;
    return 1;
}

static int setting_is_sequence(const config_setting_t *setting)
{
    int type = config_setting_type(setting);
    return type == CONFIG_TYPE_ARRAY || type == CONFIG_TYPE_LIST;
}

struct mfdconfig read_cfg(struct mfdconfig config, char *file)
{
    int count, n, n2;
    config_t cfg, *cf;
    config_setting_t *fan_ctrl, *blacklist, *fansensors;

    const char *sensor = NULL;
    int valid = 1;
    const char *base = NULL;
    
    cf = &cfg;
    config.valid = false;


    int intbase, boolbase;

    config_init(cf);

    if (!config_read_file(cf, file))
    {
        printf("[macfand.conf:%d] Configuration file error: %s\n",
            config_error_line(cf),
            config_error_text(cf)
        );

        config_destroy(cf);
        return config;
    }

    if (config_lookup_string(cf, "config.modelID", &base))
    {
        if (!base || strnlen(base, 32) >= 32) {
            fprintf(stderr, "Invalid config.modelID (maximum length is 31 bytes)\n");
            valid = 0;
        } else {
            strlcpy(config.modelID, base, 32);
        }
    }

    if (config_lookup_string(cf, "config.profileDir", &base))
    {
        if (!base || !*base) {
            fprintf(stderr, "Invalid config.profileDir (path is empty)\n");
            valid = 0;
        } else if (strnlen(base, sizeof(config.profileDir)) >= sizeof(config.profileDir)) {
            fprintf(stderr, "Invalid config.profileDir (path exceeds PATH_MAX)\n");
            valid = 0;
        } else {
            strlcpy(config.profileDir, base, sizeof(config.profileDir));
        }
    }
    else
    {
        strlcpy(config.profileDir, MACHINESDIR, strlen(MACHINESDIR)+1);
    }

    if (config_lookup_int(cf, "config.polling_interval", &intbase))
    {
        if (intbase > 0 && intbase <= MAX_POLLING_INTERVAL_SECONDS)
            config.pollingInterval = intbase;
        else {
            if (intbase > MAX_POLLING_INTERVAL_SECONDS)
                fprintf(stderr, "Ignoring out-of-range config.polling_interval (expected 1..%d seconds)\n",
                        MAX_POLLING_INTERVAL_SECONDS);
            config.pollingInterval = 5;
        }
    }
    else
    {
        config.pollingInterval = 5;
    }

    if (config_lookup_int(cf, "config.rampdown_deadband", &intbase) && intbase > 0)
        config.rampdown_deadband = intbase;
    if (config_lookup_int(cf, "config.rampdown_step", &intbase) && intbase > 0)
        config.rampdown_step = intbase;
    if (config_lookup_int(cf, "config.rampup_step", &intbase) && intbase > 0)
        config.rampup_step = intbase;
    if (config_lookup_int(cf, "config.temp_hysteresis", &intbase)) {
        if (intbase >= 0 && intbase <= 10) config.temp_hysteresis = intbase;
        else fprintf(stderr, "Ignoring out-of-range config.temp_hysteresis (expected 0..10 C)\n");
    }
    if (config_lookup_int(cf, "config.emergency_temp", &intbase)) {
        if (intbase >= 50 && intbase <= 90) config.emergency_temp = intbase;
        else fprintf(stderr, "Ignoring out-of-range config.emergency_temp (expected 50..90 C)\n");
    }
    config.history_samples = MAX_HISTORY_SAMPLES;
    if (config_lookup_int(cf, "config.history_samples", &intbase)) {
        if (intbase >= 0 && intbase <= MAX_HISTORY_SAMPLES) config.history_samples = intbase;
        else fprintf(stderr, "Ignoring out-of-range config.history_samples (expected 0..%d)\n",
                     MAX_HISTORY_SAMPLES);
    }

    if (config_lookup_int(cf, "config.log_level", &intbase)) {
        if (intbase >= 0 && intbase <= 2) config.log_level = intbase;
        else fprintf(stderr, "Ignoring out-of-range config.log_level (expected 0..2)\n");
    }

    if (config_lookup_int(cf, "config.temp_avg_floor", &intbase))
        config.temp_avg_floor = intbase;

    if (config_lookup_int(cf, "config.temp_avg_ceiling", &intbase))
        config.temp_avg_ceiling = intbase;

    if (config_lookup_bool(cf, "config.use_avgctrl", &boolbase))
        config.use_avgctrl = boolbase;
    
    blacklist = config_lookup(cf, "config.blacklist");
    if (blacklist != NULL)
    {
        if (!setting_is_sequence(blacklist)) {
            valid = 0;
            config.blacklist_cnt = 0;
        } else {
            config.blacklist_cnt = config_setting_length(blacklist);
            if (config.blacklist_cnt > MAX_EXCLUDE) {
                valid = 0;
                config.blacklist_cnt = MAX_EXCLUDE;
            }
        }

        for (n = 0; n < config.blacklist_cnt; n++)
        {
            sensor = config_setting_get_string_elem(blacklist, n);
            if (!copy_sensor_key(config.blacklist[n], sensor, config.blacklist, n)) valid = 0;
        }
    }

    fan_ctrl = config_lookup(cf, "config.fan_ctrl");
    if (fan_ctrl != NULL)
    {
        if (!setting_is_sequence(fan_ctrl)) {
            valid = 0;
            count = 0;
        } else {
            count = config_setting_length(fan_ctrl);
            if (count > MAXFANS) { valid = 0; count = MAXFANS; }
        }

        for (n = 0; n < count; n++)
        {
            config_setting_t *fanc = config_setting_get_elem(fan_ctrl, n);
            if (!fanc || config_setting_type(fanc) != CONFIG_TYPE_GROUP) {
                valid = 0;
                continue;
            }
            config.fanctrl[n].active = 1;

            if (config_setting_lookup_int(fanc, "floor", &intbase))
                config.fanctrl[n].floor = intbase;

            if (config_setting_lookup_int(fanc, "ceiling", &intbase))
                config.fanctrl[n].ceiling = intbase;

            if (config_setting_lookup_int(fanc, "min_speed", &intbase))
                config.fanctrl[n].min_speed = intbase;
            
            if (config_setting_lookup_int(fanc, "max_speed", &intbase))
                config.fanctrl[n].max_speed = intbase;

            if (config_setting_lookup_bool(fanc, "use_avg", &boolbase))
            {
                config.fanctrl[n].use_avgctrl = boolbase;

            }

            fansensors = config_setting_get_member(fanc, "fan_sensors");
            if (fansensors != NULL)
            {
                if (!setting_is_sequence(fansensors)) valid = 0;
                int sensor_count = config_setting_length(fansensors);
                if (sensor_count > MAX_TARGETS ||
                    (sensor_count == 0 && !config.fanctrl[n].use_avgctrl)) valid = 0;
                config.fanctrl[n].sensor_cnt = min(sensor_count, MAX_TARGETS);

                for (n2 = 0; n2 < config.fanctrl[n].sensor_cnt; n2++)
                {
                    sensor = config_setting_get_string_elem(fansensors, n2);
                    if (!copy_sensor_key(config.fanctrl[n].sensors[n2], sensor,
                                         config.fanctrl[n].sensors, n2)) valid = 0;
                }
            }
        }
    }

    config_destroy(cf);
    config.valid = valid != 0;
    if (!valid) fprintf(stderr, "Invalid fan sensor group in configuration\n");
    return config;
}

struct modelProfile *read_profile(struct mfdconfig inscfg, char *modelID)
{
    struct mfdconfig *defcfg;

    struct modelProfile *tmpprofile = calloc(1, sizeof(*tmpprofile));
    if (!tmpprofile) return NULL;
    tmpprofile->defaultcfg = calloc(1, sizeof(*tmpprofile->defaultcfg));
    if (!tmpprofile->defaultcfg) { free(tmpprofile); return NULL; }
    defcfg = tmpprofile->defaultcfg;

    int count, n = 0, n2, x;

    char profilepath[PATH_MAX];
    int valid_model = modelID && *modelID;
    for (const unsigned char *p = (const unsigned char *)modelID; valid_model && *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
              (*p >= '0' && *p <= '9') || *p == ',' || *p == '.' ||
              *p == '_' || *p == '-')) valid_model = 0;
    if (!valid_model ||
        snprintf(profilepath, sizeof(profilepath), "%s/%s.conf", inscfg.profileDir, modelID) >= (int)sizeof(profilepath)) {
        free(tmpprofile->defaultcfg); free(tmpprofile); return NULL;
    }
    printf("dbug: opening profile %s\n", profilepath);

    config_t cfg;
    config_setting_t *setting;
    const config_setting_t *fan_ctrl, *blacklist, *fansensors;
    
    int  intbase, boolbase;
    const char *base = NULL;
    const char *key;
    const char *sensor = NULL;
    int valid = 1;
    char sensor_desc_keys[MAX_PROFILE_SENSOR_DESCRIPTIONS][SENSKEY_MAXLEN] = {{0}};

    config_init(&cfg);

    if (!config_read_file(&cfg, profilepath))
    {
        printf("[macfand.conf:%d] Profile file error: %s\n",
            config_error_line(&cfg),
            config_error_text(&cfg)
        );

        config_destroy(&cfg);
        free(tmpprofile->defaultcfg);
        free(tmpprofile);
        return NULL;
    }

    setting = config_lookup(&cfg, "profile.sensor_desc");
    if (setting != NULL)
    {
        if (!setting_is_sequence(setting)) { valid = 0; count = 0; }
        else {
            count = config_setting_length(setting);
            if (count > MAX_PROFILE_SENSOR_DESCRIPTIONS) { valid = 0; count = MAX_PROFILE_SENSOR_DESCRIPTIONS; }
        }
        int i;

        for (i = 0; i < count; i++)
        {
            config_setting_t *sensor_desc = config_setting_get_elem(setting, i);
            if (!sensor_desc || config_setting_type(sensor_desc) != CONFIG_TYPE_GROUP) {
                valid = 0;
                continue;
            }

            if (!config_setting_lookup_string(sensor_desc, "sensor", &key) ||
                !copy_sensor_identifier(sensor_desc_keys[i], key)) valid = 0;
            else strlcpy(tmpprofile->sensordesc[i].id, sensor_desc_keys[i],
                         sizeof(tmpprofile->sensordesc[i].id));

            if (config_setting_lookup_string(sensor_desc, "value", &base))
            {
                strlcpy(tmpprofile->sensordesc[i].desc, base, 500);
            }
        }
    }
    else
    {
        printf("error: profile missing tmpprofile->sensor_desc array\n");
        config_destroy(&cfg);
        free(tmpprofile->defaultcfg);
        free(tmpprofile);
        return NULL;
    }


    setting = config_lookup(&cfg, "profile.fan_desc");
    n = 0;

    if (setting != NULL)
    {
        if (!setting_is_sequence(setting)) { valid = 0; count = 0; }
        else {
            count = config_setting_length(setting);
            if (count > MAXFANS) { valid = 0; count = MAXFANS; }
        }
        int i;

        for (i = 0; i < count; i++)
        {
            config_setting_t *fan_desc = config_setting_get_elem(setting, i);
            if (!fan_desc || config_setting_type(fan_desc) != CONFIG_TYPE_GROUP) {
                valid = 0;
                continue;
            }

            if (config_setting_lookup_int(fan_desc, "num", &intbase))
            {
                tmpprofile->fandesc[i].num = intbase;
            }

            if (config_setting_lookup_string(fan_desc, "value", &base))
            {
                strlcpy(tmpprofile->fandesc[i].desc, base, sizeof(tmpprofile->fandesc[i].desc));
            }
        }
    }
    else
    {
        printf("error: profile missing tmpprofile->fan_desc array\n");
        config_destroy(&cfg);
        free(tmpprofile->defaultcfg);
        free(tmpprofile);
        return NULL;
    }

    if (config_lookup_int(&cfg, "presets.temp_avg_floor", &intbase))
        defcfg->temp_avg_floor = intbase;

    if (config_lookup_int(&cfg, "presets.temp_avg_ceiling", &intbase))
        defcfg->temp_avg_ceiling = intbase;

    if (config_lookup_int(&cfg, "presets.emergency_temp", &intbase)) {
        if (intbase >= 50 && intbase <= 90) defcfg->emergency_temp = intbase;
        else fprintf(stderr, "Ignoring out-of-range presets.emergency_temp (expected 50..90 C)\n");
    }

    
    blacklist = config_lookup(&cfg, "presets.blacklist");
    if (blacklist != NULL)
    {
        if (!setting_is_sequence(blacklist)) {
            valid = 0;
            defcfg->blacklist_cnt = 0;
        } else {
            defcfg->blacklist_cnt = config_setting_length(blacklist);
            if (defcfg->blacklist_cnt > MAX_EXCLUDE) {
                valid = 0;
                defcfg->blacklist_cnt = MAX_EXCLUDE;
            }
        }

        for (n = 0; n < defcfg->blacklist_cnt; n++)
        {
            sensor = config_setting_get_string_elem(blacklist, n);
            if (!copy_sensor_key(defcfg->blacklist[n], sensor, defcfg->blacklist, n)) valid = 0;
        }
    }

    struct fan_ctrl fcp[MAXFANS] = {0};




    fan_ctrl = config_lookup(&cfg, "presets.fan_ctrl");
    if (fan_ctrl != NULL)
    {
        if (!setting_is_sequence(fan_ctrl)) { valid = 0; count = 0; }
        else {
            count = config_setting_length(fan_ctrl);
            if (count > MAXFANS) { valid = 0; count = MAXFANS; }
        }

        for (n = 0; n < count; n++)
        {
            config_setting_t *fanc = config_setting_get_elem(fan_ctrl, n);
            if (!fanc || config_setting_type(fanc) != CONFIG_TYPE_GROUP) {
                valid = 0;
                continue;
            }
            fcp[n].active = 1;

            if (config_setting_lookup_int(fanc, "floor", &intbase))
                fcp[n].floor = intbase;

            if (config_setting_lookup_int(fanc, "ceiling", &intbase))
                fcp[n].ceiling = intbase;

            if (config_setting_lookup_int(fanc, "min_speed", &intbase))
                fcp[n].min_speed = intbase;

            if (config_setting_lookup_int(fanc, "max_speed", &intbase))
                fcp[n].max_speed = intbase;

            if (config_setting_lookup_bool(fanc, "use_avg", &boolbase))
                fcp[n].use_avgctrl = boolbase;

            fansensors = config_setting_get_member(fanc, "fan_sensors");
            if (fansensors != NULL)
            {
                if (!setting_is_sequence(fansensors)) valid = 0;
                int sensor_count = config_setting_length(fansensors);
                if (sensor_count > MAX_TARGETS ||
                    (sensor_count == 0 && !fcp[n].use_avgctrl)) valid = 0;
                fcp[n].sensor_cnt = min(sensor_count, MAX_TARGETS);

                for (n2 = 0; n2 < fcp[n].sensor_cnt; n2++)
                {
                    sensor = config_setting_get_string_elem(fansensors, n2);
                    if (!copy_sensor_key(fcp[n].sensors[n2], sensor,
                                         fcp[n].sensors, n2)) valid = 0;
                }
            }
            if (fcp[n].active && fcp[n].sensor_cnt == 0 && !fcp[n].use_avgctrl)
                valid = 0;
        }

        for (x = 0; x < MAXFANS; x++)
        {
            tmpprofile->fanctrl[x] = fcp[x];
        }
    }

    config_destroy(&cfg);
    if (!valid) {
        fprintf(stderr, "Invalid fan sensor group in profile %s\n", modelID);
        free(tmpprofile->defaultcfg);
        free(tmpprofile);
        return NULL;
    }
    tmpprofile->defaultcfg = defcfg;
    inscfg.profile = tmpprofile;

    return inscfg.profile;
}
