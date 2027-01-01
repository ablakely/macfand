/*
 * macfand.c - Fan control daemon for Apple Computers
 *
 * Original macfanctld: Copyright (C) 2010 Mikael Strom
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2022 Aaron Blakely <aaron@ephasic.org>
 *
 * Note:
 *   Requires applesmc kernel module
**/

#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <limits.h>
#include <time.h>
#include <dirent.h>
#include <ctype.h>
#include <sysexits.h>
#ifdef WITH_DBUS
#include <systemd/sd-bus.h>
#endif

#include "control.h"
#include "config.h"
#include "logger.h"
#include "applesmc.h"
#include "dbus_api.h"

#ifndef PID_FILE
#define PID_FILE	"/var/run/macfand.pid"
#endif
#define LOG_FILE	"/var/log/macfand.log"
#ifndef CFG_FILE
#define CFG_FILE	"/etc/macfand.conf"
#endif
#ifndef PROC_DIR
#define PROC_DIR "/proc"
#endif

volatile sig_atomic_t running = 1;
int lock_fd = -1;
volatile sig_atomic_t reload = 0;

static int adopt_reload_lock(void)
{
    const char *value = getenv("MACFAND_LOCK_FD");
    if (!value || !*value) return 0;
    char *end = NULL;
    errno = 0;
    long parsed = strtol(value, &end, 10);
    if (errno || end == value || *end || parsed < 3 || parsed > INT_MAX) return -1;
    int fd = (int)parsed;
    struct stat actual, expected;
    if (fcntl(fd, F_GETFD) < 0 || fstat(fd, &actual) < 0 || stat(PID_FILE, &expected) < 0 ||
        actual.st_dev != expected.st_dev || actual.st_ino != expected.st_ino)
        return -1;
    char pidbuf[32] = {0};
    ssize_t n = pread(fd, pidbuf, sizeof(pidbuf) - 1, 0);
    char *pidend = NULL;
    errno = 0;
    long recorded = n > 0 ? strtol(pidbuf, &pidend, 10) : -1;
    if (n <= 0 || errno || pidend == pidbuf || recorded != (long)getpid()) return -1;
    if (unsetenv("MACFAND_LOCK_FD") < 0) return -1;
    lock_fd = fd;
    return 1;
}


struct mfdconfig cf;
struct modelProfile *profile;
struct applesmc *smc;

static void cleanup_startup(void);

static int monotonic_now(struct timespec *now)
{
    if (clock_gettime(CLOCK_MONOTONIC, now) == 0) return 0;
    perror("macfand CLOCK_MONOTONIC");
    return -1;
}

static int set_signal_action(int sig, void (*handler)(int))
{
    struct sigaction action = {0};
    action.sa_handler = handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0; /* let shutdown/reload signals interrupt waits */
    return sigaction(sig, &action, NULL);
}

static int check_competing_fan_controller(void)
{
    static const char *const names[] = {"mbpfan", "macfanctld", "macfan", "fancontrol", "thinkfan"};
    DIR *proc = opendir(PROC_DIR);
    if (!proc) {
        fprintf(stderr, "Cannot inspect process table at %s; refusing fan control\n", PROC_DIR);
        return -1;
    }
    struct dirent *entry;
    pid_t self = getpid();
    int conflict = 0;
    int scan_failed = 0;
    for (;;) {
        errno = 0;
        entry = readdir(proc);
        if (!entry) {
            if (errno) scan_failed = 1;
            break;
        }
        if (!isdigit((unsigned char)entry->d_name[0])) continue;
        char *end = NULL;
        errno = 0;
        long pid = strtol(entry->d_name, &end, 10);
        if (errno || end == entry->d_name || *end || pid <= 0 || pid == (long)self) continue;
        char path[PATH_MAX];
        int n = snprintf(path, sizeof(path), "%s/%ld/comm", PROC_DIR, pid);
        if (n < 0 || (size_t)n >= sizeof(path)) continue;
        errno = 0;
        FILE *fp = fopen(path, "r");
        if (!fp) {
            if (errno != ENOENT && errno != ESRCH) {
                fprintf(stderr, "Cannot inspect process entry %s: %s\n", path, strerror(errno));
                scan_failed = 1;
                break;
            }
            continue; /* process exited while scanning */
        }
        char comm[64];
        int ok = fgets(comm, sizeof(comm), fp) != NULL;
        int read_failed = ferror(fp);
        if (fclose(fp)) read_failed = 1;
        if (!ok || read_failed) {
            fprintf(stderr, "Cannot read process identity from %s\n", path);
            scan_failed = 1;
            break;
        }
        comm[strcspn(comm, "\r\n")] = 0;
        for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
            if (!strcmp(comm, names[i])) {
                fprintf(stderr, "Found competing fan controller '%s' (PID %ld); refusing startup\n",
                        comm, pid);
                conflict = 1;
                break;
            }
        }
        if (conflict) break;
    }
    closedir(proc);
    if (scan_failed) {
        fprintf(stderr, "Process table inspection failed; refusing fan control\n");
        return -1;
    }
    return conflict;
}

