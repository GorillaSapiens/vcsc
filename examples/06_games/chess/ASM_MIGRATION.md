```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

# Off-beam assembly sweep

<!-- This file is covered under CC0-1.0. See examples/LICENSE.txt. -->

## Current outcome

All **176 counted original off-beam blocks have been tried**:
**176 accepted conversions, 0 pending, zero unvisited**. Hover blocks 8/9
are accepted as conversions 57–58 after follow-up 233's short gate and broader
chess validation completed successfully. Follow-up 234's block 11 is accepted
as conversion 59 after its broader run completed **16/16**, exit **0**.
Follow-up 239 accepts blocks 10/12 as conversions 60–61 after **966/966**
iteration checks and **16/16** broader chess checks, both exit **0**.
Follow-up 240 accepts rules block 13 as conversion 62 after **970/970** iteration
checks and **16/16** broader chess checks, both exit **0**.
Follow-up 241 accepts rules destination block 16 as conversion 63 after
**973/973** iteration checks, exit **0**, with an identical accepted ROM.
Follow-up 242 accepts rules block 17 as conversion 64 after **973/973**
iteration checks with the same ROM. Follow-up 244 accepts block 18 as conversion
65 after **975/975** iteration checks, also with identical bytes. The source
inventory now has **176 C26 markers** (all accepted) and
**no retained assembly markers**,
preserving all 176 original block IDs.
This completes the sweep: every original block ID is now C26, with no retained
assembly marker in production. Historical rejected candidates remain isolated
for reference only. Through block 35,
the conversions removed 289 executable instructions and thirty labels, plus one zero-byte equate.
The historical checkpoints below retain their original per-batch scope.

Block 32 is the **accepted 43rd conversion** (follow-up 210).
Its nested-local Y handoff reproduces the original nine bytes and full ROM;
the focused checks pass **8/8**, and the new short gate passes **927/927**.
After block 32, the accepted tally was **43 converted / 133 pending**.

Block 32 was committed and merged into local `chess` as `51737219`.
Block 33 is the **accepted 44th conversion** (follow-up 211), with an identical
ROM, routine layouts and stack metrics and **927/927** short-gate checks passed.

Follow-ups 212–214 accept blocks **34 and 35** without tool changes, then stop at
block **36**, whose legal typed-pointer copy still overflows bank0. The two
conversions preserve the whole ROM, all routine layouts and stack
metrics. Their combined short gate passes **927/927**, bringing the tally to
**46 converted / 130 pending**.

Blocks 34/35 were committed and merged into local `chess` as `ad828b9f`.
Follow-up 215 stages block **36** as candidate conversion 47, with general
captured-Y/pointer-alias/post-tested-copy lowering. All 111 emitted procedures
match symbolically, all 112 linked routine layouts and nine stack metrics
match, and the focused selection passes **9/9**. RAM relocation from explicit
`ram uint16_t operand;` is permitted; the short gate passes **932/932**. The
shutdown checkpoint was committed/merged as `c9cc600c`, but its broader run did
not produce a completion result and its tmux server is gone.

Follow-up 217 accepts blocks **36 and 37** as conversions 47 and 48. The entire ROM,
112 routine layouts and nine stack metrics match the block-36 candidate exactly;
focused checks pass **12/12**. The new short gate passes **936/936**, and the fresh
external chess selection passes **16/16**, with exit status 0, covering both
conversions. The accepted tally is **48 converted / 128 pending**.

Follow-up 218 stages block **38** as candidate conversion 49 without tool
changes. Its one-sample timer guards link in an **84 -> 90 byte** routine;
the short gate passes **936/936**. Broader selected chess validation is running
externally in tmux `chess-work-guards-218`. Follow-up 219 stops at block **39**, whose
whole-word and legal byte-address increment trials exceed bank5 capacity.
The accepted tally stays **48 converted / 128 pending / zero unvisited**.

The block-38 checkpoint was committed and fast-forward merged into local
`chess` as `7ae20533`, with broader validation still pending. Follow-up 220 now
stages block **39** as candidate conversion 50 using general compact unsigned
word increments and byte-slice conditional-goto lowering. Its entire ROM,
112 routine layouts and nine stack metrics match the block-38 baseline exactly.
The accepted tally remains **48 converted / 128 pending** pending validation.

The follow-up-220 broader chess selection subsequently completed **16/16**,
with `chess.exit` **0**, accepting renderer blocks 38/39 as conversions 49/50.
The accepted tally is now **50 converted / 126 pending**. Follow-up 223 stages
rules block **2** as candidate conversion 52 with general compiler lowering;
rules blocks 1/2 remain pending broader validation because their images differ
from the preceding checkpoint. The final block-2 short gate passes **948/948**.
No additional conversion beyond block 2 is attempted in this pass.

The subsequent user-requested palette change (follow-up 224) unifies ordinary
empty and invalid cursor ink at `$46`, preserving green/blue exceptions. Exactly
two ROM bytes change from `$22` to `$46`; all 112 linked layouts, total RAM and
nine stack metrics match follow-up 223. The short gate passes **948/948** under
`/home/opencode/chess-c26-conversion/cursor-red-224/` (717 compiler, 176 executable,
55 component checks). Because the ROM changed, a new broader selection is running
externally in tmux `chess-cursor-red-224`, launched from the repository `test`
directory using `run-chess.sh`, covering the final combined image. Its results
are retained in `chess.log`, `chess-times.tsv` and `chess.exit`. Earlier broader runs began
before this source/oracle edit and do not certify the final combined image.

At the user's request, all compiler, rules, palette, test and documentation
changes are being committed and merged into local `chess` as a
validation-pending checkpoint. The accepted tally stays **50 converted / 126
pending / zero unvisited** until the final changed-ROM selection completes.
Nothing is pushed.

Before follow-up 223, follow-ups 221–222 continued without tool changes. Special-move entry block
`rules.c26:ui_rules_special:1` is staged as candidate conversion 51, with one
reused private probe and unchanged total RAM/stack. Its ROM differs, so broader
validation is required. Three legal block-2 trials exceed bank6 capacity; block
2 was retained as assembly at that compiler boundary. Those trials made no tool changes.

### Follow-ups 225–228: castle path/rights, then hover ownership boundary

Follow-up 224's final combined rules/compiler/color selection completed
**16/16 passed**, `chess.exit` **0**, accepting rules blocks 1/2 as conversions
51/52. The accepted tally is **52 converted / 124 pending / zero unvisited**.

With no tool changes, follow-ups 225/226 convert special blocks 3/4: validate
the matching rook, advance toward the king, fetch each intervening square and
reject occupied paths. `ui_rules_special` is now entirely C26. Follow-up 227
converts commit block 5: apply the home-rank rights masks to source/destination.
Its two-iteration loop reuses `ui_colors[0]`, which is overwritten immediately
afterward; no call or observer intervenes. The first three-local variant linked
but used an extra RAM byte; it is retained as `three-local-rules.c26`, not used
in production. The final form preserves **126-byte RAM usage**, two free, and
all **nine stack metrics** exactly. No numeric variable address or new assembly
bridge is introduced. Original block IDs remain in the independent inventory.

Production and isolated final candidate match at SHA-256
`0ff67e68dc90ec574866360f6898fc7a84f5d700fede2164a64cac5b8c5bdda1`,
different from the preceding accepted image
`b3c2a290bcb4a23e477d4bb9e88c56648dac567612f62c228a269b175a848cd5`.
All 112 layouts are reported. `ui_rules_step` grows **803 -> 805 bytes** and
`ui_apply_move` **508 -> 533**; pure-C `ui_animate` returns to its equivalent
**79 -> 78** byte guard form. Symbolic comparison matches the other **108/111**
emitted procedures; all other **109/112** linked routine sizes match. Bank6 has **11 bytes free**, bank3 **159**, bank7
**193**. No budget, frame, raster, legality, assertion or timeout is weakened.
The inventory/allowlist selection passes **3/3**; an independent source-level
rights model passes **1,048,576** source/destination/rights cases (not emitted
execution certification). The iteration gate passes **948/948** (717 compiler,
176 executable, 55 component checks). Because the image changed, a fresh broader
selection is running externally in tmux `chess-rules-rights-227`, launched from
the repository `test` directory using `227/run-chess.sh`.
Until then these are provisional conversions **53–55**, not accepted ones.

Stop boundary: `rules.c26:ui_rules_hover:7`. Both scalar packed-nibble extraction
with expanded ownership guards and conditional extraction/combined ownership
guards fail pinned bank6 capacity. Retain the assembly; compact indexed nibble
selection and live-byte guard forwarding remain compiler work, not authorized
in this pass. No later block or compiler/tool file is changed.

Evidence is isolated in `/home/opencode/chess-c26-conversion/` under
`rules-castle-path-225/`, `rules-castle-loop-226/`, `rules-rights-loop-227/` and
`rules-hover-owner-228/`. It includes snapshots, listings, failed variants,
map/ROM comparisons and the model. Short-gate output is `227/iteration.log`;
the external runner is `227/run-chess.sh`, with `chess.log`, `chess-times.tsv`
and `chess.exit` reserved for its results. No fresh full/native or physical-console
certification is claimed. This pass is uncommitted/unmerged; nothing pushed.

### Follow-up 229: private packed-byte guards enable hover ownership

At the user's request the preceding blocks 3–5 checkpoint was committed as
`25c8a6f9` and fast-forward merged into local `chess`; nothing pushed. Its
external broader selection finished **15/16**: only `vcs_chess_ui.pl` failed,
on its stale **508-byte** exact `ui_apply_move` size pin. The C26 rights loop
intentionally changes that routine to **533 bytes**, already recorded in
follow-up 227. The pin is updated to exactly **533**, not replaced with a
ceiling or exemption; all gameplay, pixel, frame, stack, raster and timing
checks remain intact. Failed logs and diagnostics remain under follow-up 227.
Do not accept its three conversions from that incomplete selection alone.

Block `rules.c26:ui_rules_hover:7` is now readable C26. It reads the packed board
byte, selects its nibble, rejects empty pieces and checks ownership, preserving
the old rejected-hover color and return behavior. No later block is converted.

The compiler recognizes a general five-statement private automatic-byte
lifetime: indexed byte-array initializer using `index >> 1`, conditional shift
under `index & 1`, masked goto, conditional XOR under an independent byte gate,
and a final masked goto. Array/index/gate names, masks, shift count (1–7), XOR
constant and goto destinations are not chess-specific. The proof is deliberately
regional rather than a general register allocator:

- Carry from the initial LSR survives TAX and LDA array,X, replacing a repeated
  index/parity evaluation. The conditional shifts operate directly on A.
- TAX preserves the selected byte across the first destructive AND. On the
  fallthrough path TXA restores it; X is then free to load the independent gate.
  Its zero test preserves A through the optional EOR and final masked branch.
- Only the proven-dead private local's stores are omitted. A whole-function
  lexical/assembly observer scan excludes every use outside the five statements,
  including nested escapes, addresses and shadows. Plain declaration modifiers
  exclude explicit static/const locals. No labels, calls, writes to other storage,
  opaque assembly or observer can intervene within the recognized region.
- Inputs are ordinary unsigned binary bytes and a direct one-dimensional byte
  array. Hardware/ref/indirect/runtime-address operands, side effects, signed/BCD
  values and X-bound loops retain generic lowering. Normal read/write permission
  checks remain enforced. The entire shape is proven before emission; no register
  or flag fact escapes, and mixed-assembly peepholes are unchanged.

The final isolated and production ROMs match the preceding checkpoint exactly,
SHA-256 `0ff67e68dc90ec574866360f6898fc7a84f5d700fede2164a64cac5b8c5bdda1`.
All **112 routine layouts**, **nine stack metrics** and **126-byte RAM usage**
match; `ui_rules_hover` remains **117 bytes**, bank6 has **11 bytes free**, and
two RAM bytes remain free. A retained intermediate used Y for the independent
gate and differed by one opcode (`LDX` -> `LDY`). Reusing the now-free X makes
the final image byte-identical without explicit DRA or production assembly.
The existing source with the new compiler is also built separately.

Seven new entry fixtures and one shared oracle cover exact packed-byte/register output, both polarities of
both masked guards, different masks/XORs/shift counts, const errors, and observed,
side-effectful, hardware, ref-array, assembly-escaped and static fallbacks.
Executable coverage checks every **256 packed bytes x two parities x 256 gate
values**, plus all **256 index values** with distinct table data and both gate
truth values, against independent division/remainder word oracles. Two different
guard/transform variants are executed for each case. The packed-byte inputs are
split into four disjoint 64-value ranges so all **131,072** combinations remain
covered within existing per-test timeouts. Each range additionally checks all
indices, for **266,240** total guard-result checks. The final focused selection
passes **10/10**, including assembly/static and multidimensional fallbacks.
An initial fixture used unsupported `readonly` spelling; its
source/log are retained and corrected to normal `ref const`, not a tool change.

Evidence is under
`/home/opencode/chess-c26-conversion/rules-hover-owner-229/`: source snapshots,
all build/debug/failure logs, intermediate/final listings, comparisons and tests.
The first iteration gate passes **720/720** compiler and **176/177** executable
checks; the unsplit exhaustive oracle exceeded its existing timeout under
parallel load despite passing focused checks. Its original source is retained
as `failed-large-oracle.c26`; coverage is partitioned, not reduced, and no timeout
is increased. The rebuilt final compiler includes a conservative one-dimensional
array restriction; `production-verified/` remains byte-identical. The final
iteration gate passes **955/955** in `iteration-final.log` (720 compiler,
180 executable, 55 component checks). No new broader selection is triggered by this
byte-identical final image. The outstanding same-ROM UI check is being completed
externally in tmux `chess-hover-ui-229`, using `run-ui.sh` from the repository
`test` directory; results go to `ui.log`, `ui-times.tsv` and `ui.exit`. Until the
applicable validation passes, tally stays **52 converted / 124 pending / zero
unvisited**, with candidates **53–56**. No fresh full/native or physical-console
certification is claimed. At the user's request, compiler/block-7 work is being
committed and fast-forward merged into local `chess` as a validation-pending
checkpoint. Nothing is pushed.

### Follow-ups 230–232: rejected hover scan loop and bank-tail trial

**Final outcome: blocks 8/9 are restored to their original assembly.** The trial
short gate passes **954/955**, but `vcs_chess_ram_symbols.pl` correctly rejects
the **128-byte** trial against the preserved **126-byte RIOT budget**. Linker
capacity alone was insufficient; this test is an additional budget guarantee.
It is not a stale footprint pin and is **not changed or relaxed**. The original
117-byte UI size pin is restored as well. The trial details below are rejection
evidence, not descriptions of current production. No new conversion is accepted.
The current compiler boundary is therefore **block 8**, requiring compact
single-sample timer lowering/dead-local allocation without activating extra RAM.

The user-requested compiler/block-7 checkpoint was committed as **`b0f5a86e`**
and fast-forward merged into local `chess`; nothing pushed. Its short gate
passed **955/955**. The outstanding follow-up-229 UI run has not supplied a
completion result and is not treated as acceptance evidence for this new image.

Without tool changes, blocks `rules.c26:ui_rules_hover:8` and `:9` were tried
as C26. The trial complete hover routine is C26. A private timer sample is tested
against the original **28..127** interval; the cursor/selection handoff, result
classification, scan increment/wrap and completion paths retain the original
semantics. No second hardware-timer read, threshold change, explicit DRA or
production assembly workaround is introduced.

The isolated candidate and trial production ROMs match at SHA-256
`0753a91a7fbdc25dd7cb166540de70cb764c288862f9073140b23d22923c201d`,
different from preceding checkpoint
`0ff67e68dc90ec574866360f6898fc7a84f5d700fede2164a64cac5b8c5bdda1`.
`ui_rules_hover` changes **117 -> 120 bytes** (the block-8-only intermediate
is 123); the other **111 routine sizes** match. Bank6 has **8 bytes free**.
Other emitted differences are scratch-symbol renumbering, retained explicitly
in `other-symbolic-differences.txt`; **110/111** emitted procedures match after
bijective scratch renumbering, with only hover differing. All 112 layouts are reported.

**RAM headroom is now zero:** activating the timer local also activates the
existing hover-local allocation, taking objects **104 -> 106 bytes**, total
RAM **126 -> 128**. The **22-byte hardware-stack reservation**, call depth **4**,
weighted depth **8**, bank extra slots, hidden extra allowance and hardware
stack endpoints remain unchanged. Of nine reported stack symbols, only the
software-stack start advances by two bytes with the RAM allocation; all eight
others match. Linker capacity/stack assertions pass, but the independent RIOT
budget check fails and the candidate is rejected. This is
not a claim of unchanged RAM or spare stack capacity. No further local RAM can
be added without recovery elsewhere. One-sample signed-guard and unsigned
interval-expression variants were tried to avoid the local; both overflow
bank6 and are retained, not substituted with repeated timer reads.

The trial temporarily used an **exact 120-byte** hover footprint pin; production
now retains the original **117-byte** pin. No deadline, timeout, raster/pixel,
RAM-budget or stack check is relaxed. Focused migration/inventory checks pass
**3/3**. A selected emitted-code
interpreter executes **65,792 entry/tail cases**, covering all timer values and
all scan/result byte combinations, wrap, cursor restoration, validator arguments
and exactly one timer sample per attempt. The validator call is stubbed, so this
does not replace independent game/native/frame validation. The iteration gate
rejects the RAM growth (720 compiler, 180 executable and 54/55 component checks
passed). The prepared broader runner was **not launched** for the failed trial.
Production restoration returns to the preceding ROM and its pending validation.
`restored/` rebuild matches the preceding checkpoint byte-for-byte, with all
112 routine layouts, nine stack metrics and 126-byte RAM use restored exactly.
The restored short-gate rerun passes **955/955** in `iteration-restored.log`
(720 compiler, 180 executable, 55 component checks); no fresh broader selection
is triggered by the restored identical image.

A later already-prepared trial of `rules.c26:ui_rules_fetch:10` also links,
but replaces the bank-tail JMP with JSR/RTS and changes call depth **4 -> 5**.
The opaque mapping/return/stack handoff is not rewritten without a proven tail
lowering. Original production assembly is retained with the new rejection reason;
no subsequent block or compiler/tool source is changed in this pass. Its
rejection remains recorded, but block 8 is the earlier current stop boundary.

Evidence under `/home/opencode/chess-c26-conversion/` is retained in
`rules-hover-entry-230/`, `rules-hover-tail-231/` and `rules-fetch-entry-232/`.
The final directory contains the rejected tail-call trial/map/listing; follow-up
231 contains comparisons, timer variants, emitted model, short gate and prepared
`run-chess.sh` (`chess.log`, `chess-times.tsv`, `chess.exit` for results).
Accepted tally remains **52 converted / 124 pending / zero unvisited**, including
four provisional candidates **53–56**. Blocks 8/9 are withdrawn, not counted.
Only rejection documentation/comments remain uncommitted/unmerged. No fresh
full-suite/native or physical-console certification is claimed; nothing pushed.

### Completion of outstanding validation

The follow-up-229 UI selection has now completed **1/1 passed**, `ui.exit` **0**.
Together with follow-up 227's **15 other passing chess selections**, it completes
the outstanding broader requirement for ROM
`0ff67e68dc90ec574866360f6898fc7a84f5d700fede2164a64cac5b8c5bdda1`.
The current restored production image matches that ROM byte-for-byte, with
**955/955** short checks passed. Accept candidates 53–56: tally **56 converted /
120 pending / zero unvisited**, no provisional conversions. Blocks 8/9 remain
rejected assembly, and block 8 remains the next compiler boundary. The earlier
221/223 external runs also report exit zero; no test processes or tmux sessions
remain active at this inspection. This is selected validation, not a fresh
full-suite or physical-console certification. Records are uncommitted; nothing
pushed and no new compiler work authorized by this status check.

### Follow-up 233: private sampled-byte guards, hover blocks 8/9

At the user's request the acceptance/rejection records were committed as
**`3fc591f8`** and fast-forward merged into local `chess`; nothing pushed.
Compiler work is authorized for blocks 8/9, not for block 10's bank-tail bridge.

A general AST lowering now forwards a private unsigned byte through adjacent
conditional-goto comparisons without allocating its unobservable local. Its
initializer is a single bare direct byte read, including an absolute hardware
binding. Hardware is read **exactly once**, not re-evaluated per guard. The
source's normal semantic-use metadata is retained, while the eliminated local
does not activate its RAM slot. A whole-function lexical/assembly observer scan
must prove no other use, address escape, shadow or observer exists. Explicit
static/const locals, signed/BCD values, indexed/indirect/ref/runtime-address sources, calls,
labels, writes and X-bound loops do not qualify. RHS comparisons use only byte
constants or ordinary direct-byte operands; RHS self-references and increments
fall back rather than reading an eliminated slot or losing effects. All shape
proofs complete before emission, and no fact leaves the adjacent region.

The shared stored-byte comparison emitter retains its previous behavior for
ordinary stored values. For a proven-private byte it tracks whether N/Z still
describe that byte: initial LDA (or CMP zero) permits BMI/BPL for unsigned
`>= 128`/`< 128`, and BEQ/BNE for zero tests. A nonzero or memory CMP invalidates
that fact, requiring a fresh CMP for subsequent guards. A is preserved by all
comparisons. Write-only absolute initializers receive the established diagnostic
before emission; pointer/read and local/const checks are not bypassed. No mixed-
assembly peephole or branch policy is changed.

The complete hover routine is now C26. Its timer and scan tail preserve the
original 28..127 eligibility, one sample, selected/cursor handoff, result handling,
increment/wrap and completion paths. Unlike the rejected follow-up 231 trial,
**RAM stays 126 bytes**, objects 104, **two bytes free**, and all **nine stack
metrics** match exactly, including the **22-byte hardware-stack reservation**.
The existing `vcs_chess_ram_symbols.pl` assertion is untouched and passes.

`ui_rules_hover` shrinks **117 -> 114 bytes**, bank6 has **14 bytes free**. The
same general lowering also applies to existing C26 `ui_flip_work`, shrinking
**90 -> 84 bytes** and leaving bank5 **41 bytes free**, with no executable
renderer source change. All other **110 linked routine sizes** match; all
**112 layouts** are reported. Of 111 emitted procedures, 109 match after
bijective scratch renumbering; only hover and viewpoint work differ. The new
compiler is also built against unchanged baseline sources, isolating its
viewpoint-work effect from the hover source conversions. The UI size pin is
tightened to exactly **114 bytes**, not loosened to a ceiling.

Production and isolated candidate ROMs match at SHA-256
`a84213f92eaf7c0ddd185652f67f1574ab94bcfc95c16af6d10796e8e2824a2e`,
different from the preceding accepted checkpoint
`0ff67e68dc90ec574866360f6898fc7a84f5d700fede2164a64cac5b8c5bdda1`.
Broader chess validation was therefore required, including the compiler's
viewpoint-work improvement, before accepting conversions **57/58**.

Eight new entry fixtures plus a shared oracle cover exact one-read output,
both N-test polarities, zero tests, flag invalidation by nonzero/memory CMP,
all **65,536 sample/bound pairs**, all 256 timer values and sign boundaries,
ordinary-memory and absolute-hardware initializers, and observer, self-reference,
intervening write, raw assembly, static, increment and const/write-only cases.
Four disjoint bound ranges preserve exhaustive coverage within unchanged test
timeouts. Focused checks pass **8/8** compiler/execution and **4/4** production
inventory/RAM checks. A selected emitted-code model passes **65,792** hover
entry/tail cases with a stubbed validator, including exactly one timer sample.
It is not full native/raster certification. The iteration gate passed **963/963**:
**724 compiler, 184 executable, 55 component** checks. Broader chess validation
completed **16/16**, with `chess.exit` **0**, including UI/native, navigation,
computer, timed-search and exact RAM checks. Blocks 8/9 are accepted.

Initial test logs retain two exact-output spacing/static-initialization fixture
mistakes, an absolute test write overlapping the default simulator ROM region,
and the write-only load diagnostic gap caught by the new checks. Fixtures use
an explicitly excluded synthetic hardware window instead of bypassing memory
guards; the optimizer explicitly rejects forbidden absolute reads with the
normal diagnostic. No timeout, memory-region protection or production budget
was weakened to obtain passing focused tests.

Evidence is isolated under
`/home/opencode/chess-c26-conversion/rules-hover-timer-233/`: baseline/candidate
sources, unchanged-source/new-compiler and production builds, all failures and
listings, `comparison.json`, symbolic reports, executable fixtures, emitted
model and `iteration.log`. `run-chess.sh` runs externally in tmux after the short
gate passed, writing `chess.log`, `chess-times.tsv`, `chess.exit`.
No block beyond 9 or bank-tail workaround was attempted in this follow-up.
Accepted tally is **58 converted / 118 pending / zero unvisited**. This validated
compiler/conversion checkpoint is being committed and merged into local `chess`
at the user's request; nothing pushed. No fresh full-suite or physical-console
certification is claimed.

### Follow-ups 234–235: castle overlay and ordinary-overlay tail boundary

The validated follow-up-233 checkpoint was committed as **`72a881f7`** and
fast-forward merged into local `chess` at the user's request; nothing pushed.
Its accepted tally is **58 converted / 118 pending / zero unvisited**.

Block 10 remains at the isolated follow-up-232 compiler boundary: its opaque
bank-tail JMP must not become an ordinary call without mapping/return/stack
proofs. No compiler change or production bridge workaround is made in this pass.
The next independent block, `rules.c26:ui_rules_fetch:11`, is now provisionally
C26 with ordinary nested equality guards, a scalar byte copy and return. Its
previously rejected **223 -> 229 byte** footprint now fits within the bank6
headroom recovered by earlier conversions, leaving **eight bytes free**.
No exact size assertion is loosened and no source/address/register workaround
is introduced to obtain that fit.

The isolated block-11 candidate and production ROM match at SHA-256
`e27172b3ae7b7867f26bcf3b75447326b7b4c13a1caca022e036e033d07f3586`.
They differ from the preceding accepted checkpoint
`a84213f92eaf7c0ddd185652f67f1574ab94bcfc95c16af6d10796e8e2824a2e`,
so broader chess validation is required before accepting candidate **59**.
All **112 layouts** are reported; only fetch changes size, all **nine stack
metrics** match, and RAM remains **126 bytes** (104 objects, 22 hardware-stack,
two bytes free). Of **111 emitted procedures**, only `ui_rules_fetch` differs
symbolically. The conservative comparison enforces unchanged stack/RAM rather
than merely reporting them.

A selected interpreter checks the actual old and new emitted castle-overlay
regions against an independent mode/equality/copy/return oracle. Its **327,680
cases** cover every mode/square combination with matching and nonmatching
destinations, all 65,536 square/target pairs in mode 3, and every piece byte at
every square on both store/return and fallthrough paths. The selected model
passes, as do **4/4** focused production inventory/RAM checks. It does not model
the rest of fetch or certify native frames. `make iteration TEST_JOBS=4` passed
**963/963** (724 compiler, 184 executable, 55 component checks). Changed-ROM
broader chess validation is running externally in tmux
`chess-castle-overlay-234`; candidate 59 remains provisional until completion.

Follow-up 235 separately tries the adjacent `ui_rules_fetch:12` ordinary virtual
overlay with block 11 present. It links at **237 bytes**, exactly filling bank6,
but the final C26 physical-reader call emits **JSR/RTS instead of bank-tail JMP**.
Call depth changes **4 -> 5** and hardware-stack accounting **22 -> 21 bytes**;
the smaller reported reservation is not proof of the opaque tail contract.
The unchanged conservative comparator rejects the stack-metric difference.
The candidate is rejected, production block 12 retains original instructions,
and its comment records this newly isolated boundary. No broader run is launched
for the rejected image. No block beyond 12 is attempted in this pass.

Evidence is preserved under
`/home/opencode/chess-c26-conversion/rules-castle-overlay-234/` and
`/home/opencode/chess-c26-conversion/rules-ordinary-overlay-235/`, including both
candidate source trees, emitted code, maps, comparison/rejection reports, the
selected model and test logs. Accepted tally remains **58 / 118**, with one
provisional candidate (59); source markers are **59 C26 / 117 retained assembly**.
The new trial/conversion records are uncommitted/unmerged. Nothing pushed; no
fresh full-suite or physical-console certification is claimed.

### Follow-ups 236–237: argument-bearing void tails and remaining bank proof

At the user's request the block-11 checkpoint and block-12 rejection records
were committed as **`6ac1ba4f`** and fast-forward merged into local `chess`.
Block 11 remains provisional until follow-up 234's broader run completes;
committing it does not imply acceptance. Nothing was pushed.

The compiler already recognized explicit zero-argument, assembly-free,
same-region void tails. Follow-up 236 extends this general AST lowering to
argument-bearing tails and final fallthrough calls at the function body's end.
It reuses the **ordinary direct-call argument path**, not a second parameter
implementation: conversions, left-to-right evaluation, selective staging across
nested calls, ref validation, specialized-argument handling and scratch leases
all remain the same. Only the final transfer instruction becomes JMP. Ordinary
semantic call metadata and call/activation lifetime edges remain intact so the
linker cannot overlap live caller/callee storage. Mismatched argument counts
fall back to the existing diagnostics. Memory-return callers/callees, inline
expansions, assembly-containing callers/callees, main and unresolved/mismatched
bank regions retain the prior conservative behavior. A final nested statement
without an explicit return is not guessed to be a function exit.

Assembly independence is also checked transitively through direct callees:
an ordinary C26 wrapper around stack-sensitive assembly cannot hide that
dependency. Unknown bodies/indirect calls conservatively fall back, as do
recursive or excessively deep/large proof walks (bounded independently of
target execution). A dedicated executable fixture verifies that a two-wrapper
chain still presents the original six-byte return stack to a TSX observer.

New codegen/execution fixtures check explicit and implicit tails, byte/word and
ref arguments, nested side-effecting argument evaluation, caller-local refs,
non-tail calls, and the caller's separate memory return object. The executable
oracle covers all 256 input bytes. Existing bank, assembly-stack-barrier and
branch-range fixtures remain part of the focused selection. The banked fixture
now expects JMP for its eligible same-bank argument-bearing tail; switched and
resident-bank calls still require the existing bankcall bundle. No mixed-
assembly cycle-changing peephole restriction or mapper policy is relaxed.

The unchanged production sources built with the new compiler are **byte-for-byte
identical** to follow-up 234, SHA-256
`e27172b3ae7b7867f26bcf3b75447326b7b4c13a1caca022e036e033d07f3586`.
All **112 layouts**, **nine stack metrics**, and **126-byte RAM usage** match.
No duplicate broader chess run is needed for this compiler-only checkpoint;
it inherits follow-up 234's still-outstanding broader validation requirement.
The focused final selection passes **6/6**, including the transitive assembly
stack observer. The initial iteration gate passed **965/965** (725 compiler,
185 executable, 55 component). The final gate rerun after the additional
transitive proof/test change passed **966/966** (725 compiler, 186 executable,
55 component). This validates the safe compiler subset, not the rejected
blocks-10/12 conversion or the outstanding broader block-11 run.

Follow-up 237 retries **both blocks 10 and 12 together** in isolated sources,
making fetch assembly-free. They link at **230 bytes**, with **seven bytes free**
in bank6, but the physical-reader calls still require the ordinary bankcall path:
fetch is in **bank6**, the physical reader in **fixed bank7**, and that reader
contains assembly and further tail transfers. Thus these are **not same-bank
tails**. Extending same-bank argument support alone cannot prove eligibility.
The unchanged comparator rejects call-depth **4 -> 5** and altered stack
accounting (hardware reservation **22 -> 21 bytes**). The candidate is rejected;
production blocks 10/12 remain untouched assembly, not accepted conversions.
No broader run is launched for that rejected image.

Completing those two blocks still requires a separate resident-bank/assembly
tail-transfer proof: topology-visible fixed residency, unchanged mapper state
on all return paths, stack/return-address independence through the assembly
tail chain, and accurate logical call/lifetime and physical-stack accounting.
Neither a blanket `void` check nor deleting the current assembly/region guards
establishes those properties. No production assembly bridge, numerical-address
workaround, budget relaxation or claim of completion is substituted for them.

Evidence is isolated under
`/home/opencode/chess-c26-conversion/void-tail-arguments-236/` and
`/home/opencode/chess-c26-conversion/rules-bank-tail-237/`, including builds,
comparison/rejection logs, emitted code and candidate sources. Accepted tally
remains **58 / 118 / zero unvisited**, with block 11 provisional (candidate 59).
New compiler/test/documentation work remains uncommitted/unmerged; nothing
pushed. Blocks 10 and 12 are **not completed** by this safe subset of the request.

### Follow-up 238: fixed-bank void-tail candidates

At the user's request, eligible cross-region void tails may now be lowered to
fixed-bank JMPs. The compiler retains all prior return-object, inline, main,
assembly and transitive stack-observer barriers and uses the ordinary parameter
setup path. It emits a normal JSR/banktarget/RTS fallback, plus a zero-byte,
layout-relative `__voidtail$V1$` marker identifying the AST-proven tail site.
This is **not** a mixed-assembly JSR/RTS peephole. No raw assembly block is
rewritten or made eligible by the region change alone.

The linker applies its existing resident visibility and return-mapping proof.
That proof currently covers the canonical fixed final windows of **3F, 3E and
3EX**; other unproved mapper/topology cases retain their bridge. A fixed entry
alone is not enough: a body that leaves the caller's lower ROM window replaced
must retain the bridge. Only after those proofs pass may an AST-marked tail
become JMP and lose its three-byte payload and immediate RTS. The control
relocation changes to JMP along with the opcode, preserving accurate physical
stack analysis; ordinary logical call and activation metadata remain intact.
The existing protection for addressable payload/return bytes, replica layouts,
branches, read-hazard constraints, exports and affine relocations is retained
and extended to the four-byte cut. A protected tail cut may still use ordinary
resident-call relaxation without changing call/return semantics.

The compiler reuses the function epilogue RTS for fallthrough/end-of-function
tails, so an unproved candidate does **not** grow the ordinary fallback. Marker
aliases name local labels without resetting the assembler's branch-label scope;
their values remain layout-relative and are rebased when earlier cuts shrink
the same function. Markers are reserved metadata, not addressable code exports.

The focused selection passes **6/6**, including the existing resident-call
relocation/addressability regression and transitive TSX barrier. The new native
simulator fixture covers **all three supported resident-proof mappers** with
explicit, implicit, argument-bearing and conditional tails, including two tail
sites in one function to check marker rebasing after the first cut. It checks linked JMP
opcodes/targets and execution after returning to bank0. Selectable targets,
fixed bodies calling selectable code, direct mapper writes, assembly callees
and non-tail calls retain JSR. Branch outcomes, argument values and mapper
restoration are checked through actual execution. An additional **6/6** focused
mapper/source hygiene and chess inventory/RAM checks pass. No timeout or budget changes.
The new `make iteration TEST_JOBS=4` gate passed **966/966**:
**725 compiler, 186 executable, 55 component** checks. The new fixed-bank
native fixture additionally passes in the focused selection above.

The final chess image is **byte-identical** to follow-up 234, SHA-256
`e27172b3ae7b7867f26bcf3b75447326b7b4c13a1caca022e036e033d07f3586`;
all **112 layouts**, **nine stack metrics** and exact **126-byte RAM** usage
match. No duplicate broader run is launched for that identical image.
Follow-up 234's outstanding broader run has now completed **16/16**, exit **0**,
accepting block 11 as conversion **59**. Current tally is **59 accepted /
117 pending / zero unvisited**, with no provisional conversions. Blocks 10/12
still retain their separate assembly/transitive-mapper proof boundary; fixed
visibility alone does not remove that remaining barrier.

Evidence is isolated under
`/home/opencode/chess-c26-conversion/fixed-void-tails-238/`, including retained
initial failures. The first marker spelling exposed an end-export protection
case; a later conditional fixture caught an assembler local-label scope reset.
Layout-relative local-label aliases fix both without weakening addressability
or branch checks. The intermediate fallthrough fallback's redundant RTS was
removed; its changed chess ROM is not the final image and receives no broader
certification. New work remains uncommitted/unmerged; nothing pushed. No fresh
full-suite or physical-console certification is claimed.

### Follow-up 239: C26 fetch blocks 10/12 and checked fixed-reader chains

Both requested blocks are accepted C26 in `ui_rules_fetch`, using one shared final
physical-reader call. The root-tail candidate carries a distinct checked marker;
the linker, rather than a removed assembly barrier, proves the fixed reader's
branch/JMP chain. All returns must preserve or restore the source bank through
tracked registers and symbolic spills. Raw stack observers, nested calls,
unknown writes, indirect control transfers and unbounded paths retain calls.
Logical activation/lifetime edges remain present; physical stack accounting
charges zero extra frames only when every emitted site on that edge is a
marked tail JMP. Mixed ordinary/tail edges remain conservatively charged.

The initial converted build links at **221 bytes**, down from **229**; exact
**126-byte RAM**, **104 object bytes**, **22 hardware-stack bytes** and all nine
stack metrics match the accepted baseline. `ui_animate` changes **78 -> 79** and
`ai_random_choice` **68 -> 69** because new metadata boundaries retain explicit
return guards; exact fixture sizes track those changes. `ui_apply_move` remains
**533 bytes**, hover **114**. The changed ROM requires fresh broader validation.

Evidence and all intermediate failures are retained under
`/home/opencode/chess-c26-conversion/rules-fixed-tail-chain-239/`. The first
focused run passed **13/14** but timed out in the unchanged 180-second RAM-symbol
check. No timeout or RAM assertion was weakened; unnecessary relocation scans
in tail-edge accounting were removed and the proof traversal was bounded more
tightly. The focused rerun passes **14/14**, including the unchanged RAM-symbol
check. The independent emitted-fetch oracle passes **1,376,256 cases** in both
baseline and candidate builds (`fetch-model.log`), covering all mode/special
byte pairs and exhaustive valid-square overlay combinations; this is not a
substitute for physical-reader or raster validation.
`make iteration TEST_JOBS=4` completed **966/966**, exit **0** (725 compiler,
186 executable, 55 component checks). The fresh changed-ROM chess selection
completed **16/16**, exit **0**, including `vcs_chess_ui.pl`; `chess.log` and
`chess.exit` retain the completion evidence. The final captured ROM is
`dec516c4847c22d10b81c088b1ad1a528f13e47a1226fcaad56589a75b9d3599`.
Blocks 10/12 are accepted as conversions **60–61**, bringing the tally to
**61 accepted / 115 pending / zero unvisited**, with no provisional conversions.
No block-13 work or push. This validated checkpoint is prepared for the
user-requested commit and local merge into `chess`.

### Follow-up 240: accepted C26 shape geometry

Rules block **13** now links as C26 at **346 bytes**, versus **335** in the
accepted assembly baseline. Bank6 uses **1915 bytes**, leaving **5** free;
no bank capacity, RAM or stack assertion is relaxed. Private constant-masked
byte guard chains retain one sampled value in A, including constant-index
array elements. A bounded stored-byte absolute-value pattern tests the retained
sign and emits unsigned negation without another load. Arbitrary branch bodies,
observed locals, runtime indexing and else arms retain conservative lowering.
The ordinary `ui_animate` sampled guard also shrinks **79 -> 78 bytes**.

The isolated trial and its failed footprint experiments remain under
`/home/opencode/chess-c26-conversion/rules-shape-240/`. The selected isolated
and production ROMs match exactly at SHA-256
`f099ac8cafcc49bc9ae010172ef3f400fa47593debb522a7db5cfb3bc0c03297`.
The independent emitted-code oracle passes **360,448 cases** in both baseline
and candidate builds, checking A and documented scratch outputs. Focused compiler
checks pass **9/9**, including all 256 byte values and conservative fallbacks.
RAM remains **126 bytes** (104 objects, 22 hardware stack), with call depth four.
`make iteration TEST_JOBS=4` passes **970/970** (728 compiler, 187 executable,
55 component checks), exit **0**. The changed-ROM broader chess selection passes
**16/16**, exit **0**, including production gameplay, raster/TIA and UI checks.
The completion logs and exit records are retained in the evidence directory.
All nine stack metrics match the preceding accepted checkpoint. Block 13 is
accepted as conversion **62**, bringing the tally to **62 accepted / 114 pending /
zero unvisited**, with no provisional conversions. No commit, merge or push has
been performed for this follow-up.

### Follow-up 241: accepted destination validation

Rules block **16** is C26 with a private sampled piece-class guard, followed by
the original side-bit rejection and origin/destination scratch setup. An
adjacent ordinary-byte copy may now feed a private guard initializer directly
from A after all matching/observer checks succeed. Hardware reads/writes,
runtime addresses, different source bytes and observed locals retain ordinary
lowering. The shared retained assembly reject target gains only a zero-byte
`@user_reject` alias; no executable assembly is added and no mixed-assembly
peephole barrier is removed.

The isolated evidence is under
`/home/opencode/chess-c26-conversion/rules-destination-241/`. Initial unforwarded
attempts overflowed bank6. The selected candidate and production build match
the preceding accepted ROM byte-for-byte at SHA-256
`f099ac8cafcc49bc9ae010172ef3f400fa47593debb522a7db5cfb3bc0c03297`.
Layouts, RAM and all nine stack metrics are unchanged; `ui_rules_step` remains
**805 bytes**, bank6 has **5 free bytes**, and RIOT uses **126 bytes**.
The focused selection passes **10/10**, including **4,096** destination/owner
combinations and all **256** unmasked byte values. The unchanged
`make iteration TEST_JOBS=4` gate passes **973/973** (730 compiler, 188 executable,
55 component checks), exit **0**; completion evidence is in `iteration.log` and
`iteration.exit`. No broader chess rerun is required for these identical bytes;
this conversion inherits follow-up 240's successful **16/16** broader validation.
Block 16 is accepted as conversion **63**, bringing the tally to **63 accepted /
113 pending / zero unvisited**, with no provisional conversions. This validated
checkpoint is prepared for the user-requested commit and local merge into
`chess`; no push is authorized.

### Follow-up 242: special-move dispatch before ordinary geometry

Rules block **17** rejects the `255` sentinel before clearing the ray step.
Other nonzero special codes skip ordinary geometry; zero restores the moving
piece and falls through to `ui_rules_shape()`. Block 18's existing ready label
was renamed for the C26 branch. No compiler or linker change was needed.

The fresh assembly baseline, isolated candidate and production ROM match the
accepted block-16 ROM byte-for-byte. All 112 linked routine layouts and nine
stack metrics match. Focused checks passed **4/4**. One simulator test
(`e2e_king_ink_flag_index_verify.c26`) timed out on the first iteration run;
it passed alone and the full unchanged rerun passed **973/973**, exit **0**.
Broader chess validation is inherited (**16/16**) for the identical ROM.
Evidence: `/home/opencode/chess-c26-conversion/rules-special-dispatch-242/`.

### Follow-up 244: geometry result and move-ray entry

Rules block **18** uses the existing A-result ABI. A private `fits := $A`
followed by its sole zero guard emits `CMP #0; BEQ`, so the result does not
depend on flags left by the callee. On the move-ray path, `CMP ui_cursor`
preserves the ordinary square byte in A for the fallthrough store. The taken
branch skips that store. Captured-A lowering alone still exceeded bank6's
placement capacity; the two changes together reproduce block 17's ROM exactly.

