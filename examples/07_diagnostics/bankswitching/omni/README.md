```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

<!-- This file is covered under CC0-1.0. See examples/LICENSE.txt. -->

# OmniCart OMNI diagnostic

`omni_diagnostic.c26` is the public PASS/FAIL cartridge for the planned
OmniCart PHM `OMNI` direct-addressing profile. It displays lowercase `pass` on
a green background when all checks succeed and uppercase `FAIL` on a dark-red
background otherwise, with `OMNI` centered below the result.

OMNI is not conventional bank switching. The generated 32K image contains eight
4K file chunks mapped directly to logical `$1000`, `$3000`, `$5000`, `$7000`,
`$9000`, `$B000`, `$D000`, and `$F000`. `$1000-$1FFF` is the common `cartram`
region; the other seven islands hold code and constants. There are no selector
hotspots, wrong-bank startup states, vector bridges, or call trampolines in
normal OMNI execution.

The first bytes at `$3000/$5000/$7000/$9000/$B000/$D000/$F000` contain
`$03/$05/$07/$09/$0B/$0D/$0F`. A diagnostic-local reset entry checks these
identities before entering stock DATA/BSS startup or making any cross-island
calls. The profile's optional `OMNI_ROM_IDENTITIES` alias reserves those bytes
and the diagnostic's unsupported-F4 reset trailers;
ordinary OMNI applications retain the original allocation windows.

On an unsupported 13-bit-address emulator, these addresses alias instead of
identifying seven independent ROM islands. The reset check then skips cartridge
RAM initialization and the complete self-test, initializes only console TIA/RIOT
state, and displays dark-red `FAIL` / `OMNI` (`failure=$04`). In particular, this
avoids touching F4's `$1FF4-$1FFB` selector hotspots during cartridge-RAM clearing.
The FAIL display, fonts and runtime helpers stay in the home `$F000` island.

Stella normally starts F4 in file bank 0 rather than OMNI's home file bank 7.
Each non-home file chunk therefore contains a fallback vector to `$FFE0` and
an `LDA $1FFB` prefix; the home chunk resumes with `JMP __reset`. This reaches
the same preflight from every F4 start bank, including Stella's default. These
trailers are never executed on OMNI. The trailer in the first file chunk only
occupies otherwise unused RAM-image bytes; normal startup still initializes
all 4096 writable cartridge bytes.

The diagnostic consumes all 4096 bytes of `cartram`, verifies normal DATA/BSS
startup initialization, writes persistent sentinels, and executes a nested direct
call chain through every RO island before returning normally. Each probe also
reads constants across island boundaries, so both control transfers and data
references exercise ordinary 16-bit logical addressing.

No released Atari cartridge or emulator currently implements OmniCart PHM's
recovered upper address bits. Stella's F4 interpretation is therefore expected
to show FAIL, not PASS; it does not validate OMNI functionality. There is
intentionally no `make play` target for a supported OMNI emulator.
`make` builds the 32K diagnostic for toolchain inspection and future OmniCart
hardware. VCSC's automated regression suite executes the same self-test through
`vcsc-sim` using the emitted OMNI map, which models the direct logical layout but
no mapper state because OMNI has none. Regression checks also corrupt every
identity independently, execute the unmodified image with F4 address decoding,
and grade its actual FAIL screen in Stella from its default and all eight
forced F4 start banks.
