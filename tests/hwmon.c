#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include "applesmc.h"
#include "control.h"

static int inject_short_write;
static int inject_eintr_write;
static int inject_eintr_read;
static int inject_short_read;
static int inject_read_error;
static int inject_clock_error;
ssize_t __real_write(int fd, const void *buffer, size_t length);
ssize_t __real_read(int fd, void *buffer, size_t length);
int __real_clock_gettime(clockid_t clock_id, struct timespec *time);
int __wrap_clock_gettime(clockid_t clock_id, struct timespec *time)
{
    if (inject_clock_error && clock_id == CLOCK_MONOTONIC) {
        inject_clock_error = 0;
        errno = EIO;
        return -1;
    }
    return __real_clock_gettime(clock_id, time);
}
ssize_t __wrap_read(int fd, void *buffer, size_t length)
{
    if (inject_eintr_read) {
        inject_eintr_read = 0;
        errno = EINTR;
        return -1;
    }
    if (inject_read_error) {
        inject_read_error = 0;
        errno = EIO;
        return -1;
    }
    if (inject_short_read && length > 1) {
        inject_short_read = 0;
        return __real_read(fd, buffer, 1);
    }
    return __real_read(fd, buffer, length);
}
ssize_t __wrap_write(int fd, const void *buffer, size_t length)
{
    if (inject_eintr_write && length > 2) {
        inject_eintr_write = 0;
        errno = EINTR;
        return -1;
    }
    if (inject_short_write && length > 2) {
        inject_short_write = 0;
        return (ssize_t)length - 1;
    }
    return __real_write(fd, buffer, length);
}

static void put(const char *dir, const char *name, const char *value)
{
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "w");
    assert(f);
    assert(fputs(value, f) >= 0);
    assert(fclose(f) == 0);
}

static void put_bytes(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    assert(f);
    assert(fwrite(data, 1, size, f) == size);
    assert(fclose(f) == 0);
}

