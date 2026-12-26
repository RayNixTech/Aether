#include <aethergl/cpu.h>

#include <stdio.h>

static void count_worker(unsigned worker_index, void* context) {
    ((unsigned*)context)[worker_index] += 1u;
}

int main(void) {
    if (aether_cpu_backend_abi_version() != 1u) {
        fputs("unexpected CPU backend ABI version\n", stderr);
        return 1;
    }
    const int has_avx2 = aether_cpu_backend_has_avx2();
    if (has_avx2 != 0 && has_avx2 != 1) {
        fputs("invalid AVX2 capability result\n", stderr);
        return 1;
    }

    uint8_t rgba[4 * 3] = {0};
    aether_cpu_fill_rgba8(rgba, 3, 12, 34, 56, 78);
    for (size_t pixel = 0; pixel < 3; ++pixel) {
        if (rgba[pixel * 4] != 12 || rgba[pixel * 4 + 1] != 34 ||
            rgba[pixel * 4 + 2] != 56 || rgba[pixel * 4 + 3] != 78) {
            fputs("RGBA8 fill failed\n", stderr);
            return 1;
        }
    }

    float rgba32f[8] = {0};
    const float color[4] = {0.25f, 0.5f, 0.75f, 1.0f};
    aether_cpu_fill_rgba32f(rgba32f, 2, color);
    for (size_t index = 0; index < 8; ++index) {
        if (rgba32f[index] != color[index % 4]) {
            fputs("RGBA32F fill failed\n", stderr);
            return 1;
        }
    }

    float values[11] = {0};
    aether_cpu_fill_f32(values, 11, 3.5f);
    for (size_t index = 0; index < 11; ++index) {
        if (values[index] != 3.5f) {
            fputs("float fill failed\n", stderr);
            return 1;
        }
    }

    unsigned callbacks[4] = {0};
    if (!aether_cpu_parallel_run(4, count_worker, callbacks)) {
        fputs("C ABI worker dispatch failed\n", stderr);
        return 1;
    }
    for (size_t worker = 0; worker < 4; ++worker) {
        if (callbacks[worker] != 1u) {
            fputs("C ABI worker callback count failed\n", stderr);
            return 1;
        }
    }
    return 0;
}
