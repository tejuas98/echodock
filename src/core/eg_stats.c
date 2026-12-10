#include "eg_stats.h"
#include "eg_common.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

int eg_series_init(eg_series_t *s, size_t cap) {
    memset(s, 0, sizeof(*s));
    if (cap == 0) {
        return -1;
    }
    s->v = calloc(cap, sizeof(double));
    if (!s->v) {
        return -1;
    }
    s->cap = cap;
    s->n = 0;
    return 0;
}

void eg_series_free(eg_series_t *s) {
    free(s->v);
    memset(s, 0, sizeof(*s));
}

void eg_series_reset(eg_series_t *s) {
    s->n = 0;
}

void eg_series_push(eg_series_t *s, double value) {
    if (s->n < s->cap) {
        s->v[s->n++] = value;
    }
}

double eg_series_mean(const eg_series_t *s) {
    if (s->n == 0) {
        return 0.0;
    }
    double sum = 0.0;
    for (size_t i = 0; i < s->n; i++) {
        sum += s->v[i];
    }
    return sum / (double)s->n;
}

double eg_series_min(const eg_series_t *s) {
    if (s->n == 0) {
        return 0.0;
    }
    double v = s->v[0];
    for (size_t i = 1; i < s->n; i++) {
        if (s->v[i] < v) {
            v = s->v[i];
        }
    }
    return v;
}

double eg_series_max(const eg_series_t *s) {
    if (s->n == 0) {
        return 0.0;
    }
    double v = s->v[0];
    for (size_t i = 1; i < s->n; i++) {
        if (s->v[i] > v) {
            v = s->v[i];
        }
    }
    return v;
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

double eg_series_percentile(const eg_series_t *s, double p) {
    if (s->n == 0) {
        return 0.0;
    }
    double *copy = malloc(s->n * sizeof(double));
    if (!copy) {
        return 0.0;
    }
    memcpy(copy, s->v, s->n * sizeof(double));
    qsort(copy, s->n, sizeof(double), cmp_double);
    double rank = eg_clamp(p, 0.0, 100.0) / 100.0 * (double)(s->n - 1);
    size_t lo = (size_t)floor(rank);
    size_t hi = (size_t)ceil(rank);
    double frac = rank - (double)lo;
    double v = copy[lo] * (1.0 - frac) + copy[hi] * frac;
    free(copy);
    return v;
}
