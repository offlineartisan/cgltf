/*------------------------------------------------------------------------------
 * test_rattle_ffi.c : Direct C FFI parity test comparing cgltf's native
 * cgltf_load_buffer_base64 against proved Rattle kernels in libcgltf_rattle.so:
 *   - cgltf_rattle_decode_base64_base   (bit-buffer + 5-way branch ladder)
 *   - cgltf_rattle_decode_base64_opt    (256B LUT + bitwise-OR sign-bit check)
 *   - cgltf_rattle_decode_base64_sc_opt (256B LUT + short-circuit check)
 *----------------------------------------------------------------------------*/
#define CGLTF_IMPLEMENTATION
#include "../../cgltf.h"
#include "../include/cgltf_rattle.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char B64_ALPHA[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static size_t b64_needed_chars(size_t out_size) {
    size_t rem = out_size % 3;
    return (out_size / 3) * 4 + (rem ? rem + 1 : 0);
}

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

static int check_all_arms(const uint8_t* src, size_t src_len, size_t out_size, const char* label) {
    cgltf_options opt;
    memset(&opt, 0, sizeof(opt));

    void* sentinel = (void*)(uintptr_t)0xdeadbeefULL;
    void* c_out = sentinel;
    cgltf_result cr = cgltf_load_buffer_base64(&opt, out_size, (const char*)src, &c_out);

    size_t dst_alloc = out_size ? out_size : 1;
    uint8_t* d_base = (uint8_t*)malloc(dst_alloc);
    uint8_t* d_opt  = (uint8_t*)malloc(dst_alloc);
    uint8_t* d_sc   = (uint8_t*)malloc(dst_alloc);
    memset(d_base, 0x55, dst_alloc);
    memset(d_opt,  0x55, dst_alloc);
    memset(d_sc,   0x55, dst_alloc);

    int32_t rb = cgltf_rattle_decode_base64_base(src, src_len, d_base, dst_alloc, out_size);
    int32_t ro = cgltf_rattle_decode_base64_opt(src, src_len, d_opt, dst_alloc, out_size);
    int32_t rs = cgltf_rattle_decode_base64_sc_opt(src, src_len, d_sc, dst_alloc, out_size);

    int c_ok = (cr == cgltf_result_success);
    if ((rb == 0) != c_ok || (ro == 0) != c_ok || (rs == 0) != c_ok) {
        fprintf(stderr, "FAIL [%s] status mismatch: c=%d base=%d opt=%d sc=%d\n",
                label, (int)cr, rb, ro, rs);
        return 1;
    }
    if (c_ok) {
        if (out_size > 0) {
            if (memcmp(c_out, d_base, out_size) != 0 ||
                memcmp(c_out, d_opt, out_size) != 0 ||
                memcmp(c_out, d_sc, out_size) != 0) {
                fprintf(stderr, "FAIL [%s] byte mismatch (out_size=%zu)\n", label, out_size);
                return 1;
            }
        }
        free(c_out);
    } else {
        if (cr != cgltf_result_io_error || c_out != sentinel) {
            fprintf(stderr, "FAIL [%s] error behavior mismatch: cr=%d out_modified=%d\n",
                    label, (int)cr, c_out != sentinel);
            return 1;
        }
    }

    free(d_base);
    free(d_opt);
    free(d_sc);
    return 0;
}

