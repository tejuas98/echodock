#include "eg_image.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define IMG_HALF_ANGLE (32.0 * EG_PI / 180.0)
#define IMG_MAX_DEPTH_MM 55.0
#define IMG_VESSEL_DEPTH_MM 26.0

void eg_frame_init(eg_frame_t *f, int w, int h) {
    memset(f, 0, sizeof(*f));
    f->w = w;
    f->h = h;
    f->cap = (size_t)w * (size_t)h;
    f->px = calloc(f->cap, 1);
}

void eg_frame_free(eg_frame_t *f) {
    free(f->px);
    f->px = NULL;
    f->cap = 0;
    f->w = f->h = 0;
}

static double hash01(uint32_t x, uint32_t y, uint32_t z) {
    uint32_t h = x * 374761393u + y * 668265263u + z * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (double)(h & 0x00ffffffu) / 16777215.0;
}

static double gauss(double x, double mu, double sigma) {
    double d = (x - mu) / sigma;
    return exp(-0.5 * d * d);
}

void eg_image_render(eg_frame_t *f, const eg_plant_t *p) {
    if (!f->px || f->w <= 0 || f->h <= 0) {
        return;
    }
    f->seq++;
    const double half_angle = IMG_HALF_ANGLE;
    const double max_depth = IMG_MAX_DEPTH_MM;
    const double force_shift = (EG_FORCE_TARGET_N - p->force_n) * 0.08;

    for (int py = 0; py < f->h; py++) {
        double v = (double)py / (double)(f->h - 1);
        double depth = v * max_depth;
        for (int px = 0; px < f->w; px++) {
            double u = ((double)px - (double)f->w * 0.5) /
                       ((double)f->w * 0.5);
            double angle = u * half_angle;
            double lat = p->x_mm + depth * tan(angle);
            double d = depth + force_shift;

            /* Specular boundaries: skin, fascia, muscle sheath, deep fascia. */
            double echo = 0.0;
            echo += 0.85 * gauss(d, 1.2, 0.55);
            echo += 0.35 * gauss(d, 7.5, 1.10);
            echo += 0.65 * gauss(d, 9.0, 0.70);
            echo += 0.20 * gauss(d, 18.0, 1.30);
            echo += 0.45 * gauss(d, 31.0, 0.90);

            /* Tissue speckle: deterministic per pixel and frame. */
            double speck = hash01((uint32_t)px, (uint32_t)py, f->seq);
            echo += 0.22 * speck;

            /* Vessel: dark lumen with a bright wall.  Coordinates are world
             * coordinates, so moving the probe moves the image. */
            double dx = lat - p->vessel_x_mm;
            double dy = d - p->vessel_depth_mm;
            double r = sqrt(dx * dx + dy * dy);
            if (r < p->vessel_radius_mm) {
                echo *= 0.10;
                echo += 0.02 * speck;
            }
            if (fabs(r - p->vessel_radius_mm) < 1.1) {
                echo += 0.75;
            }

            /* Coupling and depth attenuation. */
            double coupling = eg_clamp(p->coupling, 0.0, 1.0);
            echo *= exp(-d / 55.0) * (0.15 + 0.85 * coupling);

            int val = (int)(echo * 255.0);
            if (val < 0) val = 0;
            if (val > 255) val = 255;
            f->px[(size_t)py * (size_t)f->w + (size_t)px] = (uint8_t)val;
        }
    }
}

