" SPDX-License-Identifier: CC0-1.0
" See ../LICENSE.txt.
if exists('b:did_ftplugin')
   finish
endif
let b:did_ftplugin = 1
setlocal expandtab shiftwidth=3 softtabstop=3
setlocal commentstring=//\ %s
let s:formatter = fnamemodify(resolve(expand('<sfile>:p')), ':h:h') . '/format_c26.pl'
" Explicit gq uses the canonical formatter, including statement expansion.
let &l:formatprg = 'perl ' . shellescape(s:formatter) . ' --stdin'
let b:undo_ftplugin = 'setlocal expandtab< shiftwidth< softtabstop< commentstring< formatprg<'
