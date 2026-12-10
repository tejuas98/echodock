/* Host unit and integration tests for the EchoDock core.
 *
 * These run the exact same C files that qcc cross-compiles for QNX 8.0, so a
 * green host run is evidence that the control, safety and planner logic is
 * correct before it ever reaches the target.
 */
#include "eg_common.h"
#include "eg_control.h"
#include "eg_image.h"
#include "eg_ml.h"
#include "eg_plant.h"
#include "eg_planner.h"
#include "eg_safety.h"
#include "eg_stats.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_pass;
static int g_fail;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (cond) {                                                          \
            g_pass++;                                                        \
        } else {                                                             \
            g_fail++;                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
        }                                                                    \
    } while (0)

#define CHECK_NEAR(a, b, tol) CHECK(fabs((a) - (b)) <= (tol))

static eg_state_t make_state(int64_t t_ns, double force_n, double x_mm) {
    eg_state_t s;
    memset(&s, 0, sizeof(s));
    s.t_ns = t_ns;
    s.force_n = force_n;
    s.force_rate_n_s = 0.0;
    s.z_mm = 5.0;
    s.x_mm = x_mm;
    s.coupling = 1.0;
    s.valid = true;
    s.seq = (uint32_t)(t_ns / 1000000);
    return s;
}

static void test_clamp_lerp(void) {
    CHECK_NEAR(eg_clamp(5.0, 0.0, 3.0), 3.0, 1e-12);
    CHECK_NEAR(eg_clamp(-5.0, 0.0, 3.0), 0.0, 1e-12);
    CHECK_NEAR(eg_clamp(2.0, 0.0, 3.0), 2.0, 1e-12);
    CHECK_NEAR(eg_lerp(0.0, 10.0, 0.25), 2.5, 1e-12);
    CHECK_NEAR(eg_lerp(0.0, 10.0, 2.0), 10.0, 1e-12);
}

static void test_stats(void) {
    eg_series_t s;
    CHECK(eg_series_init(&s, 5) == 0);
    for (int i = 0; i < 5; i++) {
        eg_series_push(&s, (double)i);
    }
    CHECK(s.n == 5);
    CHECK_NEAR(eg_series_mean(&s), 2.0, 1e-12);
    CHECK_NEAR(eg_series_min(&s), 0.0, 1e-12);
    CHECK_NEAR(eg_series_max(&s), 4.0, 1e-12);
    CHECK_NEAR(eg_series_percentile(&s, 50.0), 2.0, 1e-12);
    CHECK_NEAR(eg_series_percentile(&s, 0.0), 0.0, 1e-12);
    CHECK_NEAR(eg_series_percentile(&s, 100.0), 4.0, 1e-12);
    eg_series_free(&s);
}

static void test_plant_contact(void) {
    eg_plant_t p;
    eg_cmd_t cmd;
    eg_plant_init(&p, 42);
    memset(&cmd, 0, sizeof(cmd));
    cmd.force_n = EG_FORCE_TARGET_N;
    for (int i = 0; i < 3000; i++) {
        eg_plant_step(&p, &cmd, 0.001);
    }
    CHECK(p.force_n > 4.5 && p.force_n < 8.0);
    CHECK(p.coupling > 0.6);
    CHECK(p.state.valid);
    CHECK(p.state.seq > 0);
}

static void test_control_tracking(void) {
    eg_plant_t p;
    eg_control_t c;
    eg_cmd_t cmd;
    eg_state_t state;
    eg_plant_init(&p, 7);
    eg_control_init(&c);
    memset(&cmd, 0, sizeof(cmd));
    double sum_abs = 0.0;
    int n = 0;
    for (int i = 0; i < 5000; i++) {
        if (i % 100 == 0) {
            eg_control_set_x_target(&c, 10.0);
        }
        eg_plant_step(&p, &cmd, 0.001);
        state = p.state;
        eg_control_step(&c, &state, &cmd);
        if (i > 2500) {
            sum_abs += fabs(p.force_n - EG_FORCE_TARGET_N);
            n++;
            CHECK(p.force_n < EG_FORCE_MAX_N);
        }
    }
    CHECK(n > 2000);
    CHECK(sum_abs / (double)n < 1.0);
    CHECK(p.x_mm > 5.0);
}

static int safety_step_ms(eg_safety_t *s, const eg_state_t *state,
                          uint32_t hb, int64_t t_ms, eg_safety_out_t *out) {
    eg_safety_step(s, state, hb, t_ms * 1000000LL, out);
    return (int)out->state;
}

