```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

# VCSC Toolchain

`vcsc` is a deliberately small C-like compiler and complete development
toolchain for the Atari 2600/VCS. It targets the 6507 processor, the TIA/RIOT
memory model, and tiny cartridge programs rather than general-purpose 6502
systems.

VCSC began as an Atari-focused specialization of the broader
[N project](https://github.com/GorillaSapiens/n), but this repository is a
standalone toolchain. It does not preserve the parent project's source,
object, runtime, or ABI compatibility.

The public command is `vcsc`. It coordinates the compiler, assembler, linker,
runtime library, and target support files needed to turn VCSC source into an
Atari 2600 cartridge image. Separate low-level tools remain available for
people who want to inspect or control individual stages.

Canonical file suffixes are:

- `.c26` — VCSC source
- `.s26` — VCSC assembler source
- `.o26` — relocatable object
- `.l26` — object library/archive
- `.bin` — linked cartridge image

The object and archive formats are VCSC-specific. Renamed artifacts from the
parent toolchain are rejected rather than accepted by accident.

## What is included

The repository contains:

- a C-like compiler designed around fixed-width data and constrained hardware;
- a 6502/6507 assembler;
- a whole-program linker with VCS memory-layout support;
- an object-library archiver;
- a high-level build driver;
- a matching simulator used by the regression suite, including cfg-driven
  F8/F6/F4, Superchip, and CBS FA/RAM Plus cartridge execution;
- `vcsc-disas`, a byte-exact Atari cartridge disassembler that emits `.s26`
  source and performs conservative mapper/video/controller analysis;
- a small runtime library;
- Atari 2600 bindings, reusable display and audio support, and maintained
  renderer implementations;
- editable example cartridges and an automated test suite.

The normal build flow is:

```text
.c26 source -> compiler -> .s26 assembly -> assembler -> .o26 objects
            -> linker + runtime/support libraries -> .bin cartridge
```

## Building

Building VCSC from source requires a C compiler, a C++ compiler, GNU make,
Perl, `bison`, and `flex`. Perl is a normal build requirement; generated source
artifacts are regenerated from their authoritative inputs rather than shipped
as a partial Perl-free bootstrap set.

Build the tools without running the complete suite:

```sh
make tools
```

Run the normal build and non-chess test pass:

```sh
make
```

Useful top-level targets include:

```sh
make test          # tool/component and non-chess e2e tests (also plain make)
make component     # compile-only tool/component checks (alias: make unit)
make unit          # compile-only tests
make e2e           # non-chess linked/simulated and Stella/Xvfb tests
make chess_test    # all chess checks: CPU/metadata, gameplay and Stella
make fonts         # regenerate all library/example font subsets from *_ascii.c26
make installcheck  # staged manifest validation + representative installed-toolchain smokes
make rebuild       # explicit clean rebuild; ordinary targets are incremental
make linux         # build a self-contained native Linux tar.gz with examples
make windows       # cross-build a self-contained 64-bit Windows zip with examples
make stella-bank-test STELLA=stella  # focused rerun of mapper Stella certification
make stella-player-color-192-test STELLA=stella  # focused rerun: player-color-192 raster
make stella-all-five-player-color-192-test STELLA=stella  # focused rerun: all-five + per-row colors
make stella-all-five-player-color-181-test STELLA=stella  # focused rerun: 181 gameplay + scores
make stella-multisprite-test STELLA=stella  # focused rerun: multisprite pixel oracle
make docs          # Doxygen output under doxygen/
make clean
```

Stella and Xvfb are required for `make test`, `make e2e` and `make chess_test`.
Maintained Stella raster and mapper certifications are part of the normal e2e
suite; the `stella-*` targets above are convenient focused reruns, not an
optional test tier. `make unit` remains compile-only.
Chess-specific `vcs_chess_*` cases (including `.test` wrappers) run only in
`make chess_test`, not the default pass. Run both `make test` and
`make chess_test` for complete coverage. Direct `test/test.pl` invocations
remain unfiltered unless given `--exclude-chess` or `--chess-only`.
The opt-in `make iteration TEST_JOBS=4` conversion gate retains its focused
chess CPU/metadata checks; it is not the default test selection.
The test harness supplies a private Stella basedir, redirects HOME/XDG state into
that private tree, and uses the checked-in 792-byte `test/fixtures/stella/stella.pal`,
which pins the NTSC, PAL, and SECAM RGB tables from `compiler/builtin_rgb.c`.
Stella raster references therefore use exact RGB without depending on the host
Stella version's built-in palette or saved settings.

Selected emulated frames are recorded with upstream Stella `-rawstream`, then
converted to native PNGs by `test/rawstream2png/`. Visual tests require a Stella
build advertising `-rawstream`, plus pkg-config and libpng development files for
the standalone C++ converter. See [capture and reproduction instructions](test/rawstream2png/README.md).

Installation and release payloads are owned by `packaging/install.manifest`.
`make install`, `make uninstall`, `make package`, `make linux`, and
`make windows` all consume that manifest rather than maintaining separate file
lists.  The historical sieve smoke is now an ordinary `make e2e` test.

## Quick start

Build the blank-screen example through the high-level driver:

```sh
./driver/vcsc -I libraries/vcs \
  examples/01_basics/blank_screen/blank_screen.c26 \
  -o blank_screen.bin
