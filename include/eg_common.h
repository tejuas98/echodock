/* EchoDock - shared types and small helpers.
 *
 * The control, plant and safety code in src/core is plain C11 so it can be
 * built and tested on a normal desktop and then cross-compiled with qcc for
 * QNX 8.0.  Nothing in this header depends on QNX.
 */
#ifndef EG_COMMON_H
#define EG_COMMON_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>

#define EG_PI 3.14159265358979323846
#define EG_HZ 1000
#define EG_DT_S (1.0 / (double)EG_HZ)

/* Mechanical / clinical envelope.  These are deliberately conservative
 * research-prototype values, not a clinical prescription. */
#define EG_FORCE_TARGET_N 6.0
#define EG_FORCE_MAX_N 10.0
#define EG_FORCE_MIN_CONTACT_N 0.5
#define EG_FORCE_RATE_MAX_N_S 250.0
#define EG_X_MIN_MM (-40.0)
#define EG_X_MAX_MM 40.0
#define EG_Z_MIN_MM (-10.0)
#define EG_Z_MAX_MM 20.0

/* Timing budget.  qnx_target runs at 1 kHz with a 1 ms period. */
#define EG_STALE_SENSOR_NS (5LL * 1000 * 1000)
#define EG_CTRL_LOST_NS (6LL * 1000 * 1000)
#define EG_SAFETY_WATCHDOG_NS (10LL * 1000 * 1000)
#define EG_OVERFORCE_NS (2LL * 1000 * 1000)
#define EG_FORCE_RATE_DEBOUNCE_NS (5LL * 1000 * 1000)
#define EG_LOST_CONTACT_NS (100LL * 1000 * 1000)
#define EG_APPROACH_TIMEOUT_NS (2000LL * 1000 * 1000)
#define EG_RETRACT_SPEED_MM_S 60.0

typedef enum {
    EG_FAULT_NONE = 0,
    EG_FAULT_OVERFORCE = 1,
    EG_FAULT_STALE_SENSOR = 2,
    EG_FAULT_CTRL_LOST = 3,
    EG_FAULT_WORKSPACE = 4,
    EG_FAULT_FORCE_RATE = 5,
    EG_FAULT_LOST_CONTACT = 6,
    EG_FAULT_WATCHDOG = 7,
    EG_FAULT_MANUAL = 8
} eg_fault_t;

typedef enum {
    EG_SAFETY_OK = 0,      /* armed, permit issued */
    EG_SAFETY_RETRACT = 1, /* safe state: probe lifted, latched */
    EG_SAFETY_DISARMED = 2 /* not yet armed, no motion permitted */
} eg_safety_state_t;

/* One sample from the probe driver.  t_ns is the driver's monotonic
 * timestamp.  A consumer must treat an unchanging t_ns as stale data. */
typedef struct {
    int64_t t_ns;
    double force_n;
    double force_rate_n_s;
    double z_mm;
    double z_vel_mm_s;
    double x_mm;
    double x_vel_mm_s;
    double surface_mm;
    double coupling; /* 0..1, acoustic coupling inferred from contact */
    bool valid;
    uint32_t seq;
} eg_state_t;

/* One command from the force controller to the probe driver. */
typedef struct {
    double force_n;      /* desired contact force, N */
    double x_vel_mm_s;   /* desired lateral velocity, mm/s */
    double x_target_mm;  /* used by the scan planner / telemetry */
    uint32_t heartbeat;
} eg_cmd_t;

/* Independent safety channel.  permit is consumed by the driver's
 * watchdog: no fresh permit means retract, even if the safety process died. */
typedef struct {
    eg_safety_state_t state;
    eg_fault_t fault;
    int64_t fault_t_ns;
    uint32_t heartbeat;
    bool permit;
} eg_safety_out_t;

static inline double eg_clamp(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline double eg_lerp(double a, double b, double t) {
    return a + (b - a) * eg_clamp(t, 0.0, 1.0);
}

static inline int64_t eg_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static inline double eg_ns_to_s(int64_t ns) {
    return (double)ns / 1e9;
}

static inline int64_t eg_s_to_ns(double s) {
    return (int64_t)(s * 1e9);
}

/* Deterministic 64-bit xorshift; used for sensor noise and synthetic
 * speckle so host tests and target runs are reproducible. */
static inline uint64_t eg_rng_next(uint64_t *s) {
    uint64_t x = *s;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *s = x;
    return x;
}

static inline double eg_rng_uniform(uint64_t *s) {
    return (double)(eg_rng_next(s) >> 11) / 9007199254740992.0;
}

static inline double eg_rng_signed(uint64_t *s) {
    return eg_rng_uniform(s) * 2.0 - 1.0;
}

#endif /* EG_COMMON_H */
