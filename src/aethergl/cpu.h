#ifndef AETHERGL_CPU_H
#define AETHERGL_CPU_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(AETHER_CPU_SHARED)
#if defined(AETHER_CPU_BUILD)
#define AETHER_CPU_API __declspec(dllexport)
#else
#define AETHER_CPU_API __declspec(dllimport)
#endif
#elif defined(AETHER_CPU_SHARED) && (defined(__GNUC__) || defined(__clang__))
/* Keeps the API exported when the library is built with -fvisibility=hidden. */
#define AETHER_CPU_API __attribute__((visibility("default")))
#else
#define AETHER_CPU_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*AetherCpuJob)(unsigned worker_index, void* context);
typedef void (*AetherCpuRangeJob)(unsigned worker_index, size_t begin, size_t end, void* context);

AETHER_CPU_API uint32_t aether_cpu_backend_abi_version(void);
AETHER_CPU_API int aether_cpu_backend_has_avx2(void);

/* Runs one callback per worker. Worker callbacks may run concurrently and must be thread-safe.
   Nested calls run serially. Returns nonzero on success, zero if the request cannot be started.
   The callback must not let a C++ exception or longjmp escape across this C interface. */
AETHER_CPU_API int aether_cpu_parallel_run(unsigned worker_count, AetherCpuJob job, void* context);

/* Splits [0, count) into chunks that idle workers pick up dynamically. grain = 0 picks a size.
   Honors the thread limit. The callback rules of aether_cpu_parallel_run apply. */
AETHER_CPU_API int aether_cpu_parallel_for(size_t count, size_t grain,
                                           AetherCpuRangeJob job, void* context);

AETHER_CPU_API unsigned aether_cpu_logical_core_count(void);
/* Limit for parallel_for and threaded rasterization, at most 16. 0 = one per logical core.
   Does not change aether_cpu_parallel_run, which uses the count you pass. */
AETHER_CPU_API void aether_cpu_set_thread_limit(unsigned limit);
AETHER_CPU_API unsigned aether_cpu_get_thread_limit(void);
/* 0 forces the scalar paths (debugging, comparison). Nonzero restores auto-dispatch. */
AETHER_CPU_API void aether_cpu_set_simd_enabled(int enabled);
/* Pause iterations a worker spins before sleeping. Default 0. Higher values lower wake-up
   latency but burn CPU; keep 0 when there are more threads than free cores. */
AETHER_CPU_API void aether_cpu_set_spin_count(uint32_t iterations);
/* Restricts worker threads (not the caller) to logical CPUs 0..63 set in mask.
   Linux and Windows only (Windows: current processor group). Returns nonzero on success. */
AETHER_CPU_API int aether_cpu_set_worker_affinity(uint64_t mask);

/* Pixel count counts RGBA pixels, not individual channel values. AVX2 dispatch is automatic. */
AETHER_CPU_API void aether_cpu_fill_rgba8(uint8_t* pixels, size_t pixel_count,
                                          uint8_t r, uint8_t g, uint8_t b, uint8_t a);
AETHER_CPU_API void aether_cpu_fill_rgba32f(float* pixels, size_t pixel_count, const float color[4]);
AETHER_CPU_API void aether_cpu_fill_f32(float* values, size_t count, float value);

#ifdef __cplusplus
}
#endif

#endif
