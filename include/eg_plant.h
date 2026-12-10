/* Simulated ultrasound probe, tissue and breathing motion.
 *
 * This is the "hardware" used by the host tests and by the QNX probe driver.
 * It is intentionally a simple, explainable model:
 *   - the probe is velocity-controlled in z and x,
 *   - tissue is a spring-damper contact,
 *   - the patient breathes as a slow sinusoid,
 *   - image quality is best when the probe is over the vessel and coupled.
 */
#ifndef EG_PLANT_H
#define EG_PLANT_H

#include "eg_common.h"

typedef struct {
    /* tissue / actuator parameters */
    double k_n_per_mm;
    double c_ns_per_mm;
    double breath_amp_mm;
    double breath_hz;
    double breath_phase;
    double max_z_vel_mm_s;
    double max_x_vel_mm_s;
    double noise_n;

    /* geometry */
    double vessel_x_mm;
    double vessel_depth_mm;
    double vessel_radius_mm;

    /* dynamic state */
    double t_s;
    double z_mm;
    double z_vel_mm_s;
    double x_mm;
    double x_vel_mm_s;
    double force_n;
    double prev_force_n;
    double surface_mm;
    double surface_vel_mm_s;
    double coupling;
    double quality;
    bool retracted;
    bool sensor_frozen;
    eg_state_t frozen_state;
    uint64_t rng;
    eg_state_t state;
} eg_plant_t;

void eg_plant_init(eg_plant_t *p, uint64_t seed);
void eg_plant_reset(eg_plant_t *p);

/* Advance the plant by dt with the given command. */
void eg_plant_step(eg_plant_t *p, const eg_cmd_t *cmd, double dt);

/* Safe state: lift the probe until contact is lost, then stay there. */
void eg_plant_retract(eg_plant_t *p);
void eg_plant_clear_retract(eg_plant_t *p);

/* Fault injection: freeze the exported sensor sample while the plant
 * continues to move underneath. */
void eg_plant_freeze_sensor(eg_plant_t *p);
void eg_plant_unfreeze_sensor(eg_plant_t *p);

/* Ground-truth quality used by the scan planner's hill climb.  The real
 * QNX planner also computes a quality score from the rendered frame; this
 * value is kept separate so tests can distinguish the two. */
double eg_plant_quality(const eg_plant_t *p);

#endif /* EG_PLANT_H */
