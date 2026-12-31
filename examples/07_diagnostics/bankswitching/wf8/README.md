```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

<!-- This file is covered under CC0-1.0. See examples/LICENSE.txt. -->

# WF8 diagnostic

`make` builds the 8 KiB WF8 PASS/FAIL diagnostic; `make play` runs it in
Stella with `-bs WF8`. Both 4 KiB banks map at `$F000–$FFFF`. On a write
to `$1FF8`, bit 2 chooses the bank (`$00` selects 0 and `$04` selects 1).
The replicated RESET bridge selects bank 0 from either startup bank.
The linked signature is `WF8\0` at file offset `$1FF8`.

The diagnostic makes a nested bank 0 → 1 → 0 call, checks that each return
restores its caller, and verifies a 16-bit return value. The screen shows the
VCSC DIAGNOSTIC banner, a large PASS or FAIL result, and the `WF8` label.
The diagnostic uses only writes for switching. `test/vcs_wf8.pl` separately
checks that reads and `$1FF9` accesses do not switch in `vcsc-sim`.
