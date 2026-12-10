/* EchoDock - dump training data for the learned vessel-confidence model.
 *
 * The frames come from the same eg_image_render() that runs in the host
 * simulator and on the QNX target, so the features seen by the trainer match
 * the features seen at runtime.
 *
 *   make ml-dataset
 *   ./build/host/ml_dataset 4000 > evidence/ml-vessel.csv
 */
#include "eg_image.h"
#include "eg_ml.h"
#include "eg_plant.h"

#include <stdio.h>
#include <stdlib.h>

static double rnd(uint64_t *s) {
    return eg_rng_uniform(s);
}

static double rnd_range(uint64_t *s, double lo, double hi) {
    return lo + (hi - lo) * rnd(s);
}

static void emit(const eg_frame_t *f, double lat, int label) {
    eg_ml_features_t feat;
    eg_image_features(f, lat, &feat);
    for (int i = 0; i < EG_ML_NFEAT; i++) {
        printf("%.6f,", feat.v[i]);
    }
    printf("%d\n", label);
}

int main(int argc, char **argv) {
    int frames = argc > 1 ? atoi(argv[1]) : 4000;
    uint64_t seed = argc > 2 ? strtoull(argv[2], NULL, 0) : 20261210ULL;
    if (frames < 1) {
        frames = 1;
    }

    eg_frame_t frame;
    eg_frame_init(&frame, 256, 192);
    if (!frame.px) {
        fprintf(stderr, "frame allocation failed\n");
        return 1;
    }

    printf("f0,f1,f2,f3,f4,f5,f6,f7,label\n");
    for (int i = 0; i < frames; i++) {
        eg_plant_t p;
        eg_plant_init(&p, seed + (uint64_t)i * 7919ULL);
        p.t_s = 1.0;
        p.surface_mm = 0.0;
        p.z_mm = 5.0;
        p.force_n = rnd_range(&p.rng, 4.5, 7.5);
        p.coupling = rnd_range(&p.rng, 0.35, 1.0);
        p.x_mm = 0.0;
        p.vessel_depth_mm = 26.0;
        p.vessel_radius_mm = rnd_range(&p.rng, 4.5, 7.5);

        /* 15 percent of frames have no vessel in the sector at all. */
        bool no_vessel = rnd(&p.rng) < 0.15;
        if (no_vessel) {
            double side = rnd(&p.rng) < 0.5 ? -1.0 : 1.0;
            p.vessel_x_mm = side * rnd_range(&p.rng, 22.0, 34.0);
        } else {
            p.vessel_x_mm = rnd_range(&p.rng, -13.0, 13.0);
        }

        eg_image_render(&frame, &p);

        if (!no_vessel) {
            /* Positive: centred on the true vessel, with sub-millimetre jitter. */
            double lat = p.vessel_x_mm + rnd_range(&p.rng, -0.7, 0.7);
            if (lat >= -14.5 && lat <= 14.5) {
                emit(&frame, lat, 1);
            }
        }

        /* Negatives: offset from the true vessel, and random positions. */
        for (int k = 0; k < 4; k++) {
            double lat;
            if (no_vessel) {
                lat = rnd_range(&p.rng, -13.0, 13.0);
            } else {
                double sign = (k & 1) ? 1.0 : -1.0;
                double off = rnd_range(&p.rng, 3.0, 13.0);
                lat = p.vessel_x_mm + sign * off;
                if (lat < -14.0 || lat > 14.0) {
                    lat = rnd_range(&p.rng, -13.0, 13.0);
                }
            }
            emit(&frame, lat, 0);
        }
    }

    eg_frame_free(&frame);
    return 0;
}
