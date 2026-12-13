#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>
#include <unistd.h>
#include "applesmc.h"
#include "control.h"

static unsigned gpu_temperature_reads;
ssize_t __real_read(int fd, void *buffer, size_t length);
ssize_t __wrap_read(int fd, void *buffer, size_t length)
{
    char fd_path[64], target[PATH_MAX];
    snprintf(fd_path, sizeof(fd_path), "/proc/self/fd/%d", fd);
    ssize_t n = readlink(fd_path, target, sizeof(target) - 1);
    if (n >= 0) {
        target[n] = '\0';
        if (strstr(target, "/hwmon2/temp1_input") || strstr(target, "/hwmon3/temp1_input"))
            gpu_temperature_reads++;
    }
    return __real_read(fd, buffer, length);
}

static struct sensor *sensor_for(struct applesmc *smc, const char *key)
{
    for (int i = 0; i < smc->sensor_cnt; i++)
        if (!strcmp(smc->sensors[i].key, key)) return &smc->sensors[i];
    return NULL;
}

static void put(const char *path, const char *value)
{
    FILE *fp = fopen(path, "w");
    assert(fp && fputs(value, fp) >= 0 && fclose(fp) == 0);
}

static void join_path(char *out, size_t size, const char *base, const char *suffix)
{
    size_t base_len = strlen(base), suffix_len = strlen(suffix);
    assert(size >= 2 && base_len <= size - 2 && suffix_len <= size - base_len - 2);
    memcpy(out, base, base_len);
    out[base_len] = '/';
    memcpy(out + base_len + 1, suffix, suffix_len + 1);
}

