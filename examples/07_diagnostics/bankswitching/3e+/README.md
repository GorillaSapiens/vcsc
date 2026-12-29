```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

<!-- This file is covered under CC0-1.0. See examples/LICENSE.txt. -->

# 3E+ diagnostic (constrained 3E+ profile)

Tigervision 3E+ PASS/FAIL diagnostic for the VCSC constrained 3EP profile.

Layout:
- bank0: fixed 1K ROM at `$1C00` (segment 3)
- bank1-bank3: selectable 2K ROM pairs at `$1400-$1BFF` (segments 1+2)
- RAM: 512B window at `$1000-$13FF` (segment 0)

The test runs from fixed bank0 and calls probes in each selectable pair.
Visual result: green background = PASS, red background = FAIL.
