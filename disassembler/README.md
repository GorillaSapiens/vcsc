```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

# vcsc-disas

`vcsc-disas` is the VCSC Atari 2600/6507 cartridge disassembler. It reads a
raw cartridge `.bin` and writes VCSC assembler source (`.s26`) that is intended
to reconstruct the original cartridge **byte for byte** with `vcsc-as`.

Exact reconstruction outranks pretty output. When an interpretation is not
safe, the disassembler emits the original bytes with `.byte` rather than
inventing code or data semantics.

## Basic use

```sh
./disassembler/vcsc-disas game.bin
./disassembler/vcsc-disas -o game.s26 game.bin
./assembler/vcsc-as --hex=game.hex game.s26
```

Without `-o`, `game.bin` produces `game.s26`. `-o -` writes assembly to
standard output. On success, `vcsc-disas` writes a short confirmation to
standard error naming the output file (or `stdout` for `-o -`). On failure it
prints the specific diagnostic followed by `Failure, disassembly not written`.
Use `--help` for the complete current option list and `-V` or `--version` for
build/version information.

`vcsc-as` direct assembly currently writes Intel HEX rather than a raw cartridge
file. The development utility described below performs that flattening and the
exact comparison automatically.

## Analysis overrides and hints

Inference is deliberately conservative. When a ROM uses information the static
analyzer cannot recover, command-line hints can supply it without editing the
generated source:

```sh
./disassembler/vcsc-disas \
    --mapper f8sc \
    --origin 0:0xD000 --origin 1:0xF000 \
    --reset-bank 1 \
    --entry 0:0xD234 \
    --data 0:0xD800-0xD8FF \
    --pointer 0:0xD900-0xD91F \
    --table 0:0xDA00-0xDA3F \
    --video ntsc --controller0 joystick --controller1 paddles \
    game.bin
```

Supported mapper overrides are `1k`, `2k`, `4k`, `4ksc`, `f8`, `f8sc`, `f6`,
`f6sc`, `f4`, `f4sc`, `bf`, `bfsc`, `df`, `dfsc`, `ef`, `efsc`, `eff`, `sb`, `x07`,
`fa`, `fa2`, `dpc`, `wd`, `wdsw`, `fc`, `f0`, `wf8`, `e0`, `e7`, `3e`, `3e+`, `3f`, `gl`,
`cm`, `cv`, `jane`, `0840`, `ua`, `uasw`, `0fa0`, `fe`, `ar`, and `omni`.
`--origin BANK:ADDRESS`, `--entry BANK:ADDRESS`,
`--code BANK:START-END`, `--data BANK:START-END`, `--table BANK:START-END`, and
`--pointer BANK:START-END` are repeatable. The bank may be omitted for a one-bank
cartridge. Numbers accept decimal, `0x` hex, or `$` hex; quote `$` forms in a
shell so the shell does not treat them as variable references.

`--container 2IN1|4IN1|8IN1|32IN1` is the legacy CLI spelling for forcing an
N-in-1 mapper topology. Internally these are first-class parameterized mapper
hypotheses enumerated beside ordinary cart mappers before selection; the current
component sidecars remain compatibility presentation while exhaustive N-in-1
execution is migrated onto the common hypothesis engine. The override cannot be combined with `--mapper`,
`--reset-bank`, or bank/address layout hints because those options would be
ambiguous across independent games. Video/controller metadata overrides may
still be applied to the component analyses.

`--code` asserts a linear instruction range even across `RTS`/`JMP`; `--entry`
adds an ordinary recursive-control-flow seed. `--data` is a definite data-role
hint without prescribing presentation. `--table` additionally establishes a
named generic byte-table boundary and suppresses conflicting automatic pretty
printing in that range. `--pointer` declares an even-length little-endian pointer
table and emits `.word` entries when doing so cannot hide established code,
vectors, or an odd-byte label. All data/table/pointer roles are non-exclusive:
the same bytes may still be executable code, in which case executable source is
kept as the primary physical representation. Contradictory mapper sizes, invalid
banks, misaligned origins, truncated forced instructions, odd pointer ranges,
overlapping manual table/pointer presentations, and out-of-window ranges are
errors rather than guesses.

`--video` and `--controller0`/`--controller1` override only advisory generated
metadata. `--verbose` adds detailed evidence counts without changing the emitted
bytes. Run `vcsc-disas --help` for the authoritative current option list.

Use `--ignore-signature` to test automatic inference from the RESET vectors
without mapper tags or static byte-pattern detector priors. It traces the
size-compatible mapper hypotheses, including BF, DF, EF, EFF, SB, and X07,
without altering the input bytes. Mapper-specific behavior must be reachable:
for example, EFF needs evidence of both ROM switching and EEPROM port traffic.
If the remaining evidence cannot distinguish the hypotheses, the output may
be `unknown/raw`; this is not the same as forcing a mapper with `--mapper`.

```sh
./disassembler/vcsc-disas --ignore-signature -o test.s26 test.bin
./disassembler/roundtrip.pl --ignore-signature roms/ reconstructed/
```

## What the generated source preserves

For supported ordinary Atari layouts, generated source separates physical ROM
position from runtime 6507 addresses:

```asm
.org $0000
.rorg $F000
    ...
