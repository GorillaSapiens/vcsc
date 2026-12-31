# VCSC 2026-12-19-catch-twentytwo: bug report

Release `2026-12-19-catch-twentytwo`, tag commit `8920c86a`. Checked 2026-12-20.

## How to read this

- 92 bugs in six sections. Numbers run through the whole report.
- Each entry says what goes wrong, gives a program or command that shows it, what it gives
  against what it should give, and where in the source it happens. Line numbers are at
  `8920c86a`.
- **New** marks a bug that came in with this release, with the commit that brought it. Every
  other entry is older and still present in this release.
- **Wrong code** means the program compiles with no error or warning and computes the wrong
  value. Those are the most serious entries after the install bugs.
- Programs ending in `exit_with(errs)` ran in `vcsc-sim` and exit 0 when the tools are right.
  The helper is `void exit_with(uint8_t code) { asm lda #$ff; $X := code; asm ldy #0; asm jsr $ffff; }`
  after `include "machine_6502.c26"`.
- What was tested: the Windows zip and Linux tarball as downloaded, and the tools built from
  the tag with MSYS2 UCRT64 on Windows 10. Frame counts came from a 6507 simulator that uses
  Stella 7.0's timer; 3E, 3F and 3EX programs also ran in a separate 3E bank model. The
  shipped Windows compiler and simulator, where they can run, give the same code and results
  as the source build on every wrong-code program tried.
- The full test program for every entry can be sent on request.

## Start here

The ones that hurt users most:

- **1:** the Windows download can't build anything for a standard user.
- **2:** both packages leave out a renderer that four packaged examples need.
- **57:** the assembler crashes on the new swapram intrinsics, so chess can't be built.
- **10:** labelled `break`/`continue` inside an `if` goes to the wrong loop (new).
- **12:** pointer comparisons on `uint8_t *` compare only the low byte.
- **13 to 16:** signed divide, `a[i++] += 5`, `*p++`, and index scaling give wrong values.
- **41, 42:** valid code no longer compiles (new).
- **70:** the linker's stack reservation lets the stack run into variables at high RAM use.

## 1. Install, packaging and Windows

**1. The Windows package can't build anything for a standard user.**
- [fixed] PR #3 (Newbroo): Windows-fix series merged at `52320d79`.
- Shows it: unzip `vcsc.windows.2026-12-19-catch-twentytwo.zip`, open a normal (not
  administrator) Command Prompt, and run WINDOWS.md's `vcsc.cmd` command on
  `examples\01_basics\blank_screen`.
- Got: `tmpfile: Permission denied`, then `...\Temp\vcsc.NNNN.0/blank_screen.000000.s26:
  Permission denied`; exit 1, no ROM. Every program fails the same way, and so does the
  2026-11-18 Windows package.
- Where: `assembler/source_loader.c:1155` calls `tmpfile()`. The shipped `vcsc-as.exe` is
  linked against `msvcrt.dll`, whose `tmpfile()` creates its file in the root of the current
  drive, which a standard account can't write. The same source built against UCRT (MSYS2
  UCRT64) puts the file in the temp folder and works.

**2. Both packages leave out a renderer that four packaged examples use.**
- [fixed] `aa24396d`. Reproduced on Linux with the release staging rules at
  `7705ac7f`: the installed no-score example stopped at make's missing-renderer
  prerequisite. Both release recipes use the corrected manifest. After the fix,
  all four examples built using only the staged Linux tools and sources;
  `make installcheck` and the manifest test passed. Windows runtime behavior
  was not tested. Evidence: `bug-report/02-package/` in the checkpoint directory.
- `packaging/install.manifest` never lists
  `libraries/vcs/renderers/enhanced_multisprite_asymmetric/`, so it is missing from the Windows
  zip and the Linux tarball.
- Shows it: build `examples/04_renderers/enhanced_multisprite/no_score_asymmetric`, or the
  NTSC, PAL or SECAM `examples/05_video_standards/enhanced_multisprite_asymmetric`, from the
  package.
- Got: "cannot open instantiated source file", then "spawn failed ... Invalid argument"
  (bug 5). The 2026-11-18 package has the same gap.

**3. The chess example can't be built on Windows.**
- [fixed] PR #3 (Newbroo): Windows-fix series merged at `52320d79`.
- The assembler crashes on its `.swapram_*` operands (bug 57). With that fixed,
  `examples/06_games/chess/build.pl` writes the ROM and then dies with "startup scratch
  address": the map regexes at lines 47, 51, 53 and 57 expect a POSIX object path (`\s+\/`).
  Line 57 is new (a14b47c3).

**4. Any path with a space breaks the driver.**
- [fixed] PR #3 (Newbroo): Windows-fix series merged at `52320d79`.
- An input file in a folder with a space: "exactly one input file is required", then "spawn
  failed". An output path with a space: "cannot classify input".
- Where: `driver/vcsc.c:850` (`run_argv`) passes the arguments to `_spawnv` unquoted, and
  Windows splits them again at every space. This hits anyone whose user folder, temp folder
  or unzip folder has a space in it.

**5. Every compile error is followed by a bogus "spawn failed ... Invalid argument".**
- [fixed] PR #3 (Newbroo): Windows-fix series merged at `52320d79`.
- The compiler exits with -1, which `_spawnv` also returns when a program can't be started,
  so the driver reports a start failure after the real message (`driver/vcsc.c`, `run_argv`).

**6. `vcsc-ar` can't update an existing archive on Windows.**
- [fixed] PR #3 (Newbroo): Windows-fix series merged at `52320d79`.
- Got: "cannot replace ...: File exists", exit 1. `rename()` on Windows doesn't replace an
  existing file (`archiver/vcsc_ar.c`).

**7. `-D NAME=value` is also passed to the assembler as an equate.**
- [fixed] PR #3 (Newbroo): Windows-fix series merged at `52320d79`.
- A value that isn't an assembler expression then fails there: `-D OFFS=0x02` or
  `-D T=uint8_t` gives `<command-line>:1: parse error`.

**8. A Windows build from source can't find its runtime.**
- [fixed] PR #3 (Newbroo): Windows-fix series merged at `52320d79`.
- The driver adds `.exe` to every companion file it looks for, `libvcsc.l26` included: "could
  not locate companion tools". Where: `driver/vcsc.c:552-572` (`make_tool_filename`). The
  packages aren't affected.

**9. The repository can't be checked out on Windows.**
- The developer-notes folder is named `...` (116 files), which Windows can't create, so
  `git clone` leaves an empty checkout.
- [fixed] `e6cab224`. The directory is renamed to `developer-notes/`; all active code,
  documentation, test, and historical path references were updated, and the README records
  the old name. `make test TEST_JOBS=4` passed 816 compile and 910 e2e checks.

## 2. Compiler: wrong code with no error

**10. A labelled `break` or `continue` inside an `if` acts on the innermost loop.** New:
b03d8c3f "Lower guarded loop exits directly" (2026-12-19).

- [fixed] `8171804a`. Reproduced on Linux at `aa24396d` with nested-loop
  runtime tests: both labeled transfers failed (simulator exit `3`). The
  same test now exits `0`; labeled exits use the existing label-aware path,
  and unlabeled guarded branches retain the fast path. The chess ROM and
  layout are unchanged. Evidence: `bug-report/10-labeled-guard/` in the
  checkpoint directory.

```c
outer:
while (i < 3) {
   i++;
   j := 0;
   while (j < 3) {
      j++;
      if (j == 2) { break outer; }
      n++;
   }
   n += 10;
}
```

- Got: only the inner loop is left (n = 33, i = 3). Expected n = 1, i = 1. `continue outer`
  continues the inner loop instead. With an `else` arm, which takes the old path, it is right.
- Where: `compiler/compile_stmt.c:2615-2622`. The fast path branches to
  `current_break_label()` / `current_continue_label()` and never reads the statement's label;
  `compile_break_stmt` (line 3837) looks it up with `lookup_named_break_label`. The only
  labelled-control test, `test/labeled_control_test.c26`, compiles one loop and runs nothing.

**11. A const byte table entry `&w[0] + 1` isn't scaled for a 16-bit array.** New: a75d277c
(2026-12-09).

- [fixed] `9ce6f229`. Reproduced both the const table and global pointer
  cases at `8171804a` (simulator exit `3`). The regression now exits `0`;
  it also checks subtraction, chained offsets, integer-plus-address, and
  casts to byte pointers. `make iteration TEST_JOBS=4` passed (767 compile,
  210 simulator, 55 component checks). The chess ROM and layout are
  unchanged. Evidence: `bug-report/11-pointer-initializers/` in the
  checkpoint directory.

```c
uint16_t w2[3];
const uint8_t tl[2] := { &w2[1], &w2[0] + 1 };
```

- Got: `tl[1]` is the low byte of `w2+1` (emitted as `.byte <{w2+1}`). Expected `w2+2`, the
  same address as `&w2[1]`. Before a75d277c these tables were filled at start-up by code that
  scales.
- The same evaluator, older: the global `uint16_t *gp := &w2[0] + 1;` also gets `w2+1`
  (`gp: .byte <{w2+1}, >{w2+1}`).
- Where: `compiler/compile_init.c:1112-1196` (`emit_symbolic_byte_array_initializer`) takes the
  value from `eval_constant_initializer_expr`, whose pointer + integer case
  (`compile_init.c:820-830`) adds the integer as bytes.

**12. Pointer comparisons use the pointee's width and sign.** Since July (cd787df6, 4c477342).

- [fixed] `0152c2b4`. Reproduced at `9ce6f229` (simulator exit `31`): the
  loop stopped early, and the direct and computed comparisons failed. The
  regression now exits `0`, including array decay, null comparisons, and
  constant pointer casts across `$8000`. `make iteration TEST_JOBS=4`
  passed (767 compile, 211 simulator, 55 component checks). The chess ROM
  and layout are unchanged. Evidence: `bug-report/12-pointer-comparisons/`
  in the checkpoint directory.

```c
uint8_t bufb[300];
uint8_t *p;
uint8_t *end;
p := &bufb[0];
end := &bufb[260];
while (p != end) { p++; n++; }
```

- On `uint8_t *`, `==`, `!=`, `<` and the rest compare one byte. `(uint8_t *)0x0310 ==
  (uint8_t *)0x0410` is true, and the loop above stops when the low bytes first match.
  `for (p := &buf[0]; p < e; p++)` over 260 bytes is wrong too. `int16_t *` pointers compare
  signed ($7F00 < $8100 is false), and `int32_t *` pointers are sign-extended to 4 bytes.
  Only `uint16_t *` is right. README:560 and ABI.txt:336 say pointers can be compared.
- Where: `compiler/compile_expr_flow.c:4256-4269` (`compile_condition_branch_false`):
  `value_compare_integer_work_type` returns NULL for pointers (`compile_type.c:899-902`), so
  the pointee type sets the width. bfe638c0 repeated the choice in the fused path
  (`compile_expr_flow.c:3926-3927`), and a591916c's `direct_compare_operand` (3825-3826)
  admits pointer operands. The value form `r := p == q` does the same.

**13. Signed `/` and `%` are done as unsigned.**
- [fixed] `32ebfbd9`. Reproduced at `0152c2b4` (simulator exit `63`), including
  `/=` and `%=`. The regression now passes for all 65,536 signed byte operand
  pairs and representative 16-, 24-, and 32-bit cases, including the existing
  divide-by-zero behavior. The same unsigned helpers are used without extra
  scratch or stack. `make iteration TEST_JOBS=4` passed (767 compile, 212
  simulator, 55 component checks); the chess ROM and layout are unchanged.
  Evidence: `bug-report/13-signed-division/` in the checkpoint directory.
