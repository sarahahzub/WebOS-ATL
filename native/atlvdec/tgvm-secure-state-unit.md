# TGVM Secure State Unit (SSU) Format Specification

Status: Draft / implementation specification  
Version: 1  
Normative language: The key words **MUST**, **MUST NOT**, **REQUIRED**, **SHALL**,
**SHALL NOT**, **SHOULD**, **SHOULD NOT**, **RECOMMENDED**, **MAY**, and **OPTIONAL** in
this document are to be interpreted as described in RFC 2119 and RFC 8174.

Scope: The TGVM Secure State Unit wire format, the SSU Loader and TGVM
Secure Enclave in the WebOS-ATL Decoder Helper, and the SSU Producer side of
an external DRM Provider plugin.

## 1. Overview

The **TGVM Secure State Unit (SSU)** is a length-delimited, integrity-checked
carrier for a small stack-machine program and its associated data payload. It
is designed to travel as an H.264 Annex-B SEI user-data message (`payloadType
5`, `user_data_unregistered`) inside a video access unit (AU) and to be
recognized and executed by the ATL hardware-decode helper (`atlvdec`).

The word **Secure** in the name refers to two implementation properties:

1. the unit carries a CRC-32 integrity check and a deterministic XOR sealing
   transformation over its code section; and
2. the interpreter enforces a strict 32-bit memory model with bounds checks on
   every memory access, stack check on every push/pop, and validation of every
   control-flow target.

It is **not** a cryptographic container. The sealing transform is an
obfuscation/integrity checking layer, not encryption or authentication. See
section 9.

### 1.1 Actors, Modules, and Responsibilities

This specification uses role names for components. Function-level identifiers
are implementation details of a particular codebase and are not normative
interfaces.

| Actor / Module | Domain / process | Responsibilities | Trust boundary |
|---|---|---|---|
| **Content Application / Player** | Android Media3/ExoPlayer (or another player) | Demuxes media, negotiates DRM sessions, configures codecs, releases frames. Does not parse or execute SSUs. | Untrusted media/provider input; uses ATL's Android APIs |
| **DRM Provider (Provider)** | External DRM provider plugin loaded in the ATL Host Runtime | Implements the WebOS-ATL DRM provider contract; owns CDM/session and licence flow; processes protected samples. When it emits SSUs it acts in the **SSU Producer** role. | Trusted by the platform for DRM processing; output crosses to the Decoder Helper |
| **Platform CDM / Trusted Execution Environment (TEE)** | Vendor DRM library and hardware/OS trust domain | Performs DRM key handling, licence protocol, and protected decode/decryption services required by the Provider. Distinct from the TGVM Secure Enclave. | Platform/vendor security boundary |
| **ATL Host Runtime / Client Runtime** | App-side WebOS-ATL runtime (MediaDrm/MediaCrypto, MediaCodec, JNI hardware-decode bridge) | Mediates provider selection, protected sample decrypt calls, and MediaCodec queueing; prepends clear CSD NALs to the first video access unit and forwards access units over the decoder control channel. | App-side host trust boundary; may be compromised by app bugs, but it is not the media decoder helper |
| **Media Access Unit Channel** | Unix-domain control channel and H.264 Annex-B AU buffers | Carries access units, clear CSD prefix, and SSU SEI carriers from the ATL Host Runtime to the Decoder Helper. Is not a security boundary by itself; it is the transport medium. | Untrusted bytes from the host runtime to the helper; all bytes are validated by the SSU Loader |
| **Decoder Helper (`atlvdec`)** | 32-bit webOS helper process | Terminates the media feed stream; operates the SSU Loader, the TGVM Secure Enclave, and the Platform Media Decoder Pipeline; handles clear prefix forwarding and result submission. | Trusted media helper process; vulnerable to parser/VM faults if boundaries fail |
| **SSU Loader** | Module inside the Decoder Helper | Scans incoming Annex-B AUs, parses NAL/SEI syntax, matches the SSU UUID, removes emulation-prevention bytes, validates SSU payload length/header, verifies CRC and unseals code, and exposes the verified payload with the clear prefix offset. Does not execute bytecode. | Security boundary between untrusted media bytes and the Enclave; MUST fail closed and leave input untouched on failure |
| **SSU Sealer** | Module in the DRM Provider (Producer side) | Computes the SSU CRC over clear code, XOR-seals the code section, and constructs the Annex-B SEI `user_data_unregistered` carrier and marker VCL NAL. | Producer-side construction; has access to clear code before sealing |
| **SSU Verifier / Unsealer** | Module in the Decoder Helper (Loader side) | Reverses the sealing transform while checking the CRC over the cleartext code section; restores original bytes on mismatch; extracts the verified cleartext payload. | Enforces code integrity check; MUST NOT permit execution on mismatch |
| **TGVM Secure Enclave (SSU Enclave / Enclave)** | Bounded software execution context inside the Decoder Helper | Hosts the SSU Interpreter, Resource Governor, and Heap Manager. Executes only verified SSU payloads; enforces the 32-bit memory model, stack limits, instruction budget, and allocation quotas; returns a result descriptor or a fault. **It is a software execution enclosure, not hardware DRM or CPU TEE.** It MUST be co-resident in the same process and 32-bit address space as the Platform Media Decoder Pipeline (section 4.4). | Critical boundary: untrusted bytecode MUST remain within allowed regions and resource budgets |
| **SSU Interpreter** | Component of the TGVM Secure Enclave | Fetches and decodes opcodes 0–12, maintains program counter and stack pointer, applies exact stack effects, and raises deterministic faults. No native code execution. | Inside Enclave; MUST reject unknown/invalid instructions |
| **SSU Resource Governor** | Component of the TGVM Secure Enclave | Enforces the per-unit instruction budget, live tracked heap byte quota, and live allocation count quota; records per-run instruction usage. | Inside Enclave; protects helper availability and bounds memory use |
| **SSU Heap Manager** | Component of the TGVM Secure Enclave | Owns tagged per-run and pinned allocations, resizing/zeroing rules, lifetime cleanup, and heap accounting. | Inside Enclave; pinned allocations can outlive one unit but are bounded by context lifetime and quotas |
| **Platform Media Decoder Pipeline** | Starfish/NDL media pipeline inside the Decoder Helper | Consumes clear CSD parameter sets and decoded/processed access units or secure-state metadata; renders video on the TV. MAY retain pointers into pinned SSU heap state for the duration of a loaded decoder session. It MUST be co-resident in the same process and 32-bit address space as the TGVM Secure Enclave (section 4.4). | Platform media component; receives only outputs selected by the Decoder Helper |
| **Licence Service** | External network endpoint | Issues DRM licences during Provider/CDM session setup. Out of scope for SSU parsing/execution. | External network trust boundary |

Terminology conventions:

