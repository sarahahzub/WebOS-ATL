/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * ARMv8 CRC32 fast path for TGVM container verification. Compiled separately with
 * -march=armv8-a+crc -marm; tg_vm.c only calls it when HWCAP2_CRC32 is present.
 */
#include <arm_acle.h>
#include <stdint.h>

struct arm_u32 {
	uint32_t v;
} __attribute__((packed, may_alias));

static inline uint32_t get32(const uint8_t *p)
{
	return ((const struct arm_u32 *) p)->v;
}

static inline void put32(uint8_t *p, uint32_t v)
{
	((struct arm_u32 *) p)->v = v;
}

static inline uint32_t prng_next(uint32_t *state)
{
	uint32_t x = *state;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*state = x;
	return x;
}

/* Unseal the code section in place, CRC the cleartext with the ARMv8 CRC32W/B
 * instructions, and return whether it matches expected. */
int tgvm_arm_unseal_crc(uint8_t *code, uint32_t code_len, uint32_t expected)
{
	uint32_t crc = 0xffffffffu, state = 0x9e3779b9u, i = 0;
	while (i + 8 <= code_len) {
		state = prng_next(&state);
		uint32_t lo = get32(code + i) ^ state;
		state = prng_next(&state);
		uint32_t hi = get32(code + i + 4) ^ state;
		put32(code + i, lo);
		put32(code + i + 4, hi);
		crc = __crc32w(crc, lo);
		crc = __crc32w(crc, hi);
		i += 8;
	}
	if (i + 4 <= code_len) {
		state = prng_next(&state);
		uint32_t v = get32(code + i) ^ state;
		put32(code + i, v);
		crc = __crc32w(crc, v);
		i += 4;
	}
	if (i < code_len) {
		state = prng_next(&state);
		for (uint32_t j = 0; i < code_len; i++, j++) {
			uint8_t c = code[i] ^ (uint8_t) (state >> (8 * j));
			code[i] = c;
			crc = __crc32b(crc, c);
		}
	}
	return ~crc == expected;
}
