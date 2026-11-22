#!/usr/bin/perl
# Build an isolated H..A margin-label prototype from the committed renderer.
use strict;use warnings;use Cwd qw(abs_path);use File::Path qw(make_path);
my($repo,$tmp)=@ARGV;defined$tmp or die"usage: $0 REPO NEW_OUTPUT_DIRECTORY\n";
$repo=abs_path($repo);!-e$tmp or die'output directory exists';make_path($tmp);$tmp=abs_path($tmp);
sub load{open my$f,'<',shift or die$!;local$/;return<$f>}
sub save{my($p,$s)=@_;open my$f,'>',$p or die$!;print{$f}$s;close$f or die$!}
my$style=$ENV{STYLE}?1:0;
$ENV{INDEPENDENT}&&(!$style||!$ENV{UI}) and die'INDEPENDENT requires STYLE=1 UI=1';
my$inherited=$ENV{INHERITED}||$style?1:0;
$style&&$ENV{STRIPES} and die'STYLE requires the checkerboard; omit STRIPES';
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
 if(!$style){$s=~s/(write_operand\(\);cell\+\+;)/if ((cell \& 7) == 5) { value += 8; }$1/ or die'absolute inherited color';}
 if(!$checker){$s=~s/(bank3 void prepare_board\(void\) \{.*?)(PF0 := 0;PF1 := 0;PF2 := 0;)/${1}PF0 := 0x30;PF1 := 0x3c;PF2 := 0x3c;/s or die'static reference';}
 $s=~s/HMCLR := \$A;/HMCLR := \$A;HMP0 := 0x10;HMP1 := 0;/ or die'early motion';
}
if(!$style){$s=~s/CURSOR_SQUARE :=27/CURSOR_SQUARE :=255/ or die'cursor';}
if($style){$s=~s/if \(kind == CURSOR_SQUARE\) \{ kind := 7; \}\s*else \{ read_board\(\);kind &= 7; \}/if (slot == 8 || rank >= 16) { kind := 0; } else { if (kind == CURSOR_SQUARE) { kind := 7; } else { read_board();kind \&= 7; } }/ or die'style label slot';}
else{$s=~s/if \(kind == CURSOR_SQUARE\) \{ kind := 7; \}/if (slot == 8) { kind := 0; }/ or die'label slot';}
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
if($style){
 @letters=(
  [qw(80 80 e0 90 90 90 90 00)], # h
  [qw(00 60 90 90 70 10 60 00)], # g
  [qw(20 50 40 e0 40 40 40 00)], # f
  [qw(00 00 60 90 f0 80 70 00)], # e
  [qw(10 10 70 90 90 90 70 00)], # d
  [qw(00 00 60 80 80 90 60 00)], # c
  [qw(80 80 e0 90 90 90 e0 00)], # b
  [qw(00 00 60 10 70 90 70 00)], # a
 );
 @letters=map{[map{sprintf('%02x',hex($_)>>2)}@$_]}@letters;
}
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
 $style&&(hex($ENV{PATTERN})&0x81) and die'STYLE shift fixtures must fit the centered six-bit width';
 my@art=((0)x$piece_rows,(hex($ENV{PATTERN}))x(6*$piece_rows),(0)x$piece_rows);
 my$init='bank2 const uint8_t pieces['.(8*$piece_rows).'] := {'.join(',',@art).'};';
 $s=~s/bank2 const uint8_t pieces\[\d+\] := \{.*?\};/$init/s or die'edge-pattern fixture';
}
if($style){
 $s="// INHERITED_STYLE\n".$s;
 system($^X,"$repo/experiments/chess-extra/make_wait.pl","$repo/libraries/vcs/fonts/big_ascii.c26","$tmp/wait.c26")==0 or die'wait font';
 $s=~s/(include "color_ntsc.c26")/$1\ninclude "$tmp\/wait.c26"/ or die'wait font include';
 $s=~s/(uint8_t board\[32\];)/$1\nuint8_t flipped;\nuint8_t refreshing;\nuint8_t requested_view;/ or die'view state';
 $s=~s/inline void startup_work/bank3 void startup_work/ or die'shared view patch scheduler';
 $s=~s/startup_blank\(23\)/startup_blank(20)/ or die'shared scheduler splash budget';
 $s=~s/startup_blank\(51\)/startup_blank(50)/ or die'wait aligned splash top budget';
 $s=~s/(inline void startup_blank\(uint8_t ticks\) \{)/$1\n    asm sta WSYNC;/ or die'wait blank timer alignment';
 if(!defined$ENV{PATTERN}){$s=~s/129,66,36,24,0,24,36,66,129/66,36,36,24,0,24,36,36,66/ or die'shift-safe X';}
 my$align='bank3 void align_glyph(void) { if (slot == 8 || (slot & 3) == 1) { value <<= 1; } else { if ((slot & 3) == 0 || (slot & 3) == 3) { value >>= 1; } } }';
 $align=~s/bank3/bank0/;
 $s=~s/(bank3 void write_operand)/$align\n$1/ or die'glyph alignment helper';
 $s=~s/(\n\s*)write_operand\(\);(\n\s*\}\n\s*cell\+\+;\n\s*if \(cell == GLYPH_PATCHES\))/${1}align_glyph();write_operand();$2/ or die'RAM glyph shift';
 $s=~s/if \(!cell\) \{ value := 0;if \(rank & 2\) \{ value := 0xc0; \} \}/if (!cell) { value := 0;if (rank \& 2) { value := 2; } } else { if (cell == 1 \&\& (rank \& 2)) { value := 3; } }/ or die'plain margin masks';
 $s=~s/value := 0x4d \+ cell;write_operand\(\);/value := 0x4d + cell;if (!cell) { value := 0x5f; }write_operand();/ or die'edge ball enable';
 $s=~s/BACKGROUND_COLOR :=0x00, SQUARE_COLOR :=0x08/BACKGROUND_COLOR :=0xf8, SQUARE_COLOR :=0xd4/ or die'style palette';
 $s=~s/piece_colors\[2\] := \{CHESS_RED, CHESS_BLUE\}/piece_colors[2] := {0x00, 0x0e}/ or die'black white';
 $s=~s/asm ldx #\$46;/asm ldx #\$00;/g;$s=~s/asm ldy #\$88;/asm ldy #\$0e;/g;
 $s=~s/SQUARE_SCANLINES :=24/SQUARE_SCANLINES :=20/ or die'style height';
 $s=~s/stretch_row\[12\] := \{9,9,0,1,2,3,4,5,6,7,8,9\}/stretch_row[10] := {9,0,1,2,3,4,5,6,7,8}/ or die'style even rows';
 $s=~s/odd_stretch_row\[12\] := \{9,0,1,2,3,4,5,6,7,8,9,9\}/odd_stretch_row[10] := {0,1,2,3,4,5,6,7,8,9}/ or die'style odd rows';
 my$footer_rows='bank2 const uint8_t footer_even[10] := {9,9,0,1,2,3,4,5,6,9};bank2 const uint8_t footer_odd[10] := {9,0,1,2,3,4,5,6,9,9};';
 $s=~s/(bank2 const uint8_t stretch_row)/$footer_rows\n$1/ or die'footer row tables';
 $s=~s/if \(slot < 8 && \(slot & 1\)\) \{ source := odd_stretch_row\[source\]; \} else \{ source := stretch_row\[source\]; \}/if (rank >= 16) { if (slot \& 1) { source := footer_odd[source]; } else { source := footer_even[source]; } } else { if (slot < 8 \&\& (slot \& 1)) { source := odd_stretch_row[source]; } else { source := stretch_row[source]; } }/ or die'footer centering';
 $s=~s/source \+= 6/source += 5/ or die'style half';
 $s=~s/rank < 16/rank < 18/g;$s=~s/rank == 15/rank == 17/g;
 $s=~s/\(rank \+ 1\) & 15/(rank + 1) \& 31/ or die'style bank mask';
 # Put the two high-numbered RAM banks on a light rank, where the PF0
 # store can use X=0 instead of leaking bank bit 4 onto the right border.
 $s=~s/bank3 void select_rank\(void\) \{ asm lda.z rank; asm sta \$3e; \}/bank3 void select_rank(void) { asm lda.z rank;asm cmp #2;asm bcc.same \@high_rank;asm sec;asm sbc #2;asm jmp \@rank_ready;asm \@high_rank:;asm clc;asm adc #16;asm \@rank_ready:;asm sta \$3e; }/ or die'physical rank banks';
 $s=~s/next_rank := \(rank \+ 1\) & 31;/next_rank := rank + 1;if (next_rank < 2) { next_rank += 16; } else { next_rank -= 2; }if (rank == 17) { next_rank := 0; }/ or die'physical next bank';
 $s=~s/(kind := startup_rank_base\[rank\] \+ slot;)/$1if (flipped \&\& slot < 8 \&\& rank < 16) { kind := 63 - kind; }/ or die'view square mapping';
 $s=~s/(if \(startup_phase == 0\)|if \(!startup_phase\))/if (!startup_phase \&\& refreshing) { read_next_rank();cell := 0;startup_phase := 1; }$1/ or die'view refresh skips template copy';
 $s=~s/next_rank := rank \+ 1;if \(next_rank < 2\) \{ next_rank \+= 16; \} else \{ next_rank -= 2; \}if \(rank == 17\) \{ next_rank := 0; \}/read_next_rank();/ or die'view next bank helper';
 # Glyph source reads for the footer bypass board RAM entirely.
 my@digits=(qw(2 6 2 2 2 2 7),qw(6 1 1 2 4 4 7),qw(6 1 1 2 1 1 6),qw(1 3 5 5 7 1 1),
  qw(7 4 4 6 1 1 6),qw(3 4 4 6 5 5 2),qw(7 1 1 2 2 4 4),qw(2 5 5 2 5 5 2));
 my@numbers;for my$i(0..7){push@numbers,(map{hex($_)<<3}@digits[$i*7..$i*7+6]),0;}
 my$n='bank2 const uint8_t extra_numbers[64] := {'.join(',',@numbers).'};';
 $s=~s/(bank2 const uint8_t pieces)/$n\n$1/ or die'style numbers';
 $s=~s/(bank2 const uint8_t pieces)/bank2 const uint8_t reversed_label_base[8] := {56,48,40,32,24,16,8,0};\n$1/ or die'reverse label bases';
 # Keep the existing coordinate patch slots, but give them standard chess
 # coordinates: ranks 8..1 down the left and files A..H along the footer.
 my@ranks=map{my$i=$_;@numbers[$i*8..$i*8+7]}reverse 0..7;
 my@files=map{map{hex$_}@$_}reverse@letters;
 $s=~s/(extra_letters\[64\] := \{).*?(\};)/$1.join(',',@ranks).$2/se or die'rank coordinates';
 $s=~s/(extra_numbers\[64\] := \{).*?(\};)/$1.join(',',@files).$2/se or die'file coordinates';
 $s=~s/if \(slot == 8\) \{ value := 0;if \(source < 8\) \{ value := extra_letters\[startup_rank_base\[rank\] \+ source\]; \} \} else \{ value := pieces\[startup_glyph_base\[kind\] \+ source\]; \}/if (rank >= 16) { value := 0;if (slot < 8 \&\& source < 8) { if (flipped) { value := extra_numbers[reversed_label_base[slot] + source]; } else { value := extra_numbers[slot * 8 + source]; } } } else { if (slot == 8) { value := 0;if (source < 8) { if (flipped) { value := extra_letters[reversed_label_base[rank >> 1] + source]; } else { value := extra_letters[startup_rank_base[rank] + source]; } } } else { value := pieces[startup_glyph_base[kind] + source]; } }/ or die'style footer glyphs';
 $s=~s/(value := 0x4d \+ cell;)/if (rank >= 16) { value := 0;operand -= 2;write_operand();operand += 2; }$1/ or die'style footer fields';
 $s=~s/if \(kind == CURSOR_SQUARE\) \{\n\s*\/\/ At square 27.*?value := 0x85;/if (rank >= 16 || kind == CURSOR_SQUARE) { value := 0x84;/s or die'style cursor color';
 $s=~s/if \(startup_phase == 3\) \{.*?(?=\s*if \(startup_phase == 4\))/if (startup_phase == 3) {
          select_rom();read_field_patch();value := 0x0e;
          if (rank >= 16 || (!flipped \&\& rank >= 6 \&\& rank < 8)) { value := 0x46; }
          write_operand();
          if (rank >= 16) { select_rom();read_mid_reload_patch();value := 0x46;write_operand(); }
          cell++;
          if (cell == FIELD_PATCHES) { startup_phase := 4;cell := 0; }
          return;
    }
/s or die'view cursor palette';
 # The odd line's palette reload lives immediately before the first RESP1.
 # Footer rows keep Y cyan rather than restoring white.
 $s=~s/(bank0 void read_bank_patch)/bank0 void read_reload_patch(void) { operand := reload_operand[cell]; }\n$1/ or die'style reload helper';
 $s=~s/(bank0 void read_bank_patch)/bank0 void read_edge_patch(void) { operand := edge_operand[cell]; }\n$1/ or die'style edge helper';
 $s=~s/(bank0 void read_bank_patch)/bank0 void read_side_reload_patch(void) { operand := side_reload_operand[cell]; }\n$1/ or die'view side palette helper';
 $s=~s/(bank0 void read_bank_patch)/bank0 void read_mid_reload_patch(void) { operand := mid_reload_operand[cell]; }\n$1/ or die'view mid palette helper';
 $s=~s/(read_bank_patch\(\);value := next_rank;)/read_reload_patch();value := 0x0e;if (rank >= 16) { value := 0x46; }write_operand();select_rom();$1/ or die'style bank anchor';
 $s=~s/(select_rom\(\);read_field_patch\(\);value := 0x0e;)/select_rom();read_side_reload_patch();value := 0x0e;if (rank >= 16 || (flipped \&\& rank >= 8 \&\& rank < 10)) { value := 0x46; }write_operand();$1/ or die'view side palette patch';
 $s=~s/(read_bank_patch\(\);value := next_rank;)/read_edge_patch();value := 0;if (rank < 16 \&\& (rank \& 2)) { value := 0xc0; }write_operand();select_rom();$1/ or die'edge patch';
 $s=~s/(read_bank_patch\(\);value := next_rank;)/$1if (!rank) { value \&= 15; }/ or die'first rank bank nibble';
 $s=~s/if \(rank & 2\) \{ value \|= 0xc0; \}/if (rank < 16 \&\& (rank \& 2)) { value |= 0xc0; }/ or die'footer edge clear';
 $s=~s/(initialize_raster_step\(\);)/if (rank >= 16 \&\& INTIM < 35) { return; }$1/ or die'style footer budget';
 $s=~s/(initialize_raster_step\(\);)/if (startup_phase == 4 \&\& INTIM < 40) { return; }$1/ or die'style bank patch budget';
 $s=~s/(initialize_raster_step\(\);)/if (startup_phase == 3 \&\& rank >= 16 \&\& INTIM < 40) { return; }$1/ or die'view footer palette budget';
 $s=~s/INTIM > 24/INTIM > 34/ or die'style patch reserve';
 $s=~s/INTIM > 34/(INTIM > 34 || (refreshing \&\& INTIM > 18))/ or die'wait patch throughput';
 $s=~s/(initialize_raster_step\(\);)/if (refreshing) { if (!startup_phase \&\& INTIM < 38) { return; }if (startup_phase == 1 \&\& INTIM < 32) { return; }if (startup_phase == 3 \&\& INTIM < 38) { return; } }$1/ or die'wait phase budgets';
 $s=~s/INTIM < 128/(refreshing || INTIM < 128)/ or die'view visible patch budget';
 $s=~s/CTRLPF := 1;/CTRLPF := 0x31;/ or die'wide edge ball';
 $s=~s/(HMCLR := \$A;HMP0 := 0x10;HMP1 := 0;)/$1\n    asm sta WSYNC;asm ldx #12;asm \@edge_delay:;asm dex;asm bne.same \@edge_delay;asm bit.z \$40;asm sta.z RESBL;HMBL := 0x10;asm sta WSYNC;asm sta HMOVE;asm sta WSYNC;HMCLR := \$A;HMP0 := 0x10;/ or die'edge ball position';
 $s=~s/(asm sta HMCLR;\n)/$1   asm .repeat 12;asm sta WSYNC;asm .endrepeat;\n/ or die'style blank tail';
 $s=~s/asm sta \$3e;\n\s*asm jmp \$1004;/asm sta \$3e;asm stx.z PF0;\n    asm jmp \$1006;/ or die'plain margin bank bridge';
 # Reverse the checker phase without altering graphics/color rank indices.
 $s=~s/\(rank & 2\)/(!(rank \& 2))/g;
 # Bank 17's selector bit 4 must not leak into PF0 on the first dark rank.
 # Its dedicated bridge restores that bit after the visible PF0 store.
 $s=~s/(asm chess_bank_bridge:;)/asm chess_high_bank_bridge:;asm .export chess_high_bank_bridge;asm ora #\$10;asm sta \$3e;asm stx.z PF0;asm jmp \$1007;\n    $1/ or die'high bank bridge';
 $s=~s/else \{ asm lda #<chess_bank_bridge; \}/else { if (!rank) { asm lda #<chess_high_bank_bridge; } else { asm lda #<chess_bank_bridge; } }/ or die'high bridge low byte';
 $s=~s/else \{ asm lda #>chess_bank_bridge; \}/else { if (!rank) { asm lda #>chess_high_bank_bridge; } else { asm lda #>chess_bank_bridge; } }/ or die'high bridge high byte';
 my$view_helpers=<<'VIEW';
bank0 void read_view(void) {
    requested_view := 0;if (!(SWCHB & 8)) { requested_view := 1; }
}
bank0 void read_next_rank(void) {
    next_rank := rank + 1;
    if (next_rank < 2) { next_rank += 16; } else { next_rank -= 2; }
    if (rank == 17) { next_rank := 0; }
}
bank0 void poll_view(void) {
    if (rank == 18) {
       refreshing := 0;read_view();
       if (requested_view != flipped) {
          flipped := requested_view;refreshing := 1;rank := 0;startup_phase := 0;
       }
    }
}
bank1 void prepare_refresh(void) {
    // The RAM patcher never touches TIA positioning. Keep this setup for
    // the entire refresh instead of spending its VBLANK time every frame.
    if (refreshing == 2) { return; }
    COLUBK := 0;PF0 := 0;PF1 := 0;PF2 := 0;
    GRP0 := 0;GRP1 := 0;GRP0 := 0;ENABL := 0;
    COLUP0 := 0x0e;COLUP1 := 0x0e;COLUPF := CHESS_BLUE;CTRLPF := 1;
    VDELP0 := 0;VDELP1 := 0;NUSIZ0 := 6;NUSIZ1 := 6;
    REFP0 := 0;REFP1 := 0;HMCLR := $A;
    asm sta WSYNC;
    asm ldx #5;
    asm @wait_position:;asm dex;asm bne.same @wait_position;
    asm nop;asm nop;asm sta.z RESP0;asm nop;asm sta.z RESP1;
    HMP0 := 0;HMP1 := 0xf0;
    asm sta WSYNC;asm sta HMOVE;
    refreshing := 2;
}
bank1 void draw_refresh(void) {
    asm sta WSYNC;
    startup_blank(70);
    asm ldy #0;
    asm @wait_text:;
    asm sta WSYNC;
    asm lda wait_bitmap_0,y;asm sta.z GRP0;
    asm lda wait_bitmap_1,y;asm sta.z GRP1;
    asm .repeat 8;asm nop;asm .endrepeat;asm bit.z $40;
    asm lda wait_bitmap_2,y;asm sta.z GRP0;
    asm lda wait_bitmap_3,y;asm sta.z GRP1;
    asm lda wait_bitmap_4,y;asm sta.z GRP0;
    asm lda wait_bitmap_5,y;asm sta.z GRP1;
    asm iny;asm cpy #32;asm bne.same @wait_text;
    asm sta WSYNC;asm lda #0;asm sta.z GRP0;asm sta.z GRP1;
    startup_blank(6);
    asm ldy.z rank;asm lda wait_progress_level,y;asm tay;
    asm ldx #8;
    asm @wait_progress:;
    asm sta WSYNC;
    asm lda splash_progress_1,y;asm sta.z PF1;
    asm lda splash_progress_2,y;asm sta.z PF2;
    asm dex;asm bne.same @wait_progress;
    startup_clear();
    startup_blank(101);
    asm sta WSYNC;
}
VIEW
 $s=~s/(bank3 void main)/$view_helpers\n$1/ or die'view controller helpers';
 $s=~s/(initialize_board\(\);)/$1read_view();flipped := requested_view;refreshing := 0;/ or die'initial console view';
 $s=~s/while \(1\) \{.*?\n\}/while (1) {
       vcs_ntsc_vsync();vcs_ntsc_begin_vblank();TIM64T := 40;poll_view();
       if (rank < 18) {
          prepare_refresh();startup_work();vcs_ntsc_end_vblank();draw_refresh();
          vcs_ntsc_begin_overscan();
       } else {
          prepare_board();vcs_ntsc_end_vblank();draw_board();rank := 18;
          vcs_ntsc_begin_overscan();
       }
       if (refreshing) { startup_work(); }vcs_ntsc_end_overscan();
    }
}/s or die'view refresh frames';
 if($ENV{TEST_FLIP}){
  $s="// TEST_VIEW_TRANSITIONS\n".$s;
  $s=~s/(uint8_t requested_view;)/$1\nuint8_t test_view_frames;/ or die'test view counter';
  $s=~s/(prepare_board\(\);vcs_ntsc_end_vblank\(\);)/if (test_view_frames < 4) { test_view_frames++; }$1/ or die'test view frames';
  $s=~s/(refreshing := 0;read_view\(\);)/$1if (test_view_frames >= 2 \&\& test_view_frames < 4) { requested_view ^= 1; }/ or die'test view switch sequence';
 }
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
if ($ENV{UI}) {
 $style or die'UI requires STYLE=1';
 require "$repo/experiments/chess-extra/make_ui.pl";
  $s=chess_ui_source($s,$repo,$tmp);
  if($ENV{INDEPENDENT}) {
   require "$repo/experiments/chess-extra/make_independent_ui.pl";
   $s=chess_independent_ui($s,$repo,$tmp);
  }
}
my$unlinked=$s;
if($ENV{INDEPENDENT}) { $s=~s/([<>])ir_next/$1 eq '<'?0:24/ge; }
save("$tmp/chess.c26",$s);
system("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",'-Map',"$tmp/chess.map","$tmp/chess.c26",'-o',"$tmp/chess.bin")==0 or die'compile';
if($ENV{INDEPENDENT}) {
 my$map=load("$tmp/chess.map");$map=~/^\s+\$([0-9a-fA-F]{4})\s+ir_next\s+\//m or die'independent return address';my$return=hex$1;
 $s=$unlinked;$s=~s/([<>])ir_next/$1 eq '<'?($return&255):($return>>8)/ge;
 save("$tmp/chess.c26",$s);
 system("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",'-Map',"$tmp/chess.map","$tmp/chess.c26",'-o',"$tmp/chess.bin")==0 or die'independent final compile';
 $map=load("$tmp/chess.map");$map=~/^\s+\$([0-9a-fA-F]{4})\s+ir_next\s+\//m&&hex($1)==$return or die'independent return address moved';
}
print"$tmp/chess.bin\n";
system($^X,"$repo/experiments/chess-extra/".($ENV{INDEPENDENT}?'check_independent_ui.pl':'check.pl'),$repo,$tmp)==0 or die'checks' if$ENV{CHECK};