static void test_safety_stale(void) {
    eg_safety_t s;
    eg_safety_out_t out;
    eg_state_t st;
    eg_safety_init(&s);
    eg_safety_arm(&s);
    st = make_state(1000000, 6.0, 0.0);
    safety_step_ms(&s, &st, 1, 1, &out);
    CHECK(out.permit);
    st = make_state(1000000, 6.0, 0.0); /* frozen timestamp */
    for (int t = 2; t <= 8; t++) {
        safety_step_ms(&s, &st, (uint32_t)t, t, &out);
    }
    CHECK(out.state == EG_SAFETY_RETRACT);
    CHECK(out.fault == EG_FAULT_STALE_SENSOR);
}

static void test_safety_ctrl_lost(void) {
    eg_safety_t s;
    eg_safety_out_t out;
    eg_state_t st;
    eg_safety_init(&s);
    eg_safety_arm(&s);
    for (int t = 1; t <= 10; t++) {
        st = make_state((int64_t)t * 1000000, 6.0, 0.0);
        safety_step_ms(&s, &st, 1, t, &out); /* heartbeat frozen at 1 */
    }
    CHECK(out.state == EG_SAFETY_RETRACT);
    CHECK(out.fault == EG_FAULT_CTRL_LOST);
}

static void test_safety_overforce(void) {
    eg_safety_t s;
    eg_safety_out_t out;
    eg_state_t st;
    eg_safety_init(&s);
    eg_safety_arm(&s);
    st = make_state(1000000, 6.0, 0.0);
    safety_step_ms(&s, &st, 1, 1, &out);
    for (int t = 2; t <= 10; t++) {
        st = make_state((int64_t)t * 1000000, 11.0, 0.0);
        st.force_rate_n_s = 0.0;
        safety_step_ms(&s, &st, (uint32_t)t, t, &out);
        if (out.state == EG_SAFETY_RETRACT) break;
    }
    CHECK(out.state == EG_SAFETY_RETRACT);
    CHECK(out.fault == EG_FAULT_OVERFORCE);
}

static void test_safety_workspace(void) {
    eg_safety_t s;
    eg_safety_out_t out;
    eg_state_t st;
    eg_safety_init(&s);
    eg_safety_arm(&s);
    for (int t = 1; t <= 3; t++) {
        st = make_state((int64_t)t * 1000000, 6.0, 1.0);
        safety_step_ms(&s, &st, (uint32_t)t, t, &out);
    }
    st = make_state(4000000, 6.0, 45.0);
    safety_step_ms(&s, &st, 4, 4, &out);
    CHECK(out.state == EG_SAFETY_RETRACT);
    CHECK(out.fault == EG_FAULT_WORKSPACE);
}

static void test_safety_lost_contact(void) {
    eg_safety_t s;
    eg_safety_out_t out;
    eg_state_t st;
    eg_safety_init(&s);
    eg_safety_arm(&s);
    st = make_state(1000000, 6.0, 0.0);
    safety_step_ms(&s, &st, 1, 1, &out);
    CHECK(out.permit);
    for (int t = 2; t <= 150; t++) {
        st = make_state((int64_t)t * 1000000, 0.0, 0.0);
        safety_step_ms(&s, &st, (uint32_t)t, t, &out);
        if (out.state == EG_SAFETY_RETRACT) break;
    }
    CHECK(out.state == EG_SAFETY_RETRACT);
    CHECK(out.fault == EG_FAULT_LOST_CONTACT);
}

static void test_safety_approach_timeout(void) {
    eg_safety_t s;
    eg_safety_out_t out;
    eg_state_t st;
    eg_safety_init(&s);
    eg_safety_arm(&s);
    for (int t = 1; t <= 2100; t++) {
        st = make_state((int64_t)t * 1000000, 0.0, 0.0);
        safety_step_ms(&s, &st, (uint32_t)t, t, &out);
        if (out.state == EG_SAFETY_RETRACT) break;
    }
    CHECK(out.state == EG_SAFETY_RETRACT);
    CHECK(out.fault == EG_FAULT_LOST_CONTACT);
}

static void test_watchdog(void) {
    eg_watchdog_t w;
    eg_watchdog_init(&w);
    CHECK(!eg_watchdog_step(&w, 7, 1000000));
    for (int t = 2; t <= 12; t++) {
        if (eg_watchdog_step(&w, 7, (int64_t)t * 1000000)) {
            CHECK(t >= 11);
            return;
        }
    }
    CHECK(0);
}