/* Bilinear sample of the image at a physical (probe-relative) position. */
static double sample_mm(const eg_frame_t *f, double lat_mm, double depth_mm) {
    if (depth_mm < 0.5 || depth_mm > IMG_MAX_DEPTH_MM) {
        return 0.0;
    }
    double u = lat_mm / (depth_mm * tan(IMG_HALF_ANGLE));
    if (u < -1.0 || u > 1.0) {
        return 0.0;
    }
    double fx = (u * 0.5 + 0.5) * (double)(f->w - 1);
    double fy = depth_mm / IMG_MAX_DEPTH_MM * (double)(f->h - 1);
    int x0 = (int)floor(fx);
    int y0 = (int)floor(fy);
    int x1 = x0 + 1 < f->w ? x0 + 1 : x0;
    int y1 = y0 + 1 < f->h ? y0 + 1 : y0;
    double tx = fx - (double)x0;
    double ty = fy - (double)y0;
    double a = f->px[(size_t)y0 * (size_t)f->w + (size_t)x0];
    double b = f->px[(size_t)y0 * (size_t)f->w + (size_t)x1];
    double c = f->px[(size_t)y1 * (size_t)f->w + (size_t)x0];
    double d = f->px[(size_t)y1 * (size_t)f->w + (size_t)x1];
    return (a * (1.0 - tx) + b * tx) * (1.0 - ty) +
           (c * (1.0 - tx) + d * tx) * ty;
}

/* Compare a dark inner disk with a bright ring around it.  Both are sampled
 * on a physical grid so the template stays circular in millimetres even
 * though the sector image is anisotropic. */
static double vessel_score(const eg_frame_t *f, double lat0_mm) {
    double inner = 0.0;
    double ring = 0.0;
    int ni = 0;
    int nr = 0;
    for (int a = 0; a < 24; a++) {
        double ang = (double)a * (2.0 * EG_PI / 24.0);
        double ca = cos(ang);
        double sa = sin(ang);
        static const double inner_r[] = {1.0, 2.0, 3.0};
        static const double ring_r[] = {5.4, 6.0, 6.6, 7.2};
        for (size_t i = 0; i < sizeof(inner_r) / sizeof(inner_r[0]); i++) {
            double r = inner_r[i];
            inner += sample_mm(f, lat0_mm + r * ca,
                               IMG_VESSEL_DEPTH_MM + r * sa);
            ni++;
        }
        for (size_t i = 0; i < sizeof(ring_r) / sizeof(ring_r[0]); i++) {
            double r = ring_r[i];
            ring += sample_mm(f, lat0_mm + r * ca,
                              IMG_VESSEL_DEPTH_MM + r * sa);
            nr++;
        }
    }
    inner /= (double)ni;
    ring /= (double)nr;
    double score = (ring - inner) / (ring + inner + 0.05);
    return eg_clamp(score, 0.0, 1.0);
}

double eg_image_quality(const eg_frame_t *f) {
    if (!f->px || f->w < 8 || f->h < 8) {
        return 0.0;
    }
    return vessel_score(f, 0.0);
}

double eg_image_vessel(const eg_frame_t *f, double *offset_mm) {
    if (offset_mm) {
        *offset_mm = 0.0;
    }
    if (!f->px || f->w < 8 || f->h < 8) {
        return 0.0;
    }
    double best = 0.0;
    double best_lat = 0.0;
    /* The sector sees about +/-16 mm at 26 mm depth. */
    for (double lat = -16.0; lat <= 16.0; lat += 1.0) {
        double s = vessel_score(f, lat);
        if (s > best) {
            best = s;
            best_lat = lat;
        }
    }
    if (best < 0.65) {
        return 0.0;
    }
    if (offset_mm) {
        *offset_mm = best_lat;
    }
    return best;
}

/* Eight features for the learned confidence model.  They describe the same
 * dark-lumen / bright-wall hypothesis as vessel_score(), but expose it as a
 * vector so a trained classifier can weigh contrast, circular symmetry,
 * gradients and background texture instead of a single hand-tuned ratio. */