- **SSU Producer** means the DRM Provider when acting as the writer of an SSU.
- **SSU Consumer** means the Decoder Helper when acting as the reader/executor of an SSU.
- **Enclave** always means the TGVM Secure Enclave inside the Decoder Helper, not the platform CDM TEE.
- **Decoder Pipeline** means the Platform Media Decoder Pipeline.
- **Clear prefix** means any Annex-B NALs prepended before the SSU SEI NAL (normally SPS/PPS CSD).
- **Co-residency** means the TGVM Secure Enclave and the Platform Media Decoder
  Pipeline execute in one process and share one 32-bit virtual address space
  (section 4.4). It is a hard architectural invariant, not an optimization.

### 1.2 Design goals

- Transport an opaque VM state/program unit over the existing H.264 AU path
  without changing the media manifest, codec configuration, or wire protocol.
- Bound execution cost: every run MUST enforce the configured instruction
  budget, heap byte quota, and allocation count quota.
- Preserve same-process state handoff: the TGVM Secure Enclave and Platform
  Media Decoder Pipeline MUST cohabit one process/address space so reconstructed
  pointers and pinned state remain directly consumable by the decoder without
  serialization or relocation.
- Let a provider return a per-sample unit that ATL forwards as secure-pipeline
  video data; `atlvdec` executes the unit and feeds the resulting AU to the
  platform decoder.
- Keep the interpreter small, deterministic (apart from allocation addresses and
  external library-base lookup), and independent of DRM or media semantics.
- Make malformed or accidentally corrupted code fail closed.

### 1.3 Non-goals

- Cryptographic confidentiality or authenticity.
- Wall-clock execution time limits, per-syscall quotas, or accounting for the
  byte volume copied by `REP_MOV` beyond region-size bounds. Instruction
  budgets and allocation quotas are specified in section 7.
- Protecting the unit against a malicious producer that can change both code
  and checksum.
- Protecting secrets or authenticating the data payload; use CENC/CDM
  protection or an authenticated container for those properties.
- Providing a general-purpose operating-system ABI or native function call
  mechanism.
- Splitting the TGVM Secure Enclave and Platform Media Decoder Pipeline into
  separate processes or separate address spaces; that is outside this version
  and would require an explicit remote-handle/relocation protocol (section
  4.4).

---

## 2. Layered Format

The SSU is layered as follows:

```
Layer 4  Media access unit (H.264 Annex-B AU)
         [optional clear CSD NAL prefix][SEI NAL][marker VCL NAL]
Layer 3  SEI user_data_unregistered message
         NAL header 0x06 | payloadType 0x05 | payloadSize | UUID | SSU payload | 0x80
Layer 2  SSU payload
         u32 crc32 | u32 code_len | sealed code section | data payload
Layer 1  TGVM bytecode and data
Layer 0  32-bit VM address space (blob, stack, tracked heap)
```

### 2.1 Media AU layer

The unit is carried in an H.264 Annex-B access unit. In the ATL hardware
decode path an AU can have a clear codec-specific-data (CSD) prefix prepended
by the ATL MediaCodec bridge. The SSU carrier is located after any leading
clear NAL units.

Producer layout:

```
[00 00 00 01] [SEI NAL header 06] [SEI RBSP ...] [00 00 00 01] [65 80]
```

`[00 00 00 01] [65 80]` is a minimal marker IDR slice NAL appended by the
producer. It is not part of the SSU payload. It exists because ATL's
hardware-decode bridge classifies an access unit with no VCL NAL as a
codec-configuration-only packet and would hold it back instead of forwarding
it to `atlvdec`. the SSU Loader recognizes the SEI NAL before this marker and
never passes the marker to the platform decoder.

### 2.2 SEI layer

#### 2.2.1 NAL envelope

```
00 00 00 01                 Annex-B 4-byte start code
06                          NAL header: forbidden_zero_bit=0,
                            nal_ref_idc=00, nal_unit_type=000110 (SEI)
<EBSP bytes>                emulation-prevention-escaped SEI RBSP
```

The parser accepts 3-byte (`00 00 01`) or 4-byte (`00 00 00 01`) start codes
and scans at most 32 NAL units while looking for the SSU carrier. It stops at
the first VCL NAL (H.264 types 1–5).

#### 2.2.2 SEI message syntax

The SEI RBSP contains one or more SEI messages. The SSU uses one
`user_data_unregistered` message:

```
payloadType = 0x05                         (1 byte; values >=255 use 0xFF runs)
payloadSize = 16 + ssu_payload_len         (0xFF... encoding below)
uuid[16]                                   (see section 3)
ssu_payload[ssu_payload_len]               (see section 4)
rbsp_trailing_bits = 0x80
```

`payloadType` and `payloadSize` use the H.264 SEI variable-length encoding:

- For a value `N >= 255`: emit `floor(N / 255)` bytes of `0xFF`, then emit
  `N % 255` as the final byte.
- Examples: `16 -> 0x10`; `255 -> FF 00`; `300 -> FF 2D`.
- The parser MUST cap both values at `0x00FFFFFF` and MUST reject malformed or
  truncated encodings.
- A producer MUST NOT emit a `payloadSize` larger than the remaining NAL
  payload; a consumer MUST reject such a value.

#### 2.2.3 Emulation prevention

The whole SEI RBSP (payload type, size bytes, UUID, SSU payload, and trailing
bits) is converted to EBSP by inserting `0x03` after two consecutive zero
bytes whenever the next byte is `0x00`, `0x01`, `0x02`, or `0x03`. The
decoder reverses this by skipping an `0x03` that immediately follows two
zero EBSP bytes and resetting its zero-run counter.

Consequences:

- The SSU payload MUST NOT be modified semantically by the media layer.
- A consumer MUST remove emulation-prevention bytes before parsing SEI fields
  or the SSU payload.
- Encoded NAL size can exceed the raw payload size when the payload contains
  long zero runs or `00 00 01`-like patterns; producers SHOULD avoid large
  zero-filled regions when wire efficiency matters.

### 2.3 SSU payload layer

The bytes following the 16-byte UUID, after EBSP unescaping, are an SSU
payload:

```
offset  size       field
0       4          crc32          little-endian IEEE CRC-32 of cleartext code
4       4          code_len       little-endian length of sealed code section
8       code_len   code_section   XOR-sealed TGVM bytecode
8+clen  ...        data_payload   opaque producer data, untouched by sealing
```

Constants:

| Field | Value / rule |
|---|---|
| Minimum SSU payload | 8 bytes |
| `code_len` | `> 0` and `<= ssu_payload_len - 8` |
| Header endianness | little-endian |
| Code offset in payload/blob | `8` |
| BLOB_BASE | absolute address of payload byte `0` |
| Code region | `[8, 8 + code_len)` |

Normative validation rules:

- An SSU payload MUST contain at least 8 bytes; a shorter payload MUST NOT be
  treated as an SSU.
- `code_len` MUST be greater than zero and MUST be less than or equal to
  `payload_len - 8`; an implementation MUST reject any other value.
- The code section MUST start at payload offset 8. `crc32` and `code_len` MUST
  be stored little-endian and MUST occupy offsets 0 and 4 respectively.
- The data payload after the code section has no declared length field; the
  caller MUST supply the total verified payload length. The VM MAY read any
  byte in `[0, payload_len)` subject to the memory rules.
- A producer MUST place all executable bytecode in `[8, 8+code_len)` and MUST
  NOT rely on data-payload bytes being covered by the CRC check.

