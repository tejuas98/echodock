/* EchoDock independent safety supervisor.
 *
 * This process shares no thread, mutex or call stack with the force
 * controller.  It has its own 1 kHz timer, its own copy of the last sample and
 * its own path to the driver.  It is deliberately the only process allowed to
 * issue a motion permit.
 *
 * If this process is stopped, the driver's permit watchdog retracts the probe
 * after 10 ms without any cooperation from the supervisor.
 */
#include "eg_qnx.h"

typedef struct {
    eg_shm_t *shm;
    eg_safety_t safety;
    int coid;
    eg_qnx_timer_t timer;
    int64_t expected_ns;
    uint32_t arm_seen;
    uint32_t reset_seen;
    uint32_t disarm_seen;
    uint32_t shutdown_seen;
    bool retract_seen;
    eg_state_t last_state;
    bool have_state;
    uint32_t state_seq;
} sup_t;

static sup_t g;

static void apply_operator_requests(void) {
    uint32_t v;
    v = atomic_load_explicit(&g.shm->arm_seq, memory_order_acquire);
    if (v != g.arm_seen) {
        g.arm_seen = v;
        eg_safety_arm(&g.safety);
        eg_qnx_log("safety_sup", "armed by operator");
    }
    v = atomic_load_explicit(&g.shm->reset_seq, memory_order_acquire);
    if (v != g.reset_seen) {
        g.reset_seen = v;
        eg_safety_reset(&g.safety);
        g.retract_seen = false;
        eg_qnx_log("safety_sup", "reset: disarmed, fault latch cleared");
    }
    v = atomic_load_explicit(&g.shm->disarm_seq, memory_order_acquire);
    if (v != g.disarm_seen) {
        g.disarm_seen = v;
        eg_safety_reset(&g.safety);
        g.retract_seen = false;
        eg_qnx_log("safety_sup", "disarmed by operator");
    }
    v = atomic_load_explicit(&g.shm->shutdown_seq, memory_order_acquire);
    if (v != g.shutdown_seen) {
        g.shutdown_seen = v;
        eg_qnx_stop = 1;
    }
}

static void safety_tick(int64_t now_ns) {
    eg_state_t st;
    if (eg_state_read(g.shm, &st)) {
        g.last_state = st;
        g.have_state = true;
    } else if (g.have_state) {
        st = g.last_state;
        st.valid = false;
    } else {
        memset(&st, 0, sizeof(st));
        st.valid = false;
    }

    uint32_t ctrl_hb = atomic_load_explicit(&g.shm->ctrl_hb,
                                            memory_order_acquire);
    eg_safety_out_t out;
    eg_safety_step(&g.safety, &st, ctrl_hb, now_ns, &out);

    eg_safety_publish(g.shm, &out);
    atomic_store_explicit(&g.shm->permit_hb, out.heartbeat,
                          memory_order_release);

    if (out.state == EG_SAFETY_RETRACT && !g.retract_seen) {
        g.retract_seen = true;
        eg_qnx_log("safety_sup", "TRIP %s at %lld ns", eg_fault_name(out.fault),
                   (long long)now_ns);
        /* Best-effort asynchronous notification.  The driver also polls the
         * permit, so a lost pulse cannot defeat the safe state. */
        (void)eg_qnx_send_fault(g.shm, (int)out.fault, &g.coid);
    } else if (out.state != EG_SAFETY_RETRACT) {
        g.retract_seen = false;
    }

    atomic_fetch_add_explicit(&g.shm->diag.safety_ticks, 1u,
                              memory_order_relaxed);
    eg_jitter_note(&g.shm->diag.safety_jitter_max_ns,
                   &g.shm->diag.safety_overruns, now_ns, &g.expected_ns,
                   1000000LL);
}

static void *tick_thread(void *arg) {
    (void)arg;
    eg_qnx_rt(EG_PRIO_SAFETY, true);
    eg_qnx_log("safety_sup", "tick thread running at priority %d",
               EG_PRIO_SAFETY);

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
            apply_operator_requests();
            safety_tick(eg_now_ns());
        }
    }
    eg_qnx_log("safety_sup", "tick thread stopped");
    return NULL;
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    eg_qnx_install_signals();
    eg_qnx_rt(EG_PRIO_SAFETY - 10, true);

    g.shm = eg_shm_attach(5000);
    if (!g.shm) {
        eg_qnx_log("safety_sup", "cannot attach %s: %s", EG_SHM_NAME,
                   strerror(errno));
        return 1;
    }
    eg_proc_publish(g.shm, EG_PROC_SAFETY);
    eg_safety_init(&g.safety);
    g.coid = -1;
    g.arm_seen = 0;
    g.reset_seen = 0;
    g.disarm_seen = 0;
    g.shutdown_seen = 0;
    g.retract_seen = false;

    if (eg_qnx_timer_open(&g.timer) != 0) {
        eg_qnx_log("safety_sup", "timer channel: %s", strerror(errno));
        return 1;
    }
    if (eg_qnx_timer_start(&g.timer, EG_PULSE_TICK, 1000000LL) != 0) {
        eg_qnx_log("safety_sup", "timer start: %s", strerror(errno));
        return 1;
    }
    eg_qnx_log("safety_sup", "1 kHz timer started, pid %d, disarmed",
               (int)getpid());

    pthread_t tid;
    if (pthread_create(&tid, NULL, tick_thread, NULL) != 0) {
        eg_qnx_log("safety_sup", "pthread_create: %s", strerror(errno));
        return 1;
    }

    while (!eg_qnx_stopping()) {
        sleep(1);
    }
    eg_qnx_timer_post_quit(&g.timer);
    pthread_join(tid, NULL);
    eg_qnx_timer_close(&g.timer);
    if (g.coid >= 0) {
        ConnectDetach(g.coid);
    }
    eg_shm_detach(g.shm);
    eg_qnx_log("safety_sup", "exit");
    return 0;
}
