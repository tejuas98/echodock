/* EchoDock telemetry - 10 Hz evidence and operator view.
 *
 * Default mode is CSV, one row per 100 ms, suitable for the demo log and for
 * plotting.  --pretty prints a human-readable line for the video.
 */
#include "eg_qnx.h"

typedef struct {
    eg_shm_t *shm;
    int interval_ms;
    bool pretty;
    bool once;
    eg_fault_t last_fault;
    int last_state;
} tel_t;

static tel_t g;

static uint32_t load32(_Atomic uint32_t *p) {
    return atomic_load_explicit(p, memory_order_relaxed);
}

static void print_csv(int64_t now_ns) {
    eg_state_t st;
    eg_cmd_t cmd;
    eg_safety_out_t so;
    eg_plan_t plan;
    eg_diag_snapshot_t d;

    if (!eg_state_read(g.shm, &st)) {
        return;
    }
    if (!eg_cmd_read(g.shm, &cmd)) {
        memset(&cmd, 0, sizeof(cmd));
    }
    if (!eg_safety_read(g.shm, &so)) {
        memset(&so, 0, sizeof(so));
        so.state = EG_SAFETY_RETRACT;
    }
    eg_plan_read(g.shm, &plan);
    eg_diag_snapshot(g.shm, &d);

    /* The driver can retract without the supervisor's cooperation.  Report
     * the effective state, not a stale/frozen safety snapshot. */
    int eff_state = (int)so.state;
    eg_fault_t eff_fault = so.fault;
    bool eff_permit = so.permit;
    if (d.driver_fault != (uint64_t)EG_FAULT_NONE) {
        eff_state = EG_SAFETY_RETRACT;
        eff_fault = (eg_fault_t)d.driver_fault;
        eff_permit = false;
    }

    int64_t start = d.start_ns ? d.start_ns : now_ns;
    printf("%.1f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%d,%s,%d,"
           "%u,%u,%llu,%llu,%llu,%.1f,%.1f,%.1f,%llu,%llu\n",
           (double)(now_ns - start) / 1e6, st.force_n, cmd.force_n,
           EG_FORCE_TARGET_N, st.z_mm, st.x_mm, plan.x_target_mm,
           plan.quality, plan.ml_confidence, plan.truth_quality,
           plan.locked ? 1 : 0,
           eff_state, eg_fault_name(eff_fault), eff_permit ? 1 : 0,
           load32(&g.shm->ctrl_hb), load32(&g.shm->permit_hb),
           (unsigned long long)d.driver_ticks,
           (unsigned long long)d.ctrl_ticks,
           (unsigned long long)d.safety_ticks,
           (double)d.driver_jitter_max_ns / 1000.0,
           (double)d.ctrl_jitter_max_ns / 1000.0,
           (double)d.safety_jitter_max_ns / 1000.0,
           (unsigned long long)d.watchdog_trips,
           (unsigned long long)d.retract_count);
    fflush(stdout);
}

static void print_pretty(int64_t now_ns) {
    eg_state_t st;
    eg_cmd_t cmd;
    eg_safety_out_t so;
    eg_plan_t plan;
    eg_diag_snapshot_t d;

    if (!eg_state_read(g.shm, &st) || !eg_safety_read(g.shm, &so)) {
        return;
    }
    if (!eg_cmd_read(g.shm, &cmd)) {
        memset(&cmd, 0, sizeof(cmd));
    }
    eg_plan_read(g.shm, &plan);
    eg_diag_snapshot(g.shm, &d);

    int eff_state = (int)so.state;
    eg_fault_t eff_fault = so.fault;
    if (d.driver_fault != (uint64_t)EG_FAULT_NONE) {
        eff_state = EG_SAFETY_RETRACT;
        eff_fault = (eg_fault_t)d.driver_fault;
    }

    int64_t start = d.start_ns ? d.start_ns : now_ns;
    const char *state = eff_state == EG_SAFETY_OK
                            ? "OK"
                            : (eff_state == EG_SAFETY_RETRACT ? "RETRACT"
                                                              : "DISARMED");
    printf("t=%6.2fs  F=%5.2fN (cmd %5.2f)  x=%6.2fmm  q=%.2f  ml=%.2f  "
           "safety=%-8s %-12s  jitter d/c/s=%.0f/%.0f/%.0f us  "
           "watchdog=%llu\n",
           (double)(now_ns - start) / 1e9, st.force_n, cmd.force_n, st.x_mm,
           plan.quality, plan.ml_confidence, state, eg_fault_name(eff_fault),
           (double)d.driver_jitter_max_ns / 1000.0,
           (double)d.ctrl_jitter_max_ns / 1000.0,
           (double)d.safety_jitter_max_ns / 1000.0,
           (unsigned long long)d.watchdog_trips);
    fflush(stdout);
}