The baseline, isolated conversion and production build match all **112 routine
layouts** and **nine stack metrics**. `ui_rules_step` remains **805 bytes**,
bank6 has **5 bytes free** and RIOT remains **126 bytes**. Focused checks passed
**7/7**, including guard execution with stale incoming flags, all 256 A values,
and observed-local and hardware-read fallbacks. `make iteration TEST_JOBS=4`
passed **975/975** (731 compiler, 189 executable, 55 component), exit **0**.
The byte-identical ROM inherits the earlier **16/16** broader result. Evidence:
`/home/opencode/chess-c26-conversion/rules-ray-entry-244/`.

### Follow-ups 245–246: ray advance, king scan and the next tool boundary

Block 19 advances an unobstructed move ray or initializes the virtual-board
mode and king scan. Unsigned `square >= 64` covers both the forward overflow
and backward underflow of the scan index. The isolated build links at **802
bytes** for `ui_rules_step` (was 805), with **8 bytes free** in bank6. The
production ROM differs from block 18. Focused checks passed **3/3**, iteration
passed **975/975**, and `make chess_test` passed **18/18**, exit **0**. Block 19
is accepted as conversion **66**. Evidence:
`/home/opencode/chess-c26-conversion/rules-king-entry-245/`.

Block 20 remained assembly at follow-up 246. Three isolated source-only variants failed final bank6
placement. Splitting the file-offset calculation recovers indexed ROM reads,
but the compiler spills and reloads the file and target-square bytes around
their unsigned bounds checks. Assembly keeps the index in X across both table
reads and the checked target in A for the two fallthrough stores. No tool or
bank limit was changed. See
`/home/opencode/chess-c26-conversion/rules-attack-entry-246/`.

### Follow-up 247: king identification and guarded attack-ray sums

Block 20 is accepted as conversion **67**. The compiler holds the private
direction index in X across adjacent table sums and compares each wrapped byte
in A. A failed file or square bounds check skips the target stores. On success,
both destinations receive the same square directly from A. A computed private
piece-code guard also compares in A. Fallbacks preserve other observers and
hardware reads; no assembler or linker relaxation changed.

The isolated and production builds match block 19's entire ROM byte-for-byte,
all 112 routine layouts and all nine stack metrics. `ui_rules_step` remains 802
bytes; bank6 has 8 free bytes and RIOT uses 126. Focused checks passed **8/8**,
including 1,024 simulator cases with both bounds, wrapping sums and overwriting
the original index source. `make iteration TEST_JOBS=4` passed **978/978**
(733 compiler, 190 executable, 55 component), exit 0. The identical ROM
inherits block 19's **18/18** broader run. Isolated source, build comparisons,
intermediate results and logs: `/home/opencode/chess-c26-conversion/rules-attack-index-247/`.

### Follow-ups 248–251: rules ownership and single-sample dispatch

Block 15 (249, conversion **68**) selects the owner from the view for setup or
search, and from the turn otherwise. It rejects empty or wrong-colour origins
before fetching the destination. `ui_rules_step` shrank from 802 to 799 bytes.
The emitted `ui_animate` early exit now returns directly rather than branching to
its shared return (78 to 79 bytes); its exact footprint assertion tracks that change.
ROM SHA-256: `e3cc387781b19559a2f22f74919e77d678d2d0072a14fa96849948689c92660a`.

Block 14 (250, conversion **69**) reads `INTIM` once per work unit. Testing the
sample ranges before reading the mode keeps the sample in A. A wrapped sample
stops work, and the three minimum budgets remain 24, 32 and 34 ticks.
`ui_rules_step` is 805 bytes with five bytes free in bank6. ROM SHA-256:
`d06c6311af4c4fe719553221da01f7f8db36f9f0628df01b5317b803325df40a`.

Each changed ROM passed **4/4** focused checks, **978/978** iteration checks
and **18/18** `make chess_test`, exit 0. Both keep the 126-byte RIOT budget
and all nine stack metrics. Source snapshots, generated code, comparisons and
logs are under `/home/opencode/chess-c26-conversion/{rules-owner-249,rules-budget-250}/`.

Block 21 remained assembly through follow-up 251. Follow-up 248 tried direct piece tests, direction
classes and attack masks; none linked. Follow-up 251 retried against block 14:
sampling `ui_attack_kind` first produced a direct indexed ROM read, but the
compiler stored both the expected kind and the masked piece in RAM and reloaded
them to compare. Bank6 still failed placement. Start the next compiler trial
with the indexed comparison and the following piece-kind dispatch. Evidence:
`/home/opencode/chess-c26-conversion/{rules-attack-result-248,rules-attack-result-251}/`.

### Follow-up 252: attack results and king-scan completion

Block 21 is conversion **70** and removes the last assembly from `rules.c26`.
The compiler keeps a private table index in X and a private byte in A across
adjacent conditional gotos. It emits `CMP table,X`, then a fresh `CPX` or `CMP`
for each immediate guard. Other observers, effectful expressions and control-flow
joins fall back. The guarded-sum lowering also handles a single neighbor lookup.

On a pawn diagonal the direction's rank sign and the pawn's colour determine
whether it attacks back toward the king. Both pawns and kings must also be on
the first square. A board-coordinate oracle matched the previous and converted
post-fetch code on **57,344 cases**, including friendly blockers and knight probes.
The castle transit-square rescan and the missing-king fixture exception remain.

`ui_rules_step` shrank **805 → 794 bytes**. Bank6 has **16 bytes free**;
RIOT remains **104 object + 22 stack = 126 bytes**. All nine stack metrics
match block 14. The updated compiler reproduces the block-14 baseline ROM;
the isolated conversion and production both build to SHA-256
`20431cc163096ab42138750c9b3bf93aa40322405421fd451f2368ce7cf7a7fc`.
Focused checks passed **7/7**, iteration **980/980** and the changed-ROM chess
suite **18/18**, all exit 0. Evidence and oracle:
`/home/opencode/chess-c26-conversion/rules-attack-dispatch-252/`.

### Follow-ups 253–258: fixed readers and evaluator work limits

Block 21 was merged into local `chess` as `b95a827e`. The source-only fixed-reader
retrials remain unaccepted. `ui_rules_search_read` (253) linked with a JSR/RTS
instead of the tail JMP; the stack metrics no longer matched. The packed-byte
local and search call in `ui_rules_physical` (254) exceeded bank7 placement.

Evaluator block 2 (255) is conversion **71**. Each work unit reads `INTIM` once:
values 28–127 admit work; lower or wrapped values return. Keeping that return
near the guard reduces `ai_evaluate` from 250 to 248 bytes. ROM SHA-256:
`0f1da7f1b9452de194fff7acf6094019123bd6ffd8a710621dccb704ab4a2b62`.

Evaluator block 5 (257) is conversion **72**. Phase 11 requires both `ai_ply < 6`
and `ai_ply < horizon`, where `horizon` is the low byte of `ai_depth + 2`, as in
the original ADC. Naming the byte avoids the expression scratch that prevented
the inline cast from linking. `ai_evaluate` is 250 bytes; bank5 has 41 bytes free.
ROM SHA-256: `29c2a64207dbb20e4ae4bd817b3f4321dec5511620eada0de19de1fd2536f587`.

Block 2 passed **4/4** focused checks and block 5 **3/3**. Each changed ROM
separately passed **980/980** iteration checks and **18/18** broader chess checks,
exit 0. RIOT remains 104 object bytes plus 22 stack bytes, with all nine stack
metrics matching each preceding checkpoint. Evidence is under
`/home/opencode/chess-c26-conversion/{evaluate-timer-255,evaluate-extension-257}/`.

Evaluator blocks 3 and 4 remain assembly. The piece-valuation rewrite and both
forms of the 16-bit check penalty exceeded bank5 placement. A small next tool
target is direct word subtraction by a constant: `ai_score -= 20` currently
copies both operands and the result through scratch. Rejected sources, emitted
code and linker results: `evaluate-check-256/` and `evaluate-material-258/` in
the same evidence tree.

### Follow-ups 259–264: in-check penalty, leaf dispatch and king-status scan

The new discarded word update lowering carries the low-byte borrow or carry
into the high-byte operation for ordinary unsigned word scalars and untyped
integer literals. The executable fixture checks every input word for both the
20-point penalty and an addend with a nonzero high byte. Evaluator blocks 4 and
6 (259/260) are conversions **73/74**: the in-check penalty and quiescence
move filter now reproduce the preceding ROM byte-for-byte. Each passed the
**982/982** iteration gate and inherits the preceding **18/18** chess run.

King-status blocks 4 and 5 (261/262) are conversions **75/76**. Status probe
entry and search setup are now C26. `ui_status_scan` grew from 126 to 128 to
133 bytes, with the 126-byte RIOT budget and all nine stack metrics preserved.
Each changed ROM passed its **982/982** iteration and **18/18** chess gates.
The accepted block-5 ROM is `4cf6d12949592e78fc345f75b426bf836f909422a0396d2b54f65486f51a1ccf`.

Block 6 (263), conversion **77**, matches that ROM. Its focused checks passed.
Its iteration gate was interrupted after the 735 compiler checks passed; the
remaining Makefile commands completed separately (192 simulator and 55 component
checks, `iteration-resumed.exit` = 0). The identical ROM inherits block 5's
chess run. Block 7 (264), conversion **78**, uses the swap helper's returned X
for `ui_hover`; the generated path from call to store was checked for intervening
X writes. `ui_status_scan` finishes at 135 bytes. Its **3/3** focused checks,
**982/982** iteration and **18/18** changed-ROM chess checks passed, exit 0.
Sources, builds and validation records are under `/home/opencode/chess-c26-conversion/`
in `evaluate-delta-259/`, `evaluate-leaf-260/` and `status-{4-261,5-262,6-263,7-264}/`.

### Follow-ups 265–268: special moves in the speculative board

All of `ai_make` is C26. In conversion order:

| Sweep | Original search block | Accepted # | Change | `ai_make` bytes | Focused / iteration / chess |
| --- | --- | --- | --- | ---: | --- |
| 265 | 24 | 79 | Put the castling rook on the midpoint | 381 | 3/3, 982/982, 18/18 |
| 266 | 26 | 80 | Mark the landing square of a two-rank pawn move | 381 | 5/5, 984/984, 18/18 |
| 267 | 23 | 81 | Find the rook on a two-square king move | 385 | 3/3, 984/984, 18/18 |
| 268 | 22 | 82 | Dispatch on the moving piece; clear the en-passant victim | 369 | 3/3, 984/984, 18/18 |

The 266 compiler change keeps a private, wrapping difference of two ordinary
byte scalars in A through adjacent guards. Observer, hardware, side-effect and
other non-direct cases keep their ordinary lowering. An executable fixture
checks all 65,536 pairs of input bytes. The pre-optimization trial spilled the
displacement and grew by four bytes. All four final ROMs differed from their
immediate predecessors and completed their own gates (exit 0). RIOT remains
126 bytes and all nine stack metrics match. Final SHA-256:
`c66c98a7a2479386a8a9e4dc234b538bc478c77f25c89486f3e2197136fb785f`.
Evidence: `search-castle-265/`, `search-double-pawn-266/`,
`search-castle-dispatch-267/` and `search-pawn-dispatch-268/` in the evidence tree.

### Follow-ups 269–270: rotated source order

Search blocks 30 and 31 are conversions **83/84**. Both choose the moving
side's home knight with the same C26 expression. For a bit-zero test selecting
literal bytes, LSR puts the decision in carry and LDA preserves it, eliminating
the extra JMP. The initial block-30 ternary exceeded bank2 placement; the final
build matches block 22's whole ROM. Block 31 increments the XOR-unrotated
square and re-applies the mask only below 64, preserving the exhausted sentinel.
`ai_next` grows from 54 to 57 bytes. RIOT use and all nine stack metrics match.
Both passed **4/4** focused and **986/986** iteration checks; block 30 inherits
the identical ROM's chess validation and block 31 passed **18/18**, exit 0.
Final ROM: `2953cd1337d4581316931ee05f27bb8b3c72a44b84d32ff3b4bcb980016d9b74`.
Evidence: `search-first-source-269/` and `search-next-source-270/`.

### Follow-ups 271–274: search slice gates and phase dispatch

Search blocks 34, 46, 40 and 45 are conversions **85–88**, respectively. The
entry and candidate-loop gates each take one `INTIM` sample; 28 and 32 ticks
remain their minimums, and both reject wrapped samples. The node king-colour
branch and the yield after reservoir selection are C26. Retained assembly
branches still reach the common history-restore path. Each conversion matched
its predecessor byte-for-byte, including all layouts and stack metrics.
Focused checks passed 4/4, 3/3, 3/3 and 3/3; each passed **986/986** iteration
and inherits block 31's **18/18** broader checks. Evidence: `search-budget-271/`,
`search-phase-46-272/`, `search-phase-40-273/` and `search-phase-45-274/`.

### Follow-ups 275–279: search dispatch after check setup

Blocks 44, 43, 42 and 41 are conversions **89–92**. Each passed 3 focused
checks and all 986 iteration checks. The changed ROMs for blocks 44 and 41
completed 18/18 chess tests. Block 43 reproduced block 44's ROM. Block 42
completed 17 chess tests before interruption and the remaining UI test on
resumption (`chess-resumed.exit` = 0). All nine stack metrics and the exact RAM
budget match. Block 39 (279) is conversion **93**: 3/3 focused, 986/986 iteration,
and 18/18 chess checks. Five chess tests passed before interruption and the
remaining 13 passed on the same ROM (`chess-resumed.exit` = 0).
Evidence: `search-dispatch-{44-275,43-276,42-277,41-278,39-279}/`.

Block 38 (280), conversion **94**, guards the board-make slice with one timer
sample and the 40/56-tick budget. The changed ROM passed **3/3** focused,
**986/986** iteration and **18/18** chess checks. RIOT usage remains 104 object
bytes plus 22 hardware-stack bytes. Evidence: `search-dispatch-38-280/`.

### Follow-ups 281–283: child-copy timer and mate distance

Block 37 (281), conversion **95**, tests the phase before reading `INTIM`
once and yielding below 32 ticks. Its ROM matches block 38 byte-for-byte;
**3/3** focused and **986/986** iteration checks passed.

Block 47 (283), conversion **96**, expresses the mate score as
`(uint16_t)ai_ply - 30000`. Sweep 282's split-store variant linked in
production but failed bank4 placement for the corner and hover test images;
it was rejected. The final compiler lowers an explicitly widened ordinary byte
plus or minus a literal directly into a word destination, propagating carry
without a scratch word. The execution regression covers all 256 input bytes,
including carry, word wraparound and the side-effecting operand fallback.
The unchanged source with the new compiler and the converted source both
match block 37's ROM. **5/5** focused and **988/988** iteration checks passed.
Both accepted conversions inherit block 38's **18/18** chess gate. Evidence:
`search-dispatch-37-281/`, `search-mate-distance-282/` (rejected) and
`search-mate-distance-283/`.

### Follow-ups 284–288: level-zero random search

All four blocks of `ai_random_step` are C26. An unfinished validation yields;
an invalid move retries under a fresh 40-tick guard. Exhausting the draw
budget still transfers to the complete enumerator, not to a mate claim.

| Sweep | Original block | Accepted # | Focused | Iteration | Chess |
| --- | ---: | ---: | ---: | ---: | --- |
| 284 | 16 (rejected draw) | 97 | 4/4 | 988/988 | Identical ROM |
| 285 | 14 (timer and budget check) | 98 | 5/5 | 990/990 | Identical ROM |
| 286 | 15 (budget decrement) | 99 | 5/5 | 992/992 | Identical ROM |
| 288 | 17 (save or retry) | 100 | 4/4 | 992/992 | 18/18 |

The pointer truth test examines both stored bytes; a discarded decrement of
a directly stored global byte pointer propagates borrow without a scratch
word. The new executable tests cover all 65,536 pointer values. The sweep
287 result dispatch passed iteration but exceeded bank4 capacity in two chess
fixtures. Sweep 288 instead retries before the legal-move path and falls
through on success. `ui_search_step` is 969 bytes (was 970); RIOT remains
104 object bytes plus 22 hardware-stack bytes. Evidence: `search-random-16-284/`,
`search-random-14-285/`, `search-random-15-286/`, `search-random-17-287/`
(rejected), and `search-random-17-288/`.

### Follow-ups 289–295: timed search control

Conversions **101–107**, in order, are `time.c26` blocks **12, 11, 10, 8, 7,
6 and 9**. `ai_control` dispatches generation, reversal scoring, fallback,
deadline and deepening in C26. `ai_iteration` resets the alpha and beta bounds
in C26. Every conversion reproduced its accepted predecessor's whole ROM;
`ai_control` remains 672 bytes. Each passed **3/3** focused and **992/992**
iteration checks and inherits sweep 288's **18/18** chess run. Evidence:
`time-control-{12-289,11-290,10-291,8-292,7-293,6-294,9-295}/`.

### Follow-ups 296–300: human mobility cache

Conversions **108–112** are `computer.c26:ui_mobility` blocks **9, 8, 12, 11
and 10**, respectively. The owned-source one-frame yield, source and target
advance, and end-of-cache handoff are C26. The source-complete path captures
the A value returned by `ui_mobility_swap`: its restore path loads zero and
stores that value to the ROM selector immediately before returning. Each ROM
matches its accepted predecessor, preserving bank0 placement, the 126-byte
RIOT budget and all nine stack metrics. Each passed **3/3** focused and
**992/992** iteration checks, inheriting sweep 288's **18/18** chess run.
Evidence: `mobility-guard-{9-296,8-297,12-298,11-299,10-300}/`.

### Follow-ups 301–302: computer turn entry

Block 1 (301), conversion **113**, uses a C26 guard before calling the post-move
pause tick. Its ROM matches sweep 300 exactly; **4/4** focused and **992/992**
iteration checks passed. Block 4 (302) remains pending: the trial emitted
`JSR ui_terminal_ready` followed by `RTS` instead of the required tail `JMP`.
It increased `ui_computer` from 246 to 247 bytes and introduced an extra call
frame. The trial was never installed. Evidence: `turn-entry-{1-301,4-302}/`.

### Follow-ups 303–310: frame dispatch and terminal handoff

Conversion **114** (309) moves block 2's turn selection into C26. The frame
loop calls mobility or computer work at the original depth and retains the
original search/clock path. Board-entry initialization fits before the final
splash deadline. The direct rewrite (303) left a nested mobility call; trials
304–308 exposed placement, raster and search-timing limits. Sweep 309 passed
**4/4** focused, **992/992** iteration and all **18** chess checks (two timeout
retries on the unchanged image).

Conversion **115**, block 4 (310), uses the existing compiler's tail lowering in the assembly-free
worker. The linked-ROM regression requires `JSR ui_terminal_state` followed by
`JMP ui_terminal_ready`. `ui_computer` shrinks from 184 to 180 bytes; RIOT use
is 104 object + 22 hardware-stack bytes with the same nine stack metrics. Its
**4/4** focused and **992/992** iteration checks passed, including the unchanged
RAM-symbol test on retry. The chess suite passed **18/18**: three before the
interruption and the remaining fifteen on the unchanged ROM (`chess-remaining.exit` = 0).
Evidence: `turn-frame-309/` and `turn-terminal-310/`.

### Follow-ups 311–314: terminal music and mobility ownership

Conversion **116** (311) selects the mate or draw note from `ui_fire >> 4` in
C26. `ui_end_music` grew 58→66 bytes; `ui_animate` now branches to its shared
return and shrank 79→78. The exact UI footprint checks reflect both changes.
Focused **3/3**, iteration **992/992**, chess **18/18** on the changed ROM.

Conversion **117** (314) reads the packed source piece into the idle target
cursor. Both exits overwrite the cursor before the next call. A local (312)
needed two extra RIOT bytes; testing each nibble separately (313) overflowed
bank0. The accepted scan grew 329→341 bytes with the original 104 object + 22
stack bytes. Focused **4/4**, iteration **992/992**, chess **18/18** (17 before
restart, final UI check in `chess-resumed.log`). Evidence: `terminal-notes-311/`,
`mobility-piece-312/`, `mobility-nibbles-313/`, `mobility-source-slot-314/`.

### Follow-ups 315–320: level-zero random search seed

Conversion **118** (320) gives the existing two-byte `operand` both word and byte
views. Level zero seeds the two LFSR bytes and sets its draw budget to 1024.
`ui_search_begin` grew 99→101 bytes. The map matches the immediate predecessor
(314) on all nine stack metrics and 126-byte RIOT usage. The changed ROM passed
**4/4** focused, **992/992** iteration and **18/18** chess checks. Evidence:
`sampler-union-320/`. The isolated opening seed trial (315) remains pending:
its bank bridge increased the hardware stack reservation from 22 to 24 bytes.

### Follow-ups 322–326: checker-target dispatch

Conversion **119** (326) retains the three guards for ordinary candidate
generation. When the checker square has already been tried, it advances the
source directly instead of storing the cursor sentinel and testing it again.
`ui_search_step` shrank 969→967 bytes; the map preserves all nine stack metrics
and 126-byte RIOT usage. The changed ROM passed **3/3** focused, **992/992**
iteration and **18/18** chess checks. Evidence: `checker-advance-326/`, compared
with `sampler-union-320/production`.

### Follow-ups 327–329: idle cursor and small-move lookup

Conversion **120** (327) handles cardinal input and wraps the file or rank in
C26 without changing the other axis. `ui_cursor_step` grew 79→91 bytes, but
all 512 idle inputs took fewer cycles (worst case 81→52). The changed ROM
passed **3/3** focused, **992/992** iteration and **18/18** chess checks. The
linked map retains 126-byte RIOT usage and all nine stack metrics. Evidence:
`idle-cursor-wrap-327/`, compared with `checker-advance-326/isolated`.

Conversion **121** (329) indexes the small-move table directly in C26. The
compiler keeps the index in X without spilling it, reproducing all 13 bytes of
`ui_nav_small` and the full sweep 327 ROM. It passed **3/3** focused and
**992/992** iteration checks and inherits sweep 327's chess results. Evidence:
`nav-small-direct-329/`.

### Follow-up 330: ray-table lookup

Conversion **122** (330) computes the ray-table index directly in C26.
The linked routine stays at 16 bytes; moving `SEC` after the zero-page load
changes three ROM bytes without changing the calculation. Compared with
sweep 329, all nine stack metrics and 126-byte RIOT usage are unchanged.
The changed ROM passed **3/3** focused, **992/992** iteration and **18/18**
chess checks. Evidence: `nav-ray-direct-330/`.

### Follow-ups 331–333: navigation binary search

Conversion **123** (333) binary-searches the sorted coordinates in C26. It
computes the midpoint as `lower + ((upper - lower) >> 1)` and reuses the target
byte before the caller looks up a move. `ui_nav_find` grew 48→77 bytes. The
exhaustive navigation check passed 512 idle moves and 393,216 selected-piece
transitions, with a 1,009-cycle worst case against the 1,100-cycle limit. The
changed ROM passed **3/3** focused, **992/992** iteration and **18/18** chess
checks. Compared with sweep 330, RIOT usage remains 126 bytes and all nine
stack metrics match. Evidence: `nav-find-guards-333/`.

### Follow-ups 334 and 339–340: signed navigation offsets

Conversion **124** projects the signed file and rank offsets in C26 and
leaves the cursor untouched on off-board targets. `ui_navigate` grew 229→258
bytes; exhaustive navigation stayed within the 1,100-cycle limit. The initial
build exposed a compiler label-prefix bug that blocked return sharing in
`ui_animate`. The exact-label fix (339) left sweep 333's ROM byte-identical
and preserves the 78-byte animation routine in the new image (340). RIOT
usage remains 126 bytes and all nine stack metrics match. Sweep 340 passed
**3/3** focused, **992/992** iteration and **18/18** chess checks, including
the RAM-symbol check retried after a timeout. Evidence: `nav-project-fixed-340/`
and `shared-rts-label-match-339/`.

### Follow-ups 335 and 341: queen-table lookup

Conversion **125** computes the queen-table index directly in C26. The
fixed-compiler ROM (341) differs from sweep 340 in just three bytes: the
16-byte `ui_nav_queen` now puts `SEC` after the zero-page load. This preserves
carry at the subtraction and takes the same number of cycles. RIOT usage and
all nine stack metrics match. It passed **3/3** focused, **992/992** iteration
and **18/18** chess checks. Evidence: `nav-queen-fixed-341/`.

### Follow-ups 336–337 and 342: navigation coordinate encoding

Conversion **126** encodes the cursor displacement and reads the selected
piece in C26. Splitting the rank offset into byte operations avoids a runtime
shift call and the bank 3 overflow of sweep 336. The linked `ui_navigate`
grew 258→278 bytes; exhaustive navigation passed at a worst case of 1,065
cycles against the 1,100-cycle limit. RIOT use remains 126 bytes and all nine
stack metrics match sweep 341. `navigation.c26` is now assembly-free, leaving
66 pinned sources in the assembly allowlist. Sweep 342 passed **3/3** focused,
**992/992** iteration and **18/18** chess checks. Evidence: `nav-encode-fixed-342/`.

### Follow-up 347: renderer rank-bank selection

Conversion **127** reads the existing relocated rank table through a read-only
C26 declaration and selects the RAM bank through the shared hardware symbol.
All three inlined copies reproduce sweep 342's ROM byte for byte. The symbolic
RAM test independently checks both selector addresses, exact ROM bytes and
126-byte RIOT usage. **4/4** focused and **992/992** iteration checks passed;
the identical ROM inherits sweep 342's **18/18** chess results. Evidence:
`rank-selector-347/`.

### Follow-ups 348 and 350: renderer setup port writes

Conversion **128** (350) advances the write pointer by the edge displacement
and writes with a zero Y index. `ir_setup_write` shrank 80→78 bytes; the linked
ROM check requires both page-safe stores. The inline-parameter trial (348)
exceeded bank 7 capacity. Sweep 350 preserves 126-byte RIOT usage and all nine
stack metrics relative to sweep 347. The changed ROM passed **4/4** focused,
**992/992** iteration and **18/18** chess checks. Evidence: `rank-port-zero-index-350/`.

### Follow-up 366: startup scratch aliases

Conversion **129** removes the zero-byte `.def` alias block from
`ui_initialize`. Assembly references now address the C26 `startup_scratch`
array symbolically at its existing offsets (`startup_scratch + N`), so no
assembler-only names remain. The ROM is byte-identical to sweep 350, RIOT
usage remains 126 bytes, and all nine stack metrics match. Evidence:
`scratch-aliases-366/`.

### Follow-up 367: context field table

Conversion **130** replaces the `ai_context_fields` assembly byte table with a
C26 `const` array whose elements name the existing RAM symbols. A compiler
change emits one-byte address initializers as symbolic `.byte` relocations, so
the assembler resolves the same bytes as the former table. The 12-byte RODATA
object replaces the 13-byte code object (its trailing `rts` is gone); the table
moves to `$185C`, so the ROM differs by relocation only, while the table bytes
match exactly. RIOT usage remains 126 bytes and all nine stack metrics match.
The full chess suite passes 18/18; two louvre fixtures that referenced C-only
scratch aliases from assembly now address `startup_scratch + N` directly.
Evidence: `context-fields-array-367/`.

### Follow-up 369: direct word accumulation

Conversion **131** lowers `ai_add` as an in-place C26 word update. Compiler
support recognizes both a directly addressed word and a word assembled as
`low | (high << 8)`, emitting the same carry-chained byte sequence as the
assembly. `ai_add` remains exactly 43 bytes; bank5 slack, RIOT use and all
stack metrics are unchanged, and the ROM is byte-identical to sweep 367.
Focused checks pass 2/2 and the iteration suite passes 994/994. Evidence:
`add-word-pair-369/`.

### Follow-up 370: king status flags

Conversion **132** rewrites `ui_king_status` in C26 while preserving its
carry/A status ABI through `$C` and `$A`. Mirroring the assembly control flow
with explicit labels keeps the routine at exactly 42 bytes; bank5 slack, RIOT
use and all stack metrics are unchanged. Focused checks pass 2/2, the iteration
suite passes 995/995 and the chess suite passes 18/18. Evidence:
`king-status-flags-370/`.

### Follow-up 371: random draw bytes

Conversion **133** rewrites `ai_random_draw` in C26 using byte fields and a
direct word shift. Compiler support lowers discarded word shifts to in-place
`lsr`/`ror` and `asl`/`rol`, so the LFSR keeps its shifted-out bit in carry for
the feedback test. The routine remains exactly 58 bytes; bank5 slack, RIOT use
and stack metrics are unchanged. Focused checks pass 2/2, the iteration suite
passes 996/996 and the chess suite passes 18/18. Evidence:
`random-draw-bytes-371/`.

### Follow-up 375: king artwork handoff

Conversion **134** makes `ui_king_art` C26. It calls the converted
`ui_king_status`, reads the carry/A result through `$C`/`$A`, and stores the
status artwork pointer. The ROM is byte-identical to sweep 371, with unchanged
bank slack, RIOT use and stack metrics. Focused checks pass 2/2 and the
iteration suite passes 996/996. Evidence: `king-art-c26-375/`.

### Follow-up 379: king ink flags

Conversion **135** makes `ui_king_ink` C26. Three lowerings keep it compact: a
masked DRA load becomes `LDA`/`AND`, `$X`/`$Y` comparisons branch directly from
`CPX`/`CPY`, and a bit-zero truth test uses the carry from `LSR`. No routine
grows; bank7 shrinks by one byte (1731 -> 1730), bank5 and bank4 gain slack,
RIOT use stays 126 bytes and all stack metrics match. The iteration suite
passes 999/999 and the chess suite passes 18/18 after updating exact footprint
pins for the one-byte shrinks. Evidence: `king-ink-dra-379/`.

### Follow-up 383: color word view and score negation

Conversion **136** gives the six-byte `ui_colors` buffer a union word view and
rewrites `ui_search_step`'s child-score negation as a direct word store. A
compiler lowering for `word := -word` emits the exact borrow-chained
`sec`/`lda #0`/`sbc`/`sta` sequence. Every C byte reference moves to `.bytes`;
the ROM is byte-identical to sweep 379, RIOT use stays 126 bytes and all stack
metrics match. Focused checks pass 2/2 and the iteration suite passes
1000/1000. Evidence: `colors-union-negate-383/`.

### Follow-up 384: child bound stores

Conversion **137** converts `ui_search_step`'s child-bound setup to C26 word
views. The direct word-negation lowering now also handles 16-bit pointer
storage, stripping only reinterpretation casts. `ui_search_step` remains 966
bytes and the ROM is byte-identical to sweep 383; RIOT use and stack metrics are
unchanged. Focused checks pass 2/2 and the iteration suite passes 1000/1000.
Evidence: `search-negate-bounds-384/`.

### Follow-up 387: stand-pat compare fusion

Conversion **138** rewrites `ai_leaf`'s stand-pat block in C26 using signed
word comparisons. Compiler support fuses a direct compare with its branch,
handles `>=` without swapping operands, and drops an unreachable `jmp` after
`rts`. `ai_leaf` is exactly 187 bytes, matching the assembly; bank5 keeps 52
bytes free, RIOT use stays 126 bytes and all stack metrics match. Focused checks
pass 2/2, the iteration suite passes 1001/1001 and the chess suite passes 18/18.
Evidence: `leaf-stand-pat-signed-387/`.

