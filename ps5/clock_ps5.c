/* reLynch: the clocks without a system call.
 *
 * On the PS5 clock_gettime and gettimeofday are system calls, and one costs about 20 us on a console that runs
 * homebrew (measured by PS5_Vulkan). The runtime, the driver and the game (its mftb instructions) read the time many
 * thousands of times a second. These versions count from the CPU's time stamp counter and ask the kernel again every
 * second, so they stay within microseconds of the kernel's clocks, which the timed waits are measured with.
 *
 * Defined here, the names bind to these in the whole program; the kernel's own is still sceKernelClockGettime. */
#include <errno.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/time.h>
#include <time.h>

extern int sceKernelClockGettime(int clock, struct timespec *t);
extern uint64_t sceKernelReadTsc(void);
extern uint64_t sceKernelGetTscFrequency(void);

#define SECOND 1000000000ull

struct clock_state {
    /* read under the sequence counter: odd while it is being written */
    atomic_uint sequence;
    atomic_flag busy;                       /* one thread at a time asks the kernel */
    _Atomic uint64_t tsc, ns, ns_per_tick;  /* at tsc the clock said ns; ns_per_tick is 32.32 fixed point */
    /* the first reading, for the counter's true rate; only touched with busy set */
    uint64_t first_tsc, first_ns;
};
static struct clock_state monotonic = {.busy = ATOMIC_FLAG_INIT}, realtime = {.busy = ATOMIC_FLAG_INIT};

/* the kernel's time and the counter at the same moment: the closest of a few tries, as a thread can lose its CPU
 * between the two */
static bool ask_kernel(int clock, uint64_t *tsc, uint64_t *ns) {
    uint64_t best = UINT64_MAX;
    for (int i = 0; i < 3; i++) {
        struct timespec t;
        uint64_t before = sceKernelReadTsc();
        if (sceKernelClockGettime(clock, &t) != 0) return false;
        uint64_t took = sceKernelReadTsc() - before;
        if (took >= best) continue;
        best = took;
        *tsc = before + took / 2;
        *ns = (uint64_t)t.tv_sec * SECOND + (uint64_t)t.tv_nsec;
    }
    return true;
}

static uint64_t scale(uint64_t ticks, uint64_t ns_per_tick) {
    return (uint64_t)(((unsigned __int128)ticks * ns_per_tick) >> 32);
}

/* busy is set by the caller */
static bool update(struct clock_state *c, int clock) {
    uint64_t tsc, ns;
    if (!ask_kernel(clock, &tsc, &ns)) return false;
    uint64_t rate = atomic_load_explicit(&c->ns_per_tick, memory_order_relaxed);
    if (!rate) {
        uint64_t hz = sceKernelGetTscFrequency();
        if (hz < 1000000) return false;
        rate = (uint64_t)(((unsigned __int128)SECOND << 32) / hz);
        c->first_tsc = tsc;
        c->first_ns = ns;
    } else {
        uint64_t said = atomic_load_explicit(&c->ns, memory_order_relaxed) +
                        scale(tsc - atomic_load_explicit(&c->tsc, memory_order_relaxed), rate);
        int64_t off = (int64_t)(ns - said);
        if (off > 20000000 || off < -20000000) {
            /* the console slept, or its clock was set: start again from here */
            c->first_tsc = tsc;
            c->first_ns = ns;
            if (clock == CLOCK_MONOTONIC && off < 0) ns = said;
        } else {
            if (ns - c->first_ns > SECOND / 2) {
                rate = (uint64_t)(((unsigned __int128)(ns - c->first_ns) << 32) / (tsc - c->first_tsc));
            }
            if (off < 0) ns = said; /* never back */
        }
    }
    atomic_fetch_add_explicit(&c->sequence, 1, memory_order_acq_rel);
    atomic_thread_fence(memory_order_release);
    atomic_store_explicit(&c->tsc, tsc, memory_order_relaxed);
    atomic_store_explicit(&c->ns, ns, memory_order_relaxed);
    atomic_store_explicit(&c->ns_per_tick, rate, memory_order_relaxed);
    atomic_fetch_add_explicit(&c->sequence, 1, memory_order_release);
    return true;
}

static bool now(struct clock_state *c, int clock, uint64_t *out) {
    for (;;) {
        unsigned sequence = atomic_load_explicit(&c->sequence, memory_order_acquire);
        uint64_t tsc = atomic_load_explicit(&c->tsc, memory_order_relaxed);
        uint64_t ns = atomic_load_explicit(&c->ns, memory_order_relaxed);
        uint64_t rate = atomic_load_explicit(&c->ns_per_tick, memory_order_relaxed);
        atomic_thread_fence(memory_order_acquire);
        if (sequence & 1 || sequence != atomic_load_explicit(&c->sequence, memory_order_relaxed)) continue;
        uint64_t read = sceKernelReadTsc();
        /* another core's reading can be from just before the last update */
        uint64_t elapsed = rate ? scale(read > tsc ? read - tsc : 0, rate) : 0;
        if ((!rate || elapsed > SECOND) && !atomic_flag_test_and_set_explicit(&c->busy, memory_order_acquire)) {
            bool updated = update(c, clock);
            atomic_flag_clear_explicit(&c->busy, memory_order_release);
            if (updated) continue;
        }
        if (!rate) return false; /* another thread is taking the first reading: the kernel answers this one */
        *out = ns + elapsed;
        return true;
    }
}

int clock_gettime(clockid_t clock, struct timespec *t) {
    uint64_t ns;
    bool have = false;
    switch (clock) {
    case CLOCK_MONOTONIC:
    case CLOCK_MONOTONIC_PRECISE:
    case CLOCK_MONOTONIC_FAST: have = now(&monotonic, CLOCK_MONOTONIC, &ns); break;
    case CLOCK_REALTIME:
    case CLOCK_REALTIME_PRECISE:
    case CLOCK_REALTIME_FAST: have = now(&realtime, CLOCK_REALTIME, &ns); break;
    default: break;
    }
    if (have) {
        t->tv_sec = (time_t)(ns / SECOND);
        t->tv_nsec = (long)(ns % SECOND);
        return 0;
    }
    int e = sceKernelClockGettime(clock, t);
    if (e) {
        errno = e & 0xffff; /* libkernel's errors hold the errno in the low bits */
        return -1;
    }
    return 0;
}

int gettimeofday(struct timeval *restrict t, struct timezone *restrict zone) {
    (void)zone;
    struct timespec now_time;
    if (!t) return 0;
    if (clock_gettime(CLOCK_REALTIME, &now_time) != 0) return -1;
    t->tv_sec = now_time.tv_sec;
    t->tv_usec = now_time.tv_nsec / 1000;
    return 0;
}
