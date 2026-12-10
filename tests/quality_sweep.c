#include "eg_image.h"
#include "eg_plant.h"

#include <stdio.h>

int main(void) {
    eg_plant_t p;
    eg_frame_t f;
    eg_plant_init(&p, 1);
    eg_frame_init(&f, 256, 192);
    p.t_s = 2.0;
    p.surface_mm = 0.0;
    p.z_mm = 5.0;
    p.force_n = 6.0;
    p.coupling = 1.0;
    for (int x = -40; x <= 40; x += 2) {
        p.x_mm = (double)x;
        eg_image_render(&f, &p);
        double off = 0.0;
        double vq = eg_image_vessel(&f, &off);
        printf("%4d  centre %.3f  vessel %.3f off %6.1f\n", x,
               eg_image_quality(&f), vq, off);
    }
    eg_frame_free(&f);
    return 0;
}