### Follow-up 388: best move and search bounds

Conversions **139–140** replace `ai_update` blocks 32–33 together. The saved
move changes only when the child strictly improves the best score; alpha is
raised independently, and reaching beta still cuts the search. The compiler
reuses the sign-biased high byte across the two guards only when the first body
cannot change their common operand. Separate regressions cover narrowing
casts in comparisons and negation and the live selector in signed switch
ranges.

Against a fresh build of `5fd4ce39`, `ai_control` stays at 672 bytes. All
linked routine layouts, bank usage, 126 RIOT bytes and nine stack metrics
match. The five changed ROM bytes are zero-page operands for compiler-managed
scratch; the instruction sequence and branch timing are unchanged. Iteration
passes **1002/1002**, including 6,561 boundary combinations in the timed CPU
test. The full chess suite passes **18/18** with the same UI fixtures,
assertions and deadlines, running two independent fixtures at a time.
Evidence: `signed-update-fixes-388/`.

### Follow-up 389: bounded byte remainder

Conversion **141** replaces `ai_remainder` block 54 with an in-place unsigned
byte remainder. The compiler emits an eight-step loop without quotient storage,
a helper call, or a hard branch-page constraint. `ai_remainder` stays at 22
bytes, and the ROM, linked routine layouts, bank use, 126 RIOT bytes and nine
stack metrics match `d4b4faf1`. The random CPU oracle checks all 65,536 byte
pairs, including the existing zero-divisor behavior. Focused checks pass
**3/3** and iteration passes **1003/1003**. The byte-identical ROM inherits
sweep 388's full chess validation. Evidence: `byte-remainder-389/`.

### Follow-up 390: turn-budget initialization stores

The final two assignments in `ai_time_begin` now use C26. The timed CPU test
checks that new turns clear the stop flag and start at depth one. The routine
stays at 39 bytes, and the ROM, linked routine layouts, bank use, 126 RIOT bytes
and all nine stack metrics match `61fc5174`. Focused checks and iteration
passed (**1003/1003**); the identical ROM inherits full chess validation.

Block `time.c26:ai_time_begin:1` remains pending. The full trial grew from 39
to 61 bytes before linking and overflowed bank2. Its indexed loads stage
through a local, and calls to the fixed RAM writer still carry generic bank
call records. Evidence: `time-begin-390/`.

### Follow-up 391: fixed-ROM calls that restore the bank with Y

The linker now recognizes the RAM writer's unconditional Y-based bank
restore. In an isolated `ai_time_begin` trial, all four bridge calls are C26
calls while the original register setup is retained. The linker removes all
four three-byte records before pinned-bank placement, producing a ROM
identical to sweep 390 with the same layout, RAM and stack bounds. The full
trial still overflows bank2: the indexed loads and X setup need to recover
the remaining ten bytes. The diagnostic source is not installed. The focused
linker checks pass **3/3** and iteration passes **1003/1003**. The production
ROM is unchanged and inherits full chess validation.
Evidence: `time-resident-y-391/`.

### Follow-up 392: turn-budget initialization

Conversion **142** replaces the remaining assembly in `ai_time_begin`.
The compiler forwards private indexed byte loads directly into A, while
reusing X to initialize the search depth keeps the routine at 39 bytes
without adding DRA syntax. The linker emits all four bridge calls as plain
`JSR`s. Against `61f8f9a9`, every routine's size and address, bank usage,
126 RIOT bytes and nine stack metrics match. The ROM changes within
`ai_time_begin`, which runs in 186 rather than 188 cycles at every level.
Focused checks pass **5/5** plus the timed CPU oracle, iteration passes
**1003/1003**, and chess passes **18/18**. Evidence: `time-begin-c26-392/`.

### Follow-up 393: saturating turn clock

Conversion **143** replaces `ai_clock` assembly with C26. The compiler lowers
flag-to-goto guards directly and keeps private accumulator snapshots in A
through a unit update. The fixed-ROM RAM bridges retain their register ABI.
Against `14329250`, `ai_clock` stays at 61 bytes; routine layout, bank usage,
126 RIOT bytes and nine stack metrics match. The timed CPU oracle covers 8,192
clock cases: 8,096 have unchanged cycle counts and 96 expiration cases save
two cycles. Focused checks pass **6/6** plus the timed CPU oracle, iteration
passes **1004/1004**, and chess passes **18/18**. Evidence: `clock-guards-393/`.

### Follow-up 394: deadline move restoration

Conversion **144** replaces `ai_timeout` assembly with C26. The compiler keeps
the retained move's source in A across the sentinel guard and conditional
store, and lowers the private slot increment to INX without new DRA syntax.
Against `81ccd081`, the ROM, routine layout, bank usage, 126 RIOT bytes, and
all nine stack metrics match. The timed CPU oracle covers 1,024 deadline
cases, including the no-move sentinel. Focused checks pass **5/5** plus the
timed CPU oracle, and iteration passes **1005/1005**. The byte-identical ROM
inherits sweep 393's full chess validation. Evidence: `timeout-c26-394/`.

### Follow-up 395: first validated fallback

Conversion **145** replaces `ai_fallback` assembly with C26. The compiler
compares the captured accumulator byte directly against the empty-slot
sentinel, without materializing a local. Against `7214d81e`, the ROM, routine
layouts, bank usage, 126 RIOT bytes and all nine stack metrics match. The
timed CPU oracle checks 1,024 fallback cases, including that an existing
retained move is never overwritten and that only the root can fill an empty
slot. Focused checks pass **5/5** plus the timed CPU oracle, and iteration
passes **1005/1005**. The byte-identical ROM inherits full chess validation.
Evidence: `fallback-c26-395/`.

### Follow-up 396: completed search iterations

Conversion **146** replaces the remaining assembly in `ai_iteration` with
C26. The compiler reuses one low-byte load across the adjacent mate-band
guards, but keeps separate loads for different bytes of the same word.
Against `74b3dba2`, the ROM, routine layouts, bank usage, 126 RIOT bytes and
all nine stack metrics match. The timed CPU oracle checks 6,144 cases covering
completed-move retention, the exact mate band, the depth cap and fresh
bounds on restart. Focused checks pass **4/4** plus the timed CPU oracle,
and iteration passes **1006/1006**. The byte-identical ROM inherits full
chess validation. Evidence: `iteration-c26-396/`.

### Follow-up 397: full-width swapram bank selection

`swapram_bank(object)` now links to one immediate byte using the allocator's
final bank assignment, with no runtime shifts. The allocation fixture checks
all 256 selectors and the existing logical addresses on 3E; an isolated 3EX
build and a custom 96-byte bank fixture also pass. Against `074e700b`, the
production ROM, routine layouts, bank usage, 126 RIOT bytes and all nine stack
metrics match. Focused checks pass **6/6** and iteration passes **1006/1006**.
This is a toolchain prerequisite, not a block conversion. `ai_time_read`
still needs symbolic mapped-window access. Evidence: `swapram-selector-397/`.

### Follow-up 398: symbolic mapped swapram windows

The 3E and 3EX mapper declarations now supply the read and write window bases.
`swapram_read_addr(object)` and `swapram_write_addr(object)` resolve to the
selected window base plus the object's final in-bank offset; neither switches
banks. Seven focused checks pass, as do separate 3EX, custom-window, and 3E
simulator round-trip probes. Against `68d404a7`, the production ROM, routine
layouts, bank usage, 126 RIOT bytes, and all nine stack metrics match.
Iteration passes **1006/1006**, so the full chess validation still applies.
This is a toolchain prerequisite, not a block conversion. The isolated
`ai_time_read` trials still exceed bank capacity with ordinary pointer lowering
and are not part of the checkpoint. Evidence: `swapram-window-398/`.

### Follow-up 399: fixed-ROM timing reader

Conversion **147** replaces `ai_time_read` with C26. The compiler emits one
absolute-X read from the mapped window rather than storing a pointer or
spilling the captured index. Loading Y before the byte read lets the ROM
selector store and `SEC` preserve the returned N/Z flags. The linker relaxes
the direct call only when that suffix unconditionally restores the actual
caller; wrong-bank and bypass cases retain their call records.

Against `38f1b22b`, `ai_time_read` shrinks from 16 to 13 bytes and from 26 to
22 cycles in all 5,120 ABI cases. Fixed bank 7 uses three fewer bytes; the
other banks, 126 RIOT bytes, and all nine stack metrics are unchanged.
Focused checks pass **5/5** plus the timed CPU oracle. After a source-only
indentation fix, iteration passes **1006/1006** and the full chess suite
passes **18/18**. Evidence: `time-read-399/`.

### Follow-up 400: fixed-ROM timing writer

Conversion **148** replaces `ai_time_write` with C26 and leaves `time.c26`
assembly-free. The compiler uses the captured A and X for one mapped store
only when the declared alignment, mapper geometry, and in-object index range
rule out a page-cross dummy read. The work object's existing alignment moves
into C26. Reloading an unchanged accumulator and setting carry after the ROM
selector store lowers to `CMP #0`, preserving the return ABI.

Against `2dad0220`, the writer shrinks from 18 to 16 bytes and from 31 to
27 cycles in all 5,120 writer ABI cases. Fixed bank 7 uses two fewer bytes;
other banks, 126 RIOT bytes, and all nine stack metrics match. Focused checks
pass **7/7** plus the timed CPU oracle, iteration passes **1007/1007**, and
the full chess suite passes **18/18**. Evidence: `time-write-400/`.

### Follow-up 401: search node mapper

Conversion **149** replaces `ai_map_node` with C26. The compiler adds the
symbolic mapped address high byte directly and omits the low-byte addition
only when the object alignment and mapper geometry prove it is zero. The
linker uses the declared window to bound the relocated high byte, preserving
the existing checked tail call from `ui_rules_fetch`.

Against `8da8a416`, all four inline copies shrink by one byte each. The mapper
still takes 43 cycles including `RTS` in all 512 ABI cases. Other banks,
126 RIOT bytes, and all nine stack metrics match. Focused checks pass **7/7**
plus the timed CPU oracle, and iteration passes **1008/1008**. The parallel
chess run passes 16 tests; the two fixture-build timeouts both pass a serial
rerun on the same checkpoint with unchanged deadlines. Evidence:
`node-map-401/`.

### Follow-up 402: standalone mapped address byte projections

The compiler now loads projected low and high bytes of mapped addresses
directly for byte assignments, as well as for additions. The focused
regression checks the aligned zero low byte, the relocated high byte and
the nonzero low byte of an unaligned write window. Against `f31ab72f`, the
production ROM, routine layouts, bank usage, 126 RIOT bytes and all nine
stack metrics match. Focused checks pass **4/4** and iteration passes
**1008/1008**. The byte-identical ROM inherits full chess validation.

The isolated `ai_history_restore` trial shrinks from 18 to 16 bytes but
replaces the tail `JMP` with `JSR`/`RTS`, adding a frame on that path despite
unchanged global stack metrics. The chess block stays in assembly; the
conversion tally is unchanged. Evidence: `history-restore-402/`.

### Follow-up 403: root history restore without another call frame

Conversion **150** replaces `ai_history_restore` with C26. The compiler
marks the ordinary call as a tail candidate. The linker proves that the
caller and callee share fixed ROM and that the callee's indexed reads stay
away from the stack, using the pointer facts from the caller. It emits a
`JMP` with a zero-slot call edge. Unknown pointers, stack aliases, cartridge
address wrap, alternate caller entries and stack observers retain `JSR`/`RTS`.

Against sweep 402, the routine shrinks from 18 to 16 bytes and the complete
restore path from 53 to 49 cycles in all 256 cases. The test confirms both
history bytes, ROM bank 4 restoration and no additional stack frame. Bank 7
saves two bytes; all other banks, 126 RIOT bytes and all nine stack metrics
match. Focused checks pass **6/6** plus the timed CPU oracle, iteration passes
**1008/1008**, and the full chess suite passes **18/18**. Evidence:
`history-tail-403/`.

### Follow-up 404: search history reader

Conversion **151** replaces the executable assembly in `ai_history_read`
with C26. Adjacent byte reads through a pointer view of page-zero storage
reuse the Y index while still reading the pointer for each access. The
shared `ai_rom4` label and export remain at their original address, without
adding executable assembly.

Against `869f561b`, the production ROM, routine layouts, bank usage,
126 RIOT bytes and all nine stack metrics match. Focused checks pass
**6/6** plus the timed CPU oracle; iteration passes **1009/1009**. The
byte-identical ROM inherits full chess validation. Evidence:
`history-read-404/`.

### Follow-up 405: root board snapshot

Conversion **152** replaces `ai_root_save` with C26. The compiler lowers
the descending byte copy to one indexed mapped store only when the source
and destination bounds and the destination page make it safe. The linked
loop also keeps its branch on one page. The two history fields use direct
symbolic mapped stores after the board copy.

Against `c977aaa4`, the routine shrinks from 31 to 29 bytes and from 483 to
479 cycles. All 256 CPU cases preserve the copy order, immutable live board,
remaining work RAM, stack and ROM 4 restoration. Bank 7 saves two bytes;
all other banks, 126 RIOT bytes and all nine stack metrics match. Six focused
checks pass. The initial four-worker iteration and chess runs passed 1006
and 11 tests respectively; all ten remaining tests passed serial reruns
with original deadlines, covering **1009/1009** iteration and **18/18** chess
checks on the same checkpoint. Sequential baseline and candidate builds
reproduced their exact ROMs in 45.12 and 45.86 seconds. Evidence:
`root-save-405/`.

### Follow-up 407: child position copy

Conversion **153** replaces `ai_child_begin` with C26. The compiler folds
the same-object window difference and adds the slot displacement directly
to the parent address with a two-byte carry chain. The descending Y loop
keeps its same-page branch, and the slot alignment keeps all 34 indirect
accesses on their starting pages. The linker checks the exported fixed-ROM
restore suffix and preserves the zero-slot `JMP` to `ai_rom4`.

Against `2f90c28f`, the canonical ROM is byte-identical. The 31-byte routine,
all routine layouts, bank usage, 126 RIOT bytes and nine stack metrics match.
All 1,536 child-copy CPU cases take 631 cycles and preserve the mapper,
return frame and live board. Eight focused tests, the linked instruction pin
and **1011/1011** iteration checks pass. Full chess validation is inherited
from the identical ROM. Evidence: `child-begin-407/`.

### Follow-up 408: search history save

Conversion **154** replaces `ai_history_save` with C26. The same-object
window bias changes only the pointer's high byte for a whole-page in-place
addition. The two stores share Y but reread the pointer for each access.
Both history offsets stay on the slot's starting page. The linker proves
the root restore chain independently of the save's caller state and keeps
the zero-slot tail jump. A stack-observing chain still uses `JSR`/`RTS`.

Against `f678b2a7`, the production ROM is byte-identical. The 25-byte
routine, routine layouts, bank usage, 126 RIOT bytes and all nine stack
metrics match. All 1,792 CPU cases take 133 cycles with unchanged frame
and register behavior. Seven focused checks, the linked instruction pin
and **1011/1011** iteration checks pass. Full chess validation is inherited
from the identical ROM. Evidence: `history-save-408/`.

### Follow-up 409: search context save

Conversion **155** replaces `ai_context_save` with C26. The compiler
gathers zero-page bytes through a constant unsigned-byte address table,
using one descending Y index for the table and destination. The assembler
infers the zero-page indexed load. Both the table and the destination
accesses stay on their starting pages, and the tail to `ai_rom4` adds no
return frame.

Against `1c00b459`, the canonical ROM is byte-identical. The 33-byte
routine, all routine layouts, bank usage, 126 RIOT bytes and all nine stack
metrics match. All 1,792 CPU cases pass at 312 cycles with unchanged frame
and register behavior. The focused checks, linked instruction pin and
**1013/1013** iteration checks pass. Full chess validation is inherited
from the identical ROM. Evidence: `context-save-409/production-inferred-mode`.

### Follow-up 410: search context load

Conversion **156** replaces `ai_context_load` with C26. The compiler keeps
the private destination address in X, preserving the table lookup before
the mapped read and the descending Y order. If either local is observed
outside the loop, lowering leaves it in storage. The table, mapped reads
and backedge retain their page bounds, and the tail to `ai_rom4` adds no
return frame.

Against `712731a0`, the canonical ROM is byte-identical. The 26-byte
routine, all routine layouts, bank usage, 126 RIOT bytes and all nine stack
metrics match. All 1,792 CPU cases restore the 12 fields without writing
cartridge RAM, at 290 cycles with unchanged registers and stack. Eight
focused checks, the linked instruction pin and **1013/1013** iteration
checks pass. Full chess validation is inherited from the identical ROM.
Evidence: `context-load-410/`.

### Follow-up 411: packed piece reader

Conversion **157** replaces `ai_read_piece` with C26. The compiler uses a
private square snapshot for the byte index and nibble selector. The indexed
read and symbolic Y reload preserve the shift carry until the same-page
branch. The selected nibble stays in A for both stores, and Y restores the
caller’s ROM selector.

Against `b01903bf`, the canonical ROM is byte-identical. The 48-byte
routine, all routine layouts, bank usage, 126 RIOT bytes and nine stack
metrics match. All 32,768 CPU cases pass in 75 cycles for the low nibble
or 82 for the high nibble, with unchanged registers, flags and return
frame. Eight focused checks, the linked instruction pin and **1015/1015**
iteration checks pass. Full chess validation is inherited from the
identical ROM. Evidence: `piece-read-411/`.

### Follow-up 412: packed board byte reader

Conversion **158** replaces `ai_read_byte` with C26. The compiler keeps the
private pointer-view read in A through the explicit handoff when the index
fits an unsigned byte. Wider indices retain ordinary lowering. The ROM 5
selector is loaded and stored through Y without altering A.

Against `1f442f13`, the canonical ROM is byte-identical. The 34-byte
routine, all routine layouts, bank usage, 126 RIOT bytes and nine stack
metrics match. All 16,384 CPU cases take 60 cycles with unchanged registers,
flags, mapper state and return frame. Eight focused checks, the linked
instruction pin and **1015/1015** iteration checks pass. Full chess
validation is inherited from the identical ROM. Evidence: `byte-read-412/`.

### Follow-up 413: packed board byte writer

Conversion **159** replaces `ai_write_byte` with C26, completing the marked
conversions in `search.c26`. The compiler adjusts the symbolic slot pointer
for the mapper's write window, then puts the ordinary byte index in Y and
stores through the zero-page pointer view. Wider indices retain ordinary
lowering. The 64-byte slot alignment keeps all 32 board-byte indices on
the starting page, including the indexed store's dummy read.

Against `45e0cbec`, the canonical ROM is byte-identical. The 43-byte
routine, all routine layouts, bank usage, 126 RIOT bytes and nine stack
metrics match. All 16,384 CPU cases take 74 cycles and change only the
selected slot byte, preserving mapper state, registers, flags and the
original return frame. Eight focused checks, the linked instruction pin
and **1015/1015** iteration checks pass. Full chess validation is inherited
from the identical ROM. Evidence: `byte-write-413/`.

### Follow-up 415: clear reversal history

Conversion **160** replaces `ai_reversal_clear` with C26. The compiler
loads the fill byte once and uses a descending indexed store only when
the mapped destination and its dummy read stay on the same page. C26 and
the remaining assembly share the reversal-history offset.

Against `498a2d5b`, the routine shrinks from 21 to 19 bytes and from 63 to
59 cycles in all 256 focused cases. Only the four history bytes change,
and the routine restores ROM 3 through the original return frame. Bank 7
saves two bytes; all other banks, 126 RIOT bytes and all nine stack metrics
match. The exact-ROM RAM-symbols reference test, **1015/1015** iteration
checks and **18/18** full chess tests pass. Evidence: `reversal-clear-415/`.
The intervening rules-search bridge trial was rejected because it changed
the stack layout. Evidence: `rules-search-read-414/`.

### Follow-up 416: remember reversal history

Conversion **161** replaces `ai_reversal_remember` with C26. The compiler
reuses a single bounded X index for the ordered source and destination
stores. Both stores must pass the mapped-page and dummy-read checks; a
page-crossing pair retains ordinary lowering.

Against `c9696549`, the routine shrinks from 27 to 25 bytes and from 45 to
41 cycles in all 256 focused cases. Only the mover's history pair changes;
the mapper, registers, flags and return frame match. Bank 7 saves two
bytes; all other banks, 126 RIOT bytes and all nine stack metrics match.
Six focused checks, the linked instruction pin, **1015/1015** iteration
checks and **18/18** full chess tests pass. Evidence: `reversal-remember-416/`.

### Follow-up 417: score a root reversal

Conversion **162** removes the last assembly block in `reversal.c26`.
The compiler reuses a bounded X index across both page-safe mapped history
comparisons, then subtracts the literal penalty from the score's word view
in place. Non-root and exact mate scores bypass the history reads; all
paths restore ROM 2.

Against `6a1e7898`, the routine shrinks from 58 to 56 bytes. The early exits
stay at 17/24/28 cycles; the two history mismatch paths and the matching
path drop from 55/64/81 to 51/60/77 cycles. Only bank 7 usage shrinks. RIOT
usage stays at 126 bytes, and all nine stack metrics match. The canonical
ROM matches the isolated trial. Ten focused checks, the timed CPU oracle,
**1015/1015** iteration checks and **18/18** full chess tests passed.
Evidence: `reversal-score-417/`.

### Follow-up 418: write the opening cache

Conversion **163** replaces `ui_opening_write` in the generator and generated
source. The compiler keeps the private color and index captures in A and X
through the optional descending fill and final store, with separate page
proofs for the loop and the single-entry path. The caller's ROM, register
handoff and flags are preserved.

Against `728d295e`, the routine stays at 26 bytes. A single update drops
from 35 to 33 cycles, and a full fill from 663 to 661. Only bytes inside the
routine change; all bank occupancy, routine layouts, 126 RIOT bytes and all
nine stack metrics match. The canonical ROM matches the isolated trial.
Nine focused checks, the 512-case timed CPU oracle, **1015/1015** iteration
checks and **18/18** full chess tests passed. Evidence: `opening-write-418/`.

### Follow-up 420: opening seed parity, rejected stack reserve

The isolated C26 `ui_opening_seed` keeps the cache fill before the `ui_check`
write. A checked resident-call proof removes the fallback mapper bridge
and reproduces the complete preceding ROM byte for byte. The linker still
charges the newly visible C26 edge as bridged, however; the RIOT reserve
increases from 126 to 128 bytes. Keep the current assembly and exact stack
assertions. Evidence: `opening-seed-420/`.

### Follow-up 420: accept the opening seed with corrected stack accounting

Conversion **164** replaces `ui_opening_seed` in the generator and generated
source. The linker proves that the writer restores the caller's ROM from
the initialized RIOT byte and counts the resulting direct JSR as one frame.
It charges return addresses and mapper selector bytes on the same call path,
keeping the bridge wherever any call site on an edge still needs it.

The canonical ROM is byte-identical to `opening-write-418/production`.
Rebuilding the retained assembly with the corrected linker gives identical
layouts and all nine stack metrics. The older linker's reported source depth
was four; both corrected builds report five because they count the existing
assembly JSR. Weighted depth stays eight, with 22 hardware-stack bytes and
126 RIOT bytes total. Cache-disabled fixtures emit only RTS. All eight
focused checks, the timed CPU oracle, and **1015/1015** iteration checks
passed. The unchanged production ROM inherits sweep 418's full chess result.
Evidence: `opening-seed-420/stack-accounting/`.

### Follow-up 421: read a renderer row chunk

Conversion **165** replaces the row-length and eight-byte copy assembly in
`ir_copy_read`. C26 uses a read-only view of the existing exported `ir_row`.
The compiler keeps the optionally adjusted source index in Y and the
destination counter in X, with no temporary RAM. The footer patch decisions
and their shared return are unchanged.

Against `ce4ed3ab`, the routine shrinks from 132 to 130 bytes. Only bank 2
occupancy shrinks; RIOT remains at 126 bytes and all nine stack metrics
match. All 131,072 offset/rank cases preserve output and take 2–7 fewer
cycles. The canonical ROM matches the isolated trial. Seven focused checks,
**1015/1015** iteration checks and **18/18** full chess tests passed.
Evidence: `copy-row-read-421/`.

### Follow-ups 422–423: physical reader trial and renderer port copy

Sweep 422 retains `ui_rules_physical`: the first C26 trial spills its sampled
bytes to RIOT and fails to lower the mapped-reader tail without a new call
frame. Evidence: `rules-physical-422/`.

Conversion **166** replaces `ir_copy`'s streaming write and offset update.
The compiler retains the post-tested X counter and advances the live pointer
one byte at a time, with Y kept zero for all mapped writes. A whole-page
delta updates only the high byte, and the offset add shares A with the
following guard. The linked 94-byte routine and full ROM match sweep 421;
all nine stack metrics and 126 RIOT bytes match. Nine focused checks, the
timed CPU oracle and **1016/1016** iteration checks passed. The identical ROM
inherits sweep 421's **18/18** chess result. Evidence: `copy-port-write-423/`.

### Follow-up 424: bounded rules search reader

Conversion **167** replaces the fixed `ui_rules_search_read` handoff. The
piece reader bounds the mapped address with masked ply bits and symbolic
window relocation. The linker follows both forward nibble branches and
accepts the immediate add only where binary and decimal modes agree.
Proving the inner tail first preserves the upstream frame-free dispatch.

All routine layouts, bank occupancy, 126 RIOT bytes and nine stack metrics
match sweep 423. The piece reader is four cycles faster on both paths and
preserves its register and flag handoff. Seven focused checks, the timed
CPU oracle and **1016/1016** iteration checks passed. The full chess retry
passed **18/18** with unchanged timeouts after the first run timed out on
four jobs. Evidence: `rules-search-proof-424/`.

### Follow-up 425: renderer glyph and ink ports

Conversion **168** replaces `ir_store`'s two split-table address calculations
and glyph write. The compiler keeps the biased row in Y for the address
loads and the physical row in X. The glyph store uses Y=0 with the complete
write-port pointer, including when the address addition crosses a page.

The 107-byte `ui_store` and full canonical ROM are byte-identical to sweep
424. Layout, 126 RIOT bytes and all nine stack metrics match. Seven focused
checks, the timed CPU oracle and **1018/1018** iteration checks passed. The
unchanged ROM inherits the **18/18** chess result. Evidence: `renderer-store-425/`.

### Follow-up 426: build and align glyph rows

Conversion **169** replaces the artwork read, alignment and row store in
`ui_build_rows`. A private Y snapshot supplies the biased artwork index
through a proven page-zero pointer view. A separate private X snapshot
selects the destination byte. The in-place shifts and masked loop guard
preserve the existing row alignment and control flow.

The 125-byte routine and canonical ROM are byte-identical to sweep 425.
Layout, 126 RIOT bytes and all nine stack metrics match. Seven focused
checks, the timed CPU oracle and **1020/1020** iteration checks passed.
The identical ROM inherits the **18/18** chess result. Evidence:
`build-rows-426/`.

### Follow-up 427: opening cache pawn and knight entries

Conversion **170** replaces `ui_opening_green` and updates the generator.
The private X countdown lowers to `DEX/CPX/BNE`. The linker proves that the
selector byte has the right value on every entry to each call, including
loop backedges. A remaining bridge does not carry that proof to another
call site.

All three direct `JSR`s, the exact 27-byte routine and the full canonical
ROM match sweep 426. Layout, 126 RIOT bytes and all nine stack metrics
match. Six focused checks, the 256-pattern timed CPU check and **1020/1020**
iteration checks passed. The identical ROM inherits the **18/18** chess
result. `opening.c26` is now assembly-free. Evidence: `opening-green-427/`.

### Follow-up 428: speculative candidate filter

Conversion **171** replaces `ai_candidate`'s occupancy, pawn and
quiescence filters. Each two-way goto lowers to complementary branches
from one test, with ordinary assembler expansion for distant targets. The
linker checks the literal Y setup and the reader's mapped return on both
nibble paths, preserving one direct call frame and the reader's Z flag.

The 672-byte `ai_control` and canonical ROM are byte-identical to sweep
427. Layout, 126 RIOT bytes and nine stack metrics match. Eight focused
checks, the timed CPU oracle and **1022/1022** iteration checks passed.
The ROM inherits the **18/18** chess result. Evidence: `candidate-filter-428/`.

### Follow-up 429: suspended mobility context

Conversion **172** replaces the context exchange in `ui_mobility_swap` with
bounded C26 buffer views. The linker owns the mapper addresses, and explicit
zero-page exports of bare label aliases retain their relocatable placement.
The two contiguous ranges and both alias addresses remain pinned by the build.

The 78-byte routine, all layouts, 126 RIOT bytes and nine stack metrics match
sweep 428. The 38 differing ROM bytes are all inside `ui_mobility_swap`. The
768-case CPU oracle matches registers, flags, stack and data, and measures
37/304/318 cycles instead of 41/308/322. Eight focused checks,
**760/760** compiler, **208/208** chess and **55/55** e2e iteration checks
passed. The changed ROM passes **18/18** chess checks. Evidence:
`mobility-context-429/`.

### Follow-up 430: physical rules dispatch

Conversion **173** replaces the physical-board dispatch in `ui_rules_physical`.
A paired shared-`BIT` guard now branches its second flag directly to a
same-region void tail, while the ordinary single-guard path keeps its explicit
local transfer. The proof rejects arguments, non-void or inline callees and
targets reaching raw assembly; it adds no call-graph edge or linker marker.

The unchanged 23-byte routine and canonical ROM match sweep 429. Bank 7 keeps
1711 used and 209 free bytes; 126 RIOT bytes and all nine stack metrics match.
The focused paired-guard test passes, as do **761/761** compiler, **208/208**
chess and **55/55** e2e iteration checks. The identical ROM inherits the
**18/18** chess result. `attacks.c26` is now assembly-free. Evidence:
`rules-physical-430/`.

### Follow-up 431: mobility status dispatch

Conversion **174** replaces `ui_mobility`'s status probe and its three remaining
local assembly handoffs. `computer.c26` is now assembly-free. The shared tail
proof memoizes visited functions so a large acyclic call graph cannot exhaust
its budget and report a false assembly barrier. A single byte guard with a void
call and return now transfers directly to the same-region tail; targets with
raw assembly retain the ordinary checked call path.

The routine shrinks from 340 to 326 bytes. Bank 0 drops 14 bytes, while 126 RIOT
bytes and all nine stack metrics remain unchanged. The exact 326-byte pin and
the 59-source assembly allowlist were tightened to the verified layout.
Focused compiler checks pass, as do **762/762** compiler, **208/208** chess and
**55/55** e2e iteration checks. The changed ROM passes **18/18** chess checks.
Evidence: `ui-mobility-431/`.

### Follow-up 432: geometry generator

Conversion **175** replaces the final assembly block in `ai_generate`.
General lowering now keeps an A-register value across C26 ALU operations,
compares A directly, uses X/Y increment/decrement, and accepts an X-indexed
direct array load. A true-edge branch helper removes the branch-over-jump
shape when the condition can branch directly. A peephole also removes reloads
of compiler-owned inline locals while their N/Z result is dead.

`ai_control` shrinks from 672 to 667 bytes; bank 2 drops from 1910 to 1905 used
bytes. `ui_apply_move` shrinks from 533 to 531 bytes and `ui_rules_step` from
793 to 789 bytes from the same general lowering. RIOT RAM remains 126 bytes and
all nine stack metrics are unchanged. Focused compiler checks and
**763/763** compiler, **208/208** chess and **55/55** e2e iteration checks pass.
The changed ROM passes **18/18** chess checks, including the timed geometry
oracle. `generate.c26` is now assembly-free and the reviewed allowlist covers
58 sources. Evidence: `ai-generate-432/`.

### Follow-up 433: leaf evaluation

Conversion **176** replaces the final assembly block in `ai_evaluate`. The
material, center and development sequence now uses direct A-register loads
from X/Y-indexed arrays, A-register shifts, and the existing byte ALU and
compare lowering without materializing intermediate bytes.

The routine grows from 250 to 257 bytes. Bank 5 rises from 1865 to 1872 used
bytes, leaving 48 free at this step; 126 RIOT bytes and all nine stack metrics
are unchanged. The focused compiler check passes, as do **763/763** compiler,
**208/208** chess and **55/55** e2e iteration checks. The changed ROM passes
**18/18** chess checks. `evaluate.c26` is now assembly-free and the reviewed
allowlist covers 57 sources. The final release ROM built from tag
`2026-12-19-catch-twentytwo` uses 1870 bytes in bank 5 with 50 free
(`vcs_chess.3e.bin`, 16384 bytes, SHA-256
`6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`).
Evidence: `ai-evaluate-433/`.

### Current validation policy

Per the user's updated policy, retain focused checks and
`make iteration TEST_JOBS=4` for each conversion, plus bank/stack/layout checks
and an exact comparison of the resulting `vcs_chess.3e.bin` against the previous
checkpoint. Run broader chess validation only when those ROM bytes differ.
A byte-identical conversion may be accepted after the short gate if its baseline
is already accepted; it inherits any outstanding broader-validation requirement
of a changed-ROM baseline. Previously launched broader runs continue. No checks,
timeouts, raster references or budgets are weakened by this policy.

Block 30 is the **accepted 41st conversion** (follow-up 206).
The clarified policy permits symbolic RAM relocation and does not require
`.same`/`.cross` constraints in off-beam code. Existing frame deadlines, mapper
safety, gameplay checks and stack limits still apply. No new page-constraint
feature or pointer-storage contract is needed for this conversion.

The user requested committing all current work and merging it into local
`chess` after the five reported suite failures were reproduced and fixed.
The final short gate passes **924/924** and the targeted failure/regression
selection passes **8/8**. Broader chess validation has completed **16/16 passed**,
including production gameplay, exact louvre pixels, TIA profiles and every UI
scenario. Its exit status is zero in `store-tail-206/chess-final.exit`; all
summaries were inspected. Block 30 is included in commit `8b4ea186`, merged
into local `chess`. The portable compiler-default change is committed and
merged as `09b83ae3`. No full repository-suite or physical-console
certification is claimed. Follow-up 208 accepts block 31 after its byte-identical
ROM/layout/stack comparisons and **924/924** short-gate checks passed.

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
The sweep is not complete. Six accepted blocks remove 64 assembly statements
(59 executable instructions and five labels);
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
log/status files. That run completed with **6 passed, 1 failed** (exit 1,
signal 0). The TIA fixture stopped before emulation because its source matcher
did not permit the new migration comment after `ui_king_ink()`. Batch 002 fixes
only that comment boundary; the required assembly sequence is unchanged.
No full suite has run on these sweep batches yet.

## Batch 002 checkpoint

47 more original blocks visited: **8 converted, 39 problematic**. Cumulative
inventory: **14 converted, 87 problematic, 75 unvisited**. All counted off-beam
blocks in `renderer.c26` and `kings.c26` have now been tried. The sweep remains
incomplete. The two batches remove 102 handwritten assembly statements
(94 executable instructions and eight labels),
plus one assembler equate replaced by a zero-storage C26 hardware declaration.

| ID | Trial | Assembled footprint |
| --- | --- | --- |
| `renderer.c26:select_rom:2` | 044 | 5 -> 5 bytes |
| `renderer.c26:ir_setup_write:15` | 045 | 80 -> 80 bytes |
| `renderer.c26:ui_store:28` | 046 | 107 -> 107 bytes |
| `search.c26:ui_random:49` | 068 | 10 -> 10 bytes |
| `search.c26:ai_random_choice:50` | 069 | 68 -> 68 bytes |
| `search.c26:ai_random_choice:51` | 070 | 68 -> 68 bytes |
| `search.c26:ai_random_choice:53` | 072 | 68 -> 68 bytes |
| `search.c26:ai_random_exhausted:55` | 073 | 32 -> 32 bytes |

Each accepted trial independently reproduced the baseline ROM. The combined
`asm-sweep-batch-002/vcs_chess.3e.bin` is also byte-identical, and all 112 routine
sections retain their exact baseline sizes. No compiler changes or executable
assembly additions were used. The independent literal-reference RAM/mapper test
retains its 26-definition assertion, pins the C26 ROM selector to hardware $3f,
and uses a separately declared literal-address object for reference C26 stores;
assembly consumers still expand to literal operands.

Rejected trials 047-067, 071, and 074-079 are retained beside batch 001 evidence.
Their per-block comments distinguish measured growth, bank capacity failure and
assembler-only symbol visibility errors. Trial 066 couples all eight affected
king-status/ink ABI and renderer-caller blocks, using C26 value returns rather
than introducing assembly flag workarounds; the resulting build exceeds bank7
capacity. Original carry/Y contracts remain untouched in production.

Batch 002 focused validation uses separately named
`asm-sweep-batch-002-focused` log/status files; it is not a full-suite run.

## Batch 003 checkpoint

25 more original blocks visited: **1 converted, 24 problematic**. Cumulative
inventory: **15 converted, 111 problematic, 50 unvisited**. The sweep is not
complete. The retained packed-piece write (`search.c26:ai_put:21`, trial 083)
remains exactly 45 bytes and independently reproduced the baseline ROM.

Trials 080-082, 084-085, and 087-090 exceed bank capacity. Coupled special-move
geometry trial 086 grows `ai_make` from 381 to 392 bytes. Trial 091 cannot emit
the byte-address context table as C26 constant link-time initializers. Original
mapper, stack, score, special-move and table implementations remain intact.