static int get(const char *path)
{
    FILE *f = fopen(path, "r");
    int n = -1;
    assert(f);
    assert(fscanf(f, "%d", &n) == 1);
    fclose(f);
    return n;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    int modern = strcmp(argv[2], "legacy") != 0;
    int expected_auto_mode = modern ? 2 : 0;
    struct applesmc smc = {0};
    struct modelProfile profile = {0};
    struct mfdconfig defaults = {0}, cfg = {0};
    cfg.history_samples = MAX_HISTORY_SAMPLES;
    profile.defaultcfg = &defaults;
    cfg.profile = &profile;
    profile.fanctrl[0].floor = 50;
    profile.fanctrl[0].ceiling = 80;
    profile.fanctrl[0].min_speed = 2000;
    profile.fanctrl[0].max_speed = 6000;
    profile.fanctrl[0].sensor_cnt = 2;
    strcpy(profile.fanctrl[0].sensors[0], "TCXC");
    strcpy(profile.fanctrl[0].sensors[1], "TG0D");
    if (!strcmp(argv[2], "modern5")) {
        assert(find_applesmc(&smc) < 0); /* applesmc rejects modes beyond 1/2 */
        assert(smc.fan_cnt == 0 && smc.fans == NULL);
        puts("PASS (reject nonstandard applesmc automatic mode)");
        return 0;
    }
    assert(find_applesmc(&smc) == 0);
    assert(smc.fan_cnt == 1);
    assert(smc.fans[0].auto_mode == expected_auto_mode);
    assert(scan_sensors(&smc, cfg) == 0);
    assert(smc.sensor_cnt == 3); /* includes a sparse sensor index */
    read_sensors(&smc, cfg);
    assert(smc.observation_time_valid && smc.observation_usec > 0);
    assert(smc.active_sensors == 2); /* ignore invalid negative sentinel */
    static const char nul_sensor[] = {'6','5','0','0','0','\0','j','u','n','k','\n'};
    put_bytes(smc.sensors[0].fname, nul_sensor, sizeof(nul_sensor));
    read_sensors(&smc, cfg);
    assert(!smc.sensors[0].valid); /* embedded NUL cannot hide trailing sysfs data */
    calc_fan(&smc, cfg);
    assert(smc.emergency && smc.fans[0].speed == smc.fans[0].max_rpm);
    put(argv[1], "temp1_input", "65000\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(!smc.emergency);
    assert(smc.fans[0].actual_valid && smc.fans[0].actual_rpm == 2000);
    uint64_t last_good_rpm_sample = smc.fans[0].actual_last_valid_usec;
    assert(last_good_rpm_sample > 0);
    uint64_t last_good_sensor_sample = smc.sensors[0].last_valid_usec;
    inject_clock_error = 1;
    read_sensors(&smc, cfg);
    assert(!inject_clock_error && smc.sensors[0].valid && smc.fans[0].actual_valid);
    assert(!smc.observation_time_valid);
    assert(smc.sensors[0].last_valid_usec == last_good_sensor_sample);
    assert(smc.fans[0].actual_last_valid_usec == last_good_rpm_sample);
    /* A failed monotonic clock read must not erase the last timestamped sample. */
    put(argv[1], "fan1_input", "7000\n");
    read_sensors(&smc, cfg);
    assert(!smc.fans[0].actual_valid && smc.fans[0].actual_rpm == 7000);
    assert(smc.fans[0].actual_last_valid_usec == last_good_rpm_sample);
    put(argv[1], "fan1_input", "not-a-number\n");
    read_sensors(&smc, cfg);
    assert(smc.observation_time_valid);
    assert(!smc.fans[0].actual_valid);
    assert(smc.fans[0].actual_last_valid_usec == last_good_rpm_sample);
    put(argv[1], "fan1_input", "2000\n");
    read_sensors(&smc, cfg);
    last_good_rpm_sample = smc.fans[0].actual_last_valid_usec;
    char fan_input[PATH_MAX];
    snprintf(fan_input, sizeof(fan_input), "%s/fan1_input", argv[1]);
    assert(unlink(fan_input) == 0);
    read_sensors(&smc, cfg);
    assert(!smc.fans[0].actual_valid);
    assert(smc.fans[0].actual_last_valid_usec == last_good_rpm_sample);
    put(argv[1], "fan1_input", "2000\n");
    read_sensors(&smc, cfg);
    put(argv[1], "temp5_label", "TCXC\n");
    put(argv[1], "temp5_input", "70000\n");
    assert(scan_sensors(&smc, cfg) == 0);
    read_sensors(&smc, cfg);
    assert(smc.sensor_cnt == 4 && fabsf(smc.fans[0].sensor_avg - 70) < .01f);
    put(argv[1], "temp5_input", "-127000\n");
    read_sensors(&smc, cfg);
    assert(!smc.fans[0].sensor_key_valid[0] && isnan(smc.fans[0].sensor_avg));
    calc_fan(&smc, cfg);
    assert(smc.emergency && smc.fans[0].speed == smc.fans[0].max_rpm);
    put(argv[1], "temp5_input", "70000\n");
    char duplicate_label[PATH_MAX], duplicate_input[PATH_MAX];
    snprintf(duplicate_label, sizeof(duplicate_label), "%s/temp5_label", argv[1]);
    snprintf(duplicate_input, sizeof(duplicate_input), "%s/temp5_input", argv[1]);
    assert(unlink(duplicate_label) == 0 && unlink(duplicate_input) == 0);
    assert(scan_sensors(&smc, cfg) == 0);
    read_sensors(&smc, cfg);
    assert(smc.sensor_cnt == 3 && fabsf(smc.fans[0].sensor_avg - 65) < .01f);
    struct sensor *cpu_sensor = NULL;
    for (int i = 0; i < smc.sensor_cnt; i++)
        if (!strcmp(smc.sensors[i].key, "TCXC")) cpu_sensor = &smc.sensors[i];
    assert(cpu_sensor && cpu_sensor->valid && cpu_sensor->value == 65.0f);
    uint64_t last_good_cpu_sample = cpu_sensor->last_valid_usec;
    put(argv[1], "temp1_input", "120001\n");
    read_sensors(&smc, cfg);
    assert(!cpu_sensor->valid && isnan(cpu_sensor->value));
    assert(cpu_sensor->last_valid_usec == last_good_cpu_sample);
    assert(isnan(smc.fans[0].sensor_avg)); /* implausible required observation fails hot */
    calc_fan(&smc, cfg);
    assert(smc.emergency && smc.fans[0].speed == smc.fans[0].max_rpm);
    put(argv[1], "temp1_input", "65000\n");
    read_sensors(&smc, cfg);
    assert(cpu_sensor->valid && fabsf(cpu_sensor->value - 65.0f) < .01f);
    calc_fan(&smc, cfg);
    assert(!smc.emergency);
    struct sensor *gpu_sensor = NULL;
    for (int i = 0; i < smc.sensor_cnt; i++)
        if (!strcmp(smc.sensors[i].key, "TG0D")) gpu_sensor = &smc.sensors[i];
    assert(gpu_sensor && gpu_sensor->valid && gpu_sensor->last_valid_usec > 0);
    uint64_t last_good_gpu_sample = gpu_sensor->last_valid_usec;
    assert(fabsf(smc.fans[0].sensor_avg - 65) < .01);

    /* Independent fans use their configured sensor groups and curve targets. */
    profile.fanctrl[0].sensor_cnt = 1;
    strcpy(profile.fanctrl[0].sensors[0], "TCXC");
    profile.fanctrl[1].sensor_cnt = 1;
    strcpy(profile.fanctrl[1].sensors[0], "TG0D");
    profile.fanctrl[1].floor = 50;
    profile.fanctrl[1].ceiling = 80;
    profile.fanctrl[1].min_speed = 1000;
    profile.fanctrl[1].max_speed = 5000;
    smc.fans[1] = (struct fan){.id=2, .min_rpm=1000, .max_rpm=5000};
    smc.fan_cnt = 2;
    read_sensors(&smc, cfg);
    assert(fabsf(smc.fans[0].sensor_avg - 65) < .01);
    assert(fabsf(smc.fans[1].sensor_avg - 55) < .01);
    assert(smc.fans[0].sensor_key_count == 1 && smc.fans[0].sensor_key_valid[0]);
    assert(!strcmp(smc.fans[0].sensor_keys[0], "TCXC"));
    assert(smc.fans[1].sensor_key_count == 1 && smc.fans[1].sensor_key_valid[0]);
    assert(!strcmp(smc.fans[1].sensor_keys[0], "TG0D"));
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 4000);
    assert(smc.fans[1].speed == 1667);
    /* A stale/unavailable observation is isolated to the fan group that uses
     * it; its prior timestamp is retained and that fan alone takes max cooling. */
    uint64_t independent_gpu_sample = gpu_sensor->last_valid_usec;
    put(argv[1], "temp3_input", "-127000\n");
    read_sensors(&smc, cfg);
    assert(gpu_sensor && !gpu_sensor->valid && gpu_sensor->last_valid_usec == independent_gpu_sample);
    assert(smc.fans[0].sensor_key_valid[0] && fabsf(smc.fans[0].sensor_avg - 65) < .01f);
    assert(!smc.fans[1].sensor_key_valid[0] && isnan(smc.fans[1].sensor_avg));
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 4000 && smc.fans[1].speed == 5000 && smc.emergency);
    put(argv[1], "temp3_input", "55000\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 4000 && smc.fans[1].speed == 1667 && !smc.emergency);
    smc.fan_cnt = 1;
    profile.fanctrl[0].sensor_cnt = 2;
    strcpy(profile.fanctrl[0].sensors[0], "TCXC");
    strcpy(profile.fanctrl[0].sensors[1], "TG0D");

    /* A per-fan all-sensor average override has no explicit key mappings;
     * diagnostics must not fall back to the profile's unrelated key list. */
    defaults.temp_avg_floor = 50;
    defaults.temp_avg_ceiling = 80;
    cfg.fanctrl[0].active = 1;
    cfg.fanctrl[0].use_avgctrl = 1;
    read_sensors(&smc, cfg);
    assert(smc.fans[0].sensor_key_count == 0 && isnan(smc.fans[0].sensor_avg));
    calc_fan(&smc, cfg);
    assert(!smc.emergency && smc.fans[0].speed == 3333); /* average 60 C, 50..80 C curve */
    memset(&cfg.fanctrl[0], 0, sizeof(cfg.fanctrl[0]));
    read_sensors(&smc, cfg);
    assert(smc.fans[0].sensor_key_count == 2);

    /* Curve-only overrides inherit the profile's sensor mapping. */
    cfg.fanctrl[0].active = 1;
    cfg.fanctrl[0].floor = 55;
    cfg.fanctrl[0].ceiling = 80;
    read_sensors(&smc, cfg);
    assert(smc.fans[0].sensor_key_count == 2);
    assert(!strcmp(smc.fans[0].sensor_keys[0], "TCXC"));
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 3600);
    memset(&cfg.fanctrl[0], 0, sizeof(cfg.fanctrl[0]));
    read_sensors(&smc, cfg);

    /* Curve-only overrides also inherit an all-sensor-average profile. */
    profile.fanctrl[0].use_avgctrl = 1;
    cfg.fanctrl[0].active = 1;
    cfg.fanctrl[0].min_speed = 2000;
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(!smc.emergency && smc.fans[0].speed == 3333);
    memset(&cfg.fanctrl[0], 0, sizeof(cfg.fanctrl[0]));
    profile.fanctrl[0].use_avgctrl = 0;
    read_sensors(&smc, cfg);

    /* Bound interpolation even when a synthetic driver reports INT_MAX. */
    int original_max_rpm = smc.fans[0].max_rpm;
    int original_profile_max = profile.fanctrl[0].max_speed;
    smc.fans[0].max_rpm = INT_MAX;
    profile.fanctrl[0].max_speed = 0;
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed > 1000000000 && smc.fans[0].speed <= INT_MAX);
    smc.fans[0].max_rpm = original_max_rpm;
    profile.fanctrl[0].max_speed = original_profile_max;

    inject_eintr_read = 1;
    read_sensors(&smc, cfg);
    assert(!inject_eintr_read && smc.active_sensors == 2); /* EINTR retries the sample read */
    inject_short_read = 1;
    read_sensors(&smc, cfg);
    assert(!inject_short_read && smc.active_sensors == 2); /* short chunks are accumulated */
    inject_read_error = 1;
    read_sensors(&smc, cfg);
    assert(!inject_read_error && smc.active_sensors == 1);
    calc_fan(&smc, cfg);
    assert(smc.emergency && smc.fans[0].speed == smc.fans[0].max_rpm); /* EIO fails hot */
    read_sensors(&smc, cfg); /* sensor recovers on the next pass */
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 4000);
    assert(!smc.emergency);
    smc.profile = MACFAND_PROFILE_QUIET;
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed < 4000 && smc.fans[0].speed >= smc.fans[0].min_rpm);
    assert(!smc.emergency);
    smc.profile = MACFAND_PROFILE_BALANCED;
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 4000);
    smc.profile = MACFAND_PROFILE_PERFORMANCE;
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed > 4000 && smc.fans[0].speed <= smc.fans[0].max_rpm);
    smc.profile = MACFAND_PROFILE_MAXIMUM_COOLING;
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == smc.fans[0].max_rpm && !smc.emergency);
    smc.profile = MACFAND_PROFILE_CONFIGURED;
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 4000);
    cfg.temp_hysteresis = 1;
    put(argv[1], "temp1_input", "65500\n");
    put(argv[1], "temp3_input", "65500\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 4000); /* sub-degree noise stays within the deadband */
    put(argv[1], "temp1_input", "67000\n");
    put(argv[1], "temp3_input", "67000\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed > 4000); /* changes beyond the deadband update the curve */
    assert(set_fan(&smc, cfg) == 0);
    assert(!smc.control_fault);
    assert(smc.control_fault_reason == MACFAND_FAULT_NONE && smc.control_fault_fan_id == 0);
    assert(get(smc.fans[0].manual_path) == 1);
    assert(get(smc.fans[0].out_path) == smc.fans[0].speed);
    char auto_mode_text[16];
    snprintf(auto_mode_text, sizeof(auto_mode_text), "%d\n", expected_auto_mode);
    if (modern) {
        int target_before_nonautomatic_mode = get(smc.fans[0].out_path);
        for (int nonautomatic_mode = 0; nonautomatic_mode <= 1; nonautomatic_mode++) {
            char mode_text[16];
            assert(restore_fans(&smc) == 0);
            snprintf(mode_text, sizeof(mode_text), "%d\n", nonautomatic_mode);
            put(argv[1], "pwm1_enable", mode_text);
            assert(set_fan(&smc, cfg) < 0);
            assert(smc.control_fault_reason == MACFAND_FAULT_MODE_UNEXPECTED);
            assert(!smc.fans[0].manual_owned);
            assert(get(smc.fans[0].out_path) == target_before_nonautomatic_mode);
            put(argv[1], "pwm1_enable", auto_mode_text);
            assert(set_fan(&smc, cfg) == 0);
        }
    }
    put(argv[1], modern ? "pwm1_enable" : "fan1_manual", auto_mode_text);
    assert(set_fan(&smc, cfg) < 0); /* external ownership change is not overwritten */
    assert(smc.control_fault);
    assert(smc.control_fault_reason == MACFAND_FAULT_MODE_UNEXPECTED && smc.control_fault_fan_id == 1);
    assert(!smc.fans[0].manual_owned);
    assert(get(smc.fans[0].out_path) == smc.fans[0].speed);
    profile.defaultcfg->emergency_temp = 85;
    cfg.emergency_temp = 100; /* explicit user value takes precedence */
    put(argv[1], "temp3_input", "90000\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(!smc.emergency); /* user threshold suppresses the legacy/profile threshold */
    cfg.emergency_temp = 0;
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 6000);
    assert(smc.emergency);
    smc.profile = MACFAND_PROFILE_APPLE_AUTOMATIC;
    int target_before_automatic_emergency = get(smc.fans[0].out_path);
    calc_fan(&smc, cfg);
    assert(smc.emergency && smc.fans[0].speed == 6000);
    assert(!smc.fans[0].manual_owned && get(smc.fans[0].manual_path) == expected_auto_mode);
    assert(get(smc.fans[0].out_path) == target_before_automatic_emergency);
    smc.profile = MACFAND_PROFILE_CONFIGURED;
    cfg.temp_hysteresis = 3;
    put(argv[1], "temp1_input", "84000\n");
    put(argv[1], "temp3_input", "84000\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(smc.emergency && smc.fans[0].speed == 6000); /* emergency latch resists threshold chatter */
    put(argv[1], "temp1_input", "81000\n");
    put(argv[1], "temp3_input", "81000\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(!smc.emergency); /* valid observations below the hysteresis release clear the latch */
    put(argv[1], "temp3_input", "-127000\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(smc.emergency && smc.fans[0].speed == 6000); /* invalid mapped input cannot clear the latch */
    put(argv[1], "temp3_input", "81000\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(!smc.emergency); /* a fresh safe sample releases after recovery */
    cfg.temp_hysteresis = 1;
    put(argv[1], "temp1_input", "90000\n");
    put(argv[1], "temp3_input", "90000\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    for (enum macfand_profile policy = MACFAND_PROFILE_QUIET;
         policy <= MACFAND_PROFILE_MAXIMUM_COOLING; policy++) {
        smc.profile = policy;
        calc_fan(&smc, cfg);
        assert(smc.fans[0].speed == smc.fans[0].max_rpm);
        assert(smc.emergency); /* critical cooling overrides every named profile */
    }
    smc.profile = MACFAND_PROFILE_CONFIGURED;
    last_good_gpu_sample = gpu_sensor->last_valid_usec;
    put(argv[1], "temp3_input", "-127000\n");
    read_sensors(&smc, cfg);
    assert(!gpu_sensor->valid && gpu_sensor->last_valid_usec == last_good_gpu_sample);
    assert(!smc.fans[0].sensor_key_valid[1]); /* group diagnostics share the latest sensor cache */
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 6000); /* missing required GPU sensor */
    assert(smc.emergency);
    for (enum macfand_profile policy = MACFAND_PROFILE_QUIET;
         policy <= MACFAND_PROFILE_MAXIMUM_COOLING; policy++) {
        smc.profile = policy;
        calc_fan(&smc, cfg);
        assert(smc.fans[0].speed == smc.fans[0].max_rpm);
        assert(smc.emergency); /* unavailable observations override every profile */
    }
    smc.profile = MACFAND_PROFILE_CONFIGURED;
    put(argv[1], "temp3_input", "not-a-number\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 6000); /* malformed observation fails hot */
    put(argv[1], "temp3_input", "55000\n");
    assert(unlink(smc.sensors[1].fname) == 0); /* sensor disappears after discovery */
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 6000);
    put(argv[1], "temp3_input", "45000\n");
    put(argv[1], "temp1_input", "40000\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 2000); /* no inverted below-floor curve */
    profile.fanctrl[0].floor = 90;
    profile.fanctrl[0].ceiling = 70;
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 6000); /* invalid threshold fails hot */
    profile.fanctrl[0].floor = 50;
    profile.fanctrl[0].ceiling = 80;
    profile.fanctrl[0].min_speed = 7000;
    profile.fanctrl[0].max_speed = 3000;
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 6000); /* contradictory RPM request fails hot */
    profile.fanctrl[0].min_speed = 1000;
    profile.fanctrl[0].max_speed = 9000;
    cfg.rampdown_deadband = 100;
    cfg.rampdown_step = 250;
    smc.fans[0].last_target = 4000;
    smc.fans[0].target_valid = true;
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 3750); /* controlled rampdown */
    smc.fans[0].last_target = 2050;
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 2050); /* deadband suppresses hunting */
    put(argv[1], "temp1_input", "60000\n");
    put(argv[1], "temp3_input", "60000\n");
    cfg.rampup_step = 250;
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 2300); /* ordinary rampup is limited per cycle */
    put(argv[1], "temp1_input", "90000\n");
    put(argv[1], "temp3_input", "90000\n");
    read_sensors(&smc, cfg);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 6000); /* critical override respects hardware max */
    put(argv[1], "temp1_input", "40000\n");
    put(argv[1], "temp3_input", "45000\n");
    assert(restore_fans(&smc) == 0);
    assert(smc.control_fault); /* restoration succeeds but retains diagnostic fault state */
    assert(get(smc.fans[0].manual_path) == expected_auto_mode);
    assert(!smc.fans[0].manual_owned);
    int target_before_mode_loss = get(smc.fans[0].out_path);
    char nul_mode[4] = {modern ? (char)('0' + expected_auto_mode) : '0', '\0', 'x', '\n'};
    put_bytes(smc.fans[0].manual_path, nul_mode, sizeof(nul_mode));
    assert(set_fan(&smc, cfg) < 0); /* embedded NUL cannot hide malformed mode data */
    assert(smc.control_fault_reason == MACFAND_FAULT_MODE_READ);
    assert(get(smc.fans[0].out_path) == target_before_mode_loss);
    put(argv[1], modern ? "pwm1_enable" : "fan1_manual", auto_mode_text);
    assert(unlink(smc.fans[0].manual_path) == 0);
    assert(set_fan(&smc, cfg) < 0); /* mode attribute disappears after discovery */
    assert(smc.control_fault_reason == MACFAND_FAULT_MODE_READ && smc.control_fault_fan_id == 1);
    put(argv[1], modern ? "pwm1_enable" : "fan1_manual", auto_mode_text);
    assert(get(smc.fans[0].out_path) == target_before_mode_loss); /* no target write without mode control */
    inject_eintr_write = 1;
    assert(set_fan(&smc, cfg) == 0); /* interrupted target write retries successfully */
    assert(!inject_eintr_write);
    assert(smc.fans[0].manual_owned);
    assert(get(smc.fans[0].out_path) == smc.fans[0].speed);
    assert(restore_fans(&smc) == 0);
    assert(get(smc.fans[0].manual_path) == expected_auto_mode);
    /* Control target disappears after discovery but before the first write. */
    assert(unlink(smc.fans[0].out_path) == 0);
    assert(set_fan(&smc, cfg) < 0);
    assert(smc.control_fault_reason == MACFAND_FAULT_TARGET_WRITE && smc.control_fault_fan_id == 1);
    assert(get(smc.fans[0].manual_path) == expected_auto_mode);
    put(argv[1], modern ? "fan1_target" : "fan1_output", "2000\n");
    inject_short_write = 1; /* manual mode write is two bytes; RPM write is longer */
    assert(set_fan(&smc, cfg) < 0);
    assert(!inject_short_write);
    assert(get(smc.fans[0].manual_path) == expected_auto_mode);
    /* Force target open failure after manual ownership; verify auto restoration. */
    assert(unlink(smc.fans[0].out_path) == 0);
    assert(mkdir(smc.fans[0].out_path, 0700) == 0);
    assert(set_fan(&smc, cfg) < 0);
    assert(get(smc.fans[0].manual_path) == expected_auto_mode);
    assert(rmdir(smc.fans[0].out_path) == 0);

    /* /dev/full accepts open but fails writes, exercising a post-acquisition I/O error. */
    if (access("/dev/full", W_OK) == 0) {
        put(argv[1], modern ? "fan1_target" : "fan1_output", "2000\n");
        assert(unlink(smc.fans[0].out_path) == 0);
        assert(symlink("/dev/full", smc.fans[0].out_path) == 0);
        assert(set_fan(&smc, cfg) < 0);
        assert(get(smc.fans[0].manual_path) == expected_auto_mode);
        assert(unlink(smc.fans[0].out_path) == 0);
        put(argv[1], modern ? "fan1_target" : "fan1_output", "2000\n");
    }

    /* If acquisition of a later fan fails, earlier fans are restored. */
    char fan2_mode[PATH_MAX], fan2_target[PATH_MAX];
    put(argv[1], modern ? "fan1_target" : "fan1_output", "2000\n");
    snprintf(fan2_mode, sizeof(fan2_mode), "%s/fan2_manual", argv[1]);
    snprintf(fan2_target, sizeof(fan2_target), "%s/fan2_output", argv[1]);
    if (modern) {
        snprintf(fan2_mode, sizeof(fan2_mode), "%s/pwm2_enable", argv[1]);
        snprintf(fan2_target, sizeof(fan2_target), "%s/fan2_target", argv[1]);
    }
    put(argv[1], modern ? "pwm2_enable" : "fan2_manual", auto_mode_text);
    put(argv[1], modern ? "fan2_target" : "fan2_output", "2000\n");
    smc.fans[1] = (struct fan){.id=2, .speed=3000, .min_rpm=1000, .max_rpm=6000,
                               .auto_mode=expected_auto_mode};
    strlcpy(smc.fans[1].manual_path, fan2_mode, sizeof(smc.fans[1].manual_path));
    strlcpy(smc.fans[1].out_path, fan2_target, sizeof(smc.fans[1].out_path));
    smc.fan_cnt = 2;
    assert(unlink(fan2_mode) == 0);
    assert(mkdir(fan2_mode, 0700) == 0); /* acquisition and restore both fail */
    assert(set_fan(&smc, cfg) < 0);
    assert(!smc.fans[0].manual_owned);
    assert(get(smc.fans[0].manual_path) == expected_auto_mode);
    assert(!smc.fans[1].manual_owned); /* failed acquisition never claims ownership */
    assert(restore_fans(&smc) == 0);
    smc.fans[1].manual_owned = true;
    assert(restore_fans(&smc) < 0); /* report and preserve failed restoration */
    assert(smc.control_fault_reason == MACFAND_FAULT_RESTORE_WRITE && smc.control_fault_fan_id == 2);
    assert(rmdir(fan2_mode) == 0);
    assert(unlink(fan2_target) == 0);
    cfg.history_samples = 3;
    for (int i = 0; i < 5; i++) calc_fan(&smc, cfg);
    assert(smc.history_count == 3 && smc.history_next < 3);
    cfg.history_samples = 0;
    calc_fan(&smc, cfg);
    assert(smc.history_capacity == 0 && smc.history_count == 0 && smc.history_next == 0);
    cfg.history_samples = MAX_HISTORY_SAMPLES;
    for (int i = 0; i < THERMAL_HISTORY_CAPACITY + 5; i++) calc_fan(&smc, cfg);
    assert(smc.history_count == THERMAL_HISTORY_CAPACITY);
    unsigned oldest = smc.history_next;
    unsigned newest = (smc.history_next + THERMAL_HISTORY_CAPACITY - 1) % THERMAL_HISTORY_CAPACITY;
    assert(smc.history[oldest].timestamp_usec > 0);
    assert(smc.history[oldest].timestamp_usec <= smc.history[newest].timestamp_usec);

    /* A recycled hwmonN directory must never redirect cached control paths
     * to a different driver's attributes after device renumbering. */
    char old_device[PATH_MAX];
    assert(snprintf(old_device, sizeof(old_device), "%s-old", argv[1]) < (int)sizeof(old_device));
    assert(rename(argv[1], old_device) == 0);
    assert(mkdir(argv[1], 0700) == 0);
    put(argv[1], "name", "other-hwmon\n");
    put(argv[1], modern ? "pwm1_enable" : "fan1_manual", auto_mode_text);
    put(argv[1], modern ? "fan1_target" : "fan1_output", "2222\n");
    smc.fan_cnt = 1;
    smc.fans[0].manual_owned = true;
    assert(restore_fans(&smc) < 0);
    assert(smc.fans[0].manual_owned);
    assert(smc.control_fault_reason == MACFAND_FAULT_DEVICE_IDENTITY);
    assert(set_fan(&smc, cfg) < 0);
    assert(smc.control_fault_reason == MACFAND_FAULT_DEVICE_IDENTITY);
    assert(get(smc.fans[0].manual_path) == expected_auto_mode);
    assert(get(smc.fans[0].out_path) == 2222);
    put(argv[1], "name", "applesmc\n"); /* even a same-name replacement has a different directory inode */
    assert(!applesmc_path_valid(&smc));
    assert(restore_fans(&smc) < 0);
    assert(set_fan(&smc, cfg) < 0);
    assert(get(smc.fans[0].manual_path) == expected_auto_mode);
    assert(get(smc.fans[0].out_path) == 2222);
    free(smc.fans);
    free(smc.sensors);
    puts("PASS");
    return 0;
}
