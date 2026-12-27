/*------------------------------------------------------------------------------
 * bench_rattle_ffi.c : Pinned CPU-0 interleaved multi-arm benchmark comparing
 *   - cgltf_load_buffer_base64 (compiled against current cgltf.h)
 *   - cgltf_rattle_decode_base64_base   (proved Rattle bit-buffer reference)
 *   - cgltf_rattle_decode_base64_opt    (proved Rattle 256B LUT + bitwise-OR)
 *   - cgltf_rattle_decode_base64_sc_opt (proved Rattle 256B LUT + short-circuit)
 *----------------------------------------------------------------------------*/
#define _POSIX_C_SOURCE 200809L
#define CGLTF_IMPLEMENTATION
#include "../../cgltf.h"
#include "../include/cgltf_rattle.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char B64_ALPHA[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void encode_b64(const uint8_t* raw, size_t n, char* out) {
    size_t j = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v0 = raw[i];
        uint32_t v1 = (i + 1 < n) ? raw[i + 1] : 0;
        uint32_t v2 = (i + 2 < n) ? raw[i + 2] : 0;
        uint32_t tri = (v0 << 16) | (v1 << 8) | v2;
        out[j++] = B64_ALPHA[(tri >> 18) & 63];
        out[j++] = B64_ALPHA[(tri >> 12) & 63];
        out[j++] = (i + 1 < n) ? B64_ALPHA[(tri >> 6) & 63] : '=';
        out[j++] = (i + 2 < n) ? B64_ALPHA[tri & 63] : '=';
    }
    out[j] = '\0';
}

static void fill_pattern(uint8_t* raw, size_t n, int pat) {
    if (pat == 0) {
        /* High-entropy binary (textures / compressed meshes) */
        uint64_t s = 0x123456789abcdef0ULL ^ (uint64_t)n;
        for (size_t i = 0; i < n; ++i) {
            s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
            raw[i] = (uint8_t)((s * 2685821657736338717ULL) >> 56);
        }
    } else if (pat == 1) {
        /* Float32 vertex attributes in [-1, 1] */
        size_t nf = n / sizeof(float);
        float* fp = (float*)raw;
        for (size_t i = 0; i < nf; ++i) {
            fp[i] = ((float)((int)(i % 1024) - 512)) / 512.0f;
        }
        for (size_t i = nf * sizeof(float); i < n; ++i) raw[i] = (uint8_t)(i & 0xFF);
    } else {
        /* All zeros -> repeated 'A' (best-case branch prediction for upstream) */
        memset(raw, 0, n);
    }
}

static void* pool_alloc(void* user, cgltf_size size) { (void)size; return user; }
static void pool_free(void* user, void* ptr) { (void)user; (void)ptr; }

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

static int cmp_d(const void* a, const void* b) {
    double da = *(const double*)a, db = *(const double*)b;
    return (da > db) - (da < db);
}