.rend
```

The disassembler currently recognizes unbanked 1K/2K/4K, the F8/F6/F4 family
(with Superchip evidence reported as 4KSC/F8SC/F6SC/F4SC), BF/BFSC, DF/DFSC,
EF/EFSC, EFF, SB, X07, CBS RAM Plus / FA, Harmony FA2, CommaVid CV, Parker Brothers
E0, M-Network E7, Tigervision 3F/3E/3EX/3E+, JANE, 0840/EconoBanking, UA/UASW,
0FA0/Fotomania, DPC, Wickstead Design / WD/WDSW, Amiga Power Play / FC,
Dynacom/Megaboy F0, GameLine GL, CompuMate CM, and Starpath/Arcadia
Supercharger / AR. Standard DPC
images are recognized by their distinctive 10240- or 10495-byte layout: two
4K F8-style program banks followed by 2K of DPC data ROM, with the 10495-byte
form carrying an additional 255-byte RNG table.

For BF, DF, EF and their Superchip variants, EFF, and X07, automatic detection
uses a matching final-bank tag and ROM size. On untagged dumps use
`--ignore-signature` to attempt RESET-based inference, or `--mapper` to
specify the hardware explicitly.
Analysis follows the 4 KiB bank switches, including both X07 decoders. EFF
shares EF's ROM selectors, but its SDA sample is treated as runtime input,
not a known ROM constant. The disassembler does not emulate EFF's EEPROM or
include its saved contents in a ROM round-trip.

SB supports 128 KiB and 256 KiB images. It starts in the last physical bank
and switches on reads or writes through the mirrors in `$0800–$0FFF`.
`SB\0\0` declares the topology to VCSC. Without a tag (or with
`--ignore-signature`), a viable RESET trace through the selectors can identify
SB; mere ROM size does not establish the mapper. `--mapper sb` overrides
inference for other untagged images.

Starpath/Arcadia Supercharger fast-load images are recognized structurally when the input size is an exact multiple of 8448 bytes. Each 8448-byte load contains 8192 bytes of page data followed by a 256-byte header. The header supplies the initial start address, control byte, page count, load ID, page-to-RAM map, and checksums. `vcsc-disas` reconstructs the Supercharger's three 2K RAM banks from those page mappings, carries prior RAM contents into nonzero concatenated multi-loads, and recursively decodes the payload from the header start address under the header's initial two-window bank configuration. Payload code is emitted as a comment-only runtime view with physical-file provenance, while every original tape/load byte is emitted raw so reassembly remains byte-exact. Invalid header or page checksums are reported but do not cause preservation bytes to be normalized or rejected. Static payload flow currently stops when a `$FFF8` configuration change cannot be resolved from the address-bus data-hold latch; analog cassette timing and the copyrighted 2K Supercharger BIOS are deliberately outside the input image and are not synthesized into output bytes.

Unbanked 1K cartridges are treated as one physical 1024-byte ROM mirrored four
times through the 4K cartridge window.  The canonical presentation origin is
therefore normally `$FC00`, while runtime references in any mirror resolve to
the same physical byte modulo `$0400`.  The hardware vector bytes are the final
six physical bytes of the 1K image.  RESET is the only initial executable root:
the 6507 has no bonded NMI or IRQ input, and `$FFFE/$FFFF` becomes executable
only after analysis encounters a reachable `BRK`.  RESET alone is likewise used
while testing competing mapper hypotheses.  `--mapper 1k` forces this topology
for a 1024-byte input.

For VCSC-generated banked cartridges, the explicit four-byte mapper signature
can provide stronger structural information than a generic hardware-vector root.
When RESET and IRQ vectors plus the surrounding bytes prove the linker's complete
three-slot vector-bridge invariant (equal-size adjacent slots, identical mapper
entry prefixes, each ending in absolute `JMP`), all three bridge slots are marked
as established code.  This does **not** make NMI or IRQ an execution root and does
not follow their handlers unless ordinary control flow or reachable `BRK` proves
them reachable.  A mapper signature without the complete bridge shape does not
promote tail bytes to code.

The complete public VCSC mapper-signature catalog is `2K\0\0`, `4K\0\0`,
`4KSC`, `F8\0\0`, `F8SC`, `F6\0\0`, `F6SC`, `F4\0\0`, `F4SC`, `BF\0\0`, `BFSC`, `DF\0\0`, `DFSC`, `EF\0\0`, `EFSC`, `EFF\0`,
`FA\0\0`, `FA2\0`, `CV\0\0`, `OMNI`, `JANE`, `0840`, `UA\0\0`, `UASW`, `0FA0`,
`E0\0\0`, `E7\0\0`, `FE\0\0`, `WD\0\0`, `DPC\0`, `3F\0\0`, `3E\0\0`, `3E+\0`, `3EX\0`,
`F0\0\0`, `FC\0\0`, `SB\0\0`, `WF8\0`, and `X07\0`. Short names are ASCII-NUL padded unless the mapper
uses a four-character detection tag. The disassembler also accepts the legacy tags `BFBF`,
`DFDF`, `EFEF`, and `EFFB` for historical images.

Exact repeated-half preservation images are reduced recursively for automatic
analysis.  While an image consists of two byte-identical halves, `vcsc-disas`
halves the analysis view again; a physical 8K image containing four identical
2K copies is therefore analyzed as one 2K payload, not merely as two identical
4K halves.  The original physical image remains authoritative: every unique
analysis byte retains provenance to each physical copy, duplicate copies are
emitted as preserved raw bytes, and disassemble/reassemble reproduces the input
exactly.  Wholly `$00`/`$FF` physical banks are also recorded as explained fill
for later mapper-bank coverage.  Explicit mapper/layout overrides keep their
selected physical bank topology while retaining the duplicate provenance map.
Merely similar or partially duplicated images are never collapsed.

N-in-1 multi-game layouts are first-class mapper hypotheses, parameterized by
constituent count, rather than a post-detection container category. Before any
legacy/default winner is chosen, `vcsc-disas` builds one structural preselection
set: ordinary cart models are checked against the A1 unique analysis size, while
2IN1/4IN1/8IN1/32IN1 candidates are checked against the physical image. Exact
duplicate constituents are preservation evidence and do not create an automatic
N-in-1 candidate. The generated header reports this complete preselection set.

A3 executes every preselection hypothesis before any mapper winner is chosen.
Ordinary carts use an isolated abstract CPU/mapper fixed-point walk; N-in-1 treats
every constituent selector value as a legal startup state and executes every
structurally possible inner cart interpretation independently. Known flag state
chooses one conditional edge and unknown state forks both feasible edges. The
state key includes physical instruction byte, runtime PC, and mapper configuration;
joins monotonically lose knowledge and are requeued until convergence, so the
hypothesis walk has no instruction-count convergence cap. The N-in-1 slice evaluator is now presentation plumbing for a topology selected
by the common hypothesis machinery; it cannot create a topology that A2 did not
enumerate and it is not the A3 execution engine.

A4 extends that same hypothesis-local abstract state with physical ROM-byte
provenance. A/X/Y and supported transforms retain their source, RIOT RAM stores
and reloads retain it, and mapper cartridge RAM uses a sparse path-local source
map whose read/write aliases collapse to the same physical byte. For split RAM,
a normal read alias preserves the stored source, a write to the read alias is an
ignored no-op, and a read from the write alias returns an unpredictable value
while overwriting that backing byte, so its prior provenance is destroyed. Unknown
absolute indexing invalidates every reachable write-alias byte; unresolved indirect
reads conservatively drop split-RAM provenance. The modeled cartridge-RAM families
currently include Superchip, FA/FA2, CV, WD, E7, 3E, and GameLine. At control-flow
joins a source survives only when every incoming state agrees, so provenance is
never manufactured by merging unrelated paths.

Known ROM-sourced bytes copied into RIOT RAM can become instruction bytes in the
same fixed-point analysis. Distinct generated byte patterns at the same RAM PC
are retained separately rather than prematurely merged; those RAM instructions
may change mapper state and transfer control back to ROM. The generated source
prints a comment-only `RIOT RAM execution discovered by mapper-local provenance` block with physical ROM file offsets
for each known opcode/operand source. Congo Bongo is the canonical real-world
case: separate feasible paths construct `LDA $FFF8 ; JMP $F0E0` and
`LDA $FFF9 ; JMP $D889` at `$00F0`, and those generated selector accesses are
ordinary mapper evidence rather than a game-specific signature. ROM provenance
that reaches GRP0/GRP1 is also recorded as graphics/data evidence; future sinks
can reuse the same mechanism. Exact reconstruction remains based on the original
physical bytes, never on provenance annotations.

A5 evaluates every A2/A3 startup with mapper-aware path viability before final
mapper selection. JAM/KIL/HLT and impossible execution/bus edges kill only the
affected feasible path; a conditional remains viable when another feasible arm
survives, while JSR requires both callee and return continuation. Closed coherent
loops are viable. Bus legality is distinct from whether an access changes state:
ordinary cartridge-ROM writes and writes to split-RAM read aliases are legal
ignored cycles, while reads from split-RAM write aliases are legal unpredictable
reads with the RAM-overwrite side effect described above. RMW is therefore legal
on either split alias. Mapper-defined accesses are judged before generic TIA/RIOT
decoding, and WD preserves both old/new continuations across its hardware-delayed
selector. Generated headers report live/dead/weak
startup counts plus invalid-target, invalid-bus, and halt-path evidence. A7
consumes those results for final mapper comparison; A5 does not itself select the
winner.

A6 derives bank-access completeness from the A5 viability fixed point rather than
from every byte A3 happened to visit.  Only states on surviving execution paths
credit instruction fetches or resolved ROM data reads.  ROM provenance feeding
generated RIOT-RAM instructions or display/audio registers also credits its source
bank.  Exact duplicate banks and wholly `$00`/`$FF` banks are already explained
without synthetic execution.  Headers report every bank (or N-in-1 constituent) as
instruction-fetch, data-read, RAM-code-source, display/audio-source, duplicate,
fill, or unexplained, plus a complete/incomplete summary.  N-in-1 is held to the
same rule: a constituent counts only when at least one viable inner mapper model
accounts for all of its meaningful banks. A6 records the requirement and A7
consumes completeness as mapper evidence.

A7 performs final mapper comparison from the common hypothesis results rather than
from the old size/default winner or instruction-count ranking. Hard A5
contradictions are removed first. Positive execution evidence then narrows the
survivors: coherent continuation after a mapper change, narrow mapper-specific
selector activity, selectors executed from proven generated RIOT RAM,
direction-correct cartridge-RAM use, complete A6 bank access, and comparable
strong reset behavior. Established explicit/static signatures are late migration
priors only after execution evidence ties. Model-dependent indexed traffic is not
allowed to manufacture mapper-specific family evidence from its own hypothetical
side effects. When a conventional structural topology (1K/2K/4K/F8/F6/F4 and
other ordinary baseline families) is viable, a special hardware model must bring
independent family evidence rather than keeping itself tied solely because its own
hypothetical decoder admits execution. This prevents plain 2K/4K/F8/F6/F4 images
from collapsing into UNKNOWN/RAW against evidence-free CV/FC/WD/3E/3F/etc.

Four or more independently executable N-in-1 constituents are themselves strong
container evidence. After stronger mapper-specific selector/RAM/signature evidence
has had its chance, A7 selects the finest strong 4IN1/8IN1/32IN1 structure over an
evidence-free ordinary banked interpretation. 2IN1 is deliberately excluded from
that structural preference: two valid 4K halves remain too easy to confuse with
ordinary F8 banks without real F8 hotspot evidence.

If no principled discriminator remains, A7 reports every tied hypothesis and uses
exact unknown/raw presentation instead of inheriting a file-size/default choice.
Plain 4K versus one-bank FC is the deliberate presentation exception when no FC
behavior is observed: both mappings are observationally identical, so 4K source
presentation is retained while the header states that mapper identity is still
ambiguous. 2IN1 remains a canonical ambiguity because an 8K file containing two
plausible 4K programs is also a possible ordinary F8 image; F8/2IN1 and nested
N-in-1 ties stay raw unless execution provides real evidence. `--container`
remains the authoritative override when external knowledge resolves the dump and
can intentionally represent duplicate component games that automatic structure
would treat as preservation copies.

A8 feeds the exhaustive execution of the A7-selected mapper back into source
presentation before detached-island discovery. Each legal RESET/startup mapping
is replayed in an isolated mapper-qualified analysis; only A5-viable executions
contribute their code/data roles, abstract-state summaries, generated-RAM
instruction provenance, and display/audio source provenance to the trusted final
graph. This is presentation feedback only: it does not cast a second mapper vote.
ROM bytes proven to construct executable RIOT-RAM instructions are explicitly
marked as data sources even when those bytes are also operands of established ROM
code, and proven ROM provenance consumed by valid TIA writes is likewise data
evidence; GRP0/GRP1 retains the stronger graphics classification. Exact physical
bytes remain authoritative when roles overlap. The older static/concrete pass may
still supplement this graph, while detached island discovery runs afterward and
therefore fills only presentation gaps without feeding mapper/Superchip/root
evidence back into established analysis.

Stella-playable 4094- and 4098-byte preservation dumps are treated as logical
unbanked 4K cartridges without changing their physical files.  This mirrors
Stella's generic cartridge behavior: a short image is zero-filled to 4096 bytes
for runtime analysis, while an overlong image is truncated to 4096 bytes for
runtime mapping.  VCSC emits only the bytes actually present in a short dump
and preserves ignored trailing bytes from an overlong dump, so exact round trip
retains the original 4094/4098-byte input rather than canonicalizing it.

WD is the custom Pursuit of the Pink Panther mapper. It uses eight 1K ROM banks
and eight fixed four-segment arrangements selected by reads from TIA `$30-$3F`.
The cartridge also contains 64 bytes of RAM, read at `$1000-$103F` and written
at `$1040-$107F`. Stella uses two names for the two known file layouts: `WD` is
the corrected 8192-byte image and is recognized by the distinctive `LDA $39;
JMP` byte signature. Without signatures, a bounded run from a viable WD RESET
path can establish WD by observing an arrangement change, accesses to at least
four distinct TIA register offsets through mirrors at `$0040` or above, and
reading a RAM byte back through `$1000-$103F` after writing its corresponding
`$1040-$107F` alias. None of those clues qualifies on its own. `WDSW` is the
historical 8195-byte preservation dump. Both
run through the same WD hardware model. For WDSW analysis, physical 1K chunks 2
and 3 are interpreted in the corrected logical order used by Stella, while
source emission keeps the original file order and retains the three non-emulated
trailing bytes so round trip remains exact. `--mapper wd` accepts only 8192-byte
images and `--mapper wdsw` only the 8195-byte preservation form.

E7 models the 8, 12, and 16 KiB variants, including their different lower
selector tables. The final 2 KiB image chunk supplies fixed ROM from `$1A00`
up and the RESET vector. `E7\0\0` declares the family. Signature-blind
inference can corroborate a viable RESET path with switched lower-ROM
execution, matching split-alias writes and reads in lower RAM, and readback
from at least two distinct upper RAM pages.

WF8 has two 4 KiB banks and starts in physical bank 0. A write to `$1FF8`
selects physical bank `(value & $04) >> 2`; reads and accesses to `$1FF9` do
not switch. The declared signature is `WF8\0` at file offset `$1FF8`. Without
the signature, a viable RESET path must exercise both selector values and
fetch different code after switches in both directions. A single hotspot
store is not sufficient to distinguish it from F8. Use `--mapper wf8` for
images that do not exercise the full protocol.

FC is Amiga Power Play's staged 4K-bank mapper, supported for 4K, 8K,
16K, and 32K images.  The currently mapped bank and the prepared bank selector
are separate state.  A write to `$1FF8` replaces the prepared selector with the
low two bits of the written value.  A write to `$1FF9` supplies the high part;
when `(value << 2)` names a representable bank it is added to the prepared low
bits modulo the ROM bank count, otherwise Stella's hardware model falls back to
`value % bank_count`.  Merely staging either value leaves execution in the old
bank.  A read or write access to `$1FFC` commits the prepared selector, and the
next opcode fetch comes from the newly mapped bank.  Reads of `$1FF8/$1FF9` do
not stage anything.  Reset starts with physical bank 0 mapped and prepared
selector 0. Without signatures, a bounded run on a viable RESET path can
establish FC by observing writes to both `$1FF8` and `$1FF9` after the previous
commit (or RESET), followed by a read or write to `$1FFC` that changes the
bank supplying subsequent instructions. Either write order counts as evidence
but can produce a different target because `$1FF8` replaces the latch. Legacy
Stella byte patterns are still recognized; `--mapper fc` forces the model.

E0 is modeled as eight physical 1K ROM banks mapped into four 1K runtime
segments. Accesses to `$1FE0-$1FE7`, `$1FE8-$1FEF`, and `$1FF0-$1FF7` select
physical banks for the first, second, and third segments respectively; the top
segment always maps physical bank 7. Deterministic reset starts with banks
4,5,6,7 mapped in order. Mapper state is therefore part of each E0 control-flow
edge: a selector can make the next opcode come from another physical 1K bank
even though the runtime PC simply advances normally. For 8 KiB images with a
viable RESET path, a bounded run can corroborate E0 without signatures by
observing changed instruction fetches in at least two selectable windows.
At least one such remap must come from a selector outside E7's overlapping
`$1FE4-$1FEB` range. A lone indexed ROM read in an F8 image cannot establish E0,
and stronger evidence of a competing mapper's switching still wins. A canonical
E0 signature remains strong enough to keep E0 viable
through a merely possible JAM arm, after which established cross-bank execution
can still defeat it if another mapper proves a narrower interpretation.

GL (GameLine) is modeled as four independently selected 1K cartridge
windows at `$F000-$F3FF`, `$F400-$F7FF`, `$F800-$FBFF`, and `$FC00-$FFFF`.
Reads from the cartridge-snooped RIOT-RAM mirror families `$0480+x`, `$0580+x`,
`$0880+x`, and `$0980+x` select the corresponding window: low nibble 0..3
chooses one of the four physical ROM banks and 4..F chooses one of twelve 1K
RAM banks. Selector bit 5 is retained in mapper context as RAM read/write
direction, so paths that differ only by that hardware state are not incorrectly
merged; matching current Stella behavior, the disassembler does not use the
direction bit to reject otherwise executable RAM accesses. Reset mirrors ROM
bank 0 into all four windows. The 6144-byte preservation form is treated as 4K
ROM followed by a 2K initial-RAM image, copied into the first 2K of GameLine RAM
for concrete discovery and emitted raw for exact reconstruction.

GameLine's low-address reads are cartridge-intercepted and have an unspecified
return value, so analysis keeps the loaded CPU value abstract. Modem control is
otherwise conservative: only the known `$0C80`-page PROM latch is modeled. When
bits 4 and 5 are both set, the 32-byte PROM overlays `$1FC0-$1FDF`; other reads
in that control page disable the overlay. The `$0680` and `$0D80` modem pages
remain intercepted/unknown rather than inventing modem semantics.

E7 is modeled as 2K physical chunks with a selectable lower `$F000-$F7FF`
window and a fixed final physical 2K supplying `$FA00-$FFFF`.  The bytes that
would otherwise appear at `$F800-$F9FF` are overlaid by a fixed 256-byte RAM
window.  The lower selector table depends on the released image size: 8K uses
`$1FE4-$1FE7` for its four lower mappings, 12K uses the E7 alias table across
`$1FE0-$1FE7`, and 16K uses `$1FE0-$1FE7` directly.  Selecting the final lower
index maps 1K of RAM instead of ROM; `$1FE8-$1FEB` select one of four 256-byte
RAM blocks in the fixed upper window.  Both RAM areas use split aliases (lower
write `$F000-$F3FF`, read `$F400-$F7FF`; fixed write `$F800-$F8FF`, read
`$F900-$F9FF`). RMW against either alias is legal but neutral mapper evidence:
read-alias RMW reads RAM and has ignored write phases; write-alias RMW starts with
an unpredictable read that overwrites RAM before the CPU write phases.
Selector/configuration state is carried through branches, calls, jumps, and
speculative islands so detached code is rendered under the correct E7 mapping.
Only established selector traffic is cartridge-identification evidence; detached
speculative accesses never vote for or against E7.

3F is modeled as 2K physical ROM banks. `$F800-$FFFF` always maps the final
physical 2K and supplies the vectors; `$F000-$F7FF` maps a selected 2K bank and
powers up on bank 0. The hardware watches every write to TIA `$00-$3F`; the
written value modulo the physical-bank count selects the lower bank. VCSC
therefore carries that selected bank in CFG state and treats the next opcode
fetch as a cross-bank edge when the lower mapping changes. On the original
four-bank cart this uses the low two bits. `$3F` selects a bank without
writing a TIA register, and software can use `$40-$7F` for ordinary TIA I/O
without changing banks. A `$3F` write alone does not distinguish 3F from 3E.
Without signatures, the trace records `$3E` and `$3F` write ranges and accesses
to mirrored VBLANK and WSYNC offsets (for example `$41` and `$42`). A read at
those offsets accesses a TIA read register, not VBLANK or the WSYNC strobe. A viable
RESET run can favor 3F when in-range `$3F` writes change lower-window code,
the program uses the sync mirrors, and no `$3E` write is observed. Writes to
other low TIA ports still switch banks in the model but do not count as
identification evidence.

A run that discovers zero instructions is an error. `vcsc-disas` does not call a
100%-`.byte` dump a successful disassembly; unsupported/raw layouts therefore
fail unless future mapper support or explicit analysis can establish executable
code. Raw `.byte` emission remains the exactness fallback for uncertain regions
inside an otherwise successful disassembly.

The generated header records the input size and SHA-256, mapper evidence,
physical banks, inferred bank origins and reset bank, video/controller evidence,
and the `vcsc-disas` version. Before selection it enumerates every structurally
compatible mapper hypothesis, including N-in-1 topologies; models outside the
legacy static evaluator's old size table are retained and executed by A3 rather
than silently dropped. The current compatibility selector still tests the
legacy-supported cart subset as competing **established** control-flow hypotheses. Detached speculative islands are deliberately excluded
from mapper viability, selector counts, ranking, and contradiction evidence. A
hypothesis must establish a cartridge-backed RESET graph on its own. A reachable
HLT/JAM/KIL in that established graph normally eliminates a model, but abstract flow can
over-approximate data-dependent paths that real execution never takes. A mapper
that demonstrates a bank-changing edge through a narrow cartridge-specific
selector remains viable despite such a merely possible halt; hypotheses that
halt without demonstrating their switching mechanism are still eliminated.
Raw selector-hit counts are not compared across mapper families because broad
alias decoders can create misleadingly high counts. A selector transition that
demonstrably avoids an old-mapping HLT/JAM/KIL and resumes valid code in the new
mapping is especially strong control-flow evidence. Bank changes through broad
partial-address aliases such as those of 0840/UA/0FA0 do not establish the
mapper family on their own. For 0840, UA/UASW and 0FA0, the canonical bus addresses
are stronger evidence than their other aliases. These heuristics and raw family
signatures cannot suppress stronger selector evidence from a mapper such as F8
using `$1FF8/$1FF9`.
Deliberate VCSC mapper signatures and legacy raw-byte detector patterns are
tie-break evidence, not a reason to override contradictory executable control
flow. One narrow exception is an established multi-access protocol signature:
FC's staged `$1FF8/$1FF9/$1FFC` detector is independent evidence for FC after
A5 viability, whereas a lone `$1FFC` access is only an ordinary overlapping ROM
access and cannot bootstrap FC. Dynamic/unresolved control-exit counts are likewise **not** ranked across
mapper hypotheses: a wrong mapping can appear artificially cleaner simply by
truncating the reachable graph. If viable models remain genuinely ambiguous,
the normal size/signature inference is preserved rather than rewarding the
model that happened to decode less code.

Graphics-oriented data is rendered one byte per line as `%00110100` with a
matching X/dot picture when the analysis has strong evidence. Besides direct
GRP/PF provenance, the detector recognizes common indirect animation pointers
built from a ROM low-byte table plus a constant high byte and can infer frame
height from a constant low-byte stride. It also recognizes long, coherent,
aligned 8x8 font runs structurally; structural recognition may extend through
rows already proven as graphics so partial pointer provenance cannot truncate a
larger coherent table. A lone bitmap-looking object is not enough to trigger
that fallback. Pitfall's eight 22-row Harry frames, decimal font, and object-pattern
families are useful out-of-tree sanity cases for these paths; repository
regressions remain synthetic/non-copyrighted.

For Superchip variants, the physical bytes occupying the first `$100` bytes of
each 4K bank are preserved exactly but annotated as hidden by the Superchip RAM
window rather than decoded as ROM. The hardware maps `$1000-$107F` as the RAM
write port and `$1080-$10FF` as its read port, so those dump bytes are not
ordinary runtime ROM.

FA is the historical CBS RAM Plus 12K layout: three 4K banks selected at
`$1FF8-$1FFA`, with physical bank 2 selected at power-on. Its 256 bytes of
cartridge RAM use write `$1000-$10FF` and read `$1100-$11FF`, so the first
`$200` physical bytes of each 4K bank are preserved in the output but excluded
from executable-ROM and ROM-data discovery. Because the 6507 exposes only 13
address pins, FA bank origins such as `$3000`, `$5000`, and `$7000` are valid
mirrors; origin inference must not force every bank to `$F000`.

CV is the fixed CommaVid 2K layout. Its ROM occupies only logical
`$F800-$FFFF`; the lower half of the cartridge window is 1K of RAM read at
`$F000-$F3FF` and written at `$F400-$F7FF`. `vcsc-disas` recognizes VCSC's
`CV\0\0` tail signature and the established indexed-write instruction
patterns used for legacy CV detection. CV RAM addresses are excluded from ROM
code/data discovery. In addition to the normal 2048-byte image, the disassembler
supports Stella's 4096-byte CV preservation form: the final 2K are the actual ROM,
the first 1K seeds cartridge RAM, and the intervening 1K is preserved storage.
A byte-identical doubled 2K CV dump is handled by the same 4K storage path. Both
forms are emitted so the complete original input round-trips byte-for-byte.
Without a signature, a store on a viable RESET path to the CV write window
(`$1400-$17FF` on the 6507 bus, including mirrors such as `$F400-$F7FF`)
is evidence for CV: the same store would do nothing to plain ROM. An indexed
store counts only when its effective address is known or every possible index
stays in that window. Reads and read-modify-write instructions do not establish
CV on their own. Explicit mapper declarations take precedence over this heuristic.
FA2 is the Harmony extension of the same split-RAM idea. VCSC supports clean native 24K (six-bank) and 28K (seven-bank) payloads: `$1FF5-$1FFA` and optional `$1FFB` directly select 4K banks, bank 0 powers up, and the 256-byte RAM ports remain write `$1000-$10FF` / read `$1100-$11FF`. `--mapper fa2` accepts those native payload sizes. The optional Harmony `$1FF4` flash-persistence service and 29K/32K wrapper forms are not part of the core VCSC FA2 output contract.


JANE is a 16K four-bank layout with selectors `$1FF0`, `$1FF1`, `$1FF8`, and
`$1FF9` selecting physical/file banks 0, 1, 2, and 3. Physical bank 1 is the
hardware power-on bank. `$1FF8/$1FF9` overlap ordinary F6 selectors, so observing
only those addresses does not independently prove JANE; `$1FF0/$1FF1` are the
exclusive execution-local selectors. `vcsc-disas` recognizes either VCSC's `JANE` tail
signature or the established `LDA $FFF1; RTS` detector byte pattern, reports
the nonstandard power-on bank explicitly, and preserves physical file order on
round trip. Automatic mapper refinement does not promote an otherwise ordinary
16K image to JANE merely because JANE's startup-bank interpretation happens to
decode coherently; raw JANE signature evidence is required. `--mapper jane`
forces the same interpretation for unsigned or experimental images.

3E extends Tigervision 3F with banked cartridge RAM. A write to `$3E` selects
one of 32 RAM banks for the lower window; RAM is read through `$F000-$F3FF`
and written through `$F400-$F7FF`. A write to `$3F` restores a 2K ROM bank.
Pure `$3F` traffic is not 3E evidence; automatic inference requires the
distinguishing `$3E` RAM selector, an explicit VCSC signature, or the canonical
legacy `STA $3E` plus repeated `STA $3F` pattern. With signatures ignored, the
trace can corroborate 3E by observing both selectors, values in the 32-bank
RAM range on `$3E`, and a read from a RAM byte previously written through its
other alias. 3EX still needs evidence that the extended RAM does not alias;
3E+ uses the high two bits of each selector value to address independent
windows. Neither is inferred from a large selector value alone. RMW against either RAM alias
is legal and diagnostic only; it neither establishes nor contradicts 3E.

3EX uses the same two 2 KiB windows, with the last physical bank fixed at
`$1800-$1FFF`. The byte at file offset `size-6` declares the number of 1 KiB
RAM banks minus one, allowing 1–256 banks. `$3E` selects RAM modulo that count;
RAM reads use `$1000-$13FF` and writes use `$1400-$17FF`. `$3F` selects a ROM
bank, or a RAM bank if the index exceeds the available ROM bank indices, as in
Stella's combined bank table. The disassembler preserves the RAM count byte
separately from RESET and IRQ/BRK. It recognizes Stella's two separated `3EX`
markers. Without signatures, an extended RAM declaration needs corroboration
from a viable RESET path: a bounded run checks for a RAM readback that the
32-bank 3E decoder would alias. Use `--mapper 3ex` for unsigned software that
does not demonstrate this behavior during discovery.

3E+ is distinct from 3E: the four 1K cartridge windows can each select a
physical ROM bank through `$3F` or a 512-byte RAM bank through `$3E`. Bits 7–6
select the window, and bits 5–0 select the bank. The lower half of a RAM
window is the read alias, and the upper half is the write alias. Reset starts
in physical ROM bank 0 in the top window. Automatic selection recognizes the
VCSC `3E+\0` tail signature before applying size heuristics. Without that
signature (or with `--ignore-signature`), inference requires a live RESET
path and evidence of ROM selection in multiple 1K windows. A bounded run can
corroborate switched instruction fetches when indirect bank calls limit the
static trace. A single `$3F` write is not enough; use `--mapper 3e+` if an
unsigned image does not exercise enough of the mapper to distinguish it.

FE/SCABS is modeled as two 4K physical banks with the mapper's delayed
`$01FE` stack-bus latch. Released FE cartridges use a JSR idiom: the low return
address push hits `$01FE`, and the following JSR target-high byte determines the
bank that supplies the subroutine (`$E0-$FF` selects physical bank 0 and
`$C0-$DF` selects bank 1). `vcsc-disas` carries that selected bank across the
call while RTS returns to the caller continuation in its original bank. In
addition to established signatures, a bounded RESET run can recognize the
released idiom in an 8K image with a bank-0 RESET vector in `$Fxxx`: a
`JSR $Dxxx` from `$Fxxx` with `SP=$FF` switches banks on the target-high
fetch, executes code that differs from the bank-0 mirror, and restores bank 0
on RTS. A matching target address alone is not enough. `--mapper fe` forces
the same mapping for investigation of uncatalogued cases.

OMNI is a 32 KiB direct-address image, not a bank-switched cartridge. Its eight
4 KiB file chunks map in order to `$1000`, `$3000`, `$5000`, `$7000`, `$9000`,
`$B000`, `$D000`, and `$F000`. `$1000-$1FFF` is writable cartridge RAM; the
first file chunk is preserved as data and is not traced as ROM. The final
chunk owns the hardware vectors; RESET may target any ROM island. Calls,
jumps, and ROM reads use the full logical addresses. There are no selector
hotspots or alternate startup banks, and detached F4 compatibility trailers
are not used as entry points. Fixed origins and vector placement make
`--origin` and `--reset-bank` inapplicable.

An `OMNI` signature at file offset `$7FF8` declares the layout. Without it,
bounded RESET execution of a 32 KiB image looks for `JMP`/`JSR` and reads that
reach different ROM contents than the corresponding 13-bit mirror. It also
tracks cross-island writes, same-address RAM write/readback, and changes from
RAM read-modify-write instructions. A write to a read-only island is reported
but does not establish OMNI. A single mirror, access, or unexecuted operand
cannot establish the family. The trace reports destination masks in file
order (bit 0 is `$1000`, bit 7 is `$F000`). Use `--mapper omni` to force the
layout when automatic evidence is insufficient.

Split-address cartridge RAM is treated semantically rather than as a byte
signature. Superchip, CBS RAM Plus/FA, CommaVid CV, WD, E7, and 3E expose
separate CPU aliases for the same physical RAM. Both aliases are legal bus
sources/destinations, but their side effects differ: a normal read alias returns
stored RAM; writing that alias is ignored; reading the write alias returns an
unpredictable read-from-write-port value and overwrites the backing byte; writing
the write alias stores normally. Consequently a 6502 RMW is legal on either
alias. It is retained as a diagnostic count but is neutral mapper evidence—never
a veto and never positive family proof. Only pure direction-correct accesses may
contribute positive RAM evidence. Ordinary ROM reads cannot establish CV or WD
just because an alternative model would reinterpret them as RAM. Provenance is
invalidated whenever an exact or finite-index write
may alter a backing RAM byte; unresolved indirect destructive accesses drop the
affected split-RAM provenance conservatively.

Automatic Superchip promotion uses three kinds of evidence. An explicit VCSC
`4KSC`/`F8SC`/`F6SC`/`F4SC` tail signature is a hardware declaration. Historical
4KSC dumps using Stella's ASCII `SC` marker in `$FFFA-$FFFB` are recognized as
the same explicit 4KSC declaration. For banked F8/F6/F4 images, the conventional
dump layout where every 4K physical bank
duplicates bytes `$000-$07F` at `$080-$0FF` is strong structural evidence; that
rule is not applied to lone 4K images. Otherwise semantic inference requires
**established use of both split aliases**: at least one resolved write through
`$x000-$x07F` and at least one resolved read through `$x080-$x0FF`. The accesses
need not use the same RAM byte. A write alone is ordinary cartridge-bus traffic
and is not SC evidence, while a read alone is ambiguous with ordinary ROM.

Speculative islands never contribute positive or negative Superchip evidence.
RMW anywhere in `$x000-$x0FF` is legal and diagnostic only; it does not complete
the pure read/write evidence needed for automatic SC promotion. Established
RESET/control flow into the SC write port `$x000-$x07F` still vetoes semantic
promotion because instruction fetches would hit the write alias rather than ROM.
The read port is not the same execution veto because code may deliberately run
from populated cartridge RAM. Explicit VCSC SC signatures remain authoritative.
`--mapper f8sc|f6sc|f4sc` remains available for ambiguous cases.
0840/EconoBanking is an 8K two-bank layout whose selectors live below the
cartridge window. `vcsc-disas` recognizes the VCSC `0840` tail signature and
legacy hotspot-access patterns. Without signatures, it looks for reachable
reads or writes to both `$0800` and `$0840`, with `$0840` switching execution
into physical bank 1. A bounded run can confirm the switch when the static
trace loses the index of a bank-call selector. A lone access or broad alias
is not enough for this heuristic. Physical bank 0 powers on.

UA and UASW are 8K two-bank layouts with alias-decoded selectors below the
cartridge window. UA uses `(A & $1260)==$0220` for bank 0 and `==$0240` for bank
1; UASW swaps those associations. `vcsc-disas` recognizes VCSC's `UA\0\0`
and `UASW` tail signatures plus the established historical UA access patterns.
Without signatures, a reachable read or write at the exact `$0220` or `$0240`
bus address favors the variant in which it changes banks rather than reselecting
the current bank. A mirrored RESET stub that reads one of those ports with an
absolute NOP and jumps into startup takes precedence over that heuristic: it is
assumed to deliberately select physical bank 0. A tie does not establish either
variant. Both variants power on in physical bank 0 and round-trip byte-exactly.


Conditional branches are always emitted with the VCSC timing contract
`.same` or `.cross`. Their operand is the exact numeric runtime target; when a
generated target label exists it is repeated in a comment. Keeping the branch
operand numeric avoids a forward-label relaxation edge in `vcsc-as` at the top
of the legal short-branch range while preserving the original two-byte opcode
and page contract exactly. Addressing-mode suffixes are emitted only when they are needed to preserve the
original opcode encoding. Ordinary named instructions omit redundant `.z`, `.zx`,
and `.zy` suffixes because `vcsc-as` naturally selects zero page for resolved
8-bit operands. Conversely, `.a`, `.ax`, or `.ay` is retained when an originally
wide operand is below `$0100` and would otherwise relax to zero page. Raw `opXX`
spellings keep explicit mode suffixes because the assembler requires them for
ambiguous operand shapes.


0FA0/Fotomania is an 8K two-bank layout with physical bank 1 as the hardware
default. `vcsc-disas` recognizes VCSC's `0FA0` tail signature and established
`BIT/STA/LDA $0FC0` detector sequences. Without signatures, it looks for
reachable reads or writes to both `$0FC0` and `$0FA0`, with `$0FA0` switching
execution into physical bank 0. A bounded run can confirm an indexed switch.
Control-flow analysis still follows aliases under `(A & $16E0)`: `$06A0`
selects physical bank 0 and `$06C0` selects physical bank 1 after masking.
`$0FE0` matches neither selector.

## Hardware symbols and mirrors

Recognized TIA and RIOT accesses use the canonical VCSC names (`COLUBK`,
`GRP0`, `SWCHA`, `TIM64T`, and so on). Generated files contain the equates they
actually use, so they remain self-contained for the existing assembler.

Mirrored TIA/RIOT accesses use the canonical register symbol plus the encoded
mirror offset rather than a second alias namespace. The conventional `$40-$6C`
TIA write mirror therefore remains explicit and readable, including indexed base
operands such as the stock startup clear loop:

```asm
    STA COLUBK + $40
    STA NUSIZ0 + $40,X
