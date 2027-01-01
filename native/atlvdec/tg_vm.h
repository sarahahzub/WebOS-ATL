/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * TGVM: a small, totally generic stack VM.
 *
 * Bytecode is a stream of little-endian operations. The VM works on a 32-bit address
 * space; every memory read/write must stay inside the input blob, the VM stack or one
 * of its tracked heap allocations. Values on the stack are 32-bit. The input is one
 * memory region (blob start, blob length); the code region is the subset starting at
 * code_offset and running to the end of the blob.
 *
 * Instruction semantics (arguments are pushed left-to-right; the last pushed is popped first):
 *   HALT                 stack must hold [address, signed size]; size < 0 = failure, otherwise
 *                        address/size is the result (absolute address, may point into heap)
 *   PUSH_IMM32 imm       push imm
 *   ADD_IMM32 imm        top += imm (modulo 2^32; use negative/wrapped imm to subtract)
 *   ADD                  pop a, pop b, push a + b (modulo 2^32)
 *   MUL_IMM32 imm        top *= imm (low 32 bits, two's-complement)
 *   SAR_IMM32 imm        top = (int32_t)top >> imm, arithmetic; imm must be 0..31
 *   PUSH_SPECIAL id      push BLOB_BASE, VM_EIP, or SP (see below)
 *   MALLOC               pop tag, pop size (> 0); find allocation by tag in the pinned set
 *                        when the tag's high bit is set, otherwise in the per-run set; resize
 *                        it, or create a zeroed allocation; push address. Per-run allocations
 *                        are released after the run finishes; pinned allocations are reused
 *                        by tag and freed only at tg_vm_destroy()
 *   READ32               pop address, push *(uint32_t *)address
 *   WRITE32              pop target, pop value; *(uint32_t *)target = value
 *   REP_MOV              pop length, pop target, pop source; memmove(target, source, length)
 *   JZ                   pop delta, pop condition; if condition == 0, pc = eip + (int32_t)delta
 *                        (delta is signed and relative to the JZ instruction address)
 *   LIB_BASE             pop address of NUL-terminated library name; push load base or 0
 *
 * Special values for PUSH_SPECIAL:
 *   BLOB_BASE            base address of the whole input blob
 *   VM_EIP               absolute address of the executing PUSH_SPECIAL instruction
 *   SP                   address of the stack cell holding the value pushed by this instruction
 *
 * Encapsulation in an H.264 Annex-B access unit:
 *   SEI NAL: 00 00 00 01 | 06 (SEI) | RBSP(05 payloadType=user_data_unregistered |
 *            payloadSize | 16-byte UUID | TGVM payload | 80 rbsp_trailing_bits)
 *   with emulation-prevention bytes on the outer NAL.
 * The 16-byte UUID is tgvm_sei_uuid[16] (binary prefix "TGVM-ATL" in a UUID-shaped
 * value). The TGVM payload is:
 *   u32 crc32 | u32 code_len | code section (code_len bytes) | data payload ...
 * crc32 is the IEEE CRC-32 of the cleartext VM code section at offset 8, and that code section
 * is XOR-sealed in place. The data payload after the code is neither covered by the CRC
 * nor sealed. tg_vm_find parses Annex-B NAL units, extracts/unescapes the matching SEI
 * payload into the start of the NAL (leaving any clear CSD NAL prefix in place), verifies
 * the CRC and unseals the code section; on failure the input bytes are left untouched.
 * tg_vm_unwrap executes that verified cleartext payload. BLOB_BASE points at the payload
 * start and the code region is [8, 8 + code_len).
 */
#pragma once
#include <stdint.h>

#define TGVM_STACK_WORDS 1024
#define TGVM_DEFAULT_MAX_STEPS (64u << 20)       /* per-run instruction budget */
#define TGVM_DEFAULT_MAX_HEAP_BYTES (64u << 20)  /* total live tracked allocation capacity */
#define TGVM_DEFAULT_MAX_ALLOCS 256u             /* total live tracked allocations */
#define TGVM_SEI_UUID_STR "5447564d-2d41-544c-804d-000000000001"
extern const uint8_t tgvm_sei_uuid[16];

enum tg_vm_opcode {
	TGVM_HALT = 0,
	TGVM_PUSH_IMM32 = 1,
	TGVM_ADD_IMM32 = 2,
	TGVM_PUSH_SPECIAL = 3,
	TGVM_MALLOC = 4,
	TGVM_READ32 = 5,
	TGVM_WRITE32 = 6,
	TGVM_REP_MOV = 7,
	TGVM_JZ = 8,
	TGVM_LIB_BASE = 9,
	TGVM_ADD = 10,
	TGVM_MUL_IMM32 = 11,
	TGVM_SAR_IMM32 = 12,
};

enum tg_vm_special {
	TGVM_SPEC_BLOB_BASE = 0, /* base of the whole input blob */
	TGVM_SPEC_VM_EIP = 1,    /* absolute address of the executing instruction */
	TGVM_SPEC_SP = 2,        /* address of the pushed value's stack cell */
};

struct tg_vm_alloc;

/* All hooks are optional; tg_vm_init() uses malloc/mmap/free defaults and the loaded
 * library lookup via dl_iterate_phdr(). Custom allocators must return 32-bit addresses
 * on 64-bit hosts (for host tests, use the low-address default or mmap MAP_32BIT). */
struct tg_vm {
	uint32_t *stack;
	uint32_t stack_words;
	struct tg_vm_alloc *allocs; /* per-run allocations, released after each exec */
	struct tg_vm_alloc *pinned; /* pinned allocations, released by tg_vm_destroy() */
	unsigned live_allocs;       /* currently live unpinned allocations */
	unsigned pinned_allocs;     /* currently live pinned allocations */
	uint32_t max_steps;         /* per-run instruction budget (default 64M); 0 = unlimited */
	uint32_t steps_used;        /* instructions dispatched in the last run */
	uint64_t max_heap_bytes;    /* total tracked allocation capacity quota (default 64 MiB); 0 = unlimited */
	uint64_t heap_bytes;        /* current total tracked allocation capacity */
	uint32_t max_allocs;        /* total live tracked allocation count quota (default 256); 0 = unlimited */
	void *(*mem_alloc)(void *user, uint32_t size);
	void (*mem_free)(void *user, void *ptr);
	void *mem_user;
	uint32_t (*lib_lookup)(void *user, const char *name);
	void *lib_user;
};

int tg_vm_init(struct tg_vm *vm);
int tg_vm_init_ex(struct tg_vm *vm, void *(*alloc)(void *, uint32_t),
                  void (*release)(void *, void *), void *user);
void tg_vm_destroy(struct tg_vm *vm);

/* Run the code region [code_offset, code_offset + code_len) inside blob. blob is the single
 * input memory region (BLOB_BASE). out/out_len receive the absolute result address and size on
 * success (return 0). Unpinned allocations are freed after the run; pin any heap result that
 * must stay valid after this call. */
int tg_vm_exec(struct tg_vm *vm, uint8_t *blob, uint32_t blob_len, uint32_t code_offset,
               uint32_t code_len, uint8_t **out, uint32_t *out_len);

/* Find a TGVM SEI user_data_unregistered NAL in an H.264 Annex-B access unit: -1 none,
 * 0 at the buffer start, >0 offset of the SEI NAL start code (clear CSD prefix [0, offset)).
 * On success the unsealed TGVM payload is placed at buf[offset..offset+*payload_len) and
 * *payload_len is set; the input bytes are left unchanged when no valid container is found. */
int tg_vm_find(uint8_t *buf, uint32_t len, uint32_t *payload_len);

/* Run a verified (cleartext) TGVM payload at buf, normally the result of tg_vm_find.
 * Returns 1 on success, 0 if not a payload, -1 on error. Unpinned allocations are freed
 * after the run; pinned allocations stay live in vm until tg_vm_destroy(vm). */
int tg_vm_unwrap(struct tg_vm *vm, uint8_t *buf, uint32_t len, uint8_t **out, uint32_t *out_len);
