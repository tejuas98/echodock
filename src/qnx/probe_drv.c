/* EchoDock probe driver - QNX 8.0 resource manager and 1 kHz plant.
 *
 * The driver owns the last word on motion:
 *   - it moves only while a fresh safety permit is present,
 *   - it retracts when the permit disappears or freezes for 10 ms,
 *   - it retracts when the controller heartbeat freezes for 10 ms,
 *   - it latches the safe state until an explicit operator reset.
 *
 * The simulated probe/plant runs in this process at 1 kHz.  In a physical
 * build only eg_plant_step()/eg_plant_retract() are replaced by the actuator
 * and force-sensor calls; the safety logic and the resource manager stay.
 */
#include "eg_qnx.h"

#include "eg_plant.h"

#include <sys/neutrino.h>

typedef struct {
    eg_shm_t *shm;
    eg_plant_t plant;
    eg_watchdog_t wd;
    eg_qnx_timer_t timer;
    bool have_cmd;
    eg_cmd_t last_cmd;
    uint32_t last_cmd_hb;
    int64_t last_cmd_change_ns;
    bool cmd_seen;
    bool permit_seen;
    bool latched;
    bool reset_wait_disarm;
    bool cmd_stale;
    uint32_t reset_seen;
    uint32_t disarm_seen;
    uint32_t shutdown_seen;
    int64_t expected_ns;
    bool stale_active;
    eg_state_t frozen;
    uint32_t state_seq;
    bool retracted;
} drv_t;

static drv_t g;

static void latch_fault(eg_fault_t fault, int64_t now_ns) {
    if (!g.latched) {
        g.latched = true;
        atomic_store_explicit(&g.shm->diag.driver_fault, (uint64_t)fault,
                              memory_order_relaxed);
        atomic_fetch_add_explicit(&g.shm->diag.retract_count, 1u,
                                  memory_order_relaxed);
        atomic_store_explicit(&g.shm->diag.last_retract_ns, (uint64_t)now_ns,
                              memory_order_relaxed);
        eg_qnx_log("probe_drv", "SAFE STATE latched: %s",
                   eg_fault_name(fault));
    }
    eg_plant_retract(&g.plant);
}

