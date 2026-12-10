/* EchoDock - QNX 8.0 target helpers.
 *
 * Only the target binaries include this header.  The portable core and the
 * host simulator never see QNX headers.
 */
#ifndef EG_QNX_H
#define EG_QNX_H

#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/resmgr.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "eg_common.h"
#include "eg_ipc.h"
#include "eg_safety.h"

/* Private devctl class for this project (the class byte is ours). */
#define EG_DCMD_CLASS 0xEC

#define EG_DEVCTL_GET_STATE __DIOF(EG_DCMD_CLASS, 0x01, eg_state_t)
#define EG_DEVCTL_GET_SAFETY __DIOF(EG_DCMD_CLASS, 0x02, eg_safety_out_t)
#define EG_DEVCTL_GET_PLAN __DIOF(EG_DCMD_CLASS, 0x03, eg_plan_t)
#define EG_DEVCTL_GET_DIAG __DIOF(EG_DCMD_CLASS, 0x04, eg_diag_snapshot_t)
#define EG_DEVCTL_SET_CMD __DIOT(EG_DCMD_CLASS, 0x05, eg_cmd_t)
#define EG_DEVCTL_ARM __DION(EG_DCMD_CLASS, 0x06)
#define EG_DEVCTL_DISARM __DION(EG_DCMD_CLASS, 0x07)
#define EG_DEVCTL_RESET __DION(EG_DCMD_CLASS, 0x08)
#define EG_DEVCTL_FAULT __DIOT(EG_DCMD_CLASS, 0x09, eg_fi_t)
#define EG_DEVCTL_CLEAR_FAULT __DION(EG_DCMD_CLASS, 0x0a)
#define EG_DEVCTL_SHUTDOWN __DION(EG_DCMD_CLASS, 0x0b)

/* Pulse codes used by the driver/safety link. */
#define EG_PULSE_TICK (_PULSE_CODE_MINAVAIL + 0)
#define EG_PULSE_QUIT (_PULSE_CODE_MINAVAIL + 1)
#define EG_PULSE_SAFETY_FAULT (_PULSE_CODE_MINAVAIL + 2)

/* Process priorities.  Driver highest: it must keep sampling even if every
 * other process is late.  Planner and telemetry are deliberately low. */
#define EG_PRIO_DRIVER 60
#define EG_PRIO_SAFETY 55
#define EG_PRIO_CTRL 50
#define EG_PRIO_PLANNER 20
#define EG_PRIO_TELEMETRY 10
#define EG_PRIO_TOOL 15

static volatile sig_atomic_t eg_qnx_stop;

/* A process that blocks in dispatch_block() cannot see eg_qnx_stop; the
 * signal handler wakes it with a pulse.  Processes that sleep in a loop do not
 * need this and leave the coid at -1. */
static int eg_qnx_wake_coid = -1;

static void eg_qnx_signal(int sig) {
    (void)sig;
    eg_qnx_stop = 1;
    if (eg_qnx_wake_coid >= 0) {
        (void)MsgSendPulse(eg_qnx_wake_coid, SIGEV_PULSE_PRIO_INHERIT,
                           EG_PULSE_QUIT, 0);
    }
}

static inline void eg_qnx_install_signals(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = eg_qnx_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
}

static inline bool eg_qnx_stopping(void) {
    return eg_qnx_stop != 0;
}

static inline void eg_qnx_rt(int priority, bool lock_memory) {
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = priority;
    int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (rc != 0) {
        fprintf(stderr, "echodock: warning: cannot set FIFO priority %d: %s\n",
                priority, strerror(rc));
    }
    if (lock_memory) {
        /* Best effort: a locked working set removes page-fault jitter. */
        (void)mlockall(MCL_CURRENT | MCL_FUTURE);
    }
}

static inline void eg_qnx_log(const char *tag, const char *fmt, ...) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    fprintf(stderr, "[%lld.%03ld] %s: ", (long long)ts.tv_sec,
            ts.tv_nsec / 1000000L, tag);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