```

The same rule applies to higher mirrors, for example:

```asm
    STA COLUBK + $0100      ; mirror of COLUBK ($0009)
```

The expression preserves the exact encoded address; the disassembler never
normalizes a mirror to the base-page address merely to look nicer.

## Deliberately tricky 6502 code

Code/data roles are non-exclusive. The analyzer permits:

- instruction bytes or operands that are also read as data;
- branch/JMP/JSR targets entering the middle of another reachable instruction;
- multiple executable interpretations of the same physical bytes;
- ROM bytes that are neither reached as code nor found by the current data-read
  analysis.

For the classic BIT-skip trick, the outer byte can therefore be emitted raw
while the alternate entry is emitted as a real instruction:

```asm
    .byte $2C
alternate:
    LDX #$02
```

This is a general overlapping-stream rule, not a special `$2C` decoder hack.

Unreferenced regions normally remain exact data rather than being force-decoded
simply because random bytes happen to form legal 6502 opcodes. A conservative
second pass tests unknown instruction starts as speculative islands. Negative
evidence is path-based: HLT/JAM/KIL and a direct control transfer into
non-executable hardware space kill that CFG edge. Detached-island discovery also
uses impossible TIA/RIOT bus-direction/register combinations as rejection evidence,
but established RESET execution treats undefined TIA reads as unknown/open-bus-like
and undefined writes as harmless bus cycles rather than declaring a mapper impossible.
A conditional branch survives when at least one feasible successor remains
viable; only when every feasible successor is dead does rejection propagate
backward through the branch. JSR is stricter: both the callee and the post-return
continuation must remain credible. Three consecutive rejected starts form a
sequential-flow barrier. When all three failures reach JAM/KIL through
straight-line fallthrough, the furthest halt also gives a conservative end for
that non-code span. A candidate after that span is promoted only if it also
passes credibility checks (coherent multi-instruction flow, opcode
plausibility, no conflicts with established code/data, and a credible
terminal/join). Established vectors/JMPs/JSRs and intentional reachable JAM/KIL
always override this negative evidence.

Known C/Z/N/V flag state is used to prune impossible branch arms. Each
conditional-branch edge also constrains the tested flag in its successor state,
so mutually exclusive sequences such as `BMI` fallthrough followed immediately
by `BPL` cannot invent an impossible third path into data. RIOT RAM remains a
possible executable destination for copied code; TIA/RIOT hardware space does
not. Mapper selector accesses are control-flow edges: the next opcode is fetched
at the same logical continuation address from the selected physical bank.
Therefore `LDA $hotspot` followed physically by JAM/KIL in the old bank is not a
failed path when the selected bank contains the valid continuation.
Opcode and hardware evidence are graded rather than binary. Official opcodes are
strong evidence, stable NMOS unofficial opcodes are possible code, and unstable
silicon/bus-sensitive unofficials count against promotion; HLT/JAM/KIL is a dead
speculative terminal. For TIA/RIOT accesses the actual 6507/6532 read/write
decoder is used: canonical register addresses are stronger evidence than legal
mirrors. Impossible bus-direction/register combinations kill detached speculative
edges; established RESET analysis instead carries undefined TIA reads as unknown
and treats undefined writes as no-op bus cycles. A read of `$0296`, for example,
is a legal mirror of `INTIM` even though that same
address is conventionally named `TIM64T` for writes. Direction-sensitive mapper
hotspots override the generic hardware plausibility rule, including WD reads of
TIA `$30-$3F` and 3E/3F selector writes. For detached speculative validation, a pure store also needs a meaningful
state-changing sink in the established hardware model: RIOT RAM, valid TIA/RIOT
registers, cartridge RAM write aliases, coprocessor registers, and mapper-triggered
writes qualify. A legal but ignored store to mapped cartridge ROM or a split-RAM
read alias does not validate an island. RMW is not rejected merely because its
write phase is ignored when its read phase has a real source. This sink rule is
separate from A5 bus legality. Configuration-dependent cartridge RAM is checked
against carried mapper state; the earlier structural prefilter remains conservative
when that state is not yet known.

The same selector-transition semantics are used for RESET-reachable code and
speculative-island validation, but the confidence classes are quarantined. Before
detached discovery begins, `vcsc-disas` freezes the established code/data roles,
mapper/Superchip/RAM evidence, and Superchip hardware decision. Speculative tracing
may add labels, code, data provenance, graphics/table hints, and mapper-state edges
for **source presentation only**. It cannot alter mapper selection or ranking,
Superchip promotion/vetoes, native-RAM evidence, video/controller inference, H2
concrete seeds, or established abstract state. A speculative path may terminate at
established code but cannot merge its state back into that code. A ROM with only
speculative instructions and no established instruction is rejected.

Speculative validation is a sparse state-keyed fixed point rather than a bounded
recursive walk.  States are keyed by physical instruction byte, runtime PC, and
mapper configuration; arrivals in the same context meet their abstract CPU/ZP
facts and requeue that context only when knowledge is lost.  Loops and diamonds
therefore terminate because the finite abstract lattice converges, not because a
node-count budget expires.  Allocation failure is inconclusive and can never
promote or reject a candidate.  The generated header reports `established-code`
and `speculative-code` separately, plus rejected-start, barrier, promoted-island,
fixed-point state/merge, and inconclusive-walk counts.

## Sprite/font rows

When a ROM table has strong graphics provenance--for example a ROM load into
A/X/Y whose value reaches `GRP0`, `GRP1`, `PF0`, `PF1`, or `PF2` along a short
straight-line dependency path--raw bytes are written one row per line. Static
graphics recovery only treats addresses that are definitely ROM under the
selected mapper as ROM sources; Superchip/native split RAM and configuration-
dependent E7/3E/GL/CM overlays cannot expose hidden physical ROM as graphics.
The analysis follows register transfers and simple ALU/accumulator-shift
transforms, and recognizes `STA`, `STX`, and `STY` graphics writes. The assembler's actual binary
literal syntax is `%` followed by zeroes and ones, so the X/dot picture is kept
as a comment rather than inventing new assembler syntax:

```asm
    .byte %00111100    ; ..XXXX..
    .byte %01100110    ; .XX..XX.
