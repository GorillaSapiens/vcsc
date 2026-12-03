" SPDX-License-Identifier: CC0-1.0
" See ../LICENSE.txt. S26 expression braces are not indentation scopes.
if exists('b:did_ftplugin')
   finish
endif
let b:did_ftplugin = 1
setlocal expandtab shiftwidth=3 softtabstop=3 autoindent
setlocal comments=:; commentstring=;\ %s
let b:undo_ftplugin = 'setlocal expandtab< shiftwidth< softtabstop< autoindent< comments< commentstring<'