int main(void)
{
    struct applesmc smc = {0};
    struct modelProfile profile = {0};
    struct mfdconfig defaults = {0}, cfg = {0};
    profile.defaultcfg = &defaults;
    cfg.profile = &profile;
    cfg.emergency_temp = 90;
    cfg.history_samples = 0;
    for (int i = 0; i < 2; i++) {
        profile.fanctrl[i].floor = 50;
        profile.fanctrl[i].ceiling = 90;
        profile.fanctrl[i].min_speed = 2000;
        profile.fanctrl[i].max_speed = 6000;
        profile.fanctrl[i].sensor_cnt = 1;
    }
    strcpy(profile.fanctrl[0].sensors[0], "coretemp:Package id 0");
    strcpy(profile.fanctrl[1].sensors[0], "amdgpu:junction");

    assert(find_applesmc(&smc) == 0);
    assert(smc.fan_cnt == 2);
    assert(scan_sensors(&smc, cfg) == 0);
    assert(smc.sensor_cnt == 3);
    struct sensor *cpu = sensor_for(&smc, "coretemp:Package id 0");
    struct sensor *gpu = sensor_for(&smc, "amdgpu:junction");
    assert(cpu && gpu && cpu->external_hwmon && gpu->external_hwmon);
    assert(cpu->valid == false && gpu->valid == false);

    read_sensors(&smc, cfg);
    assert(cpu->valid && cpu->value == 70.0f);
    assert(!gpu->valid && gpu_temperature_reads == 0);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 4000);
    assert(smc.fans[1].speed == 6000);

    /* A suspended GPU is never read; active runtime state enables telemetry. */
    put(gpu->runtime_status_path, "active\n");
    read_sensors(&smc, cfg);
    assert(gpu->valid && gpu->value == 88.0f && gpu_temperature_reads == 2);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 4000);
    assert(smc.fans[1].speed == 5800);

    /* hwmon renumbering is rebound only by a unique chip+label identity. */
    char renumbered[PATH_MAX], current[PATH_MAX];
    snprintf(renumbered, sizeof(renumbered), "%s/hwmon3", HWMON_DIR);
    snprintf(current, sizeof(current), "%s/hwmon2", HWMON_DIR);
    assert(rename(current, renumbered) == 0);
    read_sensors(&smc, cfg);
    assert(gpu->valid && gpu->value == 88.0f && !strcmp(gpu->hwmon_path, renumbered));

    /* A recycled hwmon number is rebound only after checking its identity. */
    char retired[PATH_MAX], replacement_input[PATH_MAX + 32], replacement_status[PATH_MAX + 32];
    snprintf(retired, sizeof(retired), "%s/retired-gpu", HWMON_DIR);
    assert(rename(renumbered, retired) == 0);
    assert(mkdir(renumbered, 0700) == 0);
    char replacement_device[PATH_MAX + 32];
    snprintf(replacement_device, sizeof(replacement_device), "%s/device", renumbered);
    assert(mkdir(replacement_device, 0700) == 0);
    snprintf(replacement_device, sizeof(replacement_device), "%s/device/power", renumbered);
    assert(mkdir(replacement_device, 0700) == 0);
    snprintf(replacement_input, sizeof(replacement_input), "%s/name", renumbered);
    put(replacement_input, "amdgpu\n");
    snprintf(replacement_input, sizeof(replacement_input), "%s/temp1_label", renumbered);
    put(replacement_input, "junction\n");
    snprintf(replacement_input, sizeof(replacement_input), "%s/temp1_input", renumbered);
    put(replacement_input, "30000\n");
    snprintf(replacement_status, sizeof(replacement_status), "%s/device/power/runtime_status", renumbered);
    put(replacement_status, "active\n");
    read_sensors(&smc, cfg);
    assert(gpu->valid && gpu->value == 30.0f && !strcmp(gpu->hwmon_path, renumbered));

    /* Malformed or missing samples are unavailable and force only that fan hot. */
    put(replacement_input, "not-a-temperature\n");
    read_sensors(&smc, cfg);
    assert(!gpu->valid);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 4000 && smc.fans[1].speed == 6000);

    /* Missing runtime state must remain unavailable without polling the GPU. */
    assert(unlink(gpu->runtime_status_path) == 0);
    put(replacement_input, "88000\n");
    unsigned reads_before = gpu_temperature_reads;
    read_sensors(&smc, cfg);
    assert(!gpu->valid && gpu_temperature_reads == reads_before);

    /* A recycled CPU hwmon number with two matching devices is ambiguous. */
    char duplicate_cpu[PATH_MAX], retired_cpu[PATH_MAX], cpu_path[PATH_MAX];
    snprintf(duplicate_cpu, sizeof(duplicate_cpu), "%s/hwmon4", HWMON_DIR);
    snprintf(retired_cpu, sizeof(retired_cpu), "%s/hwmon5", HWMON_DIR);
    snprintf(cpu_path, sizeof(cpu_path), "%s/hwmon0", HWMON_DIR);
    assert(rename(cpu_path, retired_cpu) == 0);
    assert(mkdir(duplicate_cpu, 0700) == 0);
    char duplicate_attr[PATH_MAX];
    join_path(duplicate_attr, sizeof(duplicate_attr), duplicate_cpu, "name");
    put(duplicate_attr, "coretemp\n");
    join_path(duplicate_attr, sizeof(duplicate_attr), duplicate_cpu, "temp1_label");
    put(duplicate_attr, "Package id 0\n");
    join_path(duplicate_attr, sizeof(duplicate_attr), duplicate_cpu, "temp1_input");
    put(duplicate_attr, "71000\n");
    read_sensors(&smc, cfg);
    assert(!cpu->valid);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 6000);

    /* Duplicate labels inside one device are ambiguous as well. */
    char duplicate_file[PATH_MAX];
    join_path(duplicate_file, sizeof(duplicate_file), duplicate_cpu, "name");
    assert(unlink(duplicate_file) == 0);
    join_path(duplicate_file, sizeof(duplicate_file), duplicate_cpu, "temp1_label");
    assert(unlink(duplicate_file) == 0);
    join_path(duplicate_file, sizeof(duplicate_file), duplicate_cpu, "temp1_input");
    assert(unlink(duplicate_file) == 0);
    assert(rmdir(duplicate_cpu) == 0);
    join_path(duplicate_file, sizeof(duplicate_file), retired_cpu, "temp2_label");
    put(duplicate_file, "Package id 0\n");
    join_path(duplicate_file, sizeof(duplicate_file), retired_cpu, "temp2_input");
    put(duplicate_file, "72000\n");
    read_sensors(&smc, cfg);
    assert(!cpu->valid);

    /* Unknown provider names stay unavailable and fail hot for their fan. */
    strcpy(profile.fanctrl[0].sensors[0], "unknown:package");
    assert(scan_sensors(&smc, cfg) == 0);
    struct sensor *unknown = sensor_for(&smc, "unknown:package");
    assert(unknown && unknown->external_hwmon && !unknown->hwmon_identity_valid);
    read_sensors(&smc, cfg);
    assert(!unknown->valid);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 6000);

    /* Power-supply IDs accept a single class-name component, never paths. */
    strcpy(profile.fanctrl[0].sensors[0], "power_supply:../../etc:temp");
    assert(scan_sensors(&smc, cfg) == 0);
    struct sensor *traversal = sensor_for(&smc, "power_supply:../../etc:temp");
    assert(traversal && traversal->power_supply_sensor == false && !traversal->hwmon_identity_valid);
    read_sensors(&smc, cfg);
    assert(!traversal->valid && isnan(traversal->value));

    /* The power-supply ABI reports temperature in tenths of a degree C. */
    strcpy(profile.fanctrl[0].sensors[0], "power_supply:BAT0:temp");
    assert(scan_sensors(&smc, cfg) == 0);
    struct sensor *battery = sensor_for(&smc, "power_supply:BAT0:temp");
    assert(battery && battery->power_supply_sensor);
    read_sensors(&smc, cfg);
    assert(battery->valid && battery->value == 25.5f);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 2000);
    char battery_temp[PATH_MAX];
    join_path(battery_temp, sizeof(battery_temp), battery->hwmon_path, "temp");
    put(battery_temp, "bad-temperature\n");
    read_sensors(&smc, cfg);
    assert(!battery->valid);
    calc_fan(&smc, cfg);
    assert(smc.fans[0].speed == 6000);
    assert(unlink(battery_temp) == 0);
    read_sensors(&smc, cfg);
    assert(!battery->valid && isnan(battery->value));
    char retired_supply[PATH_MAX], replacement_supply[PATH_MAX];
    snprintf(retired_supply, sizeof(retired_supply), "%s/retired-BAT0", POWERSUPPLY_DIR);
    snprintf(replacement_supply, sizeof(replacement_supply), "%s/BAT0", POWERSUPPLY_DIR);
    assert(rename(battery->hwmon_path, retired_supply) == 0);
    assert(mkdir(replacement_supply, 0700) == 0);
    join_path(battery_temp, sizeof(battery_temp), replacement_supply, "type");
    put(battery_temp, "Battery\n");
    join_path(battery_temp, sizeof(battery_temp), replacement_supply, "temp");
    put(battery_temp, "275\n");
    join_path(battery_temp, sizeof(battery_temp), retired_supply, "temp");
    put(battery_temp, "880\n");
    read_sensors(&smc, cfg);
    assert(battery->valid && battery->value == 27.5f && !strcmp(battery->hwmon_path, replacement_supply));

    free(smc.fans);
    free(smc.sensors);
    puts("external hwmon provider tests PASS");
    return 0;
}
