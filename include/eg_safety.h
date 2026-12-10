/* Independent safety supervisor and driver-side permit watchdog.
 *
 * The supervisor is deliberately not part of the control loop.  It has its
 * own 1 kHz timer, its own copy of the last good sample, and its own path to
 * the probe driver.  The driver will only move when a fresh permit heartbeat
 * arrives; if this process dies, the driver retracts by itself.
 */
#ifndef EG_SAFETY_H
#define EG_SAFETY_H

#include "eg_common.h"

typedef struct {
    bool armed;
    eg_safety_state_t state;
    eg_fault_t fault;
    int64_t fault_t_ns;
    int64_t last_state_t_ns;
    uint32_t last_ctrl_hb;
    int64_t last_ctrl_change_ns;
    int64_t overforce_since_ns;
    int64_t lost_contact_since_ns;
    int64_t force_rate_since_ns;
    int64_t contact_t_ns;
    int64_t arm_t_ns;
    bool contact_seen;
    uint32_t heartbeat;
} eg_safety_t;

typedef struct {
    uint32_t last_hb;
    int64_t last_change_ns;
    bool tripped;
} eg_watchdog_t;

void eg_safety_init(eg_safety_t *s);
void eg_safety_arm(eg_safety_t *s);
void eg_safety_reset(eg_safety_t *s);

/* Returns the safety decision for this tick.  now_ns must be monotonic and
 * must not go backwards. */
void eg_safety_step(eg_safety_t *s, const eg_state_t *state,
                    uint32_t ctrl_heartbeat, int64_t now_ns,
                    eg_safety_out_t *out);

void eg_watchdog_init(eg_watchdog_t *w);
/* Returns true on the tick the permit disappears for longer than
 * EG_SAFETY_WATCHDOG_NS.  The driver must then retract immediately. */
bool eg_watchdog_step(eg_watchdog_t *w, uint32_t permit_hb, int64_t now_ns);

const char *eg_fault_name(eg_fault_t fault);

#endif /* EG_SAFETY_H */