static void telemetry_once(int64_t now_ns) {
    eg_safety_out_t so;
    eg_state_t st;
    eg_diag_snapshot_t d;
    if (!eg_safety_read(g.shm, &so) || !eg_state_read(g.shm, &st)) {
        return;
    }
    eg_diag_snapshot(g.shm, &d);
    int eff_state = (int)so.state;
    eg_fault_t eff_fault = so.fault;
    if (d.driver_fault != (uint64_t)EG_FAULT_NONE) {
        eff_state = EG_SAFETY_RETRACT;
        eff_fault = (eg_fault_t)d.driver_fault;
    }
    if (eff_fault != g.last_fault || eff_state != g.last_state) {
        g.last_fault = eff_fault;
        g.last_state = eff_state;
        printf("# event t=%.3f safety=%d fault=%s force=%.3f x=%.3f\n",
               (double)(now_ns - atomic_load_explicit(&g.shm->diag.start_ns,
                                                      memory_order_relaxed)) /
                   1e9,
               eff_state, eg_fault_name(eff_fault), st.force_n, st.x_mm);
        fflush(stdout);
    }
    if (g.pretty) {
        print_pretty(now_ns);
    } else {
        print_csv(now_ns);
    }
}

int main(int argc, char **argv) {
    g.interval_ms = 100;
    g.pretty = false;
    g.once = false;
    g.last_fault = EG_FAULT_NONE;
    g.last_state = -1;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--pretty") == 0) {
            g.pretty = true;
        } else if (strcmp(argv[i], "--once") == 0) {
            g.once = true;
        } else if (strcmp(argv[i], "--interval-ms") == 0 && i + 1 < argc) {
            g.interval_ms = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--help") == 0) {
            printf("usage: %s [--pretty] [--once] [--interval-ms N]\n",
                   argv[0]);
            return 0;
        } else {
            fprintf(stderr, "usage: %s [--pretty] [--once] [--interval-ms N]\n",
                    argv[0]);
            return 2;
        }
    }
    if (g.interval_ms < 20) {
        g.interval_ms = 20;
    }

    eg_qnx_install_signals();
    eg_qnx_rt(EG_PRIO_TELEMETRY, false);

    g.shm = eg_shm_attach(5000);
    if (!g.shm) {
        eg_qnx_log("telemetry", "cannot attach %s: %s", EG_SHM_NAME,
                   strerror(errno));
        return 1;
    }
    eg_proc_publish(g.shm, EG_PROC_TELEMETRY);

    if (!g.pretty) {
        printf("t_ms,force_n,cmd_n,target_n,z_mm,x_mm,x_target_mm,img_q,"
               "ml_q,truth_q,locked,safety,fault,permit,ctrl_hb,safety_hb,"
               "driver_ticks,ctrl_ticks,safety_ticks,driver_jit_us,"
               "ctrl_jit_us,safety_jit_us,watchdog,retract\n");
        fflush(stdout);
    }
    eg_qnx_log("telemetry", "running at %d ms, pid %d", g.interval_ms,
               (int)getpid());

    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    while (!eg_qnx_stopping()) {
        telemetry_once(eg_now_ns());
        if (g.once) {
            break;
        }
        next.tv_nsec += (long)g.interval_ms * 1000000L;
        while (next.tv_nsec >= 1000000000L) {
            next.tv_nsec -= 1000000000L;
            next.tv_sec++;
        }
        int rc = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        if (rc != 0 && rc != EINTR) {
            eg_qnx_log("telemetry", "clock_nanosleep: %s", strerror(rc));
            break;
        }
    }
    eg_qnx_log("telemetry", "exit");
    return 0;
}
