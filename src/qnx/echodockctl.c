/* EchoDock operator and fault-injection utility.
 *
 *   echodockctl status
 *   echodockctl arm | reset | disarm
 *   echodockctl fault stale|overforce|ctrl-hang|safety-hang|clear
 *   echodockctl scenario normal|stale|overforce|ctrl-hang|safety-hang|all
 *
 * arm/reset/disarm/fault go through the probe resource manager's devctl()
 * interface.  The two hang scenarios use SIGSTOP on the real controller /
 * supervisor process, which is the harshest test: the process still exists
 * and its memory is readable, but its heartbeat stops.
 */
#include "eg_qnx.h"

static int open_dev(void) {
    int fd = open(EG_DEV_PATH, O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "echodockctl: open %s: %s\n", EG_DEV_PATH,
                strerror(errno));
    }
    return fd;
}

static int cmd_simple(int fd, int dcmd) {
    int info = 0;
    int rc = devctl(fd, dcmd, NULL, 0, &info);
    if (rc != EOK) {
        fprintf(stderr, "echodockctl: devctl 0x%x: %s\n", dcmd, strerror(rc));
        return 1;
    }
    return 0;
}

static int cmd_fault(int fd, const char *name) {
    eg_fi_t fi;
    memset(&fi, 0, sizeof(fi));

    if (strcmp(name, "stale") == 0 || strcmp(name, "sensor") == 0) {
        fi.stale_sensor = true;
    } else if (strcmp(name, "overforce") == 0) {
        fi.force_bias_n = 6.0;
    } else if (strcmp(name, "clear") == 0 || strcmp(name, "none") == 0) {
        /* zero */
    } else if (strcmp(name, "ctrl-hang") == 0 ||
               strcmp(name, "safety-hang") == 0) {
        eg_shm_t *shm = eg_shm_attach(2000);
        if (!shm) {
            fprintf(stderr, "echodockctl: cannot attach shared memory\n");
            return 1;
        }
        int who = strcmp(name, "ctrl-hang") == 0 ? EG_PROC_CTRL
                                                 : EG_PROC_SAFETY;
        pid_t pid = eg_proc_pid(shm, who);
        eg_shm_detach(shm);
        if (pid <= 0) {
            fprintf(stderr, "echodockctl: %s pid unavailable\n", name);
            return 1;
        }
        if (kill(pid, SIGSTOP) != 0) {
            fprintf(stderr, "echodockctl: SIGSTOP %d: %s\n", (int)pid,
                    strerror(errno));
            return 1;
        }
        printf("echodockctl: stopped %s (pid %d)\n", name, (int)pid);
        fflush(stdout);
        return 0;
    } else {
        fprintf(stderr, "echodockctl: unknown fault '%s'\n", name);
        return 2;
    }

    int info = 0;
    int rc = devctl(fd, EG_DEVCTL_FAULT, &fi, sizeof(fi), &info);
    if (rc != EOK) {
        fprintf(stderr, "echodockctl: fault: %s\n", strerror(rc));
        return 1;
    }
    printf("echodockctl: fault=%s\n", name);
    fflush(stdout);
    return 0;
}

static int cmd_thaw(void) {
    eg_shm_t *shm = eg_shm_attach(2000);
    if (!shm) {
        return 1;
    }
    pid_t pids[2];
    pids[0] = eg_proc_pid(shm, EG_PROC_CTRL);
    pids[1] = eg_proc_pid(shm, EG_PROC_SAFETY);
    eg_shm_detach(shm);
    for (int i = 0; i < 2; i++) {
        if (pids[i] > 1) {
            (void)kill(pids[i], SIGCONT);
        }
    }
    return 0;
}

static const char *safety_name(int state) {
    switch (state) {
    case EG_SAFETY_OK:
        return "OK";
    case EG_SAFETY_RETRACT:
        return "RETRACT";
    case EG_SAFETY_DISARMED:
        return "DISARMED";
    default:
        return "?";
    }
}