- `int16_t a := -21;` then `a / 7` gives 9359; expected -3. `-22 % 7` gives 1; expected -1.
  `int8_t` `-21 / 7` gives 33. The same expression folded at compile time gives -3.
- Where: `compiler/compile_lvalue.c:855` (`int_div_helper_name`) picks `_div8` to `_div32` by
  width only, and the runtime has no signed divide.

**14. Compound assignment and `++`/`--` evaluate the target twice.**
- [fixed] `7d4cc3fe`. Reproduced at `32ebfbd9`: all seven initial checks
  failed (simulator exit `127`), including a right-hand side that changes the
  index after the read. Computed updates now keep the selected address across
  the read and write. The regression also checks a changed pointer, a
  compound assignment used as a value, and separate read/write windows.
  `make iteration TEST_JOBS=4` passed (767 compile, 213 simulator, 55 component
  checks); the chess ROM and layout are unchanged. Evidence:
  `bug-report/14-computed-update/` in the checkpoint directory.
- `a[i++] += 5`: `i` moves by 2 and the 5 lands in the wrong element. `c[pick()] += 5` calls
  `pick()` twice.
- Where: the target is resolved once to read and again to write:
  `compiler/compile_expr_flow.c:6466` and `6550` (in `compile_expr`),
  `compiler/compile_expr_ops.c:830` and `856`.

**15. `*p++` and `*++p` drop the increment.**
- [fixed] `33159599`. Reproduced at `7d4cc3fe`: all four original checks
  failed (simulator exit `15`). The compiler now dereferences the old pointer
  for postfix updates and the new pointer for prefix updates. The expanded
  regression covers loads, stores, compound and nested dereferences, and
  directional pointer restrictions. `make iteration TEST_JOBS=4` passed
  (769 compile, 214 simulator, 55 component checks); the chess ROM and layout
  are unchanged. Evidence: `bug-report/15-pointer-incdec-deref/` in the
  checkpoint directory.
- `*p++ := 99` stores, but `p` never moves. `*++p := 77` writes the old element.
- Where: `compiler/compile_lvalue.c:2259` (`resolve_lvalue_base`, the `*` case).

**16. Index scaling uses an 8-bit multiply.**
- [fixed] `843a1d59`. Reproduced at `33159599`: all seven index/offset checks
  failed (simulator exit `127`), while the pointer comparison itself passed
  after #12. Subscripts, pointer arithmetic, and compound pointer updates
  now extend offsets and scale at the full address width. The regression
  also covers negative offsets and 32-bit operands. `make iteration TEST_JOBS=4`
  passed (769 compile, 215 simulator, 55 component checks); the chess ROM and
  layout are unchanged. Evidence: `bug-report/16-pointer-index-width/` in
  the checkpoint directory.