```

The result is a 4096-byte unbanked VCS cartridge image suitable for Stella or
compatible hardware and emulators. A successful link also produces debugger
and layout information beside the cartridge image; see the linker documentation
for those outputs and their naming controls.

Most users should begin with the high-level driver and the examples. The
individual stage tools are useful when debugging generated assembly, creating
reusable object libraries, or integrating separately assembled code.

To reverse-engineer an existing cartridge while preserving it byte for byte:

```sh
./disassembler/vcsc-disas game.bin
./assembler/vcsc-as --hex=game.hex game.s26
```

See [`disassembler/README.md`](disassembler/README.md) for mapper inference,
overlapping-code handling, hardware-register symbolization, and the standalone
corpus round-trip verifier.

## Toolchain components

- [`driver/`](driver/) — the `vcsc` front end that coordinates compilation,
  assembly, and linking.
- [`compiler/`](compiler/) — the VCSC language implementation and generated-code
  model.
- [`assembler/`](assembler/) — 6502/6507 assembly, object generation, and opcode
  configuration.
- [`linker/`](linker/) — whole-program selection, memory placement, stack sizing,
  cartridge output, and debugger metadata.
- [`archiver/`](archiver/) — creation and maintenance of `.l26` object libraries.
- [`simulator/`](simulator/) — the execution engine used by automated tests.
- [`disassembler/`](disassembler/) — `vcsc-disas`, which turns cartridge `.bin`
  images back into byte-exact VCSC `.s26` source with conservative Atari-specific
  analysis.
- [`libraries/runtime/`](libraries/runtime/) — startup and runtime support linked
  into cartridge programs as needed.
- [`libraries/vcs/`](libraries/vcs/) — Atari 2600 hardware definitions and
  reusable target-side support.

Each directory has its own README describing its command-line interface,
formats, implementation contracts, and specialized features.

## Language and execution model

The language is intentionally smaller and more explicit than C. Its design is
shaped by the Atari 2600 rather than by hosted-computer conventions:

- fixed-width integer and packed-decimal types;
- static, non-reentrant function activations;
- no direct or mutual recursion;
- directly named call targets rather than function pointers;
- explicit hardware references, memory regions, and inline assembly;
- Direct Register Access pseudo-objects for exact A/X/Y/S and status-flag
  operations without hidden register preservation or stack traffic;
- whole-program memory overlay and hardware-stack sizing;
- predictable integration with cycle-counted assembly components.

VCSC is well suited to initialization, game-state updates, controller handling,
score logic, VBLANK and overscan work, and orchestration of display components.
Cycle-critical visible-scanline code remains separately assembled where exact
instruction timing matters. DRA is deliberately narrow: `$A`, `$X`, and `$Y`
support exact direct loads/stores and native register transfers; `$S` is only
available through native TSX/TXS forms; selected status flags support direct
branch tests and native flag-setting/clearing instructions. There is no `$_` or
ordinary `$P`; `$$` remains the unrelated static function-return object.

See [`compiler/README.md`](compiler/README.md) for the language reference and
[`compiler/ABI.txt`](compiler/ABI.txt) for the calling and data-layout contract.

## Atari 2600 support

[`libraries/vcs/`](libraries/vcs/) provides the target definitions and reusable
support needed by cartridge programs, including hardware bindings, linker
configuration, frame support, display resources, and maintained renderer
families. The library README is the catalog and integration guide for those
pieces.

Mapper-owned cartridge RAM uses one programmer-facing named-memory qualifier,
`cartram`, across Superchip, CBS FA/RAM Plus, CommaVid CV and OMNI profiles. The selected
profile defines the actual size and read/write windows, while ordinary unqualified
variables remain in RIOT RAM. See [`libraries/vcs/README.md`](libraries/vcs/README.md)
for the mapper-specific layouts.

VCSC's public Atari mapper profiles place a four-byte mapper signature at
logical addresses `$xFF8-$xFFB` in the final physical bank written to the cartridge
image (eight bytes before that bank ends). Short names are ASCII-NUL padded
unless the mapper uses a four-character detection tag.
The complete public signature catalog is `2K\0\0`, `4K\0\0`, `4KSC`,
`F8\0\0`, `F8SC`, `F6\0\0`, `F6SC`, `F4\0\0`, `F4SC`, `BF\0\0`, `BFSC`, `DF\0\0`, `DFSC`, `EF\0\0`, `EFSC`, `EFF\0`, `FA\0\0`, `FA2\0`,
`CV\0\0`, `OMNI`, `JANE`, `0840`, `UA\0\0`, `UASW`, `0FA0`, `E0\0\0`, `E7\0\0`,
`FE\0\0`, `WD\0\0`, `DPC\0`, `3F\0\0`, `3E\0\0`, `3E+\0`, `3EX\0`, `F0\0\0`,
`FC\0\0`, `SB\0\0`, `WF8\0`, and `X07\0`. The
signature is image metadata: bytes at selector-hotspot addresses are safe because
the address access, not the stored value, performs the hardware bank switch. The
last two signature bytes intentionally occupy the otherwise-unused 6507 NMI
vector; RESET and IRQ/BRK vectors remain normal. Besides making VCSC ROMs easy to
identify in a hex dump, `4KSC` ends in the `SC` marker used by Stella for 4KSC
autodetection. See [`libraries/vcs/README.md`](libraries/vcs/README.md) for the
profile layouts and [`linker/README.md`](linker/README.md) for the generic
`$signature:TEXT` facility.
See [`BANKSWITCHING.md`](BANKSWITCHING.md) for the public selector-controlled
cross-bank call ABI and mapper descriptor contract.

The examples are intentionally editable demonstrations rather than frozen test
fixtures. Their runnable leaves are organized under seven purpose categories:
basics, components, controllers, renderers, video standards, games, and
diagnostics. Shared `_common` source is non-runnable. See
[`examples/README.md`](examples/README.md) for the current hierarchy, renderer
identities, and build instructions.

## Installing and packaging

The default installation prefix is `/opt/vcsc`:

```sh
make install
make install DESTDIR=/tmp/vcsc-pkg
make uninstall
make package
make linux
make windows
```

The installed tree contains the command-line tools, runtime library, assembler
configuration, Atari 2600 support files, and editable examples under
`$(PREFIX)/examples` (normally `/opt/vcsc/examples`). The installed example
Makefiles are rewritten only to use the installed `bin/vcsc`; their existing `libraries/vcs` path is valid in both the source and installed trees.
The driver locates sibling tools and the `libraries/` tree relative to the common
installation prefix, while still supporting in-tree development builds.
`make package` includes the same installed examples in its `/opt/vcsc` image.

`make linux` builds all seven host tools with static linkage, stages the normal
support tree plus the editable examples, and writes
`vcsc.linux.YYYYMMDD_HHMMSS.tar.gz`. The archive contains a relocatable `vcsc`
directory that can be unpacked and run without installation. See
[`LINUX.md`](LINUX.md) for prerequisites, package layout, and usage.

`make windows` uses a MinGW-w64 cross toolchain to build `.exe` versions of all
host tools with static compiler runtimes, stages the normal support tree plus
the editable examples, and writes `vcsc.windows.YYYYMMDD_HHMMSS.zip`. The zip
is relocatable after unpacking and includes a `vcsc.cmd` wrapper for native
Windows use. See [`WINDOWS.md`](WINDOWS.md) for prerequisites, package layout,
and usage.

See [`driver/README.md`](driver/README.md) and
[`libraries/runtime/README.md`](libraries/runtime/README.md) for installed
search paths and runtime details.

## Testing

`make test` runs the non-chess selection of [`test/test.pl`](test/test.pl).
`make chess_test` runs the separate chess selection, including both CPU/metadata
oracles and native Stella gameplay checks. The default suite
covers compiler diagnostics and code generation, assembler and linker behavior,
linked-program execution, target-library integration, renderer timing, and
source-tree hygiene. Test cases run eight-at-a-time by default, and `make test`
writes per-case elapsed wall-clock times to `test-times.tsv`; override the
filename with `TEST_TIMINGS=/path/to/file.tsv`, disable timing output with
`TEST_TIMINGS=0`, or force serial execution with `TEST_JOBS=1`. Timing rows are
flushed as tests are reported, so interrupted
runs retain partial profiling data. `make slow-tests` prints the 20 slowest
recorded cases (`TEST_SLOWEST=N` changes the count) without rerunning tests.

Run selected tests directly from `test/`, for example:

```sh
cd test
./test.pl inline_function_codegen_test.c26
./test.pl --compile-only default_parameter_direct_cycle_error_test.c26
./test.pl --e2e-only vcs_standard_playercolors.pl
```

See [`test/README.md`](test/README.md) for test metadata, fixtures, filtering,
and runner behavior.

Banked mapper certification has two layers inside the normal e2e suite: the tests execute every F8/F6/F4
transition through `vcsc-sim` and also run the visible PASS/FAIL diagnostic in Stella.
`make stella-bank-test` is a focused rerun of that coverage from every forced physical startup bank and under
randomized developer startup-bank selection. CBS FA/RAM Plus has its own public
`examples/07_diagnostics/bankswitching/fa_ram_plus` PASS/FAIL cartridge and emulator-backed
self-test covering all three selectors, startup physical bank 2, and all 256 bytes
of cartridge RAM. `examples/07_diagnostics/bankswitching/4ksc` similarly exercises direct
4K Superchip RAM, including the full 128-byte split-address device, and displays
`4KSC` beneath its PASS/FAIL result.

## Documentation

Documentation is organized by responsibility:

- [`compiler/README.md`](compiler/README.md) — language and generated-code model
- [`compiler/ABI.txt`](compiler/ABI.txt) — ABI and data-layout contract
- [`driver/README.md`](driver/README.md) — high-level build driver
- [`assembler/README.md`](assembler/README.md) — syntax, opcodes, directives, and objects
- [`linker/README.md`](linker/README.md) — scripts, placement, stack sizing, and outputs
- [`archiver/README.md`](archiver/README.md) — `.l26` archive operations and format
- [`simulator/README.md`](simulator/README.md) — execution, tracing, and host calls
- [`libraries/runtime/README.md`](libraries/runtime/README.md) — runtime archive construction
- [`libraries/vcs/README.md`](libraries/vcs/README.md) — target bindings and reusable VCS support
- [`examples/README.md`](examples/README.md) — example organization and renderer demonstrations
- [`test/README.md`](test/README.md) — unified test harness

Doxygen input is also available through `make docs`.

## Licensing

The compiler, linker, assembler, archiver, VCSC-written simulator code, driver,
tests, and repository-level build glue are licensed under GPL-3.0-or-later. The
bundled `simulator/mos6502` CPU core is third-party code by Gianluca Ghettini
and is licensed separately under the MIT License; see
`simulator/mos6502/LICENSE.txt`. Everything under `libraries/` and, by default,
`examples/` is covered under CC0-1.0 so cartridge authors may freely reuse that
material. The animated-sprite example at
`examples/04_renderers/player_color/animated_sprites/` is the sole exception and is
covered by its local CC BY-NC-SA 4.0 `LICENSE.txt`. See `COPYING`,
`simulator/mos6502/LICENSE.txt`, `libraries/LICENSE.txt`, and
`examples/LICENSE.txt` for the governing texts.