static int cmd_status(int fd) {
    eg_state_t st;
    eg_safety_out_t so;
    eg_plan_t plan;
    eg_diag_snapshot_t d;
    int info = 0;

    int rc = devctl(fd, EG_DEVCTL_GET_STATE, &st, sizeof(st), &info);
    if (rc != EOK) {
        fprintf(stderr, "echodockctl: get state: %s\n", strerror(rc));
        return 1;
    }
    rc = devctl(fd, EG_DEVCTL_GET_SAFETY, &so, sizeof(so), &info);
    if (rc != EOK) {
        return 1;
    }
    rc = devctl(fd, EG_DEVCTL_GET_PLAN, &plan, sizeof(plan), &info);
    if (rc != EOK) {
        return 1;
    }
    rc = devctl(fd, EG_DEVCTL_GET_DIAG, &d, sizeof(d), &info);
    if (rc != EOK) {
        return 1;
    }

    printf("EchoDock status\n");
    printf("  probe       force %.3f N  z %.3f mm  x %.3f mm  coupling %.2f\n",
           st.force_n, st.z_mm, st.x_mm, st.coupling);
    /* The driver owns the last word on motion.  If it has latched, a frozen
     * safety snapshot (for example, a SIGSTOPped supervisor) is not the
     * effective state and must not be reported as a live permit. */
    int eff_state = (int)so.state;
    eg_fault_t eff_fault = so.fault;
    bool eff_permit = so.permit;
    if (d.driver_fault != (uint64_t)EG_FAULT_NONE) {
        eff_state = EG_SAFETY_RETRACT;
        eff_fault = (eg_fault_t)d.driver_fault;
        eff_permit = false;
    }
    printf("  safety      %-8s fault=%-12s permit=%d\n",
           safety_name(eff_state), eg_fault_name(eff_fault),
           eff_permit ? 1 : 0);
    printf("  scan        target %.2f mm  image q %.2f  ml %.2f  truth q %.2f"
           "  %s\n",
           plan.x_target_mm, plan.quality, plan.ml_confidence,
           plan.truth_quality, plan.locked ? "LOCKED" : "searching");
    printf("  ticks       driver %llu  ctrl %llu  safety %llu  planner %llu\n",
           (unsigned long long)d.driver_ticks,
           (unsigned long long)d.ctrl_ticks,
           (unsigned long long)d.safety_ticks,
           (unsigned long long)d.planner_ticks);
    printf("  jitter max  driver %.1f us  ctrl %.1f us  safety %.1f us\n",
           (double)d.driver_jitter_max_ns / 1000.0,
           (double)d.ctrl_jitter_max_ns / 1000.0,
           (double)d.safety_jitter_max_ns / 1000.0);
    printf("  overruns    driver %llu  ctrl %llu  safety %llu\n",
           (unsigned long long)d.driver_overruns,
           (unsigned long long)d.ctrl_overruns,
           (unsigned long long)d.safety_overruns);
    printf("  safe state  retracts %llu  watchdog %llu  cmd-watchdog %llu\n",
           (unsigned long long)d.retract_count,
           (unsigned long long)d.watchdog_trips,
           (unsigned long long)d.cmd_watchdog_trips);
    fflush(stdout);
    return 0;
}

static void marker(const char *fmt, ...) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    printf("### [%ld.%03ld] ", (long)ts.tv_sec, ts.tv_nsec / 1000000L);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    fflush(stdout);
}

/* Put the cell in a known state before a scenario: thaw any hung process,
 * disarm, reset both the driver and the supervisor, wait for the disarmed
 * state to propagate, then arm.  Arming without this sequence races the
 * supervisor's reset and can latch a manual retract. */
static int prepare_arm(int fd) {
    int rc = 0;
    cmd_thaw();
    rc |= cmd_simple(fd, EG_DEVCTL_DISARM);
    sleep(1);
    rc |= cmd_simple(fd, EG_DEVCTL_RESET);
    sleep(1);
    rc |= cmd_simple(fd, EG_DEVCTL_ARM);
    return rc;
}

