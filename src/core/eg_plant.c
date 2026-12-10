#include "eg_plant.h"

#include <math.h>
#include <string.h>

void eg_plant_init(eg_plant_t *p, uint64_t seed) {
    memset(p, 0, sizeof(*p));
    p->k_n_per_mm = 1.2;
    p->c_ns_per_mm = 0.15;
    p->breath_amp_mm = 2.0;
    p->breath_hz = 0.25;
    p->breath_phase = 0.0;
    p->max_z_vel_mm_s = 35.0;
    p->max_x_vel_mm_s = 30.0;
    p->noise_n = 0.04;
    p->vessel_x_mm = 11.0;
    p->vessel_depth_mm = 26.0;
    p->vessel_radius_mm = 6.0;
    p->rng = seed ? seed : 0x9e3779b97f4a7c15ULL;
    p->prev_force_n = 0.0;
    eg_plant_reset(p);
}

void eg_plant_reset(eg_plant_t *p) {
    p->t_s = 0.0;
    p->z_mm = -6.0;
    p->z_vel_mm_s = 0.0;
    p->x_mm = -22.0;
    p->x_vel_mm_s = 0.0;
    p->force_n = 0.0;
    p->prev_force_n = 0.0;
    p->surface_mm = 0.0;
    p->surface_vel_mm_s = 0.0;
    p->coupling = 0.0;
    p->quality = 0.0;
    p->retracted = false;
    p->sensor_frozen = false;
    memset(&p->frozen_state, 0, sizeof(p->frozen_state));
    memset(&p->state, 0, sizeof(p->state));
}

static double plant_surface(const eg_plant_t *p, double t_s) {
    return p->breath_amp_mm * sin(2.0 * EG_PI * p->breath_hz * t_s + p->breath_phase);
}

static double plant_surface_vel(const eg_plant_t *p, double t_s) {
    return p->breath_amp_mm * 2.0 * EG_PI * p->breath_hz *
           cos(2.0 * EG_PI * p->breath_hz * t_s + p->breath_phase);
}

void eg_plant_step(eg_plant_t *p, const eg_cmd_t *cmd, double dt) {
    if (dt <= 0.0) {
        return;
    }

    p->t_s += dt;
    p->surface_mm = plant_surface(p, p->t_s);
    p->surface_vel_mm_s = plant_surface_vel(p, p->t_s);

    double z_target;
    if (p->retracted) {
        z_target = -EG_RETRACT_SPEED_MM_S;
    } else {
        /* Admittance actuator: force error produces a velocity. */
        z_target = (cmd->force_n - p->force_n) * 2.0;
        z_target = eg_clamp(z_target, -p->max_z_vel_mm_s, p->max_z_vel_mm_s);
    }
    p->z_vel_mm_s += (z_target - p->z_vel_mm_s) * eg_clamp(dt / 0.008, 0.0, 1.0);
    p->z_mm += p->z_vel_mm_s * dt;
    p->z_mm = eg_clamp(p->z_mm, EG_Z_MIN_MM, EG_Z_MAX_MM);

    double x_target = eg_clamp(cmd->x_vel_mm_s, -p->max_x_vel_mm_s, p->max_x_vel_mm_s);
    p->x_vel_mm_s += (x_target - p->x_vel_mm_s) * eg_clamp(dt / 0.020, 0.0, 1.0);
    p->x_mm += p->x_vel_mm_s * dt;
    p->x_mm = eg_clamp(p->x_mm, EG_X_MIN_MM, EG_X_MAX_MM);

    double penetration = p->z_mm - p->surface_mm;
    double force;
    if (penetration > 0.0) {
        double tissue_vel = p->z_vel_mm_s - p->surface_vel_mm_s;
        if (tissue_vel < 0.0) {
            tissue_vel = 0.0;
        }
        force = p->k_n_per_mm * penetration + p->c_ns_per_mm * tissue_vel;
    } else {
        force = 0.0;
    }
    if (force < 0.0) {
        force = 0.0;
    }
    force += p->noise_n * eg_rng_signed(&p->rng);

    p->prev_force_n = p->force_n;
    p->force_n = force;
    if (p->retracted && force <= 0.02 &&
        p->z_mm > p->surface_mm + 2.0) {
        p->z_vel_mm_s = 0.0;
    }

    p->coupling = eg_clamp(force / 2.0, 0.0, 1.0);
    p->quality = exp(-pow((p->x_mm - p->vessel_x_mm) / 14.0, 2.0)) * p->coupling;

    eg_state_t s;
    memset(&s, 0, sizeof(s));
    s.t_ns = eg_s_to_ns(p->t_s);
    s.force_n = p->force_n;
    s.force_rate_n_s = (p->force_n - p->prev_force_n) / dt;
    s.z_mm = p->z_mm;
    s.z_vel_mm_s = p->z_vel_mm_s;
    s.x_mm = p->x_mm;
    s.x_vel_mm_s = p->x_vel_mm_s;
    s.surface_mm = p->surface_mm;
    s.coupling = p->coupling;
    s.valid = true;
    s.seq = p->state.seq + 1;

    if (p->sensor_frozen) {
        /* A stuck driver keeps returning the last good sample. */
        p->frozen_state.seq = p->state.seq;
        p->state = p->frozen_state;
    } else {
        p->state = s;
    }
}

void eg_plant_retract(eg_plant_t *p) {
    p->retracted = true;
}

void eg_plant_clear_retract(eg_plant_t *p) {
    p->retracted = false;
}

void eg_plant_freeze_sensor(eg_plant_t *p) {
    if (!p->sensor_frozen) {
        p->frozen_state = p->state;
        p->frozen_state.valid = true;
        p->sensor_frozen = true;
    }
}

void eg_plant_unfreeze_sensor(eg_plant_t *p) {
    p->sensor_frozen = false;
}

double eg_plant_quality(const eg_plant_t *p) {
    return p->quality;
}
