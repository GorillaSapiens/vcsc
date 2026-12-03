```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

# VCSC editor tools

All files in `addons/` are covered under **CC0-1.0**. See
[`LICENSE.txt`](LICENSE.txt) for the license text.

## C26 indentation

Example and library C26 sources use three spaces per nesting level, including
assembly blocks. Check or fix indentation with:

```sh
perl addons/format_c26.pl path/to/source.c26
perl addons/format_c26.pl --write path/to/source.c26
```

The formatter changes only whitespace: executable statements get separate lines,
and block bodies and closing braces get their own indented lines. It recognizes C26 scopes,
continuations, conditional branches, comments, literals, and assembly blocks;
assembler expression braces do not introduce C26 nesting. The test suite checks
all example and library C26 files for consistent, repeatable indentation.

## Vim syntax files

`c26.vim` and `s26.vim` provide Vim/Neovim syntax highlighting for VCSC source
and assembler files.

They are intentionally based on the VCSC lexers rather than treating `.c26` as
ordinary C.  In particular, the C26 highlighter understands:

- C26 assignment with `:=` rather than C's `=`; a lone `=` is highlighted as an error;
- source/template words such as `include`, `instantiate`, `as`, `alias`, and
  `parameter`;
- VCSC declaration/topology words including `mem`, `bank`, `cartridge`,
  `recommend`, `require`, `ref`, `page`, `align`, `writeonly`, `noinit`, and `xform`;
- switch ranges using `to`; `..` and `...` are highlighted as errors because
  neither is valid C26 syntax;
- hexadecimal, octal, decimal, and binary literals with optional `_`
  separators;
- visual binary literals such as `0b...X....`, where `.`, `x`, and `X` are
  accepted binary glyphs by the C26 lexer;
- `$flag` and `$flag:value` declaration flags;
- the C26 conditional-compilation directives `#if`, `#ifdef`, `#ifndef`,
  `#elif`, `#else`, and `#endif`;
- legacy `asm ...;` and braced `asm { ... }`, including nested expression
  braces, labels, directives, comments, and literals;
- Direct Register Access (`$A`, `$X`, etc.); obsolete `_`, `$_`, `$P`, and
  `$exactops` spellings are highlighted as errors.

The S26 highlighter follows the VCSC assembler syntax, including labels,
directives, official and enabled unofficial opcodes, raw `opXX` opcodes, and
VCSC opcode modifiers.  It likewise highlights `..` and `...` as errors:

```text
.z .zx .zy .a .ax .ay .i .ix .iy .same .cross .flex
```

Inline assembler in `c26.vim` and standalone assembler in `s26.vim` use the
same `vcscAsm*` highlight groups, so the colors match by construction:

- opcode -> `Statement`
- opcode modifier -> `Type`
- symbolic operand/argument -> `Identifier`
- numeric operand -> `Number`
- A/X/Y register -> `Special`
- immediate marker and expression punctuation -> `Operator`

## Vim installation

Copy or symlink the syntax, ftplugin, and indent files into your Vim runtime:

```sh
mkdir -p ~/.vim/syntax ~/.vim/ftdetect ~/.vim/ftplugin ~/.vim/indent
ln -s /path/to/vcsc/addons/c26.vim ~/.vim/syntax/c26.vim
ln -s /path/to/vcsc/addons/s26.vim ~/.vim/syntax/s26.vim
ln -s /path/to/vcsc/addons/ftplugin/c26.vim ~/.vim/ftplugin/c26.vim
ln -s /path/to/vcsc/addons/ftplugin/s26.vim ~/.vim/ftplugin/s26.vim
ln -s /path/to/vcsc/addons/indent/c26.vim ~/.vim/indent/c26.vim
```

Then create `~/.vim/ftdetect/vcsc.vim` containing:

```vim
augroup filetypedetect
  autocmd BufRead,BufNewFile *.c26 setfiletype c26
  autocmd BufRead,BufNewFile *.s26 setfiletype s26
augroup END
```

Enable `filetype plugin indent on` and `syntax enable` in your vimrc.
For Neovim, use the corresponding directories under `~/.config/nvim/`.

Both filetypes use spaces and three-space indentation steps. S26 preserves
the preceding line's indentation; assembler expression braces do not add levels.
C26's `=` operator follows the formatter's scope, continuation, alias, and
conditional-branch rules, including braced assembly. It works on incomplete
buffers without rewriting statements. Explicit `gq` uses the canonical Perl
formatter (`format_c26.pl --stdin`) and also expands statements and blocks.
Keep the addon directory together (symlinks resolve to it) so this command can
find the formatter. Perl is needed for `gq`, not for interactive indentation.
Use `gg=G` to reindent a buffer, or `gggqG` to format its complete layout.

For a one-off buffer, either of these also works:

```vim
:set syntax=c26
:set syntax=s26
```

The files use standard Vim highlight groups rather than hard-coded colors, so
they follow the active colorscheme.

Run editor regressions with `perl test/addons_vim.pl /absolute/path/to/vcsc`.
The test uses headless Vim without user configuration, checks syntax boundaries
and indentation against the Perl formatter, and exercises explicit formatting.
If Vim is not installed it reports a skip on stderr; Vim is not required to
build the compiler or use the standalone formatter.
