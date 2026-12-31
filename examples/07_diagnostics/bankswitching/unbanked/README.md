```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

<!-- This file is covered under CC0-1.0. See examples/LICENSE.txt. -->

# Plain 2K and 4K diagnostics

`make` builds `2k_diagnostic.bin` (2,048 bytes) and `4k_diagnostic.bin`
(4,096 bytes). Neither cartridge has bank switching or cartridge RAM.
Both check that startup copied an initialized RIOT RAM byte and cleared
a BSS byte. They show the standard VCSC DIAGNOSTIC banner, green PASS
or dark-red FAIL, and a small `2K` or `4K` label.

Use `make play` to launch both cartridges in order, or `make play-2k` and
`make play-4k` to launch them individually. The disassembler regression checks
that each ROM is recognized and reassembles byte-for-byte, with and
without `--ignore-signature`.
