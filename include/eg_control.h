/* 1 kHz contact-force and lateral scan controller. */
#ifndef EG_CONTROL_H
#define EG_CONTROL_H

#include "eg_common.h"

typedef struct {
    double kp;
    double ki;
    double integ;
    double integ_limit;
    double target_force_n;
    double x_target_mm;
    double x_kp;
    double x_vel_limit_mm_s;
    double prev_err_n;
    uint32_t heartbeat;
} eg_control_t;

void eg_control_init(eg_control_t *c);
void eg_control_reset(eg_control_t *c);
void eg_control_set_target_force(eg_control_t *c, double force_n);
void eg_control_set_x_target(eg_control_t *c, double x_mm);

/* Produces the command for the next 1 ms tick.  If the state is invalid
 * (stale sensor), the controller commands zero force and zero lateral
 * velocity; the independent safety supervisor will latch the safe state. */
void eg_control_step(eg_control_t *c, const eg_state_t *s, eg_cmd_t *cmd);

#endif /* EG_CONTROL_H */
