#define CGLTF_IMPLEMENTATION
#include "../../cgltf.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

/* Deterministic FNV-1a 64-bit + full test dump for golden oracle verification */
static uint64_t fnv1a(const void* data, size_t n) {
	const uint8_t* p = (const uint8_t*)data;
	uint64_t h = 14695981039346656037ULL;
	for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ULL; }
	return h;
}

static const char b64_alpha[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void encode_b64(const uint8_t* raw, size_t n, char* out) {
	size_t j = 0;
	for (size_t i = 0; i < n; i += 3) {
		uint32_t v0 = raw[i];
		uint32_t v1 = (i + 1 < n) ? raw[i + 1] : 0;
		uint32_t v2 = (i + 2 < n) ? raw[i + 2] : 0;
		uint32_t tri = (v0 << 16) | (v1 << 8) | v2;
		out[j++] = b64_alpha[(tri >> 18) & 63];
		out[j++] = b64_alpha[(tri >> 12) & 63];
		out[j++] = (i + 1 < n) ? b64_alpha[(tri >> 6) & 63] : '=';
		out[j++] = (i + 2 < n) ? b64_alpha[tri & 63] : '=';
	}
	out[j] = '\0';
}

int main(void) {
	cgltf_options opt;
	memset(&opt, 0, sizeof(opt));

	/* 1. Every length 0..128 + large sizes (1024, 1025, 1026, 65536, 65537, 65538) */
	size_t extra[] = { 1024, 1025, 1026, 65536, 65537, 65538 };
	uint64_t agg_hash = 14695981039346656037ULL;
	size_t valid_cases = 0;

	for (size_t n = 0; n <= 128 + 6; ++n) {
		size_t sz = (n <= 128) ? n : extra[n - 129];
		uint8_t* raw = (uint8_t*)malloc(sz ? sz : 1);
		char* b64 = (char*)malloc(((sz + 2) / 3) * 4 + 1);
		uint64_t s = 0x9e3779b97f4a7c15ULL ^ (uint64_t)sz;
		for (size_t i = 0; i < sz; ++i) {
			s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
			raw[i] = (uint8_t)((s * 2685821657736338717ULL) >> 56);
		}
		encode_b64(raw, sz, b64);
		void* out = NULL;
		cgltf_result r = cgltf_load_buffer_base64(&opt, sz, b64, &out);
		if (r != cgltf_result_success) { fprintf(stderr, "FAIL valid sz=%zu r=%d\n", sz, r); return 1; }
		if (sz > 0 && memcmp(out, raw, sz) != 0) { fprintf(stderr, "MISMATCH sz=%zu\n", sz); return 1; }
		uint64_t h = fnv1a(out, sz);
		agg_hash ^= h; agg_hash *= 1099511628211ULL;
		free(out); free(raw); free(b64);
		valid_cases++;
	}

	/* 2. Exhaustive 256-byte single-char classification check across positions 0..3 */
	uint64_t cls_hash = 14695981039346656037ULL;
	int valid_chars = 0;
	for (int pos = 0; pos < 4; ++pos) {
		for (int byte_val = 0; byte_val < 256; ++byte_val) {
			char buf[5] = { 'A', 'A', 'A', 'A', '\0' };
			buf[pos] = (char)byte_val;
			void* sentinel = (void*)(uintptr_t)0xdeadbeefULL;
			void* out = sentinel;
			cgltf_result r = cgltf_load_buffer_base64(&opt, 3, buf, &out);
			uint8_t rec[5] = { (uint8_t)r, 0, 0, 0, (out == sentinel) ? 1 : 0 };
			if (r == cgltf_result_success) {
				memcpy(&rec[1], out, 3);
				free(out);
				if (pos == 0) valid_chars++;
			}
			cls_hash ^= fnv1a(rec, 5); cls_hash *= 1099511628211ULL;
		}
	}

	/* 3. Truncated / embedded-NUL / unpadded / garbage-tail edge cases */
	size_t edge_cases = 0;
	uint64_t edge_hash = 14695981039346656037ULL;
	/* size=0 with NULL base64 */
	{
		void* out = NULL;
		cgltf_result r = cgltf_load_buffer_base64(&opt, 0, NULL, &out);
		uint8_t b = (uint8_t)r;
		edge_hash ^= fnv1a(&b, 1); edge_hash *= 1099511628211ULL;
		free(out); edge_cases++;
	}
	/* unpadded valid tails: "QQ" (1B), "QUI" (2B), "QQ!!" (1B), "QUI!" (2B) */
	const char* unpadded[] = { "QQ", "QUI", "QQ!!", "QUI!", "AAAAQQ", "AAAAQUI" };
	size_t unpadded_sz[] = { 1, 2, 1, 2, 4, 5 };
	for (size_t k = 0; k < 6; ++k) {
		void* out = NULL;
		cgltf_result r = cgltf_load_buffer_base64(&opt, unpadded_sz[k], unpadded[k], &out);
		uint8_t b = (uint8_t)r;
		edge_hash ^= fnv1a(&b, 1); edge_hash *= 1099511628211ULL;
		if (r == cgltf_result_success) {
			edge_hash ^= fnv1a(out, unpadded_sz[k]); edge_hash *= 1099511628211ULL;
			free(out);
		}
		edge_cases++;
	}
	/* exact-length ASan-tight truncated strings for size=1..6 */
	for (size_t sz = 1; sz <= 6; ++sz) {
		size_t needed = (sz / 3) * 4 + (sz % 3 ? (sz % 3) + 1 : 0);
		for (size_t len = 0; len < needed; ++len) {
			char* tight = (char*)malloc(len + 1);
			memset(tight, 'Q', len);
			tight[len] = '\0';
			void* sentinel = (void*)(uintptr_t)0x12345678ULL;
			void* out = sentinel;
			cgltf_result r = cgltf_load_buffer_base64(&opt, sz, tight, &out);
			uint8_t rec[2] = { (uint8_t)r, (out == sentinel) ? 1 : 0 };
			edge_hash ^= fnv1a(rec, 2); edge_hash *= 1099511628211ULL;
			free(tight); edge_cases++;
		}
	}

	printf("ORACLE valid_cases=%zu agg_hash=0x%016llx valid_chars=%d cls_hash=0x%016llx edge_cases=%zu edge_hash=0x%016llx\n",
		valid_cases, (unsigned long long)agg_hash, valid_chars, (unsigned long long)cls_hash, edge_cases, (unsigned long long)edge_hash);
	return 0;
}
