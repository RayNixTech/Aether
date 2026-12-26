#ifndef AETHERGL_CPU_BACKEND_H
#define AETHERGL_CPU_BACKEND_H

#include <aethergl/cpu.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AetherCpuFlatRasterInput {
    void* hdr_pixels;
    uint8_t* rgba8_pixels;
    float* depth;
    int framebuffer_width;
    int min_x, max_x, min_y, max_y;
    int64_t row_edges[3];
    int64_t step_x[3], step_y[3];
    int top_left[3];
    float inverse_area;
    float vertex_depth[3];
    float color[4];
    float alpha_cutoff;
    int has_hdr;
    int depth_test, depth_write, depth_compare;
    int color_write, alpha_mask, allow_avx2;
} AetherCpuFlatRasterInput;

typedef struct AetherCpuRasterStats {
    uint64_t rasterized_fragments;
    uint64_t depth_rejected_fragments;
} AetherCpuRasterStats;

int aether_cpu_block_may_cover(int64_t e0, int64_t e1, int64_t e2,
                               int64_t step0, int64_t step1, int64_t step2,
                               int top0, int top1, int top2, int allow_avx2);
void aether_cpu_raster_flat_opaque(const AetherCpuFlatRasterInput* input,
                                   AetherCpuRasterStats* stats);
/* Same output as above, split into row bands across threads for large triangles. */
void aether_cpu_raster_flat_opaque_mt(const AetherCpuFlatRasterInput* input,
                                      AetherCpuRasterStats* stats);
void aether_cpu_fill_rgba8_mode(uint8_t* pixels, size_t count,
                                uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                                int allow_avx2);
void aether_cpu_fill_rgba32f_mode(void* pixels, size_t count, const float color[4],
                                  int allow_avx2);
void aether_cpu_fill_f32_mode(float* values, size_t count, float value, int allow_avx2);
void aether_cpu_job_system_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