static int scenario_one(int fd, const char *name) {
    int rc = 0;
    if (strcmp(name, "normal") == 0) {
        marker("scenario normal: arm and hold 6 N for 5 s");
        rc |= prepare_arm(fd);
        sleep(5);
        return rc | cmd_status(fd);
    }
    if (strcmp(name, "stale") == 0) {
        marker("scenario stale-sensor: freeze the sample timestamp at t=3 s");
        rc |= prepare_arm(fd);
        sleep(3);
        rc |= cmd_fault(fd, "stale");
        sleep(2);
        rc |= cmd_status(fd);
        marker("clearing stale sensor, resetting, re-arming");
        rc |= cmd_fault(fd, "clear");
        rc |= prepare_arm(fd);
        sleep(2);
        return rc | cmd_status(fd);
    }
    if (strcmp(name, "overforce") == 0) {
        marker("scenario overforce: inject +6 N sensor bias at t=3 s");
        rc |= prepare_arm(fd);
        sleep(3);
        rc |= cmd_fault(fd, "overforce");
        sleep(2);
        rc |= cmd_status(fd);
        marker("clearing bias, resetting, re-arming");
        rc |= cmd_fault(fd, "clear");
        rc |= prepare_arm(fd);
        sleep(2);
        return rc | cmd_status(fd);
    }
    if (strcmp(name, "ctrl-hang") == 0) {
        marker("scenario ctrl-hang: SIGSTOP force_ctrl at t=3 s");
        rc |= prepare_arm(fd);
        sleep(3);
        rc |= cmd_fault(fd, "ctrl-hang");
        sleep(2);
        rc |= cmd_status(fd);
        marker("resuming controller, resetting, re-arming");
        rc |= prepare_arm(fd);
        sleep(2);
        return rc | cmd_status(fd);
    }
    if (strcmp(name, "safety-hang") == 0) {
        marker("scenario safety-hang: SIGSTOP safety_sup at t=3 s");
        rc |= prepare_arm(fd);
        sleep(3);
        rc |= cmd_fault(fd, "safety-hang");
        sleep(2);
        rc |= cmd_status(fd);
        marker("resuming supervisor, resetting, re-arming");
        rc |= prepare_arm(fd);
        sleep(2);
        return rc | cmd_status(fd);
    }
    fprintf(stderr, "echodockctl: unknown scenario '%s'\n", name);
    return 2;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr,
                "usage: %s status|arm|reset|disarm|shutdown|fault NAME|"
                "scenario NAME\n",
                argv[0]);
        return 2;
    }

    bool dev_needed = true;
    if (strcmp(argv[1], "fault") == 0 && argc >= 3) {
        if (strcmp(argv[2], "ctrl-hang") == 0 ||
            strcmp(argv[2], "safety-hang") == 0) {
            dev_needed = false;
        }
    }
    int fd = dev_needed ? open_dev() : -1;
    if (fd < 0 && strcmp(argv[1], "scenario") != 0 &&
        strcmp(argv[1], "fault") != 0 && strcmp(argv[1], "status") != 0 &&
        strcmp(argv[1], "arm") != 0 && strcmp(argv[1], "reset") != 0 &&
        strcmp(argv[1], "disarm") != 0) {
        return 1;
    }

    int rc = 0;
    if (strcmp(argv[1], "status") == 0) {
        rc = fd < 0 ? 1 : cmd_status(fd);
    } else if (strcmp(argv[1], "arm") == 0) {
        rc = fd < 0 ? 1 : cmd_simple(fd, EG_DEVCTL_ARM);
        if (rc == 0) {
            printf("echodockctl: arm requested\n");
        }
    } else if (strcmp(argv[1], "disarm") == 0) {
        rc = fd < 0 ? 1 : cmd_simple(fd, EG_DEVCTL_DISARM);
    } else if (strcmp(argv[1], "reset") == 0) {
        rc = fd < 0 ? 1 : cmd_simple(fd, EG_DEVCTL_RESET);
        if (rc == 0) {
            printf("echodockctl: reset requested\n");
        }
    } else if (strcmp(argv[1], "shutdown") == 0) {
        if (fd >= 0) {
            (void)cmd_simple(fd, EG_DEVCTL_SHUTDOWN);
        }
        eg_shm_t *shm = eg_shm_attach(2000);
        if (shm) {
            for (int i = 0; i < EG_PROC_COUNT; i++) {
                pid_t pid = eg_proc_pid(shm, i);
                if (pid > 1 && pid != getpid()) {
                    (void)kill(pid, SIGTERM);
                }
            }
            eg_shm_detach(shm);
        }
        printf("echodockctl: shutdown requested\n");
    } else if (strcmp(argv[1], "fault") == 0) {
        if (argc < 3) {
            fprintf(stderr, "echodockctl: fault needs a name\n");
            return 2;
        }
        bool hang = strcmp(argv[2], "ctrl-hang") == 0 ||
                    strcmp(argv[2], "safety-hang") == 0;
        if (fd < 0 && !hang) {
            return 1;
        }
        rc = cmd_fault(fd, argv[2]);
        if (strcmp(argv[2], "clear") == 0) {
            cmd_thaw();
            (void)cmd_simple(fd, EG_DEVCTL_CLEAR_FAULT);
        }
    } else if (strcmp(argv[1], "scenario") == 0) {
        if (argc < 3) {
            fprintf(stderr, "echodockctl: scenario needs a name\n");
            return 2;
        }
        if (fd < 0) {
            return 1;
        }
        if (strcmp(argv[2], "all") == 0) {
            const char *names[] = {"normal", "stale", "overforce",
                                   "ctrl-hang", "safety-hang"};
            for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
                rc |= scenario_one(fd, names[i]);
            }
        } else {
            rc = scenario_one(fd, argv[2]);
        }
    } else {
        fprintf(stderr, "echodockctl: unknown command '%s'\n", argv[1]);
        rc = 2;
    }

    if (fd >= 0) {
        close(fd);
    }
    return rc ? 1 : 0;
}