static void test_image_vessel(void) {
    eg_plant_t p;
    eg_frame_t f;
    eg_plant_init(&p, 3);
    eg_frame_init(&f, 256, 192);
    p.t_s = 2.0;
    p.surface_mm = 0.0;
    p.z_mm = 5.0;
    p.force_n = 6.0;
    p.coupling = 1.0;

    p.x_mm = 11.0;
    eg_image_render(&f, &p);
    double off = 0.0;
    double q = eg_image_vessel(&f, &off);
    CHECK(q > 0.65);
    CHECK(fabs(off) < 2.0);
    CHECK(eg_image_quality(&f) > 0.65);

    p.x_mm = -30.0;
    eg_image_render(&f, &p);
    q = eg_image_vessel(&f, &off);
    CHECK(q == 0.0);

    eg_frame_free(&f);
}

static void test_ml_vessel(void) {
    eg_plant_t p;
    eg_frame_t f;
    eg_plant_init(&p, 5);
    eg_frame_init(&f, 256, 192);
    p.t_s = 2.0;
    p.surface_mm = 0.0;
    p.z_mm = 5.0;
    p.force_n = 6.0;
    p.coupling = 1.0;
    p.x_mm = 11.0;
    eg_image_render(&f, &p);

    double off = 0.0;
    double ml = 0.0;
    double q = eg_image_vessel_ml(&f, &off, &ml);
    CHECK(q > 0.65);
    CHECK(fabs(off) < 2.0);
    CHECK(ml > 0.80);

    eg_ml_features_t feat;
    eg_image_features(&f, off, &feat);
    CHECK(feat.v[2] > 0.50);          /* strong ring/lumen contrast */
    CHECK(feat.v[0] < feat.v[1]);     /* dark inside, bright wall */
    CHECK(feat.v[3] > 0.30);          /* the wall is roughly circular */

    /* Ten millimetres away the patch is tissue, not a centred vessel. */
    eg_image_features(&f, off - 10.0, &feat);
    CHECK(eg_ml_probability(&feat) < 0.35);

    /* The learned score can veto a false positive, but cannot create a lock
     * on its own. */
    eg_planner_t pl;
    eg_planner_init(&pl);
    int64_t now = 1000000;
    (void)eg_planner_step_ml(&pl, 0.0, 0.0, 1.0, now);
    now += 200000000;
    (void)eg_planner_step_ml(&pl, 0.9, 0.0, 0.05, now);
    CHECK(!pl.locked);
    now += 200000000;
    (void)eg_planner_step_ml(&pl, 0.9, 0.0, 0.95, now);
    CHECK(pl.locked);

    eg_frame_free(&f);
}

static void test_planner(void) {
    eg_planner_t p;
    eg_planner_init(&p);
    int64_t now = 1000000;
    /* First call only latches the timer. */
    eg_planner_step(&p, 0.0, 0.0, now);
    double x0 = p.x_target_mm;

    /* No vessel: sweep. */
    now += 200000000;
    double x1 = eg_planner_step(&p, 0.0, 0.0, now);
    CHECK(fabs(x1 - x0) > 1.0);

    /* Vessel visible far to the right: move toward it. */
    now += 200000000;
    double x2 = eg_planner_step(&p, 0.9, 10.0, now);
    CHECK(x2 > x1);

    /* Centred: lock. */
    now += 200000000;
    eg_planner_step(&p, 0.9, 0.0, now);
    CHECK(p.locked);

    /* Vessel lost: unlock. */
    now += 200000000;
    eg_planner_step(&p, 0.0, 0.0, now);
    CHECK(!p.locked);
}

static void test_fault_names(void) {
    CHECK(strcmp(eg_fault_name(EG_FAULT_NONE), "none") == 0);
    CHECK(strcmp(eg_fault_name(EG_FAULT_OVERFORCE), "overforce") == 0);
    CHECK(strcmp(eg_fault_name(EG_FAULT_STALE_SENSOR), "stale-sensor") == 0);
    CHECK(strcmp(eg_fault_name(EG_FAULT_WATCHDOG), "watchdog") == 0);
}

int main(void) {
    test_clamp_lerp();
    test_stats();
    test_plant_contact();
    test_control_tracking();
    test_safety_stale();
    test_safety_ctrl_lost();
    test_safety_overforce();
    test_safety_workspace();
    test_safety_lost_contact();
    test_safety_approach_timeout();
    test_watchdog();
    test_image_vessel();
    test_ml_vessel();
    test_planner();
    test_fault_names();

    printf("host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