### 2.4 UUID

The `user_data_unregistered` UUID is a fixed 16-byte value. Its binary prefix
is deliberately readable ASCII while keeping valid UUID field shape:

```
String form: 5447564d-2d41-544c-804d-000000000001
```

| Byte offset | Hex | ASCII / meaning | UUID field |
|---:|---|---|---|
| 0 | `54` | `T` | time_low |
| 1 | `47` | `G` | time_low |
| 2 | `56` | `V` | time_low |
| 3 | `4d` | `M` | time_low |
| 4 | `2d` | `-` | time_mid |
| 5 | `41` | `A` | time_mid |
| 6 | `54` | `T` | time_hi_and_version; high nibble `5` (version-tagged shape) |
| 7 | `4c` | `L` | time_hi_and_version |
| 8 | `80` | variant bits `10xxxxxx` | clock_seq_hi_and_reserved |
| 9 | `4d` | `M` | clock_seq_low |
| 10–15 | `00 00 00 00 00 01` | node | node |

Bytes 0–7 read as `TGVM-ATL`. The UUID is a fixed opaque identifier in this
version; it is not derived from a real RFC 4122 v5 SHA-1 namespace even though
its version nibble is 5. Implementations MUST compare all 16 bytes exactly and
MUST ignore SEI messages carrying any other UUID. A producer MUST NOT assign
this UUID to a different wire layout without defining a new UUID/version.

---

## 3. Discovery and Verification State Machine

### 3.1 SSU Loader — access-unit discovery, extraction, and verification

The SSU Loader is the only module that parses untrusted media carrier bytes
and turns them into a verified SSU payload. It is driven by the Decoder Helper
for every video access unit. It does not execute bytecode.

Interface contract (expressed in actor terms):

- **Input:** mutable access-unit buffer and byte length.
- **Outputs:** discovery status and either
  - no SSU (`status = none`, input unchanged), or
  - clear-prefix offset and verified payload descriptor (payload length and
    compacted payload bytes at the SEI NAL start offset).
- **Allowed statuses:** none, found-at-zero, found-after-clear-prefix, or error.
- **Mutation:** on success the Loader MAY compact the verified payload into
  the input buffer at the SEI NAL start; on failure it MUST leave the input
  buffer unchanged.

State flow:

```
access unit bytes
  |
  v
locate first Annex-B start code at offset 0
  | fail -> return "none", input unchanged
  v
iterate up to 32 NAL units
  |
  +-- parse NAL header: forbidden bit MUST be 0; type = header & 0x1f
  |
  +-- if type == 6 (SEI):
  |      iterate SEI messages:
  |        parse payloadType and payloadSize (0xFF length encoding)
  |        if payloadType == 5 and payloadSize >= 16:
  |          compare 16-byte UUID to TGVM UUID
  |          if match:
  |            unescape payloadSize-16 bytes into temporary buffer
  |            SSU Verifier validates CRC and unseals code
  |            if valid:
  |              compact verified payload over the SEI NAL start
  |              return clear-prefix offset + payload length
  |            else discard temporary, leave input unchanged, continue
  |
  +-- if type in 1..5 (VCL slice / data partition): stop searching
  +-- if no next start code: return "none" unchanged
  +-- otherwise advance to next NAL (next start code)
```

Normative requirements:

- The SSU Loader MUST validate Annex-B NAL syntax, the NAL header forbidden
  bit, SEI payloadType/payloadSize bounds (capped at `0x00FFFFFF`), and exact
  16-byte UUID match before treating data as an SSU.
- CRC verification and unsealing MUST happen through the SSU Verifier on a
  temporary unescaped copy. A failed verification MUST NOT leave a partially
  modified input AU; the Loader MUST leave the input bytes untouched when
  reporting no SSU.
- On success the Loader MUST return the verified payload and MUST preserve the
  clear prefix `[0, offset)` byte-for-byte so the Decoder Helper can forward it
  separately to the Decoder Pipeline.
- The Loader MUST compact or otherwise expose the verified payload at the SEI
  NAL start offset, and MUST record its exact payload length. A caller MUST
  provide a writable access-unit buffer when compaction is used.
- The SSU Loader MUST NOT execute bytecode and MUST stop scanning after at most
  32 NAL units or when a VCL NAL (types 1–5) is encountered.
- The marker VCL NAL after the SEI MUST be ignored for payload extraction; the
  Loader MUST return as soon as it finds the SSU SEI.
- The SSU Producer SHOULD keep the clear prefix before the SEI small (for
  example, only required SPS/PPS NALs) so NAL parsing remains cheap.

### 3.2 SSU Enclave submission — execute a verified payload

The Decoder Helper submits a verified SSU payload to the TGVM Secure Enclave
through the Enclave submission interface. The submission interface MUST accept
only a verified clear payload and a payload length; it MUST NOT re-check the
CRC or unseal code (the SSU Loader/Verifier already did so).

Submission rules:

1. If the payload length is less than 8 bytes or `code_len` is zero, the
   Enclave MUST report "not an SSU payload" and MUST NOT execute code.
2. If `code_len > payload_len - 8`, the Enclave MUST fault with an invalid
   code-length error.
3. Otherwise the Enclave MUST run the bytecode region at payload offset 8 for
   `code_len` bytes with the entire payload as the single input region
   (`BLOB_BASE`), applying the resource limits of section 7.

A caller MUST NOT pass arbitrary attacker-controlled data directly to the
Enclave submission interface without the SSU Loader/Verifier stage (or an
equivalent verification of the SSU payload). An implementation MUST NOT permit
execution of sealed code without first verifying its CRC.

### 3.3 Enclave Core — generic execution service

The Enclave Core is the generic execution service exposed by the TGVM Secure
Enclave for a code region inside a memory blob. It MUST NOT perform container
or SEI parsing and MUST NOT perform CRC or sealing operations. It executes
`code_len` bytes at `code_offset` in `blob` with the whole `blob` as the single
input memory region (`BLOB_BASE`). It is used by the Enclave submission path
and by host-side conformance tests; callers MUST provide already-verified code
where integrity is required.

---

## 4. VM Architecture

### 4.1 Machine model

- 32-bit stack machine.
- 32-bit address space.
- One input memory blob (`blob`, length `blob_len`), including the SSU header
  and payload.
- One fixed stack of `TGVM_STACK_WORDS = 1024` 32-bit words (4096 bytes).
- Zero or more tracked heap allocations, split into per-run and pinned sets.
- No general-purpose registers; intermediate values live on the stack or in
  blob/heap memory.
- Instruction stream is a byte stream; immediates and memory values are
  little-endian 32-bit words on the supported little-endian targets.

### 4.2 Initial state and lifecycle

Enclave context lifecycle (owned by the Decoder Helper):

```
Enclave context creation:
  allocate stack (1024 words), zero it, require stack address + size < 4 GiB
  install default SSU resource policy (section 7)
  allocs = pinned = NULL; live_allocs = pinned_allocs = 0

One SSU execution (Enclave run):
  pc = 0; ip = 0; sp = 0; steps_used = 0
  result descriptor = null
  execute until HALT success or fault, enforcing resource policy
  release per-run allocations (always, success or fault)
  report result descriptor on HALT success, or fault status

Enclave context teardown:
  free remaining per-run allocations (normally none)
  free pinned allocations
  release stack and reset context
```

