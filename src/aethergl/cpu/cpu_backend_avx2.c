#include "cpu_backend.h"

#include <immintrin.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

void aether_cpu_avx2_block_may_cover(const int32_t starts[3], const int32_t steps[3],
                                     const int top_left[3], int* result) {
    const __m256i zero = _mm256_setzero_si256();
    __m256i covered = _mm256_set1_epi32(-1);
    for (int edge = 0; edge < 3; ++edge) {
        const int32_t start = starts[edge];
        const int32_t step = steps[edge];
        const __m256i values = _mm256_setr_epi32(
            start, (int32_t)((int64_t)start + step), (int32_t)((int64_t)start + (int64_t)step * 2),
            (int32_t)((int64_t)start + (int64_t)step * 3), (int32_t)((int64_t)start + (int64_t)step * 4),
            (int32_t)((int64_t)start + (int64_t)step * 5), (int32_t)((int64_t)start + (int64_t)step * 6),
            (int32_t)((int64_t)start + (int64_t)step * 7));
        const __m256i positive = _mm256_cmpgt_epi32(values, zero);
        const __m256i accepted = top_left[edge]
            ? _mm256_or_si256(positive, _mm256_cmpeq_epi32(values, zero))
            : positive;
        covered = _mm256_and_si256(covered, accepted);
    }
    *result = _mm256_movemask_epi8(covered) != 0;
}

void aether_cpu_avx2_fill_rgba8(uint8_t* pixels, size_t count,
                                uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const uint8_t color[4] = {r, g, b, a};
    uint32_t packed = 0;
    memcpy(&packed, color, sizeof(packed));
    const __m256i block = _mm256_set1_epi32((int)packed);
    size_t index = 0;
    const uintptr_t address = (uintptr_t)pixels;
    const int aligned = (address & 3u) == 0;
    if (aligned) {
        const size_t prefix = ((32u - (address & 31u)) & 31u) / 4u;
        for (; index < prefix && index < count; ++index)
            memcpy(pixels + index * 4, color, sizeof(color));
    }
    if (aligned) {
        for (; index + 8 <= count; index += 8)
            _mm256_store_si256((__m256i*)(pixels + index * 4), block);
    } else {
        for (; index + 8 <= count; index += 8)
            _mm256_storeu_si256((__m256i*)(pixels + index * 4), block);
    }
    for (; index < count; ++index)
        memcpy(pixels + index * 4, color, sizeof(color));
}

void aether_cpu_avx2_fill_rgba32f(void* storage, size_t count, const float color[4]) {
    unsigned char* pixels = (unsigned char*)storage;
    const __m256 block = _mm256_setr_ps(color[0], color[1], color[2], color[3],
                                        color[0], color[1], color[2], color[3]);
    size_t index = 0;
    const uintptr_t address = (uintptr_t)pixels;
    if ((address & 15u) == 0) {
        const size_t prefix = ((32u - (address & 31u)) & 31u) / 16u;
        for (; index < prefix && index < count; ++index)
            memcpy(pixels + index * sizeof(float) * 4, color, sizeof(float) * 4);
        for (; index + 2 <= count; index += 2)
            _mm256_store_si256((__m256i*)(pixels + index * sizeof(float) * 4),
                               _mm256_castps_si256(block));
    } else {
        for (; index + 2 <= count; index += 2)
            _mm256_storeu_si256((__m256i*)(pixels + index * sizeof(float) * 4),
                                _mm256_castps_si256(block));
    }
    for (; index < count; ++index) {
        memcpy(pixels + index * sizeof(float) * 4, color, sizeof(float) * 4);
    }
}

void aether_cpu_avx2_fill_f32(float* values, size_t count, float value) {
    const __m256 block = _mm256_set1_ps(value);
    size_t index = 0;
    if (((uintptr_t)values & (sizeof(float) - 1u)) != 0) { /* never align-store a misaligned buffer */
        for (; index + 8 <= count; index += 8)
            _mm256_storeu_ps(values + index, block);
    }
    const size_t prefix = ((32u - ((uintptr_t)(values + index) & 31u)) & 31u) / sizeof(float) + index;
    for (; index < prefix && index < count; ++index)
        values[index] = value;
    for (; index + 8 <= count; index += 8)
        _mm256_store_ps(values + index, block);
    for (; index < count; ++index)
        values[index] = value;
}

/* Draws one row span whose pixels are all inside the triangle, 8 at a time.
   No FMA: depth values stay identical to the scalar path. */
