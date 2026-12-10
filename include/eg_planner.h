/* Slow, best-effort scan planner.
 *
 * This is the only component allowed to move the lateral target.  It runs at
 * 5 Hz, far below the 1 kHz control loop, and it only ever produces a target
 * position.  The controller clamps it, and the safety supervisor can retract
 * at any time regardless of what this process is doing.
 *
 * Search strategy:
 *   1. No vessel in view -> sweep across the workspace.
 *   2. Vessel visible off-centre -> step toward it (proportional).
 *   3. Vessel centred and strong -> lock and hold.
 *   4. Quality collapses -> unlock and sweep again.
 */
#ifndef EG_PLANNER_H
#define EG_PLANNER_H

#include "eg_common.h"

typedef struct {
    double x_target_mm;
    double dir;
    double last_q;
    double best_q;
    double best_x_mm;
    bool locked;
    int64_t last_step_ns;
    uint32_t scans;
    uint32_t locks;
} eg_planner_t;

void eg_planner_init(eg_planner_t *p);
void eg_planner_reset(eg_planner_t *p);

/* quality in [0,1], offset_mm is the vessel's lateral offset (positive =
 * vessel is right of the probe).  Returns the new lateral target in mm. */
double eg_planner_step(eg_planner_t *p, double quality, double offset_mm,
                       int64_t now_ns);

/* Planner step with the learned vessel-confidence second opinion.  A very low
 * confidence vetoes a template match; it cannot raise a low template score,
 * so the hand-designed detector remains the primary gate. */
double eg_planner_step_ml(eg_planner_t *p, double quality, double offset_mm,
                          double ml_confidence, int64_t now_ns);

#endif /* EG_PLANNER_H */
