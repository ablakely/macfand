#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "applesmc.h"
#include "logger.h"

static void capture(struct applesmc *smc, struct mfdconfig cfg, char *out, size_t size, int fancy, int usef)
{
    int pipefd[2];
    assert(pipe(pipefd) == 0);
    fflush(stdout);
    int saved = dup(STDOUT_FILENO);
    assert(saved >= 0 && dup2(pipefd[1], STDOUT_FILENO) >= 0);
    close(pipefd[1]);
    logger(smc, cfg, fancy, usef);
    assert(fflush(stdout) == 0 && dup2(saved, STDOUT_FILENO) >= 0);
    close(saved);
    ssize_t n = read(pipefd[0], out, size - 1);
    assert(n >= 0);
    out[n] = '\0';
    close(pipefd[0]);
}

int main(void)
{
    struct applesmc smc = {.fan_cnt=1, .sensor_cnt=2, .temp_avg=45};
    struct fan fan = {.id=1, .speed=3200, .actual_rpm=3000, .actual_valid=true, .sensor_avg=NAN};
    struct sensor sensors[2] = {
        {.valid=true, .key="PROFILE", .value=65},
        {.valid=true, .key="OVERRIDE", .value=55}
    };
    struct modelProfile profile = {0};
    struct mfdconfig cfg = {.log_level=1};
    smc.fans = &fan;
    smc.sensors = sensors;
    cfg.profile = &profile;
    strcpy(profile.fandesc[0].desc, "Test fan");
    profile.fanctrl[0].sensor_cnt = 1;
    strcpy(profile.fanctrl[0].sensors[0], "PROFILE");
    cfg.fanctrl[0].active = 1;
    cfg.fanctrl[0].sensor_cnt = 1;
    strcpy(cfg.fanctrl[0].sensors[0], "OVERRIDE");

    char output[512];
    capture(&smc, cfg, output, sizeof(output), 0, 0);
    assert(strstr(output, "Target 3200 RPM / Actual 3000 RPM"));
    assert(strstr(output, "Control temp: N/A"));
    assert(strstr(output, "OVERRIDE = 55C"));
    assert(!strstr(output, "PROFILE ="));

    sensors[1].valid = false;
    fan.actual_valid = false;
    capture(&smc, cfg, output, sizeof(output), 0, 0);
    assert(strstr(output, "Target 3200 RPM / Actual N/A"));
    assert(strstr(output, "OVERRIDE = N/A"));
    assert(!strstr(output, "PROFILE ="));

    cfg.fanctrl[0].use_avgctrl = 1;
    cfg.fanctrl[0].sensor_cnt = 0;
    capture(&smc, cfg, output, sizeof(output), 0, 0);
    assert(strstr(output, "Control temp: 45C"));
    assert(!strstr(output, "PROFILE =") && !strstr(output, "OVERRIDE ="));

    smc.temp_avg = NAN;
    capture(&smc, cfg, output, sizeof(output), 0, 0);
    assert(strstr(output, "Control temp: N/A"));

    cfg.log_level = 2;
    capture(&smc, cfg, output, sizeof(output), 1, 1);
    assert(strstr(output, "PROFILE = 149F"));
    assert(strstr(output, "OVERRIDE = N/A"));
    assert(!strstr(output, "\033[") && !strstr(output, "nan"));
    assert(!strstr(output, "FF") && !strstr(output, "CC"));
    capture(&smc, cfg, output, sizeof(output), 1, 0);
    assert(strstr(output, "PROFILE = 65C") && strstr(output, "OVERRIDE = N/A"));
    assert(!strstr(output, "\033[") && !strstr(output, "nan"));
    cfg.log_level = 0;
    capture(&smc, cfg, output, sizeof(output), 1, 0);
    assert(!*output);
    puts("logger tests PASS");
    return 0;
}
