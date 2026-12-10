#include "eg_safety.h"

#include <math.h>
#include <string.h>

void eg_safety_init(eg_safety_t *s) {
    memset(s, 0, sizeof(*s));
    s->state = EG_SAFETY_DISARMED;
    s->fault = EG_FAULT_NONE;
}

static void clear_timers(eg_safety_t *s) {
    s->last_state_t_ns = 0;
    s->last_ctrl_hb = 0;
    s->last_ctrl_change_ns = 0;
    s->overforce_since_ns = 0;
    s->lost_contact_since_ns = 0;
    s->force_rate_since_ns = 0;
    s->contact_seen = false;
    s->contact_t_ns = 0;
    s->arm_t_ns = 0;
}

void eg_safety_arm(eg_safety_t *s) {
    s->armed = true;
    s->state = EG_SAFETY_OK;
    s->fault = EG_FAULT_NONE;
    s->fault_t_ns = 0;
    clear_timers(s);
}

void eg_safety_reset(eg_safety_t *s) {
    s->armed = false;
    s->state = EG_SAFETY_DISARMED;
    s->fault = EG_FAULT_NONE;
    s->fault_t_ns = 0;
    clear_timers(s);
}

static void trip(eg_safety_t *s, eg_fault_t fault, int64_t now_ns,
                 eg_safety_out_t *out) {
    if (s->state != EG_SAFETY_RETRACT) {
        s->state = EG_SAFETY_RETRACT;
        s->fault = fault;
        s->fault_t_ns = now_ns;
    }
    s->heartbeat++;
    out->state = s->state;
    out->fault = s->fault;
    out->fault_t_ns = s->fault_t_ns;
    out->heartbeat = s->heartbeat;
    out->permit = false;
}

void eg_safety_step(eg_safety_t *s, const eg_state_t *state,
                    uint32_t ctrl_heartbeat, int64_t now_ns,
                    eg_safety_out_t *out) {
    memset(out, 0, sizeof(*out));
    s->heartbeat++;

    if (!s->armed) {
        s->state = EG_SAFETY_DISARMED;
        out->state = s->state;
        out->fault = s->fault;
        out->fault_t_ns = s->fault_t_ns;
        out->heartbeat = s->heartbeat;
        out->permit = false;
        return;
    }

    if (s->state == EG_SAFETY_RETRACT) {
        out->state = s->state;
        out->fault = s->fault;
        out->fault_t_ns = s->fault_t_ns;
        out->heartbeat = s->heartbeat;
        out->permit = false;
        return;
    }

    /* Establish the clock references on the first tick after arming. */
    if (s->last_state_t_ns == 0) {
        s->last_state_t_ns = state->t_ns;
    }
    if (s->last_ctrl_change_ns == 0) {
        s->last_ctrl_change_ns = now_ns;
    }
    if (s->arm_t_ns == 0) {
        s->arm_t_ns = now_ns;
    }

    if (state->t_ns != s->last_state_t_ns) {
        s->last_state_t_ns = state->t_ns;
    } else if (now_ns - s->last_state_t_ns > EG_STALE_SENSOR_NS) {
        trip(s, EG_FAULT_STALE_SENSOR, now_ns, out);
        return;
    }

    if (ctrl_heartbeat != s->last_ctrl_hb) {
        s->last_ctrl_hb = ctrl_heartbeat;
        s->last_ctrl_change_ns = now_ns;
    } else if (now_ns - s->last_ctrl_change_ns > EG_CTRL_LOST_NS) {
        trip(s, EG_FAULT_CTRL_LOST, now_ns, out);
        return;
    }

    if (state->x_mm < EG_X_MIN_MM - 2.0 || state->x_mm > EG_X_MAX_MM + 2.0) {
        trip(s, EG_FAULT_WORKSPACE, now_ns, out);
        return;
    }

    if (state->force_n > EG_FORCE_MAX_N) {
        if (s->overforce_since_ns == 0) {
            s->overforce_since_ns = now_ns;
        } else if (now_ns - s->overforce_since_ns > EG_OVERFORCE_NS) {
            trip(s, EG_FAULT_OVERFORCE, now_ns, out);
            return;
        }
    } else {
        s->overforce_since_ns = 0;
    }

    /* A contact transient lasts a tick or two.  A real impact lasts longer. */
    if (fabs(state->force_rate_n_s) > EG_FORCE_RATE_MAX_N_S) {
        if (s->force_rate_since_ns == 0) {
            s->force_rate_since_ns = now_ns;
        } else if (now_ns - s->force_rate_since_ns > EG_FORCE_RATE_DEBOUNCE_NS) {
            trip(s, EG_FAULT_FORCE_RATE, now_ns, out);
            return;
        }
    } else {
        s->force_rate_since_ns = 0;
    }

    /* Contact supervision.  Before the first touch, the supervisor allows a
     * bounded approach window; after contact, a loss for 100 ms is a fault. */
    if (state->force_n >= EG_FORCE_MIN_CONTACT_N) {
        if (!s->contact_seen) {
            s->contact_seen = true;
            s->contact_t_ns = now_ns;
        }
        s->lost_contact_since_ns = 0;
    } else if (s->contact_seen) {
        if (s->lost_contact_since_ns == 0) {
            s->lost_contact_since_ns = now_ns;
        } else if (now_ns - s->lost_contact_since_ns > EG_LOST_CONTACT_NS) {
            trip(s, EG_FAULT_LOST_CONTACT, now_ns, out);
            return;
        }
    } else if (now_ns - s->arm_t_ns > EG_APPROACH_TIMEOUT_NS) {
        trip(s, EG_FAULT_LOST_CONTACT, now_ns, out);
        return;
    }

    s->state = EG_SAFETY_OK;
    out->state = s->state;
    out->fault = EG_FAULT_NONE;
    out->fault_t_ns = s->fault_t_ns;
    out->heartbeat = s->heartbeat;
    out->permit = true;
}

void eg_watchdog_init(eg_watchdog_t *w) {
    memset(w, 0, sizeof(*w));
}

bool eg_watchdog_step(eg_watchdog_t *w, uint32_t permit_hb, int64_t now_ns) {
    if (w->last_change_ns == 0) {
        w->last_change_ns = now_ns;
        w->last_hb = permit_hb;
        return false;
    }
    if (permit_hb != w->last_hb) {
        w->last_hb = permit_hb;
        w->last_change_ns = now_ns;
        w->tripped = false;
        return false;
    }
    if (!w->tripped && now_ns - w->last_change_ns > EG_SAFETY_WATCHDOG_NS) {
        w->tripped = true;
        return true;
    }
    return false;
}

const char *eg_fault_name(eg_fault_t fault) {
    switch (fault) {
    case EG_FAULT_NONE:
        return "none";
    case EG_FAULT_OVERFORCE:
        return "overforce";
    case EG_FAULT_STALE_SENSOR:
        return "stale-sensor";
    case EG_FAULT_CTRL_LOST:
        return "controller-lost";
    case EG_FAULT_WORKSPACE:
        return "workspace";
    case EG_FAULT_FORCE_RATE:
        return "force-rate";
    case EG_FAULT_LOST_CONTACT:
        return "lost-contact";
    case EG_FAULT_WATCHDOG:
        return "watchdog";
    case EG_FAULT_MANUAL:
        return "manual";
    default:
        return "unknown";
    }
}