static int init(void)
{
    cf.modelID = calloc(32, 1);
    smc = calloc(1, sizeof(*smc));
    if (!cf.modelID || !smc) {
        fprintf(stderr, "Cannot allocate daemon state\n");
        return -1;
    }
    return 0;
}

static void cleanup_startup(void)
{
    if (smc) {
        free(smc->fans);
        free(smc->sensors);
        free(smc);
        smc = NULL;
    }
    if (cf.profile) {
        free(cf.profile->defaultcfg);
        free(cf.profile);
        cf.profile = NULL;
    }
    free(cf.modelID);
    cf.modelID = NULL;
    if (lock_fd != -1) {
        close(lock_fd);
        lock_fd = -1;
        unlink(PID_FILE);
    }
}


void signal_handler(int sig)
{
    if (sig == SIGHUP) reload = 1;
    if (sig == SIGINT || sig == SIGTERM) running = 0;
}

void daemonize()
{
    if (getppid() == 1) return;

    pid_t pid = fork();

    if (pid < 0) exit(1);
    if (pid > 0) exit(0);

    setsid();
    umask(022);

    freopen(LOG_FILE, "w", stdout);
    freopen("/dev/null", "r", stdin);
    chdir("/");

    lock_fd = open(PID_FILE, O_RDWR | O_CREAT, 0640);
    if (lock_fd < 0 || lockf(lock_fd, F_TLOCK, 0) < 0) {
        perror("macfand instance lock");
        exit(EXIT_FAILURE);
    }
    if (ftruncate(lock_fd, 0) < 0 || dprintf(lock_fd, "%ld\n", (long)getpid()) < 0) {
        perror("macfand pid file");
        close(lock_fd);
        lock_fd = -1;
        unlink(PID_FILE);
        exit(EXIT_FAILURE);
    }
}

void usage()
{
    printf("usage: macfand [-fnhd]\n");
    printf("  -f   print temperatures in farenhiet\n");
    printf("  -n   run in foreround\n");
    printf("  -h   prints this message\n");
    printf("  -d   disables output formatting\n");
    printf("\nmacfand - Mac Fan Control Daemon\nCopyright 2022 (C) Aaron Blakely <aaron@ephasic.org>\n");
    printf("github: https://github.com/ablakely/macfand\n");
    exit(-1);
}

