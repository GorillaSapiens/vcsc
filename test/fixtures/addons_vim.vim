" Headless regression driver; loaded by addons_vim.pl, never by the editor.
set nocompatible
set nomore
let s:repo = $VCSC_VIM_REPO
let s:tmp = $VCSC_VIM_TMP
function! LoadAddon(path) abort
   execute 'source' fnameescape(s:repo . '/addons/' . a:path)
endfunction
function! Group(line, token, expected) abort
   let column = match(getline(a:line), '\V' . a:token) + 1
   call assert_true(column > 0, a:token)
   call assert_equal(a:expected, synIDattr(synID(a:line, column, 1), 'name'), printf('%d:%s', a:line, a:token))
endfunction
try
   execute 'edit' fnameescape(s:tmp . '/input.c26')
   call LoadAddon('c26.vim')
   syntax sync fromstart
   call Group(12, '@loop', 'vcscAsmLabel')
   call Group(12, 'lda', 'vcscAsmOpcode')
   call Group(13, 'comment', 'vcscAsmComment')
   call Group(14, '.echo', 'vcscAsmDirective')
   call Group(15, "'}", 'vcscAsmCharacter')
   call Group(16, 'sta', 'vcscAsmOpcode')
   call Group(18, '$A', 'c26Register')
   call Group(19, 'lda', 'vcscAsmOpcode')
   call LoadAddon('ftplugin/c26.vim')
   call LoadAddon('indent/c26.vim')
   call assert_equal(3, &l:shiftwidth)
   call assert_equal(3, &l:softtabstop)
   call assert_true(&l:expandtab)
   normal! gg=G
   call assert_equal(readfile(s:tmp . '/expected.c26'), getline(1, '$'), 'formatter-compatible =')
   " Incomplete buffers still indent for interactive editing.
   %delete _
   call setline(1, ['void f(void) {', 'asm {', 'lda #{2 * {3 + 4}}', ''])
   call assert_equal(6, C26Indent(4))
   " Full layout formatting is explicit, not a side effect of indentation.
   %delete _
   call setline(1, ['void f(void) { if (ready) { ready--; } }'])
   normal! gggqG
   call assert_equal(['void f(void) {', '   if (ready) {', '      ready--;', '   }', '}'], getline(1, '$'))
   execute b:undo_indent
   execute b:undo_ftplugin
   unlet! b:did_indent b:did_ftplugin b:current_syntax
   syntax clear
   %delete _
   call setline(1, ['void f(void) {', '   asm { lda #0 }', '   WSYNC := $A;', '   _; $_; $P; $exactops;', '   asm lda #1; WSYNC := $X;', '}'])
   call LoadAddon('c26.vim')
   syntax sync fromstart
   call Group(3, '$A', 'c26Register')
   call Group(4, '_', 'c26Unsupported')
   call Group(4, '$_', 'c26Unsupported')
   call Group(4, '$P', 'c26Unsupported')
   call Group(4, '$exactops', 'c26Unsupported')
   call Group(5, '$X', 'c26Register')
   unlet! b:current_syntax
   syntax clear
   %delete _
   call setline(1, ["lda #'A", 'sta WSYNC', '; TODO comment', '.echo "text"', "lda #'B'", 'opff.z $80'])
   call LoadAddon('s26.vim')
   call LoadAddon('ftplugin/s26.vim')
   syntax sync fromstart
   call Group(1, "'A", 's26Character')
   call Group(2, 'sta', 'vcscAsmOpcode')
   call Group(3, 'TODO', 's26Todo')
   call Group(4, '.echo', 's26Directive')
   call Group(5, "'B'", 's26Character')
   call Group(6, 'opff', 'vcscAsmRawOpcode')
   call Group(6, '.z', 'vcscAsmModifier')
   call assert_equal(3, &l:shiftwidth)
   call assert_true(&l:expandtab)
catch
   call add(v:errors, v:exception . ' at ' . v:throwpoint)
endtry
if !empty(v:errors)
   call writefile(v:errors, s:tmp . '/errors')
   cquit
endif
qa!
