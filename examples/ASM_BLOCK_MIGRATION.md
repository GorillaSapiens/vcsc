```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

<!-- This file is covered under CC0-1.0. See examples/LICENSE.txt. -->

# Assembly block conversion verification

The conversion from repeated single-line `asm` to `asm { ... }` started from
commit `43a2132b`, using that revision's compiler, assembler, linker, and libraries.

Each of the 45 changed `.c26` files was handled separately:

1. Build its affected example ROMs with previously verified conversions present.
2. Convert the file, preserving assembly instruction order and operands.
3. Rebuild the same ROMs and compare their complete contents byte for byte.
4. Proceed to the next file only after equality was established.

All 58 before/after ROM comparisons passed. The
[per-file record](../test/fixtures/example_asm_block_migration.tsv) lists the
1,731 converted groups and the SHA-256 of each identical ROM pair. Interactive
and repeated-renderer targets were included where available. The unreferenced
192-line preview template was instantiated using seven 16-line sections and
one 80-line section. Chess's generated frame, kernel, and opening sources were
compiled with both their original and converted contents, not merely regenerated
and ignored; their generators were then updated and byte-checked separately.

The assembly inventory also confirms that all 68 assembly-bearing example
sources retain exactly the original instructions. Isolated instructions remain
single-line. Three inline stack-saving aliases remain single-line because alias
definitions cannot contain multiline assembly blocks.
