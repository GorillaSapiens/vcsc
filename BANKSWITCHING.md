```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

# VCSC Bankswitching ABI

This document defines VCSC's public contract for selector-controlled cartridge
banks and automatic cross-bank C calls. Mapper-specific hardware details remain
in `libraries/vcs/<MAPPER>/`, but the call-site and return-frame rules below are
shared ABI.

## Status

The descriptor ABI in this document is the public ABI for `$bankcall`.
The compiler, assembler, and linker emit the three-byte `.banktarget` field.
F8/F8SC/F6/F6SC/F4/F4SC, BF/BFSC/DF/DFSC/EF/EFSC/EFF, SB, X07, FA, DPC,
FA2-24/28, JANE, 0840, UA, UASW, 0FA0, WD, WF8, 3F, 3E, 3EX, FC, F0, and E0
use the descriptor ABI: their bank-local trampolines consume the
destination descriptor directly and carry a baked source descriptor on the
hardware stack where the source is statically known. E7 instead uses one
fixed-bank trampoline and saves the current lower mapping from a RIOT shadow.

No new mapper should be designed around the old PC-derived form.

## Stella cartridge coverage

Source audit against Stella `7.0-1038-gfb8838d8d` (`fb8838d8d6bcc44a2b66e1eb83a5030d3e3763c0`).
Stella's `src/emucore/Bankswitch.hxx` (`BSList`) supplies the public names;
`CartCreator.cxx` distinguishes cartridge implementations from multicart slicing.
On the VCSC side, coverage means a maintained ROM-building profile in
[`libraries/vcs`](libraries/vcs/README.md) (`*/mapper*.c26`). The simulator
uses the linked topology; its mapper-specific dispatch is in `simulator/main.cpp`.
This is a source inventory, not a claim that every hardware feature or ROM size was tested.
For ROM decoding and byte-exact reassembly coverage, see the separate
[disassembler guide](disassembler/README.md).

When adding a mapper, update this inventory, the library profile and diagnostic
documentation, and the public signature catalog. Check disassembler detection
and byte-exact reassembly independently; a raw-byte round trip does not certify
mapper support. Document any simulator or disassembler limitations explicitly.

| Status | Count | Stella names |
| --- | ---: | --- |
| VCSC profile | 38 | `0840`, `0FA0`, `2K`, `3E`, `3E+`, `3EX`, `3F`, `4K`, `4KSC`, `BF`, `BFSC`, `CV`, `DF`, `DFSC`, `DPC`, `E0`, `E7`, `EF`, `EFSC`, `EFF`, `F0`, `F4`, `F4SC`, `F6`, `F6SC`, `F8`, `F8SC`, `FA`, `FA2`, `FC`, `FE`, `JANE`, `SB`, `UA`, `UASW`, `WD`, `WF8`, `X07` |
| No VCSC profile | 14 | `03E0`, `4A50`, `AR`, `BUS`, `CDF`, `CM`, `CTY`, `DEVC`, `DPC+`, `ELF`, `GL`, `MDM`, `MVC`, `TVBOY` |
| Bad-dump variant | 1 | `WDSW`: same `CartridgeWD` implementation as `WD`; Stella corrects the bank order of the 8K+3 dump. VCSC targets ordinary WD. |
| Loader choices | 8 | `AUTO`; `2IN1`, `4IN1`, `8IN1`, `16IN1`, `32IN1`, `64IN1`, `128IN1`. Stella selects a game from the multicart, then loads its underlying cartridge type. |
| Conditional listing | 1 | `CUSTOM` is guarded by `CUSTOM_ARM`; not a standard-build profile. |

That accounts for all 61 ordinary list entries and the conditional 62nd.
The reverse comparison finds one VCSC-only profile: **OMNI**. Stella's `DEVC`
is not an alias: `CartDevCard.hxx` specifies six writable 4K windows, whereas
OMNI has seven read-only windows and a writable window at `$1000`.

Compatibility details that affect profile selection:

- **WF8** uses one write port at `$1FF8`. The bank-call descriptor is the
  stored byte (`$00` for physical bank 0, `$04` for bank 1), not a hotspot
  address. Both banks use the same `$F000–$FFFF` window.

- **3E+ is distinct from both 3E and 3EX.** `Cart3EPlus.cxx` uses the top two
  selector bits to choose one of four 1K segments and the low 6 bits for the 1K
  ROM bank or 512-byte RAM bank (`$3F` ROM, `$3E` RAM). The VCSC profile keeps
  startup ROM bank 0 at `$1C00` for bank calls. Compiler-managed `swapram`
  exposes the same 64 physical RAM banks (32 KiB) in one configured window.
  The 256 selector values are not separate storage: IDs that differ only in
  their top two bits address the same physical bank in different windows.
  Stella classic 3E has 32 × 1K RAM banks; VCSC allows 256. For Stella above
  classic 3E bank 31 use **3EX**, which sizes its RAM from image byte `size-6`
  (count minus one) in 1K units.
- **E7** builds the 16 KiB variant. The resident trampoline restores lower ROM
  or 1 KiB RAM after nested calls without changing the independent 256-byte
  RAM page selector. The disassembler also models the 8 and 12 KiB variants.
- **EFF** reuses EF's ROM selectors and adds a 2 KiB I²C EEPROM. The library's
  byte API and EEPROM diagnostic are tested in Stella, not `vcsc-sim`.
- **SB** supports both 128 KiB and 256 KiB. Stella uses SB as the fallback at
  these sizes, not the `SB\0\0` metadata written by VCSC.
- **FA2 is partial**: VCSC emits clean 24K/28K payloads. Stella also handles
  wrapped images and Harmony flash persistence (`CartFA2.cxx`). **E0** is a
  supported but deliberately constrained placement model: VCSC keeps banks 6/7
  resident and switches the lower pair.

## Bank identity is not an address

A CPU address identifies where code executes, not which physical cartridge bank
contains it. Small existing cartridges sometimes give each logical bank a
distinct linker address, but that stops scaling once multiple physical banks are
linked for the same CPU window.

The bank-call ABI therefore never infers source or destination bank identity
from a target address or return PC.

The linker already knows the placement bank of both caller and callee. Each bank
participating in `$bankcall` also has a one-byte **bank-call descriptor**.
That descriptor is opaque outside the mapper-specific bank-call implementation.
It may be, for example:

- the low byte of a selector hotspot;
- the byte that must be written to a selector register;
- an indexed-selector offset;
- a logical/physical bank ID used by a stateful mapper; or
- any other one-byte value that lets that mapper select or restore the bank.

The generic linker must carry the descriptor; it must not interpret it.

## Direct-call encoding

A same-bank direct call remains an ordinary three-byte 6507 `JSR`.

A cross-bank direct call occupies six linked bytes:

```asm
    JSR __bankcall
    .word target
    .byte destination_descriptor