/* A pulse timer needs both a channel (to receive) and a connection ID (to
 * attach the sigevent).  Keeping them together prevents the classic bug of
 * passing a channel ID to SIGEV_PULSE_INIT. */
typedef struct {
    int chid;
    int coid;
    timer_t timer;
    bool timer_created;
} eg_qnx_timer_t;

static inline int eg_qnx_timer_open_flags(eg_qnx_timer_t *t,
                                          unsigned flags) {
    memset(t, 0, sizeof(*t));
    t->chid = -1;
    t->coid = -1;
    t->chid = ChannelCreate(flags);
    if (t->chid < 0) {
        return -1;
    }
    t->coid = ConnectAttach(0, 0, t->chid, _NTO_SIDE_CHANNEL, 0);
    if (t->coid < 0) {
        ChannelDestroy(t->chid);
        t->chid = -1;
        return -1;
    }
    return 0;
}

/* Default: private to this process.  The driver passes
 * _NTO_CHF_UNBLOCK because the safety supervisor attaches to its channel to
 * send an asynchronous fault pulse. */
static inline int eg_qnx_timer_open(eg_qnx_timer_t *t) {
    return eg_qnx_timer_open_flags(t, _NTO_CHF_PRIVATE);
}

static inline int eg_qnx_timer_start(eg_qnx_timer_t *t, int pulse_code,
                                     int64_t period_ns) {
    if (!t || t->coid < 0) {
        errno = EINVAL;
        return -1;
    }
    struct sigevent sev;
    SIGEV_PULSE_INIT(&sev, t->coid, SIGEV_PULSE_PRIO_INHERIT, pulse_code, 0);
    if (timer_create(CLOCK_MONOTONIC, &sev, &t->timer) != 0) {
        return -1;
    }
    t->timer_created = true;

    struct itimerspec its;
    memset(&its, 0, sizeof(its));
    its.it_value.tv_sec = (time_t)(period_ns / 1000000000LL);
    its.it_value.tv_nsec = (long)(period_ns % 1000000000LL);
    its.it_interval = its.it_value;
    if (timer_settime(t->timer, 0, &its, NULL) != 0) {
        timer_delete(t->timer);
        t->timer_created = false;
        return -1;
    }
    return 0;
}

static inline void eg_qnx_timer_post_quit(eg_qnx_timer_t *t) {
    if (t && t->coid >= 0) {
        (void)MsgSendPulse(t->coid, SIGEV_PULSE_PRIO_INHERIT, EG_PULSE_QUIT,
                           0);
    }
}

static inline void eg_qnx_timer_close(eg_qnx_timer_t *t) {
    if (!t) {
        return;
    }
    if (t->timer_created) {
        timer_delete(t->timer);
        t->timer_created = false;
    }
    if (t->coid >= 0) {
        ConnectDetach(t->coid);
        t->coid = -1;
    }
    if (t->chid >= 0) {
        ChannelDestroy(t->chid);
        t->chid = -1;
    }
}

/* Connect to the driver's channel.  Returns -1 if the driver is not up. */
static inline int eg_qnx_connect_driver(eg_shm_t *shm) {
    int chid = atomic_load_explicit(&shm->driver_chid, memory_order_acquire);
    if (chid <= 0) {
        return -1;
    }
    return ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
}

static inline bool eg_qnx_send_fault(eg_shm_t *shm, int fault,
                                     int *coid_cache) {
    if (*coid_cache < 0) {
        *coid_cache = eg_qnx_connect_driver(shm);
    }
    if (*coid_cache < 0) {
        return false;
    }
    return MsgSendPulse(*coid_cache, SIGEV_PULSE_PRIO_INHERIT,
                        EG_PULSE_SAFETY_FAULT, fault) == 0;
}

#endif /* EG_QNX_H */
