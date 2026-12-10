/* Tiny fixed-capacity statistics helper for host tests and telemetry. */
#ifndef EG_STATS_H
#define EG_STATS_H

#include <stddef.h>

typedef struct {
    double *v;
    size_t cap;
    size_t n;
} eg_series_t;

int eg_series_init(eg_series_t *s, size_t cap);
void eg_series_free(eg_series_t *s);
void eg_series_reset(eg_series_t *s);
void eg_series_push(eg_series_t *s, double value);
double eg_series_mean(const eg_series_t *s);
double eg_series_min(const eg_series_t *s);
double eg_series_max(const eg_series_t *s);
double eg_series_percentile(const eg_series_t *s, double p);

#endif /* EG_STATS_H */