The 15 conversions remove **113 executable instructions and ten labels**, plus
one separate zero-byte equate. Earlier batch counts described inventory
statements as instructions; the distinction is corrected above. No size or ROM
comparison relied on those source counts: all acceptance decisions use actual
assembled sizes and complete ROM comparisons.

The combined playable build is `asm-sweep-batch-003/vcs_chess.3e.bin` under the
same evidence root. It is byte-identical to the baseline, and all 112 routine
sections retain their exact baseline sizes. Marker coverage and the reviewed
assembly allowlist pass. Batch 002's isolated nine-test supervised run remains
separate from this source checkpoint; it cannot certify batch 003's sources.

## Batch 004 checkpoint

19 more original blocks visited, all **problematic**; none of their production
assembly was replaced. Cumulative inventory: **15 converted, 130 problematic,
31 unvisited**. Trials 092-110 cover the generated opening routines, frame clock,
time bridges, reversal history, mobility exchange, all navigation blocks and UI
metadata/music. Remaining unvisited blocks are confined to `search.c26`,
`rules.c26`, and `generate.c26`.

Measured growth: opening seed 16 -> 19 bytes (092), ordinary cursor step
79 -> 149 bytes (102), and navigation projection 229 -> 278 bytes (108).
Other executable candidates fail bank capacity, except end-music selection
(110), which exceeds the RIOT activation overlay. Removing the zero-byte
assembler alias definitions (109) leaves unresolved names despite the existing
C26 aliases, so those definitions are retained and explicitly classified.
Opening status comments are kept in both generated output and its generator.

This batch changes comments only. It does not add a validation-pass claim to the
pending isolated batch 002 run or to batch 003's byte/size evidence.

## Batch 005: visitation completed

The final 31 original blocks were tried: **1 converted, 30 problematic**.
Accepted `rules.c26:ui_rules_hover:6` (118) preserves its containing routine's
117-byte footprint and independently reproduces the complete baseline ROM.
The dispatch continues to route manual/search fixtures through full validation.

| Trials | Result |
| --- | --- |
| 111-112 | C26 cannot take the linker-owned swapram object's address for bank selection |
| 113-114 | root/history writes exceed bank7 capacity; original tail contracts retained |
| 115 | coupled child/history/context bridges cannot address the function-backed field table from C26 |
| 116-117 | special-move validation exceeds bank6; rights loop exceeds bank7 placement capacity |
| 119-120 | ownership/hover-loop candidates grow hover 117 -> 138 / 132 bytes |
| 121-122 | castle/virtual overlays grow fetch 223 -> 229 / 252 bytes |
| 123-124 | geometry and coupled full rules state-machine candidates exceed bank6 capacity |
| 125-126 | sorted enumeration and candidate prefilter exceed bank2 capacity |

Large isolated candidates 123-126 retain the original text inside a disabled
reference comment; only their replacement C26 is compiled. No executable
assembly is added as a workaround. Duplicate inline local names encountered in
116/125 were made unique before their final capacity measurements.

Batch 002's supervised focused validation completed **9/9 passed**, exit 0,
signal 0, in 1446.53 seconds. Both its JSON status and log summary were inspected.
This is not a full-suite pass and does not certify later source changes.
The final combined playable build is `asm-sweep-complete/vcs_chess.3e.bin` under
the evidence root. Full-suite certification is still required before merging.
The final ROM is byte-identical to the marked baseline and all 112 emitted
routine sections retain exact baseline sizes. Marker coverage, reviewed
assembly inventory, and whitespace checks pass. Final supervised full-suite
evidence uses `asm-sweep-complete-full.{json,log}`; its result must be checked
separately and is not implied by these build checks.

## Repository-check fixes and fresh certification

The first completed-sweep full-suite attempt was interrupted by SIGTERM after
1228 reported results, including a source-hygiene failure. Its separate manual
continuation ran the remaining 213 tests: 212 passed and branding failed.
Combined coverage was 1439 passed and two failed, not an uninterrupted pass.

The documentation now carries the required VCSC banner and explicit CC0 notice.
Source hygiene explicitly classifies the migration-marker audit as a public
source metadata check, like the existing artwork/navigation audits, not an
exact compiler golden driver. The audit's complete 176-ID assertion remains
unchanged, as does the ban on golden drivers consuming editable examples.

The corrected supervised repository checks passed 4/4 (hygiene, branding,
migration coverage, assembly allowlist), exit 0 and signal 0; evidence is
`asm-sweep-repo-checks-fixed.{json,log}`. Fresh full-suite certification uses
`asm-sweep-fixed-full.{json,log}` and must be inspected independently. No merge
or push is authorized by these checks.

## Follow-up 127: thinking preparation

`renderer.c26:ui_thinking_prepare:45` is now C26, replacing the previously
problematic 063 trial. Its 60-byte C26 output had one unnecessary two-byte
`LDA ui_rng` between storing the updated LFSR byte and masking it for COLUBK.
The compiler now reuses the byte still in A for an immediately adjacent
`destination := state & constant` following its recognized shift/XOR update.
Only side-effect-free ordinary-memory sources qualify; absolute hardware,
indirect/indexed storage, swapram, BCD, and side-effecting reads keep normal
lowering. The destination is fully preflighted before any instruction is emitted.
No accumulator fact crosses an intervening statement, call, or opaque-assembly barrier.

Both the original assembly and converted source were built with the same
updated compiler: **58 -> 58 bytes**, byte-identical complete ROM. Evidence is
`thinking-prepare-assembly-baseline/` and `thinking-prepare-c26/` under the same
evidence root. Graphics clears retain their original order and exact machine
instructions. No executable assembly was added to production.

Dedicated code-generation tests pin accumulator reuse, register barriers, and
hardware rereads. An exhaustive executable oracle checks all 256 input bytes,
including the stored state, masked output, destination aliasing, commuted mask,
and a side-effecting postfix read. These focused checks do not establish a
fresh uninterrupted full-suite pass for the compiler change.
The supervised focused run passed **10/10**, exit 0 and signal 0, including
repository hygiene/branding and migration/assembly inventory; both its status
JSON and log summary were inspected (`thinking-prepare-focused.{json,log}`).
All 112 emitted routine sections retain their exact same-toolchain baseline
sizes. Full-suite validation uses `thinking-prepare-full.{json,log}` and is a
separate result, not implied by the focused pass. That uninterrupted supervised
run subsequently passed **1,445/1,445**, exit 0 and signal 0, in 3,587.38 seconds;
both JSON status and log summary were inspected. The validated commit
`f7c35b33` was fast-forwarded into local `chess` before follow-up 128.

## Follow-up 128: reservoir rejection guard

`search.c26:ai_random_choice:52` is now C26. The historical 071 trial grew
68 -> 72 bytes; the current pre-change compiler produces 69 bytes, with one
duplicated early RTS. A general peephole rewrite inverts the branch over that
RTS and targets the nearby compiler-generated final RTS instead. It proves
relative reach conservatively, counting potentially expanded branches and
the fixed three-byte `.banktarget` descriptor. Unknown layout directives,
inline assembly and DRA stop the proof; referenced early-return labels and
reset tails retain their original behavior. No call or bank bridge changes.

Same-updated-compiler assembly/C26 builds are **68 -> 68 bytes** with identical
complete ROMs and exact sizes for all 112 emitted routine sections. Evidence:
`reservoir-guard-assembly-baseline/`, `reservoir-guard-c26/`, and the pre-change
`reservoir-guard-before-compiler/` under the existing evidence root.
The rejection still yields without consuming the sampled value or advancing
the candidate, preserving unbiased reservoir selection and stack bounds.

Code-generation and peephole tests cover sharing, signed reach boundaries,
bank descriptors, unknown directives, opaque assembly, DRA, referenced labels
and reset tails. An executable oracle checks all 65,536 threshold/sample pairs.
The supervised focused run passed **7/7**, exit 0 and signal 0; both status
and log summary were inspected (`reservoir-guard-focused.{json,log}`).
Fresh full-suite validation for this compiler change remains pending, recorded
separately in `reservoir-guard-full.{json,log}`.
That run was interrupted after 1,234 passes. The user-authorized continuation
completed all remaining 213 tests: 212 passed and `vcs_chess_ui.pl` failed its
stale exact 195-byte `poll_level` size assertion. Combined recorded coverage
is **1,446 passed / one failed**, not a passing full-suite certification.
The UI driver had completed its gameplay/native-raster cases before reaching
the size assertion. Byte inspection shows the shared-return rewrite removes
only the notice guard's duplicate RTS (195 -> 194 bytes). The corrected test
requires exactly 194 bytes plus an independent 14-byte instruction oracle for
the notice return and random-step gate; no raster references are changed.
The corrected postconditions pass against the retained UI artifacts. Fresh
execution of the corrected UI driver is tracked separately, not relabeled
as part of the original continuation (`reservoir-guard-remaining.{json,log}`).
That fresh corrected UI-driver run subsequently passed **1/1**, exit 0 and
signal 0, in 1,145.24 seconds on `8ee1f176`. Both the supervisor JSON and log
summary were inspected (`fixed-bank-corrected-ui.{json,log}`). This resolves
the recorded failure with a separately verified corrected test; it does not
turn the interrupted original run into an uninterrupted full-suite pass or
establish a full-suite pass for all later source changes.

## Follow-up 129: search-entry readiness guard

`computer.c26:ui_computer:5` is now C26. The initial trial reproduced the
historical growth **246 -> 252 bytes**. The compiler now emits a direct true
branch for a memory-masked byte comparison at the left of `||`, eliminating
the generic short-circuit jump bridge. The byte-guard classifier accepts an
ordinary directly addressed unsigned-byte mask operand without runtime address
setup, with semantic read metadata retained. Hardware/ref mask operands,
BCD/signed values and side effects retain normal lowering. Existing scalar
and constant-mask OR paths remain unchanged. RHS evaluation stays short-circuited.

The routine is **246 -> 246 bytes** with the same updated compiler, and the
entire ROM is byte-identical both to its assembly counterpart and to the
pre-change build. Evidence: `entry-guard-baseline/`, `entry-guard-first/`,
`entry-guard-final-baseline/` and `entry-guard-final/` under the existing root.
No bank bridge, pause, stack, search budget or graphics sequence changes.

The executable oracle checks every dirty/selected byte pair, every EP byte
with drained state, short-circuit RHS call counts, and postfix mask side
effects. A code-generation test pins the direct branch and forbids the old
jump bridge. This work uses a separate worktree while follow-up 128's full
suite runs on unchanged sources; no concurrent full suite is started here.
Fresh full-suite certification for follow-up 129 remains pending.
The supervised focused run passed **11/11**, exit 0 and signal 0; status JSON
and log summary were both inspected (`entry-guard-focused.{json,log}`). All
112 emitted routine sections retain exact same-toolchain baseline sizes.

## Fixed-bank initialization call cleanup

The legacy single-line `asm jsr ai_reversal_clear` in `ui_initialize` is now
`ai_reversal_clear();`. This call was outside the counted 176-block scope, so
the **19 converted / 157 problematic** tally is unchanged. Existing linker
relaxation already proves fixed-window visibility and caller-bank restoration
and removes the C26 descriptor payload, leaving the original direct JSR.
No compiler/linker change is needed. Bypassing this proof in the compiler based
only on fixed visibility would be unsafe for helpers that change the lower map.

The complete ROM is byte-identical to the original build, and `ui_initialize`
remains 84 bytes. Evidence: `fixed-bank-existing-c26/` compared with
`entry-guard-final/` under the existing evidence root. All production compiler
and linker sources are unchanged for this cleanup. Fixed-window regressions
now cover C26 neutral/restoring calls and a mapping-changing helper whose
bridge must remain, across 3F/3E/3EX, with simulator return-path witnesses.
The supervised final focused run passed **5/5**, exit 0 and signal 0; status
and log summary were inspected (`fixed-bank-call-final-focused.{json,log}`).
The execution witness also checks restoration of the CPU stack pointer. This
is focused validation, not a new full-suite certification of the parent work.

## Follow-up 130: setup-count guard

`renderer.c26:ir_start_setup:19` is now C26. The first trial still overflowed
bank5: the existing comparison lowerer excluded const arrays and used generic
pointer/expression scratch for a table-versus-byte comparison. The compiler
now allows a directly allocated unsigned-byte array load to compare against
an ordinary directly addressed unsigned byte without materializing scratch.
The existing array load lowerer owns X/Y selection and preserves live X-loop
counters. Pointer/ref arrays, hardware RHS reads, signed/BCD bytes, side effects
and explicitly wide indices keep their normal paths. A byte-index proof avoids
narrowing explicitly wide arithmetic merely to obtain indexed addressing.

The source spells the equality comparison with the table first, so the existing
direct load path can consume its result in A. The two legacy single-line rank
INC/DEC operations in this routine are also C26, permitting the rejection guard
to share the final RTS without an opaque-assembly boundary. Those two operations
were outside the counted 176-block inventory and retain identical instructions.

Same-updated-compiler comparison: **46 -> 46 bytes**, and all **112 routine
sections retain exact sizes**. The updated compiler leaves the original-assembly
ROM unchanged. The conversion changes only five ROM bytes: `LDA cell; CMP table,X`
becomes `LDA table,X; CMP cell`. Instruction widths and combined cycle counts
(including indexed page-cross penalties) are equal. Equality controls the same
branch; on the continuing equal path A and carry also match. The only caller is
C26 `startup_work`, which consumes no returned register/flags on rejection.
There is no bank/stack, search-budget, pause, graphics-clear or raster change.

Evidence under the existing root: `setup-count-assembly-baseline/`, the failed
`setup-count-first.log`, `setup-count-final-baseline/`, and `setup-count-final/`.
The codegen fixture forbids scratch; an executable oracle checks all 65,536
rank/sample pairs across all six comparison operators, explicit wide indexing
and postfix side effects. Native/full-suite validation remains pending and is
recorded separately in `setup-count-full.{json,log}`.
The supervised focused run passed **10/10**, exit 0 and signal 0; both status
JSON and log summary were inspected (`setup-count-focused.{json,log}`).

## Follow-up 131: bounded startup-copy loop

`renderer.c26:ir_start_copy:20` is now C26, including its two legacy external
labels (outside the counted braced-block inventory). The source performs at
most two copy operations per call, checks row completion before decrementing
the shared byte counter, and sets cell/phase only on completion, just as before.
The first C26 trial still exceeded bank4 capacity. An adjacent table-versus-
extracted-byte comparison now reads the selected byte of an ordinary unsigned
2-4-byte object directly for `(uint8_t)(word >> 8*k)`. Only direct RAM/ROM storage
qualifies; hardware/ref/indirect storage, signed/BCD types, non-byte shifts and
side-effecting operands keep normal evaluation. Semantic read metadata remains.

Moving the decrement into the loop condition avoids a redundant reload. The
compiler also emits the existing valued INC/DEC truth-test lowering directly
to a do-loop head. This removes the unnecessary branch/JMP bridge even when
bank-call descriptor directives prevent the ordinary peephole inversion. Prefix
uses the updated byte's flags; postfix retains the original value for its test.
Break/continue still use the original end/condition labels.

Same-updated-compiler builds give **42 -> 39 bytes**; the other **111 routines
retain exact sizes**, with no growth anywhere. The updated compiler leaves
the original-assembly ROM unchanged. The conversion is not byte-identical:
equality operands are reversed and completion/return blocks are rearranged.
The loop backedge remains bounded and neither copy call, mapper bridge nor
stack depth changes. Completion returns one conditional-branch cycle sooner;
incomplete paths do not add copy work or consume search time. Native frame and
splash timing remain subject to the unchanged video tests, not a claimed pass.

Evidence under the existing root: `copy-loop-original-baseline/`, failed
`copy-loop-first.log`, `copy-loop-final-assembly-baseline/`, and
`copy-loop-direct-final/`. Codegen pins selected-byte reads and direct loop
backedges, with a separate hardware-read fallback fixture. The executable
state oracle checks all 65,536 rank/high-byte pairs, including the neighboring
counter byte, retained low byte, completion state, two-copy limit and wrap.
Another executable oracle exhausts all initial counters for prefix/postfix
INC/DEC and verifies break/continue behavior. Follow-up 130's full suite remains
on unchanged sources in its separate worktree; no concurrent full suite for
131 is launched. Fresh full-suite/native certification for 131 is pending.
The supervised focused run passed **12/12**, exit 0 and signal 0; status JSON
and log summary were both inspected (`copy-loop-focused.{json,log}`). The final
unsigned-type preflight build in `copy-loop-verified-final/` matches the
measured 39-byte candidate ROM exactly.

## Long-run execution finding

Follow-up 130's full run was interrupted after **1,238/1,451 reported passes**
(`setup-count-full.{json,log}`). The supervisor recorded incoming TERM, then
forwarded it to the runner; this was not a per-test timeout or a suite timeout
in `test.pl`/`supervise.pl`. Inspection of the installed OpenCode binary found
the location-activity service's default 60-minute inactivity lifetime and
one-minute sweep. The service log records eviction of
`/home/opencode/chess-setup-count-c26` at 2026-12-03 00:32:13.195 UTC; the
supervisor's termination record follows at 00:32:13.236 UTC. Moving the session
to another worktree did not preserve the old location merely because its
background test process was still running. Earlier service-restart explanations
were not established for this event.

Future full-suite certification should be launched from an independent external
terminal/job manager, not another location-owned OpenCode background shell.
No test timeouts, assertions or raster references are changed to address this.
The latest combined compiler/conversion work still needs fresh full-suite/native
certification on unchanged sources; partial earlier coverage is not relabeled.

## Follow-up 132: startup work guard

`renderer.c26:startup_work:16` is now C26. Two explicit early-return guards
preserve short-circuit RIOT access: rank 18 returns without reading INTIM;
all other ranks read INTIM once and return below 35. Only the ready path
increments the work-unit byte, including its original wraparound behavior.
The subsequent 54-unit splash accounting, phase dispatch, and remaining
assembly blocks are unchanged. No compiler change is required.

The first combined `rank == 18 || INTIM < 35` candidate still grew the
containing routine **139 -> 148 bytes** and was rejected. The separate guards
use the existing bounded shared-return lowering and reproduce the original
16-byte entry sequence exactly. Accepted same-compiler comparison:
**139 -> 139 bytes**, all **112 routine sizes unchanged**, and a byte-identical
16,384-byte ROM (SHA-256
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`).
This removes eight executable assembly instructions and two labels, without
changing timing, bank mapping, stack depth, search budgets, graphics clearing,
or the post-move pause. Stable original IDs still total 176.

Evidence under `/home/opencode/chess-c26-conversion/`:
`startup-guard-assembly-baseline/`, rejected `startup-guard-first/`, accepted
`startup-guard-split/`, their build logs, and `startup-guard-comparison.txt`.
The new production-ROM regression pins the entry bytes independently and
executes them for all 65,536 rank/timer pairs with both 0 and 255 pending
counts, plus all 256 pending counts on a ready path. It checks return gating,
RIOT read count, and increment wrap. The UI oracle also pins the containing
routine to exactly 139 bytes; no raster references or assertions are relaxed.

The supervised focused run (`startup-guard-focused.{json,log}`) is
**incomplete**, not a passing suite: the launching shell tool's 120-second
limit sent TERM after six reported passes (formatting, assembly scanner,
allowlist, migration markers, RAM symbols, and kernel mnemonics). The completed
worker result for `vcs_chess_startup_guard.pl` was recovered separately as
`startup-guard-recovered-result.json` (pass, 36.82s); ordered reporting was
blocked behind the native TIA test. Thus seven focused checks have passing
evidence, but the native TIA check is unreported. No automatic retry, timeout
change, or new full-suite launch was performed.

Separately, the user's external-terminal full run on parent `af0908a2`
completed uninterrupted in 4,451.45s with **1,454 passed / one failed**,
exit 1 and signal 0 (`merged-af0908a2-full.{json,log}`). Its only failure was
the renderer's do/while layout, fixed in `af176c54` and passing its focused
recheck. This is prior-source evidence, not a full-suite pass for follow-up 132.

## Recheck 133: all remaining problematic blocks

Rebuilt saved C26 candidates for **all 154 currently problematic IDs**, using
the current, unchanged toolchain and source snapshot including follow-up 132.
The 104 sequential trials retain coupled label/register-contract groups rather
than attempting unsafe partial rewrites. Each ID appears in exactly one trial.
The per-ID disposition is [ASM_RECHECK_133.tsv](ASM_RECHECK_133.tsv): every
listed block is **still problematic**, and its original production assembly
and migration marker are retained unchanged.

Acceptance in this recheck is stricter than the historical no-growth rule:
require the complete ROM to be byte-identical, every emitted routine's address
and size unchanged, and all recorded stack bounds unchanged. Source locations,
comments and generated local-label names are not executable-code differences.
No compiler, assembler, linker or runtime change was made during the sweep;
toolchain hashes were recorded and checked again at completion.

**No new conversions were accepted.** Of 104 trials, 27 built but changed the
ROM; 77 failed bank/activation capacity, C26 visibility/link-time addressing,
assembler alias resolution, or a kernel-generator assertion. A failed build
has no claimed final ROM/routine size. The mapper-alias trials 111/112 stop at
the independent kernel generator; that assertion was not weakened to continue.
The trials assess these concrete translations, not every possible C26 spelling.
Final tally remains **22 converted / 154 problematic / zero unvisited**, out
of the independent 176-ID inventory.

Evidence: `/home/opencode/chess-c26-conversion/problematic-recheck-133/` contains
the frozen `initial-source/`, `baseline-build/`, every trial's isolated source,
build outputs/log, `plan.json`, `preflight.json`, `results.json`, `toolchain.json`,
and `complete.json`. All 104 trials completed without an interruption or retry.
`combined-source/`, `combined-build/`, and `combined-summary.json` confirm the
retained production ROM remains byte-identical (SHA-256
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`).
The new sweep is conversion/build evidence, not a fresh full-suite/native pass.
Post-sweep metadata checks passed **4/4**, exit 0 and signal 0, in 8.06s
(`metadata-checks.{json,log}` in that evidence directory). They cover formatting,
the assembly scanner, reviewed allowlist, and 176-ID migration markers. A
separate ledger audit matched all 154 unique IDs to the recorded trial results
and verified production C26 sources and toolchain binaries stayed unchanged
throughout this recheck.

## Follow-up 134: root search bounds

`search.c26:ui_search_begin:11` is now C26: `operand := 35535;` and
`write_port := 30001;` replace eight assembly instructions. The recheck-133
trial grew the containing routine **99 -> 107 bytes**: the integer destination
was direct, but the pointer assignment materialized two scratch bytes and
copied them back into the destination.

The constant-store compiler helper incorrectly tested a pointer constant
against its pointee's integer range (`uint8_t` here), not the pointer object's
storage width. It now recognizes nonnegative, width-fitting integer constants
for ordinary directly addressed pointer objects and encodes binary address
bytes using the machine's pointer type. Existing semantic writes, writability
checks and pointer-access conversion checks remain in their original order.
Ref/hardware/indirect destinations and negative/out-of-range constants retain
their existing paths; valued/chained assignments retain their result-preserving
lowering. This is a general compiler change, not a chess-specific emitter or
new production assembly workaround.

Same-updated-compiler comparison: **99 -> 99 bytes**, byte-identical complete
ROM. All **112 routine addresses/sizes** and all nine recorded stack metrics
are unchanged. The updated compiler also leaves the original-assembly ROM
byte-identical to the frozen recheck-133 baseline. All three ROMs have SHA-256
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
Thus instruction ordering, A/flags at the following assembly boundary, mapper
bridges, search budgets, pause logic and raster behavior are unchanged.

Evidence under `/home/opencode/chess-c26-conversion/`:
`root-bounds-134-updated-assembly/`, `root-bounds-134-candidate/`, their logs,
and `root-bounds-134-comparison.json`. The prior failing C26 translation remains
in `problematic-recheck-133/008-root-bounds-{source,build}` with its original
log/result. Recheck 133's ledger is historical; this later tool change accepts
one of its listed IDs. Current tally: **23 converted / 153 problematic**.

New codegen fixtures pin scratch-free pointer stores (byte/signed/wide/BCD pointees,
pointer-to-pointer and offset struct fields), preserve write-only hardware
stores without readback, and preserve the existing out-of-range diagnostic.
An executable regression covers null/high-bit/max addresses, negative values,
explicit narrowing, static and member destinations, ref/indirect writes,
side-effect counts, and valued/chained assignment results. Fixture development
corrected unsupported test lvalue spellings and an incorrect assumption that an
oversized pointer literal wraps; the existing compiler correctly rejects it.
No language acceptance or diagnostic was weakened to accommodate those tests.
Final supervised focused validation is recorded separately in
`root-bounds-134-focused.{json,log}`. No fresh full-suite/native certification
is claimed for this compiler change.
The focused run passed **19/19**, exit 0 and signal 0, in 58.53s. The two
pointer fixtures were subsequently extended to cover a BCD pointee (the pointer
address must still use binary encoding) and both passed their separate fresh
recheck, `root-bounds-134-bcd-pointee.{json,log}`. Both runs' final summaries
and status JSON were inspected. No compiler/production source changed between
these validation runs; the later two-case run covers the final fixture text.

The user's external-terminal full suite completed uninterrupted on this source
checkpoint: **1,460 passed / one failed / 1,461 total**, exit 1, signal 0,
in 4,659.83s (`root-bounds-134-full.{json,log}`). Both the final log summary
and status JSON were inspected. The sole failure is `source_tree_hygiene.pl`:
`ASM_RECHECK_133.tsv` does not have the checker's exact explicit CC0 notice.
The user requested merging without addressing that notice. All other reported
tests, including native UI/video coverage, passed; this remains a completed
failing suite, not a 1,461/1,461 pass. This record does not certify later changes.

## Follow-up 135: setup write-port copy

`renderer.c26:ir_setup_write:13` is now `write_port := operand;`. Only the
first of this routine's two pointer-copy blocks is converted; block 14 remains
assembly for its own isolated trial. Four executable assembly instructions are
removed, with no labels removed. Current tally: **24 converted / 152 problematic**.

With the parent toolchain the C26 candidate now builds, but grows the routine
**80 -> 88 bytes**. It creates a two-byte scratch snapshot, then copies that
snapshot to the pointer: the existing same-type direct-copy shortcut compares
pointee `uint8_t` to source `uint16_t`, although both values occupy two bytes.
The historical bank-capacity failure remains historical evidence, not the
result claimed for this fresh first trial.

A general compiler path now copies an equal-width unsigned binary integer
directly into an ordinary pointer object. Both operands must have fixed direct
storage, without refs, hardware bindings, swapram, bitfields, runtime addressing
or side effects. Signed, BCD, differently sized and computed sources retain
the established paths. Existing writability and pointer-access validation still
precede the optimization; source-read metadata is emitted by the existing
lvalue copier. Low-byte-first copying is rejected when the destination overlaps
and would clobber an unread source byte. Identical ranges and overlap in the
safe direction retain correct byte order. Valued/chained assignments keep their
existing result-preserving lowering. No new executable assembly is introduced.

Same-updated-compiler comparison: **80 -> 80 bytes**, complete byte-identical
ROM; all **112 routine addresses/sizes** and nine recorded stack metrics are
unchanged. The updated compiler also preserves the original assembly ROM
exactly. All three ROMs have SHA-256
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
There is no mapper, return/register/flag, cycle-count, stack, search-budget,
graphics-clear or post-human-move pause change.

Evidence under `/home/opencode/chess-c26-conversion/`:
`pointer-copy-135-original-assembly/`, the rejected `pointer-copy-135-first/`,
`pointer-copy-135-updated-assembly/`, `pointer-copy-135-candidate/`, their logs,
and `pointer-copy-135-comparison.json`. The codegen regression pins direct
low/high loads/stores for a scalar and offset struct fields with no scratch.
The fallback regression pins hardware and packed-BCD sources to their existing
snapshot paths. The executable oracle checks all 65,536 address values for
byte, signed-byte and BCD pointees, plus static storage, hazardous/safe/exact
overlaps, narrowing, signed sources, refs, calls, postfix source/index effects,
and valued/chained results.

Focused validation is recorded separately in `pointer-copy-135-focused.{json,log}`.
The parent's external full-suite evidence does not certify this compiler change;
fresh full-suite/native validation remains pending. The user-requested CC0-notice
exception from the parent merge is not changed here.
The supervised focused run passed **23/23**, exit 0 and signal 0, in 48.86s;
its final summary and status JSON were inspected. After a whitespace-only
compiler indentation cleanup, a fresh `-Werror` build and final preflight ROM
build (`pointer-copy-135-final-preflight/`) retained exact ROM identity. The
three new regressions also passed their fresh final-oracle run, exit 0 and
signal 0 (`pointer-copy-135-final-oracles.{json,log}`, inspected summary/status).

### Follow-up 135 iteration gate and shorter validation policy

The new `make iteration TEST_JOBS=4` gate runs all compile-phase checks, all
runnable C26 simulator e2e cases, and the assembler/linker/scratch and selected
chess CPU/metadata checks listed in `test/Makefile`. It does not replace full
certification. For each conversion, separately require same-compiler complete
ROM identity, unchanged routine layouts/sizes and stack metrics. Run affected
native checks if ROM bytes change; keep periodic full-suite coverage for batches
and general compiler changes. Prior native evidence remains scoped to its
original checkpoint. Full `make test` and all assertions/timeouts are unchanged.

The first iteration launch completed **650/650 compile checks** but failed
before e2e execution because the new target explicitly selected helper sources;
it is an incomplete gate, not a pass (`pointer-copy-135-iteration.{json,log}`).
The corrected target uses normal runnable-test discovery with `--simulator-only`
and a regression for its selection boundary. A fresh supervised run passed
**650 compile + 148 C26 e2e + 55 component/chess = 853 checks**, exit 0,
signal 0, in **190.32 seconds**. All three log summaries and the final JSON
were inspected (`pointer-copy-135-iteration-fixed.{json,log}` and
`pointer-copy-135-iteration-fixed-times.tsv`). The supervisor JSON retains only
the last phase's 55-check summary; the log and timing TSV retain all three.
The retained three-way ROM hashes were verified again before the next trial.
The known deferred full-tree CC0-notice failure is not covered by this gate.

## Follow-up 136: second setup write-port copy

`renderer.c26:ir_setup_write:14` is now `write_port := operand;`. This isolated
trial converts only the second copy, using the compiler already accepted in
follow-up 135; no further compiler change is needed. Four more executable
assembly instructions are removed, with no labels removed.

Same-compiler assembly/C26 builds retain **80 -> 80 bytes** for `ir_setup_write`,
all **112 routine addresses/sizes**, all nine recorded stack metrics and a
byte-identical complete ROM. SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
Therefore instruction order, mapper/return behavior, graphics clearing, flags,
cycles, search budgets and the post-human-move pause are unchanged. The earlier
sweep's bank-overflow result remains historical; the fresh trial builds safely.
Current tally: **25 converted / 151 problematic / zero unvisited**.

Durable evidence under `/home/opencode/chess-c26-conversion/`:
`pointer-copy-136-assembly/`, `pointer-copy-136-candidate/`, their build logs and
`pointer-copy-136-comparison.json`. Fresh supervised iteration validation for
this new source checkpoint passed **650 compile + 148 C26 e2e + 55
component/chess = 853 checks**, exit 0, signal 0, in **187.28 seconds**
(`pointer-copy-136-iteration.{json,log}` and its `-times.tsv`). All three log
summaries and final status JSON were inspected; as above, the JSON summary
contains only the final phase, not the aggregate. No fresh full-suite/native
certification is claimed.

## Follow-up 137: startup byte increment remains assembly

Retested `renderer.c26:startup_work:17` in isolation on parent `3c04dae2`.
The block decrements `rank` and increments only the low byte of `offset`,
without carrying into its high byte. An ordinary `offset++` is not equivalent.
The direct `((uint8_t *)&offset)[0]++` and `(*(uint8_t *)&offset)++`
spellings are rejected by the current lvalue grammar (unexpected `[` and
`TYPENAME`, respectively). A legal local `uint8_t *offset_byte`, assigned
`(uint8_t *)&offset`, followed by `rank--; (*offset_byte)++;` fails bank7
page/alignment capacity at pinned component 158. There is no completed linked
routine size for that candidate; no hypothetical size is reported.

Original two-instruction assembly is retained. No compiler change is accepted,
and the tally remains **25 converted / 151 problematic / zero unvisited**.
This needs general address-provenance/direct-byte-update lowering (or separate
lvalue grammar work), not a widened increment or new production assembly.
Durable evidence under `/home/opencode/chess-c26-conversion/`:
`startup-byte-137-assembly/` and its build log, the three rejected candidate
logs (`startup-byte-137-first.log`, `startup-byte-137-deref.log`,
`startup-byte-137-pointer.log`), and `startup-byte-137-candidates.txt` with exact
replacement snippets. The parent iteration gate remains the last complete
gate; retained-source validation after restoring assembly is recorded separately.
After restoring the assembly, `startup-byte-137-retained/` rebuilt successfully
and its ROM compared byte-for-byte equal to `startup-byte-137-assembly/`.
The supervised four-check format/inventory/allowlist/migration run passed
**4/4**, exit 0 and signal 0 (`startup-byte-137-metadata.{json,log}`; summary
and status inspected). Only the rejection marker and this ledger differ from
the parent executable source; no new full or iteration-suite pass is claimed.

## Follow-up 138: cast-pointer lvalues and startup byte increment

The compiler now accepts cast-pointer dereferences as lvalues, including
`(*(uint8_t *)&offset)++;`. `renderer.c26:startup_work:17` becomes two C26
statements, `rank--;` and that byte-view increment. The emitted instructions
are exactly the old decrement and zero-page byte increment. No production
assembly is introduced. Current tally: **26 converted / 150 problematic**;
two more executable assembly instructions are removed, with no labels removed.

The parser adds a cast-pointer dereference alternative to `unary_lvalue`.
Explicit call precedence makes `*(T *)function()` dereference the call result;
Bison still requires zero shift/reduce and reduce/reduce conflicts. An ordinary
fixed-storage address-of/cast/dereference resolves as a typed view of the same
storage, retaining its symbol, byte offset, const/access restrictions and semantic
use metadata. Existing direct byte-inc/dec lowering then emits `INC`/`DEC` with
no pointer temporary or scratch. This applies to globals, locals and constant
subobject offsets, not specifically to chess or the name `offset`.

Other cast pointers retain expression-based address evaluation. Hardware,
split-address, ref, swapram, bitfield and runtime-indexed sources are not folded
into ordinary fixed storage. Dynamic read/modify/write paths snapshot their
computed address once for valued increments and compound assignments, so calls
and postfix pointer/index side effects are not repeated during writeback or
result readback. Cast temporaries carry the cast target's pointer access
qualifier instead of silently defaulting to read/write. Ordinary assignment
lowering is factored to allow a resolved target to be reused after snapshotting.

The executable regression checks low-byte increment/decrement for all 65,536
word values, all 256 high-byte wrap boundaries, pre/post results, assignments,
calls and pointer/index side effects, compound assignment results, struct byte
offsets, nested dereferences and ref parameters. Codegen oracles require direct
`DEC`/`INC` without scratch for ordinary storage and retain indirect loads/stores
for hardware. Negative cases cover const objects, const/writeonly pointees,
access recovery, non-pointer casts, split-address objects and swapram addresses.
The eleven focused fixtures passed before the final iteration gate.

Old-compiler assembly, updated-compiler assembly and updated-compiler C26 builds
are byte-identical. `startup_work` remains **139 -> 139 bytes**, all **112
routine addresses/sizes** and all nine recorded stack metrics are unchanged.
ROM SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
Mapper/return/register/flag behavior, graphics clearing, cycle counts, search
budgets and post-human-move pause are therefore unchanged in this ROM.

Durable evidence under `/home/opencode/chess-c26-conversion/`:
`startup-byte-137-assembly/` (old-tool baseline),
`startup-cast-138-final-assembly/`, `startup-cast-138-final-candidate/`, their
logs and `startup-cast-138-comparison.json`. Earlier exploratory builds are
retained separately. The fresh iteration gate is pending; this general compiler
change has no fresh full-suite/native certification. Earlier native evidence is
not relabeled as a new pass.
The first iteration gate (`startup-cast-138-iteration.{json,log}`) stopped after
the compile phase: **658 passed / two failed / 660 total**, make exit 2, signal
0, supervisor state incomplete. `blanket.c26` and `coverage.c26` require every
instrumented grammar rule to be exercised and lacked the new cast-dereference
alternative; a separate diagnostic identified exactly `COVERAGE MISSING 991`.
Both fixtures now include the new expression. Coverage enforcement is unchanged;
no e2e/component coverage is claimed for that stopped run. Corrected fresh gate
evidence uses `startup-cast-138-iteration-fixed` paths.
The corrected supervised iteration gate passed **660 compile + 149 C26 e2e +
55 component/chess = 864 checks**, exit 0, signal 0, in **242.79 seconds**.
All three final log summaries and the final JSON were inspected
(`startup-cast-138-iteration-fixed.{json,log}` and its `-times.tsv`). The JSON
summary contains the final 55-check phase, not the aggregate. This completes
the iteration gate, not full-suite/native certification. `git diff --check`
also passed.

## Follow-up 139: startup completion guard remains assembly

