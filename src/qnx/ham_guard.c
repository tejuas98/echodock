/* EchoDock optional HAM guardian.
 *
 * HAM monitors process death, not a frozen process.  The driver's permit
 * watchdog is what covers SIGSTOP; HAM covers SIGKILL and process exit.
 * A restarted supervisor always comes up disarmed, so HAM cannot silently
 * re-enable motion.
 *
 * This binary is optional: it is not part of the default image, and the
 * system is safe without it.  See qnx/ham-demo.sh.
 */
#include "eg_qnx.h"

#include <ha/ham.h>

typedef struct {
    const char *name;
    int proc;
    const char *command;
    ham_entity_t *entity;
    ham_condition_t *death;
} guard_t;

static guard_t guards[] = {
    {"force_ctrl", EG_PROC_CTRL, "/system/echodock/bin/force_ctrl", NULL, NULL},
    {"safety_sup", EG_PROC_SAFETY, "/system/echodock/bin/safety_sup", NULL,
     NULL},
    {"scan_planner", EG_PROC_PLANNER, "/system/echodock/bin/scan_planner", NULL,
     NULL},
    {"telemetry", EG_PROC_TELEMETRY, "/system/echodock/bin/telemetry", NULL,
     NULL},
};

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    eg_qnx_install_signals();
    eg_qnx_rt(EG_PRIO_TOOL, false);

    eg_shm_t *shm = eg_shm_attach(5000);
    if (!shm) {
        eg_qnx_log("ham_guard", "cannot attach shared memory: %s",
                   strerror(errno));
        return 1;
    }

    pid_t pids[sizeof(guards) / sizeof(guards[0])];
    for (size_t i = 0; i < sizeof(guards) / sizeof(guards[0]); i++) {
        pids[i] = 0;
    }

    /* Wait until every supervised process has published its pid. */
    for (int tries = 0; tries < 100; tries++) {
        bool ready = true;
        for (size_t i = 0; i < sizeof(guards) / sizeof(guards[0]); i++) {
            pids[i] = eg_proc_pid(shm, guards[i].proc);
            if (pids[i] <= 0) {
                ready = false;
            }
        }
        if (ready) {
            break;
        }
        usleep(100000);
    }

    if (ham_connect(0) != 0) {
        eg_qnx_log("ham_guard", "HAM is not running; guardian disabled");
        eg_shm_detach(shm);
        return 0;
    }

    for (size_t i = 0; i < sizeof(guards) / sizeof(guards[0]); i++) {
        if (pids[i] <= 0) {
            eg_qnx_log("ham_guard", "%s has no pid; skipped", guards[i].name);
            continue;
        }
        guards[i].entity = ham_attach(guards[i].name, 0, pids[i],
                                      guards[i].command, 0);
        if (!guards[i].entity) {
            guards[i].entity = ham_entity_handle(0, guards[i].name, 0);
        }
        if (!guards[i].entity) {
            eg_qnx_log("ham_guard", "cannot attach entity %s", guards[i].name);
            continue;
        }
        guards[i].death = ham_condition(guards[i].entity, CONDDEATH, "death",
                                        HREARMAFTERRESTART);
        if (!guards[i].death) {
            eg_qnx_log("ham_guard", "cannot add death condition for %s",
                       guards[i].name);
            continue;
        }
        if (!ham_action_restart(guards[i].death, "restart",
                                guards[i].command, HREARMAFTERRESTART)) {
            eg_qnx_log("ham_guard", "cannot add restart action for %s",
                       guards[i].name);
            continue;
        }
        eg_qnx_log("ham_guard", "monitoring %s (pid %d)", guards[i].name,
                   (int)pids[i]);
    }

    while (!eg_qnx_stopping()) {
        sleep(5);
    }

    ham_disconnect(0);
    eg_shm_detach(shm);
    eg_qnx_log("ham_guard", "exit");
    return 0;
}