int main(int argc, char *argv[])
{
    if (init() < 0) {
        cleanup_startup();
        return EXIT_FAILURE;
    }
    int daemon = 1, fancy = 1, usef = 0;
    int exit_status = EXIT_SUCCESS;

    if (set_signal_action(SIGCHLD, SIG_IGN) < 0 ||
        set_signal_action(SIGTSTP, SIG_IGN) < 0 ||
        set_signal_action(SIGTTOU, SIG_IGN) < 0 ||
        set_signal_action(SIGTTIN, SIG_IGN) < 0 ||
        set_signal_action(SIGINT, signal_handler) < 0 ||
        set_signal_action(SIGHUP, signal_handler) < 0 ||
        set_signal_action(SIGTERM, signal_handler) < 0) {
        perror("macfand sigaction");
        cleanup_startup();
        return EXIT_FAILURE;
    }

    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-f") == 0)
        {
            usef = 1;
        }
        else if (strcmp(argv[i], "-n") == 0)
        {
            daemon = 0;
        }
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0)
        {
            usage();
        }
        else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--no-formating") == 0)
        {
            fancy = 0;
        }
        else
        {
            usage();
        }
    }

    if (daemon) daemonize();
    int inherited_lock = lock_fd == -1 ? adopt_reload_lock() : 1;
    if (inherited_lock < 0) {
        fprintf(stderr, "Invalid inherited macfand instance lock\n");
        return EXIT_FAILURE;
    }
    if (inherited_lock == 0) {
        lock_fd = open(PID_FILE, O_RDWR | O_CREAT, 0640);
        if (lock_fd < 0 || lockf(lock_fd, F_TLOCK, 0) < 0) {
            perror("macfand instance lock");
            return EXIT_FAILURE;
        }
        if (ftruncate(lock_fd, 0) < 0 || dprintf(lock_fd, "%ld\n", (long)getpid()) < 0) {
            perror("macfand pid file");
            close(lock_fd);
            lock_fd = -1;
            unlink(PID_FILE);
            return EXIT_FAILURE;
        }
    }

    if (check_competing_fan_controller() != 0) {
        cleanup_startup();
        return EX_TEMPFAIL;
    }

    cf = read_cfg(cf, CFG_FILE);
    if (!cf.valid) {
        cleanup_startup();
        return EXIT_FAILURE;
    }

    printf("Loading profile for model: %s\n", cf.modelID);
    cf.profile = read_profile(cf, cf.modelID);
    if (!cf.profile) {
        cleanup_startup();
        return EXIT_FAILURE;
    }
    strlcpy(smc->profile_model_id, cf.modelID, sizeof(smc->profile_model_id));
    if (!detect_apple_model(smc->detected_model_id, sizeof(smc->detected_model_id)))
        smc->detected_model_id[0] = '\0';
    smc->defaults = cf.profile->defaultcfg;

    if (find_applesmc(smc) < 0 || scan_sensors(smc, cf) < 0) {
        cleanup_startup();
        return EXIT_FAILURE;
    }

    if (cf.log_level > 0) {
        for (int i = 0; i < smc->fan_cnt; i++) {
            const struct fan_ctrl *control = cf.fanctrl[i].active &&
                (cf.fanctrl[i].sensor_cnt > 0 || cf.fanctrl[i].use_avgctrl)
                    ? &cf.fanctrl[i] : &cf.profile->fanctrl[i];
            printf("Fan %d control sensors: %s\n", smc->fans[i].id,
                   control->use_avgctrl ? "all-sensor average" : "mapped peak");
        }
    }

#ifdef WITH_DBUS
    sd_bus *bus = NULL;
    int bus_result = macfand_bus_open(&bus, smc);
    struct timespec bus_retry = {0};
    if (bus_result < 0)
        fprintf(stderr, "D-Bus unavailable (%s); cooling will continue without it\n", strerror(-bus_result));
