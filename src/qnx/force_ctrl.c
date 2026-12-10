/* EchoDock 1 kHz contact-force controller.
 *
 * It consumes the driver's state snapshot and the planner's slow lateral
 * target, then publishes one force/lateral command per millisecond.  It never
 * commands motion unless the independent supervisor currently permits it.
 */
#include "eg_qnx.h"

#include "eg_control.h"

typedef struct {
    eg_shm_t *shm;
    eg_control_t ctrl;
    eg_qnx_timer_t timer;
    int64_t expected_ns;
    uint32_t reset_seen;
    uint32_t disarm_seen;
    uint32_t shutdown_seen;
    eg_state_t last_state;
    bool have_state;
    double last_x_target;
} ctrl_proc_t;

static ctrl_proc_t g;

static void ctrl_tick(int64_t now_ns) {
    eg_state_t st;
    if (eg_state_read(g.shm, &st)) {
        g.last_state = st;
        g.have_state = true;
    } else if (g.have_state) {
        st = g.last_state;
    } else {
        memset(&st, 0, sizeof(st));
    }

    eg_plan_t plan;
    if (eg_plan_try_read(g.shm, &plan)) {
        g.last_x_target = plan.x_target_mm;
    } else {
        atomic_fetch_add_explicit(&g.shm->diag.ctrl_plan_misses, 1u,
                                  memory_order_relaxed);
    }
    eg_control_set_x_target(&g.ctrl, g.last_x_target);

    eg_cmd_t cmd;
    eg_control_step(&g.ctrl, &st, &cmd);

    eg_safety_out_t so;
    bool permit = false;
    if (eg_safety_read(g.shm, &so)) {
        permit = (so.state == EG_SAFETY_OK) && so.permit;
    }
    if (!permit) {
        /* Keep the heartbeat alive, but command no motion.  The driver also
         * gates independently, so this is defence in depth. */
        cmd.force_n = 0.0;
        cmd.x_vel_mm_s = 0.0;
    }

    uint32_t v;
    v = atomic_load_explicit(&g.shm->reset_seq, memory_order_acquire);
    if (v != g.reset_seen) {
        g.reset_seen = v;
        eg_control_reset(&g.ctrl);
        eg_qnx_log("force_ctrl", "reset: integrator cleared");
    }
    v = atomic_load_explicit(&g.shm->disarm_seq, memory_order_acquire);
    if (v != g.disarm_seen) {
        g.disarm_seen = v;
        eg_control_reset(&g.ctrl);
    }
    v = atomic_load_explicit(&g.shm->shutdown_seq, memory_order_acquire);
    if (v != g.shutdown_seen) {
        g.shutdown_seen = v;
        eg_qnx_stop = 1;
    }

    eg_cmd_publish(g.shm, &cmd);
    atomic_store_explicit(&g.shm->ctrl_hb, cmd.heartbeat,
                          memory_order_release);

    atomic_fetch_add_explicit(&g.shm->diag.ctrl_ticks, 1u,
                              memory_order_relaxed);
    eg_jitter_note(&g.shm->diag.ctrl_jitter_max_ns,
                   &g.shm->diag.ctrl_overruns, now_ns, &g.expected_ns,
                   1000000LL);
}

static void *tick_thread(void *arg) {
    (void)arg;
    eg_qnx_rt(EG_PRIO_CTRL, true);
    eg_qnx_log("force_ctrl", "tick thread running at priority %d",
               EG_PRIO_CTRL);

    struct _pulse pulse;
    while (!eg_qnx_stopping()) {
        int rc = MsgReceivePulse(g.timer.chid, &pulse, sizeof(pulse), NULL);
        if (rc != 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (pulse.code == EG_PULSE_QUIT) {
            break;
        }
        if (pulse.code == EG_PULSE_TICK) {
            ctrl_tick(eg_now_ns());
        }
    }
    eg_qnx_log("force_ctrl", "tick thread stopped");
    return NULL;
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    eg_qnx_install_signals();
    eg_qnx_rt(EG_PRIO_CTRL - 10, true);

    g.shm = eg_shm_attach(5000);
    if (!g.shm) {
        eg_qnx_log("force_ctrl", "cannot attach %s: %s", EG_SHM_NAME,
                   strerror(errno));
        return 1;
    }
    eg_proc_publish(g.shm, EG_PROC_CTRL);
    eg_control_init(&g.ctrl);
    g.last_x_target = 0.0;

    if (eg_qnx_timer_open(&g.timer) != 0) {
        eg_qnx_log("force_ctrl", "timer channel: %s", strerror(errno));
        return 1;
    }
    if (eg_qnx_timer_start(&g.timer, EG_PULSE_TICK, 1000000LL) != 0) {
        eg_qnx_log("force_ctrl", "timer start: %s", strerror(errno));
        return 1;
    }
    eg_qnx_log("force_ctrl", "1 kHz timer started, pid %d", (int)getpid());

    pthread_t tid;
    if (pthread_create(&tid, NULL, tick_thread, NULL) != 0) {
        eg_qnx_log("force_ctrl", "pthread_create: %s", strerror(errno));
        return 1;
    }

    while (!eg_qnx_stopping()) {
        sleep(1);
    }
    eg_qnx_timer_post_quit(&g.timer);
    pthread_join(tid, NULL);
    eg_qnx_timer_close(&g.timer);
    eg_shm_detach(g.shm);
    eg_qnx_log("force_ctrl", "exit");
    return 0;
}