void eg_image_features(const eg_frame_t *f, double lat_mm,
                       eg_ml_features_t *out) {
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (!f->px || f->w < 8 || f->h < 8) {
        return;
    }

    static const double inner_r[] = {1.0, 2.0, 3.0};
    static const double ring_r[] = {5.4, 6.0, 6.6, 7.2};
    const int nang = 24;
    double inner = 0.0;
    double ring = 0.0;
    double ring_sample[24 * 4];
    int ni = 0;
    int nr = 0;
    for (int a = 0; a < nang; a++) {
        double ang = (double)a * (2.0 * EG_PI / (double)nang);
        double ca = cos(ang);
        double sa = sin(ang);
        for (size_t i = 0; i < sizeof(inner_r) / sizeof(inner_r[0]); i++) {
            inner += sample_mm(f, lat_mm + inner_r[i] * ca,
                               IMG_VESSEL_DEPTH_MM + inner_r[i] * sa);
            ni++;
        }
        for (size_t i = 0; i < sizeof(ring_r) / sizeof(ring_r[0]); i++) {
            double s = sample_mm(f, lat_mm + ring_r[i] * ca,
                                 IMG_VESSEL_DEPTH_MM + ring_r[i] * sa);
            ring += s;
            ring_sample[nr++] = s;
        }
    }
    inner /= (double)ni;
    ring /= (double)nr;

    double ring_mean = ring;
    double ring_var = 0.0;
    for (int i = 0; i < nr; i++) {
        double d = ring_sample[i] - ring_mean;
        ring_var += d * d;
    }
    ring_var /= (double)nr;
    double ring_std = sqrt(ring_var);

    double contrast = (ring - inner) / (ring + inner + 0.05);
    double symmetry = 1.0 - eg_clamp(ring_std / (ring_mean + 1e-6), 0.0, 1.0);

    double gx = fabs(sample_mm(f, lat_mm + 1.5, IMG_VESSEL_DEPTH_MM) -
                     sample_mm(f, lat_mm - 1.5, IMG_VESSEL_DEPTH_MM));
    double gy = fabs(sample_mm(f, lat_mm, IMG_VESSEL_DEPTH_MM + 1.5) -
                     sample_mm(f, lat_mm, IMG_VESSEL_DEPTH_MM - 1.5));

    /* Background texture from four 3x3 patches around the candidate.  A real
     * vessel patch is locally smooth inside the lumen; speckle and fascial
     * layers are not. */
    double bg[4 * 9];
    int nb = 0;
    for (int k = 0; k < 4; k++) {
        double ox = (k & 1) ? 10.0 : -10.0;
        double oy = (k & 2) ? 5.0 : -5.0;
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                bg[nb++] = sample_mm(f, lat_mm + ox + (double)dx,
                                     IMG_VESSEL_DEPTH_MM + oy + (double)dy);
            }
        }
    }
    double bg_mean = 0.0;
    for (int i = 0; i < nb; i++) {
        bg_mean += bg[i];
    }
    bg_mean /= (double)nb;
    double bg_var = 0.0;
    for (int i = 0; i < nb; i++) {
        double d = bg[i] - bg_mean;
        bg_var += d * d;
    }
    bg_var /= (double)nb;

    out->v[0] = inner / 255.0;
    out->v[1] = ring / 255.0;
    out->v[2] = eg_clamp(contrast, 0.0, 1.0);
    out->v[3] = eg_clamp(symmetry, 0.0, 1.0);
    out->v[4] = gx / 255.0;
    out->v[5] = gy / 255.0;
    out->v[6] = sqrt(bg_var) / 255.0;
    out->v[7] = fabs(ring - inner) / 255.0;
}

double eg_image_vessel_ml(const eg_frame_t *f, double *offset_mm,
                          double *ml_confidence) {
    if (ml_confidence) {
        *ml_confidence = 0.0;
    }
    double offset = 0.0;
    double quality = eg_image_vessel(f, &offset);
    if (offset_mm) {
        *offset_mm = offset;
    }
    if (ml_confidence && quality > 0.0) {
        eg_ml_features_t feat;
        eg_image_features(f, offset, &feat);
        *ml_confidence = eg_ml_probability(&feat);
    }
    return quality;
}