#endif

    running = 1;
    struct timespec next_control = {0};
    while(running)
    {
        int competing_controller = check_competing_fan_controller();
        if (competing_controller != 0) {
            fprintf(stderr, "Competing fan controller detected or process table unavailable; stopping macfand\n");
            exit_status = EX_TEMPFAIL;
            break;
        }
        struct timespec now;
        if (monotonic_now(&now) < 0) {
            exit_status = EXIT_FAILURE;
            break;
        }
        if (next_control.tv_sec == 0 || now.tv_sec > next_control.tv_sec ||
            (now.tv_sec == next_control.tv_sec && now.tv_nsec >= next_control.tv_nsec)) {
            if (adjust(smc, cf) < 0) {
                fprintf(stderr, "Fan control failed; stopping daemon safely\n");
                running = 0;
            }
#ifdef WITH_DBUS
            if (bus) macfand_bus_publish_state(bus, smc);
#endif
            logger(smc, cf, fancy, usef);
            next_control = now;
            next_control.tv_sec += cf.pollingInterval;
        }
        if (!running) break;

        if (reload)
        {
            printf("Reloading...\n");
            if (restore_fans(smc) < 0) {
                fprintf(stderr, "Cannot reload while firmware fan control restoration has failed\n");
                exit_status = EXIT_FAILURE;
#ifdef WITH_DBUS
                if (bus) macfand_bus_publish_state(bus, smc);
#endif
                running = 0;
                break;
            }
            /* Preserve single-instance ownership through exec. */
            char lock_value[32];
            if (lock_fd != -1) {
                snprintf(lock_value, sizeof(lock_value), "%d", lock_fd);
                if (setenv("MACFAND_LOCK_FD", lock_value, 1) < 0) {
                    perror("macfand reload lock handoff");
                    exit_status = EXIT_FAILURE;
                    running = 0;
                    break;
                }
            }
            execv("/proc/self/exe", argv);
            perror("macfand reload");
            unsetenv("MACFAND_LOCK_FD");
            exit_status = EXIT_FAILURE;
            running = 0;
            break;
        }

#ifdef WITH_DBUS
        if (bus) {
            if (monotonic_now(&now) < 0) {
                exit_status = EXIT_FAILURE;
                break;
            }
            int64_t wait_usec = (int64_t)(next_control.tv_sec - now.tv_sec) * 1000000 +
                (next_control.tv_nsec - now.tv_nsec) / 1000;
            if (wait_usec < 0) wait_usec = 0;
            bus_result = macfand_bus_process(bus, (uint64_t)wait_usec);
            if (bus_result < 0) {
                fprintf(stderr, "D-Bus disconnected (%s); cooling continues without it\n", strerror(-bus_result));
                macfand_bus_close(bus);
                bus = NULL;
                if (monotonic_now(&bus_retry) < 0) {
                    exit_status = EXIT_FAILURE;
                    break;
                }
                bus_retry.tv_sec += 2;
            }
        } else {
            if (monotonic_now(&now) < 0) {
                exit_status = EXIT_FAILURE;
                break;
            }
            if (now.tv_sec >= bus_retry.tv_sec) {
                bus_result = macfand_bus_open(&bus, smc);
                if (bus_result < 0) {
                    if (monotonic_now(&bus_retry) < 0) {
                        exit_status = EXIT_FAILURE;
                        break;
                    }
                    bus_retry.tv_sec += 2;
                }
            }
            if (!bus) {
                struct timespec wake = next_control;
                if (bus_retry.tv_sec < wake.tv_sec ||
                    (bus_retry.tv_sec == wake.tv_sec && bus_retry.tv_nsec < wake.tv_nsec))
                    wake = bus_retry;
                if (wake.tv_sec > now.tv_sec ||
                    (wake.tv_sec == now.tv_sec && wake.tv_nsec > now.tv_nsec)) {
                    int wait_result;
                    do {
                        wait_result = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &wake, NULL);
                    } while (wait_result == EINTR && running && !reload);
                    if (wait_result && wait_result != EINTR) {
                        errno = wait_result;
                        perror("macfand monotonic wait");
                        exit_status = EXIT_FAILURE;
                        running = 0;
                        break;
                    }
                }
            }
        }
#else
        int wait_result;
        do {
            wait_result = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next_control, NULL);
        } while (wait_result == EINTR && running && !reload);
        if (wait_result && wait_result != EINTR) {
            errno = wait_result;
            perror("macfand monotonic wait");
            exit_status = EXIT_FAILURE;
            running = 0;
        }
#endif
    }

    if (restore_fans(smc) < 0) {
        exit_status = EXIT_FAILURE;
#ifdef WITH_DBUS
        if (bus) macfand_bus_publish_state(bus, smc);
#endif
    }
#ifdef WITH_DBUS
    macfand_bus_close(bus);
#endif
    cleanup_startup();

    printf("Exiting.\n");
    return exit_status;
}
