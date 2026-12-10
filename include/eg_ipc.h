/* EchoDock - shared memory contract used by the QNX processes.
 *
 * The 1 kHz data path is lock-free: every producer publishes a snapshot with a
 * sequence counter (seqlock) and consumers retry if they overlapped a write.
 * No client of the control path can block the controller, and a consumer that
 * is stopped by the scheduler cannot stall a producer.
 *
 * The slow planner handoff uses a process-shared, priority-inheritance mutex.
 * It is held only for a struct copy, never across a syscall.
 *
 * This header is plain POSIX/C11 so the seqlock logic can also be exercised by
 * the host test suite.  QNX-specific devctl and timer definitions live in
 * src/qnx/eg_qnx.h.
 */
#ifndef EG_IPC_H
#define EG_IPC_H

#include "eg_common.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define EG_SHM_NAME "/echodock_shm"
#define EG_SHM_MAGIC 0x4543444bu /* "ECDK" */
#define EG_SHM_VERSION 1u

#define EG_DEV_PATH "/dev/echodock/probe"
#define EG_MAX_PROCS 8

enum {
    EG_PROC_DRIVER = 0,
    EG_PROC_CTRL = 1,
    EG_PROC_SAFETY = 2,
    EG_PROC_PLANNER = 3,
    EG_PROC_TELEMETRY = 4,
    EG_PROC_CTL = 5,
    EG_PROC_COUNT = 6
};

/* Slow-path result of the scan planner.  The controller only uses
 * x_target_mm; everything else exists for telemetry and judging. */
typedef struct {
    double x_target_mm;
    double quality;
    double ml_confidence; /* learned second opinion, 0..1; slow path only */
    double offset_mm;
    double truth_x_mm;
    double truth_quality;
    bool locked;
    uint32_t scans;
    uint32_t locks;
} eg_plan_t;

/* Simulation-only phantom geometry.  The planner uses it to render the
 * synthetic B-mode frame, then recovers the vessel from pixels only. */
typedef struct {
    double vessel_x_mm;
    double vessel_depth_mm;
    double vessel_radius_mm;
} eg_phantom_t;

/* Fault injection, written by echodockctl and read by the driver. */
typedef struct {
    bool stale_sensor;   /* freeze the exported sample timestamp */
    bool freeze_force;   /* freeze the exported force value as well */
    double force_bias_n; /* add a bias to the exported force */
} eg_fi_t;

/* Plain snapshot of the atomics, safe to copy to a client. */
typedef struct {
    uint64_t driver_ticks;
    uint64_t ctrl_ticks;
    uint64_t safety_ticks;
    uint64_t planner_ticks;
    uint64_t driver_jitter_max_ns;
    uint64_t ctrl_jitter_max_ns;
    uint64_t safety_jitter_max_ns;
    uint64_t driver_overruns;
    uint64_t ctrl_overruns;
    uint64_t safety_overruns;
    uint64_t retract_count;
    uint64_t last_retract_ns;
    uint64_t driver_fault;
    uint64_t watchdog_trips;
    uint64_t cmd_watchdog_trips;
    uint64_t ctrl_plan_misses;
    int64_t start_ns;
} eg_diag_snapshot_t;

typedef struct {
    _Atomic uint64_t driver_ticks;
    _Atomic uint64_t ctrl_ticks;
    _Atomic uint64_t safety_ticks;
    _Atomic uint64_t planner_ticks;
    _Atomic uint64_t driver_jitter_max_ns;
    _Atomic uint64_t ctrl_jitter_max_ns;
    _Atomic uint64_t safety_jitter_max_ns;
    _Atomic uint64_t driver_overruns;
    _Atomic uint64_t ctrl_overruns;
    _Atomic uint64_t safety_overruns;
    _Atomic uint64_t retract_count;
    _Atomic uint64_t last_retract_ns;
    _Atomic uint64_t driver_fault;
    _Atomic uint64_t watchdog_trips;
    _Atomic uint64_t cmd_watchdog_trips;
    _Atomic uint64_t ctrl_plan_misses;
    _Atomic int64_t start_ns;
} eg_diag_t;

