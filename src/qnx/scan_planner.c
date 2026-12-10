/* EchoDock vessel-search planner - 5 Hz, best effort.
 *
 * It renders a synthetic B-mode frame from the latest probe pose (the QNX
 * stand-in for the ultrasound front end), runs the classical vessel template
 * matcher on pixels only, and publishes a lateral target.  It has no path to
 * the actuator: the force controller is the only writer of commands, and the
 * safety supervisor can retract regardless.
 */
#include "eg_qnx.h"

#include "eg_image.h"
#include "eg_planner.h"
#include "eg_plant.h"

#include <math.h>

typedef struct {
    eg_shm_t *shm;
    eg_planner_t planner;
    eg_frame_t frame;
    uint32_t reset_seen;
    uint32_t shutdown_seen;
    bool was_locked;
} planner_proc_t;

static planner_proc_t g;

static void planner_once(int64_t now_ns) {
    eg_state_t st;
    if (!eg_state_read(g.shm, &st)) {
        return;
    }

    /* The phantom geometry is simulation-only.  The planner sees the rendered
     * pixels, never this struct. */
    eg_phantom_t phantom;
    eg_phantom_read(g.shm, &phantom);
    eg_plant_t ghost;
    eg_plant_init(&ghost, 1);
    ghost.x_mm = st.x_mm;
    ghost.z_mm = st.z_mm;
    ghost.force_n = st.force_n;
    ghost.coupling = st.coupling;
    ghost.vessel_x_mm = phantom.vessel_x_mm;
    ghost.vessel_depth_mm = phantom.vessel_depth_mm;
    ghost.vessel_radius_mm = phantom.vessel_radius_mm;
    double d = (ghost.x_mm - ghost.vessel_x_mm) / 14.0;
    ghost.quality = exp(-d * d) * eg_clamp(ghost.coupling, 0.0, 1.0);

    eg_image_render(&g.frame, &ghost);
    double offset = 0.0;
    double ml_confidence = 0.0;
    double quality = eg_image_vessel_ml(&g.frame, &offset, &ml_confidence);
    double x_target = eg_planner_step_ml(&g.planner, quality, offset,
                                         ml_confidence, now_ns);

    eg_plan_t plan;
    memset(&plan, 0, sizeof(plan));
    plan.x_target_mm = x_target;
    plan.quality = quality;
    plan.ml_confidence = ml_confidence;
    plan.offset_mm = offset;
    plan.truth_x_mm = ghost.x_mm;
    plan.truth_quality = ghost.quality;
    plan.locked = g.planner.locked;
    plan.scans = g.planner.scans;
    plan.locks = g.planner.locks;
    eg_plan_write(g.shm, &plan);

    if (plan.locked != g.was_locked) {
        g.was_locked = plan.locked;
        eg_qnx_log("scan_planner",
                   "%s at x=%.2f mm, image q=%.2f, ml=%.2f, offset=%.2f",
                   plan.locked ? "LOCKED" : "unlocked", ghost.x_mm, quality,
                   ml_confidence, offset);
    }

    atomic_fetch_add_explicit(&g.shm->diag.planner_ticks, 1u,
                              memory_order_relaxed);
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    eg_qnx_install_signals();
    eg_qnx_rt(EG_PRIO_PLANNER, false);

    g.shm = eg_shm_attach(5000);
    if (!g.shm) {
        eg_qnx_log("scan_planner", "cannot attach %s: %s", EG_SHM_NAME,
                   strerror(errno));
        return 1;
    }
    eg_proc_publish(g.shm, EG_PROC_PLANNER);
    eg_planner_init(&g.planner);
    eg_frame_init(&g.frame, 256, 192);
    if (!g.frame.px) {
        eg_qnx_log("scan_planner", "frame allocation failed");
        return 1;
    }

    eg_qnx_log("scan_planner", "5 Hz planner running, pid %d", (int)getpid());

    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);

    while (!eg_qnx_stopping()) {
        uint32_t v;
        v = atomic_load_explicit(&g.shm->reset_seq, memory_order_acquire);
        if (v != g.reset_seen) {
            g.reset_seen = v;
            eg_planner_reset(&g.planner);
            g.was_locked = false;
            eg_qnx_log("scan_planner", "reset: search restarted");
        }
        v = atomic_load_explicit(&g.shm->shutdown_seq, memory_order_acquire);
        if (v != g.shutdown_seen) {
            g.shutdown_seen = v;
            eg_qnx_stop = 1;
        }
        if (eg_qnx_stopping()) {
            break;
        }

        planner_once(eg_now_ns());

        next.tv_nsec += 200000000L;
        while (next.tv_nsec >= 1000000000L) {
            next.tv_nsec -= 1000000000L;
            next.tv_sec++;
        }
        int rc = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        if (rc != 0 && rc != EINTR) {
            eg_qnx_log("scan_planner", "clock_nanosleep: %s", strerror(rc));
            break;
        }
    }

    eg_frame_free(&g.frame);
    eg_qnx_log("scan_planner", "exit");
    return 0;
}