State variables during execution:

| Variable | Type | Meaning |
|---|---|---|
| `pc` | uint32 | Next code byte offset relative to code start (`code_offset`) |
| `ip` | uint32 | Offset of the currently executing opcode byte |
| `sp` | int | Number of valid stack words; MUST remain `0..1024` |
| `stack[0..sp-1]` | uint32 | Value stack; stack[0] is bottom, stack[sp-1] is top |
| `allocs` | linked list | Per-run tagged allocations |
| `pinned` | linked list | Pinned tagged allocations |
| `steps_used` | uint32 | Instructions dispatched in the current/last run |
| `heap_bytes` | uint64 | Sum of capacities of all live tracked allocations |

The SSU Interpreter MUST zero the stack when the Enclave context is created,
but is not required to re-zero it between runs. Programs MUST NOT depend on old
stack contents surviving between runs.

### 4.3 Stack conventions and instruction encoding

Instructions are encoded as:

```
u8 opcode
[u32 immediate]     present only for opcodes with an immediate
```

All implied 32-bit operands are little-endian. "Stack" notation below lists
values from bottom to top (top is the next word popped).

Normative stack/encoding primitives:

```
PUSH(v): if sp == 1024 -> fault "stack overflow"; stack[sp++] = v
POP(v):  if sp == 0    -> fault "stack underflow"; v = stack[--sp]
IMM(v):  if pc + 4 > code_len -> fault "truncated immediate";
         v = LE32(code + pc); pc += 4
```

- The engine MUST check stack capacity before every push and MUST check for an
  empty stack before every pop.
- An implementation MUST fault with `fell off end` if `pc` reaches `code_len`
  without executing `HALT`.
- An implementation MUST fault with `unknown opcode` for every opcode value
  outside 0..12.
- An implementation MUST decode immediates as little-endian unsigned 32-bit
  values and MUST fault on truncated immediates.
- Unless the instruction's definition explicitly says otherwise, every fault
  MUST terminate the current run and return an error status to the caller.

### 4.4 Process Co-location Invariant (normative)

The **TGVM Secure Enclave** and the **Platform Media Decoder Pipeline** MUST
cohabit the same operating-system process and the same 32-bit virtual address
space. They are two architectural modules of one Decoder Helper instance, not
separate processes. This is a **hard co-residency invariant** of the SSU
design: without it, the scheme does not function.

Rationale and normative consequences:

1. **Shared address-space contract.** The SSU can return `HALT` results whose
   addresses point into the input blob, the VM stack, or tracked heap
   allocations (including pinned allocations). The Platform Media Decoder
   Pipeline consumes those addresses directly after the Enclave run returns.
   An address from one process MUST NOT be interpreted by a decoder in another
   process; doing so is a use-after-free/invalid-pointer class defect and MUST
   be rejected by design.
2. **Retained pinned state.** The Platform Media Decoder Pipeline MAY retain
   pointers into pinned SSU heap allocations beyond the end of a single run
   (for example, secure-state metadata or TEE context objects reconstructed
   by a PlayReady secure pipeline). Those objects MUST remain valid at the same
   virtual addresses while the decoder pipeline is loaded. The Enclave context
   and its pinned heap MUST therefore live in the same process as the decoder
   and MUST outlive the decoder session only until the Decoder Helper tears
   down both together (section 4.2).
3. **Direct secure-state handoff.** `HALT` result descriptors are passed as
   native pointers/lengths from the Enclave to the Decoder Pipeline without
   inter-process serialization, re-addressing, or a remote memory broker. Any
   implementation that places the Enclave, the pinned heap, or the decoder
   pipeline in different processes MUST be rejected as non-conformant.
4. **Lifecycle coupling.** The Enclave context is created per loaded decoder
   session and destroyed only after the Platform Media Decoder Pipeline has
   completed its unload and released references to pinned state. Splitting
   their lifetimes across processes or independently destroying the Enclave
   while the decoder still holds pinned pointers MUST NOT occur.
5. **Future evolution.** A future out-of-process architecture MAY be specified
   only with an explicit handle table, IPC transport, and pointer-relocation
   protocol. It is outside this version; implementations MUST NOT claim SSU
   compliance while silently separating the Enclave and the decoder pipeline
   across process boundaries.

The Decoder Helper MUST enforce this co-residency invariant by construction:
the SSU Enclave and the Platform Media Decoder Pipeline are linked into the
same 32-bit helper process and share its address space; no supported
configuration or deployment mode MAY split them.

---

## 5. Instruction Set

An implementation MUST implement opcodes 0–12 with the exact stack effects,
wraparound rules, bounds checks, and fault conditions specified below. An
implementation MUST NOT add implicit side effects, register state, or native
calls beyond those specified. Producers SHOULD generate only defined opcodes
and SHOULD keep execution within the configured resource budgets.

Opcode table (numeric values are stable wire values):

| Opcode | Value | Immediate | Stack effect (bottom → top) | Summary |
|---|---:|---|---|---|
| `TGVM_HALT` | 0 | none | `[address, signed_size]` → result | Successful terminal state |
| `TGVM_PUSH_IMM32` | 1 | u32 | `[] → [imm]` | Push immediate |
| `TGVM_ADD_IMM32` | 2 | u32 | `[a] → [a + imm]` | Add immediate modulo 2^32 |
| `TGVM_PUSH_SPECIAL` | 3 | u32 id | `[] → [value]` | Push BLOB_BASE / VM_EIP / SP |
| `TGVM_MALLOC` | 4 | none | `[size, tag] → [addr]` | Tagged allocation / resize |
| `TGVM_READ32` | 5 | none | `[addr] → [value]` | Bounds-checked 32-bit load |
| `TGVM_WRITE32` | 6 | none | `[value, target] → []` | Bounds-checked 32-bit store |
| `TGVM_REP_MOV` | 7 | none | `[source, target, length] → []` | Bounds-checked overlap-safe move |
| `TGVM_JZ` | 8 | none | `[condition, signed_delta] → []` | Relative jump if condition == 0 |
| `TGVM_LIB_BASE` | 9 | none | `[name_addr] → [base]` | Lookup loaded library base |
| `TGVM_ADD` | 10 | none | `[b, a] → [a + b]` | Add two stack words modulo 2^32 |
| `TGVM_MUL_IMM32` | 11 | u32 | `[a] → [a * imm]` | Multiply by immediate, low 32 bits |
| `TGVM_SAR_IMM32` | 12 | u32 | `[a] → [(int32_t)a >> imm]` | Arithmetic right shift |

### 5.1 `HALT` (opcode 0)

Encoding: `00`

Semantics:

- Requires `sp == 2` exactly (`stack[0]` = result address, `stack[1]` =
  result length). Extra stack words fault (`HALT needs address,size`).
- `size = stack[1]` interpreted as signed 32-bit. `size < 0` faults
  (`HALT negative result size`).