typedef struct {
    _Atomic uint32_t magic;
    _Atomic uint32_t version;

    /* Latest probe sample.  Published with a seqlock. */
    _Atomic uint32_t state_seq;
    eg_state_t state;

    /* Latest controller command.  Published with a seqlock. */
    _Atomic uint32_t cmd_seq;
    eg_cmd_t cmd;

    /* Latest independent safety decision.  Published with a seqlock. */
    _Atomic uint32_t safety_seq;
    eg_safety_out_t safety;

    /* Fault injection.  Published with a seqlock. */
    _Atomic uint32_t fi_seq;
    eg_fi_t fi;

    /* Operator requests.  Counters, so an event cannot be lost. */
    _Atomic uint32_t arm_seq;
    _Atomic uint32_t reset_seq;
    _Atomic uint32_t disarm_seq;
    _Atomic uint32_t shutdown_seq;

    /* Liveness counters.  A frozen counter is a dead producer. */
    _Atomic uint32_t ctrl_hb;
    _Atomic uint32_t permit_hb;

    /* Process identity, published by each process at start. */
    _Atomic int32_t pids[EG_MAX_PROCS];
    _Atomic int32_t driver_chid;

    /* Slow scan plan, protected by cfg_lock. */
    pthread_mutex_t cfg_lock;
    _Atomic uint64_t plan_seq;
    eg_plan_t plan;
    eg_phantom_t phantom;

    eg_diag_t diag;
} eg_shm_t;

/* ------------------------------------------------------------------ */
/* Seqlock helpers                                                     */
/* ------------------------------------------------------------------ */

static inline void eg_state_publish(eg_shm_t *s, const eg_state_t *v) {
    uint32_t seq = atomic_load_explicit(&s->state_seq, memory_order_relaxed);
    atomic_store_explicit(&s->state_seq, seq + 1u, memory_order_release);
    s->state = *v;
    atomic_store_explicit(&s->state_seq, seq + 2u, memory_order_release);
}

static inline bool eg_state_read(eg_shm_t *s, eg_state_t *v) {
    for (int i = 0; i < 16; i++) {
        uint32_t a = atomic_load_explicit(&s->state_seq, memory_order_acquire);
        if (a & 1u) {
            continue;
        }
        *v = s->state;
        atomic_thread_fence(memory_order_acquire);
        uint32_t b = atomic_load_explicit(&s->state_seq, memory_order_relaxed);
        if (a == b) {
            return true;
        }
    }
    return false;
}

static inline void eg_cmd_publish(eg_shm_t *s, const eg_cmd_t *v) {
    uint32_t seq = atomic_load_explicit(&s->cmd_seq, memory_order_relaxed);
    atomic_store_explicit(&s->cmd_seq, seq + 1u, memory_order_release);
    s->cmd = *v;
    atomic_store_explicit(&s->cmd_seq, seq + 2u, memory_order_release);
}

static inline bool eg_cmd_read(eg_shm_t *s, eg_cmd_t *v) {
    for (int i = 0; i < 16; i++) {
        uint32_t a = atomic_load_explicit(&s->cmd_seq, memory_order_acquire);
        if (a & 1u) {
            continue;
        }
        *v = s->cmd;
        atomic_thread_fence(memory_order_acquire);
        uint32_t b = atomic_load_explicit(&s->cmd_seq, memory_order_relaxed);
        if (a == b) {
            return true;
        }
    }
    return false;
}

static inline void eg_safety_publish(eg_shm_t *s, const eg_safety_out_t *v) {
    uint32_t seq = atomic_load_explicit(&s->safety_seq, memory_order_relaxed);
    atomic_store_explicit(&s->safety_seq, seq + 1u, memory_order_release);
    s->safety = *v;
    atomic_store_explicit(&s->safety_seq, seq + 2u, memory_order_release);
}

static inline bool eg_safety_read(eg_shm_t *s, eg_safety_out_t *v) {
    for (int i = 0; i < 16; i++) {
        uint32_t a = atomic_load_explicit(&s->safety_seq, memory_order_acquire);
        if (a & 1u) {
            continue;
        }
        *v = s->safety;
        atomic_thread_fence(memory_order_acquire);
        uint32_t b = atomic_load_explicit(&s->safety_seq, memory_order_relaxed);
        if (a == b) {
            return true;
        }
    }
    return false;
}

static inline void eg_fi_publish(eg_shm_t *s, const eg_fi_t *v) {
    uint32_t seq = atomic_load_explicit(&s->fi_seq, memory_order_relaxed);
    atomic_store_explicit(&s->fi_seq, seq + 1u, memory_order_release);
    s->fi = *v;
    atomic_store_explicit(&s->fi_seq, seq + 2u, memory_order_release);
}

