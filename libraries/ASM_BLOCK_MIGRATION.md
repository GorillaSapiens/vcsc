```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

<!-- This file is covered under CC0-1.0. See libraries/LICENSE.txt. -->

# Assembly block conversion verification

The library conversion started from commit `3191d231`, after the examples were
converted. Each affected `.c26` file was handled separately:

1. Build all affected example ROMs with previously verified conversions present.
2. Convert consecutive assembly instructions to `asm { ... }`, retaining their
   order, operands, addressing-mode suffixes, comments, and directives.
3. Rebuild and compare the complete ROM contents byte for byte.
4. Proceed to the next file only after equality is established.

All 375 comparisons passed across 33 converted files and 514 assembly groups.
The [per-file record](../test/fixtures/library_asm_block_migration.tsv) records
counts and a digest of each sorted ROM hash manifest. The complete manifests,
before-ROM snapshots, witnesses, and build logs are retained locally under
`/home/opencode/library-asm-migration/`. All 129 library C26 sources retain
their baseline assembly instruction sequences; no convertible groups remain.

Interactive and repeated-renderer targets are included where available. Large
mapper cartridges reuse unchanged translation units; affected C26 units and
final ROMs are force-built on both sides of every comparison. Chess is built
through its production build script with the converted library directory.

Three libraries without example consumers have explicit witnesses:
`position_layer.c26` instantiates and calls the positioning component;
`layers/all_five_objects.c26` calls preparation and both player-step routines;
`layers/section.c26` uses the two-section fixture. The positioning witness uses
decimal template arguments because those arguments become raw assembler operands.

Source-contract tests use a shared instruction-preserving legacy-spelling view
where their regular expressions require it. This view is not compiler
preprocessing: normal ROM builds compile the actual converted sources. Tests
that compare source derivations retain the raw source for that comparison.
Isolated assembly statements and line-oriented aliases remain single-line.
