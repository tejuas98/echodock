/* Synthetic B-mode frame and image-derived vessel metrics.
 *
 * The phantom is deliberately simple: skin, fascia, muscle, a fluid-filled
 * vessel and deep tissue.  The point is not diagnostic realism; it is a
 * closed loop where the scan planner has to find and hold the vessel using
 * only what the probe can see.
 */
#ifndef EG_IMAGE_H
#define EG_IMAGE_H

#include "eg_common.h"
#include "eg_ml.h"
#include "eg_plant.h"

typedef struct {
    int w;
    int h;
    uint8_t *px;
    size_t cap;
    uint32_t seq;
} eg_frame_t;

void eg_frame_init(eg_frame_t *f, int w, int h);
void eg_frame_free(eg_frame_t *f);
void eg_image_render(eg_frame_t *f, const eg_plant_t *p);

/* Template score for a dark lumen with a bright wall at the centre of the
 * image (depth 26 mm).  0 = no vessel, 1 = strong match. */
double eg_image_quality(const eg_frame_t *f);

/* Search the image for the vessel.  Returns the best template score and, on
 * success, the vessel's lateral offset from the probe axis in mm (positive =
 * vessel is to the right of the probe).  Returns 0 and sets offset to 0 when
 * no vessel is visible. */
double eg_image_vessel(const eg_frame_t *f, double *offset_mm);

/* Extract the eight features used by the learned vessel-confidence model at a
 * candidate lateral position.  The feature definition is shared by the
 * training-data dumper and the runtime, so there is no train/serve skew. */
void eg_image_features(const eg_frame_t *f, double lat_mm, eg_ml_features_t *out);

/* Same search as eg_image_vessel(), plus the learned probability that the
 * best template match is a real centred vessel.  The template score remains
 * the primary detector; the model is a second opinion for the slow planner. */
double eg_image_vessel_ml(const eg_frame_t *f, double *offset_mm,
                          double *ml_confidence);

#endif /* EG_IMAGE_H */