After merging follow-up 138 as `db6e3c33`, retested
`renderer.c26:startup_work:18` in isolation. Its assembly tests the high byte of
`offset` first, then the low byte against 9, then increments `rank` twice before
the completion tail. Two C26 early-return guards with the same test order fail
bank7 page/alignment capacity on the parent compiler. No completed linked size
is claimed for that candidate.

A trial general unsigned-integer byte-slice classifier eliminates scratch for
`(uint8_t)(offset >> 8)` and `(uint8_t)offset`. With that same trial compiler,
the original assembly remains **139 bytes** and byte-identical to the parent
ROM; the early-return candidate builds at **144 bytes**, and nested positive
guards wrapping the completion tail build at **147 bytes**. Both are rejected.
The nested generated assembly adds `CMP #0` and uses `BEQ true; JMP false`
for both guards. `compiler/emit.c` deliberately restricts branch/jump shortening
to pure compiler procedures; this routine still contains inline assembly.
That safety policy is not relaxed. Byte extraction alone is insufficient for
an unchanged conversion, so the experimental compiler change was removed in
full rather than retained without an accepted conversion and regression suite.

Original assembly remains, with only its rejection marker updated. Tally:
**26 converted / 150 problematic / zero unvisited**. No executable production
or compiler source change is retained. Durable evidence under
`/home/opencode/chess-c26-conversion/`: `startup-completion-139-assembly/`,
`startup-completion-139-guards.log`, `startup-completion-139-sliced-guards/`,
`startup-completion-139-nested/`, `startup-completion-139-experimental-assembly/`,
their build logs, `startup-completion-139-nested-source.s26`,
`startup-completion-139-rejected-byte-slice.patch`, and
`startup-completion-139-candidates.txt`. Restored-source iteration validation
is recorded separately; rejected candidates have no accepted-test claim.
After restoring the original compiler and assembly, the retained ROM rebuilt
successfully and compared byte-for-byte equal to the parent assembly baseline
(`startup-completion-139-retained/` and its build log). The fresh supervised
iteration gate passed **660 compile + 149 C26 e2e + 55 component/chess = 864
checks**, exit 0, signal 0, in **188.09 seconds**
(`startup-completion-139-iteration.{json,log}` and its `-times.tsv`). All three
log summaries and final status JSON were inspected. The JSON summary covers
only the last phase; the log/timing report retain all phases. This validates
the restored checkpoint, not either rejected candidate or a fresh native suite.

## Follow-up 140: compact byte-slice guards and startup completion

`renderer.c26:startup_work:18` is now two nested positive C26 guards:
`(uint8_t)(offset >> 8) == 0`, followed by `(uint8_t)offset == 9`, enclosing
the two rank increments and the existing completion tail. Source read order
and short-circuit behavior are unchanged. Seven executable assembly
instructions are removed; the legacy zero-byte `@startup_done` label remains.
Tally: **27 converted / 149 problematic / zero unvisited**.

A general compiler classifier recognizes unsigned-byte truncation of direct,
ordinary 16/24/32-bit unsigned binary integers, optionally shifted right by a
constant, in-range multiple of eight. It reads only the selected byte, including
fixed struct/array-element offsets and ordinary local storage. Signed, BCD,
hardware, ref, swapram, bitfield, runtime-indexed, const-storage and side-effecting
sources keep their established paths. Comparisons against an evaluated RHS also
keep the snapshot path so the source read precedes RHS address effects.

Equality/inequality of such a slice against an immediate now emits a conditional
branch directly; a zero comparison consumes Z from the actual byte load without
an extra CMP. The assembler already expands out-of-range conditional branches
to long form. A far-target executable fixture covers that behavior, including
inline assembly in the skipped body. **No mixed-assembly peephole policy is
relaxed, and `compiler/emit.c` is unchanged.** This producer-side lowering fixes
the new expression class rather than making older compiler/inline-assembly
regions eligible for cycle-changing transformations. Other guard patterns keep
their previous lowering, including the completion tail's existing rank test.

The near-target codegen oracle pins the original high-byte load/branch, then
low-byte load/CMP/branch, with no scratch or CMP-zero. An executable fixture
checks all 65,536 words against independently incremented byte counters, both
equality senses, non-byte-aligned and dynamic shift fallbacks, 24/32-bit slices,
signed fallback, ref access, valued source/index increments and RHS evaluation
order. Hardware retains both original word reads; BCD retains its existing
conversion diagnostic. The production startup oracle additionally pins the
actual 14-byte completion sequence, executes its ROM bytes for all 65,536 words,
and checks all 256 rank-wrap cases when the word is 9. Earlier rank/timer and
pending-wrap assertions remain intact.

Old-tool assembly, final updated-tool assembly and final updated-tool C26 ROMs
are identical; **139 -> 139 bytes** for `startup_work`, all **112 routine
addresses/sizes** and all nine recorded stack metrics unchanged. ROM SHA-256:
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
This preserves mapper/return/register/flag behavior, graphics clearing, cycles,
search budgets and the 30-frame post-human-move pause in the production ROM.

Durable evidence under `/home/opencode/chess-c26-conversion/`:
`startup-completion-139-assembly/` (old-tool baseline),
`startup-completion-140-final-assembly/`,
`startup-completion-140-final-candidate/`, their build logs,
`startup-completion-140-comparison.json`, and the `startup-completion-140-focused`
and `startup-completion-140-iteration` log/status families. The five new fixtures
passed an initial focused check; supervised production-oracle and full iteration
results are recorded below when complete. No fresh full-suite/native
certification is claimed for this compiler change.

The supervised six-case focused run passed **6/6**, exit 0, signal 0, in
31.77 seconds; its final summary and status JSON were inspected. The executable
fixture was then extended with automatic/static-local and constant-index array
slice checks; the forthcoming iteration gate covers that final fixture text.
The fresh supervised iteration gate passed **663 compile + 151 C26 e2e + 55
component/chess = 869 checks**, exit 0, signal 0, in **251.57 seconds**
(`startup-completion-140-iteration.{json,log}` and its `-times.tsv`). All three
log summaries and the final status JSON were inspected. The JSON summary
retains only the final 55-check phase; the log and timing report cover all
three phases. The final extended executable fixture is included in this pass.
`git diff --check` passed. This is iteration validation, not fresh full-suite
or native certification.

## Follow-up 141: row-index calculation and register handoff

`renderer.c26:ir_row_index:4` now initializes an automatic byte with
`ir_first[rank & 3] + cell`, then explicitly loads `$X` from that byte.
Seven assembly instructions are removed. Tally: **28 converted / 148
problematic / zero unvisited**. The original seven-instruction block remains
available in parent commit `7bb8f868` and the baseline generated assembly.

The first direct `$X := ir_first[rank & 3] + cell` trial was rejected by the
existing direct-register operand contract (`row-index-141-first.log`). A
separately assigned byte compiled but grew `ir_setup` **53 -> 56 bytes** and
`ir_copy` **95 -> 98 bytes**, changing the ROM (`row-index-141-local/`). An
initial forwarding experiment still retained those spills
(`row-index-141-forwarded/`); compiler context storage flags do not alone
distinguish source automatic declarations from static backing storage.
Those trials are not accepted conversions.

The retained compiler optimization requires the entire function or inline body
to be exactly one initialized, unmodified automatic unsigned binary byte
declaration followed by its explicit `$X` or `$Y` load. Source modifiers,
pointer/array declarations, self-references, runtime effects unsupported by
the established direct-byte expression classifier, and additional statements
are excluded. The expression is lowered through the existing byte-to-A path;
only its dead spill/reload becomes TAX/TAY, retaining direct-register markers.
No arbitrary-expression direct-register extension or inline-assembly peephole
policy change is made. Persistent/static locals, live locals and `$A` loads
retain their existing paths.

The codegen fixture pins the seven original instructions with no local spill
or scratch. Fallback coverage retains live/persistent local accesses and the
existing arbitrary-expression register-load diagnostic. The executable test
checks all **65,536 rank/cell pairs**, both X and Y destinations, accumulator
results, carry/zero/negative flags, and the other register's established value.
The initial fallback test wrongly expected the static initializer's store
inside its procedure; generated assembly confirmed the existing startup
initializer performs that store, and the corrected oracle checks both the
procedure load and startup store. The corrected four focused fixtures passed.

Old-tool assembly, updated-tool assembly and updated-tool candidate ROMs are
byte-identical, with all **112 routine layouts and nine stack metrics**
unchanged: `ir_setup` **53 -> 53 bytes**, `ir_copy` **95 -> 95 bytes**.
ROM SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
Thus production mapper, register/flag, timing, search-budget, video, graphics
clearing and post-human-move pause behavior is unchanged.

Evidence is under `/home/opencode/chess-c26-conversion/`:
`row-index-141-assembly/`, `row-index-141-updated-assembly/`,
`row-index-141-candidate/`, their build logs, `row-index-141-comparison.json`,
the rejected trial directories/logs above, and the `row-index-141-focused`
and `row-index-141-iteration` log/status families. Supervised final results
will be recorded when complete; no fresh full-suite/native certification
is claimed.
The supervised final focused run passed **4/4**, exit 0, signal 0, in
2.05 seconds. Its log summary and final status JSON were inspected.
The fresh supervised short iteration gate passed **666 compile + 152 C26 e2e
+ 55 component/chess = 873 checks**, exit 0, signal 0, in **197.10 seconds**.
All three log summaries and the final status JSON were inspected; the JSON
summary retains only the final 55-check phase. Evidence:
`row-index-141-iteration.{json,log}` and `row-index-141-iteration-times.tsv`.
`git diff --check` passed. This is short-gate validation, not fresh full-suite
or native certification.

## Follow-up 142: isolated copy-read low-byte guard

`renderer.c26:ir_copy_read:6` is now a positive C26 guard,
`if ((uint8_t)offset == 112)`, enclosing the existing completion tail.
Only this three-instruction assembly guard is converted; blocks 5 and 7–9
retain their original instructions, including their shared `@done` exits.
The zero-byte `@done` label remains after the C26 guard. Block 5 still reads
the assembler-only `ir_row` kernel byte array and is not rewritten here.
Tally: **29 converted / 147 problematic / zero unvisited**.

Unlike coupled sweep-056, this isolated conversion uses the byte-slice
immediate comparison lowering accepted in follow-up 140. The generated
LDA-low-byte/CMP-112/BNE sequence is identical to the original, including the
branch displacement. The high byte is deliberately ignored: the comparison
is not `offset == 112`. The existing exhaustive byte-slice executable fixture
now additionally checks all 65,536 word values against an independently
incremented low-byte counter, checking both the matching value's update
and the nonmatching value's unchanged state.

No compiler changes are needed. Same-tool assembly baseline and final C26
build have identical complete ROM bytes, all **112 routine layouts** and
all **nine stack metrics**, with `ir_copy_read` **133 -> 133 bytes**.
SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
The original source is retained in parent commit `22500ace`; generated
assembly and build outputs are retained under
`/home/opencode/chess-c26-conversion/copy-read-guard-142-assembly/` and
`copy-read-guard-142-final/`, with neighboring build logs and
`copy-read-guard-142-comparison.json`. The initial successful candidate
build is retained separately as `copy-read-guard-142-candidate/`.
The unchanged ROM preserves timing, mapper/register behavior, video/graphics
clearing, search budgets and the 30-frame post-human-move pause.

Focused and short-gate evidence uses fresh `copy-read-guard-142-focused`
and `copy-read-guard-142-iteration` log/status families. Results will be
recorded when complete. No fresh full/native certification is claimed.
The initial focused run reported **2 passed / 1 failed**: the added test's
ternary expected value needed an explicit unsigned-byte cast under C26's
signed/unsigned comparison rules. Its failed log/status are preserved as
`copy-read-guard-142-focused.{log,json}`; the corrected run uses a fresh
`copy-read-guard-142-focused-corrected` evidence prefix.
The corrected supervised focused run passed **3/3**, exit 0, signal 0, in
2.58 seconds; its log summary and final status JSON were inspected. The
fresh supervised short iteration gate passed **666 compile + 152 C26 e2e +
55 component/chess = 873 checks**, exit 0, signal 0, in **192.90 seconds**.
All three log summaries and final status JSON were inspected; the JSON
summary retains only the final 55-check phase. Evidence is retained in
`copy-read-guard-142-iteration.{json,log}` and its `-times.tsv`.
`git diff --check` passed. This is iteration validation, not fresh full/native
certification.

## Follow-up 143: rejected isolated copy-tail decisions

Retried `renderer.c26:ir_copy_read:7` after accepting block 6. Both trials
retained block 8's existing jump and zero-byte `@jump_end` label, and block
9's assembler-only return-address reads. No new production assembly was
introduced. The first spelling used nested positive guards for even/odd
rank, `cell >= 2`, and `cell != 4`; the second used early returns for the
even-rank and `cell < 2` exits, followed by the guarded PHA path. Both used
the same unchanged compiler as the assembly baseline.

**Both rejected:** the linker reported pinned bank-placement component 153
cannot satisfy final page/alignment capacity in bank2. Neither trial linked;
there is no candidate ROM or linked candidate routine size to compare. No
assertions, bank constraints, peephole policy or compiler code were changed.
The original block-7 assembly is restored, with only its rejection marker
updated. Historical sweep-056 remains unchanged. The tally remains
**29 converted / 147 problematic / zero unvisited**.

Durable evidence under `/home/opencode/chess-c26-conversion/`:
`copy-tail-143-assembly/` and its build log; exact candidate diffs
`copy-tail-143-nested.patch` and `copy-tail-143-returns.patch`; corresponding
failed build logs and generated-fragment directories; and the restored
`copy-tail-143-restored/` build and log. The restored playable
`vcs_chess.3e.bin` compares byte-for-byte equal to the assembly baseline.
The accepted production ROM and its timing/gameplay guarantees are unchanged.
The fresh restored-source short gate passed **666 compile + 152 C26 e2e +
55 component/chess = 873 checks**, exit 0, signal 0, in **195.79 seconds**.
All three log summaries and final status JSON were inspected. Evidence:
`copy-tail-143-iteration.{json,log}` and `copy-tail-143-iteration-times.tsv`;
the JSON summary retains only the final 55-check phase. `git diff --check`
passed. This validates the restored assembly checkpoint, not either rejected
candidate or fresh full/native certification.

## Follow-up 144: compact conditional gotos and copy-tail decisions

Accepted follow-up to the rejected block-7 trials above. The isolated conversion
of `renderer.c26:ir_copy_read:7` uses ordinary C26 `if`/`goto` guards and C26
labels for the even/odd rank decision, the `cell < 2` exit and the `cell == 4`
jump-patch path. Blocks 8 and 9 retain every original assembly instruction
and label. The new C26 convergence labels share their existing addresses;
no production assembly was added. **13 executable assembly instructions and
one assembly-only label** are removed. Tally: **30 converted / 146 problematic /
zero unvisited**. The original block remains in parent commit `d29bf778`.

The compiler recognizes an if with no else whose sole arm is a goto, using
the existing bounded direct-byte guard proof. It emits a conditional branch
straight to the user label, not a branch-over-JMP around another JMP.
Direct-byte equality/inequality against zero consumes Z from its load;
runtime masks retain their existing compare path. The separate entry point
leaves established structured-if and shared-return lowering unchanged.
Assembler range expansion supplies long branches when needed. Inline label
names use the existing context-local user-label namespace.

Two adjacent compare/goto statements can additionally share A when both test
the exact same ordinary unsigned byte against immediate constants with
`==`, `!=`, `<` or `>=`. The proof excludes hardware/ref/swapram/bitfield or
runtime-addressed sources, distinct storage, labels, intervening statements
and RHS effects. CMP and both short/expanded branches preserve A on the
fallthrough path. The second compare always refreshes its flags, including
when comparing against zero. No facts are carried across an intervening statement,
label or inline-assembly boundary. **`compiler/emit.c` and its mixed-assembly
cycle-changing peephole restriction are unchanged.**

The parent compiler's assembly for the goto candidate is captured in
`copy-tail-144-parent-goto.s26`: it demonstrates the extra branch/JMP bridges
and repeated cell load. The updated output `copy-tail-144-final-goto.s26`
reproduces the original guard/compare instruction sequence. This is a
producer-side conditional-goto optimization, not blanket shortening of older
ordinary comparisons. Both old/new compiler assembly-baseline ROMs remain
identical, so it does not silently change the existing application's timing.

Five focused regressions cover: exact near-target codegen in a mixed-assembly
procedure; retained hardware/distinct-storage/intervening-assembly loads;
all **65,536 rank/value decision pairs**; all byte values for relational and
zero comparisons, second-CMP flags, and 255 boundaries; forward/backward
far targets, shared-load far targets and repeated inline expansion; all
**65,536 value/mask pairs** with runtime masks; all signed-word bit patterns;
ref fallback and valued index/call effects. The first focused run passed 3/4
but its barrier codegen fixture used incorrect hardware-load whitespace and
had an unobservable final branch to the next instruction. The corrected
fixture checks an observable skipped store without disabling the valid
branch-to-next optimization. Failed evidence is retained as
`copy-tail-144-focused.{json,log}`; the corrected four-case run has its own
`copy-tail-144-focused-corrected` prefix. After adding fallback coverage and
restricting the zero shortcut to a direct-byte load, the final supervised
run passed **5/5**, exit 0, signal 0, in **1.32 seconds**; its summary and
status JSON were inspected (`copy-tail-144-focused-final.{json,log}`).

Old-tool assembly, final updated-tool assembly and final updated-tool C26
ROMs are byte-identical: **133 -> 133 bytes** for `ir_copy_read`, all **112
routine layouts and nine stack metrics unchanged**. SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
Thus mapper/register/flag behavior, timing/video, graphics clearing, search
budgets and the 30-frame post-human-move pause remain unchanged in production.
Durable evidence under `/home/opencode/chess-c26-conversion/` includes
`copy-tail-144-parent-assembly/`, `copy-tail-144-final-assembly/`,
`copy-tail-144-final-candidate/`, their build logs,
`copy-tail-144-comparison.json`, the generated assembly files above, and
candidate patch snapshots. The fresh supervised short gate passed **668 compile
+ 155 C26 e2e + 55 component/chess = 878 checks**, exit 0, signal 0, in
**249.91 seconds**. All three log summaries and the final status JSON were
inspected; the JSON summary retains only the final 55-check phase. Evidence:
`copy-tail-144-iteration.{json,log}` and `copy-tail-144-iteration-times.tsv`.
`git diff --check` passed. This is short-gate validation; no fresh full/native
certification is claimed for this compiler change.

## Follow-up 145: copy-tail exit handoff

`renderer.c26:ir_copy_read:8` is now `goto copy_done;`, using the C26
convergence label introduced by follow-up 144. Its one assembly JMP is
removed along with the now-unreferenced `@jump_end` label. The final zero-byte
`asm @done:;` is also removed: block 8 contained its last incoming reference,
and all other exits already target the C26 label. No instruction in blocks 5
or 9 is changed. Tally: **31 converted / 145 problematic / zero unvisited**.
The original source remains in parent commit `06098b3e`.

No compiler change was needed. Same-tool assembly and final C26 builds are
byte-identical, with `ir_copy_read` **133 -> 133 bytes**, all **112 routine
layouts** and all **nine stack metrics** unchanged. SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
The emitted JMP retains its original absolute target, preserving
mapper/register/flag behavior, timing/video, graphics clearing, search budgets
and the 30-frame post-human-move pause.

Evidence under `/home/opencode/chess-c26-conversion/`:
`copy-tail-exit-145-assembly/`, `copy-tail-exit-145-candidate/`,
`copy-tail-exit-145-final/`, their build logs and
`copy-tail-exit-145-comparison.json`. The supervised focused run passed
**3/3**, exit 0, signal 0, in **0.32 seconds**; its log summary and final
status JSON were inspected (`copy-tail-exit-145-focused.{json,log}`). It
includes the existing exhaustive copy-tail decision and far-goto fixtures,
plus the independent migration inventory check. `git diff --check` passed.
The fresh supervised short gate passed **668 compile + 155 C26 e2e +
55 component/chess = 878 checks**, exit 0, signal 0, in **205.14 seconds**.
All three log summaries and final status JSON were inspected; the JSON
summary retains only the final 55-check phase. Evidence:
`copy-tail-exit-145-iteration.{json,log}` and its `-times.tsv`.
`git diff --check` passed. This is short-gate validation, not fresh full/native
certification.

## Follow-up 146: read-only C26 view of kernel JMP operands

`renderer.c26:ir_copy_read:9` is now two ordinary C26 assignments from
`ir_return[1]` and `ir_return[2]` to the corresponding `ui_pixels` bytes.
An `extern const uint8_t ir_return[3];` declaration exposes the existing
assembler-defined three-byte JMP as a read-only byte array. This uses existing
language/compiler support, allocates no object and adds no production assembly.
Both the kernel template and its reader remain in bank2; no bank bridge or
address relocation is changed. The original kernel label/JMP definition is
untouched, including the dynamically linked operand values.

This resolves the assembler-label access obstacle recorded by sweep-054
without altering that historical trial. Four executable assembly instructions
are removed, with no label removed. Tally: **32 converted / 144 problematic /
zero unvisited**. The original block remains in parent commit `f66b356d`.

No compiler changes were required. Same-tool assembly and final C26 ROMs
are byte-identical, `ir_copy_read` **133 -> 133 bytes**, all **112 routine
layouts** and all **nine stack metrics** unchanged. SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
This retains the actual kernel JMP operand reads and all mapper/register/flag,
timing/video, graphics clearing, search-budget and post-human-move pause
behavior. The external declaration does not duplicate the kernel data.

Durable evidence under `/home/opencode/chess-c26-conversion/`:
`copy-return-bytes-146-assembly/`, `copy-return-bytes-146-candidate/`,
`copy-return-bytes-146-final/`, their build logs, and
`copy-return-bytes-146-comparison.json`. The supervised focused run passed
**2/2**, exit 0, signal 0, in **70.99 seconds**, covering the independent
kernel-mnemonic ROM reference and the migration inventory check. Its summary
and status JSON were inspected (`copy-return-bytes-146-focused.{json,log}`).
`git diff --check` passed. The fresh supervised short gate passed **668 compile
+ 155 C26 e2e + 55 component/chess = 878 checks**, exit 0, signal 0, in
**226.05 seconds**. All three log summaries and final status JSON were
inspected; the JSON summary retains only the last 55-check phase. Evidence:
`copy-return-bytes-146-iteration.{json,log}` and its `-times.tsv`.
This is short-gate validation, not fresh full/native certification.

## Follow-up 155: split-table setup word

Block-11 trial notes and retained-source validation were committed as
`5599a509` and fast-forward merged into local `chess`; nothing was pushed.
The next block, `renderer.c26:ir_setup:12`, is now C26:

```c
   uint8_t row_index;
   row_index := $X;
   operand := (uint16_t)ir_lo[row_index] + ((uint16_t)ir_hi[row_index] << 8);
```

Before the compiler change this isolated candidate failed bank2 final
page/alignment capacity. `setup-word-155-before.s26` retains the actual output:
at line 6787 it spills X to `ir_setup$row_index`, constructs both indexed
addresses through runtime pointer machinery, and calls `_shl16` at line 6849,
then copies the widened arithmetic result through scratch. No linked size or
candidate-ROM claim is made for that rejected pre-fix build.

Extended the general indexed split-table lowering in
`compiler/compile_expr_flow.c` to accept a plain unsigned binary two-byte
destination and the two explicitly widened byte-table reads combined with
addition or OR, without the pointer cast/addend required by follow-up 151.
It reuses that lowering's existing adjacent captured-X forwarding and
read-only table classification, ordinary fixed destination checks, const/write
diagnostics and semantic-use metadata. Pointer destinations retain the
previous compatible explicit pointer cast and byte-addend requirements;
signed/BCD/array, hardware/ref/swapram/bitfield and runtime-addressed
destinations do not enter the new word path. No kernel, runtime helper,
bank handoff, mixed-assembly peephole rule or calling convention changed.

The resulting sequence is exactly the original **LDA ir_lo,X / STA operand /
LDA ir_hi,X / STA operand+1**, with no shift helper, index spill, carry clear
or arithmetic. `ir_setup` remains **53 -> 53 bytes**. Four assembly instructions
and no labels are removed. Tally: **34 converted / 142 problematic / zero
unvisited**. Historical sweep-057 rejection remains intact; this is the accepted
compiler-enabled follow-up.

Five new fixtures pin the four-instruction lowering, retain observable capture,
mutable-table, split-hardware destination and ref fallbacks, and preserve
const-object and signed-mixing errors. Executable checks cover every byte index
0–255 (including 0x0000/0xffff constructed words), addition and OR, zero-page,
global, automatic, static and fixed-field destinations, untouched canaries,
both incoming carry states, preserved X/Y and final A. These five plus the
five existing split-address regressions pass **10/10**, exit 0, signal 0,
in **3.03 seconds**; summary and final status JSON were inspected.

Three-way old-compiler assembly / updated-compiler assembly /
updated-compiler C26 comparison confirms identical full ROM bytes, all
**112 routine layouts and nine stack metrics**. SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
Durable evidence under `/home/opencode/chess-c26-conversion/` includes
`setup-word-155-{parent-assembly,updated-assembly,final-candidate}/`, their
logs, `setup-word-155-comparison.json`, candidate and assembly-baseline source
snapshots, before/after `.s26` files, the failed `-before-candidate` and passing
`-after-candidate` builds, and `setup-word-155-focused.{log,json}`.
The reviewed renderer assembly allowlist is now **585 instructions**, hash
`ebb8b5dcaa94f263e1b856d860d25ec2b6cf99f5350e14b62ad79385ae47d92f`.
The fresh supervised short gate passed **679 compile + 158 C26 e2e +
55 component/chess = 892 checks**, exit 0, signal 0, in **201.82 seconds**.
All three log summaries and the final status JSON were inspected; the JSON
summary retains only the final 55-check phase. Evidence:
`setup-word-155-iteration.{log,json}` and its `-times.tsv`.
`git diff --check` passed. This is short-gate validation, not fresh full/native
certification. Follow-up 155 remains uncommitted.

## Follow-ups 156–158: isolated row-art preparation

Validated follow-up 155 was committed as `6c68d7c8` and fast-forward merged
into local `chess`; nothing was pushed. Blocks 13–20 are already converted,
so the next remaining block is `renderer.c26:ui_build_rows:21`.

Unlike the historical coupled sweep-066, these trials replace block 21 alone,
retaining the `ui_king_art`/`ui_king_status` carry/Y ABI and all block-22
instructions. Cross-block labels move to C labels: `build_row`, `glyph_ready`
and `align_row`. Block 22's backedge changes only its label operand to
`@user_build_row`; its assembly is split around the C alignment label. No
new assembly instructions are introduced, and no status caller is rewritten.
The readable candidate is:

```c
   build_row:;
   value := 0;
   if (cell >= 9) {
      goto align_row;
   }
   kind := ui_piece & 7;
   if (ui_game & 2) {
      if (!((ui_square ^ ui_last) & 191)) {
         kind := 7;
      }
   }
   else {
      if (!refreshing) {
         kind := ui_glyph;
      }
   }
   uint8_t art_offset := (uint8_t)((kind << 3) + kind);
   $Y := art_offset;
   operand := (uint16_t)&ui_art[0];
   if (kind != 6) {
      goto glyph_ready;
   }
   ui_king_art();
```

Terminal artwork still tests the masked last-move square, never the interactive
cursor glyph. Refreshing live rows retain ordinary piece artwork. Y is set
before the existing status probe; that probe can override Y and `operand` for
status kings exactly as before. Out-of-range physical rows skip artwork and
enter the retained alignment path with a zero value.

Sweep 156 originally tried `$Y := (uint8_t)((kind << 3) + kind);` directly.
The compiler rejects that form: Direct Register Access loads currently require
an immediate byte or directly addressable object. Its failed source/build log
is preserved separately. Sweep 157 uses the supported automatic-byte handoff
shown above; it compiles but fails bank5 final page/alignment capacity.

Actual `build-rows-157.s26` output at lines 7103–7129 shows compact direct
guards, masks and XOR. Lines 7130–7163 expand the shift through `_shl8`, pointer
arguments and scratch copies, then spill/reload `art_offset` for Y. Lines
7164–7179 materialize the relocatable constant `&ui_art[0]` through ptr0 and
two scratch copies before storing `operand`. The kind comparison and preserved
inline status probe follow at lines 7180–7193. This is not a king-status ABI
or bank7 failure: the isolated block now fails **bank5** capacity.

Sweep 158 separates the byte arithmetic:

```c
   uint8_t art_offset := kind;
   art_offset <<= 3;
   art_offset += kind;
   $Y := art_offset;
```

That legal trial also fails bank5 capacity. Its actual lines 7122–7131 now use
three direct ASLs and ADC-kind with **no shift helper**, but still retain
STA-art_offset / LDA-art_offset before the shift and STA-art_offset /
LDY-art_offset afterward. The constant artwork-address expansion remains at
lines 7132–7147. Thus splitting the arithmetic removes one concrete source of
overhead but is insufficient for acceptance. Neither legal trial links, so
no candidate routine size or ROM-equivalence claim is made.

General compiler fixes suggested by this output:

1. Lower side-effect-free unsigned byte shift/add trees directly in A,
   recognizing `(byte << 3) + byte` as LDA / ASL / ASL / ASL / CLC / ADC.
   Respect modulo-256 semantics, volatile/hardware/ref reads, aliases and
   evaluation counts; do not silently generalize to signed or BCD arithmetic.
2. Generalize dead automatic-byte forwarding beyond a complete-function tail:
   a proven unescaped arithmetic temporary consumed only by the adjacent Y
   load can end in TAY instead of memory spill/reload. Likewise, the split
   spelling's initial store/reload can be elided when unobservable. Prove
   liveness across this row backedge and reject assembly mentions, address
   escapes and intervening clobbers; retain required register-access metadata.
3. Treat an explicitly cast relocatable address of a fixed array element as
   an unsigned two-byte constant assignment: LDA-#low / STA-low /
   LDA-#high / STA-high. Preserve relocation, bank visibility, destination
   write permissions, symbol reachability and alias metadata. Hardware/ref/
   split destinations must keep their correct access lowering.
4. Exact-ROM acceptance additionally needs guard register selection and branch
   layout to match: the current cell guard uses LDA/CMP rather than the
   original LDX/CPX, and the nested terminal-art branch reaches an extra JMP
   on one path. Proven X-bound byte guards (including explicit-register forms)
   and shared-join branch threading should reproduce the original targets
   without relaxing mixed-assembly cycle-changing peephole restrictions.

Regression targets include all 256 unsigned shift/add inputs, discarded and
observable temporaries, row-backedge liveness, DRA clobbers, relocatable arrays
and nonzero elements, const/hardware/ref exclusions, all live/terminal/
refresh/last-move combinations, and status king pointer/Y preservation.
Acceptance remains the original **125-byte `ui_build_rows`**, identical ROM,
112 layouts and nine stack metrics; compiler edits also need an old/new
compiler assembly-baseline comparison.

Original assembly is retained, with no production/compiler conversion accepted.
Tally stays **34 converted / 142 problematic / zero unvisited**. Evidence under
`/home/opencode/chess-c26-conversion/` includes the three
`build-rows-{156,157,158}-{renderer,source}.c26` snapshots and build logs,
legal `build-rows-{157,158}-{compile.c26,s26}` and compile logs, and their
candidate directories. `build-rows-158-retained/` rebuilds the playable ROM
identically; `build-rows-158-retained-comparison.json` confirms unchanged
112 layouts and nine stack metrics against follow-up 155. The fresh
retained-source short gate passed **679 compile + 158 C26 e2e +
55 component/chess = 892 checks**, exit 0, signal 0, in **201.98 seconds**.
All three log summaries and the final status JSON were inspected; the JSON
summary retains only the final 55-check phase. Evidence:
`build-rows-158-iteration.{log,json}` and its `-times.tsv`.
This is short-gate validation, not fresh full/native certification.
Trial notes remain uncommitted; nothing was pushed.

## Follow-ups 159–162: compiler-enabled row-art preparation

Implemented the general tool fixes suggested above and converted
`renderer.c26:ui_build_rows:21`. The proposed shift/add expression is retained:

```c
   uint8_t art_offset := (uint8_t)((kind << 3) + kind);
   $Y := art_offset;
   operand := (uint16_t)&ui_art[0];
```

It now emits exactly LDA-kind / ASL / ASL / ASL / CLC / ADC-kind / TAY /
LDA-#low(ui_art) / STA-operand / LDA-#high(ui_art) / STA-operand+1.
There is no `_shl8` call, temporary spill, runtime pointer setup or scratch copy.

The guard explicitly preserves the original register interface without adding
a new DRA condition language feature:

```c
   value := 0;
   $X := cell;
   uint8_t physical_row;
   physical_row := $X;
   if (physical_row >= 9) {
      goto align_row;
   }
```

The proven-dead snapshot is forwarded into CPX-9, giving the original LDX-cell /
CPX-9 / BCS-align. C labels/gotos express the original live/terminal-art joins;
the masked XOR truth guard now emits LDA-square / EOR-last / AND-191 / BNE-art
directly, not an inverted branch over JMP. The game-over origin marker, live
refresh behavior, king-only status probe and ordinary/status pointer/Y ABI are
unchanged. Block 22's existing instructions remain assembly; its entry/alignment
labels use the corresponding `@user_` names so C gotos can reach them, and its
row backedge refers to `@user_build_row`. It remains one braced assembly block
with its original independent inventory ID. The unused original cursor label
is removed. No assembly instructions are added.

General compiler changes:

* `compile_expr_flow.c` now allows explicit unsigned binary byte casts around
  recursively supported ordinary byte expressions, retaining modulo-256
  shift/add lowering in A. New algebraic cast and complex masked-truth paths
  exclude hardware/ref/swapram/bitfield, indirect/runtime-addressed reads and
  valued increment/decrement effects. Signed/BCD and unsupported forms keep
  their existing lowering/diagnostics.
* `compile_stmt.c` forwards adjacent automatic-byte initializer / X-or-Y load
  pairs anywhere at function scope, not only a complete two-statement body.
  It rejects any other lexical or assembly mention, address escape, shadow or
  observable later use. No label can enter between the adjacent operations;
  a backedge simply repeats initialization and consumption. Source/DRA markers
  remain emitted. No intervening effects are skipped.
* The existing relocatable-address-to-word assignment lowering now also
  supports ordinary fixed scalar, automatic and field word destinations,
  using the resolved byte offset and existing relocation representation.
  Const/access checks and destination semantic-use metadata are retained;
  hardware/ref/swapram/runtime-addressed, pointer, signed and BCD destinations
  stay out of the new path.
* The captured-X consumer proof now accepts a bounded conditional-goto guard
  as well as a split-table assignment. An unmasked immediate comparison of
  an X-bound byte emits CPX, not TXA/CMP. The binding is restored on success
  or fallback. Ordinary direct-register conditions remain rejected.
* A complex ordinary expression with a final constant byte mask can branch
  directly on its A result, including negation. This is deliberately not
  applied to an unmasked promoted sum: 255+1 is nonzero, even though its low
  byte is zero. No mixed-assembly peephole restriction was relaxed.

Trial history is preserved. Sweep 159 tried an explicit `$X >= 9` condition;
the unchanged DRA validator correctly rejected it. That compiler experiment's
direct-DRA comparator was removed rather than weakening the language validator.
Sweep 160 uses the supported snapshot form and links, but grows the routine
**125 -> 128 bytes** and changes ROM bytes because the complex masked goto
still expands to an inverted branch over JMP. Its source, build and generated
assembly are retained as rejected evidence. Sweep 161's direct masked-truth
lowering removes that final three-byte bridge and reproduces the original ROM.

Accepted result: **125 -> 125 bytes**, identical full ROM, **112 unchanged
routine layouts and nine unchanged stack metrics**. A three-way comparison
includes the old compiler assembly baseline, updated compiler assembly baseline
and updated compiler final C26 source. SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
**36 assembly instructions and four assembly-only labels** are removed or
replaced by C labels: **40 scanned assembly statements** in total. Block 22's
two entry/alignment labels are retained with the C-goto namespace spelling.
Tally: **35 converted / 141 problematic / zero unvisited**. Historical trial
ledgers remain intact; this is their accepted compiler-enabled follow-up.

Eight new fixtures pin the exact register/arithmetic/address/branch output,
observable-temp and captured-index fallbacks, assembly-name/address escapes,
hardware/ref expression fallbacks, nonzero relocatable array elements and field
offsets, const-object and readonly-hardware diagnostics. Executable checks cover
all 256 byte inputs for the arithmetic and captured-X guard, 65,536 XOR/mask
input pairs for both truth polarities, an independent 255+1 nonzero check,
backedge initialization, canaries, ordinary/local/static/ref address destinations
and actual dereferences of the relocated words. A separate row-preparation
fixture checks **262,144 square/last/mode combinations**, including live,
terminal, refreshing, masked origin markers, out-of-range rows, all byte glyph
values and normal/status king pointer/Y behavior. Its expected offsets are
built independently by repeated +9; the test double captures the incoming
pointer/Y before optionally overriding them. Production status assembly remains
untouched.