```

Structurally recognized 8x8 font/graphics tables get a blank separator after
each eight-row glyph. Real labels and data-target comments inside the table are
preserved at their exact byte offsets.

Countdown-indexed loops are used when possible to prove the table length;
otherwise a runtime-indexed table is conservatively bounded by the next known
code/vector/label boundary. Calls, branches, unknown raw opcodes, and unrelated
loads stop provenance, so random tables and call-mediated/compressed-looking data
stay in ordinary numeric form unless stronger evidence exists.

## Labels, tables, vectors, and analysis comments

Definite control-flow and ROM-data targets receive deterministic labels. In
banked cartridges labels are bank-qualified so equal runtime addresses in
different physical banks remain unambiguous. References into an emitted
instruction operand or vector word use the containing label plus an exact byte
offset rather than inventing a label that cannot be placed in the source.

The normal output keeps table recognition conservative:

- a probable little-endian pointer table requires at least three consecutive
  exact in-bank pointers, evidence that the table bytes are referenced as ROM
  data, and independent semantic evidence for every target; the table is not
  allowed to create its own credibility, and accepted words are emitted as
  symbolic `.word` values;
- a probable TIA color table requires an indexed ROM load whose value can be
  followed through a short straight-line dependency chain into `COLUP0`,
  `COLUP1`, `COLUPF`, or `COLUBK`; palette-looking bytes alone are not enough;
- a proven `GRP0`/`GRP1` sprite span and proven `COLUP0`/`COLUP1` table are
  called out as parallel per-row data only when they share the same indexed
  loop provenance: index register, loop back-edge, row interval, and matching
  player sinks must agree. Equal lengths or adjacency alone never create a
  relationship;
- graphics/font tables retain the stricter provenance/structural rules described
  above.

Normal source comments call out definite/possible ROM-data targets, code bytes
that are also read as data, overlapping executable streams, unreferenced runs,
and dynamic control-flow exits. `--verbose` adds the heavier inference evidence
and usage accounting; ordinary output remains intentionally quieter.

Vector words are emitted symbolically only when doing so preserves the original
16-bit value exactly. If either vector byte is executable, instruction emission
wins and a comment records the vector value instead of hiding executable bytes
inside a `.word`.

## Concrete RESET discovery

For mapper layouts whose CPU-side bus model is implemented by the concrete probe,
`vcsc-disas` performs bounded execution from the hardware RESET vector using the
maintained `simulator/mos6502` core. This is positive reachability evidence, not a
replacement for recursive static analysis. The execution state includes exact
PC/A/X/Y/SP/P, the complete 128-byte RIOT RAM with stack-page aliases, RIOT timer and
TIA WSYNC CPU-side behavior, cartridge banking/RAM, and deterministic console/input
states. The concrete bus now covers every currently supported non-coprocessor mapper:
unbanked 1K/2K/4K, F8/F6/F4/FA/FA2 (and supported Superchip overlays), CV, WD/WDSW, FC,
E0, GL, E7, 3F, 3E, FE, JANE, 0840, UA/UASW, and 0FA0. DPC remains intentionally static
until its data-fetcher/register behavior is modeled faithfully; an unsupported
concrete model simply leaves static analysis authoritative.

Static analysis drains first. Only cartridge instruction starts observed concretely
but still missing from the static graph are then added as entry evidence. This ordering
is intentional: injecting every sampled PC with an unknown abstract state would destroy
useful static register/pointer facts at joins. Concrete execution is also gated on a
trusted mapper identity: unbanked topology, an explicit `--mapper`, or distinctive
family evidence. Weak size-default F8/F6/F4/FA guesses do not qualify; native 24K/28K FA2 sizes are unambiguous in the supported set.

The static A/X/Y/SP/P/RIOT-RAM lattice is keyed by **physical instruction byte,
runtime PC, and mapper configuration**. Different hardware mappings of the same
physical byte therefore retain independent abstract facts; only arrivals in the
same mapper context are merged. If that merge loses precision, the context is
requeued and its successors are reconsidered until the work list stabilizes. This
matters for segmented/value-selected schemes in particular: in 3F/3E the final
physical 2K may be visible both in the fixed upper window and, legally, as the
selected lower window, without either execution context contaminating the other.
Presentation-only passes retain a conservative per-physical-byte summary where a
single source rendering needs one answer, but that summary never drives mapper
successor selection.

H1 adds stack/interrupt-aware abstract flow. SP is part of abstract state; provable
RIOT-RAM/stack aliases are carried through pushes/pops, JSR/RTS, and memory writes.
A reachable `BRK` promotes the mapper-visible `$FFFE/$FFFF` target into the CFG.
A bounded local IRQ trace may additionally connect that BRK to a specific RTI continuation
when the saved stack return address remains provable, including deliberate modification
through RIOT-RAM's stack-page mirror. Unknown/external-input branch conditions are
still over-approximated statically, but sampled branch outcomes now provide a per-edge
confidence check rather than globally proving an alternate edge dead. Concrete discovery
records taken/fall-through outcomes at the branch **source**, keyed to the retained physical
byte, runtime PC, and mapper configuration. A statically feasible arm actually observed
from that same source context is established immediately. An unknown arm not observed there
gets a local mapper-aware sanity walk before it is admitted as established-static code.

That walk is deliberately negative evidence only. It follows deterministic control flow and
mapper transitions, including selector/hotspot side effects before fetching the next opcode;
therefore an F8 arm that executes `LDA $1FF8` is judged in the newly selected bank, not by
the stale bytes physically following the load in the old bank. If the deterministic arm
reaches HLT/JAM/KIL (or impossible low-memory execution), only that edge is rejected--the
mapper is not. The walk stops inconclusively at a second unresolved conditional branch, and
allocation failure or its safety bound always keeps the edge. Branch outcomes already proven
by abstract flags are not challenged. If no trusted concrete model exists, static analysis
retains both feasible arms as before because VCSC has no observation that one went untaken.
The generated header reports static-edge checks, concretely observed edges, rejected edges,
HLT/JAM/KIL rejections, and inconclusive checks.

Concrete input discovery treats the console switches according to their hardware use.
SELECT and RESET are momentary and therefore start released/high. COLOR/BW and the left
and right difficulty switches are maintained controls with no universally known startup
position, so the first pass semantically exhausts all eight combinations of those three
SWCHB bits. The all-high case runs first; if that bounded execution never reads SWCHB,
the other seven settings are provably execution-equivalent and are counted as covered
without redundant emulator runs. Once SWCHB is observed, all remaining maintained-switch
combinations are executed explicitly. Each baseline scenario runs with SELECT/RESET
released and, once the program demonstrates VBLANK use, cannot converge until at least
ten VBLANK assertion edges have been observed. Programs that never assert VBLANK retain
the normal no-new-reachability convergence fallback. If SWCHB is actually read,
`vcsc-disas` additionally runs a SELECT scenario and a RESET scenario under each of the
eight maintained-switch combinations. For programs that assert VBLANK, each fresh RESET
scenario runs for ten VBLANK assertion intervals with the momentary switch released, ten
with it pressed, and ten more after release before it may converge. Thus ordinary
frame-polling and debounce logic sees a full 10/10/10-frame sequence rather than an
instruction-count approximation. If a baseline never asserts VBLANK, there is no observed
frame clock to count; only that non-video case retains the historical bounded
instruction-timed press/release fallback. SWCHA joystick directions and
INPT inputs remain demand-driven one-active-low scenarios rather than a Cartesian product
of controller states. The generated header reports scenario count/productivity, executed
instruction totals, distinct ROM and RIOT-RAM instruction starts, RAM bytes written, and
the all-switches-high run's final CPU state.

When execution enters RIOT RAM, the probe snapshots the instruction bytes actually
executed there and tracks simple ROM-to-RAM write provenance. `vcsc-disas` prints that
RAM execution as a **comment-only** disassembly block, including source ROM file offsets
when known. Those comments add no cartridge bytes, so disassemble/reassemble identity
remains authoritative even for loaders and self-modifying/generated RAM code.

`c33caa7d6ac7251bb804e0473198901d.bin` is the regression case for the combined H0/H1
analysis. Its 1K loader uses SP-sensitive `TSX/PHA`, one-byte `BRK` calls whose IRQ
handler modifies the saved return PC before `RTI`, a SWCHA-gated loader path, and a
ROM-to-RIOT-RAM copy followed by `JMP $00C2`. H1's alternate SWCHA execution reaches
that loader and recovers the RAM-resident game as comment-only instructions with ROM
provenance. H2 now iterates static and concrete discovery to a bounded fixed point:
when static analysis reaches an entry with exact A/X/Y/SP, modeled flags, and all 128
RIOT-RAM bytes known, that complete state may continue in the concrete engine. Newly
observed ROM targets feed back into the CFG, and newly decoded static paths may expose
another exact seed. The process stops when no new reachability appears. Mapper families
with cartridge RAM or transient mapper state not represented by the abstract state are
excluded from static-to-concrete seeding rather than supplied guessed contents. Sampled
execution is never negative reachability proof.

## Video and controller inference

Inference comments are evidence, not metadata injected into the cartridge.
Only **established** instructions contribute static video/controller evidence;
register idioms found solely in detached speculative islands are ignored.
Static video recognition understands both the maintained VCSC RIOT timer
signatures and conventional counted-`WSYNC` frame loops. The `42/34` timer pair
is strong NTSC evidence and `52/41` is strong 50-Hz PAL-family evidence; counted
3/37/192/30 and 3/45/228/36 scanline phases provide corresponding evidence for
software that does not use RIOT frame timers.

When established code writes VSYNC, `vcsc-disas` also runs a bounded dynamic
frame probe using the same MOS 6502 core as `vcsc-sim`. The probe models the
6507 address mirror, RIOT RAM/timers, TIA VSYNC/WSYNC stalls, neutral controller
inputs, the supported F8/F6/F4/FA/FA2 bank hotspots, and Superchip/FA/FA2 RAM windows.
Several consecutive VSYNC rises must settle to a stable frame period before the
dynamic result is accepted. The reported measurement is in **raw 76-cycle line
intervals**, not Stella display scanlines: for example, VCSC's calibrated frame
schedulers intentionally produce 264/314 raw harness intervals while Stella
reports 262/312 displayed scanlines. Dynamic execution is skipped for DPC and WD
until their cartridge-specific coprocessor/segmented-mapper behavior has a faithful
probe model; static evidence remains available there.

A stable 60-Hz-family measurement is reported as NTSC. A stable 50-Hz result is
reported as PAL/SECAM ambiguous because timing cannot distinguish those two
standards. Explicit PAL/SECAM filename tokens (including `pal50`/`secam50`) may
name the likely member of the already-confirmed 50-Hz family, but that
distinction remains medium-confidence metadata evidence rather than something
the frame timing proved. `--video` is authoritative when the user knows better.

Current controller recognition looks for conservative register-access patterns
used by the VCSC joystick, paddle, keypad, and driving-controller support. When
register use is insufficient to distinguish devices, the header says so rather
than making a forced guess.

## Corpus round-trip verifier

`roundtrip.pl` is a standalone development tool, intentionally outside the
normal `test/` directory:

```sh
perl disassembler/roundtrip.pl INPUT_DIR OUTPUT_DIR
perl disassembler/roundtrip.pl --stella stella INPUT_DIR OUTPUT_DIR
```

It processes every direct `.bin` in `INPUT_DIR` in lexical order. For each ROM
it keeps `NAME.s26` and a reconstructed `NAME.bin` in `OUTPUT_DIR`, prints the
original and reconstructed MD5 values, and also performs an exact size/byte
comparison. It continues after individual failures and exits nonzero unless the
entire corpus passes.

`--stella PATH` additionally runs `PATH -rominfo ROM` for every successfully
round-tripped cartridge and compares Stella's resolved `Bankswitch Type` with
the mapper in the generated vcsc-disas header.  This is a differential check,
not the byte-exact pass/fail authority: Stella combines its MD5-keyed properties
database with its own mapper autodetection, and either detector may expose a bug.
The input corpus must already be Atari 2600/VCS ROMs. Stella's mapper detector is
not a platform detector; an arbitrary same-sized blob from another 6502 system
can still fall through to a size-default VCS mapper and produce a meaningless
comparison. Stella reports a native 1024-byte cartridge as `2K* (1K)` because it
uses the 2K cartridge implementation internally; `roundtrip.pl` normalizes that
spelling to VCSC's physical-topology name `1K`, so it is a mapper match. For
4IN1/8IN1/32IN1 containers Stella selects one component before cartridge creation
and reports that slice's MD5 instead of the whole-file MD5. `roundtrip.pl` accepts
that difference only when the reported MD5 matches one exact equal-sized local
component; an unrelated digest mismatch is still a Stella error.
Mapper disagreements are therefore reported as `MISMATCH` and summarized without
failing the round-trip run.  `--stella-strict` makes any mapper mismatch fail the
command when a zero-mismatch corpus gate is desired.  Failure to run or parse an
explicitly requested Stella comparison is always an error.

The generated `.s26` header keeps SHA-256 as its input-integrity fingerprint.
The corpus verifier already computes MD5 because that is the identifier used by
Stella's ROM properties database, so no weaker digest needs to replace SHA-256
in vcsc-disas itself.

Input and output directories may not alias. Filenames are passed to child
processes without shell interpolation.

A successful corpus run is the easiest end-to-end proof: the script runs
`vcsc-disas`, runs `vcsc-as`, flattens assembler Intel HEX back to raw bytes,
prints both MD5 values, and performs an exact size/byte comparison equivalent to
`cmp`.

The optional Stella mapper differential compares cartridge topology rather than
preservation-wrapper size.  For Stella's ordinary size-default F8/F6/F4/F0
families, exact repeated-half storage is normalized to VCSC's deliberately
smaller unique image before mapper names are compared.  Exotic mapper names are
never rewritten by this normalization.  `unknown/raw` remains explicitly
`UNRESOLVED`, not a match.

The repository hardening gates go further than the standalone verifier. All
85 editable VCSC example ROMs are round-tripped inside the eight normal
`vcs_examples_build_*of8.test` shards. `vcsc_disassembler_hardening.pl` also
pins deterministic source output, duplicated and padded supported images,
filenames containing shell metacharacters, stale-output rejection, malformed
sizes adjacent to every supported layout, and zero-instruction failures for
every size-selected mapper family.
Deterministic fuzz additionally rejects accidental graphics, pointer-table, and
TIA-color-table promotion in arbitrary data.

## Developer notes

The opcode table is generated from `assembler/default.cfg` by
`gen_opcode_table.pl`; do not create a second hand-maintained 6502 opcode table.
The analyzer stores byte roles independently, so executable bytes, operands,
data reads, possible dynamic reads, overlaps, vectors, and graphics provenance
may coexist. Abstract state tracks useful A/X/Y, C/Z/N/V/D condition facts, and
zero-page pointer values and loses knowledge conservatively at joins.

Mapper state is part of control flow. Origin inference uses vectors plus candidate
`JMP`/`JSR` evidence before final reachability. New mapper recognizers should be
added as explicit hardware models; do not shoehorn unrelated schemes into the
F8/F6/F4/FA implementation. New controller recognizers should add positive evidence
and preserve ambiguous output when the accessed registers do not distinguish a
device.

Any readability change must continue to pass both `vcsc_disassembler.pl` and
`vcsc_disassembler_opcodes.pl`, plus `roundtrip.pl` against representative real
ROMs. If semantic output cannot be proven to reassemble identically, emit the
original bytes.

## Current limits

Mapper support beyond unbanked/F8/F6/F4/Superchip/FA/FA2/CV/E0/GL/CM/E7/3F/3E/FE/JANE/0840/UA/UASW/0FA0/DPC/WD/WDSW/FC is deliberately conservative.
DPC+, CDF/CDFJ/CDFJ+ and other coprocessor cartridges need separate mapper models rather than being mislabeled as supported families.

CompuMate (CM) uses controller port A as cartridge control rather than a normal
ROM hotspot: SWCHA D1:D0 select one of four 4K ROM banks, bank 3 powers up, D4
selects ROM versus the 2K RAM overlay at $1800-$1FFF, and D5 controls RAM write
versus read direction. Automatic detection requires a repeated SWCHA read/write
protocol plus SWACNT traffic so an ordinary joystick poll cannot self-identify as
CM.
The established CDF-family and DPC+ fingerprints are recognized only as unsupported
format quarantines: such images are preserved as exact `unknown/raw` rather than
falling through to coincidentally executable F4/F0 hypotheses.  The DPC+ quarantine
uses the established two-`DPC+`-marker 32K fingerprint; it does not imply ARM or
datastream support. Likewise, if
A5 hard-rejects a detector-signed mapper and the sole remaining hypothesis has
no independent selector/RAM/signature/coverage evidence of its own, mapper
identity remains `unknown/raw`; the rejected signature is diagnostic conflict
evidence, never permission to override the execution contradiction.
Unrecognized layouts that yield no executable instructions fail explicitly rather
than producing a misleading 100%-data source file. A recognized unsupported-format
quarantine may emit exact raw bytes even with zero established 6507 instructions,
because preserving the known-unsupported image is safer than inventing CPU code.

The bounded concrete/hybrid pass now exposes input-gated, self-modifying, and dynamically
constructed RIOT-RAM code while retaining static alternate branch edges. Concrete
execution remains intentionally gated on a trusted cartridge topology; a weak
size-default F8/F6/F4/FA guess is not enough because executing an unsupported mapper
through the wrong hotspot model can manufacture false reachability. DPC concrete execution and unresolved indirect tables remain active roadmap work.
Hybrid fixed-point continuation is implemented conservatively only when the complete
seed state is exact; mapper-owned RAM/latches that are not represented abstractly block
that direction of feedback instead of being guessed. None of these analyses may weaken
the byte-round-trip invariant.

The detailed implementation roadmap and analysis contracts live in
`../developer-notes/disassembler.txt`.

Video inference combines known RIOT timer values, parameterized timer-helper call sites, broad counted-WSYNC kernels, explicit NTSC/PAL/SECAM filename tokens, and a bounded stable-frame execution probe built on the shared `simulator/mos6502` core. Timing-only 50 Hz results remain PAL-family because PAL and SECAM share the frame layout.
