/*------------------------------------------------------------------------------
 * cgltf_rattle.h : C ABI header for proved Rattle cgltf Base64 decoder kernels
 *
 * Links against `libcgltf_rattle.so` built from `rattle_opt/` on x86-64 Linux.
 * Every Rattle slice parameter (`&[u8]` / `&mut [u8]`) crosses the C ABI as an
 * explicit `(pointer, byte_length)` pair.
 *
 * Preconditions (enforced by Rattle's `requires` contracts on callers):
 *   - `src_ptr` and `dst_ptr` are non-NULL and do not alias.
 *   - `src_len >= (out_size / 3) * 4 + (out_size % 3 ? (out_size % 3) + 1 : 0)`.
 *   - `dst_len >= out_size`.
 *
 * Return value:
 *   - `0` on success (all required input characters are valid Base64);
 *   - `-1` if any character in the required input prefix is invalid.
 *----------------------------------------------------------------------------*/
#ifndef CGLTF_RATTLE_H
#define CGLTF_RATTLE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Proved scalar bit-buffer baseline (`cgltf_base::decode_base64_base`). */
int32_t cgltf_rattle_decode_base64_base(
    const uint8_t* src_ptr, size_t src_len,
    uint8_t* dst_ptr, size_t dst_len,
    size_t out_size);

/** Proved 256-entry LUT 4->3 decoder with bitwise-OR sign-bit check (`cgltf_opt::decode_base64_opt`). */
int32_t cgltf_rattle_decode_base64_opt(
    const uint8_t* src_ptr, size_t src_len,
    uint8_t* dst_ptr, size_t dst_len,
    size_t out_size);

/** Proved 256-entry LUT 4->3 decoder with short-circuit validation (`cgltf_opt::decode_base64_sc_opt`). */
int32_t cgltf_rattle_decode_base64_sc_opt(
    const uint8_t* src_ptr, size_t src_len,
    uint8_t* dst_ptr, size_t dst_len,
    size_t out_size);

#ifdef __cplusplus
}
#endif

#endif /* CGLTF_RATTLE_H */
