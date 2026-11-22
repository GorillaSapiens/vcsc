#!/usr/bin/perl
# This file is covered under CC0-1.0. See examples/LICENSE.txt.
# Extract just the big_ascii glyphs used by the board-flip wait screen.
use strict;use warnings;
my($font,$output)=@ARGV;defined$output or die"usage: $0 BIG_ASCII.c26 OUTPUT.c26\n";
open my$f,'<',$font or die$!;local$/;my$s=<$f>;close$f;
my%glyph;
for my$c(split//,' PLEASEWAIT'){
 next if exists$glyph{$c};my$code=sprintf('%02X',ord$c);
 $s=~m{// 0x\Q$code\E .*?VCS_FONT_GLYPH\((.*?)\)}s or die"missing big_ascii $c";
 my@rows=$1=~/0b([.X]{8})/g;@rows==16 or die'big_ascii height';
 $glyph{$c}=[map{tr/.X/01/;oct("0b$_")}@rows];
}
open my$o,'>',$output or die$!;
print{$o}"// This file is covered under CC0-1.0. See examples/LICENSE.txt.\n// PLEASE / WAIT: unmodified big_ascii glyphs in six 16-pixel slots.\n";
for my$i(0..5){
 my@rows=(@{$glyph{substr('PLEASE',$i,1)}},@{$glyph{substr(' WAIT ',$i,1)}});
 print{$o}"bank1 page const uint8_t wait_bitmap_$i\[32\] := {",join(',',@rows),"};\n";
}
print{$o}"bank1 const uint8_t wait_progress_level[19] := {",join(',',map{int($_*16/18)}0..18),"};\n";
close$o or die$!;