- `[address, size)` MUST be wholly contained in one allowed memory region
  (input blob, VM stack, or a live tracked allocation). `size == 0` requires
  `address` to be at a valid region boundary including one-past-end.
- On success, returns `0` from the engine with `*out = address`,
  `*out_len = size`. The result MAY point into blob, stack, or any heap
  allocation.
- `HALT` MUST NOT release pinned allocations; per-run cleanup MUST happen
  after return, whether the run succeeds or faults.

### 5.2 `PUSH_IMM32` (opcode 1)

Encoding: `01 imm32`

- Pushes immediate as an unsigned 32-bit value (bits are unchanged if viewed
  as two's complement).
- MUST fault on truncated immediate or stack overflow.

### 5.3 `ADD_IMM32` (opcode 2)

Encoding: `02 imm32`

- Pops `a`, pushes `(uint32_t)(a + imm)`.
- Wraparound modulo 2^32; subtraction is expressed by adding the two's
  complement negative immediate (e.g. `0xffffffff` for `-1`).
- MUST fault on truncated immediate, stack underflow, or stack overflow.

### 5.4 `PUSH_SPECIAL` (opcode 3)

Encoding: `03 id32`

Special identifiers:

| ID | Name | Pushed value |
|---:|---|---|
| 0 | `TGVM_SPEC_BLOB_BASE` | Absolute 32-bit address of `blob` (payload start in the Enclave submission interface) |
| 1 | `TGVM_SPEC_VM_EIP` | Absolute address of this `PUSH_SPECIAL` instruction (`blob + code_offset + ip`) |
| 2 | `TGVM_SPEC_SP` | Absolute address of the stack cell that receives the pushed value (`&stack[sp]` before push) |

- An unknown id MUST fault (`unknown special`).
- `SP` is the address of the stack slot where the pushed address itself is
  stored; a program can read/write that cell within stack bounds.
- `VM_EIP` is the instruction address, not the address of the next
  instruction. It is typically used to derive addresses of literal data
  embedded immediately after code (`VM_EIP + delta`).

### 5.5 `MALLOC` (opcode 4)

Encoding: `04`

Stack input: `[size, tag]` (push `size`, then `tag`; `tag` is popped first).

Semantics:

1. Pop `tag`, pop `size`. `size == 0` faults (`MALLOC size 0`).
2. If `tag & 0x80000000` is set, select the **pinned** allocation list;
   otherwise select the **per-run** allocation list. Lists and tags are
   separate namespaces because the high bit is part of the tag.
3. Search selected list for an equal `tag`:
   - If found, resize/reuse:
     - If `size <= capacity`: keep the same pointer. If the new size differs
       from the old logical size, zero the newly exposed region (grow) or the
       truncated tail (shrink), then update logical size.
     - If `size > capacity`: allocate a new zeroed block, copy the old
       `min(old_size, size)` bytes, free the old block, update pointer,
       address, size, capacity.
   - If not found: allocate a zeroed block of `size`, record tag and address.
4. Require the returned pointer + size to fit in the 32-bit address space.
5. Push the allocation start address.

Allocation lifetime:

- Per-run allocations are released after the current the Enclave Core returns,
  including on faults.
- Pinned allocations survive across runs in the same the Enclave Context and are
  freed by Enclave context teardown.
- Reusing a tag with the same size preserves existing contents; creating a
  new allocation zeroes all bytes.
- Before creating a new allocation, the engine MUST enforce `max_allocs` and
  `max_heap_bytes`; before growing an existing allocation beyond its capacity,
  it MUST enforce the byte quota delta. On quota failure the engine MUST fault
  and MUST leave heap state unchanged.
- A failed allocation MUST NOT increment allocation counts, `heap_bytes`, or
  `steps_used` beyond the faulting instruction's accounting.

### 5.6 `READ32` (opcode 5)

Encoding: `05`

- Pop `addr`; validate `[addr, addr+4)` lies in one allowed region.
- Read a 32-bit little-endian value and push it.
- MUST fault on underflow, stack overflow, or out-of-bounds address
  (`READ32 outside allowed memory`).

### 5.7 `WRITE32` (opcode 6)

Encoding: `06`

Stack input: `[value, target]` (push value, then target; target popped first).

- Pop `target`, pop `value`.
- Validate `[target, target+4)` lies in one allowed region.
- Write `value` as a 32-bit little-endian word.
- MUST fault on underflow or out-of-bounds target (`WRITE32 outside allowed
  memory`).

### 5.8 `REP_MOV` (opcode 7)

Encoding: `07`

Stack input: `[source, target, length]` (push source, target, length).

- Pop `length`, pop `target`, pop `source`.
- If `length == 0`: no-op, and **no address validation is performed** (the
  three operands are still popped).
- If `length > 0`: validate `[source, source+length)` and
  `[target, target+length)` each inside an allowed region; then perform an
  overlap-safe move (copy semantics equivalent to a bidirectional memory
  move).
- MUST fault on underflow or either range out of bounds (`REP_MOV outside
  allowed memory`).

### 5.9 `JZ` (opcode 8)

Encoding: `08`

Stack input: `[condition, signed_delta]` (push condition, then delta).

- Pop `delta`, pop `condition`.
- If `condition != 0`: no branch; execution continues at the opcode after
  `JZ`.
- If `condition == 0`: compute `target = (int64_t)ip + (int32_t)delta`, where
  `ip` is the code offset of the `JZ` opcode itself. Require
  `0 <= target < code_len`; otherwise fault (`JZ target outside code`).
  Set `pc = target`.
- There is no dedicated unconditional jump opcode; pushing `condition=0`
  before `JZ` yields an unconditional branch. Loops are built with a
  conditional `JZ` out and an unconditional `JZ` back.
- A nonzero condition MUST ignore an invalid delta (no target check is
  performed in that path).

### 5.10 `LIB_BASE` (opcode 9)

Encoding: `09`

- Pop `addr`, interpreted as the address of a NUL-terminated library name.
- Find the enclosing allowed region and require the NUL terminator to occur
  before the end of that same region; otherwise fault (`LIB_BASE name outside
  allowed memory` / `LIB_BASE unterminated name`).
- Call the configurable library-lookup hook if provided; otherwise use the
  process loader's loaded-object enumeration, matching either the full object
  path or its basename by exact string equality and accepting only bases
  `<= 0xffffffff`.
- Push the base address, or `0` if not found. A missing library is not an
  engine fault; programs conventionally branch on `0` with `JZ`.
- The lookup MUST NOT load, unload, or call into the named library.

### 5.11 `ADD` (opcode 10)

Encoding: `0a`

- Pop `a` (top), pop `b` (next); push `a + b` modulo 2^32.
- Commutative in value, but both operands MUST exist (`stack underflow` if
  fewer than two words).

### 5.12 `MUL_IMM32` (opcode 11)

Encoding: `0b imm32`

- Pop `a`; push low 32 bits of `a * imm` (unsigned 32-bit multiplication;
  identical bit result to signed two's-complement multiplication).
- Wraparound modulo 2^32.
- MUST fault on truncated immediate, underflow, or overflow.

### 5.13 `SAR_IMM32` (opcode 12)

Encoding: `0c imm32`

- `imm` MUST be `0..31`; `imm > 31` faults (`SAR_IMM32 shift count`).
- Pop `a`; push arithmetic right shift of the signed 32-bit interpretation
  `(int32_t)a >> imm` (sign-extending; differs from logical shift for negative
  values).
- MUST fault on truncated immediate, invalid shift count, underflow, or
  overflow.

---

## 6. Memory Model and Security Boundaries

### 6.1 Address space

The VM operates in a 32-bit address space. At the Enclave Core entry the engine
computes four 64-bit boundaries:

- `in_start = (uintptr_t)blob`, `in_end = in_start + blob_len`
- `st_start = (uintptr_t)vm->stack`, `st_end = st_start + stack_words*4`

If either region cannot be represented below 4 GiB, execution fails before
fetching code (`address space is not 32-bit`). On 64-bit hosts the default
allocator uses `MAP_32BIT` so default stack/heap addresses satisfy this
constraint; custom allocators MUST also return low addresses.

Allowed memory regions for a memory access:

1. **Input blob**: `[BLOB_BASE, BLOB_BASE + blob_len)` — includes SSU header,
   sealed/cleartext code, and data payload. In normal ATL use `BLOB_BASE` is
   the verified SSU payload start; in direct the Enclave Core tests it is the
   supplied blob.
2. **VM stack**: `[stack_base, stack_base + stack_words*4)`.
3. **Every live tracked allocation**: `[al->start, al->start + al->size)`,
   including both per-run and pinned allocations.

Every `READ32`, `WRITE32`, `REP_MOV` (nonzero length), `HALT` result range,
`LIB_BASE` name region, and `MALLOC` result address MUST be checked against
this set. A range MUST be contained entirely within a **single** region; a
range that crosses region boundaries MUST be rejected. `addr + len` overflow
past 2^32 MUST be rejected. Unaligned 32-bit access MAY be allowed; bytes MUST
be interpreted little-endian on the supported targets.

Writeability notes:

- The input blob MUST be writable by VM instructions within its bounds. This
  includes the code section region; the engine MUST NOT be relied upon to
  enforce W^X or make code pages read-only. Bytecode MAY self-modify if it
  knows the address and chooses to do so.
- Per-run and pinned heap allocations are writable within their size.
- The stack is writable within its 4096-byte range, including old values left
  from previous runs.

### 6.2 Stack discipline

- Stack capacity MUST be fixed at 1024 words; pushes MUST check `sp >= 1024`,
  and pops MUST check `sp <= 0`.
- Instructions have fixed stack effects shown in section 5; no instruction
  implicitly cleans extra words except `HALT` requiring exactly two words and
  `JZ` consuming its two operands.
- `SP` exposes the address of a stack slot as a 32-bit pointer; stack memory is
  therefore observable through normal `READ32`.

### 6.3 Heap allocation and pinning

- Tags are 32-bit identifiers. Bit 31 (`0x80000000`) selects the persistent
  pinned namespace; tags with bit 31 clear select the per-run namespace.
- Tags are reused by exact equality; resizing MAY change the returned pointer
  when growing beyond capacity.
- Per-run allocations are auto-released after every run; pinned allocations
  live until Enclave context teardown. Callers that keep pointers in native decoder
  objects across runs MUST pin them and MUST keep the Enclave context alive
  until those references are released. Because of the process co-location
  invariant (section 4.4), per-session Enclave lifetime MUST match the loaded
  Starfish/NDL decoder session in the same Decoder Helper process.
- There MUST NOT be a per-tag reference count or automatic cleanup of pinned
  tags. Quotas (`max_allocs`, `max_heap_bytes`) bound total pinned growth;
  otherwise pinned tags persist until Enclave context teardown.

### 6.4 Execution isolation

The VM MUST NOT execute native code and MUST NOT provide any syscall, file,
network, thread, signal, or arbitrary native-call instruction. The only
process-visible side effects available to bytecode are:

- reads/writes inside the three allowed region classes above;
- `MALLOC`/free/resize through the VM allocator hooks;
- `LIB_BASE` reads the process's loaded-library list and returns a base
  address (or calls a host-configured lookup callback);
- fault/error messages to stderr and optional instruction-trace messages to
  stderr when explicitly enabled by the diagnostic runtime environment switch
  or compile-time diagnostic build;
- the `HALT` output pointer/length returned to the native caller.

However, the SSU program is **not** a security sandbox against an untrusted
program: bounds prevent out-of-bounds host memory corruption, but bytecode is
trusted to perform arbitrary computation inside the allowed memory, can
allocate unbounded memory, can loop indefinitely (no instruction/cycle budget),
can read/write its own blob/payload and pinned state, and can observe absolute
addresses via `BLOB_BASE`/`VM_EIP`/`SP`/`LIB_BASE`. A malicious or buggy SSU
can cause denial of service in the helper process.

---

## 7. Resource Limits and Execution Governance

Every execution MUST be governed by explicit resource budgets. The budgets are
fields in the Enclave Context, initialized to safe defaults by Enclave context initialization and
Enclave context initialization, and MAY be tightened or disabled by the host after
initialization. A value of `0` in a limit field MUST be interpreted as
"unlimited" for that resource; implementations SHOULD leave the defaults
enabled unless the host explicitly requires otherwise.

| Field | Type | Default | Meaning |
|---|---|---:|---|
| `max_steps` | `uint32_t` | `TGVM_DEFAULT_MAX_STEPS` = `64 << 20` (67,108,864) | Maximum VM instructions dispatched per run; `0` = unlimited |
| `steps_used` | `uint32_t` | 0 | Instructions dispatched in the last run (success or fault) |
| `max_heap_bytes` | `uint64_t` | `TGVM_DEFAULT_MAX_HEAP_BYTES` = `64 << 20` (64 MiB) | Maximum sum of capacities of all live tracked allocations (per-run + pinned); `0` = unlimited |
| `heap_bytes` | `uint64_t` | 0 | Current sum of capacities of all live tracked allocations |
| `max_allocs` | `uint32_t` | `TGVM_DEFAULT_MAX_ALLOCS` = `256` | Maximum number of simultaneously live tracked allocations (per-run + pinned); `0` = unlimited |

### 7.1 Instruction budget

- The engine MUST count every dispatched opcode, including `HALT` and
  instructions that fault. Immediately before dispatching an instruction when
  `max_steps != 0` and `steps_used == max_steps`, the engine MUST fault with
  `instruction budget exceeded` at the pending instruction address.
- A budget of `N` therefore permits at most `N` instructions. A program whose
  `HALT` is the `N`-th instruction MUST succeed; a program needing an `(N+1)`-th
  instruction MUST fault with `steps_used == N`.
- `steps_used` MUST be reset to `0` at the start of every the Enclave Core run and
  MUST reflect the number of instructions actually dispatched before returning,
  whether the run succeeds or faults.
- `max_steps == 0` MUST disable the step limit. Default limits MUST be non-zero.
- The instruction counter MUST be local to the execution loop and checked with
  a single compare/branch per dispatched opcode; profiling MUST confirm low
  overhead (see section 7.4).

### 7.2 Heap byte quota

- `heap_bytes` MUST equal the sum of `capacity` (the backing store size, not the
  current logical `size`) over all live allocations in both `allocs` and
  `pinned` lists. New allocations MUST be zero-filled and counted at their full
  requested size; growing an allocation beyond its capacity MUST add the delta
  `new_size - old_capacity`; shrinking logical size within capacity MUST NOT
  reduce `heap_bytes`.
- Before creating a new allocation or growing an existing allocation, the
  engine MUST check that `heap_bytes + delta <= max_heap_bytes` (when
  `max_heap_bytes != 0`) without 64-bit overflow. If the check fails, `MALLOC`
  MUST fault with `MALLOC heap quota exceeded` and MUST leave the allocation
  list and `heap_bytes` unchanged.
- Allocation backing memory MUST only be obtained after all quota checks pass;
  a failed `mem_alloc` MUST NOT change `heap_bytes`.
- Per-run allocations released after a run MUST subtract their capacities from
  `heap_bytes`; pinned allocations release their capacity only on
  Enclave context teardown.

### 7.3 Allocation count quota

- Before creating a new tagged allocation, the engine MUST check
  `live_allocs + pinned_allocs < max_allocs` (when `max_allocs != 0`). If the
  count is already at the limit, `MALLOC` MUST fault with
  `MALLOC allocation quota exceeded` and MUST leave state unchanged.
- Resizing or reusing an existing tag MUST NOT consume an additional allocation
  slot.
- Per-run allocations MUST decrement the live count when released after each
  run; pinned allocations MUST remain counted until Enclave context teardown.

### 7.4 Enforcement order and profiling requirements

- `MALLOC` MUST enforce, in order: `size != 0`; existing-tag growth byte quota;
  new-allocation count quota; new-allocation byte quota; then allocate.
- Quota and budget failures MUST be reported through the normal VM fault path,
  MUST release per-run allocations as usual, and MUST stop execution.
- Default values MUST accommodate the reference firtree stream: measured
  `1920x1080` needs ~6.7M instructions and ~6.3 MiB tracked heap; `4096x2160`
  needs ~27.9M instructions and ~26.6 MiB tracked heap.
- Implementations MUST keep the per-instruction check local and cheap; the
  reference implementation uses a local `used` counter and single
  compare/branch. Host A/B profiling (same process, alternating limited and
  unlimited runs) measured less than ~1% overhead at `320x142` and
  `1920x1080`; future changes SHOULD re-profile and MUST NOT introduce
  per-instruction heap allocation, function calls, or atomics.

---

## 8. Sealing, Integrity, and Verification Protocol

### 8.1 Sealing transformation

Only the code section `[8, 8+code_len)` is sealed and checked. The header
(`crc32`, `code_len`) and data payload are not transformed.

The XOR keystream is generated by xorshift32:

```
state = 0x9e3779b9
next():
  x = state
  x ^= x << 13      (mod 2^32)
  x ^= x >> 17      (logical)
  x ^= x << 5       (mod 2^32)
  state = x
  return x
```

Sealing/unsealing operation (self-inverse XOR; no separate key):

```
pos = 0
while pos + 4 <= code_len:
    k = next()
    word = LE32(code + pos) ^ k
    store LE32(code + pos, word)
    pos += 4
if pos < code_len:
    k = next()
    for j = 0..(code_len - pos - 1):
        code[pos+j] ^= (k >> (8*j)) & 0xff
```

Properties:

- The same function MUST both seal and unseal; sealing is self-inverse XOR.
- The seed MUST be fixed at `0x9e3779b9`; the keystream is public and identical
  for every SSU.
- Tail bytes MUST use successive low bytes of one 32-bit state output.
- The data payload MUST be copied untouched after the code section and MUST NOT
  be sealed or included in the CRC.

### 8.2 CRC-32 tamper check

- Algorithm MUST be IEEE 802.3 CRC-32, reflected polynomial `0xEDB88320`,
  initial value `0xFFFFFFFF`, final complement (`~crc`), little-endian 32-bit
  storage at payload offset 0.
- Coverage: exactly the **cleartext** code section (`code_len` bytes at
  payload offset 8, including literal data embedded inside the code section by
  the producer).
- Not covered: UUID/SEI envelope (the UUID is matched separately during
  discovery), header `crc32`/`code_len`, data payload after code, marker VCL
  NAL, clear CSD prefix.
- Verification by the SSU Verifier:
  1. validate `payload_len >= 8`, `code_len > 0`, `code_len <= payload_len-8`;
  2. XOR-unseal code words while computing CRC;
  3. compare `~crc == stored_crc`;
  4. on mismatch, XOR-seal code bytes back to original form and return
     mismatch.
- The SSU Loader runs verification on a temporary extracted payload. If it
  fails, the original AU buffer MUST be left completely unchanged.
- On ARMv8 systems that advertise CRC32 in the hardware capability vector, a
  separately compiled ARMv8-CRC acceleration module uses the CRC32W/CRC32B
  instructions; otherwise the portable slicing-by-8 table path is used. Both
  paths MUST use identical XOR keystream and CRC definitions.
- CRC is a **tamper/error detection** check only: it detects accidental
  corruption and mismatches, not a deliberate attacker who can recompute the
  CRC after editing code. CRC-32 is NOT collision-resistant and MUST NOT be
  presented or evaluated as a MAC, signature, or cryptographic integrity
  mechanism.

### 8.3 Trust and verification boundary

```
DRM Provider (SSU Producer / SSU Sealer)
  constructs SSU payload: crc32 over clear code, XOR-sealed code section
  wraps in SEI user_data_unregistered message with EBSP escaping
  appends marker VCL NAL
        |
        v
ATL Host Runtime / Client Runtime
  queues protected sample, prepends clear CSD prefix on first AU
  forwards AVD_FEED to Decoder Helper
        |
        v
Decoder Helper -> SSU Loader
  validate NAL/SEI syntax, UUID, payload length
  EBSP-unescape -> SSU payload
  SSU Verifier checks CRC while unsealing code
  on success: verified payload descriptor + clear-prefix offset
  on failure: input unchanged, no execution
        |
        v
Decoder Helper (orchestration)
  forward clear CSD prefix separately to Decoder Pipeline (if offset > 0)
  submit verified payload to TGVM Secure Enclave
        |
        v
TGVM Secure Enclave (SSU Interpreter + Resource Governor + Heap Manager)
  enforce memory, stack, instruction-budget, and allocation quotas
  execute payload from code offset 8
  HALT -> result descriptor (address, length) to Decoder Helper
        |
        v
Decoder Helper -> Platform Media Decoder Pipeline
  feed result to Starfish/NDL; release pinned state on session teardown
```

The Enclave submission interface and Enclave Core MUST NOT verify the CRC or
unseal the code themselves; they MUST trust only a payload verified by the SSU
Loader/Verifier or an equivalent trusted verifier. The SSU Loader mutates the
caller buffer on success when compaction is used (the verified payload replaces
the SEI NAL bytes and the code is cleartext); the caller MUST provide a
writable buffer. The clear prefix before the returned offset MUST remain
untouched.

---

## 9. Security Considerations / Threat Model

### 9.1 What the SSU protects against

- Accidental truncation, malformed SEI framing, wrong UUID, invalid length
  fields, and illegal opcodes/operands.
- Out-of-bounds reads/writes from bytecode: all `READ32`/`WRITE32`/`REP_MOV`/
  `HALT`/`LIB_BASE` accesses are range-checked to blob, stack, or tracked
  allocations; 32-bit address overflow is rejected.
- Stack underflow/overflow and invalid JZ targets.
- Accidental code-section corruption via CRC-32 mismatch: the SSU Verifier
  restores the sealed bytes, the SSU Loader leaves the access unit unchanged,
  and the Enclave is not invoked.

### 9.2 What the SSU does NOT protect against

- **No confidentiality or authenticity**: XOR sealing is reversible with a
  fixed public keystream; there is no key, MAC, signature, cipher, or nonce.
  Anyone who can rewrite the SSU can recompute CRC-32 and reseal the code.
- **No header or payload integrity**: data payload and length fields are not
  covered by the CRC; only the code section is checked. Producers MUST NOT
  treat the data payload as authenticated.
- **Replay**: no unit sequence number, timestamp, session binding, or nonce;
  a valid SSU can be replayed.
- **No anti-debug/anti-trace**: a diagnostic trace facility MAY log every
  instruction (program counter, opcode name, stack pointer, top of stack) to
  stderr when explicitly enabled at runtime or compiled in; tracing MUST be
  treated as a diagnostic feature and MUST NOT be enabled in hardened
  production deployments.
- **Bounded, not absolute, DoS resistance**: the default per-run instruction
  budget, heap byte quota, and allocation count quota bound execution and
  memory, but limits MAY be disabled by a host setting a field to `0`, and
  there is no wall-clock timeout or byte-copy budget for a single `REP_MOV`.
  Operators SHOULD set tighter limits appropriate to the stream and MUST keep
  defaults non-zero in production.
- **Payload confidentiality/integrity**: data payload bytes are neither sealed
  nor CRC-covered and MUST NOT contain secrets or be relied upon as
  authenticated state.
- **Not a native-code sandbox boundary for trusted caller APIs**: `LIB_BASE`
  reveals loaded-library base addresses to bytecode and the caller; `SP`,
  `BLOB_BASE`, and `VM_EIP` expose process addresses. Any caller using the
  returned `HALT` pointer/size MUST treat it as trusted only to the extent the
  producing SSU is trusted.
- **Resource-limit configuration is trusted host policy**: implementations
  MUST initialize limits to the non-zero defaults and SHOULD expose only
  controlled configuration to administrators; bytecode MUST NOT be able to
  modify limit fields (`max_steps`, `max_heap_bytes`, `max_allocs`).
- **Memory safety is only for the Enclave address checks**: VM writes to the
  input blob can modify code/data inside the payload; caller-provided blob and
  callback allocator/library hooks remain trusted native code. A caller that
  passes a read-only buffer to the SSU Loader or Enclave submission interface
  violates the API contract.

### 9.3 Security boundary summary

| Boundary | Enforcement |
|---|---|
| Media carrier → SSU | NAL start code, forbidden bit, SEI type 6, payloadType 5, UUID match, 0x00FFFFFF caps, max 32 NALs, VCL stop |
| SSU payload → VM | min 8 bytes, nonzero `code_len`, `code_len <= payload_len-8` |
| Code integrity | CRC-32 while unsealing; mismatch restores/leaves input untouched |
| VM stack | 1024 words; push/pop checks; HALT exactly 2 words |
| VM memory | per-access range check in one of blob/stack/tracked allocation; no >32-bit addresses |
| VM control flow | PC bounded by code_len; JZ target bounded; no fallthrough past end |
| VM execution budget | per-run instruction count MUST stop at `max_steps` (default 64M); `steps_used` observed |
| VM heap budget | live tracked capacity MUST stay <= `max_heap_bytes` (default 64 MiB); live allocations <= `max_allocs` (default 256) |
| Native process | No native code execution/syscalls; only VM allocator, blob/stack/heap, and `LIB_BASE` lookup |
| Process co-location | TGVM Secure Enclave + Platform Media Decoder Pipeline MUST share one process and one 32-bit address space; cross-process pointer handoff is forbidden |

---

## 10. Producer/Consumer Integration Summary

### 10.1 SSU Producer (DRM Provider)

- The DRM Provider's SEI wrapper module constructs the Annex-B
  `user_data_unregistered` NAL with UUID
  `5447564d-2d41-544c-804d-000000000001`, performs H.264 emulation-prevention
  escaping, and appends the minimal marker IDR slice NAL.
- The PlayReady secure-state backend builds the SSU payload
  `crc32 | code_len | sealed code | original ibpi result` and passes it to the
  SSU Sealer/SEI wrapper.
- The fir-tree test provider builds the fir-tree H.264 I_PCM TGVM payload
  (same SSU header, CRC, and sealing) and passes it to the SSU Sealer/SEI
  wrapper.
- The Provider reports secure-pipeline output mode for protected video; the
  ATL Host Runtime therefore forwards the SSU sample through the normal
  protected-sample path.

### 10.2 SSU Consumer (Decoder Helper / atlvdec)

- The Decoder Helper's video-feed handling for both Starfish and NDL paths
  invokes the SSU Loader before forwarding every video access unit.
- If the SSU Loader finds an SSU at `offset > 0`, the Decoder Helper MUST
  forward the clear CSD prefix `[0, offset)` as its own clear packet to the
  Decoder Pipeline, then submit the verified payload to the TGVM Secure
  Enclave.
- If found at offset 0, the Decoder Helper MUST submit the payload directly.
- If no SSU is found, the original access unit MUST be forwarded unchanged.
- One Enclave context persists per loaded decoder session. The Decoder Helper
  MUST keep that context alive across AUs and MUST tear it down on session
  unload, after the Platform Media Decoder Pipeline releases references to
  pinned SSU state. The TGVM Secure Enclave and Platform Media Decoder
  Pipeline MUST be co-resident in the same Decoder Helper process and 32-bit
  address space (section 4.4); otherwise pinned pointers and secure-state
  handoff cannot work. Default resource limits MUST be installed at context
  creation; the Decoder Helper MAY lower `max_steps`, `max_heap_bytes`, or
  `max_allocs` before executing a stream.

### 10.3 Reference implementation modules (non-normative)

- Consumer implementation: WebOS-ATL Decoder Helper (`native/atlvdec`), SSU
  Loader/Verifier, TGVM Secure Enclave core, SSU ARMv8 CRC accelerator, host
  conformance tests.
- Producer implementation: DRM Provider plugin modules for SEI wrapping,
  PlayReady secure-state composition, and fir-tree test stream generation.
- The normative contract is the layered wire format in sections 2–5, the
  resource policy in section 7, and the sealing/verification rules in section
  8; file names or function symbols are intentionally not part of the
  interface contract.
