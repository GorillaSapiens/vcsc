```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

<!-- This file is covered under CC0-1.0. See examples/LICENSE.txt. -->

# Bank-switching diagnostics

This group contains mapper-level diagnostic cartridges rather than gameplay
examples.  They deliberately exercise generated cross-bank JSR/RTS calls,
reset from arbitrary initially selected banks, RIOT-RAM signatures, and
hardware-stack balance. Ordinary application JMPs remain bank-local; only the
reset/vector bridge may perform a mapper-changing one-way transfer.

The [plain 2K and 4K diagnostics](unbanked/) serve as unbanked references.
They check RIOT RAM startup and display the same PASS/FAIL screen with a
`2K` or `4K` label. Both are covered by signature-blind mapper detection tests.

## Diagnostic coverage by mapper

| Mapper profiles | Public diagnostic |
| --- | --- |
| `2K`, `4K` | [Unbanked references](unbanked/) |
| `4KSC` | [Superchip RAM](4ksc/) |
| `F8`, `F8SC`, `F6`, `F6SC`, `F4`, `F4SC` | [F8/F6/F4 family](f864/) |
| `WF8` | [Write-selected F8](wf8/) |
| `BF`, `BFSC`, `DF`, `DFSC`, `EF`, `EFSC` | [BF/DF/EF family](bef/) |
| `EFF` | [EEPROM diagnostic](eff/) |
| `0840` | [EconoBanking](0840/) |
| `0FA0` | [Fotomania](0fa0/) |
| `3E` | [Tigervision 3E](3e/) |
| `3E+` | [Tigervision 3E+](3e+/) |
| `3EX` | [Maximum-size 3EX](3ex_max/) |
| `3F` | [Tigervision 3F](3f/) |
| `CV` | [CommaVid](cv/) |
| `DPC` | [Display Processor Chip](dpc/) |
| `E0` | [Parker Brothers E0](e0/) |
| `E7` | [M-Network E7](e7/) |
| `F0` | [Dynacom Megaboy](f0/) |
| `FA` | [CBS RAM Plus](fa_ram_plus/) |
| `FA2` | [Harmony FA2](fa2/) |
| `FC` | [Amiga Power Play](fc/) |
| `FE` | [Activision SCABS](fe/) |
| `JANE` | [Atari JANE](jane/) |
| `OMNI` | [OmniCart](omni/) |
| `SB` | [Superbank](sb/) |
| `UA`, `UASW` | [UA and swapped UA](ua/) |
| `WD` | [Wickstead Design](wd/) |
| `X07` | [AtariAge X07](x07/) |

The matrix below describes the individual self-tests and their variants.

Every diagnostic here except `standard_renderer/` displays the white 48×11
[`splash.png`](splash.png) graphic at the top center, including the maximum-size
diagnostics' blue WAIT frames. The shared [`splash.c26`](splash.c26) raster uses
one RAM row byte and no glyph pointers. It consumes the existing upper blank
area; the centered status and cartridge labels retain their positions and
visible-line budget. A temporary pixel byte uses one hardware-stack byte,
in addition to ordinary callers, and is popped within each row. Graphics and player VDEL
are cleared on exit. Mapper call matrices, RAM tests, and mapper layouts are
unchanged.

The [`bef/`](bef/) example builds BF/BFSC, DF/DFSC, and EF/EFSC from one
Makefile. Run `make` there to build all six ROMs, or `make play` to launch
each in order after the previous Stella window closes. The cartridges run
all 4,096, 1,024, and 256 ordered
bank pairs respectively, including same-bank calls. The generated rows use
ordinary C calls and check the return value, signature, caller bank, and stack
balance at each pair. They are built in groups of 16 rows to stay below the
o26 per-object segment limit without changing mapper corridors or coverage.
The SC variants also verify reset-time RAM initialization and leave RAM dirty
for the next reset. `make play` runs Stella at `STELLA_SPEED=1000` by default.

Before startup or the call matrix, BEF diagnostics read a fixed, unique ROM
marker through every selector. Superchip builds also verify the split RAM
ports at the verified home bank before initialization. On a mismatch, the
replicated reset code draws the standard banner, white `FAIL` and the ROM's
mapper label on the usual dark-red background without another bank switch.
The fallback requires the emulator to fetch the replicated
reset vectors and boot code; a decoder that prevents reset or rejects the
image cannot be guaranteed to display anything.

The [`x07/`](x07/) diagnostic builds `x07_diagnostic.bin` with `make` and runs
it in Stella with `make play`. It checks all 256 ordered C calls, including
same-bank calls, with source and destination signatures, 16-bit returns,
nested calls, and stack balance. A replicated C routine exercises the
bank-dependent TIA bindings in banks 14 and 15. The standard banner and
`X07` label stay in bank 0 for both PASS and FAIL. Run with X07 autodetection
or select X07 explicitly; other mapper selections are not supported.

The [`sb/`](sb/) example builds 128 KiB and 256 KiB SUPERbanking diagnostics.
They test all 1,024 and 4,096 ordered C bank calls, including the same-bank
diagonal, nested calls, return values, and stack balance. Both display the
standard banner and `SB` label on PASS or FAIL. `make play` runs both in
Stella with autodetection at `STELLA_SPEED=1000` by default.

The [`eff/`](eff/) diagnostic builds `eff_diagnostic.bin`; `make play` runs it
in an EFF-capable Stella. **It overwrites all 2,048 bytes of the cartridge
EEPROM.** After a write sweep it resets the `$ACE1` LFSR seed and verifies the
same byte pattern at every address. During the test (one byte per frame,
about 68 seconds at real speed), it shows the standard banner and `EFF`
label on blue, with the same `wait` spinner as 3E Max. It then shows the
standard green PASS or red FAIL screen.

E0 and the F8/F6/F4 diagnostic family use the phase-controlled 81-line visible
tail followed by `diagnostic_splash_begin_overscan()`. Its fixed 43-cycle delay
finishes the last complete pixel row; a calibrated TIM64T preload of 33 accounts
for the later overscan entry. The shared splash overscan closeout supplies the
one remaining blanked scanline to reach a 262-line frame without shifting the
logo or status graphics. Native tests check the actual frame period in
addition to the visible raster.

After editing the one-bit grayscale image, regenerate the checked-in raster:

```sh
cd examples/07_diagnostics/bankswitching
perl make_splash.pl splash.png splash.c26
```

Builds consume the checked-in C26 and track it as a dependency; no image tools
are needed to build the cartridges. CV and 3F use externally supplied status
pointers instead of generating unused decimal pointers. Maximum-size 3F shares
its visible kernel between WAIT and PASS/FAIL and keeps its small font
page-contained to preserve the kernel's indexed-load cycle counts.

The public ABI for selector-controlled cross-bank C calls is
[`../../../BANKSWITCHING.md`](../../../BANKSWITCHING.md). F8/F8SC/F6/F6SC/F4/F4SC,
FA, and DPC exercise the six-byte destination-descriptor ABI now. Other inline
mapper diagnostics temporarily use compatibility trampolines that skip the third
byte until their mapper-specific conversion, without weakening their ordered
call matrices.

The source is parameterized so one editable cartridge produces six mapper
diagnostics—F8, F6, F4, F8SC, F6SC, and F4SC—plus `f864/poisoned.bin`, a
deliberately failed F8SC image and the only one that displays `poison` instead
of its mapper label. The SC diagnostics also
certify hostile initial RAM, mixed BSS/DATA startup, bank-switch persistence,
and reinitialization after console reset without adding more cartridges. The `01_f864`
diagnostic executes its complete ordered C-call matrix internally.

Generated JSR/RTS paths need a stronger test than merely touching every bank.
`test/vcs_bankswitching_call_matrix.pl` builds one ROM per source bank and makes
that source call every destination bank, checking metadata, return value,
hardware-stack balance, and simulator execution. This covers every ordered JSR
pair for F8/F8SC, F6/F6SC, F4/F4SC, FA, both FA2 profiles, JANE, 0840,
UA/UASW, 0FA0, DPC, 3F, and 3E. These migrated mappers use fixed
inline-target blocks with zero legacy per-target JSR bridges; 3F and 3E use
selector-value descriptors for lower banks and `$FF` for their fixed final bank.

The public VCSC cartridge profiles also stamp the final physical bank with a
four-byte mapper signature at logical addresses `$xFF8-$xFFB` (eight bytes before that bank ends). Short mapper names are
ASCII-NUL padded except where the mapper's detector requires a four-letter tag.
The complete public catalog, including unbanked profiles, is
`2K\0\0`, `4K\0\0`, `4KSC`, `F8\0\0`, `F8SC`, `F6\0\0`, `F6SC`,
`F4\0\0`, `F4SC`, `BF\0\0`, `BFSC`, `DF\0\0`, `DFSC`, `EF\0\0`, `EFSC`, `EFF\0`, `FA\0\0`, `CV\0\0`, `OMNI`, `JANE`, `0840`, `UA\0\0`,
`UASW`, `0FA0`, `E0\0\0`, `E7\0\0`, `FE\0\0`, `WD\0\0`, `DPC\0`, `3F\0\0`,
`3E\0\0`, `3E+\0`, `3EX\0`, `F0\0\0`, `FC\0\0`, `SB\0\0`, `WF8\0`, and `X07\0`.
Only the final CPU-mapped bank in file order contains the signature; later DPC data-only chunks are excluded. Selector-hotspot addresses are valid storage
for these bytes because hardware switching is caused by accessing the address,
not by the byte stored there. Where the final file bank also owns the vector
page, the final two signature bytes replace only the unused 6507 NMI vector and
leave RESET and IRQ/BRK intact. FE is the exception: its signature is in final
file bank 1 at `$DFF8-$DFFB`, while RESET and IRQ/BRK remain in startup bank 0
at `$FFFC-$FFFF`.

`03_fa_ram_plus/` is the dedicated CBS FA/RAM Plus diagnostic. It displays
`pass`/`FAIL`, uses the descriptor ABI for the complete 3x3 ordered call
matrix, uses all 256 bytes of cartridge RAM, and verifies startup from physical
bank 2. Same-bank matrix legs remain ordinary JSRs; the other six carry
`.banktarget`. The shared ordered-call regression independently repeats the
exhaustive FA matrix with hardware-stack checks.

`04_4ksc/` is the direct 4K Superchip diagnostic. It allocates all 128 bytes of
Superchip RAM, verifies DATA/BSS reset initialization and read/write aliases,
and displays `4KSC` below the green `pass` or red `FAIL` result.

`05_omni/` is the OmniCart PHM direct-addressing diagnostic. It uses all
4K of same-address `cartram`, calls through all seven RO islands with ordinary
16-bit JSR/RTS and data references, and displays `OMNI` below `pass`/`FAIL`.
There is no Stella target because released Atari hardware/emulators do not expose
PHM's recovered upper address bits; the regression suite executes the cartridge
with `vcsc-sim`'s selector-free OMNI logical layout. Seven ROM-island identity
bytes are checked at reset before cartridge-RAM initialization or cross-island
calls. Unsupported F4 address mirroring takes a home-island-only FAIL display;
it is also exercised under F4 simulation and Stella, not mistaken for OMNI PASS.

`06_cv/` is the fixed CommaVid CV diagnostic. It uses all 1024 bytes of
`cartram`, verifies DATA/BSS initialization and the `$F000/$F400` split aliases,
and displays `CV` below `pass`/`FAIL`. The generated image includes the
`STA $F400,Y` byte pattern used by Stella for CV autodetection.

`07_jane/` is the 16K JANE diagnostic. It preserves physical file-bank order
0/1/2/3 for selectors `$1FF0/$1FF1/$1FF8/$1FF9`, while hardware startup is
physical bank 1. The self-test begins correctly from every possible selected
bank and executes all 16 ordered source/destination C-call pairs, checking return
values and hardware-stack balance; one pair contains an additional nested
cross-bank call. It displays `JANE` below `pass`/`FAIL`. The image also carries Stella's
`LDA $FFF1; RTS` autodetection byte pattern as inert data.

`08_0840/` is the 8K 0840/EconoBanking diagnostic. Physical bank 0 powers up;
reads or writes in the decoded `$0800` family select bank 0 and the `$0840`
family selects bank 1. Generated bank bridges use an NMOS absolute NOP read so
selection does not write mirrored console devices. The diagnostic exercises
nested calls/returns and displays `0840` below `pass`/`FAIL`; its repeated
`NOP $0800; JMP` reset bridges also provide the standard emulator detector
pattern.

`09_ua/` contains paired 8K UA and UASW diagnostics. UA decodes selector aliases
with `(A & $1260)==$0220` for physical bank 0 and `==$0240` for bank 1; aliases
such as `$02A0/$02C0` therefore select the same banks. UASW uses the identical
decoder with the bank association reversed. Both power up in physical bank 0,
use read-only NMOS absolute-NOP selector accesses in generated bridges, and
preserve the underlying TIA/RIOT-side transaction when a low-address selector
is read or written. The paired cartridges display `UA` or `UASW` below the
common `pass`/`FAIL` result.

`10_0fa0/` is the Brazilian Fotomania 0FA0 diagnostic. Physical/file bank 1 is
the startup bank. The mapper uses the explicit mask `(A & $16E0)`: `$06A0`
selects physical bank 0 and `$06C0` selects physical bank 1, with A11, A8, and
A4-A0 acting as aliases. VCSC uses `$0FA0/$0FC0` as canonical selector accesses,
and the focused regression also proves noncanonical read/write aliases. The
cartridge displays `0FA0` below the large `pass`/`FAIL` result.

`11_e0/` is the Parker Brothers E0 automatic-call diagnostic. VCSC constrains
E0 to `[0,1,6,7]`, `[2,3,6,7]`, and reset state `[4,5,6,7]`, with banks 6/7
resident. The cartridge executes all 64 ordered physical-bank calls, nested
cross-state calls from resident banks, state restoration, and a 16-bit return;
`make play` forces Stella's `E0` mapper.

## Banked standard renderer

`02_standard_renderer/` is the consolidated F8 integration of the maintained
standard all-five renderer with generic C26 topology.  Its only bank switch is a
VBLANK-only overscan-hook round trip; F6, F4, F8SC, and unbanked-reference builds
remain private regression variants of the same source.

`12_3f/` is the classic 3F diagnostic. It exercises multiple lower 2K ROM banks
plus the fixed final 2K, forces Stella's 3F mapper, and renders large PASS/FAIL
with small `3F`. The profile transparently uses the `$40-$7F` TIA mirror so
ordinary display writes do not become 3F bank-select writes.

`13_3e/` is the classic 3E diagnostic. It exercises lower-ROM switching and
compiler-generated `swapram` lvalue accesses across two distinct 1K RAM banks,
checks RAM persistence and ROM restoration, and never writes `$3E`/`$3F`
directly in application code. It then renders large PASS/FAIL with small `3E`.

`14_fe/` is the released two-bank FE/SCABS diagnostic. Physical/file bank 0 is
the `$F000-$FFFF` startup view and physical/file bank 1 is the `$D000-$DFFF`
alternate view. FE has no ordinary selector hotspot: an access to mirrored
`$01FE` arms a one-cycle-delayed latch, and the following bus value chooses the
bank. The diagnostic sets `SP=$FF` and exercises the released-cartridge direct
`JSR`/`RTS` switching idiom, verifies that the return restores both bank and
stack state, and renders large PASS/FAIL with small `FE`. Its display deliberately
uses BSS-only/simple startup so generic initialization cannot touch `$01FE` via
temporary stack traffic. `make play` forces Stella's `FE` mapper.

`15_wd/` is the Wickstead Design diagnostic for the corrected 8K image layout.
The compiler profile deliberately treats hardware state 1 (`0,1,2,3`) as logical
bank0 and state 2 (`4,5,6,7`) as logical bank1, so all executable 1K chunks keep
canonical addresses. The self-test exercises automatic descriptor calls in both
directions including a nested return, verifies the delayed selector latch and
always-live 64-byte `$1000/$1040` split RAM, and retains raw simulator coverage
for a non-ABI hardware arrangement. Ordinary TIA I/O uses the `$40-$7F` mirror.
The visible cartridge renders big/wide PASS/FAIL with small `WD`; `make play`
forces Stella's `WD` mapper.

`16_dpc/` is the DPC diagnostic. It emits the conventional 10,495-byte image
as two F8-style program banks plus a 2K display-data bank and 255-byte Poly8
tail, both declared `$data_only`. The self-test executes the complete 2x2
ordered program-bank call matrix plus a nested cross-bank return, reads and
checksums every display byte through DPC fetcher 0 including an 11-bit counter
wrap check, then resets and verifies the complete 255-state DPC RNG sequence. It renders large PASS/FAIL
with small `DPC`; `make play` forces Stella's `DPC` mapper.

- `17_fa2` — FA2 28K seven-bank + 256-byte cartridge-RAM PASS/FAIL diagnostic.
  The visible cartridge uses a representative seven-bank nested chain; the shared
  ordered-call regression exhaustively covers every source/destination pair for
  both the six-bank and seven-bank FA2 profiles.

`18_3f_max/` is the maximum-size 3F torture diagnostic: 256 physical 2K banks
(512K total). It executes the complete 255 x 255 ordered matrix among the
selectable lower banks, exercises lower<->fixed calls in both directions, checks
physical-target identity, source restoration, and stack balance, then displays
`pass`/`FAIL` with exactly `3F max` on the second line.


`19_3e_max/` is the Stella-compatible maximum-size 3E torture diagnostic:
256 physical 2K ROM banks (512K) plus all 32 x 1K / 32K of Stella 3E RAM. It
runs the same exhaustive 255 x 255 lower-ROM call matrix as `3F max`, then
fills and verifies every RAM byte with one continuous maximal 16-bit LFSR
stream so different RAM banks cannot pass through aliasing. A stable blue
`wait` spinner is shown throughout, followed by `pass`/`FAIL` and `3E max`.
