```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

<!-- This file is covered under CC0-1.0. See examples/LICENSE.txt. -->

# 3E+ diagnostic

Tigervision 3E+ PASS/FAIL diagnostic for the VCSC `3E+` profile. `make` builds
an 8 KiB ROM; `make play` runs it in Stella.

Bank 0 holds startup ROM in segment 3 (`$1C00`), banks 1–6 hold code in the
two middle segments, and bank 7 holds the large result font in segment 0.

The diagnostic makes 21 calls across the code banks. It also uses ordinary
C26 `swapram` reads and writes to check both ends of physical RAM bank 63,
selected by `$FF` in segment 3. The write alias is `$1E00–$1FFF`; reads use
`$1C00–$1DFF`. The RAM relay must restore startup ROM before the probe can
continue. The other RAM banks are reserved for placement, not initialized or
tested by this ROM.

The screen shows the VCSC DIAGNOSTIC banner, the mapper name, and a large
PASS or FAIL. `test/vcs_3eplus_diagnostic_stella.pl` checks both outcomes in
Stella, and `test/vcs_3eplus_swapram.pl` separately sweeps all 256 selector
values in `vcsc-sim`.