The final focused run passes **11/11**, including three existing DRA rejection/
lifetime regressions, exit 0, signal 0, in **3.43 seconds**; summary/status were
inspected. The prior expanded run passed 10/11 solely because the fallback
assembly oracle expected one space after STA while generic output has two;
the corrected oracle still requires both stores/reloads and `_shl8` fallbacks.
Its failed log remains separate. Earlier passing 5/5 and 9/9 runs also remain.

Durable evidence under `/home/opencode/chess-c26-conversion/` includes
`row-art-159-parent-assembly/`, `row-art-161-final-{assembly,candidate}/`, build
logs, `row-art-161-comparison.json`, final renderer/compile snapshots and
`row-art-161-final.s26`, plus rejected 159/160 sources/logs/output and all
`row-art-161-focused*` log/status families. The reviewed renderer assembly
allowlist is now **545 scanned assembly statements**, hash
`7182bb37029334781821f4664bdf1cf4fb195368fe29ac930b220b60a29d74e0`.

The first short gate (`row-art-161-iteration.{log,json}`) completed **685 compile
+ 160 C26 e2e + 54/55 component/chess** checks: **899 passed, one failed**,
exit 2, signal 0, in **257.58 seconds** (supervisor state `incomplete`). The
failure was the unchanged migration-inventory assertion: moving block 22's
entry/alignment labels into C had split that original block and detached its
marker. Sweep 162 corrects the boundary by keeping both labels in the original
single braced assembly block, renamed into the existing C-goto namespace.
No scanner rule, assertion, inventory ID, timeout or coverage requirement was
changed. The independent migration check passes with all 176 original IDs.
The old failed source snapshots and gate evidence remain intact.

The corrected production build is still byte-identical, with unchanged 112
layouts and nine stack metrics; `row-art-162-comparison.json` records the
three-way comparison against the same old/new compiler assembly baselines.
Corrected source/output and build evidence are retained as
`row-art-162-final-{renderer,compile}.c26`, `row-art-162-final.s26`,
`row-art-162-final-candidate/` and their logs. The corrected fresh short gate
passed **685 compile + 160 C26 e2e + 55 component/chess = 900 checks**,
exit 0, signal 0, in **260.71 seconds**. All three log summaries and final
status JSON were inspected; the JSON summary retains only the final 55-check
phase. Evidence is `row-art-162-iteration.{log,json}` and its `-times.tsv`,
separate from the preserved failed gate. This is short-gate validation, not
new full/native certification. Nothing has been pushed, and these changes
remain uncommitted.

## Follow-up 147: rejected isolated copy-address construction

Retried `renderer.c26:ir_copy:10` with the same compiler as its assembly
baseline. Trials were built from separate durable source snapshots, leaving
the block-9 short gate's playable source unchanged while it ran. Each trial
captured X into an automatic byte, constructed the write-port address from
`ir_lo`/`ir_hi` and only the low byte of `offset`, then used the accepted
compact C26 goto guards for the optional even-rank/cell-zero increment.
The mapper selection and following block-11 write loop were untouched.

Three legal candidates were rejected for bank7 final page/alignment capacity:
one combined 16-bit sum, split word construction followed by byte pointer
addition, and explicit low/high-byte views followed by pointer addition.
The first two report pinned placement component 133; the byte-view trial
reports component 141. None linked, so no candidate ROM, linked routine size
or candidate stack comparison is claimed. An initial byte-view spelling was
also rejected by the parser; its corrected explicit cast spelling compiled
but then failed bank capacity. That failed syntax run is retained separately.

Generated assembly pinpoints the remaining overhead: capturing/reloading X,
generic indexed table reads through pointer temporaries during word promotion,
a general `_shl16` helper for the shifted high byte, intermediate word copies,
and pointer-update bookkeeping. The corrected byte-view spelling avoids the
word-shift expression but still exceeds capacity. A future accepted conversion
needs proven indexed split-word/add lowering, a safe live-index handoff and
compact pointer updates; the earlier compact guard work alone is insufficient.
No compiler, mapper, bank limits, assertions or acceptance policy was changed.

The original assembly remains in the playable source with an updated rejection
marker. The accepted block-9 conversion remains intact and uncommitted.
Tally remains **32 converted / 144 problematic / zero unvisited**. Historical
sweep-058 is unchanged. Durable evidence under
`/home/opencode/chess-c26-conversion/` includes `copy-address-147-assembly/`,
the `copy-address-147-{word,split,byte-views,byte-views-corrected}` failed build
logs/directories; exact word/split/rejected-byte-view renderer snapshots;
`copy-address-147-renderer.c26` (corrected byte-view candidate), the alternate
build source, and the word/split/byte-view generated `.s26` files. These
evidence-only sources are not included by the production example.
The retained-source build succeeded (`copy-address-147-retained/` and its log),
and its playable `vcs_chess.3e.bin` compares byte-for-byte equal to the
same-tool assembly baseline. The fresh retained-source short gate passed
**668 compile + 155 C26 e2e + 55 component/chess = 878 checks**, exit 0,
signal 0, in **187.67 seconds**. All three log summaries and final status JSON
were inspected; the JSON summary retains only the final 55-check phase.
Evidence: `copy-address-147-iteration.{json,log}` and its `-times.tsv`.
`git diff --check` passed. This validates the retained assembly checkpoint,
not any rejected candidate or fresh full/native certification.

## Follow-up 148: test the direct short-circuit pointer guard

Tested the user's preferred spelling, `if (!(rank & 1) && !cell) {
write_port++; }`, in a separate block-10 candidate with the same combined
address expression as follow-up 147. **The condition already lowers exactly
as desired**: LDA rank / AND #1 / BNE skip / LDA cell / BNE skip, with no
extra comparison, truth-value scratch or JMP bridge. `cell` is emitted under
its symbolic alias `startup_scratch + 3`. Explicit gotos are unnecessary for
this guard, and no guard-lowering tool fix is needed for this spelling.

The increment body still copies the two-byte pointer through scratch and
performs a general add-one/copy-back sequence instead of INC-low/BNE/INC-high.
The address construction still takes its generic widened-expression path.
Thus the remaining tool fixes are compact discarded byte-pointer increments
and indexed split-word/address-add lowering with safe captured-X reuse.
The full isolated candidate again failed bank7 final page/alignment capacity
(pinned component 133); no linked candidate size or ROM is claimed.

Evidence under `/home/opencode/chess-c26-conversion/`:
`copy-address-148-renderer.c26` (exact candidate),
`copy-address-148-source.c26` and `copy-address-148-compile.c26`,
`copy-address-148.s26` (condition and increment at lines 6828–6852), and
`copy-address-148-candidate.log` with its failed build directory.
Playable source and compiler are unchanged by this experiment. The tally
remains **32 converted / 144 problematic / zero unvisited**. The retained-source
878-check pass above remains the latest validation; no fresh candidate or
native certification is implied.

## Follow-up 149: prefix versus postfix pointer increment

Compared `++write_port;` with follow-up 148's `write_port++;` in the same
short-circuit guard. **No improvement:** each increment body has 19 emitted
instructions. Postfix copies the old result to scratch before the update;
prefix copies the new result afterward, even though the expression result
is discarded. The complete `ir_copy` routines have identical instruction
multisets, reordered only; neither uses compact INC/BNE/INC. This is a
compiler-output comparison, not a linked candidate size or ROM claim.
The compiler needs discarded-result pointer-increment lowering for both forms.

Evidence under `/home/opencode/chess-c26-conversion/`:
`copy-address-149-renderer.c26`, `copy-address-149-compile.c26`,
`copy-address-149.s26`, the extracted `copy-address-149-routine.s26`, and
`copy-address-149-comparison.txt`, compared against `copy-address-148.s26`.
Playable source/compiler and migration tally remain unchanged.

## Follow-up 150: discarded byte-pointer increment lowering

Implemented the requested compiler fix in `compiler/compile_expr_flow.c`:
discarded `pointer++;` and `++pointer;` now use INC-low / BNE-done / INC-high
for an ordinary directly addressed two-byte pointer with unit element stride.
The same lowering covers fixed pointer fields and automatic/static/global/
zero-page storage. It validates read/write permissions and invalidates tracked
pointer low-byte range facts. Hardware bindings, refs, swapram, bitfields,
runtime-addressed storage, non-unit strides, pointer decrements and valued
results retain their established lowering. Pointer-to-const data remains
incrementable, but a const pointer field in a const object remains unwritable.

The direct increment body shrinks from **19 instructions to 3** in the block-10
candidate. The prefix/postfix `ir_copy` assembly outputs are now identical.
The preferred `if (!(rank & 1) && !cell)` guard still produces its original
two direct skip branches. The rest of block 10's address construction still
requires the split-word/indexed-address tool work identified above; its full
C26 candidate still fails bank7 capacity. No complete block-10 conversion,
linked candidate size or candidate-ROM equivalence is claimed. The playable
source retains the original block-10 assembly. Tally remains **32 converted /
144 problematic / zero unvisited**.

An extended regression exposed a pre-existing generic fallback bug for a
runtime-indexed pointer field: its address (and index increment) was evaluated
again for the write. An old/new compiler probe reproduced that same failure
with both compilers. `compiler/compile_expr_ops.c` now snapshots such a computed
pointer-lvalue address once, using the existing address-save mechanism, for
both valued and discarded increments/decrements. Tests retain the index-count,
updated-object and untouched-neighbor assertions, and exercise valued prefix,
postfix and decrement results. No failing assertion was removed from the real
regression. The diagnostic-only old/new probe omits the new fast path's
register-preservation assertion solely so the old compiler can reach the
independent index-effect check; it is not an acceptance test.

Four new fixtures pin the scratch-free three-instruction prefix/postfix
sequence, preserve split hardware read/write handling and larger strides,
retain const-object diagnostics, and execute every **65,536 pointer bit
patterns** for both forms and for several ordinary storage classes. Executable
coverage also checks valued results, ref fallback, const pointees, fixed and
runtime-indexed fields, neighboring bytes, stride-three pointers, and the
direct sequence's preservation of A/X/Y/carry. Two existing pointer-expression
and writeonly-dereference regressions remain included in focused runs.

Failed/incomplete trial evidence is retained rather than overwritten:
`pointer-discard-150-focused` passed 3/5 (incorrect hardware-store text oracle
and unsupported readonly fixture syntax); `-focused-corrected` passed 5/5.
The extended `-focused-final` and `-focused-final-corrected` each passed 5/6,
with the index-effect check failing. The first effects fixture also used a
pointer-to-array declaration where an array of pointer fields was intended;
the corrected array-of-structs fixture exposed the same real fallback defect.
The address fix then passed 6/6 (`-focused-address-fixed`). After adding
valued runtime-field cases, the final supervised `-focused-complete` run
passed **6/6**, exit 0, signal 0, in **2.16 seconds**; its summary and status
JSON were inspected. All these log/status families live under
`/home/opencode/chess-c26-conversion/`.

Old/new compiler builds of the playable assembly baseline remain byte-identical,
with all **112 routine layouts and nine stack metrics unchanged**; `ir_copy`
remains **95 bytes**. ROM SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
Evidence includes `pointer-discard-150-parent-assembly/`,
`pointer-discard-150-final-assembly/`, their logs,
`pointer-discard-150-final-comparison.json`, prefix/postfix generated `.s26`
files and `pointer-discard-150-increment-comparison.txt`. The failed full
candidate has its own `pointer-discard-150-address-candidate` evidence prefix.
The old/new fallback defect probe is retained as `pointer-discard-150-probe-*`
and its comparison log; the original register-check comparison is retained
separately as `pointer-discard-150-effect-*`. `git diff --check` passed.
The fresh supervised short gate passed **671 compile + 156 C26 e2e +
55 component/chess = 882 checks**, exit 0, signal 0, in **194.78 seconds**.
All three log summaries and final status JSON were inspected; the JSON
summary retains only the final 55-check phase. Evidence:
`pointer-discard-150-iteration.{json,log}` and its `-times.tsv`.
`git diff --check` passed. This is short-gate validation; no fresh full/native
certification is claimed for these compiler changes.

## Follow-up 151: indexed split-table copy address

Converted `renderer.c26:ir_copy:10` to the readable C26 proposed in follow-up
148: capture `$X` in `row_index`, construct `write_port` from unsigned widened
`ir_lo[row_index]`, shifted `ir_hi[row_index]`, and **only `(uint8_t)offset`**,
then use `if (!(rank & 1) && !cell) { write_port++; }`. The emitted sequence is
the original CLC / LDA-low,X / ADC-offset / STA-low / LDA-high,X / ADC-0 /
STA-high, followed by the original short-circuit branches and compact pointer
increment. `ir_copy` remains **95 -> 95 bytes**, with a byte-identical full ROM.
This removes **16 assembly instructions and one assembly-only label**.
Tally: **33 converted / 143 problematic / zero unvisited**. Historical rejected
trials remain unchanged; this is their accepted compiler-enabled follow-up.

The general expression lowering in `compiler/compile_expr_flow.c` recognizes
explicit unsigned binary word casts around ordinary read-only indexed byte
tables, joined with addition or OR, plus a plain direct byte addend, assigned
through an explicit compatible byte-pointer cast. It uses the existing indexed
operand and semantic-use machinery. The destination must be ordinary fixed
storage; hardware/ref/swapram/bitfield/runtime-addressed destinations and
effectful or hardware addends fall back. Moving the addend read ahead of the
high-table read is limited to read-only ordinary tables, and neither table may
be the destination. The carry survives the intervening loads and stores.
Write permissions and pointer low-range invalidation remain enforced.

`compiler/compile_stmt.c` additionally forwards an adjacent function-scope
automatic byte declaration / `$X` capture / recognized assignment without a
scratch spill. It proves there are no earlier/later lexical or assembly uses
of that local, temporarily binds it to X only for the recognized expression,
and restores compiler state on success or fallback. Barriers, observable
captures, unsupported expressions and mutable tables retain generic lowering.
No mixed-assembly peephole policy, kernel assembly, or runtime helper changed.

Five new focused fixtures pass **5/5**, exit 0, signal 0, in **3.36 seconds**
(`indexed-address-151-focused-complete.{log,json}`; summary/status inspected).
The assembly oracle pins the carry chain, scratch-free X capture and preferred
guard/increment. Fallback oracles retain live captures, inline-assembly uses,
an intervening X clobber, mutable/hardware tables, hardware addends and effectful
offsets. Diagnostic fixtures preserve signed-mixing and const-object errors.
The executable fixture tests **65,536 index/addend combinations** for each of
addition, OR, automatic pointer storage and fixed pointer-field storage,
including ignored nonzero offset high bytes, 16-bit wraparound, untouched
neighbor bytes, X/Y preservation, final A/carry, and fallback side effects.
Earlier passing focused runs are retained at their separate evidence prefixes.

Three-way comparison of the pre-fix compiler assembly baseline, updated
compiler assembly baseline and updated compiler C26 candidate confirms identical
ROM bytes, all **112 routine layouts and nine stack metrics**. SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
Durable evidence under `/home/opencode/chess-c26-conversion/` includes
`indexed-address-151-{parent-assembly,final-assembly,final-candidate}/`, their
build logs, `indexed-address-151-comparison.json`, the assembly-baseline renderer
and source snapshots, and `indexed-address-151-first.s26`. Initial successful
isolated-candidate evidence remains at `indexed-address-151-first-candidate/`.
The reviewed renderer assembly allowlist is now **589 instructions**, hash
`1d8e2b0020f9e0d7baed7e80504b0b00b4daed4b653d99e244703e90f26a5266`.
The fresh supervised short gate passed **675 compile + 157 C26 e2e +
55 component/chess = 887 checks**, exit 0, signal 0, in **196.55 seconds**.
All three log summaries and the final status JSON were inspected; the JSON
summary retains only the final 55-check phase. Evidence:
`indexed-address-151-iteration.{log,json}` and its `-times.tsv`.
This is short-gate validation, not new full/native certification.
Changes remain uncommitted and nothing has been pushed.

## Follow-ups 170–172: last-move ink and terminal/live guards

Follow-ups 166–169 were committed as `68e65b68` and fast-forward merged into
local `chess`; nothing was pushed. The next isolated conversion is
`renderer.c26:ir_square_color:24`. Block 25's live cursor logic remains assembly.
The proposed and accepted C26 is:

```c
   if (ui_last == 255) {
      goto last_ink_ready;
   }
   if (ui_square != ui_last_to) {
      goto last_ink_ready;
   }
   kind := (ui_last & 64) ? 142 : 128;
   last_ink_ready:;
   if (!(ui_game & 2)) {
      goto live_ink;
   }
   if ((ui_square ^ ui_last) & 191) {
      goto ink_done;
   }
```

Sweep 170 failed with unresolved `@inline_32_user_live_ink`: inline expansion
gave the assembly-defined target a private `_asm_` prefix while C goto lowering
used the C-label namespace. This is a real tool mismatch, not a capacity result.
The retained block-25 entry and existing final assembly label now use
`@user_live_ink` and `@user_ink_done`, respectively; all their assembly references
are renamed consistently, with no instruction or control-flow change.

Two general compiler fixes reach the original sequence:

* `compiler/compile_stmt.c` gives an assembly `@user_name` the C-label namespace
  at each inline call site only when a C goto names `name` and no real C label
  of that spelling exists. Other assembly labels remain private. It scans AST
  goto/label nodes, not substrings in assembly text or ordinary identifiers.
  This preserves the existing C-to-assembly bridge convention during inlining
  without conflating a genuine C label with an assembly-private collision.
* `compiler/compile_expr_flow.c` admits ordinary unsigned-byte bit-6/bit-7 tests
  into constant-arm ternary lowering that preserves A. It uses `BIT` and
  `BVC`/`BPL`, allowing the false constant to stay in A, rather than loading
  and masking the condition into A and selecting arms with extra transfers.
  Hardware/ref/swapram, explicit address views, signed/BCD and indirect/runtime
  accesses are excluded from the new path; the existing generic paths remain.
  Readability checks and semantic read metadata are retained. No mixed-assembly
  peephole restriction, DRA syntax, runtime helper or production assembly was added.

Sweep 171's candidate ROM was identical. Its focused run passed 4/5: the
fallback fixture incorrectly forbade `BIT flags` for a runtime-arm ternary,
which already uses a valid BIT guard independently of the new constant-arm
path. The failed log/status and actual fallback assembly remain preserved.
Sweep 172 corrects that expectation by asserting the existing BIT guard and
the other-mask AND path while retaining the hardware-read prohibitions. No
gameplay, ROM, inventory or executable assertion was relaxed.

Final actual output is `history-ink-172.s26:7392–7411`: the original two direct
byte comparisons, `LDA #128; BIT ui_last; BVC join; LDA #142; STA kind`, then
the original masked game guard and XOR/mask guard. The block stays
**36 -> 36 bytes**, and `ui_color_prepare` stays **237 -> 237 bytes**.
The old-compiler assembly baseline, updated-compiler assembly baseline and
updated-compiler C26 candidate have identical full ROMs, all **112 routine
layouts**, and all **nine stack metrics**, recorded in
`history-ink-172-comparison.json`. ROM SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.

Five focused checks pass **5/5**, exit 0, signal 0, in **4.50 seconds**; log
summary and status JSON were inspected. They pin bit-6/7 code generation,
hardware/ref fallback, ordinary runtime-arm and other-mask guards, repeated
inline bridge call sites and private-label collisions. Executable checks cover
all 256 byte values, nonzero field offsets, neighboring field preservation,
A/X/Y results, and both bridge/collision paths. A separate independent reference
covers **524,288** history/square/destination-match/game-mode combinations,
including sentinel 255, mover bit 6 and unrelated game bit 7.

The conversion removes 18 instructions plus two labels: **20 scanned assembly
statements**. The renderer allowlist is now **516 statements**, hash
`515de20bc58e3ae0adec48a4c9391ef8ad5609ab978e178eb824a956cb0e4cbd`.
The independent 176-ID inventory and its one-marker-per-block assertions are
unchanged. Tally: **37 converted / 139 problematic / zero unvisited**.

Durable evidence lives under `/home/opencode/chess-c26-conversion/`:
`history-ink-170-{renderer,source}.c26`, its failed build log and original
`history-ink-170-parent-assembly/`; intermediate `history-ink-171-candidate/`,
failed `history-ink-171-focused.{log,json}` and `history-ink-171-fallback.s26`;
`history-ink-172-{assembly-renderer,assembly-source,final-renderer,compile}.c26`,
final output `.s26`, tools/build/compile logs, updated assembly and candidate
build directories, comparison JSON, and `history-ink-172-focused.{log,json}`.
The fresh supervised short gate passed **690 compile + 163 C26 e2e +
55 component/chess = 908 checks**, exit 0, signal 0, in **202.08 seconds**.
All three log summaries and final status JSON were inspected; the JSON summary
retains only the final 55-check phase. Evidence:
`history-ink-172-iteration.{log,json}` and its `-times.tsv`.
This is short-gate validation, not fresh full/native certification.
These follow-ups remain uncommitted; nothing has been pushed.

## Follow-ups 173–179: isolated live cursor ink candidates

Follow-ups 170–172 were committed as `ddb245a4` and fast-forward merged into
local `chess`; nothing was pushed. Block `renderer.c26:ir_square_color:25` was
then tested independently with that same compiler, leaving accepted block 24
unchanged. Sweep 173 proposes an ordinary selected-byte local:

```c
   goto ink_done;
   live_ink:;
   if (refreshing) {
      goto ink_done;
   }
   uint8_t cursor_tint;
   if (ui_square == ui_selected) {
      if (ui_square == ui_cursor && !(ui_flash & 128)) {
         cursor_tint := 198;
      }
      else {
         cursor_tint := (ui_piece & 8) ? 142 : 128;
      }
   }
   else {
      if (ui_square != ui_cursor) {
         goto ink_done;
      }
      if (ui_selected == 255 && (ui_flash & 128)) {
         goto ink_done;
      }
      cursor_tint := (ui_valid == 198) ? 198 : 70;
   }
   kind := cursor_tint;
   if (ui_selected != 255) {
      goto ink_done;
   }
   if (ui_piece & 7) {
      goto ink_done;
   }
```

The existing empty-cursor helper call and final label follow this candidate.
The initial goto preserves the terminal path's skip over live cursor logic;
block 24 reaches the C `live_ink` label directly. Source selection takes
priority over the cursor/destination case, even for sentinel-like byte inputs.

Sweep 174 uses the same ordinary local but lays out explicit C labels/gotos
in the original assembly order: `source_ink`, `source_dark`, `destination_ink`,
`cursor_ink`, `green_ink`, and a common `store_cursor_ink`. This avoids the
structured candidate's branch scaffolding without changing the decisions.
Both candidates compile legally but fail **bank5 final page/alignment capacity**.
Neither has a linked routine size or a candidate-ROM equivalence result.
Original assembly is retained; this is not an accepted conversion.

Actual output and concrete general tool fixes:

1. `cursor-ink-174.s26:7433–7459` stores all four constant definitions to
   `cursor_tint`, then reloads the local at the common store. Introduce a
   CFG-proven, unescaped/dead byte-local accumulator value across those joins.
   Every incoming path to the final store must define it; refreshing/non-cursor
   exits must not read it. Calls, hardware/ref effects, alias/escape writes,
   alternate entries and expression clobbers must invalidate the proof.
   At `cursor_ink`, keep **70 in A** and lower the `ui_valid != 198` test via
   **LDX ui_valid; CPX #198**, with a proven free X. Sweep 173's ternary already
   emits that exact LDX/CPX sequence (`:7458–7463`); it must not regress.
   The goal is one final `STA kind`, with no local stores or reload.
2. `cursor-ink-174.s26:7424` reloads `ui_square` after the previous CMP, although
   CMP leaves A unchanged. `:7441` also reloads it at `destination_ink`, reached
   directly from the first comparison. Track A's ordinary-byte identity across
   branches/joins and omit these two reads only when **all** predecessors prove
   the same current value and no alias write or observable read intervenes.
   The goal is the original `LDA ui_square; CMP ui_selected; BNE destination;
   CMP ui_cursor` and a destination-entry `CMP ui_cursor` without another LDA.
3. After local promotion, the two constant-arm gotos at `:7435` and `:7439`
   still need compact unconditional transfer lowering. Known nonzero A after
   `LDA #142` or `LDA #128` proves **BNE store_cursor_ink**, replacing JMP only
   when the branch range is proven and N/Z are still those of the load.
   Preserve all entry/flag semantics; do not enable the prohibited mixed-asm
   cycle-changing peephole. This belongs in ordinary C26 CFG/branch lowering.
4. For the more structured spelling, `cursor-ink-173.s26:7421–7447` also shows
   BEQ/JMP scaffolding around the nested equality tests and separate arm joins.
   A general fallthrough-aware conditional layout/shared-successor pass should
   produce sweep 174's explicit-label graph before the above local/register
   analysis. Do not solve this by adding production assembly or a chess-only
   special case.

The flash BIT/BPL/BMI guards, masked final piece guard and sentinel exit already
emit the desired instructions in sweep 174. They do not need new optimization.
These fixes are specified, **not implemented**; no compiler or production test
files changed in this follow-up.

Independent semantic validation extracts both exact candidate bodies into a
standalone inline test with an empty-cursor call counter. It compares kind and
call count with a separately structured reference for **49,152 cases per
candidate**: all 256 piece byte values, all flash byte values across both sign
classes, four square values (0/63/127/255), source/destination/non-cursor
relationships, selected sentinel, valid 197/198 and refreshing on/off. The
reference derives piece classes by repeated subtraction, not the candidate
masks. The final warning-free compiler/assembler/linker/simulator run passes
**1/1**, exit 0, signal 0, in **0.73 seconds**, under the unchanged 45-second
simulator limit. Log, summary and status JSON were inspected.

Harness attempts are preserved, not silently replaced: sweep 175's ordinary
test runner cannot place outputs for an outside-tree relative test name;
sweep 176's manual pipeline exits 0 but is marked incomplete by the supervisor
because it lacks summary/progress records (its remainder-based reference also
warns). Sweep 177 replaces the reference remainder with subtraction but fails
because cc1 does not accept the driver-style `-Werror` option. Sweep 178 removes
that unsupported option and runs warning-free with exit 0, but its missing
progress record still makes supervisor status incomplete. Sweep 179 adds the
completion record only after all four pipeline commands succeed, with fresh
binary/log/status paths. No compiler build `-Werror` setting or test assertion
was relaxed.

The retained-source rebuild has identical full ROM, all **112 layouts and nine
stack metrics**, against the accepted sweep-172 candidate; comparison evidence
is `cursor-ink-178-retained-comparison.json`, with build
`cursor-ink-176-retained/`. SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
Tally remains **37 converted / 139 problematic / zero unvisited**; renderer
allowlist and independent 176-ID inventory assertions are unchanged.

All evidence is under `/home/opencode/chess-c26-conversion/`: isolated
`cursor-ink-{173,174}-{renderer,source,compile}.c26`, failed build logs and
their actual `.s26` outputs; generated `cursor-ink-175-functions.c26`, the
175/177/178 driver sources, 176–179 verifier scripts and pipeline artifacts,
all focused logs/status JSON, retained build and comparison JSON.
The fresh retained-source short gate passed **690 compile + 163 C26 e2e +
55 component/chess = 908 checks**, exit 0, signal 0, in **190.89 seconds**.
All three log summaries and final status JSON were inspected; the JSON summary
retains only the final 55-check phase. Evidence:
`cursor-ink-179-iteration.{log,json}` and its `-times.tsv`.
This is short-gate validation, not fresh full/native certification.
These notes and the retained block marker remain uncommitted;
nothing has been pushed.

## Follow-ups 180–185: implement cursor-selection graph lowering

The requested compiler fixes are now implemented in `compiler/compile_stmt.c`.
A bounded, forward-only ordinary-C26 selection graph promotes an unescaped
unsigned automatic byte local into A through constant definitions, conditional
gotos and empty C labels to one final direct-byte store. It proves the entire
region before emitting any code, intersects A identities and local-value facts
at every join, and requires a definition on every store-reaching path.

While the selected local is live in A, immediate byte comparisons use free X
(`LDX; CPX`) and bit-6/7 guards use BIT. Before selection, comparisons reuse A
only when all predecessors agree on the same ordinary storage byte. A constant
definition also proves N/Z for an immediately reachable goto, allowing BEQ/BNE
instead of JMP; normal assembler/linker range expansion remains enabled.
No instruction is transformed across a mixed-assembly boundary, and the
`compiler/emit.c` cycle-changing peephole restriction is unchanged.

The pass rejects calls, assembly, observable/ref/swapram or explicit-address
reads, signed/BCD values, valued increments/decrements, unknown incoming label
edges, backward edges, nonconstant definitions, escaping/later-used locals,
uninitialized joins, and guards that cannot preserve a live selected value.
The maximum graph is 64 nodes; larger or unsupported graphs retain ordinary
lowering. Source markers, ordinary source read/write metadata, readability and
writability checks are retained. It has no chess identifiers or fixed colors.

This accepts the explicit-flow sweep-174 C26, now installed in `renderer.c26`.
The source's labels establish the original fallthrough layout; a general
structured-tree-to-that-layout transformation for sweep 173 is still not
implemented. The accepted source is ordinary C26 with an ordinary local,
not an explicit-A workaround or new assembly. The final assembly-only exit
label is also an ordinary C label now.

Development evidence is preserved:

* Sweep 180's compiler build failed under unchanged `-Werror` because of a
  missing forward declaration and misplaced call-site insertion; both were
  corrected before executing candidates.
* Sweep 181 safely fell back because it excluded compiler-statically-allocated
  inline automatic slots. The lexical declaration/use proof already excludes
  storage modifiers and escapes; sweep 182 uses that proof instead and reaches
  the original ROM bytes. Its rejected predecessor and AST dump remain.
* Sweep 183's first focused run passed its executable check but failed two
  codegen assertions. One was final-STA whitespace. The other exposed a real
  proof bug: ordinary lvalue resolution also admits valued postfix updates.
  Explicit inc/dec exclusion now prevents dropping that side effect, with
  codegen fallback and executable zero/wraparound regressions. The failed
  evidence is not overwritten.
* Sweep 184 passed the four new graph checks. Sweep 185 adds the independently
  maintained chess inventory and reviewed assembly-allowlist checks and passes
  **6/6**, exit 0, signal 0, in **1.18 seconds**. Summary/status were inspected.

The fixtures cover exact one-load comparison sharing and X handoff, zero and
nonzero constant branches, live-A bit-6 preservation, all 256 gate values,
long-range branch expansion, all 49,152 cursor cases against the independent
arithmetic reference, and side-effect fallbacks. Negative codegen coverage
includes references, hardware reads, calls/escapes, external entries, backward
edges, assembly clobbers, live-A memory comparisons, later local uses,
undefined joins, signed guards and BCD guards.

Final result: block **73 -> 73 bytes**, `ui_color_prepare` **237 -> 237 bytes**,
identical full ROM, all **112 layouts and nine stack metrics unchanged**.
`cursor-ink-185-comparison.json` compares the old-compiler retained assembly,
updated-compiler assembly and updated-compiler final C26 candidate. SHA-256:
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
Actual output is `cursor-ink-185.s26:7414–7461`; it retains the original
instruction order, including shared source/destination A, BNE transfers after
nonzero constants and the LDX/CPX validity test with 70 still in A.

Removal is 36 instructions plus eight labels (including the final exit label):
**44 scanned statements**. Renderer allowlist: **472 statements**, hash
`29074076123d40f7f94d7ca56ddb953ddabbab39cf6a2711d7fb4e5b13caee13`.
The independent 176-ID inventory is unchanged.
Tally: **38 converted / 138 problematic / zero unvisited**.

During this work, the requested `git pull` on clean local `chess` fast-forwarded
to `5649ea71`, adding the bank-switching diagnostic splash image. The active
branch was also fast-forwarded without discarding conversion work. No push
was performed. The separately requested `test/mapper_hygiene.pl` is a full-e2e
test, excluded from iteration selection. Its parser/mutation self-tests pass;
its real-tree check correctly fails for missing 2K/4K signatures and incomplete
catalogs in five Markdown files. These existing omissions are not exempted,
and mapper ROM layouts have not been silently changed. Diagnostic logs are
`mapper-hygiene-{initial,complete}.log`; see `test/README.md` for usage.

Durable evidence under `/home/opencode/chess-c26-conversion/` includes all
`cursor-ink-180` through `cursor-ink-185` build/compile/focused logs and status
files, the failed and successful intermediate candidate builds, the AST dump,
`cursor-ink-185-{assembly-renderer,assembly-source,final-renderer,compile}.c26`,
final assembly output, `cursor-ink-185-{updated-assembly,candidate}/`, and the
three-way comparison JSON. The fresh supervised short gate passed
**692 compile + 165 C26 e2e + 55 component/chess = 912 checks**, exit 0,
signal 0, in **206.44 seconds**. All three log summaries and final status JSON
were inspected; the JSON summary retains only the final 55-check phase.
Evidence: `cursor-ink-185-iteration.{log,json}` and its `-times.tsv`.
The separately failing mapper hygiene check is excluded from this gate.
This is short-gate validation, not fresh full/native certification.
Changes remain uncommitted and nothing has been pushed.

## Follow-ups 186–188: square-to-rank conditional transform

Follow-ups 173–185 and the mapper hygiene test were committed as `d6a12f0f`
and fast-forward merged into local `chess`; nothing was pushed. The running
tally was **38 converted / 138 pending** before this next isolated block,
`renderer.c26:ui_color_prepare:26`.

Proposed and accepted C26:

```c
   if (refreshing) {
      goto square_rank_ready;
   }
   if (slot == 8) {
      goto square_rank_ready;
   }
   uint8_t rank_square := ui_square;
   if (flipped) {
      rank_square ^= 63;
   }
   rank := (rank_square & 56) >> 2;
   square_rank_ready:;
```

Sweep 186 legally links, but its actual output (`square-rank-186.s26:7355–7374`)
stores the initialized byte, loads the flip flag into A, reloads the byte for
XOR, stores it again, then reloads it for extraction. That grows the block
**24 -> 32 bytes**, and `ui_color_prepare` **237 -> 245 bytes**, changing ROM.
It was rejected despite fitting. Its source, assembly, build/map/ROM and logs
remain preserved independently of the accepted result.

Implemented a general compiler fix in `compiler/compile_stmt.c`: forward an
unescaped ordinary unsigned-byte snapshot through an independent conditional
constant `^=`, `&=` or `|=` update and a final byte-bounded ALU/right-shift
suffix. The proof covers three adjacent statements at function scope and
excludes every other lexical/assembly use, address escape or shadow of the
local. Hardware/ref/swapram/explicit-address operands, signed/BCD bytes,
valued updates, unsupported bodies, and a live compiler-bound X fall back.
Source/gate reads and destination writes retain semantic metadata and access
checks. The ordinary source stays in A, the ordinary truth gate uses X, and
the update and suffix consume A directly without spilling the snapshot.

The suffix proof permits only byte constants with AND/OR/XOR and right shifts
0–7. It deliberately excludes left shifts and complements so a wider
intermediate cannot accidentally be truncated before a later right shift.
No DRA extension, assembly helper, chess-specific constant/name or mixed-asm
peephole relaxation is involved. Inverted truth gates are supported too.

Sweep 187's candidate already has identical ROM bytes. Sweep 188 installs the
same C26 in the production source and compares old-compiler assembly,
updated-compiler assembly and updated-compiler final C26. The final actual
output (`square-rank-188.s26:7350–7365`) retains both entry guards followed by:

```asm
   lda ui_square
   ldx flipped
   beq native
   eor #63
   native:
   and #56
   lsr
   lsr
   sta rank
```

Result: block **24 -> 24 bytes**, `ui_color_prepare` **237 -> 237 bytes**,
identical full ROM, all **112 routine layouts and nine stack metrics unchanged**.
Three-way evidence: `square-rank-188-comparison.json`. SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.

Three new fixtures pin the XOR/rank sequence, inverted OR and conditional AND
forms, plus hardware/ref, signed/BCD, wider-intermediate, later-use and valued
expression fallbacks. Executable coverage checks all **65,536 source/gate byte
pairs** for both additional transform forms, and **786,432 rank/guard cases**
covering all source/flip bytes, refreshing 0/1/255 and slots 0/7/8/255. The rank
reference uses repeated subtraction and a separately computed mirrored rank,
not the candidate's XOR/mask/shift expression. Suppressed stores preserve an
independent sentinel. Postfix source and gate wraparound are checked separately.
The three new fixtures plus four selection-graph regressions pass **7/7**;
the final focused run adds the independent migration inventory and assembly
allowlist and passes **9/9**, exit 0, signal 0, in **6.21 seconds**. Both log
summaries and final status JSON were inspected.

Removal: 13 instructions and two labels, **15 scanned statements**. Renderer
allowlist: **457 statements**, hash
`165e120824bc176683dea10ec195283555e5f5c0f9c2e7d61ff222bdb1bc868b`.
The independent 176-ID inventory and assertions are unchanged.
**Running tally: 39 converted / 137 pending / zero unvisited (176 total).**

Durable evidence under `/home/opencode/chess-c26-conversion/` includes
`square-rank-186-{renderer,source,compile}.c26`, rejected `.s26` output and build;
187 tools/candidate/focused evidence; 188 final and assembly-baseline sources,
assembly output, tools/build/compile logs, comparison JSON, both complete build
directories and `square-rank-188-focused.{log,json}`. The fresh supervised short
gate passed **694 compile + 166 C26 e2e + 55 component/chess = 915 checks**,
exit 0, signal 0, in **208.34 seconds**. All three log summaries and final status
JSON were inspected; the JSON summary retains only the final 55-check phase.
Evidence: `square-rank-188-iteration.{log,json}` and its `-times.tsv`.
The separately failing mapper hygiene check remains outside iteration selection.
This is short-gate validation, not fresh full/native certification.
New changes remain uncommitted; nothing was pushed.

