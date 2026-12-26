#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE /* pthread_setaffinity_np */
#endif

#include "cpu_backend.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <windows.h>
#include <intrin.h>
#include <process.h>
#elif (defined(__unix__) || defined(__APPLE__)) && (defined(__i386__) || defined(__x86_64__))
#include <pthread.h>
#include <cpuid.h>
#include <unistd.h>
#elif defined(__unix__) || defined(__APPLE__)
#include <pthread.h>
#include <unistd.h>
#endif
#if defined(__linux__)
#include <sched.h>
#endif

#if defined(_MSC_VER)
typedef volatile LONG64 aether_atomic;
static int64_t atomic_get(aether_atomic* p) { return InterlockedCompareExchange64(p, 0, 0); }
static void atomic_set(aether_atomic* p, int64_t v) { (void)InterlockedExchange64(p, v); }
static int64_t atomic_add(aether_atomic* p, int64_t v) { return InterlockedExchangeAdd64(p, v); }
#else
typedef int64_t aether_atomic;
static int64_t atomic_get(aether_atomic* p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void atomic_set(aether_atomic* p, int64_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }
static int64_t atomic_add(aether_atomic* p, int64_t v) { return __atomic_fetch_add(p, v, __ATOMIC_ACQ_REL); }
#endif

static aether_atomic simd_disabled;
static aether_atomic thread_limit; /* 0 = automatic */
static aether_atomic spin_count;
static aether_atomic avx2_cache;   /* 0 = unknown, 1 = no, 2 = yes */

#ifndef AETHER_CPU_AVX2_OBJECT
#define AETHER_CPU_AVX2_OBJECT 0
#endif

#if AETHER_CPU_AVX2_OBJECT
void aether_cpu_avx2_block_may_cover(const int32_t starts[3], const int32_t steps[3],
                                     const int top_left[3], int* result);
void aether_cpu_avx2_fill_rgba8(uint8_t* pixels, size_t count,
                                uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void aether_cpu_avx2_fill_rgba32f(void* pixels, size_t count, const float color[4]);
void aether_cpu_avx2_fill_f32(float* values, size_t count, float value);
void aether_cpu_avx2_raster_span(const AetherCpuFlatRasterInput* input, size_t index, int count,
                                 const int32_t starts[3], const uint32_t steps[3],
                                 const float linear_color[4], uint32_t packed_color,
                                 int discard_color, AetherCpuRasterStats* stats);
#endif

#if defined(_MSC_VER)
__declspec(thread) static unsigned callback_depth = 0;
#else
static _Thread_local unsigned callback_depth = 0;
#endif
static int shutdown_registered = 0;

uint32_t aether_cpu_backend_abi_version(void) {
    return 1;
}

static int detect_avx2(void) {
#if AETHER_CPU_AVX2_OBJECT && defined(_WIN32) && (defined(_M_IX86) || defined(_M_X64) || defined(_M_AMD64))
    int registers[4] = {0, 0, 0, 0};
    __cpuid(registers, 0);
    if (registers[0] < 7) return 0;
    __cpuidex(registers, 1, 0);
    if ((registers[2] & (1 << 27)) == 0 || (registers[2] & (1 << 28)) == 0) return 0;
    if ((_xgetbv(0) & 0x6) != 0x6) return 0;
    __cpuidex(registers, 7, 0);
    return (registers[1] & (1 << 5)) != 0;
#elif AETHER_CPU_AVX2_OBJECT && (defined(__i386__) || defined(__x86_64__))
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    if (__get_cpuid_max(0, 0) < 7 || !__get_cpuid(1, &eax, &ebx, &ecx, &edx)) return 0;
    if ((ecx & (1u << 27)) == 0 || (ecx & (1u << 28)) == 0) return 0;
    unsigned int xcr0_low = 0, xcr0_high = 0;
    __asm__ volatile("xgetbv" : "=a"(xcr0_low), "=d"(xcr0_high) : "c"(0));
    (void)xcr0_high;
    if ((xcr0_low & 0x6u) != 0x6u) return 0;
    __cpuid_count(7, 0, eax, ebx, ecx, edx);
    return (ebx & (1u << 5)) != 0;
#else
    return 0;
#endif
}

int aether_cpu_backend_has_avx2(void) {
    int64_t cached = atomic_get(&avx2_cache);
    if (cached == 0) {
        cached = detect_avx2() ? 2 : 1;
        atomic_set(&avx2_cache, cached);
    }
    return cached == 2;
}

static int use_avx2(int allow) {
    return allow && !atomic_get(&simd_disabled) && aether_cpu_backend_has_avx2();
}

static int can_use_avx2(const int64_t starts[3], const int64_t steps[3],
                        int32_t packed_starts[3], int32_t packed_steps[3]) {
    for (int edge = 0; edge < 3; ++edge) {
        if (steps[edge] < INT32_MIN || steps[edge] > INT32_MAX) return 0;
        const int64_t delta = steps[edge] * 7;
        if ((delta > 0 && starts[edge] > INT64_MAX - delta) ||
            (delta < 0 && starts[edge] < INT64_MIN - delta)) return 0;
        const int64_t end = starts[edge] + delta;
        if (starts[edge] < INT32_MIN || starts[edge] > INT32_MAX ||
            end < INT32_MIN || end > INT32_MAX) return 0;
        packed_starts[edge] = (int32_t)starts[edge];
        packed_steps[edge] = (int32_t)steps[edge];
    }
    return 1;
}

int aether_cpu_block_may_cover(int64_t e0, int64_t e1, int64_t e2,
                               int64_t step0, int64_t step1, int64_t step2,
                               int top0, int top1, int top2, int allow_avx2) {
    const int64_t starts[3] = {e0, e1, e2};
    const int64_t steps[3] = {step0, step1, step2};
    const int top_left[3] = {top0, top1, top2};
    int32_t packed_starts[3], packed_steps[3];
    if (!can_use_avx2(starts, steps, packed_starts, packed_steps)) return 1;
#if AETHER_CPU_AVX2_OBJECT
    if (use_avx2(allow_avx2)) {
        int result = 1;
        aether_cpu_avx2_block_may_cover(packed_starts, packed_steps, top_left, &result);
        return result;
    }
#else
    (void)allow_avx2;
#endif
    for (int lane = 0; lane < 8; ++lane) {
        int accepted = 1;
        for (int edge = 0; edge < 3; ++edge) {
            const int64_t value = starts[edge] + steps[edge] * lane;
            if (value < 0 || (value == 0 && !top_left[edge])) {
                accepted = 0;
                break;
            }
        }
        if (accepted) return 1;
    }
    return 0;
}

static int cpu_depth_pass(float incoming, float stored, int compare) {
    switch (compare) {
        case 0: return 0;
        case 1: return incoming < stored;
        case 2: return incoming <= stored;
        case 3: return fabsf(incoming - stored) <= 1.0e-6f;
        case 4: return incoming >= stored;
        case 5: return incoming > stored;
        case 6: return 1;
        default: return 0;
    }
}

void aether_cpu_raster_flat_opaque(const AetherCpuFlatRasterInput* input,
                                   AetherCpuRasterStats* stats) {
    if (input == NULL || stats == NULL || input->framebuffer_width <= 0) return;
    stats->rasterized_fragments = 0;
    stats->depth_rejected_fragments = 0;
    const int discard_color = input->alpha_mask && input->color[3] < input->alpha_cutoff;
    float linear_color[4] = {
        input->color[0], input->color[1], input->color[2],
        input->alpha_mask ? 1.0f : input->color[3]
    };
    uint8_t display_color[4] = {0, 0, 0, 0};
    if (input->color_write && !discard_color) {
        for (int channel = 0; channel < 4; ++channel) {
            float value = linear_color[channel];
            if (!(value > 0.0f)) value = 0.0f; /* also maps NaN to 0 */
            if (value > 1.0f) value = 1.0f;
            display_color[channel] = (uint8_t)lroundf(value * 255.0f);
        }
    }
    uint32_t packed_color;
    memcpy(&packed_color, display_color, sizeof(packed_color));
#if AETHER_CPU_AVX2_OBJECT
    const int simd = use_avx2(input->allow_avx2);
#else
    (void)packed_color;
#endif
    if (input->max_x < input->min_x) return;
    const int64_t width = (int64_t)input->max_x - input->min_x + 1;
    int64_t row_edges[3] = {input->row_edges[0], input->row_edges[1], input->row_edges[2]};
    for (int y = input->min_y; y <= input->max_y; ++y,
         row_edges[0] += input->step_y[0], row_edges[1] += input->step_y[1],
         row_edges[2] += input->step_y[2]) {
        /* Solve the three edge inequalities once per row instead of testing every pixel. */
        int64_t first = 0, last = width - 1;
        for (int edge = 0; edge < 3; ++edge) {
            const int64_t value = row_edges[edge], step = input->step_x[edge];
            const int64_t limit = input->top_left[edge] ? 0 : 1;
            if (value >= limit) {
                if (step < 0) {
                    const uint64_t k = ((uint64_t)value - (uint64_t)limit) / (0u - (uint64_t)step);
                    if (k < (uint64_t)width && (int64_t)k < last) last = (int64_t)k;
                }
            } else if (step > 0) {
                const uint64_t k = ((uint64_t)limit - (uint64_t)value - 1u) / (uint64_t)step + 1u;
                if (k >= (uint64_t)width) first = width;
                else if ((int64_t)k > first) first = (int64_t)k;
            } else {
                first = width;
            }
        }
        if (first > last) continue;
        const int count = (int)(last - first + 1);
        int64_t e[3];
        for (int edge = 0; edge < 3; ++edge)
            e[edge] = row_edges[edge] + input->step_x[edge] * first;
        size_t index = (size_t)y * (size_t)input->framebuffer_width + (size_t)(input->min_x + first);
#if AETHER_CPU_AVX2_OBJECT
        if (simd) {
            int32_t starts[3];
            uint32_t steps[3];
            int fits = 1;
            for (int edge = 0; edge < 3; ++edge) {
                const int64_t end = e[edge] + input->step_x[edge] * (count - 1);
                if (e[edge] < INT32_MIN || e[edge] > INT32_MAX || end < INT32_MIN || end > INT32_MAX) {
                    fits = 0;
                    break;
                }
                starts[edge] = (int32_t)e[edge];
                steps[edge] = (uint32_t)input->step_x[edge];
            }
            if (fits) {
                aether_cpu_avx2_raster_span(input, index, count, starts, steps,
                                            linear_color, packed_color, discard_color, stats);
                continue;
            }
        }
#endif
        for (int i = 0; i < count; ++i, ++index, e[0] += input->step_x[0],
             e[1] += input->step_x[1], e[2] += input->step_x[2]) {
            const float wa = (float)e[0] * input->inverse_area;
            const float wb = (float)e[1] * input->inverse_area;
            const float wc = (float)e[2] * input->inverse_area;
            const float depth = wa * input->vertex_depth[0] +
                                wb * input->vertex_depth[1] +
                                wc * input->vertex_depth[2];
            if (!(depth >= 0.0f && depth <= 1.0f)) continue; /* rejects NaN too */
            if (input->depth_test && !cpu_depth_pass(depth, input->depth[index], input->depth_compare)) {
                ++stats->depth_rejected_fragments;
                continue;
            }
            ++stats->rasterized_fragments;
            if (discard_color) continue;
            if (input->color_write) {
                if (input->has_hdr) {
                    memcpy((unsigned char*)input->hdr_pixels + index * sizeof(float) * 4,
                           linear_color, sizeof(float) * 4);
                }
                memcpy(input->rgba8_pixels + index * 4, display_color, sizeof(display_color));
            }
            if (input->depth_write) input->depth[index] = depth;
        }
    }
}

void aether_cpu_fill_rgba8_mode(uint8_t* pixels, size_t count,
                                uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                                int allow_avx2) {
    if (pixels == NULL || count == 0) return;
#if AETHER_CPU_AVX2_OBJECT
    if (use_avx2(allow_avx2) && count >= 16) {
        aether_cpu_avx2_fill_rgba8(pixels, count, r, g, b, a);
        return;
    }
#else
    (void)allow_avx2;
#endif
    for (size_t index = 0; index < count; ++index) {
        pixels[index * 4] = r;
        pixels[index * 4 + 1] = g;
        pixels[index * 4 + 2] = b;
        pixels[index * 4 + 3] = a;
    }
}

void aether_cpu_fill_rgba32f_mode(void* pixels, size_t count, const float color[4],
                                  int allow_avx2) {
    if (pixels == NULL || color == NULL || count == 0) return;
#if AETHER_CPU_AVX2_OBJECT
    if (use_avx2(allow_avx2) && count >= 8) {
        aether_cpu_avx2_fill_rgba32f(pixels, count, color);
        return;
    }
#else
    (void)allow_avx2;
#endif
    unsigned char* output = (unsigned char*)pixels;
    for (size_t index = 0; index < count; ++index) {
        memcpy(output + index * sizeof(float) * 4, color, sizeof(float) * 4);
    }
}

void aether_cpu_fill_f32_mode(float* values, size_t count, float value, int allow_avx2) {
    if (values == NULL || count == 0) return;
#if AETHER_CPU_AVX2_OBJECT
    if (use_avx2(allow_avx2) && count >= 32) {
        aether_cpu_avx2_fill_f32(values, count, value);
        return;
    }
#else
    (void)allow_avx2;
#endif
    for (size_t index = 0; index < count; ++index) values[index] = value;
}

void aether_cpu_fill_rgba8(uint8_t* pixels, size_t count,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    aether_cpu_fill_rgba8_mode(pixels, count, r, g, b, a,
                               aether_cpu_backend_has_avx2());
}

void aether_cpu_fill_rgba32f(float* pixels, size_t count, const float color[4]) {
    aether_cpu_fill_rgba32f_mode(pixels, count, color,
                                 aether_cpu_backend_has_avx2());
}

void aether_cpu_fill_f32(float* values, size_t count, float value) {
    aether_cpu_fill_f32_mode(values, count, value,
                             aether_cpu_backend_has_avx2());
}

static void cpu_relax(void) {
#if defined(_MSC_VER)
    YieldProcessor();
#elif defined(__i386__) || defined(__x86_64__)
    __builtin_ia32_pause();
#endif
}

#if defined(_WIN32)
static SRWLOCK state_lock = SRWLOCK_INIT;
static SRWLOCK dispatch_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE start_condition = CONDITION_VARIABLE_INIT;
static CONDITION_VARIABLE done_condition = CONDITION_VARIABLE_INIT;
static HANDLE worker_threads[15];
static unsigned worker_count = 0;
static int stopping = 0;
static aether_atomic generation = 0;
static unsigned task_count = 0;
static unsigned completed_count = 0;
static AetherCpuJob current_job = NULL;
static void* current_context = NULL;
static uint64_t affinity_mask = 0; /* 0 = never set; guarded by dispatch_lock */

static void lock_state(void) { AcquireSRWLockExclusive(&state_lock); }
static void unlock_state(void) { ReleaseSRWLockExclusive(&state_lock); }
static void lock_dispatch(void) { AcquireSRWLockExclusive(&dispatch_lock); }
static void unlock_dispatch(void) { ReleaseSRWLockExclusive(&dispatch_lock); }

static unsigned __stdcall worker_main(void* argument) {
    const unsigned id = (unsigned)(uintptr_t)argument;
    int64_t seen_generation = 0;
    for (;;) {
        for (int64_t spin = atomic_get(&spin_count);
             spin > 0 && atomic_get(&generation) == seen_generation; --spin)
            cpu_relax();
        lock_state();
        while (!stopping && atomic_get(&generation) == seen_generation)
            SleepConditionVariableSRW(&start_condition, &state_lock, INFINITE, 0);
        if (stopping) {
            unlock_state();
            return 0;
        }
        seen_generation = atomic_get(&generation);
        if (id >= task_count) {
            unlock_state();
            continue;
        }
        const AetherCpuJob job = current_job;
        void* context = current_context;
        unlock_state();
        ++callback_depth;
        job(id, context);
        --callback_depth;
        lock_state();
        ++completed_count;
        if (completed_count == task_count) WakeConditionVariable(&done_condition);
        unlock_state();
    }
}
#elif defined(__unix__) || defined(__APPLE__)
static pthread_mutex_t state_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t dispatch_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t start_condition = PTHREAD_COND_INITIALIZER;
static pthread_cond_t done_condition = PTHREAD_COND_INITIALIZER;
static pthread_t worker_threads[15];
static unsigned worker_count = 0;
static int stopping = 0;
static aether_atomic generation = 0;
static unsigned task_count = 0;
static unsigned completed_count = 0;
static AetherCpuJob current_job = NULL;
static void* current_context = NULL;
static uint64_t affinity_mask = 0; /* 0 = never set; guarded by dispatch_lock */

static void lock_state(void) { (void)pthread_mutex_lock(&state_lock); }
static void unlock_state(void) { (void)pthread_mutex_unlock(&state_lock); }
static void lock_dispatch(void) { (void)pthread_mutex_lock(&dispatch_lock); }
static void unlock_dispatch(void) { (void)pthread_mutex_unlock(&dispatch_lock); }

static void* worker_main(void* argument) {
    const unsigned id = (unsigned)(uintptr_t)argument;
    int64_t seen_generation = 0;
    for (;;) {
        for (int64_t spin = atomic_get(&spin_count);
             spin > 0 && atomic_get(&generation) == seen_generation; --spin)
            cpu_relax();
        lock_state();
        while (!stopping && atomic_get(&generation) == seen_generation)
            (void)pthread_cond_wait(&start_condition, &state_lock);
        if (stopping) {
            unlock_state();
            return NULL;
        }
        seen_generation = atomic_get(&generation);
        if (id >= task_count) {
            unlock_state();
            continue;
        }
        const AetherCpuJob job = current_job;
        void* context = current_context;
        unlock_state();
        ++callback_depth;
        job(id, context);
        --callback_depth;
        lock_state();
        ++completed_count;
        if (completed_count == task_count) (void)pthread_cond_signal(&done_condition);
        unlock_state();
    }
}
#endif

static int apply_affinity(unsigned index, uint64_t mask) {
#if defined(_WIN32)
    return SetThreadAffinityMask(worker_threads[index], (DWORD_PTR)mask) != 0;
#elif defined(__linux__)
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int cpu = 0; cpu < 64; ++cpu)
        if (mask & (UINT64_C(1) << cpu)) CPU_SET(cpu, &set);
    return pthread_setaffinity_np(worker_threads[index], sizeof(set), &set) == 0;
#else
    (void)index; (void)mask;
    return 0;
#endif
}

static int ensure_workers(unsigned requested) {
#if defined(_WIN32)
    while (worker_count < requested) {
        const unsigned id = worker_count + 1;
        const uintptr_t thread_handle = _beginthreadex(NULL, 0, worker_main,
                                                        (void*)(uintptr_t)id, 0, NULL);
        if (thread_handle == 0) return 0;
        HANDLE thread = (HANDLE)thread_handle;
        worker_threads[worker_count++] = thread;
        if (affinity_mask != 0) (void)apply_affinity(worker_count - 1, affinity_mask);
    }
    return 1;
#elif defined(__unix__) || defined(__APPLE__)
    while (worker_count < requested) {
        const unsigned id = worker_count + 1;
        if (pthread_create(&worker_threads[worker_count], NULL, worker_main,
                           (void*)(uintptr_t)id) != 0) return 0;
        ++worker_count;
        if (affinity_mask != 0) (void)apply_affinity(worker_count - 1, affinity_mask);
    }
    return 1;
#else
    return requested == 0;
#endif
}

int aether_cpu_parallel_run(unsigned requested, AetherCpuJob job, void* context) {
    if (requested == 0) return 0;
    if (requested > 16 || job == NULL) return 0;
    if (callback_depth != 0) {
        for (unsigned worker = 0; worker < requested; ++worker) {
            ++callback_depth;
            job(worker, context);
            --callback_depth;
        }
        return 1;
    }
#if defined(_WIN32) || defined(__unix__) || defined(__APPLE__)
    lock_dispatch();
    if (!shutdown_registered) {
        if (atexit(aether_cpu_job_system_shutdown) != 0) {
            unlock_dispatch();
            return 0;
        }
        shutdown_registered = 1;
    }
    lock_state();
    if (stopping || !ensure_workers(requested - 1)) {
        unlock_state();
        unlock_dispatch();
        return 0;
    }
    task_count = requested;
    completed_count = 0;
    current_job = job;
    current_context = context;
    (void)atomic_add(&generation, 1);
#if defined(_WIN32)
    WakeAllConditionVariable(&start_condition);
#else
    (void)pthread_cond_broadcast(&start_condition);
#endif
    unlock_state();

    ++callback_depth;
    job(0, context);
    --callback_depth;
    lock_state();
    ++completed_count;
    while (completed_count != task_count) {
#if defined(_WIN32)
        SleepConditionVariableSRW(&done_condition, &state_lock, INFINITE, 0);
#else
        (void)pthread_cond_wait(&done_condition, &state_lock);
#endif
    }
    current_job = NULL;
    current_context = NULL;
    unlock_state();
    unlock_dispatch();
    return 1;
#else
    for (unsigned worker = 0; worker < requested; ++worker) {
        ++callback_depth;
        job(worker, context);
        --callback_depth;
    }
    return 1;
#endif
}

void aether_cpu_job_system_shutdown(void) {
#if defined(_WIN32) || defined(__unix__) || defined(__APPLE__)
    if (callback_depth != 0) return; /* exit() inside a job must not deadlock */
    lock_dispatch();
    lock_state();
    if (stopping) {
        unlock_state();
        unlock_dispatch();
        return;
    }
    stopping = 1;
#if defined(_WIN32)
    WakeAllConditionVariable(&start_condition);
#else
    (void)pthread_cond_broadcast(&start_condition);
#endif
    unlock_state();
#if defined(_WIN32)
    for (unsigned index = 0; index < worker_count; ++index) {
        WaitForSingleObject(worker_threads[index], INFINITE);
        CloseHandle(worker_threads[index]);
    }
#else
    for (unsigned index = 0; index < worker_count; ++index)
        (void)pthread_join(worker_threads[index], NULL);
#endif
    worker_count = 0;
    unlock_dispatch();
#endif
}

/* ---- CPU control ---- */

unsigned aether_cpu_logical_core_count(void) {
#if defined(_WIN32)
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwNumberOfProcessors ? (unsigned)info.dwNumberOfProcessors : 1u;
#elif defined(__unix__) || defined(__APPLE__)
    const long count = sysconf(_SC_NPROCESSORS_ONLN);
    return count > 0 ? (unsigned)count : 1u;
#else
    return 1u;
#endif
}

void aether_cpu_set_thread_limit(unsigned limit) {
    atomic_set(&thread_limit, limit > 16 ? 16 : limit);
}

unsigned aether_cpu_get_thread_limit(void) {
    unsigned limit = (unsigned)atomic_get(&thread_limit);
    if (limit == 0) limit = aether_cpu_logical_core_count();
    return limit > 16 ? 16 : limit;
}

void aether_cpu_set_simd_enabled(int enabled) { atomic_set(&simd_disabled, !enabled); }

void aether_cpu_set_spin_count(uint32_t iterations) { atomic_set(&spin_count, iterations); }

int aether_cpu_set_worker_affinity(uint64_t mask) {
#if defined(_WIN32) || defined(__linux__)
    if (mask == 0 || callback_depth != 0) return 0;
    lock_dispatch();
    int ok = !stopping;
    if (ok && worker_count == 0) ok = ensure_workers(1); /* lets an invalid mask be reported */
    for (unsigned index = 0; ok && index < worker_count; ++index)
        ok = apply_affinity(index, mask);
    if (ok) affinity_mask = mask;
    unlock_dispatch();
    return ok;
#else
    (void)mask;
    return 0;
#endif
}

typedef struct ForState {
    AetherCpuRangeJob job;
    void* context;
    size_t count, grain, chunks;
    aether_atomic next;
} ForState;

static void for_worker(unsigned worker, void* argument) {
    ForState* state = (ForState*)argument;
    for (;;) {
        const size_t chunk = (size_t)atomic_add(&state->next, 1);
        if (chunk >= state->chunks) return;
        const size_t begin = chunk * state->grain;
        const size_t left = state->count - begin;
        state->job(worker, begin, begin + (left < state->grain ? left : state->grain), state->context);
    }
}

int aether_cpu_parallel_for(size_t count, size_t grain, AetherCpuRangeJob job, void* context) {
    if (job == NULL) return 0;
    if (count == 0) return 1;
    unsigned threads = aether_cpu_get_thread_limit();
    if (grain == 0) grain = count / ((size_t)threads * 4u) + 1u;
    ForState state = {job, context, count, grain, count / grain + (count % grain != 0), 0};
    if (state.chunks < threads) threads = (unsigned)state.chunks;
    if (threads <= 1) {
        job(0, 0, count, context);
        return 1;
    }
    return aether_cpu_parallel_run(threads, for_worker, &state);
}

typedef struct RasterState {
    const AetherCpuFlatRasterInput* input;
    aether_atomic rasterized, rejected;
} RasterState;

static void raster_rows(unsigned worker, size_t begin, size_t end, void* argument) {
    (void)worker;
    RasterState* state = (RasterState*)argument;
    AetherCpuFlatRasterInput band = *state->input;
    AetherCpuRasterStats stats = {0, 0};
    for (int edge = 0; edge < 3; ++edge)
        band.row_edges[edge] += band.step_y[edge] * (int64_t)begin;
    band.max_y = band.min_y + (int)end - 1;
    band.min_y += (int)begin;
    aether_cpu_raster_flat_opaque(&band, &stats);
    (void)atomic_add(&state->rasterized, (int64_t)stats.rasterized_fragments);
    (void)atomic_add(&state->rejected, (int64_t)stats.depth_rejected_fragments);
}

void aether_cpu_raster_flat_opaque_mt(const AetherCpuFlatRasterInput* input,
                                      AetherCpuRasterStats* stats) {
    if (input == NULL || stats == NULL || input->framebuffer_width <= 0) return;
    const int64_t rows = (int64_t)input->max_y - input->min_y + 1;
    const int64_t columns = (int64_t)input->max_x - input->min_x + 1;
    /* Waking threads costs more than drawing a small triangle. */
    if (rows < 32 || columns <= 0 || rows * columns < 65536) {
        aether_cpu_raster_flat_opaque(input, stats);
        return;
    }
    RasterState state = {input, 0, 0};
    if (!aether_cpu_parallel_for((size_t)rows, 16, raster_rows, &state)) {
        aether_cpu_raster_flat_opaque(input, stats);
        return;
    }
    stats->rasterized_fragments = (uint64_t)atomic_get(&state.rasterized);
    stats->depth_rejected_fragments = (uint64_t)atomic_get(&state.rejected);
}