static inline bool eg_fi_read(eg_shm_t *s, eg_fi_t *v) {
    for (int i = 0; i < 16; i++) {
        uint32_t a = atomic_load_explicit(&s->fi_seq, memory_order_acquire);
        if (a & 1u) {
            continue;
        }
        *v = s->fi;
        atomic_thread_fence(memory_order_acquire);
        uint32_t b = atomic_load_explicit(&s->fi_seq, memory_order_relaxed);
        if (a == b) {
            return true;
        }
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* Slow plan helpers                                                   */
/* ------------------------------------------------------------------ */

static inline void eg_plan_write(eg_shm_t *s, const eg_plan_t *p) {
    pthread_mutex_lock(&s->cfg_lock);
    s->plan = *p;
    atomic_fetch_add_explicit(&s->plan_seq, 1u, memory_order_relaxed);
    pthread_mutex_unlock(&s->cfg_lock);
}

static inline void eg_plan_read(eg_shm_t *s, eg_plan_t *p) {
    pthread_mutex_lock(&s->cfg_lock);
    *p = s->plan;
    pthread_mutex_unlock(&s->cfg_lock);
}

/* Phantom geometry is written once by the driver and read at 5 Hz by the
 * planner.  A cross-process double is not atomic, so it uses the same slow
 * path lock as the plan. */
static inline void eg_phantom_write(eg_shm_t *s, const eg_phantom_t *p) {
    pthread_mutex_lock(&s->cfg_lock);
    s->phantom = *p;
    pthread_mutex_unlock(&s->cfg_lock);
}

static inline void eg_phantom_read(eg_shm_t *s, eg_phantom_t *p) {
    pthread_mutex_lock(&s->cfg_lock);
    *p = s->phantom;
    pthread_mutex_unlock(&s->cfg_lock);
}

/* Non-blocking variant for the 1 kHz loop.  Returns false if the planner or
 * telemetry currently owns the lock; the controller then keeps its previous
 * target for one millisecond. */
static inline bool eg_plan_try_read(eg_shm_t *s, eg_plan_t *p) {
    if (pthread_mutex_trylock(&s->cfg_lock) != 0) {
        return false;
    }
    *p = s->plan;
    pthread_mutex_unlock(&s->cfg_lock);
    return true;
}

/* ------------------------------------------------------------------ */
/* Diagnostics                                                         */
/* ------------------------------------------------------------------ */

static inline void eg_diag_snapshot(eg_shm_t *s, eg_diag_snapshot_t *d) {
    d->driver_ticks = atomic_load_explicit(&s->diag.driver_ticks, memory_order_relaxed);
    d->ctrl_ticks = atomic_load_explicit(&s->diag.ctrl_ticks, memory_order_relaxed);
    d->safety_ticks = atomic_load_explicit(&s->diag.safety_ticks, memory_order_relaxed);
    d->planner_ticks = atomic_load_explicit(&s->diag.planner_ticks, memory_order_relaxed);
    d->driver_jitter_max_ns = atomic_load_explicit(&s->diag.driver_jitter_max_ns, memory_order_relaxed);
    d->ctrl_jitter_max_ns = atomic_load_explicit(&s->diag.ctrl_jitter_max_ns, memory_order_relaxed);
    d->safety_jitter_max_ns = atomic_load_explicit(&s->diag.safety_jitter_max_ns, memory_order_relaxed);
    d->driver_overruns = atomic_load_explicit(&s->diag.driver_overruns, memory_order_relaxed);
    d->ctrl_overruns = atomic_load_explicit(&s->diag.ctrl_overruns, memory_order_relaxed);
    d->safety_overruns = atomic_load_explicit(&s->diag.safety_overruns, memory_order_relaxed);
    d->retract_count = atomic_load_explicit(&s->diag.retract_count, memory_order_relaxed);
    d->last_retract_ns = atomic_load_explicit(&s->diag.last_retract_ns, memory_order_relaxed);
    d->driver_fault = atomic_load_explicit(&s->diag.driver_fault, memory_order_relaxed);
    d->watchdog_trips = atomic_load_explicit(&s->diag.watchdog_trips, memory_order_relaxed);
    d->cmd_watchdog_trips = atomic_load_explicit(&s->diag.cmd_watchdog_trips, memory_order_relaxed);
    d->ctrl_plan_misses = atomic_load_explicit(&s->diag.ctrl_plan_misses, memory_order_relaxed);
    d->start_ns = atomic_load_explicit(&s->diag.start_ns, memory_order_relaxed);
}

static inline void eg_diag_max(_Atomic uint64_t *slot, uint64_t v) {
    uint64_t old = atomic_load_explicit(slot, memory_order_relaxed);
    while (v > old &&
           !atomic_compare_exchange_weak_explicit(slot, &old, v,
                                                  memory_order_relaxed,
                                                  memory_order_relaxed)) {
    }
}

static inline void eg_jitter_note(_Atomic uint64_t *max_slot,
                                  _Atomic uint64_t *overrun_slot,
                                  int64_t now_ns, int64_t *expected_ns,
                                  int64_t period_ns) {
    if (*expected_ns == 0) {
        *expected_ns = now_ns;
        return;
    }
    *expected_ns += period_ns;
    int64_t late = now_ns - *expected_ns;
    if (late < 0) {
        late = -late;
    }
    eg_diag_max(max_slot, (uint64_t)late);
    if (now_ns > *expected_ns + period_ns) {
        atomic_fetch_add_explicit(overrun_slot, 1u, memory_order_relaxed);
    }
}

/* ------------------------------------------------------------------ */
/* Shared memory lifecycle                                             */
/* ------------------------------------------------------------------ */

static inline eg_shm_t *eg_shm_map(bool create) {
    int flags = create ? (O_CREAT | O_RDWR) : O_RDWR;
    int fd = shm_open(EG_SHM_NAME, flags, 0666);
    if (fd < 0) {
        return NULL;
    }
    if (create) {
        if (ftruncate(fd, (off_t)sizeof(eg_shm_t)) != 0) {
            close(fd);
            return NULL;
        }
    } else {
        /* A concurrent creator may not have sized the object yet.  mmap()
         * succeeds on a zero-length object, but touching it would SIGBUS. */
        struct stat st;
        if (fstat(fd, &st) != 0 || st.st_size < (off_t)sizeof(eg_shm_t)) {
            close(fd);
            return NULL;
        }
    }
    void *p = mmap(NULL, sizeof(eg_shm_t), PROT_READ | PROT_WRITE,
                   MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) {
        return NULL;
    }
    return (eg_shm_t *)p;
}

static inline eg_shm_t *eg_shm_create(void) {
    shm_unlink(EG_SHM_NAME);
    eg_shm_t *s = eg_shm_map(true);
    if (!s) {
        return NULL;
    }
    memset(s, 0, sizeof(*s));

    pthread_mutexattr_t ma;
    pthread_mutexattr_init(&ma);
    pthread_mutexattr_setpshared(&ma, PTHREAD_PROCESS_SHARED);
#ifdef __QNX__
    /* Priority inheritance on the slow planner handoff. */
    (void)pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT);
#endif
    if (pthread_mutex_init(&s->cfg_lock, &ma) != 0) {
        pthread_mutexattr_destroy(&ma);
        munmap(s, sizeof(*s));
        return NULL;
    }
    pthread_mutexattr_destroy(&ma);

    atomic_store_explicit(&s->version, EG_SHM_VERSION, memory_order_relaxed);
    atomic_store_explicit(&s->diag.start_ns, eg_now_ns(), memory_order_relaxed);
    atomic_store_explicit(&s->magic, EG_SHM_MAGIC, memory_order_release);
    return s;
}

static inline bool eg_shm_ready(eg_shm_t *s) {
    return atomic_load_explicit(&s->magic, memory_order_acquire) == EG_SHM_MAGIC &&
           atomic_load_explicit(&s->version, memory_order_relaxed) == EG_SHM_VERSION;
}

static inline eg_shm_t *eg_shm_attach(int timeout_ms) {
    int waited = 0;
    while (waited <= timeout_ms) {
        eg_shm_t *s = eg_shm_map(false);
        if (s) {
            if (eg_shm_ready(s)) {
                return s;
            }
            munmap(s, sizeof(*s));
        }
        usleep(10000);
        waited += 10;
    }
    return NULL;
}

static inline void eg_shm_detach(eg_shm_t *s) {
    if (s) {
        munmap(s, sizeof(*s));
    }
}

static inline void eg_shm_destroy(void) {
    shm_unlink(EG_SHM_NAME);
}

static inline void eg_proc_publish(eg_shm_t *s, int who) {
    if (who >= 0 && who < EG_PROC_COUNT) {
        atomic_store_explicit(&s->pids[who], (int32_t)getpid(),
                              memory_order_release);
    }
}

static inline pid_t eg_proc_pid(eg_shm_t *s, int who) {
    if (who < 0 || who >= EG_PROC_COUNT) {
        return 0;
    }
    return (pid_t)atomic_load_explicit(&s->pids[who], memory_order_acquire);
}

static inline void eg_request(_Atomic uint32_t *seq) {
    atomic_fetch_add_explicit(seq, 1u, memory_order_release);
}

#endif /* EG_IPC_H */