- `recs[90].a := 7` on 3-byte structs writes somewhere else (90 x 3 doesn't fit a byte).
  `uint24_t arr[ix]` reads garbage after an unrelated `%`. `p += s` with an `int8_t` offset
  isn't sign-extended.
- Made worse in this release (e4e3227c, 2026-12-11): the signed compare lowering flips the
  sign bit of its right operand's high scratch byte in place, `_mul8` writes only the low byte
  of the scaled index, and the pointer add reads that scratch byte as the high byte. After
  `r := p0 < q0` on `int32_t *`, the lines `p := sa; p := p + i; r := p->y;` (3-byte struct,
  `i` = 0) read `sa + $8000`.
- Where: `compiler/compile_lvalue.c:1040` (`emit_prepare_lvalue_ptr_suffixes`),
  `compiler/compile_expr_ops.c:1227`.

**17. `integer + pointer` isn't scaled.**
- [fixed] `03c8b385`. Reproduced at `843a1d59`: seven address checks failed
  (simulator exit `191`), while left-to-right evaluation passed. The compiler
  now scales the integer at address width whichever side holds the pointer,
  without changing operand evaluation order. The regression covers signed
  offsets, page crossings, array decay, and chained addition. `make iteration
  TEST_JOBS=4` passed (769 compile, 216 simulator, 55 component checks); the
  chess ROM and layout are unchanged. Evidence: `bug-report/17-integer-plus-pointer/`
  in the checkpoint directory.
- `i + pw` on a `uint16_t *` points one element short.
- Where: `compiler/compile_expr_ops.c:1119`: the branch for a pointer on the right does no
  scaling and works at byte width.

**18. A ternary takes its first arm's type.**
- [fixed] `5b9ac240`. Reproduced at `03c8b385` (simulator exit `219`).
  Same-signed typed binary integer arms now use the wider type regardless
  of order. The optimizer retains both arms for type selection when the
  condition is constant, without evaluating the dead arm. The expanded
  regression exits `0`; `make iteration TEST_JOBS=4` passed (769 compile,
  217 simulator, 55 component checks). The chess ROM and layout are
  unchanged. Evidence: `bug-report/18-ternary-width/` in the checkpoint
  directory.
- `(flag ? v8 : v16) + 1` with `v16` = $1234 gives $35; expected $1235.
- Where: `compiler/compile_expr_info.c:392` (`expr_value_type`).

**19. `~` and unary `-` are computed at the destination's width.**
- [fixed] `6ef7085a`. Reproduced at `5b9ac240` (simulator exit `87`): five
  checks for typed runtime operands failed. The compiler now complements or
  negates at the operand width before widening, preserving signed extension,
  explicit casts before the operator, and contextual untyped literals.
  The regression exits `0`; `make iteration TEST_JOBS=4` passed (769 compile,
  218 simulator, 55 component checks). The chess ROM and layout are
  unchanged. Evidence: `bug-report/19-unary-width/` in the checkpoint directory.
- `(uint16_t) ~v` with `uint8_t v` = $0F gives $FFF0; with no integer promotion it should be
  $00F0.
- Where: `compiler/compile_expr_ops.c:905`.

**20. Constant folding ignores operand widths.**
- [fixed] `a5e359c2`. Reproduced at `6ef7085a` (simulator exit `31`): all
  five initial folded-versus-runtime checks failed. Folding now preserves
  fixed widths and signedness for binary integer scalar constants, explicit
  integer annotations, and casts; unannotated literals and enumerators
  retain their contextual behavior. `make iteration TEST_JOBS=4` passed
  (769 compile, 219 simulator, 55 component checks). The chess ROM and
  layout are unchanged. Evidence: `bug-report/20-typed-constant-width/`
  in the checkpoint directory.
- With `const uint8_t K := 200;`, `(uint16_t)(K + K)` folds to 400, while the same expression
  on a variable gives 144. The two paths disagree.
- Where: `compiler/compile_init.c:832` (`eval_constant_initializer_expr_resolved`).

**21. Out-of-range literals wrap silently.**
- [fixed] `495f144b`. Verified at `a5e359c2` that both signed assignments
  and the comparison silently changed the literal's numeric value. Those
  implicit conversions are now errors, including in folded comparisons.
  Explicit casts still permit intentional narrowing, and oversized-divisor
  cases that do not narrow the literal retain their existing behavior.
  `make iteration TEST_JOBS=4` passed (770 compile, 219 simulator, 55 component
  checks). The chess ROM and layout are unchanged. Evidence:
  `bug-report/21-literal-range/` in the checkpoint directory.
- `int8_t x := 200` stores -56. `s8 < 200` is false for `s8` = 5. `int8_t x := -200` gives
  +56. No warning anywhere.
- Where: `compiler/integer.c:83-113` (`make_le_decimal`), `compiler/compile_init.c:959`.

**22. Brace initializers ignore bitfield positions.**
- [fixed] `6c8d3953`. Reproduced at `495f144b` (simulator exit `31`). Both
  link-time and runtime initializers now pack values at their declared bit
  offsets without overwriting adjacent fields. The regression checks the
  reported `$21` byte, signed fields crossing byte boundaries, startup and
  local initialization, and designated assignment with side effects.
  `make iteration TEST_JOBS=4` passed (770 compile, 220 simulator, 55 component
  checks). The chess ROM and layout are unchanged. Evidence:
  `bug-report/22-bitfield-initializer/` in the checkpoint directory.
- `struct { uint8_t a:4; uint8_t b:4; } s := {1, 2};` stores $02; expected $21.
- Where: `compiler/compile_init.c:1542` and `1678`.

**23. Strings into char arrays lose the last character, and too-long strings are cut silently.**
- [fixed] `b6fb2c63`. Reproduced at `6c8d3953`: the global exact-fit array
  contained `61 62 00`, and overlong strings compiled without diagnostics in
  both storage classes. Exact-fit arrays now keep every byte without a NUL;
  larger arrays are zero-padded, and overlong initializers are errors based
  on translated byte count. The regression also covers empty strings.
  `make iteration TEST_JOBS=4` passed (772 compile, 221 simulator, 55 component
  checks). The chess ROM and layout are unchanged. Evidence:
  `bug-report/23-string-array/` in the checkpoint directory.
- Global `uint8_t a[3] := "abc"` holds `61 62 00` (a local keeps the `c`).
  `uint8_t a2[2] := "abcdef"` gives `61 00` with no warning.
- Where: the global and local paths size the copy differently: `compiler/compile_literal.c:279`
  and `314`.

**24. `sizeof("hello")` is 2; expected 6.**
- [fixed] `e944421f`. Reproduced at `b6fb2c63` (simulator exit `15`).
  `sizeof("hello")` is now `6` both in code and at compile time, including
  in array extents. The regression also checks empty and UTF-8 strings,
  and confirms that pointer and character sizes are unchanged.
  `make iteration TEST_JOBS=4` passed (772 compile, 222 simulator, 55 component
  checks). The chess ROM and layout are unchanged. Evidence:
  `bug-report/24-sizeof-string/` in the checkpoint directory.
- Where: `compiler/compile_type.c:1947` (`expr_value_size`).

**25. A `static` function called once with a constant argument reads leftover scratch, or stops
the compiler.**
- [fixed] `4516e9fd`. Reproduced all three cases at `e944421f`: both update
  forms stopped with the scratch-lease error, and the local-copy test
  returned the wrong value (simulator exit `4`). Direct byte lowering now
  reads a specialized constant as an immediate rather than as scratch.
  The combined regression and focused specialization tests pass. The ref
  fixture's stale RAM assertion now accounts for the saved address from #14;
  its activation size was unchanged across this fix. `make iteration
  TEST_JOBS=4` passed (772 compile, 223 simulator, 55 component checks).
  The chess ROM and layout are unchanged. Evidence:
  `bug-report/25-static-constant-argument/` in the checkpoint directory.
- `static void add_points(uint8_t pts) { score := score + pts; }` called once as
  `add_points(5)` stops cc1 with "compiler scratch access without an active lease".
- A `static` function that does `uint8_t t := v; return t;`, called once as `f(1)`, returns 0.
- With a `ref` parameter, `static void bumpref(ref uint8_t r, uint8_t by) { r := r + by; }`
  called as `bumpref(y, 3)` gives the same internal error (since 255c4337, 2026-11-30).
- Where: the value-parameter specialisation (`compiler/compile_inline_specialize.c:759`,
  `plan_one_value_parameter`) and the direct-operand classification it feeds
  (`compiler/compile_expr_flow.c:314-390`). It runs in every normal build.

**26. The parameter specialisation binds the wrong variable or misses side effects.**
- [fixed] `da8b5b25` for argument order and source-inline bindings. At
  `4516e9fd`, the post-increment case returned `43` instead of `33`, the
  assignment variant returned `55` instead of `45`, and a call inside an
  `inline` body returned `6` instead of `46`. A `ref` variant also updated
  the outer variable instead of the inline local. The regression passes
  with default settings and `-finline-profit`.
- [could not reproduce] The direct call with a block-local shadow passed
  on the baseline. Specialization evidence: `bug-report/26-specialization-callsite/`
  in the checkpoint directory. `make iteration TEST_JOBS=4` passed (772 compile,
  224 simulator, 55 component checks); chess ROM and layout are unchanged.
- [fixed] Block-scope follow-up (`a67453a1`): on `da8b5b25`, a nested local hid the
  global both before and after the block (simulator exit `5`), even when passed
  to an external-linkage function that cannot be specialized. The same test now
  exits `0`. Block and `for` declaration visibility is enforced before storage
  and specialization planning. Also fixed a separately reproduced counted-loop
  failure where compound assignment loaded a register-only counter from RAM.
  `make iteration TEST_JOBS=4` passed (774 compile, 226 simulator, 55 component
  checks). The chess ROM and layout are unchanged. Evidence:
  `bug-report/26-block-scope/` in the checkpoint directory. The broad run timed out
  at 494/885 end-to-end checks after passing compilation; its two reported
  example-audit failures were also reproduced on `da8b5b25` and fixed separately
  in `e98f2a2c`. Both focused audits pass.
  The resumed run found two more example issues, reproduced before fixing:
  X07's WSYNC spelling and the standalone build scan picking up generated SB
  row objects. Both are fixed in `69e77b8d`; the X07 ROM is byte-identical.
  All 774 compile checks and all 885 end-to-end checks passed across the initial,
  resumed, and focused runs. Evidence: `bug-report/26-block-scope/broad-fixes/`.
- `f(x, x++)` gives 43; expected 33. A call inside an `inline` function, or a later block-local
  with the global's name, gives 6; expected 46.
- Where: `compiler/compile_inline_specialize.c:204-241`, `660-700`, `798`.

**27. A byte ternary leaves flags that don't match its value, and the next statement branches
on them.**
- [fixed] `256fb7fb`. Reproduced at `69e77b8d`: branches used flags left by
  `CPX`, `BIT`, or `CMP` instead of the selected byte. Branch consumers now
  request N/Z for the result; value-only lowering stays unchanged. The
  regression covers stored and direct truth tests, an inverted test, nested
  ternaries, a clamp, and the stored-byte sign test. `make iteration
  TEST_JOBS=4` passed (774 compile, 227 simulator, 55 component checks), and
  the chess ROM and layout are unchanged. Evidence:
  `bug-report/27-ternary-result-flags/` in the checkpoint directory.

```c
x := (g == 3) ? 5 : 0;
if (x) { ... }
```

- With `g` = 0 the `if` takes the true arm. The code is `LDA #0 / LDX g / CPX #3 / BNE ... /
  STA x / BEQ`, and the BEQ reads the CPX's flags. The BIT-tested and clamp forms, and a
  ternary used straight as a condition, do the same.
- Where: the value comes from `compiler/compile_expr_flow.c:1412` (`compile_direct_u8_expr_to_a`)
  and `compile_direct_u8_upper_clamp` (578). `compile_direct_u8_assignment_for_stored_nz`
  (`compile_stmt.c:2004`) and `compile_direct_u8_test_branch_false` (`compile_expr_flow.c:2558`)
  trust its flags. `compile_direct_u8_compare_branch_false` guards against it (the comment at
  2850, "an A-preserving ternary can leave flags from its X test"); the other sites don't.
  Since d5f826db, 01bb3ce9 and 7fd0f329 (late November).

**28. A counted loop with a ternary in its body never ends.**
- [fixed] `57d8c10f`. Reproduced at `2bb48e1f` with `uint8_t i` declared in
  the `for` initializer: the loop kept its counter in X and `_shl8` clobbered
  it (simulator timeout). The separately declared counter already used RAM
  and finished. The X-preservation check now keeps the counter in RAM when a
  compound RHS can call a shift helper. The regression covers both shift
  directions and verifies a direct, inline shift still works with a counter
  in X. `make iteration TEST_JOBS=4` passed (778 compile, 228 simulator,
  55 component checks). The chess ROM and layout are unchanged. Evidence:
  `bug-report/28-counted-loop-ternary/` in the checkpoint directory.

```c
for (i := 0; i < 4; i++) { q := (a > 3) ? a : b; r += q << 1; n++; }
```

- The ternary lets the counter live in X, and the shift calls a runtime helper that zeroes X,
  so the loop hangs. Expected 4 passes.
- Where: `compiler/compile_stmt.c:3126` (`counted_loop_x_safe_body_range`), widened by
  d5f826db (2026-11-29).

**29. In a counted loop whose counter lives in X, an `i + c` subscript changes the counter.**
- [fixed] `d80240f8`. Reproduced all three reported forms at `a21ded4b`,
  plus literal assignment and `+= 1`. Computed loads and stores use Y when
  X holds the counter; indexed `i + 1` increment/decrement restores X
  immediately after the memory update. The regression checks the selected
  elements, adjacent sentinels, and comparison hits. All 1,064 iteration
  checks passed; the chess ROM and layout are unchanged. Evidence:
  `bug-report/29-counted-loop-offset-index/`.

```c
for (i := 0; i < 4; i++) dst[i] := src[i + 2];
```

- The code does `TXA / ADC #c / TAX` and keeps the changed X, so this writes `dst[2]` and then
  `dst[5]`, past the array. `out[i + 1]++` and `if (src[i + 3] == 7)` do the same. The README
  promises X is restored around `i + constant` stores.
- Where: `compiler/compile_expr_flow.c:1331` (`compile_direct_u8_expr_to_index_register`) and
  `1552`; since 8ce40c68 and 9b8ef02c (August, September).

**30. In the same X-counter loops, a shift calls `_shl8`/`_shr8`, which clobber X.**
- [fixed by earlier changes] All three symptoms reproduced independently on
  the reported release `8920c86a`: the shifted compound timed out, and
  subtraction and indexed XOR each failed to assemble with an unresolved
  counter symbol. A local index in the indexed-XOR tail did the same.
  All four pass at `d80240f8`: the shift guard from #28 (`57d8c10f`) and the
  earlier guard against compound RHS references to register-only locals
  (`a67453a1`) retain RAM counters for these cases. Added the combined
  regression in `0ea1bbc9`; no further compiler change was needed. All
  1,065 iteration checks passed, and the chess ROM and layout are unchanged.
  Evidence: `bug-report/30-x-counter-compounds/`.
- `x += y << 1` in the loop hangs or writes the wrong element. `q -= i` fails with "unresolved
  symbol main$i". `a0[i + 1] ^= a1[i]` fails to assemble.
- Where: `compiler/compile_stmt.c:3011` (`counted_loop_x_safe_byte_expr`), `3126`, `7372`
  (`compile_register_x_local_tail`); `compiler/compile_lvalue.c:1863`
  (`emit_copy_lvalue_to_scratch`) makes up the symbol `main$i` for a local that only lives in a
  register.

**31. Storing into an array of pointers writes through its first element.**
- [fixed] `970951a7`. Reproduced at `0ea1bbc9`: `ptrs[1] := &buf[2]`
  followed slot zero and overwrote bytes in `buf`. Subscripts now select
  pointer-sized array slots before following any pointer. The regression
  covers global and local arrays, constant and runtime indices, a byte
  offset over 255, and dereferencing the selected pointer. All 1,066
  iteration checks passed. The chess ROM and layout are unchanged.
  Evidence: `bug-report/31-pointer-array/`.
- `uint8_t *ptrs[3]; ptrs[1] := &buf[2];` stores through `ptrs[0]` instead of into `ptrs[1]`
  (the test program reads 246 where it expects 2). No test or example declares an array of
  pointers.
- [fixed] `8643e5f8`. Follow-up at `93e6013e`: `*q[1]` with a constant index loaded
  `q[0] + 2` instead of `q[1]`, for both reads and writes. Dereferencing a suffixed
  pointer-valued lvalue now compiles the selected pointer expression first even when its
  address is statically known. Added `e2e_pointer_array_constant_deref_verify.c26`; the
  existing pointer-array e2e and the updated precedence AST test pass. All 1,112 iteration
  checks passed (807 compile, 246 simulator, 59 component). The chess ROM is byte-identical
  (SHA-256 `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with
  identical `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/31-pointer-array-constant-deref/`.

**32. `return v;` of a `swapram` byte reads address $00.**
- [fixed] `1c077b9d`. Reproduced at `970951a7` on a linked 3E cartridge:
  both the bare byte and a constant-offset field were read at their logical
  addresses with ordinary CPU loads (failure mask `$05`). Temporary-copy
  and runtime-indexed returns already worked. Direct returns now use the
  existing `swapram_read1` path. All four focused swapram tests and all
  1,066 iteration checks passed. The chess ROM and layout are unchanged.
  Evidence: `bug-report/32-swapram-return/`.
- On 3E: 255; expected 67. `uint8_t t := v; return t;` is right.
- Where: `compiler/compile_stmt.c:3796` (`compile_expr_to_return_object`); since f0e371f2
  (2026-08-15).

**33. `asm jsr func` adds no call-graph edge.**
- [fixed] `f16948cc`. Reproduced at `1c077b9d`: the caller and callee
  activations both started at `$0202`, and the callee overwrote the caller's
  live byte. The linker now uses resolved function-entry JSR relocations for
  activation layout, stack accounting, and cycle checks. The same fixture now
  allocates `$0202` and `$0204` and passes. Cross-object 4K calls reserve four
  bytes for two live JSR frames; the final initializer listing independently
  shows six live bytes (two return addresses plus two saved cursor bytes).
  All 1,069 iteration checks passed. The chess ROM and layout are unchanged.
  Evidence: `bug-report/33-asm-jsr/`.
- So `func`'s locals share memory with the caller's live ones: 50; expected 66. The map puts
  both at the same address.
- Where: `compiler/compile_call.c:644` records edges only for C calls
  (`compile_direct_symbol_call`); the linker's `call_graph_collect_from_object`
  (`linker/vcsc_ld.c:4400`) gets none for the JSR.

**34. Two string literal cases.**
- [fixed] `f0caef90`. On `f16948cc`, `"a\0b"` truncated at the first NUL,
  emitting `$61, $00, $00, $00`; distinct literals with the same prefix also
  shared one backing label. Literal payload length is now tracked explicitly,
  so all bytes and `sizeof` counts survive embedded NULs, including in named
  transforms and arrays. Overflow diagnostics use the full length. The empty
  const array's `.res 4` BSS placement reproduces on `8920c86a` but was already
  corrected on the current baseline; a ROM-placement regression now guards it.
  All 1,072 iteration checks passed. The chess ROM and layout are unchanged.
  Evidence: `bug-report/34-string-literals/`.
- `"a\0b"` loses everything after the `\0` (`61 00 00 00`).
- `""` puts a const array in RAM (`.res 4` in BSS).

**35. `switch` accepts duplicate `case` values and two `default:` labels.**
- [fixed] `afc62a5d`. Reproduced at `f0caef90`: duplicate computed labels,
  overlapping ranges, and two `default` labels compiled; an `int8_t` selector
  compared `case 255` as `$ff` and matched `-1`. Switch labels are now checked
  before either lowering path: every value must fit the selector type,
  value/range intervals must be disjoint, and only one `default` is allowed.
  Updated `vcs_array_extent_constant_expression.pl` so its three intentional
  labels are distinct (`1`, `3`, `2`) and asserts all three. All 1,078
  iteration checks passed. The chess ROM and layout are unchanged.
  Evidence: `bug-report/35-switch-labels/`.
- On an `int8_t` selector, `case 255` matches -1.

**36. BCD `x += table[i]` with a table over 256 bytes reads the wrong element.**
- [fixed] `5bfdb17d`. Reproduced at `afc62a5d`: the indexed BCD compound
  fast path scaled a byte index into Y, so a valid element at byte offset
  `$100` wrapped to offset 0. A `bcd16_t table[140]` read at index 128 loaded
  `table[0]` instead of 42. Multi-byte arrays over 256 bytes now use the
  generic 16-bit address path; small-table optimized output is unchanged.
  Regression coverage includes a ROM table and BSS matrices for 8/16/24/32-bit
  BCD `+=`/`-=`. All 1,080 iteration checks passed. The chess ROM and layout
  are unchanged. Evidence: `bug-report/36-bcd-indexed-array/`.
- 0; expected 42.

**37. `p[i]` on a pointer outside zero page is emitted as `lda (p),y`.**
- [fixed] `4d8d6ee1`. Reproduced at `5bfdb17d` with a generic-layout BSS
  pointer outside zero page: `result := p[i]` emitted `lda (p),y`; after
  another pointer setup left a different base in `ptr0`, the read returned the
  wrong array element (simulator exit 1). The direct-byte subscript path now
  emits `(p),Y` only when the pointer slot is explicit zero page or
  unqualified storage is proved to be in zero page by a unique
  highest-priority writable region wholly within page zero (the VCS 128-byte
  RIOT RAM case). Otherwise it loads the pointer through `ptr0` first. Two
  existing generic-layout codegen tests now declare their optimization-test
  pointers `zeropage` explicitly; added fallback/default-layout codegen tests
  and runtime read, write, compare, compound, increment, and counted-loop
  coverage. All 1,083 iteration checks passed (790 compile, 238 simulator, 55
  component). The chess ROM (`6248a9e4...`) and normalized map/layout are
  unchanged. Evidence: `bug-report/37-pointer-outside-zp/`.
- 0; expected 12. Not reachable with stock 2600 RAM, which is all zero page.

**38. An alias on the last line of an included file with no final newline is dropped.**
- [fixed] `63714709`. Reproduced at `4d8d6ee1` with an included file
  ending in `alias FOO 1` with no newline: `#ifdef FOO` took the `#else`
  branch and the simulator exited 2 instead of 1. The `<<EOF>>` rule now
  commits a pending alias declaration (and reports incomplete alias
  name/parameter prefixes) before popping an include buffer. Focused object-
  and function-like no-newline include regressions were added. All 1,085
  iteration checks passed (790 compile, 240 simulator, 55 component). The
  chess ROM and layout are unchanged. Evidence:
  `bug-report/38-alias-include-eof/`.
- `#ifdef FOO` then takes the `#else` branch.
- Where: `compiler/lexer.l:2870` (the `<<EOF>>` rule).

**39. `#endif` in an included file closes the includer's `#if`.**
- [fixed] `4cc85f5b`. Reproduced at `63714709`: an included file containing
  `#endif` closed the including file's active `#if`, so a parent missing its
  own `#endif` compiled successfully. `#elif`, `#else`, and `#endif` are now
  restricted to conditionals opened within the current include or alias
  expansion; crossing the boundary reports the existing unexpected-directive
  diagnostic at the included directive. Added focused included-file `#endif`,
  `#else`, and `#elif` error regressions. All 1,088 iteration checks passed
  (793 compile, 240 simulator, 55 component). The chess ROM and layout are
  unchanged. Evidence: `bug-report/39-include-endif/`.

**40. A file in the current folder shadows the one next to the source.**
- [fixed] `66d2d90b`. Reproduced at `4cc85f5b` with `sub/main.c26`
  including `"helper.c26"` while both `helper.c26` and `sub/helper.c26`
  existed: the compiler emitted `lda #$01` from the current-folder helper
  instead of `#$02` from the source-adjacent helper. Relative includes now
  try the including source file's directory first, then the current working
  directory, then `-I` directories; nested includes and current-folder
  fallback remain covered by `compiler_include_source_directory.pl`. All
  1,089 iteration checks passed (794 compile, 240 simulator, 55 component).
  The chess ROM and layout are unchanged. Evidence:
  `bug-report/40-include-source-dir/`.
- `include "helper.c26"` from `sub\main.c26` picks `.\helper.c26` over `sub\helper.c26`.
- Where: `compiler/vcsc_cc1.c:122` (`search_includes` tries the bare name first).

## 3. Compiler: crashes, hangs, refused code and messages

**41. A guarded tail call becomes a short branch into another function, so valid programs stop
building.** New: 17adce4b (2026-12-17).

```c
void f(void) {
   if ((g & 128) && (g & 64)) { h(); return; }
   ...
}
```

- This compiles to `bit g / bpl skip / bvs h`. When `h` is more than 127 bytes away, the build
  fails with "branch out of range". The tools before 17adce4b built it and ran it right.
- Where: `compiler/compile_stmt.c:2623-2629` with `compiler/compile_call.c:810-846`
  (`compile_void_tail_branch_target` proves `h` is in the same code region, never that it is
  in branch range) and `compile_expr_flow.c:3168-3173`. The peephole's own rule, "unresolved
  tail-call targets must not become relative branches" (`test/peephole_unit.pl`), is bypassed.
  The single-guard form next to it uses JMP and is fine.
- [fixed] `8c322d74`. Reproduced at `66d2d90b` with the guarded shared-BIT tail call and a
  target more than 127 bytes away: the compiler emitted `bvs h`, and the assembler reported
  "branch out of range". The assembler's relaxation compared the branch target's offset
  inside its own independently packed procedure with the source procedure's offset, so a
  later procedure looked nearby; the actual packed-layout displacement was 150 bytes. The
  relaxation pass now assigns the packed o26 segment bases and rejects a short branch when
  the packed displacement does not fit. The branch keeps its short form when it does fit,
  preserving existing chess bytes and timing, and expands to the inverse branch plus
  absolute `JMP` when it does not. Added `assembler_cross_layout_branch_range.pl` and
  `e2e_shared_bit_guard_tail_range_verify.c26`. All 1,091 iteration checks passed
  (794 compile, 241 simulator, 56 component). The chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/41-tail-call-range/`.

**42. A cast of a negative literal in a comparison, or in a 2-byte store, stops the compiler.**
New: d4b4faf1 (2026-12-13).

```c
int8_t g8;
...
if (g8 != (int8_t)-1) { ... }
```

- Got: "integer literal '-1' exceeds the supported 32-bit range", placed at line 13 of a
  12-line file. Also `(int16_t)-5` and `(int32_t)-1` in compares, `w := (uint16_t)-1;` and
  `w := (int16_t)(0 - 1);`. A plain `-1` works.
- Where: `compiler/compile_expr_info.c:549-562` (`unwrap_fixed_binary_casts`) asks
  `expr_value_size` about the bare literal, and `integer_literal_min_size`
  (`compile_type.c:1105-1121`) parses "-1" with `strtoull`. Callers: `direct_compare_operand`
  (`compile_expr_flow.c:3821`) for every comparison, `compile_direct_word_negate_store`
  (`compile_stmt.c:6396`) for every 2-byte `:=`.
- [fixed] `3f98fced`. Reproduced at `8c322d74` with `g8 != (int8_t)-1`, `w := (uint16_t)-1`,
  and `w := (int16_t)(0 - 1)`: the first case reported "integer literal '-1' exceeds the
  supported 32-bit range". `integer_literal_min_size` now strips the sign for syntax and
  range validation, then computes a negative literal's width from its signed
  two's-complement value (`-1` and `-128` are one byte, `-129` is two). Positive literals keep
  their existing unsigned-width behavior. Added `e2e_cast_negative_literal_verify.c26`,
  covering the comparison forms and both two-byte stores. All 1,092 iteration checks passed
  (794 compile, 242 simulator, 56 component). The chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/42-cast-negative-literal/`.

**43. The signed byte guard reads a write-only binding without checking.** New: 884a7a42
(2026-12-19).
- `(int8_t)WO < 5` with `uint8_t WO@[none/0x1F00]` used to stop with "absolute external
  binding 'WO' is write-only". Now cc1 emits `lda WO` and the assembler fails with "unresolved
  symbol in o26 output: WO".
- Where: `compiler/compile_expr_flow.c:3712-3762` (`compile_direct_signed_u8_compare`) doesn't
  call `require_lvalue_readable`, unlike the other compare paths. (A plain `WO < 5` already
  ends in the assembler error.)
- [fixed] `c02f34a3`. Reproduced at `3f98fced`: the signed guard emitted `lda WO`. Raw-byte
  cast classification now rejects an absolute binding with no read address and calls
  `require_lvalue_readable` for pointer-qualified operands. The unsigned `(uint8_t)` cast
  had the same defect and is covered too. Added signed and unsigned write-only regressions.
  All 1,094 iteration checks passed (796 compile, 242 simulator, 56 component). The chess
  ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/43-signed-u8-writeonly/`.

**44. A function defined inside a function crashes the compiler** (segfault).
- [fixed] `3c26a66f`. Reproduced at `c02f34a3`: a nested function definition
  segfaulted while local predeclaration treated the definition's modifier list as a
  declaration list. The statement walker now recognizes the three-part function
  definition form and reports "function definition is not allowed inside a function body"
  instead. Added `nested_function_definition_error_test.c26`. All 1,095 iteration checks
  passed (797 compile, 242 simulator, 56 component). The chess ROM is byte-identical
  (SHA-256 `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with
  identical `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/44-nested-function/`.

**45. Three end-of-file hangs.** An unterminated alias call, an unterminated alias with a quote,
or `instantiate (` at the end of a file makes cc1 loop forever.
- [fixed] `573a0ad9`. Reproduced at `3c26a66f` with a timeout on `FOO(`,
  `FOO("`, and `instantiate "machine_6502.c26" as foo (` at end of file.
  flex's `input()` returns zero at end of buffer rather than `EOF`, so the
  alias and instantiation scanners kept appending that zero byte. The shared
  character reader now normalizes zero to `EOF`; each case reports its
  existing unterminated-input diagnostic. Added three EOF error regressions.
  All 1,098 iteration checks passed (800 compile, 242 simulator, 56
  component). The chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with
  identical `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/45-eof-hangs/`.

**46. Malformed input often crashes or hangs the compiler.** Of 78 small malformed programs
from a fuzzer, 22 crash cc1 (segfault) and 24 hang; 32 get an error message.
- [fixed] `f108417e`. The 36 fuzzer files retained at `5b697f90` now all exit 255 instead
  of crashing or hanging: 32 report the stack-limit error and 4 report the nested-function
  error. `check_stack()` guards were added to recursive statement lowering, local
  declaration lowering, constant-initializer evaluation, expression optimization, and
  preprocessor expression parsing. Nine focused regressions from the hand-written corpus
  are now in `test/` (`nesting_*_error_test.c26`) and all pass.

**47. 2-D arrays can't be initialized.** `{{1,2,3},{4,5,6}}` gives "too many initializers for
scalar" or "6 provided, 2 allowed".
- [fixed] `925edadb`. Reproduced at `573a0ad9` with both a global and a local
  `uint8_t a[2][3]`. The outer initializer recursed into the inner row with
  a null declarator, so the three row values looked like three scalar
  initializers. Recursion now carries a declarator for the remaining array
  dimensions; 2-D and deeper arrays initialize each element with its own
  storage size. Added `e2e_2d_array_initializer_verify.c26`. All 1,099
  iteration checks passed (800 compile, 243 simulator, 56 component). The
  chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with
  identical `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/47-2d-array-init/`.

**48. Two errors reach the assembler instead of the compiler.** Same-named locals in sibling
blocks give the assembler's "duplicate symbol"; an undefined `goto` label gives
"unresolved @user_nowhere".
- [fixed] `d0c2b009`. At `925edadb`, the sibling-block case already compiled: colliding
  block-local storage is renamed (`__block$N$name`). The undefined `goto` still emitted
  `jmp @user_nowhere`; cc1 now validates every goto target against C labels and labels
  defined inside inline asm before lowering, reporting "goto target 'nowhere' is not
  defined". Added `undefined_goto_target_error_test.c26`; the inline-asm bridge tests still
  pass. All 1,100 iteration checks passed (801 compile, 243 simulator, 56 component). The
  chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/48-errors-reach-assembler/`.

**49. A raw newline inside a string literal makes every later line number wrong**, and `09` is
reported as a floating-point literal.
- [fixed] `2bb48e1f` fixes the octal diagnostic. On `256fb7fb`,
  `09` and `008` both gave the unsupported-float error. Now they give
  invalid-octal errors (`008` is diagnosed at `08`), and valid `07` still
  wins the lexer rule tie. The 16-case literal matrix and `make iteration
  TEST_JOBS=4` passed (778 compile, 227 simulator, 55 component checks).
  The chess ROM and layout are unchanged. Evidence: `bug-report/49-octal-diagnostic/`.
- [fixed] `a21ded4b` rejects bare newlines in quoted strings. On `57d8c10f`,
  the multiline token was accepted and made a later line-9 error read as
  line 8. The compiler now rejects the token at its opening quote on line 6;
  escaped `\x0A` still emits a line-feed byte. All 1,063 iteration checks
  passed; the chess ROM and layout are unchanged. Evidence:
  `bug-report/49-bare-newline/`.

**50. `break nosuch;` with no such label is only a warning, and the statement is dropped**
(`compiler/compile_stmt.c:3842-3845`).
- [fixed] `11f6712c`. Reproduced at `d0c2b009`: cc1 warned and emitted no jump, exiting
  successfully. The missing target is now a compile error. Added
  `undefined_break_target_error_test.c26`. All 1,101 iteration checks passed (802 compile,
  243 simulator, 56 component). The chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/50-undefined-break/`.

**51. `asm { lda #7; sta r }` swallows the rest of the function.** Inside braces `;` starts a
comment, while in one-line `asm` it ends the statement. The error is "syntax error, unexpected
end of file" at the file's last line, nowhere near the cause.
- [fixed] `8d36599c` addresses the diagnostic, not the comment semantics. The trial
  separator rule was reverted in `2edf797d`; `;` remains a comment to end of line and a `}`
  inside it never closes the block, so `asm_block.pl` passes. When an end-of-file parse error
  immediately follows an asm block, the compiler now adds "asm block opened at line N".
  Added `asm_block_commented_close_error_test.c26`. Focused asm-block tests pass. The chess
  ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/51-asm-block-semicolon-diagnostic/`.

**52. In `asm { }`, an indented line loses a `;` inside a quoted operand, and `#ifdef` reaches
the assembler.**
- `cmp #';'` becomes `cmp #'`. `#ifdef` inside the block gives an assembler parse error.
- Where: `compiler/emit.c:283` decides "compiler output" by leading whitespace, `emit.c:344`
  cuts at the first `;`; `compiler/lexer.l:2782`.
- [fixed] `bb7b3e27`. Reproduced at `5b697f90`: cc1 emitted `cmp #'`, and passed `#ifdef`
  through to the assembler. The peephole line parser now finds only an unquoted semicolon,
  preserving `';'` and `";"` operands. Inside an asm block, `#ifdef`, `#ifndef`, `#else`, and
  `#endif` are rewritten to the assembler's `.ifdef`, `.ifndef`, `.else`, and `.endif`
  spellings. Added `asm_block_quoted_semicolon_codegen_test.c26` and
  `e2e_asm_block_pp_ifdef_verify.c26`. All 1,104 iteration checks passed (804 compile, 244
  simulator, 56 component). The chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/52-asm-block-quoted-semicolon/`.

**53. DRA compares: `$X > 5` and `$X <= 5` are refused** ("CPU register cannot be used as a
Direct Register Access condition '$X'"), while `$X < 6` works.
- [fixed] `bf24356f`. Reproduced at `bb7b3e27`. DRA validation and direct branch lowering
  accepted `<`, `>=`, `==`, and `!=` only. `>` now branches with `beq skip; bcs target`, and
  `<=` with `bcc target; beq target` (swapped for the false edge). Added
  `e2e_dra_register_compare_edges_verify.c26`. All 1,105 iteration checks passed (804
  compile, 245 simulator, 56 component). The chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence: `bug-report/53-dra-compare/`.

**54. ``($signed) 0x0`uint8_t`` is refused** ("shortcut cast is only legal on already-typed
...") although the literal is typed.
- [fixed] `d2b7d328`. Reproduced at `bf24356f`. The shortcut-cast check rejected every
  literal before consulting its backtick annotation; annotated literals now proceed with
  their declared type. Unannotated literals are still rejected. Added
  `shortcut_cast_annotated_literal_codegen_test.c26`. All 1,106 iteration checks passed
  (805 compile, 245 simulator, 56 component). The chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/54-shortcut-cast-literal/`.

**55. `#if` expression errors give garbage column numbers** that change between builds (5.292,
5.15108).
- [fixed] `3940904c`. Reproduced at `d2b7d328` with a malformed conditional alias expanded
  from another alias: the diagnostic reported column 16516. Error offsets are now applied
  only when the error pointer lies inside the directive text; errors from alias rhs buffers
  use the directive's own location. Added `pp_if_alias_error_location_test.c26`. All 1,107
  iteration checks passed (806 compile, 245 simulator, 56 component). The chess ROM is
  byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/55-if-expression-column/`.

**56. Assembler errors reached through the driver name the deleted temporary file**
(`...\Temp\vcsc.NNNN.0/x.000000.s26:395`), not a source line. Bug 41 shows it.
- [fixed] `43bae283`. Reproduced at `3940904c` with an invalid inline-asm opcode through
  `driver/vcsc`: the assembler reported the temporary `.s26` path. The assembler already
  receives `;@@SOURCE` provenance markers from the compiler; parse errors now use that
  origin file and line when active. Handwritten assembly without markers keeps its own
  filename and line. Added `assembler_listing_origin_parse_error.pl`. All 1,108 iteration
  checks passed (806 compile, 245 simulator, 57 component). The chess ROM is byte-identical
  (SHA-256 `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with
  identical `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/56-driver-temp-error/`.

## 4. Assembler

**57. The assembler crashes on every `.swapram_bank`, `.swapram_read_addr` and
`.swapram_write_addr` operand.** New: 68d404a7 and 38f1b22b (2026-12-13/14).
- `.import c` then `lda #.swapram_bank(c)`: segfault (exit 139) on Windows. The chess example
  fails the same way, so any program using the new intrinsics can't be assembled.
- Where: `assembler/listing.c:163`: `ops[]` has 7 names and is indexed by
  `expr->u.unary.op`, but `assembler/expr.h` now has 10 unary operators (the three
  `EXPR_UOP_SWAPRAM_*`). The o26 writer renders every statement into the embedded listing
  (`o26.c:2116`, `listing_render_stmt_alloc`) even with only `-o`. It is undefined behaviour
  everywhere; on Linux it may only print junk.
- [fixed] `2dcfe67b`. The listing unary-name table now has entries for all ten operators,
  including the three swapram forms. Existing swapram metadata, byte-exchange, and addend
  tests pass. All 1,108 iteration checks passed (806 compile, 245 simulator, 57 component).
  The chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence: `bug-report/57-swapram-listing/`.

**58. Inline `asm` operands aren't range-checked when building objects** (always, through the
driver).
- `asm lda #$102;` builds as `A9 02`; the listing even says `LDA #258`. The same inside
  `asm { }` blocks.
- Where: `assembler/vcsc_as.c:900` skips pass 2, where the checks are.
- [fixed] `3ec139ff`, `f74a36fc`. Reproduced at `2dcfe67b` through `driver/vcsc -c`: the
  object build accepted `lda #$102`. The o26 writer now rejects out-of-range immediate and
  zero-page operands for non-relocatable values, and its diagnostics use `;@@SOURCE` listing
  provenance when present. The handwritten `selection.s26` fixture's object-mode expectation
  now matches flat mode: `STX $9900,Y` is rejected. Extended
  `assembler_object_immediate_range.pl`. All 1,109 iteration checks passed (806 compile, 245
  simulator, 58 component). The chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence: `bug-report/58-inline-asm-range/`.

**59. `.byte` and `.ascii` drop parts of a mixed list.**
- `.byte "HELLO",0` emits only `00`. `.ascii "AB",13,10` emits only `41 42`. Later labels
  shift.
- Where: `assembler/parser.y:188`, `assembler/asm_pass.c:2388` and `2431`.
- [fixed] `8b62ed99`. Reproduced at `f74a36fc`: pass 1 counted only the expression list, so
  the following statement was laid out over the string bytes; pass 2 also emitted only one
  side of each directive. Both passes now account for the string and expression list, and
  `.byte`, `.ascii`/`.text`, and `.asciiz` emit both in source order. Added
  `assembler_byte_ascii_mixed_list.pl`. All 1,110 iteration checks passed (806 compile, 245
  simulator, 59 component). The chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/59-byte-ascii-mixed-list/`.

**60. Strings over 256 characters emit stack garbage.**
- Where: `assembler/asm_pass.c:2432` and `2462` (`unsigned char buf[256]`).
- [fixed] `feba4f88`. Reproduced at `8b62ed99` with a 300-character `.ascii`: the decoder
  reported 300 bytes but wrote only the first 256 into a fixed stack buffer, then read past
  it. String directives now decode into storage sized for the full payload in both flat
  output and the o26 writer; mixed string/expression lists are also emitted completely in
  object output. `assembler_byte_ascii_mixed_list.pl` now includes a 300-byte string and an
  object assembly. The chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Full iteration was attempted twice and each
  time stopped on a simulator timeout in a different unrelated e2e program; the second,
  `e2e_guarded_byte_local_verify.c26`, produces a byte-identical o26 object before and after
  this change and completes alone in about 156 seconds under its 180-second limit. The
  compile suite passed 806/806. Evidence: `bug-report/60-long-string/`.

**61. A branch to a label in another `.proc` is resolved before the linker moves that
`.proc`,** so it lands somewhere else.
- Where: `assembler/asm_pass.c:281-295`.
- [fixed] `e96371f5`. The assembler still records packed branch metadata, but the linker now
  rewrites every retained relative-branch operand from the final placed addresses while
  building the ROM image. Cross-plane branches remain covered by the existing cross-bank
  diagnostics. `make test TEST_JOBS=4` passed 807 compile and 908 e2e checks;
  `make chess_test TEST_JOBS=4` passed 18/18. The chess ROM is byte-identical (SHA-256
  `6248a9e4f783447ae77b2d3c1bda6f4c04d12b6b6391f3458a9781bced2add7d`), with identical
  `.cfg`, `.sym`, and normalized `.map` output. Evidence:
  `bug-report/61-cross-proc-branch/`.

**62. `>sym+n` relocates to the high byte of `sym+257n` in objects.**
- `#>lab2+1` gives $22 (want $21); `#>lab2-1` gives $1F (want $20). Flat output is right.
- Where: `assembler/o26.c:939` (`analyze_expr`, the `EXPR_UOP_HI` case).
- [fixed] `dfa2700e`. Reproduced at `f108417e`: with `lab2` at `$F01C`, `lda #>lab2+1`
  linked as `A9 F1` instead of `A9 F0`. Arithmetic after a low/high projection updated the
  projected placeholder and the full relocation addend independently, effectively adding
  the constant twice. The placeholder is now recomputed from the full addend after add or
  subtract. Added `assembler_high_byte_addend.pl`. All 1,122 iteration checks passed (816
  compile, 246 simulator, 60 component). Evidence: `bug-report/62-high-byte-addend/`.

**63. A zero-page-mode operand on an imported symbol outside zero page is truncated at link,
with no error.**
- `lda (ptr),y` becomes `B1 00`.
- Where: `assembler/o26.c:1073` (`maybe_add_expr_reloc`).
- [fixed] `6d49d370`. Reproduced at `dfa2700e` with `ptr` exported from another object
  at `$201F`: the link succeeded and emitted `B1 1F`. The linker now identifies
  zero-page-family instruction operands from the object listing and rejects a resolved
  address above `$00FF`. Added `assembler_nonzp_indirect_import_error.pl`, which failed
  before the change and passes after it. All 1,123 iteration checks passed (816 compile, 246
  simulator, 61 component). Evidence: `bug-report/63-zero-page-import-truncation/`.

**64. Lexer errors print but don't fail.**
- `lda #[2+1]*2` prints "lexer error", assembles as `A9 04` and exits 0.
- [fixed] `3f6728c5`. Reproduced at `716a382c`: the assembler exited 0 and wrote `A9 04`.
  Lexer errors are now counted, and the driver aborts after parsing before layout or
  output. Added `assembler/tests/lexer_error.s26` to the fixture suite. All 1,123
  iteration checks passed (816 compile, 246 simulator, 61 component). Evidence:
  `bug-report/64-lexer-errors/`.

**65. Forward branches of +125 to +127 bytes are made long, and `.same` over that distance is
refused.**
- All three become `F0 03 4C ..` (5 bytes, 3 or 5 cycles), which costs cycles in kernels.
- Where: `assembler/asm_pass.c:281-295` (`insn_can_relax_long_branch`).
- [fixed] `42fc5095`. Reproduced at `3f6728c5`: `bne target` with 125 bytes of padding
  emitted `D0 03 4C ..`. Forward targets are now checked at the displacement the short form
  would have, and a post-relaxation range check restores the long form for PC-anchored
  expressions such as `far+132`. Added `assembler_forward_branch_range.pl` covering +125,
  +126, +127, and `.same`. Chess `ai_control` shrank from 667 to 664 bytes; `vcs_chess_ui.pl`
  identifies that sweep as off-beam, its exact-footprint baselines were updated, and
  `make chess_test TEST_JOBS=4` passed 18/18. Full iteration passed 1,124 checks (816
  compile, 246 simulator, 62 component).

**66. A failed assembly leaves a 0-byte `.o26`**, which `make` then takes as up to date. And
`--lst` together with `-o` always writes an empty listing.
- [fixed] `58d95aca`. Reproduced at `42fc5095`: a lexer failure left a zero-byte object,
  and `--lst` plus `-o` produced a zero-byte listing. Failed primary outputs (`.o26`,
  `.hex`, `.map`) are now removed, and the o26 writer mirrors its listing records to an
  explicitly requested listing file. Added `assembler_failed_output_and_listing.pl`. All
  1,125 iteration checks passed (816 compile, 246 simulator, 63 component). Evidence:
  `bug-report/66-failed-output-listing/`.

**67. `.export` of a label alias exports the label's segment offset.**
- `alias = colors` then `.export alias` links as $0000, so `alias[2] := 7` writes to WSYNC,
  with no error. `alias_p = colors + 2` then `.zpexport alias_p` fails with "could not map
  packed value $0002 ... for segment 5".
- Where: the new `resolve_zp_export_aliases` (`assembler/asm_pass.c:1308-1340`) repairs only
  plain `.zpexport` aliases.
- [fixed] `71c23efd`. Reproduced at `58d95aca` with a zero-page object at `$08`: `alias`
  linked at `$0000` and `alias_p` at `$0002`. Alias resolution now covers ordinary `.export`
  and the zp export families, and follows a single label base through constant addends.
  Added `assembler_export_label_alias.pl`. All 1,126 iteration checks passed (816 compile,
  246 simulator, 64 component). Evidence: `bug-report/67-export-label-alias/`.

## 5. Linker and cartridges

**68. The Y-restore shortcut's proof is fooled by a branch into the middle of an instruction.**
New: 165eb5f0 (2026-12-17). Hand-written assembly only.

```
    ldy #1
    lda #0
    beq @hid
    .byte $2c
@hid:
    .byte $f0,$02
    ldy #0
    jsr ysel          ; ysel is a .banktarget that does sty $3f
    beq ...
```

- The branch lands inside the BIT and runs a BEQ that the straight-line decode never sees, so
  the JSR is reached with Y = 1. The bank call becomes a plain JSR, `ysel` maps bank 1 and
  returns into it: crash on 3E and 3EX. The same skip written as a visible branch is refused,
  correctly.
- Where: `linker/vcsc_ld.c:11200-11255` (`resident_prove_site_y`) rejects branches into
  [LDY operand, payload) but never checks that a branch target is an instruction boundary.
- [fixed] `23e0f9fd`. The Y-restore proof now records decoded instruction boundaries and
  refuses the shortcut when any branch source or target in the layout is not a boundary.
  This preserves the hand-written skip trick's behavior while declining the unsafe
  optimization. Added `linker_resident_hidden_branch.pl`. All 1,127 iteration checks passed
  (816 compile, 246 simulator, 65 component). Evidence:
  `bug-report/68-hidden-branch-y/`.

**69. The resident-call shortcut trusts callees whose return doesn't come back to them.**
Hand-written assembly only.
- A callee ending in `PHA / PHA / RTS` (a jump table) passes as a harmless leaf, and its 6-byte
  bank call becomes a 3-byte JSR: crash on 3E, 3F and 3EX.
- Widened in this release (61f8f9a9, 2026-12-13): the new Y-restore callee shapes go through
  the same scan, which allows a JSR to anything. `rr: jsr popper / ldy #0 / sty $3f / cmp #0`
  with `popper: pla / pla / lda #1 / sta $3f` is shortened, and `popper` returns straight to
  the caller with bank 1 mapped.
- Where: `linker/vcsc_ld.c:10633` (`resident_call_preserves_mapping`), the restore scan at
  `10707-10715`, the new shapes at `10658-10673`. There is no option to turn the shortcut off.
- [fixed] `d34cd372`. The mapping proof now refuses any callee containing `PHA`, `PLA`, `PHP`,
  `PLP`, `TSX`, or `TXS`, since those can turn `RTS` into an indirect jump that the linear scan
  cannot follow. This is deliberately conservative: the bank-call bridge is retained.
  Extended `linker_resident_hidden_branch.pl` with the `PHA / PHA / RTS` callee. All 1,127
  iteration checks passed (816 compile, 246 simulator, 65 component). Evidence:
  `bug-report/69-resident-stack-return/`.

**70. The stack reservation leaves out runtime helper calls, cart-RAM accesses and start-up
initializers.** So the linker accepts programs whose stack runs into their variables at high
RAM use.
- Helper calls: with a function that calls another and then does more work
  (`b(); y := y + 0;`) and RAM filled to 100%, the program links, `200 / 7` gives 0 and frames
  run 34 lines. The multiply version JAMs. 4 bytes reserved, 6 used.
- Every `swapram` access goes through a bridge to `swapram_read1`/`swapram_write1`: 8 bytes
  used against 2 reserved.
- The start-up code that fills an initialized `swapram uint8_t iv[4] := {...}` calls
  `swapram_write4` through a bridge: 10 bytes used against 4 reserved. At full RAM the program
  never finishes starting.
- The 6507 fingerprint diagnostic: `crc24_feed` calls `_shl24` three calls deep (6 bytes) and
  4 are reserved. With its RAM padded to 99-100%, the linker puts `crc24_feed`'s locals on
  $FA-$FB, where the helper's return address lands. No wrong value seen there yet; the bytes
  overwritten were dead scratch.
- Where: `linker/vcsc_ld.c:5320` (`reserve_call_stack_from_call_graph`) and the call-graph
  build (`4682-4702`, `4852-4861`, `5360-5365`): runtime-helper and `.banktarget` calls emitted
  by the compiler are not call-graph edges. c368bd8d (2026-12-18) replaced "peak + 2 + 2" with
  max(peak, 2, 4), which removed slack that had covered some of these cases.
- `vcsc-sim` can't show any of this, because its stack page is separate RAM (bug 91).
- [fixed] `c8c46db4`. Ordinary `JSR` instructions are collected from object listing records,
  and swapram helper edges are charged as bank bridges plus their internal pushed byte. The
  Newbroo suite from `/tmp/bug-70-tests` now passes all five programs: `div8`, `mul8`,
  `fingerprint_pad`, `swapaccess`, and `swapinit` (`stack reserve covers every call`).
  `linker_stack_reserve_e2e.pl` and its `bug70/` fixtures are now in `test/`.

**71. 3E, 3F, 3EX: a function with no bank qualifier that calls a fixed-bank function returns
into the wrong bank**, if that function makes any bank call (or into cart RAM if it touched
`swapram`).
- 3F: wrong value (67; expected 73). 3E and 3EX: "write to read-only cartridge memory at
  $BB00". This was a link error until 8570f481 (2026-11-27).
- Where: `linker/vcsc_ld.c:2172` (`c26_bank_directly_visible`), `11839`, `8762`. The linker's
  own comment says "Visibility alone is insufficient".
- [fixed] `db690ab0`. Automatic unqualified functions that reach a bank-switching callee
  now get a same-bank restore trampoline instead of a plain `JSR`; the trampoline is limited
  to functions without an inline bank-target pair. The Newbroo bug-71 suite passes 10/10:
  all mapper cases are either refused at link time or return with `marker = 73`, and every
  `bank0 autof` control passes. `linker_unqualified_caller_bank_e2e.pl` and `bug71/` are now
  in `test/`. Full iteration passed 1,129 checks (816 compile, 246 simulator, 67 component).

**72. 3E, 3F, 3EX: a cross-bank call to a function with no bank qualifier goes through a legacy
stub whose bank switch is `NOP $0000`**, which these carts ignore. Two functions at the same
address in different banks also share one stub, so bank 0's `f1` runs instead of bank 1's `f2`.
- Where: `linker/vcsc_ld.c:11653` (`find_or_add_bank_jsr_trampoline_entry`), `12500`
  (`encode_bank_jsr_entry`); since 739c8d6b (2026-08-01).
- [fixed] `d806b405`, `616551ca`. Trampoline entries are keyed by source and destination
  bank name as well as hotspot and target address, so same-address functions in different
  banks cannot share one stub. For 3E/3F/3EX the legacy entry is now a 17-byte data-selected
  form: it loads the destination descriptor and writes `$3F`, then restores the source bank
  after the callee returns. Full iteration passed 1,130 checks (816 compile, 246 simulator,
  68 component).

**73. The map's stack breakdown still describes the old sum.**
- `TOTAL source-bytes=$0000 hidden-bytes=$0004 total-bytes=$0004` for a program whose call path
  needs 2 bytes: the 4 is now a floor, not hidden bytes.
- Where: `linker/vcsc_ld.c:14120-14135`.
- [fixed] `6c9a4af7`. The map now computes the peak source stack path and reports the remainder
  of the reservation as hidden bytes. The animated-gallery golden totals changed from
  source 0 / hidden 2 to source 2 / hidden 0 for a 2-byte total. Full iteration passed 1,130
  checks (816 compile, 246 simulator, 68 component).

**74. The map says `bank-bridge=yes` for leaf and suffix calls that were turned into plain
JSRs.** Tail and checked calls are now reported right.
- Where: `linker/vcsc_ld.c` (`write_call_stack_diagnostics`, from line 13986).
- [fixed] `8bbc814b`. Bridge reporting now uses an explicit reported-bridge flag recorded
  from the lowered call form (inline bank target or swapram bridge), separate from the
  conservative stack-accounting bridge. The BEF Stella test was also exceeding its old
  240-second timeout under load; a direct run passed, so its timeout is now 600 seconds.
  Full iteration passed 1,130 checks (816 compile, 246 simulator, 68 component).

**75. FE carts crash at start-up if the program has one initialized global.** The start-up's
PLA dummy-reads $01FE, which switches the bank in the middle of the copy (runaway at
pc = $0000, no frames). The dev notes mention it (2026-08-29); the linker doesn't stop it.
- [fixed] `ae46b1f6`, `2ae73a7e`, `22139666`, `6de50072`. The startup copy loop saves its two live
  values in `$FC/$FD` instead of on the hardware stack; that loop has no `JSR/RTS`, so the
  ZP cells are safe there and no longer arm FE's delayed bank latch. The init-table cursor
  walk was replaced by linker-generated dispatch code, so startup no longer pulls the
  cursor across `$01FE`. Startup now jumps into the dispatch; it calls each initializer
  and jumps back to `_start_main` without pushing a return address for dispatch itself. Added
  `e2e_fe_initialized_global_verify.c26`. Full iteration passed 1,131 checks (816 compile,
  247 simulator, 68 component) before the dispatch tail-transfer follow-up. Updated the
  exact startup-related ROM and gallery accounting expectations in `9c7a0a97`.

**76. Stella 7.0 auto-detects seven VCSC cart types as the wrong scheme.** 3E, 3F, E0, UA, UASW
and WD as F8, and 32K FC as F4, so they crash unless the user passes `-bs`. The ASCII
signatures at $FFF8 don't help, because Stella doesn't read them. Checked against a
line-by-line port of Stella 7.0's CartDetector.
- [out of scope] VCSC emits documented mapper signatures; Stella chooses to ignore them and
  rely on heuristics. Matching those blind heuristics is Stella's responsibility, not a
  reason to reshape VCSC cartridge layouts. `-bs` remains the explicit workaround.

**77. The RGB colour builtins don't use Stella 7.0's palette**, though the docs say they track
it. 127 of 128 NTSC entries differ (Stella's $02 is 4a4a4a, VCSC's 3f3f3e), and 12 PAL
entries. Picking a colour by RGB can give the neighbouring shade. The tests load VCSC's own
palette file into Stella, which hides it. Where: `compiler/builtin_rgb.c`.
- [fixed] `2e61293d`. The NTSC and PAL tables now carry Stella 7.0's standard
  `PaletteHandler` values (SECAM already matched). Regenerated
  `test/fixtures/stella/stella.pal` from those tables and updated its slice and
  combined digests in `stella_palette_contract.pl` / `stella_test_lib.pl`.
  Updated the RGB codegen tests, the end-to-end nearest-colour and tie checks,
  the colour-alias compile checks, the poison background expectation, and the
  multisprite Stella pixel expectations. Verified: palette contract, NTSC/PAL/
  SECAM codegen, compiler palette option, both RGB end-to-end tests, colour
  compile tests, poison debug score, video-standard Stella captures, and
  multisprite Stella pixels.
- Follow-ups `85f1ed27` and `80efd5ef` refresh remaining raster expectations and
  NTSC/PAL references; `4823caad` and `20a161f1` update the tests that pin those
  references. `7fa98fd7` keeps the chess splash, empty-square ink and level
  indicator on the same blue (`$86`); their CPU and Stella checks still compare
  exact TIA values and pixels.

**78. The mapper signature at $FFF8 overwrites the NMI vector.** 2K and 4K carts get NMI $0000,
F8SC gets $4353 ("SC"). Harmless on a 6507, which has no NMI pin, but wrong in the image.
- [as designed, do not fix] Stella's mapper detection deliberately reads these signature
  bytes, including `SC`, and the 6507 has no NMI. The `$FFF8-$FFFB` reservation is as designed.

## 6. Library, examples, tests and docs

**79. The heart score component runs 264-line frames.** It draws 9 lines but declares 7 (12 and
10 with line markers). Its example and both heart compositions (`score_above/heart`,
`score_below/heart`). Where: `libraries/vcs/heart_score_component.c26`, the declared count
(`TEMPLATE_VISIBLE_SCANLINES_VALUE`, lines 91-93) against its draw.
- [fixed] The standalone demo budgets the actual nine-line draw. The marked
  profile fits ten lines by drawing the lower marker on the existing cleanup
  line, preserving the heart rows and marker widths. Native Stella traces now
  require consecutive 262-line frames in all three public ROMs and both
  composition fixtures. Cinder Run's marker-free ROM is byte-identical.

**80. The paddle example runs 263-line frames.** Its visible area starts with an extra empty
WSYNC (`examples/03_controllers/paddle/paddle.c26`).
- [fixed] The first visible line bypasses the extra WSYNC and redundant writes
  of already-cleared markers, joining the normal sampling path at the same
  cycle. Stella went from 263 to 262 lines with the raster shifted up one
  line and otherwise unchanged. The timing test covers short and multi-frame
  paddle charges.

**81. PAL and SECAM multisprite run 313-line frames with player 0 at Y 107 to 113**, which is
inside its allowed range: the mid-frame RESP1 line runs past cycle 76. Under a 1,250-frame
joystick sweep, 510 frames ran 313 lines. Where: `libraries/vcs/renderers/multisprite`, the
228-line profile.
- [fixed] P0's adjusted graphics pointer could start on the preceding page;
  the extra indexed-load cycle pushed RESP1/WSYNC too late. The 228-line
  profile now pads its aligned glyph block by 16 more bytes. Both PAL and
  SECAM reproduce 313 lines at Y=107 and Y=113 on the old code; native sweeps
  across Y=104–113 now stay at 312 lines. The 181/192-line layouts are unchanged.

**82. `position_layer.c26` with x from 120 to 127** (its documented range is 0 to 127) runs
267-line frames: a page-crossing table read pushes each WSYNC to cycle 77. No example uses it.
- [fixed] The unrolled paths now write HMP0/HMP1/HMM0/HMM1/HMBL directly,
  saving one cycle after RESP without changing horizontal positioning.
  Native Stella reproduced 267 lines at X=120 and X=127 before the fix;
  `vcs_position_layer_timing.pl` requires 262 lines across the entire X range.

**83. Every bank-switching diagnostic runs 261-line frames:** F8, F6, F4 and their SC forms,
4KSC, E0, F0, FC, 3E, 3F and 3EX. Where: `examples/07_diagnostics/bankswitching/splash.c26:33`
(`TIM64T := 95`) and lines 121-130; since 37c989fd (2026-12-04). Its comment and README
promise 262. The corrected #87 harness exposed the one-line shortfall.
- [fixed] The shared splash closeout adds one blanked scanline after the
  overscan deadline, leaving the visible kernel untouched. Stella confirmed
  262 lines and identical captured artwork across 19 before/after ROM checks.

**84. Cinder Run runs 263 to 266-line frames when you fire while running.** With the joystick
held right (the world scrolling), the overscan overruns every fourth frame (the
`enemy_art_cursor & 3` rotation through `prepare_monster`). One shot at frame 400 gives frames
407, 411 and 415 at 263, 264 and 263 lines; 2,400 frames of play give 16 long frames, of up
to 266 lines. Its timing test fires only while standing still. Where:
`examples/06_games/cinder_run/cinder_run.c26:1151-1172` (`finish_frame`, called in overscan at
1211-1216).
- [fixed] The overscan work now shares one cartridge bank, removing the
  repeated cross-bank calls without changing gameplay or the draw schedule.
  The timing regression holds Right while firing and checks for active shots
  during actual camera movement, with a 262-line period on every settled frame.

**85. The frame code's deadline wait assumes A is 0 when it writes VBLANK.** TIMINT's bit 6
(the PA7 edge flag: P0 right, or paddle 0's button) can leave $40 there, which turns on the
INPT4/5 latches, or $80 after an overrun, which grounds the paddle pots for the whole frame.
Where: `libraries/vcs/frame_ntsc.c26`, `libraries/vcs/frame_50hz_component.c26`.
- [fixed] The deadline pollers return zero in A on success and both underflow
  paths, so TIMINT status bits cannot leak into VBLANK. The normal poll keeps
  its cycle count. This also covers the chess copy and the field diagnostic's
  bank-local pollers. Regressions inject PA7 during normal and overdue polls
  and check both the VBLANK value and scanline phase.

**86. The cooperating-layers examples grew, and their test doesn't see it.** eb822815 converts
their motion code to C26: ROM +42, +76 and +76 bytes and RAM +2, +4 and +4 (no_score,
score_above, score_below; frames stay 262). The removed allowlist entry said the assembly
existed to "avoid scratch RAM". `test/vcs_layers_examples.pl:67` builds a frozen copy from
2026-11-11 (`test/fixtures/layers/examples/_common/`), not the example.
- [fixed] `vcs_layers_examples.pl` now compiles the real cooperating-layers
  example sources and pins their current RAM/stack budgets. The cooperating
  layers README was updated to the measured ROM/RAM sizes.

**87. The frame-timing harness runs the console timer one tick late.**
- Every deadline exits up to a line late, and the suite asks for "264 raw" lines to mean 262
  (77 places in 37 test files). So it passes the 261-line diagnostics (bug 83) as "47 frames at
  262 lines", and the 264-line heart (bug 79) is pinned at "266 raw".
- With the timer fixed, the harness gives 262 for the blank example, 264 for the heart and 261
  for the diagnostics, the same as an independent simulator. The comment in
  `libraries/vcs/frame_ntsc.c26` blames Stella's frame counting; the difference is the harness.
- Where: `test/vcs_frame_timing.cpp:318-330` (`timer_value`), `410` and `415` (`read_bus`).
- [fixed] The common frame harness and NTSC/PAL/SECAM scheduler harnesses
  now sample INTIM/TIMINT on the operand bus cycle, use the RIOT's next-cycle
  first decrement, and do not add an extra WSYNC stall at a line boundary.
  Assertions and output use the measured periods. Native Stella agrees on
  262 for blank and the repaired heart examples, 312 for PAL/SECAM, and 261
  for the original E0 diagnostic before the #83 repair.

**88. Assembly checks in run tests are never read.**
- test.pl reads `expectasm`, `expectasmordered` and `forbidasm` only for compile-only tests. A
  test with `expectexit` goes through `ruvcsc_e2e_case` (`test/test.pl:573-728`), which ignores
  them: 76 such lines in 13 tests do nothing.
- One would fail today: `e2e_adjacent_pointer_view_reads_verify.c26` (c977aaa4) expects
  `sta low_byte`, and the compiler writes `sta  low_byte` (11 of its 16 ordered lines).
- Unknown keys are ignored silently: `expectasmnot:` (3 files), `xfail:` (1).
- [fixed] `test.pl` now checks expectasm/expectasmordered/forbidasm/forbidcountasm
  for e2e compile-and-run cases too, recognizes `expectasmnot` as a forbidasm
  alias and `xfail` as a known directive, and rejects unknown expect/forbid
  directives. The stale spacing in `e2e_adjacent_pointer_view_reads_verify.c26`
  was updated to match the compiler's actual output.

**89. `make test` skips every chess test.** `test/Makefile:25-35` passes `--exclude-chess`,
while most commits in this release change chess.
- [intentional split] `831fa855` separates chess validation into `make chess_test`.
  Run both Make targets, or invoke `test/test.pl` from `test/` without either
  selection flag, for full coverage.

**90. Four tests can't fail.** `vcs_paddle_tutorial.pl` matches README phrases and checks the
ROM is 4,096 bytes (the 263-line paddle passes it). `vcs_chess_asm_migration.pl` checks that
migration comments exist. `context_history_format.pl` and `addons_vim.pl` print "ok" when the
`...` folder or Vim is missing.
- [fixed] `addons_vim.pl` now fails when headless Vim is unavailable.
  `context_history_format.pl` now fails when `developer-notes/` exists but
  `context-history/` is missing (stripped trees without developer-notes still
  pass). `vcs_chess_asm_migration.pl` also requires the excluded asm-heavy
  chess sources to exist and still contain asm blocks. `vcs_paddle_tutorial.pl`
  already rejects 263-line regressions via `--raw-lines 262` and safe
  visible-boundary checks; its 4K ROM-size check remains only a secondary guard.

**91. `vcsc-sim` RAM mirroring and decimal-mode ARR.**
- [fixed/tooling] `vcsc-sim` now has `--mirror-riot-ram`/`--no-mirror-riot-ram`
  to mirror 128-byte RIOT RAM ($80-$FF / $180-$1FF) and `--trap-read`/
  `--trap-write`/`--trap-mem` range traps for catching stack-overflow or
  forbidden RAM accesses. When `--vcs-riot` is selected and no mirror flag is
  given explicitly, RIOT-RAM mirroring defaults on (VCS auto mode); otherwise
  the default remains non-mirrored for compatibility.
- [fixed/tooling] Added `--trap-stack-push=RANGE` (CPU stack pushes only) and a
  map-aware `test/vcs_example_stack_trap.pl` sweep that runs each VCS example
  with random inputs and stack-push traps beyond the reserved stack (map
  `RAMACCESS` ranges are excluded). This addresses the bug-70 overlap-detection
  gap for the VCS path.
- [verification note] Decimal-mode ARR remains covered by existing 6507
  fingerprint/ARR probes (`vcs_fingerprint.pl` / 6507 fingerprint example), but
  no dedicated exhaustive decimal ARR matrix was added in this pass.

**92. Docs that disagree with the code.**
- `BANKSWITCHING.md:108` calls the six-byte bank-call sequence "indivisible", and
  `compiler/README.md:813` and `ABI.txt:133` describe only the full call, while
  `linker/README.md:527-533` now allows shortening it on 3F, 3E and 3EX.
- `compiler/README.md:1678` says "The compiler does not assume A or flags survive across
  source statements". The lowerings do assume it (bug 27 comes from that).
- `compiler/README.md:1671-1676` says signed forms go through the general machinery; signed
  byte guards and signed compares now have their own lowerings.
- The DRA table (`compiler/README.md:1438-1472`) says arithmetic and casts are refused, but
  `$A := g & 0x0F` works, and so do the compares `$X < 5`, `$Y != 200` and `$A >= g`.
- `examples/README.md:79-83` calls chess "an 8K classic-3E rendering study ... no gameplay yet"
  (it's a 16K full game), and line 93 counts 126 example Makefiles (there are 127).
- `libraries/vcs/E0/README.md` and `F0/README.md` say `entry.s26` is intentionally empty; both
  files hold selector code.
- ASM_MIGRATION.md's last follow-up (433) gives chess bank 5 at 1,872 bytes used and 48 free;
  the release ROM has 1,870 and 50. The release ROM's hash isn't recorded anywhere.
- Test messages lag their pins: `vcs_animated_gallery_ram_accounting.pl:196` checks 79 and says
  "expected 77"; `vcs_chess_ui.pl:106-107` pins $00C1 (193) and says "194-byte".
- [fixed] Documentation updated to match current code/behavior: bank-call docs
  now describe the normal six-byte bundle and the proven 3F/3E/3EX plain-`JSR`
  relaxation; compiler docs state that A/flags are not guaranteed across source
  statements and document proven signed-byte/direct DRA lowering forms;
  examples/README describes chess as the 16K 3E game and gives the current
  example Makefile count; E0/F0 READMEs describe the real `entry.s26`
  normalization ladders; follow-up 433 records the final release ROM bank-5
  usage and SHA-256. The two stale test diagnostics were already corrected by
  `9c7a0a97` and `7fa98fd7`.

**93. The field diagnostic can run long frames in some controller modes.**
- [fixed] `vcsc_diagnostic.c26` paddle frames overran the vblank timer in
  normal (non-init) paddle mode: `diagnostic_text_vblank()` plus
  `diagnostic_paddles_vblank()` (7x4-WSYNC sample cycles) exceeded the NTSC
  37-line vblank budget (and PAL/SECAM also saw 313-line frames). Made
  `four_paddles.c26` `VBLANK_CYCLES`/`OVERSCAN_CYCLES` configurable parameters
  (default unchanged), trimmed the diagnostic to 5 vblank sample cycles, and
  compensated `+4` raw elapsed units so paddle accounting stays at the default
  14 raw units. `vcs_diagnostic_paddle_sampling.pl` is tightened to exact
  262/312 line counts; `vcs_diagnostic_cartridge.pl` and paddle sampling pass.

**94. Standalone CPU probes still have copies of the old RIOT model.**
- [fixed] Migrated standalone probes/oracles to the common `RiotTimer` model
  (`simulator/mos6502/riot_timer.h`) instead of their old ad-hoc prescaler math
  (which decremented after a full divider interval and did not match INTIM/TIMINT
  read semantics). Updated: `disassembler/dynamic_video_probe.cpp`,
  `disassembler/concrete_discovery.cpp`, `test/vcs_visible_trace_compare.cpp`,
  `test/vcs_six_glyph_raster.cpp`, `test/vcs_six_glyph_wide_raster.cpp`,
  `test/vcs_six_glyph_big_wide_raster.cpp`,
  `test/vcs_six_glyph_standalone_entry.cpp`, `test/vcs_two_plus_two_controls.cpp`,
  `test/vcs_multisprite_profiles.cpp`, `test/vcs_multicolor_example_matrix.cpp`,
  `test/vcs_all_five_interactive_example_matrix.cpp`. Recalibrated stale
  frame-count/line expectations that were calibrated to the old model
  (262 raw lines; shifted entry lines) in affected tests/oracles.

**95. Compiler-managed 3E+ `swapram` does not validate end to end.**

- [fixed] The standard profile now allocates 32 KiB of physical `swapram` and
  allows selecting any one of the four windows with
  `VCS_3EPLUS_SWAPRAM_SEGMENT`. The linker rejects aliasing/oversized regions,
  permits exact-capacity allocations, and emits the segment bits in both
  helper addresses and `swapram_bank` relocations. Segment 3 uses an 11-byte
  RIOT-RAM relay to restore home ROM before resuming. `swapram_zero` uses a
  full 16-bit count. `test/vcs_3eplus_swapram.pl` checks the on-bus selectors
  for all 256 IDs, exact zero writes at page boundaries, and caller/stack
  restoration. The original failures are recorded below.

- The public `3E+/mapper.c26` no longer declares `mem swapram`; a minimal
  fixture fails at the declaration with `unexpected IDENTIFIER`:

  ```c26
  instantiate "3E+/mapper.c26" as mapper (VCS_3EPLUS_BANKS:=3)
  swapram uint8_t slot;
  bank0 void main(void) { slot := 0x5a; while (1) { } }
  ```

- To test past that failure, add a test-local declaration immediately after the
  `instantiate`: `mem swapram { $size:0x20000 $bank_size:0x0200
  $read_window:0x1000 $write_window:0x1200 $rw $swapram };`. Link with `-Map` to
  verify the object's logical ID and run `vcsc-sim --map MAP --trace=2` to
  verify the actual write to `$003E`; a read of the same lvalue isn't an
  independent check. A sweep of all 256 IDs found `$00–$7F` emitted exactly and
  `$80–$FF` emitted as `$00–$7F` (e.g. `$FF` emitted `$7F`). The helper shifts
  `ptr1+1` but ignores bit 0 of `arg0`, so it never actually selects segments
  2 or 3. All 256 per-ID lvalue write/read checks returned the written value
  because both helper paths lost the same bit. Padding was split across object
  files; the `$FF` probe used 511 bytes because a full final 512-byte object
  hit `invalid swapram placement for BSS.swapram` at exact capacity.
- The 256 IDs are selector values, **not** independent storage. In a combined
  fixture, writing `$A5` at offset zero through ID `$40` replaced the `$5A`
  previously stored through ID `$00`. Both select physical RAM bank 0 in
  different CPU segments. Stella and `vcsc-sim` both model 64 physical
  512-byte banks (32 KiB). Also, a real `$FF` write to `$3E` from startup ROM
  replaces segment 3 before the next opcode fetch; restoring the selector's
  high bit alone would therefore break a helper executing in that segment.
- An uninitialized global `swapram uint8_t slot[257]` produced 256 startup
  zero writes; `[511]` did the same. The write trace was exact for lengths
  1, 255, 256, and 512. Test the writes or pre-dirty the RAM: initially zero
  simulator RAM can hide the shortened `swapram_zero` operation.


### Follow-up suite verification

The combined suite (`cd test && perl test.pl --jobs 8`) ran all 1,753 tests,
including all 18 chess cases. It passed 1,747; the six failures all passed
on focused reruns after their fixes. Four were stale fixture or test-output
expectations. The native bank diagnostics (`bf1c0fb1`) and large-ROM disassembly
round trip (`63f13063`) needed more time, with their assertions unchanged.
