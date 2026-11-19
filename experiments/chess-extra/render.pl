#!/usr/bin/perl
# Build an isolated H..A margin-label prototype from the committed renderer.
use strict;use warnings;use Cwd qw(abs_path);use File::Path qw(make_path);
my($repo,$tmp)=@ARGV;defined$tmp or die"usage: $0 REPO NEW_OUTPUT_DIRECTORY\n";
$repo=abs_path($repo);!-e$tmp or die'output directory exists';make_path($tmp);$tmp=abs_path($tmp);
sub load{open my$f,'<',shift or die$!;local$/;return<$f>}
sub save{my($p,$s)=@_;open my$f,'>',$p or die$!;print{$f}$s;close$f or die$!}
my$inherited=$ENV{INHERITED}?1:0;
$inherited&&$ENV{SHORT} and die'INHERITED currently uses 24-line ranks; omit SHORT';
my$generator=$inherited?'make_inherited_kernel.pl':'make_kernel.pl';
system($^X,"$repo/experiments/chess-extra/$generator","$tmp/kernel.c26")==0 or die'kernel';
my$s=load("$repo/examples/06_games/chess/chess.c26");
$s=~s{include "kernel.c26"}{include "$tmp/kernel.c26"} or die'kernel include';
$s=~s{include "splash.c26"}{include "$repo/examples/06_games/chess/splash.c26"} or die'splash include';
if(!$inherited){
$s=~s/NUSIZ0 := 4;NUSIZ1 := 4;/NUSIZ0 := 6;NUSIZ1 := 6;/ or die'NUSIZ';
$s=~s/COLUP0 := piece_colors\[0\];COLUP1 := piece_colors\[1\];/COLUP0 := 0xc3;COLUP1 := piece_colors[1];/ or die'initial green';
$s=~s/(asm ldx #\$46;\n\s*)asm nop;(\n\s*asm jmp \$1000;)/${1}asm bit.z \$40;$2/ or die'cycle-one entry';
$s=~s/(write_operand\(\);cell\+\+;)/if (!cell) { value += 8; }$1/ or die'absolute first color';
}else{
 my$checker=!$ENV{STRIPES};
 $s=($checker?"// INHERITED_CHECKER\n":"// INHERITED_STATIC_REFERENCE\n").$s;
 if($checker){
  # First three blank graphics loads on each rank set PF0/PF1/PF2 before
  # their first visible pixels. Subsequent lines need no playfield writes.
  $s=~s/if \(!\(rank & 1\) && !cell\) \{.*?write_operand\(\);operand \+= 2;value := 0x4f;write_operand\(\);/if (!(rank \& 1) \&\& cell < 3) {
             value := 0x3c;
             if (rank \& 2) { value := 0xc3; }
             if (!cell) { value := 0;if (rank \& 2) { value := 0xc0; } }
             write_operand();operand += 2;value := 0x4d + cell;write_operand();/s or die'checker blank-load substitution';
  $s=~s/(initialize_raster_step\(\);)/if (startup_phase == 1 \&\& !(rank \& 1) \&\& cell < 3 \&\& INTIM < 30) { return; }$1/ or die'checker patch budget';
 }else{
  $s=~s/if \(!\(rank & 1\) && !cell\)/if (0)/ or die'no PF2 glyph substitution';
 }
 # The second odd-line color store is absolute (STX/STY absolute, +$08).
 $s=~s/(write_operand\(\);cell\+\+;)/if ((cell \& 7) == 5) { value += 8; }$1/ or die'absolute inherited color';
 if(!$checker){$s=~s/(bank3 void prepare_board\(void\) \{.*?)(PF0 := 0;PF1 := 0;PF2 := 0;)/${1}PF0 := 0x30;PF1 := 0x3c;PF2 := 0x3c;/s or die'static reference';}
 $s=~s/HMCLR := \$A;/HMCLR := \$A;HMP0 := 0x10;HMP1 := 0;/ or die'early motion';
}
$s=~s/CURSOR_SQUARE :=27/CURSOR_SQUARE :=255/ or die'cursor';
$s=~s/if \(kind == CURSOR_SQUARE\) \{ kind := 7; \}/if (slot == 8) { kind := 0; }/ or die'label slot';
$s=~s/value := pieces\[startup_glyph_base\[kind\] \+ source\];/if (slot == 8) { value := extra_letters[startup_rank_base[rank] + source]; } else { value := pieces[startup_glyph_base[kind] + source]; }/ or die'label glyph';
my@letters=(
 [qw(90 90 90 f0 90 90 90 00)], # H
 [qw(60 90 80 b0 90 90 60 00)], # G
 [qw(f0 80 80 e0 80 80 80 00)], # F
 [qw(f0 80 80 e0 80 80 f0 00)], # E
 [qw(e0 90 90 90 90 90 e0 00)], # D
 [qw(60 90 80 80 80 90 60 00)], # C
 [qw(e0 90 90 e0 90 90 e0 00)], # B
 [qw(60 90 90 f0 90 90 90 00)], # A
);
my$font='bank2 const uint8_t extra_letters[64] := {'.join(',',map{map{hex$_}@$_}@letters)."};\n";
$s=~s/(bank2 const uint8_t pieces)/$font$1/ or die'font insertion';
my$piece_rows=$inherited?9:8;
if($inherited){
 my%pieces;my$name;
 for my$line(split/\n/,load("$repo/experiments/chess-extra/pieces.txt")){
  next if$line eq'';
  if($line=~/\A(?:bishop|king|knight|pawn|queen|rook)\z/){exists$pieces{$line} and die'duplicate piece';$name=$line;$pieces{$name}=[];next;}
  defined$name&&$line=~/\A[.X]{6}\z/ or die'invalid piece artwork';
  (my$bits=$line)=~tr/.X/01/;push@{$pieces{$name}},oct("0b$bits")<<1;
 }
 keys(%pieces)==6 or die'missing piece';
 my@art=(0)x9;
 for my$kind(qw(pawn rook knight bishop queen king)){
  my@rows=@{$pieces{$kind}};
  @rows==($kind eq'pawn'?8:9) or die"piece height $kind";
  unshift@rows,0 if$kind eq'pawn';push@art,@rows;
 }
 push@art,0x81,0x42,0x24,0x18,0,0x18,0x24,0x42,0x81;
 my$init='bank2 const uint8_t pieces[72] := {'.join(',',@art).'};';
 $s=~s/bank2 const uint8_t pieces\[64\] := \{.*?\};/$init/s or die'nine-row artwork';
 $s=~s/PIECE_ROWS :=8/PIECE_ROWS :=9/ or die'piece height';
 $s=~s/stretch_row\[12\] := \{8,8,0,1,2,3,4,5,6,7,8,8\}/stretch_row[12] := {9,9,0,1,2,3,4,5,6,7,8,9}/ or die'nine-row stretch';
 # Nine rows span sixteen scanlines between first and last lit row. Place
 # their center within half a scanline of the cell center on either parity.
 my$odd='bank2 const uint8_t odd_stretch_row[12] := {9,0,1,2,3,4,5,6,7,8,9,9};';
 $s=~s/(bank2 const uint8_t stretch_row)/$odd\n$1/ or die'odd nine-row stretch';
 $s=~s/source := stretch_row\[source\];/if (slot < 8 \&\& (slot \& 1)) { source := odd_stretch_row[source]; } else { source := stretch_row[source]; }/ or die'center both parities';
 $s=~s/value := extra_letters\[startup_rank_base\[rank\] \+ source\];/value := 0;if (source < 8) { value := extra_letters[startup_rank_base[rank] + source]; }/ or die'label row bound';
}
if(my$mode=$ENV{MIXED}) {
 $mode==1||$mode==2 or die'MIXED must be 1 or 2';my$bias=$mode==2?8:0;
 my@board=map{my$r=int($_/8);(1+$r%6)|((((($r+$bias)>>int(($_%8)/2))&1)^($_%2))<<3)}0..63;
 my@packed=map{$board[2*$_]|($board[2*$_+1]<<4)}0..31;
 my$init='bank2 const uint8_t starting_board[32] := {'.join(',',@packed).'};';
 $s=~s/bank2 const uint8_t starting_board\[32\] := \{.*?\};/$init/s or die'mixed fixture';
}
if(defined$ENV{PATTERN}) {
 $ENV{PATTERN}=~/\A[0-9a-fA-F]{1,2}\z/ or die'PATTERN must be a hex byte';
 my@art=((0)x$piece_rows,(hex($ENV{PATTERN}))x(6*$piece_rows),(0)x$piece_rows);
 my$init='bank2 const uint8_t pieces['.(8*$piece_rows).'] := {'.join(',',@art).'};';
 $s=~s/bank2 const uint8_t pieces\[\d+\] := \{.*?\};/$init/s or die'edge-pattern fixture';
}
if($ENV{SHORT}) {
 my@numbers=(
  [qw(20 60 20 20 20 20 70 00)], [qw(70 88 08 10 20 40 f8 00)],
  [qw(f0 08 08 70 08 08 f0 00)], [qw(10 30 50 90 f8 10 10 00)],
  [qw(f8 80 80 f0 08 08 f0 00)], [qw(70 80 80 f0 88 88 70 00)],
  [qw(f8 08 10 20 40 40 40 00)], [qw(70 88 88 70 88 88 70 00)],
 );
 my$n='bank2 const uint8_t extra_numbers[64] := {'.join(',',map{map{hex$_}@$_}@numbers)."};\n";
 $s=~s/(bank2 const uint8_t pieces)/$n$1/ or die'numbers';
 $s=~s/SQUARE_SCANLINES :=24/SQUARE_SCANLINES :=20/ or die'square height';
 $s=~s/stretch_row\[12\] := \{8,8,0,1,2,3,4,5,6,7,8,8\}/stretch_row[10] := {8,0,1,2,3,4,5,6,7,8}/ or die'stretch';
 $s=~s/source \+= 6/source += 5/ or die'half height';
 $s=~s/rank < 16/rank < 18/g;
 $s=~s/rank == 15/rank == 17/g;
 $s=~s/\(rank \+ 1\) & 15/(rank + 1) \& 31/ or die'bank count';
 $s=~s/if \(slot == 8\) \{ kind := 0; \}/if (slot == 8 || rank >= 16) { kind := 0; }/ or die'footer kind';
 $s=~s/if \(slot == 8\) \{ value := extra_letters\[startup_rank_base\[rank\] \+ source\]; \} else \{ value := pieces\[startup_glyph_base\[kind\] \+ source\]; \}/if (rank >= 16) { value := 0;if (slot < 8) { value := extra_numbers[startup_glyph_base[slot] + source]; } } else { if (slot == 8) { value := extra_letters[startup_rank_base[rank] + source]; } else { value := pieces[startup_glyph_base[kind] + source]; } }/ or die'footer glyph';
 $s=~s/read_board\(\);\n(\s*\/\/ X holds)/if (rank < 16) { read_board(); } else { kind := 0; }\n$1/ or die'footer colors';
 $s=~s/write_operand\(\);operand \+= 2;value := 0x4f;/if (rank >= 16) { value := 0xc3; }write_operand();operand += 2;value := 0x4f;/ or die'footer PF2';
 $s=~s/write_operand\(\); cell\+\+;/if (rank >= 16) { value := 0; }write_operand(); cell++;/ or die'footer field';
 $s=~s/if \(rank & 2\) \{ value \|= 0xc0; \}/if (rank < 16 \&\& (rank \& 2)) { value |= 0xc0; }/ or die'footer bank mask';
 $s=~s/(asm sta HMCLR;\n)/$1   asm .repeat 12;asm sta WSYNC;asm .endrepeat;\n/ or die'blank tail';
 # The unused footer lead-in sets X to green. A retains the zero PF1 mask
 # for the redirected PF2 store; subsequent footer STX colors use green.
 $s=~s/value := 0x4f;write_operand\(\);/value := 0x4f;write_operand();if (rank >= 16) { operand -= 3;value := 0xa2;write_operand(); }/ or die'footer green register';
 $s=~s/(initialize_raster_step\(\);)/if (rank >= 16 \&\& startup_phase == 1 \&\& !cell \&\& !(rank \& 1) \&\& INTIM < 29) { return; }$1/ or die'footer patch budget';
}
save("$tmp/chess.c26",$s);
system("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",'-Map',"$tmp/chess.map","$tmp/chess.c26",'-o',"$tmp/chess.bin")==0 or die'compile';
print"$tmp/chess.bin\n";
system($^X,"$repo/experiments/chess-extra/check.pl",$repo,$tmp)==0 or die'checks' if$ENV{CHECK};
