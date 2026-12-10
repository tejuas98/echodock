/* Host stress test for the shared-memory contract.
 *
 * It does not emulate QNX.  It checks the two properties the QNX processes
 * rely on: a seqlock reader never observes a torn state, and the slow planner
 * snapshot is always internally consistent.
 */
#include "eg_ipc.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    eg_shm_t *shm;
    _Atomic int stop;
    unsigned long writes;
    unsigned long reads;
    unsigned long retries;
} ctx_t;

static void *state_writer(void *arg) {
    ctx_t *c = arg;
    eg_state_t st;
    memset(&st, 0, sizeof(st));
    for (uint32_t i = 1; !atomic_load(&c->stop); i++) {
        st.t_ns = (int64_t)i;
        st.seq = i;
        st.force_n = (double)i;
        st.x_mm = (double)i;
        st.z_mm = (double)i;
        st.valid = true;
        eg_state_publish(c->shm, &st);
        c->writes++;
    }
    return NULL;
}

static void *state_reader(void *arg) {
    ctx_t *c = arg;
    eg_state_t st;
    while (!atomic_load(&c->stop)) {
        if (!eg_state_read(c->shm, &st)) {
            c->retries++;
            continue;
        }
        if (st.force_n != st.x_mm || st.force_n != st.z_mm ||
            st.t_ns != (int64_t)st.seq) {
            fprintf(stderr, "torn state: seq=%u t=%lld f=%f x=%f z=%f\n",
                    st.seq, (long long)st.t_ns, st.force_n, st.x_mm, st.z_mm);
            atomic_store(&c->stop, 1);
            return NULL;
        }
        c->reads++;
    }
    return NULL;
}

static void *plan_writer(void *arg) {
    ctx_t *c = arg;
    for (uint32_t i = 1; !atomic_load(&c->stop); i++) {
        eg_plan_t p;
        memset(&p, 0, sizeof(p));
        p.x_target_mm = (double)i;
        p.quality = (double)i;
        p.offset_mm = (double)i;
        p.truth_x_mm = (double)i;
        p.scans = i;
        eg_plan_write(c->shm, &p);
    }
    return NULL;
}

static void *plan_reader(void *arg) {
    ctx_t *c = arg;
    while (!atomic_load(&c->stop)) {
        eg_plan_t p;
        eg_plan_read(c->shm, &p);
        if (p.x_target_mm != p.quality || p.x_target_mm != p.offset_mm ||
            p.x_target_mm != p.truth_x_mm) {
            fprintf(stderr, "inconsistent plan: x=%f q=%f off=%f truth=%f\n",
                    p.x_target_mm, p.quality, p.offset_mm, p.truth_x_mm);
            atomic_store(&c->stop, 1);
            return NULL;
        }
    }
    return NULL;
}

int main(void) {
    eg_shm_t *shm = eg_shm_create();
    if (!shm) {
        fprintf(stderr, "cannot create shared memory\n");
        return 1;
    }

    ctx_t c;
    memset(&c, 0, sizeof(c));
    c.shm = shm;

    pthread_t w1, r1, w2, r2;
    pthread_create(&w1, NULL, state_writer, &c);
    pthread_create(&r1, NULL, state_reader, &c);
    pthread_create(&w2, NULL, plan_writer, &c);
    pthread_create(&r2, NULL, plan_reader, &c);

    struct timespec ts = {.tv_sec = 1, .tv_nsec = 0};
    nanosleep(&ts, NULL);
    atomic_store(&c.stop, 1);

    pthread_join(w1, NULL);
    pthread_join(r1, NULL);
    pthread_join(w2, NULL);
    pthread_join(r2, NULL);

    printf("test_ipc: %lu state writes, %lu reads, %lu retries\n", c.writes,
           c.reads, c.retries);

    int fail = 0;
    eg_state_t st;
    if (!eg_state_read(shm, &st)) {
        fprintf(stderr, "final state read failed\n");
        fail = 1;
    }
    eg_plan_t plan;
    eg_plan_read(shm, &plan);
    if (plan.scans == 0) {
        fprintf(stderr, "plan was never written\n");
        fail = 1;
    }

    eg_shm_detach(shm);
    eg_shm_destroy();
    if (fail) {
        return 1;
    }
    printf("test_ipc: PASS\n");
    return 0;
}
