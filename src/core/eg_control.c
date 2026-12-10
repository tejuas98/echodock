#include "eg_control.h"

#include <string.h>

void eg_control_init(eg_control_t *c) {
    memset(c, 0, sizeof(*c));
    c->kp = 4.0;
    c->ki = 10.0;
    c->integ_limit = 8.0;
    c->target_force_n = EG_FORCE_TARGET_N;
    c->x_target_mm = 0.0;
    c->x_kp = 1.1;
    c->x_vel_limit_mm_s = 25.0;
}

void eg_control_reset(eg_control_t *c) {
    c->integ = 0.0;
    c->prev_err_n = 0.0;
    c->heartbeat = 0;
}

void eg_control_set_target_force(eg_control_t *c, double force_n) {
    c->target_force_n = eg_clamp(force_n, 0.0, EG_FORCE_MAX_N - 0.2);
}

void eg_control_set_x_target(eg_control_t *c, double x_mm) {
    c->x_target_mm = eg_clamp(x_mm, EG_X_MIN_MM + 2.0, EG_X_MAX_MM - 2.0);
}

void eg_control_step(eg_control_t *c, const eg_state_t *s, eg_cmd_t *cmd) {
    memset(cmd, 0, sizeof(*cmd));
    c->heartbeat++;

    if (!s->valid) {
        cmd->force_n = 0.0;
        cmd->x_vel_mm_s = 0.0;
        cmd->x_target_mm = c->x_target_mm;
        cmd->heartbeat = c->heartbeat;
        return;
    }

    double err = c->target_force_n - s->force_n;
    /* Do not wind up the integrator while the probe is still in free air. */
    if (s->force_n < EG_FORCE_MIN_CONTACT_N) {
        c->integ = 0.0;
    } else {
        c->integ += err * EG_DT_S;
        c->integ = eg_clamp(c->integ, -c->integ_limit, c->integ_limit);
    }

    double force_cmd = s->force_n + c->kp * err + c->ki * c->integ;
    cmd->force_n = eg_clamp(force_cmd, 0.0, EG_FORCE_MAX_N - 0.2);

    double x_err = c->x_target_mm - s->x_mm;
    cmd->x_vel_mm_s = eg_clamp(c->x_kp * x_err, -c->x_vel_limit_mm_s,
                               c->x_vel_limit_mm_s);
    cmd->x_target_mm = c->x_target_mm;
    cmd->heartbeat = c->heartbeat;
    c->prev_err_n = err;
}