## Follow-ups 189–194: king-status ink and final table reads

The centered bank-switching diagnostic splash was committed and fast-forward
merged into local `chess` as `993cfffa`, separately from this conversion. Nothing
was pushed. The next original block, `renderer.c26:ui_color_prepare:27`, is now
C26 without changing `ui_king_status` or any of its artwork/carry callers:

```c
   if (refreshing) {
      goto status_ink;
   }
   if (ui_game & 2) {
      goto status_ink;
   }
   if (ui_glyph != 6) {
      goto normal_ink;
   }
   status_ink:;
   ui_king_status();
   if ($C) {
      kind := ((ui_piece & 8) ? 14 : 0) | 1;
   }
   normal_ink:;
   uint8_t ink_slot := slot;
   ui_colors[2] := ir_glyph[ink_slot];
   ui_colors[3] := ir_color[ink_slot];
```

The immediate `$C` test retains the existing machine carry ABI. It does not
replace the status routine with a value-return wrapper, introduce a new bank
bridge, or alter the returned artwork offset/Y convention. `ink_slot` is an
ordinary dead byte snapshot, not a new DRA expression form.

Isolated evidence under `/home/opencode/chess-c26-conversion/king-ink-*` retains
the original assembly and unsuccessful candidates:

- **189:** `ir_glyph[$X]` is not legal C26; the parser rejection is retained.
  The same-compiler assembly baseline builds successfully.
- **190:** legal ordinary slot reads and a mask/conditional local link, but
  grow the containing routine **237 -> 247 bytes**. The flag-goto expansion,
  stored/reloaded mask snapshot and repeated X loads are visible in `.s26`.
- **191:** a structured `if ($C)`, ordinary constant-arm ternary and dead
  local index snapshot improve the source but still grow **237 -> 245 bytes**.
  This is rejected, not treated as bank capacity being the endpoint.
- **192:** the two value/index lowering fixes reproduce the 45-byte block,
  but removing the procedure's last asm block lets a cycle-changing peephole
  shrink an earlier OR guard by three bytes. The **234-byte** routine and
  changed ROM are not accepted as byte-equivalent evidence.
- **193:** the general explicit-flag control-flow timing barrier restores
  the original guard layout. The block remains **45 bytes**, and the complete
  containing `ui_color_prepare` remains **237 bytes**.

General compiler changes, rather than executable assembly workarounds:

1. `compile_expr_flow.c` forwards the zero already in A on the false edge of
   an ordinary unsigned-byte mask's `condition ? byte_constant : 0`. It keeps
   the existing BIT-preserving palette path preferred and excludes signed,
   BCD, ref/hardware, pointer, side-effecting and wider-mask operands.
2. `compile_stmt.c` permits the existing X-backed dead-local tail allocation
   across fixed ordinary-byte stores from `plain_byte_array[that_local]`.
   Runtime-addressed/observable/aliased destinations, counter writes and
   different or valued-postfix indexes remain excluded. Both table reads now
   share one `LDX slot`; no local storage or extra X reload is emitted.
3. `emit.c` treats explicit DRA flag branches as programmer-managed control
   flow for the existing conservative cycle-changing size-relaxation policy.
   This strengthens the boundary; it does **not** relax the mixed-assembly
   restriction or disable ordinary pure-C control-flow optimization.

`king-ink-193/comparison.json` independently compares old-compiler assembly,
updated-compiler assembly and updated-compiler C26: the full ROM, all **112
routine load/size pairs** and all **nine stack metrics** match. SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
The original compiler executable is retained in the 189 evidence directory.
Follow-up 194 repeats this comparison with the final production-source snapshot
and rebuilt compiler: `king-ink-194/comparison.json` again confirms all three
equalities. Its playable ROM is `king-ink-194/final/vcs_chess.3e.bin`.

Four new fixtures pin exact mask/index output, conservative signed/ref/valued
fallbacks and the explicit-flag timing barrier. Executable coverage exercises
**1,048,576 piece/index/guard/carry cases**, checking independent probe-call
counts, suppressed-store sentinels, both table values and postfix index
wraparound. Side-effecting mask and wider-mask fallbacks are checked separately.
The final focused selection also includes the existing DRA flag and X-local
regressions: **7/7 pass** (`king-ink-193/focused-04.log`). Earlier fixture-only
failures (spacing, illegal cast spelling and a missing simulator-success trap)
are retained in the numbered focused logs; no timeout was raised.

Removal: **21 instructions and three labels**, 24 scanned statements. Renderer
allowlist: **433 statements**, hash
`e339d3a63b1800621c679e3833fe5724eb4720b24ba509b177a4aa566371aaa4`.
The independent 176-ID inventory and assertions are unchanged.
**Running tally: 40 converted / 136 pending / zero unvisited (176 total).**

The final short gate passes **697 compile + 167 C26 e2e + 55 component/chess =
919/919 checks**, exit zero. All three summaries were inspected in
`king-ink-193/iteration.log`; durations are in `iteration-times.tsv`.
This is not fresh full/native certification; the known
mapper/notice hygiene failures are not exempted or hidden. Conversion/compiler
changes remain uncommitted; the diagnostic centering is already merged.

## Follow-ups 195–198: isolated row-store address construction

Block 27 and its general compiler fixes were committed as `1e1bd6fe` and
fast-forward merged into local `chess`; nothing was pushed. The previously
merged centered diagnostic splash remains included. Block 28 is already C26,
so the next pending block is `renderer.c26:ir_store:29`.

These trials isolate block 29. They do not change `ui_king_ink`, the king-status
carry ABI or block 30's instruction sequence. The latter's backedge spelling
alone becomes `@user_ir_store_row` to target the candidate's C label. Stable
IDs, the independent inventory and the original production assembly remain
intact. Evidence directories are
`/home/opencode/chess-c26-conversion/store-address-{195,196,197,198}/`.

The first readable trial uses an ordinary physical-row snapshot, a byte-wrapped
`physical_row + ui_colors[4]`, the existing split-table word expression with
glyph/color byte addends, a typed-pointer store and explicit X/Y handoffs:

```c
   $X := 0;
   ir_store_row:;
   uint8_t physical_row;
   physical_row := $X;
   uint8_t row_index := physical_row + ui_colors[4];
   write_port := (uint8_t *)((uint16_t)ir_lo[row_index] +
      ((uint16_t)ir_hi[row_index] << 8) + ui_colors[2]);
   *write_port := ui_pixels[physical_row];
   row_index := physical_row + ui_colors[4];
   write_port := (uint8_t *)((uint16_t)ir_lo[row_index] +
      ((uint16_t)ir_hi[row_index] << 8) + ui_colors[3]);
   $X := physical_row;
   $Y := 0;
```

**195:** the old compiler incorrectly prefixes the retained assembly backedge
as `@inline_33_asm_user_ir_store_row`, while the C label is
`@inline_33_user_ir_store_row`. The assembler fails its `.same` constraint;
this diagnostic alone does not establish whether the target is out of range.
The failed source/log and actual generated `.s26` are retained.

**196:** a general inline namespace fix allows an assembly reference to a real
C label when no assembler-owned definition of that exact spelling exists.
Both colon labels and equals aliases retain their private namespace on a
collision. Strings and comments are ignored, and the existing C-goto-to-asm
bridge is preserved. The candidate backedge now resolves correctly, but the
expanded body genuinely exceeds the existing short-branch constraint. The
constraint is not weakened. Actual output contains **259 instructions** versus
the original block's **27**, including scratch words and `_shl16` calls.

**197:** attempted `$X := physical_row + ui_colors[4]` is outside the supported
DRA load surface. Its parse/lowering rejection is retained; no new general
DRA expression form is introduced as a workaround.

**198:** ordinary dead byte temporaries followed by legal `$X` loads and
adjacent captured-X snapshots enable the existing split-address lowering.
Both addresses now use the compact low-table ADC / high-table ADC-0 sequence,
but use X instead of Y, requiring a physical-row spill/reload. The data load
and pointer store still materialize `ptr0`, `arg0/arg1` and scratch. The body
has **50 instructions**; it assembles without changing `.same`, but fails
bank7 final page/alignment capacity. No candidate ROM or linked routine size
is claimed. `store-address-198/codegen-measurements.json` retains the measured
instruction counts and complete compared block output. The corrected counting
script treats no-operand instructions as separate lines.

Concrete remaining general lowering work, not a request to remove capacity
or timing checks:

1. Generalize captured-index split-table address lowering to Y, with both
   readonly byte tables using the same proven-dead local snapshot. Preserve
   byte wrap before indexing, the low-add carry into `ADC #0`, access metadata,
   evaluation counts and existing signed/BCD/ref/hardware exclusions.
2. Forward the physical-row X snapshot across those Y-only calculations and
   final X handoff without spilling or changing the incoming loop X value.
   Reject escapes, ambiguous aliases, X clobbers and intervening calls. Every
   retained backedge must repeat the capture before its consumers.
3. Lower `*ordinary_zero_page_byte_pointer := indexed_byte_value` stores through
   the pointed-to object directly as `LDY #0; LDA bytes,X; STA (pointer),Y`,
   not through a copied ptr0 and scratch value. This is a dereference store,
   not pointer assignment. Prove read/write permissions, unchanged pointer
   value and Y=0 on every edge: a 3E page-cross dummy read can itself be a RAM
   write, so a nonzero-Y substitute is not equivalent.

Required executable regression coverage for these remaining fixes includes
all row/addend wrap cases, carry from low to high address bytes, page-crossing
port writes with canaries, all nine physical rows, both king-status ink paths,
X/Y clobber fallbacks, and private/public label collisions at multiple inline
sites. No coupled value-return ink rewrite is accepted in place of these fixes.

The implemented namespace fix has a codegen fixture and an executable fixture
covering all **256 loop-count bytes at two inline sites**, including zero's
256-iteration wrap, plus an independent private-label collision check.
The new fixtures and original C-goto bridge fixture pass **3/3** in
`store-address-196/focused.log`. Original-compiler and updated-compiler assembly
baseline comparison (`store-address-198/comparison.json`) preserves the full
ROM, **112 routine layouts** and **nine stack metrics**; SHA-256 remains
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
The old compiler executable and original sources remain in the 195 directory.

Block 29 is **not converted**. Its production assembly and assembly fingerprint
are unchanged; only its migration-reason comment is updated. **Running tally:
40 converted / 136 pending / zero unvisited (176 total).** The namespace fix,
fixtures and this follow-up remain uncommitted. The short gate passes **698
compile + 168 C26 e2e + 55 component/chess = 921/921 checks**. All three
summaries were inspected in `store-address-198/iteration.log`; durations are
in `iteration-times.tsv`. This is not fresh full/native certification.
No existing assertions, raster oracles, timeouts,
bank capacities or deferred mapper/notice hygiene failures are weakened.

## Follow-ups 199–204: isolated ink store and row-loop tail

The block-29 namespace fix and retained-trial documentation were committed as
`54e890ad` and fast-forward merged into local `chess`. Nothing was pushed.
The next sequential original block is `renderer.c26:ir_store:30`; the starting
and ending tally for this follow-up is **40 converted / 136 pending**.

This trial changes only block 30 and the spelling of block 29's assembly loop
label to `@user_ir_store_row`. It keeps block 29's instructions, `ui_king_ink`,
the carry ABI, X as physical row and the incoming Y index intact. Proposed C26:

```c
   if (!$C) {
      $A := kind;
   }
   uint8_t row_ink;
   row_ink := $A;
   uint8_t port_index;
   port_index := $Y;
   write_port[port_index] := row_ink;
   uint8_t next_row;
   next_row := $X;
   next_row++;
   $X := next_row;
   if (next_row < 9) {
      goto ir_store_row;
   }
```

`port_index` captures the actual Y provided by retained block 29 (zero), rather
than extending DRA to general expressions or silently using a nonzero cartridge
write displacement. Every loop iteration executes the captures again.

Evidence lives under
`/home/opencode/chess-c26-conversion/store-tail-{199,200,201,202,203,204}/`:

- **199:** the legal isolated C26 trial exceeds bank7 page/alignment capacity.
  Actual output spills A, Y and X snapshots, builds `write_port + port_index`
  through ptr0/arg0/arg1 and scratch, and reloads the incremented row for both
  LDX and the comparison. Original assembly and the old compiler are retained
  in the same directory; the unchanged baseline builds successfully.
- **200–202:** general lowering work progressively removes the X snapshot
  spill and emits the original `INX / CPX #9 / BCC` tail. The initial matcher
  incorrectly rejected compiler-allocated activation entries as source-static
  locals; it now checks source declaration modifiers instead. Pointer matching
  also now resolves the bare identifier inside its `lvalue_base`. Debug logs
  and successive `.s26` output remain preserved; debug printing is removed.
  The unqualified chess pointer intentionally does not pass the zero-page proof,
  so these candidates still exceed bank7 capacity. No constraint is relaxed.
- **203:** a separate isolated trial adds an explicit `ram` qualifier to
  `write_port`. This gives the compiler a genuine zero-page storage proof and
  lowers the whole block to the original six instructions / **11 bytes**:
  `BCS; LDA kind; STA (write_port),Y; INX; CPX #9; BCC loop`.
  `ui_store` remains **107 bytes**. However, the qualifier routes the pointer
  into a different allocation section, moving it from **$D9 to $80** and
  changing full ROM bytes and routine layouts. The trial is **rejected**, not
  accepted on its local instruction match. The production pointer declaration
  is unchanged. `store-tail-204/rejected-203-comparison.json` retains both full
  maps' routine/stack data, ROM hashes and the differing-layout list.
- **204:** original-compiler versus final-compiler assembly-baseline comparison
  preserves every ROM byte, all **112 routine load/size pairs** and all **nine
  stack metrics**, recorded in `store-tail-204/comparison.json`. SHA-256 remains
  `54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
  `ui_store` remains 107 bytes at $19EB. Playable retained-source ROM:
  `store-tail-204/updated-assembly/vcs_chess.3e.bin`.

General compiler fixes implemented in `compile_stmt.c`:

1. Adjacent private unsigned-byte A/Y snapshots used only by one ordinary byte
   pointer subscript store can forward directly to `STA (pointer),Y` **only
   when the pointer storage is explicitly proven zero-page**. The pointer must
   be a plain named, directly stored byte pointer, not a ref, hardware binding,
   swapram object, runtime address expression, aggregate member or wider/BCD
   element. Preserve pointer-read and pointee-write permissions and semantic
   metadata. Captured Y is not assumed zero: ordinary-memory tests cover all
   Y values, while the chess port caller must continue to provide zero.
2. Adjacent private X snapshot / discarded byte increment / explicit X handoff /
   unsigned constant-bound goto guard can forward to `INX / CPX / BCC`. The
   constant bound may be any byte, including 0 and 255; increment wraps first.
   No label, call, clobber, address escape or observable later local use may
   intervene. Signed/BCD/wider comparisons keep the existing lowering. This
   does not extend the DRA expression or flag-condition surface.

Three new fixtures pin compact codegen and conservative unbound/high-pointer,
later-use, address-escape, interrupted-sequence, signed and wider-bound fallbacks.
Executable coverage includes all **65,536 A/Y byte combinations**, checking
the effective pointed-to byte across a page boundary, canaries, and preserved
A/X/Y registers. The observable-later-use fallback repeats all 65,536 pairs.
Additional cases check both carry-selected ink arms (512 cases), unbound-pointer
fallback (256 cases), and every incoming X byte against bounds 0/9/255 (768
cases), including 255-to-zero wrap. The final focused selection, including
existing label-bridge, DRA flag and X-local tests, passes **8/8** in
`store-tail-204/focused.log`. A fixture-only first run used an uncast 256 byte
bound; its expected compiler rejection is retained in the earlier build log.
The corrected test explicitly widens the operand; no timeout was raised.
The additional diagnostic-only `store-tail-204/permission-const.c26` is rejected
with `cannot write through const pointer 'port'`, preserving the permission
diagnostic even for the candidate capture/store shape.

Remaining requirement for accepting block 30: a **placement-preserving proof
or assertion-only zero-page storage contract** for the existing unbound
`write_port`, without changing its allocator section or other RAM layout.
Do not merely assume default BSS is zero-page: other machine descriptions,
explicit high-memory regions and multi-object link routing can invalidate that
assumption. Do not replace the pointer with an account-specific numeric RAM
address, relax ROM equality, or add executable assembly to the C26 candidate.
Any further compiler/contract work must repeat the old/new assembly and full
ROM/layout/stack comparisons and keep the independent RAM assertions intact.

**Block 30 is not converted.** Production blocks 29 and 30 and their assembly
fingerprint are unchanged; only block 30's rejection comment is updated. Tally:
**40 converted / 136 pending / zero unvisited (176 total).** Compiler fixes,
fixtures and this follow-up remain uncommitted. The final short gate passes
**700 compile + 169 C26 e2e + 55 component/chess = 924/924 checks**. All three
summaries were inspected in `store-tail-204/iteration.log`; durations are in
`iteration-times.tsv`. This is not fresh
full/native certification, and deferred mapper/notice hygiene failures remain
explicitly deferred rather than exempted.

## Follow-up 205: symbolic relocation is allowed; preserve branch-page timing

The user clarified the acceptance rule: **variable relocation alone is allowed**
when instructions otherwise match and every assembly/data reference follows the
symbol. Full ROM byte identity is not required for those relocation operands.
Numeric RAM addresses must not be hardcoded. This supersedes the relocation-only
rejection and assertion-only-storage-contract requirement in follow-up 204;
historical trial evidence remains unchanged.

An independent qualification-only assembly baseline was built at
`/home/opencode/chess-c26-conversion/store-tail-205/qualified-assembly/`. It
changes only `write_port` to `ram uint8_t *write_port` and retains both original
assembly blocks. Its full **112 routine layouts**, **nine stack metrics** and
row-loop branch timing match the original baseline despite the permitted
pointer relocation **$D9 -> $80**. Thus qualifying the pointer does not itself
require moving ROM routines. Existing references, including the search-context
address table and `ai_beta` alias, use `write_port` symbolically; no old-address
literal was found in chess C26/Perl sources.

The C26 tail has a different, real remaining issue: its generated `BCC` drops
the original `BCC.same` page constraint. This changes linker placement even
though every routine size is unchanged. Inspection of the actual linked bytes
finds:

| Variant | Row backedge | Taken cycles |
| --- | --- | --- |
| Original assembly | $1A4D -> $1A00 | 3 |
| Qualified-pointer original assembly | $1A4D -> $1A00 | 3 |
| Qualified-pointer C26 tail | $1A07 -> $19BA | 4 |

The C26 loop takes the backedge eight times, adding **eight cycles** to the
nine-row store. This is not solely a variable-address change and is not yet
accepted under the clarified rule. The remaining fix is to preserve the
assembly backedge's page/timing contract in general C26 lowering/layout, not
to invent a new zero-page declaration contract or freeze the pointer address.
No timing assertion or `.same` restriction has been relaxed.

`store-tail-205/comparison.json` records all layouts, stack metrics, hashes,
pointer addresses and decoded row-branch cycles across these three builds;
`compare.pl` reproduces the analysis. Production assembly remains intact;
**running tally: 40 converted / 136 pending / zero unvisited**. No new commit or
merge was made. The preceding 924-check gate predates this diagnostic follow-up;
no new full/native certification is claimed.

## Follow-up 206: qualified pointer and ordinary off-beam row tail

The user confirmed that off-beam code need not retain `.same`/`.cross` branch
constraints. This supersedes follow-up 205's page-cross-cycle rejection; visible
raster contracts and independent frame deadlines are unchanged.

The production candidate qualifies `write_port` as `ram uint8_t *` and converts
`renderer.c26:ir_store:30` to carry-selected ink, adjacent private A/Y captures,
a typed pointer store, and a private X snapshot/increment/handoff/guard. The
retained block-29 entry is exposed through `@user_ir_store_row`; its required
Y=0 cartridge-write ABI is unchanged. No executable assembly was added to
production. The tail remains **11 bytes** and `ui_store` remains **107 bytes**.

Evidence: `/home/opencode/chess-c26-conversion/store-tail-206/`.

- The candidate ROM matches trial 203 exactly, SHA-256
  `0de762386407ff375f4f95cfbad4291d4923428d4c7363af082b2c0da4bc9dff`.
- `layout-assessment.json` checks all **112 linked routine sizes** and **nine
  stack metrics** unchanged. The old/new compiler assembly baselines remain
  byte-identical at the original hash. Pointer qualification relocates RAM;
  ordinary off-beam branch placement relocates 26 routines without size growth.
- `symbolic-comparison.json` checks all **111 compiler-emitted procedures**
  (the linker supplies the additional startup routine), normalizing private
  label names, proven `kind`/`startup_scratch` alias spelling, address-width
  spelling and off-beam page policies. All instruction/operand sequences match.
- The first short gate passed 700 compiler and 169 C26 executable checks, but
  failed two chess checkers that still accessed board bytes at fixed `$80`.
  The initial broader run found the same assumption in the gameplay checker
  and an obsolete assembly-text substitution in the louvre fixture. Those
  failed runs remain in `iteration.log` and `native.log`, not hidden or counted
  as passing validation.
- Chess instruction-level oracles now locate all 32 board bytes through the
  linker symbol. Their write-protection guard checks that same complete range;
  expected legal moves, pixels, deadlines, budgets and pause checks are intact.
  The louvre fixture supplies diagnostic ink in A while retaining the actual
  production C26 pointer store and X tail. No production-assembly workaround.
- The relocated write-protection helper passes **294 positive/negative cases**
  across all 97 valid RIOT board placements, including both protected edges,
  non-board writes, invalid symbols and missing-symbol configuration. The
  updated random/timed checkers also pass against the original unrelocated ROM.
- The corrected board checkers pass the complete short gate: **700 compiler +
  169 C26 executable + 55 component/chess = 924/924**, in
  `iteration-symbolic.log`. The broader run also passes the production gameplay,
  level, mobility and flip CPU checkers for view 0 before native capture.
- Native capture exposed an unrelated TMPDIR assumption in the shared Xvfb
  harness: it looked for X11 sockets under the build TMPDIR, although Xvfb uses
  `/tmp/.X11-unix`. Socket lookup and shared display reservations now use X11's
  actual namespace, independently of executable/build temporary directories.
  A regression checks both paths with a private TMPDIR; no Stella code, native
  timeout, raster reference or assertion has been changed.
- `harness-focused.log` passes **3/3**: X display allocation, caller temporary
  paths and exhaustive chess navigation, including the relocated board oracle.
- The fresh short gate including that harness regression passes **924/924** in
  `iteration-final.log` (700 compiler, 169 C26 executable, 55 component/chess;
  all summaries inspected). The restarted broader chess run executes externally
  in tmux session `chess-store-tail-206-final`, with `chess-final.log`,
  `chess-final-times.tsv` and eventual `chess-final.exit` in the evidence
  directory. The initial externally launched run and its failures remain in
  `chess.log`. Test executables and playable ROMs use an evidence-local TMPDIR,
  not `/tmp`; only standard shared X11 sockets/reservations use system `/tmp`.

**Acceptance tally pending validation: 40 converted / 136 pending / zero
unvisited**, with block 30 staged as the candidate next conversion. No commit,
merge or push has been made. No fresh full/native certification is claimed.

## Follow-up 223: paired byte selection, stored-A guards and ordinary-RAM shifts

Block `rules.c26:ui_rules_special:2` is staged as readable C26. After validating
the en-passant occupant, it selects the castle home square/rights, validates the
two-square displacement and original king square, prepares the rook square and
direction, then checks castling rights. One private `special_probe` remains
shared with block 1; no additional local RAM is needed. The obsolete block-1
`$A` handoff is removed: its castle entry/condition is now C26 rather than an
opaque assembly consumer. Blocks 3/4 and their inline-safe completion label are
retained as assembly, with no additional assembly instructions or numeric RAM
addresses.

Three general compiler lowerings enable the conversion:

- Adjacent ordinary-byte assignment and conditional-goto comparisons retain the
  stored value in A. The store itself is preserved, including all alias/observer
  semantics. CMP preserves A across a prevalidated guard chain; load/ALU-produced
  N/Z can serve an initial zero test, but a preceding nonzero comparison forces
  a fresh CMP zero. No state crosses labels, calls, writes, hardware/ref reads or
  opaque assembly. RHS side effects retain generic lowering.
- Two constant ordinary-byte stores followed by a pure two-store conditional
  override are selected in X/A using a Y comparison before either final store.
  The condition must not alias either delayed destination, destinations must be
  distinct, and X-bound loops are excluded. An adjacent guard on the first
  stored byte can use CPX, with an optional masked copy via TXA. Read/write
  permissions and semantic-use metadata remain enforced for elided loads.
- Discarded assignments shifting an ordinary RAM byte into itself by a fixed
  1–7 bits use ASL/LSR memory instructions. This deliberately permits RMW bus
  writes only for ordinary RAM, not hardware, refs, indirect or runtime-address
  targets. Signed/BCD/mismatched/valued cases retain ordinary lowering. Const
  writes and pointer/cast access restrictions remain diagnosed. No mixed-asm
  peephole, branch-range or page-policy restriction is changed.

The new `can_compile_ordinary_direct_u8_expr` proof entry point exposes existing
expression eligibility checks without emitting code. All pattern preflights
complete before emission. An overly broad speculative exclusion of valued
increments in the existing scalar resolver initially disabled the shared-zero
exit recognizer; that exclusion was removed and confined to the new patterns.
The existing shared-zero fixture now passes unchanged. Initial compiler logs
retain missing-private-prototype errors under `-Werror` and intermediate bank6
capacity failures; no warning, budget or assertion was weakened.

The production and isolated candidate ROMs match at SHA-256
`66b4b1a464a1897556acd7a64a878dcb72d394b4c4e5c2b90242980f1beb8c06`.
They differ from the previous block-1 checkpoint
`03f15d85c1982b10b08b87b561dae00c1b4a0f1342d485e3b178aee0b12d3690`,
so broader chess validation is required. `ui_rules_step` is **804 -> 803 bytes**;
bank6 uses **1907 bytes**, leaving **13 free**. Total RAM remains **126 bytes**,
two free, and all **nine stack metrics** match exactly. All 112 linked layouts
are reported, not assumed equal. Of 111 emitted procedures, 109 match
symbolically; only `ui_rules_step` and pure-C `ui_animate` differ. The latter
returns to the equivalent duplicated-RTS guard form (**78 -> 79 bytes**).
All other 110 linked routine sizes match. The unchanged block-1 source is also
built with the new compiler to distinguish tool effects from block-2 source
effects; all builds/listings are retained.

Eight new fixtures cover paired selection/CPX/masked copying, A guard chains,
ordinary-RAM shifts, const errors and alias/effect/hardware fallbacks. Executable
checks cover **65,536 selector/target pairs**, all four selection comparison
forms, **65,536 arithmetic input pairs** including nonzero-compare then zero
tests, valued RHS effects, and all **256 byte inputs x seven shift counts x two
directions** against independent multiplication/division oracles. The expanded
focused selection passes **12/12**. Additional comparison-boundary/shared-target
fallback assertions are included in the final short gate. One initial codegen
fixture placed a branch target immediately after its guard, allowing legitimate
branch deletion; its original source/log are retained, and the corrected fixture
has an observable fallthrough store. No coverage or timeout was reduced.

`/home/opencode/chess-c26-conversion/rules-special-castle-223/` retains baseline
and candidate snapshots, all compiler/build logs, emitted assembly, symbolic and
layout/stack/image reports, tests and a prepared external `run-chess.sh`.
The first short gate (`iteration.log`) passes **717/717** compiler checks and
**175/176** executable checks; the added boundary assertions lacked explicit
byte casts on ternary results and were rejected by the normal signedness check.
The failed fixture is retained as `rejected-boundary-ternaries.c26`. Explicit
casts correct only the oracle assertions, without changing production code,
coverage, compiler diagnostics or timeouts. The rerun passes **948/948** in
`iteration-final.log` (717 compiler, 176 executable, 55 component checks).
Final conservative guards also exclude valued ++/-- assignment targets from
the new patterns; their compiler rebuild/final gate also passes **948/948** in
`iteration-verified.log`. The final production rebuild (`production-final/`)
matches the candidate ROM and preserves total RAM and all nine stack metrics.
Because the ROM changed from the preceding checkpoint, a fresh broader chess
selection is running externally in tmux `chess-rules-castle-223`, launched from
the repository `test` directory using `run-chess.sh`. Results are retained in
`chess.log`, `chess-times.tsv` and `chess.exit`.
Accepted tally **50 converted
/ 126 pending / zero unvisited**, with rules blocks 1/2 candidates 51/52.
No fresh full-suite/native or physical-console certification is claimed. These
changes are being committed/merged into local `chess` at the user's request as
a validation-pending checkpoint; nothing is pushed.

## Follow-ups 221–222: special-move entry and next tool boundary

After the renderer's final counted block, traversal continues at
`rules.c26:ui_rules_special:1`. It is staged as C26 using the existing compiler:
initialize special-move status, classify the piece, reject non-diagonal/nonempty
pawn destinations, validate the en-passant square/rank/adjacency/direction, and
set the fetch square. The original explicit byte-wrap arithmetic is retained.
One local `special_probe` is reused for piece kind, separation and landing
square, rather than introducing additional simultaneously reserved locals.
The non-pawn path explicitly restores `$A := special_probe` before its C goto:
the retained castle assembly consumes the masked kind in A. Its internal entry
and completion labels use ordinary inline-safe `@user_castle` and
`@user_special_done` namespaces. No assembly instruction is added, and the
remaining three original assembly blocks keep their original inventory IDs.

Initial source forms are retained: the direct scalar/guarded-arithmetic form
overflows bank6; the split landing/direction form overflows RAM; a three-local
reused-direction form links but grows total RAM by two bytes. The final
single-probe spelling links with **unchanged 126-byte RAM usage**, two bytes
free, and all **nine stack metrics unchanged**. Bank6 grows **1880 -> 1908
bytes**, leaving **12 bytes**; `ui_rules_step` grows **776 -> 804 bytes**.

The production image matches the final isolated candidate at SHA-256
`03f15d85c1982b10b08b87b561dae00c1b4a0f1342d485e3b178aee0b12d3690`.
It differs from the preceding checkpoint
`60d94b413091bca6ece8bca879d0d6e867c5a1338523c0822a178b52e113e348`,
so it requires broader chess validation under the updated policy. The comparison
reports all 112 linked layouts rather than asserting equality. Besides
`ui_rules_step`, the pure-C `ui_animate` routine shrinks **79 -> 78 bytes**:
its emitted tail uses an equivalent inverted branch instead of a duplicated
RTS after the guard. The emitted comparison was inspected; the other differences
outside `ui_rules_step` are generated scratch-identifier renumbering in
`ai_make`, `draw_refresh`, `draw_splash` and `startup_work`. The comparator's
initial unchanged-unrelated-size assertion exposed `ui_animate`; its final
report accepts only these two exact before/after size pairs and still enforces
all nine stack metrics. No compiler or mixed-assembly peephole policy changes
were made. Existing deadlines, search budgets, assertions and raster references
remain mandatory.

Three isolated C26 candidates for `rules.c26:ui_rules_special:2` all overflow
pinned bank6: direct scalar castle state; a shared-probe spelling with byte
addition in place of the fixed shift; and expanded forward guards with a
separately stored rights-mask test. General compact guarded home/rights
selection, byte-expression guard lowering, and dead-byte accumulator/register
forwarding are needed before continuing. No rejected block-2 code is promoted.
This is the requested stop boundary; no compiler, assembler or linker work was
performed.

Sources, emitted assembly, linked builds, rejection logs and comparison reports
are retained under
`/home/opencode/chess-c26-conversion/rules-special-entry-221/` and
`/home/opencode/chess-c26-conversion/rules-special-castle-222/`.
The three migration/assembly-inventory checks pass in `checks.log`, and
`git diff --check` passes. The short gate passes **940/940** in follow-up 221's
`iteration.log` (712 compiler, 173 executable and 55 component checks).
Because the ROM changed, a fresh broader chess selection is running externally
in tmux `chess-rules-entry-221`, launched from the repository `test` directory
using `run-chess.sh`. Results are retained in `chess.log`, `chess-times.tsv`
and `chess.exit`. Accepted tally
**48 converted / 128 pending / zero unvisited**, with candidates 49–51 pending.
No fresh full-suite/native or physical-console certification is claimed.
Changes are uncommitted/unmerged; nothing was pushed.

## Follow-up 220: compact word increment and byte-slice goto guards

After committing/merging the prior checkpoint as `7ae20533`, block
`renderer.c26:ui_flip_work:39` is staged as readable C26: decrement rank,
increment the unsigned word offset, test high/low byte completion with backward
gotos, reset the row state, and update dirty/completion state. `ui_flip_work`
now contains no assembly. The earlier failed word, expanded-add and byte-address
trials remain in follow-up 219; no numeric address or assembly workaround is
introduced.

The compiler lowers a discarded bare unsigned binary-word prefix/postfix
increment of ordinary direct storage to `INC low / BNE ready / INC high`.
The complete storage/type/shape check precedes emission, with normal read/write
permission checks and semantic-use metadata. Valued increments, pointer/ref/
hardware accesses, indexed/member targets, signed/BCD types and runtime
addresses retain generic lowering. Only statement-position increments use the
new path; an increment wrapped directly by a label retains the existing label
lowerer. The fixture puts an explicit empty statement after its backward label
to exercise the intended statement-position path.

Conditional-goto guards can now use the existing proven unsigned binary-integer
byte-slice classifier. This yields direct byte loads/comparisons/branches for
casts such as `(uint8_t)(offset >> 8)` and `(uint8_t)offset`; zero comparisons
consume load-produced Z directly. The proof rejects non-byte-aligned shifts,
out-of-range slices, signed/BCD sources, pointers, refs and hardware sources.
The assembler retains ordinary branch-range handling; no branch-range/page
policy or mixed-assembly peephole restriction was relaxed. General high-byte
pointer-view increment lowering is unnecessary for this conversion and remains
unimplemented.

The baseline, unchanged source with new compiler, isolated compact candidate
and production images match every byte at SHA-256
`60d94b413091bca6ece8bca879d0d6e867c5a1338523c0822a178b52e113e348`.
All **112 linked routine layouts**, bank usage and **nine stack metrics** match;
`ui_flip_work` remains **90 bytes** with **35 bytes** free in bank5.
Follow-up 220 retains sources, logs, emitted assembly and linked builds under
`/home/opencode/chess-c26-conversion/flip-work-tail-220/`; `comparison.json`
records the exact comparison using follow-up 217's strict comparator.

Four new fixtures cover exact compact output and backward guards, const-write
errors, valued/hardware/indexed/side-effectful-guard fallbacks, and executable results for all
**65,536 word values**, including prefix/postfix wrap and byte guard decisions.
The executable oracle uses subtraction rather than the optimized increment.
The expanded focused selection passes **7/7** before final conservative
bare-target restriction/indexed fallback coverage; the final short gate will
cover that restriction. The initial exact-code fixture attached the increment
directly to a label, so ordinary label lowering retained the generic update;
that failed output is retained in `guard-test.s26`/`focused.log`. Initial build
logs also retain a missing `<limits.h>` failure under `-Werror`, then a capacity
trial before the statement-expression dispatch was connected to the new path.
These were fixed without relaxing compiler warnings or validation requirements.

The initial short gate passes **940/940** in `iteration.log` (712 compiler,
173 executable and 55 component checks). The final rebuild/rerun covering the
last conservative target restriction and additional fallback assertions also
passes **940/940** in `iteration-final.log`. The final production rebuild
(`production-final/`) matches the same ROM, 112 layouts and nine stack metrics.
A fresh external selected chess run is running in tmux `chess-work-tail-220`,
launched from the repository `test` directory using `run-chess.sh`, covering
blocks 38/39 together. Results are retained in `chess.log`, `chess-times.tsv`
and `chess.exit`. Accepted tally **48 converted / 128 pending / zero
unvisited**, with blocks 38/39 staged as candidates 49/50. No fresh full-suite,
native or physical-console certification is claimed. At the user's request,
the compiler/block-39 work is being committed and merged into local `chess`
as a validation-pending checkpoint; nothing is pushed.

## Follow-ups 218–219: viewpoint-work entry and next tool boundary

Block `renderer.c26:ui_flip_work:38` is staged as C26 using the existing
compiler. The rank bound remains 18; one private byte samples `INTIM` exactly
once, and two unsigned guards reject values at least 128 or below 41. This
retains the original sign/range test for every timer byte and avoids two
hardware reads across a RIOT tick or rollover. An explicit byte cast selects
the low byte of `offset` for `slot`. The existing assembly tail's branch
targets use the ordinary `@user_flip_next` / `@user_flip_done` C-label bridge
namespace; no assembly instruction or workaround is added.

The isolated unsigned candidate and production images match at SHA-256
`60d94b413091bca6ece8bca879d0d6e867c5a1338523c0822a178b52e113e348`.
This is intentionally not the baseline image: `ui_flip_work` grows from
**84 to 90 bytes**, and bank5 usage grows **1879 -> 1885 bytes**, leaving
**35 bytes** free. All other 111 linked routine sizes and all nine stack metrics
remain unchanged. All 111 emitted procedures were compared: 109 match
symbolically, `ai_make` differs only in the generated scratch identifier
`__vcsc_scratch_10` becoming `__vcsc_scratch_11`, and `ui_flip_work` has the
intended guard/label changes. The timer path adds a private store/reload and an
unsigned comparison (eight nominal cycles on the non-page-crossing path);
off-beam cycle equality is not required, but existing frame deadlines still are.
No budget, timer threshold, timeout, stack bound or raster reference changes.

`/home/opencode/chess-c26-conversion/flip-work-guards-218/` retains baseline,
signed/unsigned/masked source variants, compiler output, linked builds,
production build, `compare.pl`/`comparison.json` and `symbolic-comparison.json`.
The signed-cast form overflows bank5; the masked form also links but the clearer
unsigned guard form is retained. The initial baseline command omitted `VCS_DIR`
and failed before compilation; its log is preserved separately from the
successful baseline build. The first exact-image comparison correctly rejected
the changed ROM; the retained report explicitly records intentional changes
and still enforces stack equality and unchanged unrelated routine sizes.
The retained `check-entry.pl` executes the actual emitted entry instructions
with a small instruction model: all **65,536 rank/timer pairs** and a further
**256 low-offset values** match baseline work decisions, slot transfers and
timer-read counts (**65,792 cases**). This is a guard-specific host check, not
native or frame-deadline certification. The three migration/assembly-inventory
checks pass in `checks.log` after correcting the evidence-tag comment.

Block `renderer.c26:ui_flip_work:39` remains assembly. Follow-up 219 tried
whole-word `offset++`, explicit `offset := offset + 1`, then explicit low-byte
increment plus a legal symbolic high-byte address-view increment. All three
compiled forms overflow pinned bank5.
The former expands the word update through scratch copies and add-with-carry;
the latter materializes the symbolic high-byte address through scratch/pointer
setup and indirect read/add/store. Backward high/low byte guards also emit
inverted branches plus jumps rather than the compact assembly branches.
An initial cast-expression indexing spelling was rejected by the parser and
is retained separately, not counted as a capacity trial. Sources, emitted
assembly and rejection logs are retained under
`/home/opencode/chess-c26-conversion/flip-work-tail-219/`.

This is the requested stop boundary: compact high-byte address-view increments,
word increments and backward byte-guard lowering need general compiler work.
No tool changes were made. Block 38 remains candidate 49 pending the short gate
and broader selected chess validation; accepted tally **48 converted / 128
pending / zero unvisited**. The first short gate passed 935/936 checks but
rejected the new migration marker's `follow-up 218` wording: the checker requires
`sweep-218`. The comment is corrected without changing executable code or the
checker. That run is preserved in `iteration.log`; the rerun passes **936/936**
in `iteration-final.log` (709 compiler, 172 executable, 55 component checks).
The broader selected chess run is now running externally in tmux
`chess-work-guards-218`, launched from the repository `test` directory using
`run-chess.sh`; results are recorded in `chess.log`, `chess-times.tsv` and
`chess.exit`. Acceptance remains pending that run.
No fresh full-suite/native or physical-console certification is claimed.
Changes are uncommitted/unmerged; nothing was pushed.

## Follow-up 217: indexed-byte shift dispatch and descending loops

Block `renderer.c26:ui_flip_build:37` is staged as C26. A private unsigned byte
starts at row 8, with forward C guards selecting right, left, double-left or
unchanged pixels. Each transform is an explicit indexed assignment followed by
byte decrement and a `< 128` post-test. This spelling preserves the original
descending row order and byte-wrap termination without adding DRA syntax.

The compiler now recognizes a validated private-index transform suffix:
ordinary byte equality guards with internal forward targets, one optional dead
masked byte selector, fixed 1–7-bit indexed unsigned-byte transforms, and
post-tested descending loops. The index is initialized once in X. The selector
may remain in A through immediate equality guards, with ordinary-source load
reuse; labels and loops invalidate A state. Each shift uses one indexed read,
accumulator shifts, one indexed write, then `DEX / BPL`. No memory RMW opcode
or extra hardware-visible write is substituted. Returns use normal contextual
return lowering rather than assuming a standalone RTS in inline/main contexts.

The entire suffix is proved before emission. Extra body effects, observable
counter/selector slots, assembly escapes, hardware/address-bound guard reads,
external predecessors into suffix labels, unsupported types/operations and
clobbered masked-selector state fall back. Const-write and cast-qualifier
diagnostics remain enforced. Earlier function mentions/shadows are rejected;
no selection branch can enter a guard assuming an unmaterialized local in A.
The change does not relax `compiler/emit.c`'s mixed-assembly peephole policy.

The isolated candidate and production build reproduce **every ROM byte** of
the baseline at SHA-256
`03fe23da28887d521f6c862365188f347466a4cba28a10527270239d2b85e7e5`.
The unchanged source also builds identically with the new compiler. All **112
linked routine layouts**, **nine stack metrics** and bank usage match;
`ui_flip_build` stays **262 bytes**, with block 37 **45 -> 45 bytes**. This ROM
is also identical to follow-up 215's block-36 production candidate. No additional
RAM qualification, storage, numeric address or production assembly is added.

`/home/opencode/chess-c26-conversion/flip-row-shifts-217/` retains original and
candidate snapshots, original/new-compiler/candidate/production builds, emitted
assembly/listings, and reproducible `compare.pl`/`comparison.json`. Follow-up
216 and sweep-060 rejections are preserved. Four new tests cover exact output,
live/escaped/side-effect/hardware/clobbered-selector/external-entry fallbacks,
const writes, and executable results for all **65,536 selector/input pairs**.
Executable coverage checks nine pixels, X/Y/A and carry/zero/negative flags,
plus zero/maximal nonnegative counters and seven-bit shifts. The expanded
focused selection passes **12/12** in `focused-final.log`.

The first short gate (`iteration.log`, retained as `iteration-rejected.log`)
passed 709 compiler checks but the new exhaustive test exceeded the unchanged
45-second simulator limit under suite load. Its reference computation now
precomputes independent wide-arithmetic lookup tables once; all 65,536 cases,
nine-pixel/register/flag assertions and the timeout remain unchanged. The
repeated-arithmetic fixture is retained as `repeated-reference-timeout.c26`.
The new short gate passes **936/936** in `iteration-final.log`: 709 compiler,
172 executable and 55 component checks, with no failures. The older follow-up-215 tmux run
has no completion status and its tmux server is absent; it is not accepted
evidence. The fresh external selected chess run, launched in tmux
`chess-row-shifts-217` from the repository `test` directory using
`run-chess.sh`, passes **16/16**, with exit status **0**, covering both block-36
and block-37 conversions. Results are retained in `chess.log`, `chess-times.tsv`
and `chess.exit`. Blocks 36/37 are accepted as conversions 47/48; the tally is
**48 converted / 128 pending / zero unvisited**. No fresh full repository-suite
or physical-console certification is claimed. At the user's request, this
follow-up is being committed and merged into local `chess`; nothing is pushed.

## Follow-up 216: stop at row-shift tool boundary

The user requested continuing with existing tools until the next block needing
tool changes. That is immediately `renderer.c26:ui_flip_build:37`; no additional
block was converted in this pass, and **no compiler/tool changes were made**.

The original block shifts each of the nine bitmap rows left twice for rank
margins, left once for alignment 1, not at all for alignment 2, and right once
otherwise. Its descending X loops and common selection remain production
assembly. Four isolated legal C26 trials were compiled:

1. Signed descending loops with indexed compound shifts.
2. Unsigned ascending loops with indexed compound shifts, allowing the current
   counted-loop X allocator rather than depending on signed-loop lowering.
3. Ascending loops with expanded assignments and explicit byte casts.
4. Ascending loops with expanded assignments without redundant casts.

All four fail pinned bank0 capacity, without relaxing its size, layout or any
other constraint. The unsigned compound form keeps loop counters in X, but
still constructs addresses through scratch pointers and invokes `_shl8`/`_shr8`
for the shifts. Expanded forms do not eliminate all helper/address overhead.
Future general work needs compact indexed fixed-byte shift read/modify/write
lowering, descending signed/sentinel loops, and shared masked-selection/index
initialization. No such tool changes were attempted in this pass.

Evidence under `/home/opencode/chess-c26-conversion/flip-row-shifts-216/`
retains the original source/build; all four source variants and rejection logs;
actual generated source/emitted assembly for each; and reproducible
`count-emitted.pl`/`emitted-counts.json`. Instruction counts describe compiler
output only, not successful linked sizes. The previous sweep-060 evidence is
retained. Only this ledger and block 37's explanatory comment change in the
production worktree; the assembly inventory and all executable code remain
unchanged. No new full/native or physical-console certification is claimed.

Block 36 remains pending broader validation from follow-up 215; the latest
inspected evidence has no `chess.exit` and only three reported passes. This pass
does not infer acceptance from that incomplete log or advance the tally:
**46 converted / 130 pending / zero unvisited**. New documentation/comment
changes are uncommitted.

## Follow-up 215: captured-Y typed-pointer artwork copy

Block `renderer.c26:ui_flip_build:36` is now staged as C26. Existing direct
guards preserve the original 8/9-row choice and explicit ninth-row clearing.
The byte-index loop captures Y, introduces a typed const-byte view of `operand`,
and uses a post-tested ascending destination counter. The C labels preserve
the original fallthrough/branch layout; the empty statement at the read label
keeps the following declaration a separate statement rather than the label's
AST child. The historical sweep-062 and follow-up-214 rejections remain intact.

The new compiler recognizer is general, not chess-specific: an adjacent private
Y capture, dead typed byte-pointer alias of a proven-zero-page unsigned word,
constant byte counter and three-statement do/while copy. It validates the
complete shape before emitting `LDX / LDA (pointer),Y / STA array,X / INY` (or
`DEY`) `/ INX / CPX / BCC`. Bounds may be ordinary direct bytes or constants;
post-test semantics, zero bounds, byte wrap and read/write order are preserved.
Calls, body effects, live/assembly-visible locals, address-bound objects,
unproven pointer storage and unsupported forms fall back. Pointer access must
match the cast, and const-write/access-conversion diagnostics remain enforced.
There are no DRA, mixed-assembly peephole or language-syntax changes.

`operand` now has explicit `ram` qualification, proving zero-page storage
without numeric addressing or extra RAM. It moves `$D9 -> $80`, `write_port`
moves `$80 -> $82`, and `board` moves `$82 -> $84`; all references remain
symbolic. The baseline and new-compiler/original-source ROMs match exactly.
Candidate and production match **111 emitted procedures** after normalizing
aliases, labels and permitted off-beam page policies. All **112 linked routine
layouts**, **nine stack metrics**, bank usage and the **262-byte**
`ui_flip_build` are unchanged; block 36 stays **34 bytes**. No full-ROM equality
claim is made across the permitted RAM relocation.

Evidence is retained under
`/home/opencode/chess-c26-conversion/flip-art-copy-215/`: isolated original and
candidate sources, baseline/new-compiler/candidate/production builds, actual
emitted assembly and linked listings, symbolic/layout comparisons and rejected
early trials. Initial trials missed the pattern because a label wrapped the
capture declaration, and because a short alias name conservatively matched an
unrelated assembly label. The final source uses a separate label statement and
an unambiguous local name; the observer proof was not weakened.

New tests check exact output, live/escaped/side-effect/unproven-address fallbacks,
const writes and access-conversion rejection. Executable coverage exercises all
256 Y offsets, eight bounds including zero/255, both index directions, wrapped
destination starts, result registers and carry/zero/negative flags, overlapping
source/destination ordering, and observable fallback state. The expanded fallback
fixture explicitly places its retained pointer in zero-page, as required by its
generic indirect read; the failed unqualified 6502 fixture is preserved in the
evidence rather than silently discarded. The focused selection passes **9/9**
in `focused-qualified.log`.

`iteration.log` passes **932/932**: 706 compiler, 171 C26 executable and 55
component/chess checks. All three summaries were inspected. Broader chess
validation is running externally in tmux session `chess-art-copy-215`, with
`chess.log`, `chess-times.tsv` and eventual `chess.exit` in the evidence directory.
Block 36 remains a candidate at **46 converted /
130 pending / zero unvisited** until validation completes. No fresh full-suite
or physical-console certification is claimed. The user requested committing
and merging follow-up 215 into local `chess` as a shutdown checkpoint while
broader validation is still pending. At that checkpoint, **3/16** selected
chess checks have reported passes and `chess.exit` does not yet exist. This
checkpoint does not accept block 36 or advance the tally. If shutdown interrupts
the external run, rerun it before final acceptance; retained logs are not a
completed validation result.

## Follow-ups 212–214: existing-tool conversions and next compiler blocker

At the user's request, this pass makes **no compiler or other tool changes**
and stops at the first block that needs them.

- **Block 34** (`ui_flip_build` rank-art address, follow-up 212):
  `operand := (uint16_t)&ui_flip_labels[0];` emits the original four
  instructions, **8 -> 8 bytes**. The earlier sweep-053 rejection is retained.
- **Block 35** (text-offset/Y handoff, follow-up 213):
  `uint8_t text_offset := (uint8_t)(value << 3);` followed by
  `$Y := text_offset;` emits the original load, three shifts and Y transfer,
  **6 -> 6 bytes**. This reuses the nested-local forwarding from `51737219`;
  the earlier sweep-026 rejection is retained.
- **Block 36** (indexed artwork copy, follow-up 214): **still assembly**.
  The first cast-expression-index spelling was a syntax rejection, not an
  optimization result. A legal C26 version instead captures Y into a byte,
  aliases `operand` with a typed const-byte pointer, retains the 8/9-row count
  and explicit ninth-row clearing, and copies into `ui_pixels` with a byte
  loop. This compiles but fails the pinned bank0 capacity check. Its actual
  emitted assembly spills the Y snapshot, copies both pointer bytes, stores
  the row counter and reloads indices around each indirect read/direct store.
  Future general lowering needs captured-Y lifetime forwarding, dead pointer
  alias forwarding and a dynamic-bound X/Y copy loop. No tool changes were
  attempted and no bank/assertion/RAM limits were relaxed.

Evidence is isolated under `flip-labels-212/`, `flip-text-offset-213/` and
`flip-art-copy-214/` in `/home/opencode/chess-c26-conversion/`: original and
candidate sources, actual builds/maps/listings, rejection logs, preserved
generated source and `typed-pointer/emitted.s26`. The evidence-only driver
wrapper preserves failed-build compiler output; it does not modify any tool or
production source. The combined `accepted-comparison.json` verifies all six
accepted baseline/candidate/production images byte-for-byte at SHA-256
`0de762386407ff375f4f95cfbad4291d4923428d4c7363af082b2c0da4bc9dff`,
with **112 routine layouts**, **nine stack metrics** and the **262-byte**
`ui_flip_build` unchanged. The independent original 176-block inventory and
historical trial ledgers remain intact.

The combined short gate passes **927/927** in `flip-art-copy-214/iteration.log`:
702 compiler, 170 C26 executable and 55 component/chess checks. All three
summaries were inspected. Blocks 34/35 are accepted as conversions 45/46;
the tally is **46 converted / 130 pending / zero unvisited**.
No fresh native/full-suite or physical-console certification is claimed.
These source/documentation/assembly-inventory changes were committed and merged
into local `chess` as `ad828b9f`; nothing pushed.

## Follow-up 211: flipped-board file-art address setup

Stable ID `renderer.c26:ui_flip_build:33` now uses a symbolic address:

```c
         operand := (uint16_t)&ui_flip_files[0];
