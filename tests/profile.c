#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "config.h"

void test_fail_calloc_on(unsigned nth_call);
void test_fail_calloc_off(void);

int main(int argc, char **argv)
{
    assert(argc == 3);
    struct mfdconfig cfg = {0};
    cfg.modelID = calloc(32, 1);
    assert(cfg.modelID);
    snprintf(cfg.profileDir, sizeof(cfg.profileDir), "%s", argv[1]);
    if (!strcmp(argv[2], "pathlong")) {
        char *name = malloc(PATH_MAX + 32);
        assert(name);
        memset(name, 'x', PATH_MAX + 31); name[PATH_MAX + 31] = 0;
        assert(!read_profile(cfg, name));
        free(name); free(cfg.modelID); return 0;
    }
    if (!strcmp(argv[2], "traversal")) {
        assert(!read_profile(cfg, "../macfand"));
        free(cfg.modelID); return 0;
    }
    if (!strcmp(argv[2], "config")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(parsed.valid);
        assert(parsed.pollingInterval == 5);
        assert(parsed.rampdown_deadband == 100);
        assert(parsed.rampdown_step == 250);
        assert(parsed.rampup_step == 100);
        assert(parsed.temp_hysteresis == 1);
        assert(parsed.history_samples == 12);
        assert(parsed.log_level == 2);
        assert(parsed.fanctrl[0].sensor_cnt == 2);
        assert(!strcmp(parsed.fanctrl[0].sensors[0], "TCXC"));
        free(cfg.modelID); return 0;
    }
    if (!strcmp(argv[2], "configfourfan")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(parsed.valid && !strcmp(parsed.modelID, "MacPro7,1"));
        for (int i = 0; i < 4; i++) {
            assert(parsed.fanctrl[i].active && parsed.fanctrl[i].sensor_cnt == 2);
            assert(!strcmp(parsed.fanctrl[i].sensors[0], "TI0d"));
            assert(!strcmp(parsed.fanctrl[i].sensors[1], "TI1d"));
        }
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "macpro71-custom")) {
        struct modelProfile *custom = read_profile(cfg, "macpro7,1");
        assert(custom && custom->defaultcfg);
        assert(!strcmp(custom->sensordesc[0].id, "TI0d"));
        assert(!strcmp(custom->sensordesc[1].id, "TI1d"));
        for (int i = 0; i < 4; i++) {
            assert(custom->fandesc[i].num == i + 1);
            assert(custom->fanctrl[i].active && custom->fanctrl[i].sensor_cnt == 2);
            assert(!strcmp(custom->fanctrl[i].sensors[0], "TI0d"));
            assert(!strcmp(custom->fanctrl[i].sensors[1], "TI1d"));
        }
        free(custom->defaultcfg); free(custom); free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "configemptyavg")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(parsed.valid && parsed.fanctrl[0].sensor_cnt == 0);
        assert(parsed.fanctrl[0].use_avgctrl);
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "configbad")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(!parsed.valid);
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "configmodelbad")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(!parsed.valid);
        assert(!strcmp(parsed.modelID, "")); /* never select a truncated profile name */
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "configpathbad")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(!parsed.valid); /* never use a truncated profile directory */
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "configcountbad")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(!parsed.valid); /* never silently discard configured fans */
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "configbadgroup")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(!parsed.valid);
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "confighyst")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(parsed.valid);
        assert(parsed.temp_hysteresis == 0);
        assert(parsed.history_samples == MAX_HISTORY_SAMPLES);
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "historybad")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(parsed.valid);
        assert(parsed.history_samples == MAX_HISTORY_SAMPLES);
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "historyzero")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(parsed.valid);
        assert(parsed.history_samples == 0);
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "rampupbad")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(parsed.valid && parsed.rampup_step == 0);
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "emergencyconfig") || !strcmp(argv[2], "emergencyconfigbad")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(parsed.valid);
        assert(parsed.emergency_temp == (!strcmp(argv[2], "emergencyconfig") ? 80 : 0));
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "configdefaults")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(parsed.valid);
        assert(parsed.pollingInterval == 5 && parsed.rampup_step == 0);
        assert(parsed.history_samples == MAX_HISTORY_SAMPLES);
        assert(parsed.log_level == 1);
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "loglevelbad")) {
        cfg.log_level = 1;
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(parsed.valid && parsed.log_level == 1);
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "intervalbad")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(parsed.valid && parsed.pollingInterval == 5);
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "intervalmax")) {
        struct mfdconfig parsed = read_cfg(cfg, argv[1]);
        assert(parsed.valid && parsed.pollingInterval == MAX_POLLING_INTERVAL_SECONDS);
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "alloc-profile")) {
        test_fail_calloc_on(1);
        assert(!read_profile(cfg, "macpro5,1"));
        test_fail_calloc_off();
        struct modelProfile *recovered = read_profile(cfg, "macpro5,1");
        assert(recovered && recovered->defaultcfg);
        free(recovered->defaultcfg); free(recovered); free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "alloc-default")) {
        test_fail_calloc_on(2);
        assert(!read_profile(cfg, "macpro5,1"));
        test_fail_calloc_off();
        struct modelProfile *recovered = read_profile(cfg, "macpro5,1");
        assert(recovered && recovered->defaultcfg);
        free(recovered->defaultcfg); free(recovered); free(cfg.modelID);
        return 0;
    }
    int bad_group = !strncmp(argv[2], "badgroup-", 9);
    int bad_profile = !strncmp(argv[2], "profilebad-", 11);
    struct modelProfile *p = read_profile(cfg, bad_group ? argv[2] + 9 :
                                          bad_profile ? argv[2] + 11 : argv[2]);
    if (!strcmp(argv[2], "emergencyprofile") || !strcmp(argv[2], "emergencybadprofile")) {
        assert(p && p->defaultcfg);
        assert(p->defaultcfg->emergency_temp ==
               (!strcmp(argv[2], "emergencyprofile") ? 82 : 0));
        free(p->defaultcfg); free(p); free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "limits")) {
        assert(p && p->defaultcfg);
        assert(p->fanctrl[MAXFANS-1].active);
        assert(p->fandesc[MAXFANS-1].num == MAXFANS);
        assert(strlen(p->sensordesc[0].id) == SENSKEY_MAXLEN-1);
        assert(strlen(p->sensordesc[0].desc) == 499);
        free(p->defaultcfg); free(p); free(cfg.modelID); return 0;
    }
    if (!strcmp(argv[2], "duplicatedesc")) {
        assert(p && p->defaultcfg);
        assert(!strcmp(p->sensordesc[0].id, "TCXC"));
        assert(!strcmp(p->sensordesc[1].id, "TCXC"));
        free(p->defaultcfg); free(p); free(cfg.modelID); return 0;
    }
    if (bad_profile) {
        assert(!p);
        free(cfg.modelID);
        return 0;
    }
    if (bad_group) {
        assert(!p);
        free(cfg.modelID);
        return 0;
    }
    if (!strcmp(argv[2], "missing") || !strcmp(argv[2], "malformed") ||
        !strcmp(argv[2], "empty") || !strcmp(argv[2], "unsupported")) {
        assert(!p);
        free(cfg.modelID); return 0;
    }
    assert(p && p->defaultcfg);
    if (!strcmp(argv[2], "macpro5,1")) {
        assert(p->fandesc[0].desc[0]);
        assert(p->fanctrl[0].active);
    }
    if (!strcmp(argv[2], "imac18,3")) {
        size_t descriptions = 0;
        while (descriptions < MAX_PROFILE_SENSOR_DESCRIPTIONS && p->sensordesc[descriptions].id[0])
            descriptions++;
        assert(descriptions == 53); /* Regression: issue #4 exceeded the old 50-entry limit. */
        assert(!strcmp(p->sensordesc[0].id, "PGTR"));
        assert(!strcmp(p->sensordesc[52].id, "PSTR"));
    }
    free(p->defaultcfg); free(p); free(cfg.modelID);
    return 0;
}
