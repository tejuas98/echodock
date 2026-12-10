/* Host-side closed-loop simulator for EchoDock.
 *
 * This is not a real-time benchmark.  It runs the same control, safety and
 * planner code that the QNX target runs, with a simulated probe and a
 * synthetic B-mode frame, so the logic can be tested before SDP is installed.
 */
#include "eg_common.h"
#include "eg_control.h"
#include "eg_image.h"
#include "eg_plant.h"
#include "eg_planner.h"
#include "eg_safety.h"
#include "eg_stats.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    SC_NORMAL = 0,
    SC_CTRL_CRASH,
    SC_SAFETY_CRASH,
    SC_STALE_SENSOR,
    SC_OVERFORCE,
    SC_SCAN,
    SC_COUNT
} scenario_t;

static const char *scenario_name(scenario_t sc) {
    switch (sc) {
    case SC_NORMAL:
        return "normal";
    case SC_CTRL_CRASH:
        return "ctrl-crash";
    case SC_SAFETY_CRASH:
        return "safety-crash";
    case SC_STALE_SENSOR:
        return "stale-sensor";
    case SC_OVERFORCE:
        return "overforce";
    case SC_SCAN:
        return "scan";
    default:
        return "?";
    }
}

typedef struct {
    double force_mean;
    double force_rms;
    double force_max;
    double retract_ms;
    double detect_ms;
    double final_x;
    double final_q;
    bool locked;
    eg_fault_t fault;
} result_t;

static double fault_time(scenario_t sc) {
    switch (sc) {
    case SC_CTRL_CRASH:
    case SC_SAFETY_CRASH:
    case SC_STALE_SENSOR:
        return 3.0;
    case SC_OVERFORCE:
        return 4.0;
    default:
        return -1.0;
    }
}