```

The current general address lowering emits exactly the original four
instructions, **8 -> 8 bytes**. `ui_flip_build` remains **262 bytes**, with no
compiler change required. The historical sweep-052 rejection is preserved;
it measured an earlier compiler, not this successful follow-up.

`/home/opencode/chess-c26-conversion/flip-files-211/` retains isolated baseline
and candidate sources, their builds, the actual production-source build,
maps/listings and reproducible `compare.pl`/`comparison.json`. All three ROMs
match every byte at SHA-256
`0de762386407ff375f4f95cfbad4291d4923428d4c7363af082b2c0da4bc9dff`;
all **112 routine layouts** and **nine stack metrics** match exactly. No
numeric address, additional assembly, RAM growth or relaxed constraint was
introduced. The assembly inventory records the four removed instructions.

The short gate passes **927/927** in `flip-files-211/iteration.log`: 702 compiler,
170 C26 executable and 55 component/chess checks. All three summaries were
inspected. The tally is **44 converted / 132 pending / zero unvisited**. The identical
ROM preserves earlier native evidence, but no fresh native/full-suite or
physical-console certification is claimed. Block-33 changes are uncommitted.

## Follow-up 210: flipped-board piece-art offset and Y handoff

Stable ID `renderer.c26:ui_flip_build:32` now uses a named byte temporary:

```c
      uint8_t art_offset := (uint8_t)((value << 3) + value);
      $Y := art_offset;
```

The initial local-variable trial reproduced sweep-025's **262 -> 265-byte**
routine growth: nested blocks did not qualify for existing dead-byte-to-X/Y
forwarding. A direct expression in `$Y := ...` was also tried and correctly
rejected by the existing DRA restriction. That restriction was not expanded.
Both rejected trials and the original production source are retained under
`/home/opencode/chess-c26-conversion/flip-offset-210/`.

The general compiler change extends the existing adjacent automatic-byte and
X/Y-consumer proof to nested statement lists. It scans the **whole function**,
excluding only the declaration and its adjacent consumer, for all other C
mentions, shadow declarations and assembly spellings. Live, persistent,
address-bound, ref, non-byte and otherwise unsupported cases retain ordinary
storage. Initializers still require the existing safe direct-byte expression
classifier; no mixed-assembly peephole policy changes were made.

The final code is the original `LDA / ASL / ASL / ASL / CLC / ADC / TAY`:
**9 -> 9 bytes**, with `ui_flip_build` still **262 bytes**. Baseline,
isolated candidate and production candidate match every ROM byte at SHA-256
`0de762386407ff375f4f95cfbad4291d4923428d4c7363af082b2c0da4bc9dff`;
all **112 routine layouts** and **nine stack metrics** match. Evidence includes
the builds, maps/listings, reusable `compare.pl` and `comparison.json`.

New tests cover nested if/loop X/Y code generation, live/assembly-visible/static
fallbacks, and executable results for all 256 input bytes, including overflow,
carry/zero/negative flags, untouched registers and a skipped conditional arm.
The focused selection passes **8/8** in `focused-final.log`. The initial exact
assembly test expected `asl a` rather than this emitter's canonical `asl`;
that spelling was corrected, with the failure retained in `focused.log`.

The required short gate passes **927/927** in `iteration.log`: 702 compiler,
170 C26 executable and 55 component/chess checks. All three summaries were
inspected. Block 32 is accepted at **43 converted / 133 pending / zero unvisited**. The ROM
is identical to the earlier broader validated chess image, but no fresh native
or full repository-suite certification is claimed. Committed and merged into
local `chess` as `51737219`; nothing pushed.

## Follow-up 208: flipped-board piece-art address setup

The next stable ID is `renderer.c26:ui_flip_build:31`. Its isolated C26 is:

```c
      operand := (uint16_t)&ui_art[0];
```

The current general address lowering now emits exactly the original four
instructions: immediate low-byte load, zero-page `operand` store, immediate
high-byte load, and zero-page `operand + 1` store. The block remains **8 bytes**
and its containing `ui_flip_build` remains **262 bytes**. The multi-bank
`ui_art` binding still resolves to the correct bank-0 copy; no numeric RAM or
artwork address was added. No compiler change was needed in this follow-up.

`/home/opencode/chess-c26-conversion/flip-art-208/` retains the original source,
isolated candidate source, both builds, actual linked listings, a production
build and reproducible `compare.pl`/`comparison.json`. All four compared ROMs
(baseline, isolated candidate, production candidate and previously validated
block-30 ROM) are byte-identical at SHA-256
`0de762386407ff375f4f95cfbad4291d4923428d4c7363af082b2c0da4bc9dff`;
all **112 routine layouts** and **nine stack metrics** also match exactly.
This preserves the historical rejected sweep-027 rather than editing its
earlier measurements.

The new short gate passes **924/924** in `flip-art-208/iteration.log`: 700
compiler, 169 C26 executable and 55 component/chess checks; all three summaries
were inspected. Block 31 is accepted as the 42nd conversion. The tally is
**42 converted / 134 pending / zero unvisited**. The previous broader
chess selection finished **16/16 passed**, including its complete UI cases;
its ROM is identical, but that is not a fresh native run of this source edit.
The block-31 changes have not been committed or merged.

## Follow-ups 152–154: copy-write loop and byte-offset tail

Validated work through follow-up 151 was committed as `01a372ba` and
fast-forward merged into local `chess`; nothing was pushed. The next independent
block is `renderer.c26:ir_copy:11`. Its readable sweep-152 candidate is:

```c
   uint8_t copy_index := 0;
   do {
      *write_port := ui_pixels[copy_index];
      write_port++;
      copy_index++;
   }
   while (copy_index != source);
   *(uint8_t *)&offset += source;
   if ((uint8_t)offset >= value) {
      *(uint8_t *)&offset := 0;
      (*(uint8_t *)((uint8_t *)&offset + 1))++;
   }
   CHESS_ROM_SELECT := 4;
```

The do/while preserves the original 256 iterations when `source` is zero.
The low-byte update intentionally wraps **before** the comparison; it is not
equivalent to adding `source` to the full word. The port must still be written
through Y=0, including chunks crossing a page, by incrementing the pointer
itself rather than using an increasing indirect Y displacement.

The legal sweep-152 trial failed bank7 final page/alignment capacity. Actual
`copy-write-152.s26` output at lines 6732–6771 spills the induction byte,
constructs `ui_pixels + copy_index` through ptr0/arg0/arg1 each iteration,
copies `write_port` into ptr0 and stages the loaded value through scratch.
The pointer increment itself is now the desired compact three instructions.
The loop test still emits a conditional branch and two jumps. Lines 6772–6838
show a direct low-byte add/store followed by scratch-based boolean comparison
and a runtime-address construction for the high-byte increment.

Sweep 153 tried a conditional goto for the offset guard and `+= 1` for the
high-byte view, but omitted required braces around the goto and failed parsing.
Its source/logs are retained as failed evidence, not counted as a legal trial.
The corrected, separately preserved sweep-154 source uses:

```c
   if ((uint8_t)offset < value) {
      goto copy_offset_done;
   }
   *(uint8_t *)&offset := 0;
   (*(uint8_t *)((uint8_t *)&offset + 1)) += 1;
   copy_offset_done:;
```

That legal trial also fails bank7 capacity. Its emitted lines 6775–6864 still
materialize the comparison result and expand the high-byte address/update;
neither alternate spelling fixes the underlying lowering. No linked candidate
routine size or ROM-equivalence claim is possible for either legal trial.

Concrete general compiler fixes needed to reach the original sequence:

1. Extend unsigned-byte counted-loop recognition to this do/while, retaining
   the index in X and emitting LDX-0 / INX / CPX-source / BNE-loop. Prove the
   index does not escape, body does not clobber X, and zero-count wrap semantics
   are preserved; do not replace it with a zero-trip loop.
2. Lower ordinary fixed byte-array reads with that index directly as
   `LDA ui_pixels,X`, then store through an ordinary zero-page byte pointer as
   `STA (write_port),Y`. Prove Y is zero and remains so before hoisting LDY-0;
   preserve read/write metadata and directional/hardware pointer permissions.
   Reject unsafe aliasing, side effects, nonzero displacements and clobbers.
3. Extend direct unsigned byte-slice relational guards to `<`/`>=` against
   ordinary byte RAM, then safely forward the just-stored low-byte sum in A
   into `CMP value; BCC done`. Preserve modulo-256 addition, evaluation count,
   and fallback for signed/BCD/ref/hardware storage.
4. Resolve a constant byte-address view of an ordinary word at offset one to
   fixed storage, allowing `INC offset + 1` without runtime pointer setup.
   Keep const/access diagnostics and avoid RMW on hardware/split bindings.

Regressions for those fixes should cover counts 0/1/255, page-crossing writes,
canaries, every low-byte/source comparison combination, high-byte wraparound,
index/address side effects and X/Y clobber fallbacks, plus permissions and
hardware/ref/BCD exclusions. The target remains the existing **95-byte
`ir_copy`**, identical full ROM, all 112 layouts and nine stack metrics, with
old/new compiler assembly-baseline comparison for any compiler changes.

No production/compiler conversion was accepted in these trials. Original
assembly is retained; tally remains **33 converted / 143 problematic / zero
unvisited**. Evidence under `/home/opencode/chess-c26-conversion/` includes
`copy-write-{152,153,154}-{renderer,source,compile}.c26`, legal generated
`copy-write-{152,154}.s26`, compile/build logs and candidate directories.
The initial sweep-152 assembly-inspection command had an incorrect absolute
color-library include path; the corrected compile source uses the standard
library include and compiled successfully. Its linked-trial failure is
independently retained in `copy-write-152-candidate.log`.
`copy-write-152-retained/` rebuilt the playable ROM identically; its comparison
JSON confirms unchanged 112 layouts and nine stack metrics against follow-up
151. The fresh retained-source short gate passed **675 compile + 157 C26 e2e +
55 component/chess = 887 checks**, exit 0, signal 0, in **201.02 seconds**.
All three log summaries and the final status JSON were inspected; the JSON
summary retains only the final 55-check phase. Evidence:
`copy-write-154-iteration.{log,json}` and its `-times.tsv`.
This is short-gate validation, not fresh full/native certification.

## Follow-ups 163–165: C26 row read, alignment and store

Validated compiler work and conversion through follow-up 162 were committed
as `4d6e204a` and fast-forward merged into local `chess`; nothing was pushed.
For the next block, `renderer.c26:ui_build_rows:22`, the preferred readable
C26 trial is the typed-pointer form from sweep 165:

```c
   glyph_ready:;
   uint8_t art_row;
   art_row := $Y;
   art_row += cell;
   uint8_t *artwork := (uint8_t *)operand;
   value := artwork[art_row];
   align_row:;
   uint8_t alignment := slot & 3;
   if (alignment == 1) {
      goto left_row;
   }
   if (alignment == 2) {
      goto store_row;
   }
   value >>= 1;
   goto store_row;
   left_row:;
   value <<= 1;
   store_row:;
   ui_pixels[cell] := value;
   cell++;
   if (cell & 1) {
      goto build_row;
   }
```

The original Y supplied by ordinary/status artwork is captured at `glyph_ready`.
The byte addition wraps **before** indexing from `operand`; it must not become
an untruncated word sum of Y and cell. `align_row` can be entered directly
from block 21 for out-of-artwork rows, with its existing zero `value`; it must
not read the uninitialized artwork locals. Alignment 1 shifts left, 2 leaves
the byte alone, and 0/3 shift right. The store and increment precede the odd
cell backedge, preserving the original two-row work slices and byte wrap.

The assembly goal for the read is exactly:

```asm
   tya
   clc
   adc.z cell
   tay
   lda (operand),y
   sta.z value
```

The rest should retain LDA-slot / AND-3 / CMP-1 / BEQ-left / CMP-2 / BEQ-store,
memory LSR/ASL-value, then LDX-cell / LDA-value / STA-ui_pixels,X /
INC-cell / LDA-cell / AND-1 / BNE-build_row. No new bank/status ABI is needed.

Actual-output findings and concrete general tool fixes:

1. **Captured Y and indirect read.** Sweep 165's emitted lines 7152–7171
   contain STY-art_row / LDA-art_row / CLC / ADC-cell / STA-art_row, copy the
   word `operand` through two scratch areas into `artwork`, then reload Y
   before the indirect load. Extend adjacent dead-register snapshot forwarding
   to a Y-byte-add/index consumer, and forward the unescaped typed pointer alias
   into the fixed ordinary word backing it. Emit TYA/CLC/ADC/TAY followed by
   `LDA (operand),Y` directly. Prove the byte sum wraps, pointer element size is
   one, the base has suitable zero-page placement, and neither local escapes
   or is observable elsewhere. Reject aliases/intervening writes to the base,
   side-effectful indices, register clobbers, refs and split/hardware pointer
   storage. Preserve target-read/access metadata and the caller's status Y.
2. **Masked alignment and guards.** Lines 7173–7180 already share the two CMPs
   in A, but spill/reload `alignment` first. Generalize store-to-adjacent-guard
   forwarding to an unobservable local initialized by a direct mask and consumed
   only by this guard chain. Omit the spill/reload; do not reread `slot` between
   compares. Retain fallthrough A and branch targets, lexical/assembly-use and
   address-escape checks, and separate hardware reads where required.
3. **Discarded fixed-byte shifts.** Lines 7181–7188 use LDA / LSR-or-ASL / STA.
   Extend the ordinary discarded compound-byte update path to memory LSR/ASL
   for a one-bit shift of a fixed writable binary byte. This gives the original
   RMW instruction and leaves A's alignment value intact. Do not use RMW for
   hardware/ref/swapram/bitfield/runtime-addressed storage or change valued
   expression semantics. Preserve permissions and semantic-use metadata.
4. **Final indexed store.** Lines 7189–7193 load value, spill it to arg0, load
   cell into Y and store with Y. Extend safe direct-byte array stores to use
   a proven available/captured X index, load the index before A, and emit
   LDX-cell / LDA-value / STA-ui_pixels,X. If an explicit X reload/snapshot is
   needed to express the required register interface, generalize the existing
   captured-X consumer proof to this indexed store. Retain conservative
   fallbacks for a live unrelated X, hardware/ref bases, side effects, aliases
   and non-unit stride. The cell increment and masked backedge at lines
   7194–7197 already lower exactly as desired and need no fix.

Sweep 163's initial `((uint8_t *)operand)[...]` spelling fails parsing: the
current grammar does not subscript that cast-pointer expression. It is preserved
as a syntax failure, not counted as a legal capacity trial. Sweep 164 uses the
supported dereference spelling:

```c
   value := *(uint8_t *)((uint8_t *)operand + (uint8_t)(art_row + cell));
```

It compiles but fails bank5 final page/alignment capacity. Its actual output
at `row-tail-164.s26:7158–7208` constructs the cast-pointer address and byte sum
through scratch/ptr0, then reads with Y=0. The typed-pointer sweep 165 removes
much of that generic address arithmetic and exposes the shorter fix targets
above, but still fails bank5 capacity. Neither legal trial links; no candidate
routine size or candidate-ROM equivalence is claimed. The parser limitation
need not be changed to support the preferred typed-pointer C26.

Regression targets for these tool changes are all byte Y/cell sums, page-edge
base pointers, normal/status Y handoffs, all 256 pixel values and four alignment
classes, canaries, direct alignment entry, odd/even and 255-to-0 cell backedges,
observable/escaped locals, base aliases, index effects, register clobbers and
const/ref/hardware/BCD exclusions. The acceptance target is the existing
**125-byte `ui_build_rows`**, byte-identical ROM, all 112 layouts and nine stack
metrics, plus old/new compiler assembly-baseline comparison for compiler edits.

Original assembly is retained with its stable ID; no production/compiler
conversion was accepted here. Tally remains **35 converted / 141 problematic /
zero unvisited**. Durable evidence under
`/home/opencode/chess-c26-conversion/` includes the three
`row-tail-{163,164,165}-{renderer,source}.c26` snapshots and build logs, legal
`row-tail-{164,165}-{compile.c26,s26}` output and compile logs, and candidate
directories. `row-tail-165-retained/` rebuilt the playable ROM identically;
`row-tail-165-retained-comparison.json` confirms unchanged 112 routine layouts
and nine stack metrics against follow-up 162. The fresh retained-source short
gate passed **685 compile + 160 C26 e2e + 55 component/chess = 900 checks**,
exit 0, signal 0, in **197.39 seconds**. All three log summaries and the final
status JSON were inspected; the JSON summary retains only the final 55-check
phase. Evidence: `row-tail-165-iteration.{log,json}` and its `-times.tsv`.
This is short-gate validation, not fresh full/native certification.
Trial notes remain uncommitted.

## Follow-ups 166–169: piece-ink selection and shared-A register guards

Block-22 trial notes and retained-source validation were committed as
`3f50534e` and fast-forward merged into local `chess`; nothing was pushed.
For `renderer.c26:ir_square_color:23`, sweep 166 first tried an ordinary local:

```c
   uint8_t piece_ink := 136;
   if (ui_piece) {
      piece_ink := 0;
      if (ui_piece & 8) {
         piece_ink := 14;
      }
   }
   kind := piece_ink;
```

That isolated trial compiles but fails bank5 final page/alignment capacity.
`piece-ink-166.s26:7372–7386` shows three stores to the local, its final reload,
and two loads of `ui_piece`. The general tool fix for this spelling would be
to prove the conditional local unescaped/dead after its final store and keep
its three selected constants in X, while retaining A across X-only updates.
The ordinary-local allocation extension is not implemented or claimed here.

Sweep 167 uses the existing, supported register interface to make that register
allocation explicit in C26 instead:

```c
   $X := 136;
   if (ui_piece) {
      $X := 0;
      if (ui_piece & 8) {
         $X := 14;
      }
   }
   kind := $X;
```

It links before the compiler fix, but reloads `ui_piece` after LDX-0, growing
the inline block **16 -> 18 bytes** and its `ui_color_prepare` caller
**237 -> 239 bytes**, with changed ROM. This was rejected, not accepted merely
because it fit. Its build/map/ROM and `piece-ink-167-before.s26` are retained.

Implemented a general AST lowering in `compiler/compile_stmt.c` for an ordinary
unsigned byte truth test whose body is an immediate X/Y load followed by a
nested mask test of that same byte and an immediate load of the same register.
The X/Y-only load cannot alter A or memory, so the second test reuses A and
both false branches share their existing join. It emits the original:

```asm
   ldx #136
   lda ui_piece
   beq ready
   ldx #0
   and #8
   beq ready
   ldx #14
   ready:
   stx kind
```

The proof excludes hardware/ref/swapram, indirect/runtime-addressed and explicit
address-view reads, signed/BCD bytes, valued increments/decrements, mismatched
sources/field offsets or target registers, non-immediate loads, else arms and
intervening statements. A live compiler-bound X retains its normal lowering.
Source and DRA markers are emitted for the retained register loads, and both
ordinary source-read semantic uses remain represented even though their equal
values share one load. No production assembly, runtime helper, DRA syntax or
mixed-assembly peephole rule was added or changed.

Sweep 168's first implementation did not normalize the outer expression wrapper
before the ordinary-lvalue equality proof, so it safely fell back and still
produced the rejected 239-byte caller. A minimal parse-only AST probe and that
trial's output are preserved. Sweep 169 corrects the proof input and produces
the original byte-identical sequence. No capacity or byte-equivalence assertion
was weakened to accept it.

Accepted result: block **16 -> 16 bytes**, `ui_color_prepare` **237 -> 237
bytes**, identical full ROM, all **112 routine layouts and nine stack metrics
unchanged**. The final three-way comparison covers old compiler assembly,
updated compiler assembly and updated compiler C26 sources. ROM SHA-256 stays
`54d29044fa3cbb35b732028e442c0eef828fc733561c08925b25aab2fb0b8a0d`.
Eight assembly instructions and one label are removed: nine scanned statements.
Tally: **36 converted / 140 problematic / zero unvisited**.

Three new fixtures pin one source load for both X and Y selection, reject
hardware/ref/explicit-address reads, different fields/registers, A clobbers,
side effects, signed bytes, runtime register loads and intervening assembly,
and execute all 256 source bytes with masks **0, 1, 8, 128 and 255**. Executable
checks include A and both index-register results, the untouched other index
register, the Y form, and postfix side-effect/wraparound fallbacks. These plus
two existing DRA transfer/rejection checks pass **5/5**, exit 0, signal 0,
in **0.18 seconds**; final summary and status JSON were inspected. An earlier
5/5 focused run is preserved separately from the extended fallback coverage.

Durable evidence under `/home/opencode/chess-c26-conversion/` includes
`piece-ink-166-*`, `piece-ink-167-{renderer,source,compile}.c26` and rejected
before-fix build/output, the rejected `piece-ink-168-*` trial and AST probe,
`piece-ink-167-parent-assembly/`, final updated-compiler
`piece-ink-169-complete-{assembly,candidate}/` and their logs,
`piece-ink-169-complete-comparison.json`, final source/output snapshots and
`piece-ink-169-focused-complete.{log,json}`. Earlier intermediate builds and
comparisons also remain at their original prefixes. The reviewed renderer
allowlist is **536 scanned statements**, hash
`abcb09888abf8d36d634d5a6bbf2fb9dc72f5dffe21ede7f3ec1572747cf14bb`.
The fresh supervised short gate passed **687 compile + 161 C26 e2e +
55 component/chess = 903 checks**, exit 0, signal 0, in **262.68 seconds**.
All three log summaries and final status JSON were inspected; the JSON summary
retains only the final 55-check phase. Evidence:
`piece-ink-169-iteration.{log,json}` and its `-times.tsv`.
This is short-gate validation, not new full/native certification.
Changes remain uncommitted and nothing has been pushed.