```

VCSC source/assembler output may continue to spell the three bytes following the
`JSR` as a linker-owned `.banktarget target` field. Under this ABI,
`.banktarget` occupies **three bytes**: the 16-bit target CPU address followed by
the destination bank-call descriptor supplied by the linker.

The 16-bit word answers **where in the selected bank** to enter. The descriptor
answers **which mapper state/bank must be selected**. The two facts are
independent, and several physical banks may legitimately contain the same target
CPU address.

This linked call bundle normally occupies six bytes. When present, it may cross
an ordinary 256-byte page, but it may not be split across allocation regions or
banks.

Compiler-generated C calls use this generic inline-target form when the selected
profile declares `$bankcall`. Per-target legacy JSR trampoline entries are
reserved for explicit assembly direct cross-bank JSRs. For 3F, 3E, and 3EX, the
linker may remove the payload and keep a plain `JSR` only when it proves the
fixed-ROM callee preserves or restores the caller's mapping; see the linker
manual for the exact proof and stack/cycle constraints.

## Source descriptor and trampoline instances

The source descriptor is not stored at the call site. Each replicated
mapper-specific bank-call trampoline instance has the descriptor for its owning
source bank baked into that instance.

This is intentional. Repeating the source descriptor at every call site wastes
ROM and would require decoding two values when the trampoline already knows
which bank copy is executing.

A mapper's trampoline copies may therefore differ at explicit source-descriptor
patch bytes. Any instruction bytes fetched while a bank switch is taking effect
must still be identical at the same CPU addresses in the old and new mappings.
Mapper implementations are responsible for arranging descriptor-specific bytes
only where they are consumed before the corresponding switch, or otherwise
cannot corrupt post-switch instruction fetch.

## Cross-bank call frame

On entry, the trampoline must read the complete inline target word and
destination descriptor **before switching away from the caller bank**. It then
advances the caller's real stacked JSR return PC by three bytes so the final
`RTS` resumes after the inline payload. The adjustment is full 16-bit arithmetic
and must handle page carry correctly.

Before selecting the destination, the trampoline pushes its baked-in source
bank-call descriptor onto the 6507 hardware stack. It then arranges a synthetic
return to the mapper's bank-return path and transfers control to the destination
target.

Conceptually, while the callee is running, the relevant stack nesting is:

```text
caller real JSR return
source bank-call descriptor
synthetic return to __bankreturn
```

The callee uses an ordinary `RTS`. That consumes the synthetic return address,
leaving the source descriptor immediately available to the bank-return path.
The return path consumes that descriptor, restores the source mapper state, and
then performs the final ordinary `RTS` to the caller's unchanged logical
continuation PC.

Nested cross-bank calls compose naturally because each invocation carries its
own source descriptor in LIFO order.

The implementation must preserve the normal VCSC A:X return-value contract.
Hardware-stack sizing must include the extra one-byte source descriptor carried
by each active cross-bank call, in addition to the synthetic return machinery.

## Mapper contract

### Fixed-bank void tail calls

An eligible C26 void tail call to a different code region is initially emitted
as an ordinary inline-target bankcall followed by RTS, with a zero-byte
`__voidtail$V1$` proof marker. The linker may replace that entire tail with JMP
only after proving that the target is permanently visible and preserves the
suspended caller's mapping. The existing resident-call proof currently covers
the canonical fixed final windows of 3F, 3E and 3EX; unproved mapper/topology
cases retain their normal bridge. A fixed entry point alone is insufficient if
its body changes the lower-window mapping before returning.

This is an AST-authorized transformation, not an assembly JSR/RTS peephole.
Memory-return objects, callers containing assembly and ordinary non-tail
calls retain their existing barriers. Assembly-sensitive callees are candidates
only at a root-body fallthrough across code regions, using a separate
`__voidtail$V1$checked$` marker. They require the additional bounded instruction
proof described below; the ordinary mapping-only proof cannot authorize their
tail conversion. Argument setup and logical call/activation
edges remain unchanged. Linker checks protect addressable payloads, return
instructions, branches, relocations and replica layouts before shrinking code.
The opcode and control relocation both change to JMP so physical-stack
accounting sees the actual tail transfer. Failed proofs retain JSR/banktarget/RTS.

For checked candidates, the linker follows both branch outcomes and symbolic
direct jumps through permanently visible, non-replicated code. Every reachable
RTS must preserve or restore the caller's ROM descriptor. Register intervals
and symbolic zero-page spills track restoration values across the chain.
Unknown instructions, JSR, stack operations, indirect jumps, raw stack reads,
unknown writes and exhausted traversal limits reject the proof. Symbolic data
reads retain their object-access contract; indirect reads additionally require
a locally established pointer high byte excluding the CPU stack page and
16-bit wraparound. Relocated immediates are never mistaken for object contents.
The proof is bounded to 128 instructions per path and 256 visited states.
Failed checked proofs may still use ordinary resident JSR relaxation, but
never tail relaxation. Mixed ordinary/tail logical edges retain the ordinary
frame charge; only edges whose emitted calls are all marked JMPs receive zero
additional hardware frames. Recursion and lifetime checks retain those edges.

A mapper may opt into `$bankcall` only when one byte is sufficient to
identify the mapper state needed to enter and later restore each participating
compiled-code bank under VCSC's supported topology.

For each participating bank, the mapper profile must provide a one-byte
bank-call descriptor using `$bankcall_descriptor:<byte>`. The ABI requirement is
the mapper-defined value; generic linker code carries it without interpreting its
meaning.

The mapper-specific `bankcall.s26` owns the interpretation of the byte.

The mapper-specific `entry.s26` owns reset-entry normalization for migrated
descriptor-ABI mappers. The fragment is variable length and may be empty when
hardware already guarantees the startup mapping, as with 3F/3E/3EX/FC/F0/E0. When selector
normalization is required, the linker replicates the maintained entry bytes ahead
of the ordinary vector handler so reset reaches the runtime only after the
canonical startup bank/state is visible. Selector-read entries spell the
absolute-NOP access as raw `op0C`, avoiding any dependency on assembler
`--illegal` mode.

Examples of useful descriptor choices include:

- F8/F6/F4, FA, FA2, DPC and JANE: selector-hotspot low byte;
- 0840: `$00` or `$40`, suitable as an offset from `$0800`;
- UA/UASW: `$20` or `$40`, suitable as an offset from the mapper's selector
  base;
- 0FA0: `$A0` or `$C0`, suitable for the canonical selector aliases;
- X07: `$0D`, `$1D`, …, `$FD`, suitable as offsets from `$0800`;
- SB: physical file-bank index as an offset from `$0800`, using reads to
  avoid writes to the underlying TIA;
- WD: `1` or `2`, selecting the two relocation-safe compiler arrangements via
  raw `op1C` absolute-X reads from `$0038` (`$39` / `$3A`);
- 3EX: lower selectable ROM bank number `$00-$FE`; `$FF` identifies the fixed
  final bank and is handled as the no-switch sentinel by the mapper trampoline;
- FC: physical bank number `$00-$FF`; the mapper stages `descriptor & 3` at
  `$1FF8`, `descriptor >> 2` at `$1FF9`, then accesses `$1FFC` to commit;
- a write-selected mapper: the exact selector value to write; and
- F0: physical bank ID `$00-$0F`; the mapper-specific trampoline computes
  `(destination-source)&15` `$1FF0` advances on call and the inverse advance on
  return. Hardware powers up in physical bank 15;
- E0: canonical state `0`, `1`, or `2` for banks 0/1, 2/3, or 4/5 respectively;
  resident banks 6/7 use `$FF` and preserve the current canonical state.

Dynamic read-selected mappers use raw undocumented `op1C` absolute-X NOP reads, with the descriptor carried in X. This preserves A and flags and avoids an assembler `--illegal` dependency. Mapper profiles must keep every selector-base-plus-descriptor address within one 256-byte page so the indexed access cannot take a page-cross path.

These are mapper choices, not generic ABI encodings. Code outside the mapper's
bank-call implementation must never assume that a descriptor is a hotspot byte,
offset, bank number, or bit field.

For an incremental mapper such as F0, the destination descriptor identifies the
target bank. The source descriptor pushed by the caller identifies the bank to
restore. The bank-return code executes in the destination bank's trampoline
copy, whose own baked descriptor identifies the current bank, so the mapper can
compute the reverse transition without inferring anything from the return PC.

F0 reserves 96 bytes (`$060`) at `$FF00-$FF5F` in every bank for this
replicated transition. Ordinary code is capped below `$FEE0` so no allocated
function can execute through CPU `$FFF0`, whose cartridge bus address `$1FF0`
would itself advance the mapper.

E0 deliberately exposes only three relocation-safe mapper states: `[0,1,6,7]`,
`[2,3,6,7]`, and `[4,5,6,7]`. Banks 0/2/4 have canonical origin `$1000`, banks
1/3/5 `$1400`, bank 6 `$1800`, and fixed bank 7 `$1C00`. Cross-state calls
switch the lower pair together. Because resident bank 6 or 7 may itself make a
nested cross-state call, E0 keeps one RIOT-RAM byte containing only canonical
state 0/1/2; the trampoline pushes/restores that byte instead of inferring state
from the resident bank identity. Descriptor `$FF` means resident/preserve state.
Hardware reset already supplies state 2, so the mapper entry fragment is empty.
Arbitrary handwritten E0 selector combinations are outside this automatic-call
ABI unless they restore a canonical state and synchronize the state byte. E0
reserves 112 bytes (`$070`) of replicated transition corridor per physical 1K
bank.

If a mapper needs more state than one descriptor byte can represent, it does not
fit this ABI as written. It must use a mapper-specific calling contract or a
future explicitly wider ABI rather than overloading the 16-bit code address.

## Linker responsibilities

For an explicitly cross-bank direct call, the linker must:

1. identify caller and callee placement banks from relocation/layout metadata;
2. reject the call if the selected mapper does not support automatic bank calls;
3. emit/fill the callee's one-byte destination descriptor in the inline payload;
4. redirect the `JSR` to the caller bank's fixed mapper-specific bank-call entry;
5. ensure that trampoline instance carries the caller bank's baked source
   descriptor; and
6. account for the six-byte indivisible call bundle and the additional hardware
   stack byte.

A call whose caller and callee resolve to the same bank remains an ordinary
`JSR`; it must not pay the bank-call overhead merely because the mapper supports
bankswitching.

Ordinary cross-bank `JMP` is not an ABI. Application/direct `JMP` targets must
remain in the same physical bank; the linker never creates mapper-changing JMP
trampolines. The only mapper-changing one-way jump generated by the toolchain is
startup/reset: a replicated vector bridge may run the mapper's `entry.s26`
normalization fragment, then performs an ordinary absolute `JMP` to the handler
in the canonical startup bank/state.

## Manual mapper changes

Automatic bank calls assume that execution enters a trampoline instance while
its owning bank/mapping is actually active. Handwritten code that changes mapper
state behind the compiler/linker's back is responsible for restoring a state
consistent with the executing compiled-code region before using automatic
cross-bank calls.

This rule is especially important for stateful or segmented mappers. Hardware
may permit many more mappings than are useful for ordinary compiled 6507 code;
VCSC only needs to support mapper states that preserve the link address assigned
to compiled code.