static void driver_tick(int64_t now_ns) {
    eg_cmd_t cmd;
    memset(&cmd, 0, sizeof(cmd));

    /* ---- latest command from the force controller ------------------ */
    if (eg_cmd_read(g.shm, &cmd)) {
        if (!g.cmd_seen || cmd.heartbeat != g.last_cmd_hb) {
            g.cmd_seen = true;
            g.last_cmd_hb = cmd.heartbeat;
            g.last_cmd_change_ns = now_ns;
            g.have_cmd = true;
            g.last_cmd = cmd;
        }
    }
    if (g.have_cmd) {
        cmd = g.last_cmd;
        if (now_ns - g.last_cmd_change_ns > 10LL * 1000 * 1000) {
            cmd.force_n = 0.0;
            cmd.x_vel_mm_s = 0.0;
            if (!g.cmd_stale) {
                g.cmd_stale = true;
                atomic_fetch_add_explicit(&g.shm->diag.cmd_watchdog_trips, 1u,
                                          memory_order_relaxed);
            }
        } else {
            g.cmd_stale = false;
        }
    }

    /* ---- independent safety decision ------------------------------- */
    eg_safety_out_t so;
    bool safety_ok = eg_safety_read(g.shm, &so);
    if (!safety_ok) {
        memset(&so, 0, sizeof(so));
        so.state = EG_SAFETY_RETRACT;
        so.fault = EG_FAULT_STALE_SENSOR;
        so.permit = false;
    }
    if (so.permit && !g.reset_wait_disarm) {
        g.permit_seen = true;
    }
    if (g.reset_wait_disarm && so.state == EG_SAFETY_DISARMED) {
        /* After a reset, ignore the old permit snapshot until the supervisor
         * has actually published the disarmed state.  Otherwise the driver
         * can re-accept a stale permit and then latch a spurious manual
         * retract when the supervisor's reset lands one tick later. */
        g.reset_wait_disarm = false;
    }

    /* The permit heartbeat is the driver's own liveness check.  It does not
     * trust the safety snapshot alone: a stopped safety process leaves the
     * snapshot readable but frozen. */
    uint32_t permit_hb = atomic_load_explicit(&g.shm->permit_hb,
                                              memory_order_acquire);
    if (eg_watchdog_step(&g.wd, permit_hb, now_ns)) {
        if (g.permit_seen) {
            atomic_fetch_add_explicit(&g.shm->diag.watchdog_trips, 1u,
                                      memory_order_relaxed);
            latch_fault(EG_FAULT_WATCHDOG, now_ns);
        }
    }

    if (g.permit_seen && !so.permit) {
        latch_fault(so.fault != EG_FAULT_NONE ? so.fault : EG_FAULT_MANUAL,
                    now_ns);
    }
    if (!g.permit_seen) {
        /* Never move before the supervisor has issued its first permit. */
        eg_plant_retract(&g.plant);
    }

    /* ---- operator requests ----------------------------------------- */
    uint32_t v;
    v = atomic_load_explicit(&g.shm->reset_seq, memory_order_acquire);
    if (v != g.reset_seen) {
        g.reset_seen = v;
        g.latched = false;
        g.permit_seen = false;
        g.reset_wait_disarm = true;
        g.cmd_stale = false;
        atomic_store_explicit(&g.shm->diag.driver_fault, EG_FAULT_NONE,
                              memory_order_relaxed);
        eg_watchdog_init(&g.wd);
        eg_plant_clear_retract(&g.plant);
        eg_qnx_log("probe_drv", "operator reset: driver latch cleared");
    }
    v = atomic_load_explicit(&g.shm->disarm_seq, memory_order_acquire);
    if (v != g.disarm_seen) {
        g.disarm_seen = v;
        g.latched = true;
        eg_plant_retract(&g.plant);
        eg_qnx_log("probe_drv", "operator disarm: safe state");
    }
    v = atomic_load_explicit(&g.shm->shutdown_seq, memory_order_acquire);
    if (v != g.shutdown_seen) {
        g.shutdown_seen = v;
        eg_qnx_stop = 1;
    }

    /* ---- fault injection ------------------------------------------- */
    eg_fi_t fi;
    memset(&fi, 0, sizeof(fi));
    (void)eg_fi_read(g.shm, &fi);

    /* ---- move the simulated hardware ------------------------------- */
    if (!g.latched && g.permit_seen && so.permit) {
        eg_plant_clear_retract(&g.plant);
    } else {
        eg_plant_retract(&g.plant);
    }
    if (!g.latched && g.permit_seen && so.permit) {
        /* Clamp a bad client; safety still sees the truth after the plant. */
        cmd.force_n = eg_clamp(cmd.force_n, 0.0, EG_FORCE_MAX_N + 2.0);
        cmd.x_vel_mm_s = eg_clamp(cmd.x_vel_mm_s, -60.0, 60.0);
    } else {
        cmd.force_n = 0.0;
        cmd.x_vel_mm_s = 0.0;
    }
    eg_plant_step(&g.plant, &cmd, 0.001);

    eg_state_t st = g.plant.state;
    st.t_ns = now_ns;
    st.seq = ++g.state_seq;

    /* A stuck sensor is a frozen timestamp, not a frozen value alone. */
    if (fi.stale_sensor) {
        if (!g.stale_active) {
            g.frozen = st;
            g.stale_active = true;
        }
        st = g.frozen;
        st.valid = true;
    } else {
        g.stale_active = false;
    }
    if (fi.freeze_force) {
        st.force_n = g.frozen.force_n;
        st.force_rate_n_s = 0.0;
    }
    if (fi.force_bias_n != 0.0) {
        st.force_n += fi.force_bias_n;
    }

    eg_state_publish(g.shm, &st);

    atomic_fetch_add_explicit(&g.shm->diag.driver_ticks, 1u,
                              memory_order_relaxed);
    eg_jitter_note(&g.shm->diag.driver_jitter_max_ns,
                   &g.shm->diag.driver_overruns, now_ns, &g.expected_ns,
                   1000000LL);
}

/* ------------------------------------------------------------------ */
/* Resource manager                                                    */
/* ------------------------------------------------------------------ */

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t io_funcs;
static iofunc_attr_t attr;