static int run_scenario(scenario_t sc, double seconds, const char *csv_path,
                        bool verbose) {
    eg_plant_t plant;
    eg_control_t ctrl;
    eg_safety_t safety;
    eg_watchdog_t wd;
    eg_planner_t planner;
    eg_frame_t frame;
    eg_cmd_t cmd;
    eg_safety_out_t safety_out;
    double last_q = 0.0;
    double last_ml = 0.0;

    memset(&cmd, 0, sizeof(cmd));
    eg_plant_init(&plant, 0x12345678ULL + (uint64_t)sc);
    eg_control_init(&ctrl);
    eg_safety_init(&safety);
    eg_watchdog_init(&wd);
    eg_planner_init(&planner);
    eg_frame_init(&frame, 256, 192);

    eg_series_t force_err, force_contact;
    eg_series_init(&force_err, (size_t)(seconds * 1000) + 1);
    eg_series_init(&force_contact, (size_t)(seconds * 1000) + 1);

    FILE *csv = NULL;
    if (csv_path && *csv_path) {
        csv = fopen(csv_path, "w");
        if (csv) {
            fprintf(csv, "t_s,force_n,target_n,z_mm,x_mm,x_target_mm,quality,"
                         "ml_q,safety,fault,ctrl_hb,sensor_valid\n");
        }
    }

    bool armed = false;
    bool retract_seen = false;
    bool wd_tripped = false;
    double retract_t = -1.0;
    double retract_latency = -1.0;
    double detect_ms = -1.0;
    double fault_t = fault_time(sc);
    bool reset_done = false;
    bool safety_dead = false;

    int steps = (int)(seconds * 1000.0);
    for (int i = 0; i < steps; i++) {
        double t = (double)i * 0.001;
        int64_t now_ns = (int64_t)i * 1000000LL;

        eg_plant_step(&plant, &cmd, 0.001);
        eg_state_t state = plant.state;

        if (i % 100 == 0) {
            eg_image_render(&frame, &plant);
            double offset = 0.0;
            double ml = 0.0;
            double q = eg_image_vessel_ml(&frame, &offset, &ml);
            last_q = q;
            last_ml = ml;
            double xt = eg_planner_step_ml(&planner, q, offset, ml, now_ns);
            eg_control_set_x_target(&ctrl, xt);
        }

        bool ctrl_dead = false;
        if (sc == SC_CTRL_CRASH && t >= 3.0 && t < 3.8) {
            ctrl_dead = true;
        }
        if (!ctrl_dead) {
            eg_control_step(&ctrl, &state, &cmd);
        } else {
            /* The driver keeps the last command; the heartbeat freezes. */
            cmd.force_n = 0.0;
            cmd.x_vel_mm_s = 0.0;
        }

        if (sc == SC_STALE_SENSOR && t >= 3.0 && !plant.sensor_frozen) {
            eg_plant_freeze_sensor(&plant);
        }
        if (sc == SC_STALE_SENSOR && t >= 3.6 && plant.sensor_frozen) {
            eg_plant_unfreeze_sensor(&plant);
        }
        if (sc == SC_OVERFORCE && t >= 4.0 && t < 4.3) {
            cmd.force_n = 20.0;
            cmd.heartbeat++;
        }
        if (sc == SC_SAFETY_CRASH && t >= 3.0) {
            safety_dead = true;
        }

        /* Probe drivers arm only after the operator has enabled the cell and
         * the probe has left its park position. */
        if (!armed && t > 0.2) {
            eg_safety_arm(&safety);
            armed = true;
        }

        if (!safety_dead) {
            eg_safety_step(&safety, &state, cmd.heartbeat, now_ns, &safety_out);
        } else {
            memset(&safety_out, 0, sizeof(safety_out));
            safety_out.state = safety.state;
            safety_out.fault = safety.fault;
            safety_out.heartbeat = safety.heartbeat;
            safety_out.permit = false;
        }
        if (safety_out.state == EG_SAFETY_RETRACT) {
            eg_plant_retract(&plant);
            if (!retract_seen) {
                retract_seen = true;
                retract_t = t;
                if (fault_t > 0.0) {
                    detect_ms = (t - fault_t) * 1000.0;
                }
            }
        }
        if (eg_watchdog_step(&wd, safety_out.heartbeat, now_ns)) {
            wd_tripped = true;
            eg_plant_retract(&plant);
            if (!retract_seen) {
                retract_seen = true;
                retract_t = t;
                if (fault_t > 0.0) {
                    detect_ms = (t - fault_t) * 1000.0;
                }
            }
        }

        if (retract_seen && retract_latency < 0.0 && plant.force_n < 0.5) {
            retract_latency = (t - retract_t) * 1000.0;
        }

        /* Re-arm once the injected fault has been removed, so one run can
         * show both the safe state and recovery. */
        if (safety_out.state == EG_SAFETY_RETRACT && fault_t > 0.0 &&
            t > fault_t + 1.6 && !reset_done) {
            bool fault_clear = true;
            if (sc == SC_CTRL_CRASH && t < 3.8) fault_clear = false;
            if (sc == SC_STALE_SENSOR && plant.sensor_frozen) fault_clear = false;
            if (sc == SC_SAFETY_CRASH) fault_clear = false;
            if (fault_clear) {
                eg_safety_reset(&safety);
                eg_plant_clear_retract(&plant);
                eg_control_reset(&ctrl);
                eg_planner_reset(&planner);
                eg_watchdog_init(&wd);
                armed = false;
                reset_done = true;
            }
        }

        if (t >= 1.0 && t <= 2.5 && !retract_seen) {
            eg_series_push(&force_err, plant.force_n - EG_FORCE_TARGET_N);
        }
        if (state.force_n > EG_FORCE_MIN_CONTACT_N && !retract_seen) {
            eg_series_push(&force_contact, plant.force_n);
        }

        if (csv && (i % 10 == 0 || i == steps - 1)) {
            fprintf(csv,
                    "%.3f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%s,%u,%d\n",
                    t, plant.force_n, ctrl.target_force_n, plant.z_mm,
                    plant.x_mm, ctrl.x_target_mm, last_q, last_ml,
                    (int)safety_out.state, eg_fault_name(safety_out.fault),
                    cmd.heartbeat, state.valid ? 1 : 0);
        }
    }

    if (csv) {
        fclose(csv);
    }

    result_t r;
    memset(&r, 0, sizeof(r));
    r.force_mean = eg_series_mean(&force_contact);
    double sq = 0.0;
    for (size_t i = 0; i < force_err.n; i++) {
        sq += force_err.v[i] * force_err.v[i];
    }
    r.force_rms = force_err.n ? sqrt(sq / (double)force_err.n) : 0.0;
    r.force_max = eg_series_max(&force_contact);
    r.retract_ms = retract_latency;
    r.detect_ms = detect_ms;
    r.final_x = plant.x_mm;
    r.final_q = plant.quality;
    r.locked = planner.locked;
    r.fault = safety.fault;
    if (wd_tripped && r.fault == EG_FAULT_NONE) {
        r.fault = EG_FAULT_WATCHDOG;
    }

    if (verbose) {
        printf("%-12s force mean %5.2f N  rms err %5.2f N  max %5.2f N",
               scenario_name(sc), r.force_mean, r.force_rms, r.force_max);
        if (r.detect_ms >= 0.0) {
            printf("  detect %6.1f ms", r.detect_ms);
        }
        if (r.retract_ms >= 0.0) {
            printf("  release %6.1f ms", r.retract_ms);
        }
        if (sc == SC_SCAN) {
            printf("  x %6.2f mm q %.2f %s", r.final_x, r.final_q,
                   r.locked ? "locked" : "scanning");
        }
        if (r.fault != EG_FAULT_NONE) {
            printf("  fault %s", eg_fault_name(r.fault));
        }
        printf("\n");
    }

    eg_series_free(&force_err);
    eg_series_free(&force_contact);
    eg_frame_free(&frame);
    return 0;
}

static void usage(const char *prog) {
    printf("usage: %s [--seconds N] [--scenario normal|ctrl-crash|safety-crash|"
           "stale-sensor|overforce|scan|all] [--csv PATH] [--quiet]\n", prog);
}

int main(int argc, char **argv) {
    double seconds = 8.0;
    const char *scenario = "all";
    const char *csv_path = NULL;
    bool quiet = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
            seconds = atof(argv[++i]);
        } else if (strcmp(argv[i], "--scenario") == 0 && i + 1 < argc) {
            scenario = argv[++i];
        } else if (strcmp(argv[i], "--csv") == 0 && i + 1 < argc) {
            csv_path = argv[++i];
        } else if (strcmp(argv[i], "--quiet") == 0) {
            quiet = true;
        } else if (strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            usage(argv[0]);
            return 2;
        }
    }

    if (strcmp(scenario, "all") == 0) {
        for (int sc = 0; sc < SC_COUNT; sc++) {
            double secs = (sc == SC_SCAN) ? 14.0 : seconds;
            run_scenario((scenario_t)sc, secs, NULL, !quiet);
        }
        return 0;
    }

    for (int sc = 0; sc < SC_COUNT; sc++) {
        if (strcmp(scenario, scenario_name((scenario_t)sc)) == 0) {
            double secs = (sc == SC_SCAN) ? 14.0 : seconds;
            return run_scenario((scenario_t)sc, secs, csv_path, !quiet);
        }
    }
    fprintf(stderr, "unknown scenario: %s\n", scenario);
    return 2;
}
