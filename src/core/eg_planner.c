#include "eg_planner.h"

#include <math.h>
#include <string.h>

#define SCAN_STEP_MM 3.0
#define SCAN_INTERVAL_NS (150LL * 1000 * 1000)
#define DETECT_QUALITY 0.70
#define LOCK_QUALITY 0.80
#define LOCK_OFFSET_MM 2.5
#define LOSE_QUALITY 0.60

void eg_planner_init(eg_planner_t *p) {
    memset(p, 0, sizeof(*p));
    p->x_target_mm = EG_X_MIN_MM + 3.0;
    p->dir = 1.0;
    p->last_q = 0.0;
    p->best_q = 0.0;
    p->best_x_mm = p->x_target_mm;
    p->locked = false;
    p->last_step_ns = 0;
    p->scans = 0;
    p->locks = 0;
}

void eg_planner_reset(eg_planner_t *p) {
    eg_planner_init(p);
}

double eg_planner_step(eg_planner_t *p, double quality, double offset_mm,
                       int64_t now_ns) {
    if (p->last_step_ns == 0) {
        p->last_step_ns = now_ns;
        return p->x_target_mm;
    }
    if (now_ns - p->last_step_ns < SCAN_INTERVAL_NS) {
        return p->x_target_mm;
    }
    p->last_step_ns = now_ns;
    p->scans++;

    if (quality > p->best_q) {
        p->best_q = quality;
        p->best_x_mm = p->x_target_mm;
    }

    if (p->locked) {
        if (quality < LOSE_QUALITY) {
            p->locked = false;
            p->dir = (p->x_target_mm < p->best_x_mm) ? 1.0 : -1.0;
        } else {
            /* Hold the vessel under the probe with small corrections. */
            p->x_target_mm = eg_clamp(p->x_target_mm +
                                          eg_clamp(offset_mm, -1.5, 1.5) * 0.5,
                                      EG_X_MIN_MM + 3.0, EG_X_MAX_MM - 3.0);
        }
        return p->x_target_mm;
    }

    if (quality >= LOCK_QUALITY && fabs(offset_mm) <= LOCK_OFFSET_MM) {
        p->locked = true;
        p->locks++;
        p->x_target_mm = eg_clamp(p->x_target_mm + offset_mm * 0.5,
                                  EG_X_MIN_MM + 3.0, EG_X_MAX_MM - 3.0);
        return p->x_target_mm;
    }

    if (quality >= DETECT_QUALITY) {
        /* Vessel is somewhere in the sector: move toward it. */
        p->x_target_mm = eg_clamp(p->x_target_mm +
                                      eg_clamp(offset_mm, -7.0, 7.0) * 0.65,
                                  EG_X_MIN_MM + 3.0, EG_X_MAX_MM - 3.0);
        return p->x_target_mm;
    }

    /* Nothing in view: sweep the workspace until the vessel appears. */
    p->x_target_mm += p->dir * SCAN_STEP_MM;
    if (p->x_target_mm >= EG_X_MAX_MM - 3.0) {
        p->x_target_mm = EG_X_MAX_MM - 3.0;
        p->dir = -1.0;
    } else if (p->x_target_mm <= EG_X_MIN_MM + 3.0) {
        p->x_target_mm = EG_X_MIN_MM + 3.0;
        p->dir = 1.0;
    }
    p->last_q = quality;
    return p->x_target_mm;
}

double eg_planner_step_ml(eg_planner_t *p, double quality, double offset_mm,
                          double ml_confidence, int64_t now_ns) {
    /* The model only removes an obvious false positive.  A low learned score
     * cannot create a lock, and a high score cannot rescue a weak template
     * match: the deterministic detector stays in charge. */
    if (ml_confidence < 0.20) {
        quality = 0.0;
    }
    return eg_planner_step(p, quality, offset_mm, now_ns);
}