static int io_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb) {
    eg_state_t st;
    int status = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (status != EOK) {
        return status;
    }
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }
    size_t off = (size_t)ocb->offset;
    if (off >= sizeof(st)) {
        return 0;
    }
    if (!eg_state_read(g.shm, &st)) {
        return EAGAIN;
    }
    size_t n = msg->i.nbytes;
    if (n > sizeof(st) - off) {
        n = sizeof(st) - off;
    }
    if (n == 0) {
        return 0;
    }
    /* The snapshot is on the stack, so it must be written into the client's
     * reply buffer before this handler returns.  _RESMGR_PTR would send a
     * pointer to a dead stack frame. */
    if (resmgr_msgwrite(ctp, (const char *)&st + off, n, 0) != (ssize_t)n) {
        return EFAULT;
    }
    ocb->offset += (off_t)n;
    return _RESMGR_NPARTS(0);
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg,
                     iofunc_ocb_t *ocb) {
    int rc = iofunc_devctl_default(ctp, msg, ocb);
    if (rc != _RESMGR_DEFAULT) {
        return rc;
    }

    void *data = _DEVCTL_DATA(msg->i);
    size_t in = msg->i.nbytes;
    size_t out = 0;

    switch (msg->i.dcmd) {
    case EG_DEVCTL_GET_STATE: {
        if (in < sizeof(eg_state_t)) {
            return EINVAL;
        }
        eg_state_t st;
        if (!eg_state_read(g.shm, &st)) {
            return EAGAIN;
        }
        memcpy(data, &st, sizeof(st));
        out = sizeof(st);
        break;
    }
    case EG_DEVCTL_GET_SAFETY: {
        if (in < sizeof(eg_safety_out_t)) {
            return EINVAL;
        }
        eg_safety_out_t so;
        if (!eg_safety_read(g.shm, &so)) {
            return EAGAIN;
        }
        memcpy(data, &so, sizeof(so));
        out = sizeof(so);
        break;
    }
    case EG_DEVCTL_GET_PLAN: {
        if (in < sizeof(eg_plan_t)) {
            return EINVAL;
        }
        eg_plan_t p;
        eg_plan_read(g.shm, &p);
        memcpy(data, &p, sizeof(p));
        out = sizeof(p);
        break;
    }
    case EG_DEVCTL_GET_DIAG: {
        if (in < sizeof(eg_diag_snapshot_t)) {
            return EINVAL;
        }
        eg_diag_snapshot_t d;
        eg_diag_snapshot(g.shm, &d);
        memcpy(data, &d, sizeof(d));
        out = sizeof(d);
        break;
    }
    case EG_DEVCTL_SET_CMD: {
        if (in != sizeof(eg_cmd_t)) {
            return EINVAL;
        }
        eg_cmd_t cmd;
        memcpy(&cmd, data, sizeof(cmd));
        eg_cmd_publish(g.shm, &cmd);
        break;
    }
    case EG_DEVCTL_ARM:
        eg_request(&g.shm->arm_seq);
        break;
    case EG_DEVCTL_DISARM:
        eg_request(&g.shm->disarm_seq);
        break;
    case EG_DEVCTL_RESET:
        eg_request(&g.shm->reset_seq);
        break;
    case EG_DEVCTL_FAULT: {
        if (in != sizeof(eg_fi_t)) {
            return EINVAL;
        }
        eg_fi_t fi;
        memcpy(&fi, data, sizeof(fi));
        eg_fi_publish(g.shm, &fi);
        break;
    }
    case EG_DEVCTL_CLEAR_FAULT: {
        eg_fi_t fi;
        memset(&fi, 0, sizeof(fi));
        eg_fi_publish(g.shm, &fi);
        break;
    }
    case EG_DEVCTL_SHUTDOWN:
        eg_request(&g.shm->shutdown_seq);
        /* This handler runs on the dispatch thread.  Setting the flag here
         * lets the dispatch loop exit as soon as the reply is sent. */
        eg_qnx_stop = 1;
        break;
    default:
        return ENOTTY;
    }

    msg->o.ret_val = EOK;
    msg->o.nbytes = (uint32_t)out;
    return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o) + out);
}

static void *tick_thread(void *arg) {
    (void)arg;
    eg_qnx_rt(EG_PRIO_DRIVER, true);
    eg_qnx_log("probe_drv", "tick thread running at priority %d",
               EG_PRIO_DRIVER);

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
        if (pulse.code == EG_PULSE_SAFETY_FAULT) {
            latch_fault((eg_fault_t)pulse.value.sival_int, eg_now_ns());
        } else if (pulse.code == EG_PULSE_TICK) {
            driver_tick(eg_now_ns());
        }
    }
    eg_qnx_log("probe_drv", "tick thread stopped");
    return NULL;
}

