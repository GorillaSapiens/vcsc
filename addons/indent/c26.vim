" SPDX-License-Identifier: CC0-1.0
" See ../LICENSE.txt. Keep lexical rules aligned with format_c26.pl.
if exists('b:did_indent')
   finish
endif
let b:did_indent = 1
setlocal autoindent nosmartindent nocindent
setlocal indentexpr=C26Indent(v:lnum)
setlocal indentkeys=0{,0},0),0],0#,!^F,o,O,e
let b:undo_indent = 'setlocal autoindent< smartindent< cindent< indentexpr< indentkeys<'

function! C26Indent(lnum) abort
   let depth = 0
   let parens = 0
   let brackets = 0
   let assembly = 0
   let comment = 0
   let pending = 0
   let macro = 0
   let branches = []
   for number in range(1, a:lnum)
      let body = substitute(getline(number), '^\s*', '', '')
      let closing = body =~# '^}'
      let level = depth - closing
      if !assembly && (parens || brackets) && !closing && body !~# '^[)\]]'
         let level += 1
      endif
      let level += macro
      if number == a:lnum
         return body =~# '^#' ? 0 : max([0, level * 3])
      endif
      if macro
         let macro = body =~# '\\$'
         continue
      endif
      if !comment && !assembly && body =~# '^#'
         let directive = matchstr(body, '^#\s*\zs\w\+')
         if index(['if', 'ifdef', 'ifndef'], directive) >= 0
            call add(branches, [depth, parens, brackets])
         elseif index(['else', 'elif'], directive) >= 0 && !empty(branches)
            let [depth, parens, brackets] = copy(branches[-1])
         elseif directive ==# 'endif' && !empty(branches)
            call remove(branches, -1)
         endif
         continue
      endif
      if !comment && !assembly && body =~# '^alias\>'
         let macro = body =~# '\\$'
         continue
      endif
      while !empty(body)
         if comment
            let end = matchend(body, '\*/')
            if end < 0
               break
            endif
            let comment = 0
            let body = strpart(body, end)
            continue
         endif
         if assembly && body =~# '^;' || !assembly && body =~# '^//'
            break
         endif
         if !assembly && body =~# '^/\*'
            let comment = 1
            let body = strpart(body, 2)
            continue
         endif
         let literal = matchstr(body, '^"\%(\\.\|[^"\\]\)*"')
         if empty(literal)
            let literal = assembly ? matchstr(body, "^'\\%(\\\\.\\|[^'\\\\]\\)'\\?") : matchstr(body, "^'\\%(\\\\.\\|[^'\\\\]\\)*'")
         endif
         if !empty(literal)
            let body = strpart(body, strlen(literal))
            continue
         endif
         if !assembly && body =~# '^asm\>'
            let opener = matchstr(body, '^asm[ \t]*{')
            if !empty(opener)
               let assembly = 1
               let depth += 1
               let body = strpart(body, strlen(opener))
               continue
            elseif body =~# '^asm\s*$'
               let pending = 1
               break
            else
               let legacy = matchstr(body, '^asm[ \t]\+[^;]*;\?')
               if !empty(legacy)
                  let body = strpart(body, strlen(legacy))
                  continue
               endif
            endif
         endif
         let token = matchstr(body, '^\%([A-Za-z_][A-Za-z_0-9]*\|.\)')
         let body = strpart(body, strlen(token))
         if assembly
            if token ==# '{'
               let assembly += 1
            elseif token ==# '}'
               let assembly -= 1
               let depth -= assembly == 0
            endif
         elseif pending && token ==# '{'
            let pending = 0
            let assembly = 1
            let depth += 1
         else
            let depth += (token ==# '{') - (token ==# '}')
            let parens += (token ==# '(') - (token ==# ')')
            let brackets += (token ==# '[') - (token ==# ']')
         endif
      endwhile
   endfor
   return 0
endfunction
