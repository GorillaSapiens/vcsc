```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

<!-- This file is covered under CC0-1.0. See examples/LICENSE.txt. -->

# M-Network E7 diagnostic

`make` builds the 16 KiB cartridge, and `make play` launches it in Stella as
E7. The screen shows the VCSC DIAGNOSTIC banner, a large PASS or FAIL, and the
`E7` label. The image carries `E7\0\0` at file offset `$3FF8`.

The diagnostic calls code in all seven lower ROM banks. A nested call through
fixed ROM verifies that returning to lower-bank code restores its mapping and
preserves the 16-bit return value. A second check starts from lower RAM, calls
ROM, and verifies that both ends of lower RAM and the selected upper RAM page
remain visible on return. All four upper pages are checked at both ends for
independent storage. See the [E7 library profile](../../../../libraries/vcs/README.md#e7-profile)
for the selector and bank-call contract.