static int start_resource_manager(void) {
    /* Own the channel so the signal handler has a coid to wake dispatch_block
     * with.  A resource manager channel must be public and must ask for the
     * UNBLOCK and DISCONNECT pulses. */
    int chid = ChannelCreate(_NTO_CHF_UNBLOCK | _NTO_CHF_DISCONNECT);
    if (chid < 0) {
        eg_qnx_log("probe_drv", "ChannelCreate: %s", strerror(errno));
        return -1;
    }

    dispatch_t *dpp = dispatch_create_channel(chid, 0);
    if (!dpp) {
        eg_qnx_log("probe_drv", "dispatch_create_channel: %s",
                   strerror(errno));
        ChannelDestroy(chid);
        return -1;
    }

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 1;
    rattr.msg_max_size = 4096;

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs,
                     _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = io_read;
    io_funcs.devctl = io_devctl;
    iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, NULL);

    (void)mkdir("/dev/echodock", 0777);

    int id = resmgr_attach(dpp, &rattr, EG_DEV_PATH, _FTYPE_ANY, 0,
                           &connect_funcs, &io_funcs, &attr);
    if (id == -1) {
        eg_qnx_log("probe_drv", "resmgr_attach %s: %s", EG_DEV_PATH,
                   strerror(errno));
        dispatch_destroy(dpp);
        return -1;
    }

    eg_qnx_log("probe_drv", "resource manager attached at %s", EG_DEV_PATH);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (!ctp) {
        eg_qnx_log("probe_drv", "dispatch_context_alloc: %s", strerror(errno));
        dispatch_destroy(dpp);
        return -1;
    }

    int wake = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (wake < 0) {
        eg_qnx_log("probe_drv", "warning: no signal wake connection: %s",
                   strerror(errno));
    } else {
        eg_qnx_wake_coid = wake;
    }

    while (!eg_qnx_stopping()) {
        ctp = dispatch_block(ctp);
        if (!ctp) {
            if (eg_qnx_stopping() || errno == EINTR) {
                break;
            }
            eg_qnx_log("probe_drv", "dispatch_block: %s", strerror(errno));
            break;
        }
        dispatch_handler(ctp);
    }

    if (eg_qnx_wake_coid >= 0) {
        ConnectDetach(eg_qnx_wake_coid);
        eg_qnx_wake_coid = -1;
    }
    /* dispatch_destroy() also closes the channel passed to
     * dispatch_create_channel(). */
    dispatch_destroy(dpp);
    eg_qnx_log("probe_drv", "resource manager stopped");
    return 0;
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    eg_qnx_install_signals();
    eg_qnx_rt(EG_PRIO_DRIVER - 20, true);

    g.shm = eg_shm_create();
    if (!g.shm) {
        eg_qnx_log("probe_drv", "cannot create %s: %s", EG_SHM_NAME,
                   strerror(errno));
        return 1;
    }
    eg_proc_publish(g.shm, EG_PROC_DRIVER);
    atomic_store_explicit(&g.shm->driver_chid, 0, memory_order_relaxed);
    g.permit_seen = false;
    g.latched = false;

    eg_phantom_t phantom = {.vessel_x_mm = 11.0,
                            .vessel_depth_mm = 26.0,
                            .vessel_radius_mm = 6.0};
    eg_phantom_write(g.shm, &phantom);

    eg_plant_init(&g.plant, 0x12345678ULL);
    eg_watchdog_init(&g.wd);
    /* Public because safety_sup connects to this channel to deliver its
     * asynchronous TRIP pulse. */
    if (eg_qnx_timer_open_flags(&g.timer, _NTO_CHF_UNBLOCK) != 0) {
        eg_qnx_log("probe_drv", "timer channel: %s", strerror(errno));
        return 1;
    }
    atomic_store_explicit(&g.shm->driver_chid, g.timer.chid,
                          memory_order_release);
    if (eg_qnx_timer_start(&g.timer, EG_PULSE_TICK, 1000000LL) != 0) {
        eg_qnx_log("probe_drv", "timer start: %s", strerror(errno));
        return 1;
    }
    eg_qnx_log("probe_drv", "1 kHz timer started, pid %d", (int)getpid());

    pthread_t tid;
    if (pthread_create(&tid, NULL, tick_thread, NULL) != 0) {
        eg_qnx_log("probe_drv", "pthread_create: %s", strerror(errno));
        return 1;
    }

    int rc = start_resource_manager();

    eg_qnx_stop = 1;
    eg_qnx_timer_post_quit(&g.timer);
    pthread_join(tid, NULL);
    eg_qnx_timer_close(&g.timer);
    eg_shm_destroy();
    eg_qnx_log("probe_drv", "exit %d", rc);
    return rc == 0 ? 0 : 1;
}
