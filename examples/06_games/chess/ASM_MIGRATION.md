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

## Batch 001 checkpoint

54 original blocks visited: **6 converted, 48 problematic, 122 unvisited**.
The sweep is not complete. Six accepted blocks remove 64 assembly instructions;
the combined production ROM is byte-identical to the annotation-only baseline.
No compiler changes or new executable assembly are part of this batch.

Accepted stable IDs:

| ID | Trial | Assembled footprint |
| --- | --- | --- |
| `computer.c26:ui_computer:3` | 003 | controller 246 -> 246 bytes |
| `search.c26:ai_new_node:10` | 007 | every emitted containing routine unchanged |
| `search.c26:ai_rules:27` | 036 | every emitted containing routine unchanged |
| `search.c26:ai_rules:28` | 037 | every emitted containing routine unchanged |
| `search.c26:ai_make:25` | 039 | move application 381 -> 381 bytes |
| `search.c26:ai_source_filter:29` | 042 | source filter 54 -> 54 bytes |

Each accepted trial also independently reproduced the complete baseline ROM.
Exact size guards cover the controller, move application, source filter and
inline-containing search begin/step/control routines. The marker-coverage test
accounts for all 176 original IDs, including converted blocks.

Rejected trials remain isolated. Comments immediately before their original
blocks record the trial and result. A linker capacity failure is recorded as
such, **not** as an invented final assembled byte count. Coupled trials convert
all mutually dependent branch/label blocks together:

| Trials | Blocks / result |
| --- | --- |
| 001-002 | physical board fetch capacity failure; search-read tail-call stack regression |
| 004-006 | terminal/entry guards grow; coupled controller dispatch exceeds bank capacity |
| 008-011 | root bounds grow; mobility handoff grows; coupled ownership/cache loops exceed capacity |
| 012-015 | evaluation add/penalty/extension exceed capacity; budget guard grows |
| 016-019 | status entry/setup/finish grow; status-result rewrite exceeds capacity |
| 020-027 | renderer row/index operations grow; pointer/ink/address rewrites exceed capacity |
| 028-030 | piece evaluation and signed stand-pat exceed capacity; quiet-leaf filter grows |
| 031-035 | time initialization, timeout, fallback, coupled iteration/control exceed capacity |
| 038, 040-041, 043 | first-source/castle rewrites exceed capacity; double-pawn and next-source grow |

Agent-local evidence is retained under
`/home/opencode/chess-c26-conversion/`: `asm-sweep-marked-baseline/`,
`sweep-NNN-NAME-source/`, `sweep-NNN-NAME-build/` and corresponding build logs.
The combined playable build is `asm-sweep-batch-001/vcs_chess.3e.bin`.
These paths are evidence locations, not build dependencies.

Two interrupted grouped build commands left trials 039/043 incomplete; their
subsequent individual builds completed normally and supplied the measurements
above. This is not a full-suite validation claim. The first focused test launch
also stopped before running tests because two requested test filenames were
incorrect; its supervisor correctly recorded `incomplete`. Corrected focused
validation uses the separately named `asm-sweep-batch-001-focused-corrected`
log/status files. No full suite has run on this sweep batch yet.