void aether_cpu_avx2_raster_span(const AetherCpuFlatRasterInput* input, size_t index, int count,
                                 const int32_t starts[3], const uint32_t steps[3],
                                 const float linear_color[4], uint32_t packed_color,
                                 int discard_color, AetherCpuRasterStats* stats) {
    const __m256i lanes = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
    const __m256 inverse = _mm256_set1_ps(input->inverse_area);
    const __m256 zero = _mm256_setzero_ps(), one = _mm256_set1_ps(1.0f);
    const __m256i color = _mm256_set1_epi32((int)packed_color);
    const __m128 hdr = _mm_loadu_ps(linear_color);
    const int write_color = !discard_color && input->color_write;
    const int write_depth = !discard_color && input->depth_write;
    __m256i edges[3], advance[3];
    __m256 weights[3];
    for (int edge = 0; edge < 3; ++edge) {
        edges[edge] = _mm256_add_epi32(_mm256_set1_epi32(starts[edge]),
            _mm256_mullo_epi32(lanes, _mm256_set1_epi32((int)steps[edge])));
        advance[edge] = _mm256_set1_epi32((int)(steps[edge] * 8u));
        weights[edge] = _mm256_set1_ps(input->vertex_depth[edge]);
    }
    for (int done = 0; done < count; done += 8, index += 8) {
        const __m256i live = _mm256_cmpgt_epi32(_mm256_set1_epi32(count - done), lanes);
        __m256 depth = _mm256_mul_ps(_mm256_mul_ps(_mm256_cvtepi32_ps(edges[0]), inverse), weights[0]);
        for (int edge = 1; edge < 3; ++edge)
            depth = _mm256_add_ps(depth, _mm256_mul_ps(
                _mm256_mul_ps(_mm256_cvtepi32_ps(edges[edge]), inverse), weights[edge]));
        for (int edge = 0; edge < 3; ++edge)
            edges[edge] = _mm256_add_epi32(edges[edge], advance[edge]);

        __m256 mask = _mm256_and_ps(_mm256_castsi256_ps(live),
            _mm256_and_ps(_mm256_cmp_ps(depth, zero, _CMP_GE_OQ), _mm256_cmp_ps(depth, one, _CMP_LE_OQ)));
        if (input->depth_test) {
            const int valid = _mm256_movemask_ps(mask);
            if (!valid) continue;
            const __m256 stored = _mm256_maskload_ps(input->depth + index, live);
            __m256 passed;
            switch (input->depth_compare) {
                case 1: passed = _mm256_cmp_ps(depth, stored, _CMP_LT_OQ); break;
                case 2: passed = _mm256_cmp_ps(depth, stored, _CMP_LE_OQ); break;
                case 3: passed = _mm256_cmp_ps(_mm256_andnot_ps(_mm256_set1_ps(-0.0f),
                            _mm256_sub_ps(depth, stored)), _mm256_set1_ps(1.0e-6f), _CMP_LE_OQ); break;
                case 4: passed = _mm256_cmp_ps(depth, stored, _CMP_GE_OQ); break;
                case 5: passed = _mm256_cmp_ps(depth, stored, _CMP_GT_OQ); break;
                case 6: passed = mask; break;
                default: passed = zero; break;
            }
            mask = _mm256_and_ps(mask, passed);
            stats->depth_rejected_fragments +=
                (uint64_t)_mm_popcnt_u32((unsigned)(valid & ~_mm256_movemask_ps(mask)));
        }
        const int bits = _mm256_movemask_ps(mask);
        if (!bits) continue;
        stats->rasterized_fragments += (uint64_t)_mm_popcnt_u32((unsigned)bits);
        const __m256i store = _mm256_castps_si256(mask);
        if (write_color) {
            uint8_t* rgba = input->rgba8_pixels + index * 4;
            if (bits == 0xff) _mm256_storeu_si256((__m256i*)rgba, color);
            else _mm256_maskstore_epi32((int*)rgba, store, color);
            if (input->has_hdr) {
                float* target = (float*)input->hdr_pixels + index * 4;
                for (int lane = 0, rest = bits; rest; ++lane, rest >>= 1)
                    if (rest & 1) _mm_storeu_ps(target + lane * 4, hdr);
            }
        }
        if (write_depth) {
            if (bits == 0xff) _mm256_storeu_ps(input->depth + index, depth);
            else _mm256_maskstore_ps(input->depth + index, store, depth);
        }
    }
}