int main(int argc, char** argv) {
    const char* c_label = (argc > 1) ? argv[1] : "c-native";
    const char* pat_names[] = { "random-bin", "f32-mesh", "all-zero" };
    size_t sizes[] = { 1024, 65536, 1048576 };
    int nsizes = 3;
    int rounds = 25;

    for (int pat = 0; pat < 3; ++pat) {
        for (int si = 0; si < nsizes; ++si) {
            size_t sz = sizes[si];
            size_t b64_len = ((sz + 2) / 3) * 4;
            uint8_t* raw = (uint8_t*)malloc(sz);
            uint8_t* dst = (uint8_t*)malloc(sz);
            char* b64 = (char*)malloc(b64_len + 1);
            fill_pattern(raw, sz, pat);
            encode_b64(raw, sz, b64);

            cgltf_options opt_pool, opt_default;
            memset(&opt_pool, 0, sizeof(opt_pool));
            memset(&opt_default, 0, sizeof(opt_default));
            opt_pool.memory.alloc_func = pool_alloc;
            opt_pool.memory.free_func = pool_free;
            opt_pool.memory.user_data = dst;

            int iters = (sz <= 1024) ? 2000 : (sz <= 65536 ? 40 : 4);
            double t_c_def[25], t_c_pool[25], t_r_base[25], t_r_opt[25], t_r_sc[25];

            /* Warmup */
            for (int k = 0; k < 2; ++k) {
                void* out = NULL;
                cgltf_load_buffer_base64(&opt_default, sz, b64, &out);
                free(out);
                cgltf_load_buffer_base64(&opt_pool, sz, b64, &out);
                cgltf_rattle_decode_base64_base((const uint8_t*)b64, b64_len, dst, sz, sz);
                cgltf_rattle_decode_base64_opt((const uint8_t*)b64, b64_len, dst, sz, sz);
                cgltf_rattle_decode_base64_sc_opt((const uint8_t*)b64, b64_len, dst, sz, sz);
            }

            for (int r = 0; r < rounds; ++r) {
                double t0, t1;
                void* out = NULL;
                int32_t rc = 0;

                t0 = now_ns();
                for (int k = 0; k < iters; ++k) {
                    cgltf_load_buffer_base64(&opt_default, sz, b64, &out);
                    __asm__ volatile("" : : "r"(out) : "memory");
                    free(out);
                }
                t1 = now_ns();
                t_c_def[r] = (t1 - t0) / (double)iters;

                t0 = now_ns();
                for (int k = 0; k < iters; ++k) {
                    cgltf_load_buffer_base64(&opt_pool, sz, b64, &out);
                    __asm__ volatile("" : : "r"(out) : "memory");
                }
                t1 = now_ns();
                t_c_pool[r] = (t1 - t0) / (double)iters;

                t0 = now_ns();
                for (int k = 0; k < iters; ++k) {
                    rc ^= cgltf_rattle_decode_base64_base((const uint8_t*)b64, b64_len, dst, sz, sz);
                    __asm__ volatile("" : : "r"(dst), "r"(rc) : "memory");
                }
                t1 = now_ns();
                t_r_base[r] = (t1 - t0) / (double)iters;

                t0 = now_ns();
                for (int k = 0; k < iters; ++k) {
                    rc ^= cgltf_rattle_decode_base64_opt((const uint8_t*)b64, b64_len, dst, sz, sz);
                    __asm__ volatile("" : : "r"(dst), "r"(rc) : "memory");
                }
                t1 = now_ns();
                t_r_opt[r] = (t1 - t0) / (double)iters;

                t0 = now_ns();
                for (int k = 0; k < iters; ++k) {
                    rc ^= cgltf_rattle_decode_base64_sc_opt((const uint8_t*)b64, b64_len, dst, sz, sz);
                    __asm__ volatile("" : : "r"(dst), "r"(rc) : "memory");
                }
                t1 = now_ns();
                t_r_sc[r] = (t1 - t0) / (double)iters;
            }

            qsort(t_c_def, rounds, sizeof(double), cmp_d);
            qsort(t_c_pool, rounds, sizeof(double), cmp_d);
            qsort(t_r_base, rounds, sizeof(double), cmp_d);
            qsort(t_r_opt, rounds, sizeof(double), cmp_d);
            qsort(t_r_sc, rounds, sizeof(double), cmp_d);

            int mid = rounds / 2;
            printf("%-10s sz=%7zu | %s(def)=%9.1f ns  %s(pool)=%9.1f ns | r_base=%9.1f ns  r_opt=%9.1f ns  r_sc=%9.1f ns\n",
                   pat_names[pat], sz, c_label, t_c_def[mid], c_label, t_c_pool[mid],
                   t_r_base[mid], t_r_opt[mid], t_r_sc[mid]);

            free(raw);
            free(dst);
            free(b64);
        }
    }
    return 0;
}
