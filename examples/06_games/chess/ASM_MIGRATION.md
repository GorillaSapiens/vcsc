# Off-beam assembly sweep

Each counted braced off-beam block has a stable `file:function:ordinal` ID and
an `ASM-MIGRATION: unvisited` or `ASM-MIGRATION: problematic` comment immediately
before it. IDs are not renumbered after conversions. Successful conversions
remove the assembly block and retain a `C26-MIGRATION` measurement comment.

The initial inventory has 176 marked blocks. The conservative boundary excludes
`chess.c26`, `frame.c26`, `kernel.c26`, `ram_layout.c26`, renderer `main`,
`draw_board`, `prepare_board`, `ir_bank_table`, and UI `ui_flip_blank`. These
contain raster/boundary timing, mixed visible-frame control, or layout data.
Legacy single-line assembly is not included in the 176-block count.

For each trial, keep an isolated candidate and build the assembly baseline and
candidate with the same compiler. Compare assembled routine sizes; for inline
blocks compare all containing emitted routines, not source-line counts. Reject
growth even if another routine shrinks. Reject build, ABI, mapper, stack, flag,
or timing regressions as well. Blocks coupled through assembler labels/live
registers require a coupled candidate rather than an unsafe isolated rewrite.

A rejected block stays assembly with its reason/measurement recorded as
`problematic`; continue with the next `unvisited` block. Do not stop the sweep
at the first growing candidate. Do not add executable assembly as a conversion
workaround. Preserve symbolic layout, independent assertions and search budgets.

Update the exact assembly inventory only for accepted changes, run relevant
oracles for a batch, and use the supervised full suite for batch certification.
The annotation-only baseline is byte-identical to commit `65a9e588`'s ROM.