int main(void) {
    size_t checks = 0;

    /* 1. Valid lengths 0..128 + large sizes with remainder 0, 1, 2 */
    size_t extra[] = { 1024, 1025, 1026, 65536, 65537, 65538 };
    for (size_t n = 0; n <= 128 + 6; ++n) {
        size_t sz = (n <= 128) ? n : extra[n - 129];
        uint8_t* raw = (uint8_t*)malloc(sz ? sz : 1);
        size_t b64_len = ((sz + 2) / 3) * 4;
        char* b64 = (char*)malloc(b64_len + 1);
        uint64_t s = 0x9e3779b97f4a7c15ULL ^ (uint64_t)sz;
        for (size_t i = 0; i < sz; ++i) {
            s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
            raw[i] = (uint8_t)((s * 2685821657736338717ULL) >> 56);
        }
        encode_b64(raw, sz, b64);
        if (check_all_arms((const uint8_t*)b64, b64_len, sz, "valid_roundtrip") != 0) {
            return 1;
        }
        /* Independent check against raw input */
        uint8_t* verify = (uint8_t*)malloc(sz ? sz : 1);
        int32_t ro = cgltf_rattle_decode_base64_opt((const uint8_t*)b64, b64_len, verify, sz ? sz : 1, sz);
        if (ro != 0 || (sz > 0 && memcmp(verify, raw, sz) != 0)) {
            fprintf(stderr, "FAIL independent roundtrip sz=%zu\n", sz);
            return 1;
        }
        free(verify);
        free(raw);
        free(b64);
        checks++;
    }

    /* 2. All 256 byte values at every position of bulk quad (size=3) and tails (size=1,2) */
    for (int pos = 0; pos < 4; ++pos) {
        for (int b = 0; b < 256; ++b) {
            uint8_t buf[5] = { 'Q', 'U', 'J', 'D', 0 };
            buf[pos] = (uint8_t)b;
            if (check_all_arms(buf, 4, 3, "all256_quad") != 0) return 1;
            checks++;
        }
    }
    for (int pos = 0; pos < 2; ++pos) {
        for (int b = 0; b < 256; ++b) {
            uint8_t buf[5] = { 'Q', 'Q', '=', '=', 0 };
            buf[pos] = (uint8_t)b;
            if (check_all_arms(buf, 4, 1, "all256_tail1") != 0) return 1;
            checks++;
        }
    }
    for (int pos = 0; pos < 3; ++pos) {
        for (int b = 0; b < 256; ++b) {
            uint8_t buf[5] = { 'Q', 'U', 'I', '=', 0 };
            buf[pos] = (uint8_t)b;
            if (check_all_arms(buf, 4, 2, "all256_tail2") != 0) return 1;
            checks++;
        }
    }

    /* 3. Unpadded / trailing-garbage cases */
    const char* unpadded[] = { "QQ", "QUI", "QQ!!", "QUI!", "AAAAQQ", "AAAAQUI", "TWFuQUI=" };
    size_t unpadded_sz[] = { 1, 2, 1, 2, 4, 5, 5 };
    for (size_t k = 0; k < 7; ++k) {
        size_t slen = strlen(unpadded[k]);
        if (check_all_arms((const uint8_t*)unpadded[k], slen, unpadded_sz[k], "unpadded") != 0) return 1;
        checks++;
    }

    /* 4. Exact-length tight NUL-terminated & non-NUL invalid inputs for C safety (ASan) */
    cgltf_options opt;
    memset(&opt, 0, sizeof(opt));
    for (size_t sz = 1; sz <= 9; ++sz) {
        size_t needed = b64_needed_chars(sz);
        for (size_t len = 0; len < needed; ++len) {
            char* tight = (char*)malloc(len + 1);
            memset(tight, 'A', len);
            tight[len] = '\0';
            void* sentinel = (void*)(uintptr_t)0x12345678ULL;
            void* out = sentinel;
            cgltf_result r = cgltf_load_buffer_base64(&opt, sz, tight, &out);
            if (r != cgltf_result_io_error || out != sentinel) {
                fprintf(stderr, "FAIL tight NUL sz=%zu len=%zu\n", sz, len);
                return 1;
            }
            /* Non-NUL invalid char at end of tight buffer */
            tight[len] = '!';
            out = sentinel;
            r = cgltf_load_buffer_base64(&opt, sz, tight, &out);
            if (r != cgltf_result_io_error || out != sentinel) {
                fprintf(stderr, "FAIL tight non-NUL sz=%zu len=%zu\n", sz, len);
                return 1;
            }
            free(tight);
            checks += 2;
        }
    }

    /* 5. Zero-size with NULL base64 */
    {
        void* out = NULL;
        cgltf_result r = cgltf_load_buffer_base64(&opt, 0, NULL, &out);
        if (r != cgltf_result_success) {
            fprintf(stderr, "FAIL size=0 NULL base64\n");
            return 1;
        }
        free(out);
        checks++;
    }

    printf("PASS: test_rattle_ffi (%zu parity + safety checks, 0 mismatches)\n", checks);
    return 0;
}
