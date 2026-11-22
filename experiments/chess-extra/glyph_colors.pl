#!/usr/bin/perl
# CC0-1.0. Isolated 81-glyph/color diagnostic, not an interactive chess ROM.
use strict;use warnings;use Cwd qw(abs_path);use File::Path qw(make_path);use JSON::PP;
my($repo,$out)=@ARGV;defined$out or die"usage: $0 REPO NEW_OUTPUT_DIRECTORY\n";
$repo=abs_path($repo);!-e$out or die"output directory exists\n";make_path($out);$out=abs_path($out);
sub load{open my$f,'<',$_[0]or die$!;local$/;return<$f>}
sub save{open my$f,'>',$_[0]or die$!;print{$f}$_[1];close$f or die$!}
my$font=load("$repo/libraries/vcs/fonts/half_ascii.c26");
my@font;while($font=~/VCS_FONT_GLYPH\(\s*((?:0b[.X]+,?\s*){6})\)/g){
 push@font,[0,(map{my$b=$_;$b=~tr/.X/01/;oct("0b$b")}($1=~/0b([.X]+)/g)),0];
}
@font==95 or die'ASCII font';
my@widefont;my$wide=load("$repo/libraries/vcs/fonts/retroputer_ascii.c26");
while($wide=~/VCS_FONT_GLYPH\(\s*((?:0b[.X]+,?\s*){8})\)/g){
 push@widefont,[(map{my$b=$_;$b=~tr/.X/01/;oct("0b$b")}($1=~/0b([.X]+)/g))];
}
@widefont==95 or die'board ASCII font';
my%pieces;my$name;for(split/\n/,load("$repo/experiments/chess-extra/pieces.txt")){
 next if!length; if(/^[a-z]+$/){$name=$_;next}my$b=$_;$b=~tr/.X/01/;push@{$pieces{$name}},oct("0b$b")<<1;
}
my@board=('A'..'Z','a'..'z',qw(pawn rook knight bishop queen king),'#','$','%','&','@','?');
@board==64 or die'board count';
my@footer=('0','9','!','*','+','=','[',']','{');
my@hues=(0,2..15);
my@palette=grep{$_!=0xf8&&$_!=0xd4}map{my$h=$_%15;($hues[$h]<<4)|(2*(1+(int($_/15)+2*$h)%7))}0..104;
my@spots;my%seen;
for my$r(0..8){for my$c(0..8){
 my$ch=$r==8?$footer[$c]:$c==8?''.(8-$r):$board[$r*8+$c];
 my@bits;
 if(exists$pieces{$ch}){@bits=@{$pieces{$ch}};splice@bits,1,1 if@bits==9;}
 else{@bits=@{($c<8?\@widefont:\@font)->[ord($ch)-32]};}
 @bits==8 or die"glyph height $ch: ".scalar(@bits);my$key=join(',',@bits);!$seen{$key}++ or die"duplicate bitmap $ch";
 my$i=@spots;push@spots,{row=>$r,column=>$c,glyph=>$ch,color=>$palette[$i],bitmap=>\@bits};
}}
# K sits on a dark-green square: use an unused bright neutral instead of C4,
# whose luminance matches PF D4 closely despite its different hue.
for my$p(@spots){$p->{color}=0x0e if$p->{glyph} eq'K';}
my@rgb_codes=map{$_->{color}}@spots;my%codes;!grep{$codes{$_}++}@rgb_codes or die'duplicate TIA colors';
# A full rank fits in one 1K RAM bank: eight active two-line louvres.
# Two blank lines above and two below preserve the 20-line checker cells.
# The margin font is four bits wide, letting its bitmap also clear PF0's
# ignored low nibble at odd-line entry without consuming another load slot.
sub row_code{
 my($r,$y,$blank,$last)=@_;my(@b,$cycles);$cycles=0;
 my$e=sub{push@b,@_};my$ld=sub{my($reg,$v)=@_;$e->($reg,$v);$cycles+=2};
 my$st=sub{my($reg,$a,$abs)=@_;$e->($reg+($abs?8:0),0x40+$a);$e->(0)if$abs;$cycles+=$abs?4:3};
 my$art=sub{my$c=shift;return 0 if$blank;my$v=$spots[$r*9+$c]{bitmap}[$y];return$v if$c==8;return($v<<1)&255 if$c%4==1;return$v>>1 if$c%4==0||$c%4==3;return$v};
 my$col=sub{$blank?0:$spots[$r*9+$_[0]]{color}};
 # Even line: columns a,c,e,g; no opcode changes alter instruction timing.
 $ld->(0xa9,0);$ld->(0xa0,$col->(2));$e->(0xea);$cycles+=2;
 $st->(0x85,13,0);$ld->($blank?0xa0:0xa2,$col->(0));
 $ld->(0xa9,$art->(0));$st->(0x85,27,0);$st->(0x86,6,0);
 $ld->(0xa9,$art->(2));$st->(0x85,28,0);$st->(0x84,7,0);
 $cycles==27 or die'even RESP0 phase';$st->(0x85,16,0);
 $ld->($blank?0xa9:0xa2,$art->(4));$st->($blank?0x85:0x86,27,0);
 $ld->(0xa9,$col->(4));$st->(0x85,17,1);$st->(0x85,6,0);
 $ld->($blank?0xa0:0xa2,$col->(6));$ld->(0xa0,$art->(6));$st->(0x84,28,0);$st->(0x86,7,0);
 $ld->(0xa9,6);$st->(0x85,4,0);
 if($blank){$e->(0x8a);$cycles+=2}else{$ld->(0xa9,$r<8&&$r%2==0?0xc0:0)}
 $st->(0x85,13,0);$st->(0x85,16,$blank?1:0);
 $ld->(0xa9,$art->(8));$st->(0x85,27,1);
 if($blank){$ld->(0xa0,0)}else{$e->(0xa4,"<diag_color3_$r");$cycles+=3;}
 $cycles==76 or die"even line $cycles";
 # Odd line: margin, b,d,f,h. A still contains the low-nibble margin bitmap.
 $cycles=0;$st->(0x85,13,0);
 $ld->(0xa9,$art->(3));$st->(0x85,28,0);$st->(0x84,7,0);
 $ld->(0xa9,$col->(8));$st->(0x85,6,0);$ld->(0xa9,$art->(1));
 $ld->(0xa0,$col->(1));$st->(0x85,17,1);
 $ld->($blank?0xa0:0xa2,$col->(5));$st->(0x84,6,0);$st->(0x85,27,0);
 $st->(0x85,16,1);$ld->(0xa9,4);$st->(0x85,4,0);$ld->(0xa0,$col->(7));$st->(0x85,17,0);
 $ld->(0xa9,$art->(5));$st->(0x85,27,0);$st->(0x86,6,0);
 $ld->(0xa9,$art->(7));$st->(0x85,28,0);$st->(0x85,16,0);$st->(0x84,7,0);
 if($blank){$e->(0x8a);$cycles+=2}else{$ld->(0xa9,$r<8&&$r%2==0?0xc0:0)}
 $st->(0x85,13,0);$st->(0x85,17,0);
 if($last){$e->(0x4c,$last=~/^\d+$/?$last:"<$last",$last=~/^\d+$/?0x10:">$last");$cycles+=3}
 else{$e->(0x24,0x40);$cycles+=3}
 $cycles==76 or die"odd line $cycles";return@b;
}
my@kernels;
for my$r(0..8){my@b;my$tail=$r==8?'diag_tail_done':$r==7?'diag_tail_footer':$r%2==0?'diag_tail_edge':'diag_tail_plain';
 for my$y(0..7){push@b,row_code($r,$y,0,$y==7?$tail:0)}@b==937 or die'1K kernel size';push@kernels,\@b;}
my@return_labels=qw(diag_next diag_footer diag_done diag_tail_edge diag_tail_plain diag_tail_footer diag_tail_done);
sub bytes{my@b=@_;my$s='';while(@b){$s.='asm .byte '.join(',',splice(@b,0,16)).";\n"}return$s}
my$s=<<'HEAD';
// CC0-1.0. Static 81-glyph/color stress test. No gameplay code is changed.
instantiate "3E/mapper.c26" as mapper (VCS_3E_BANKS:=6)
include "frame_ntsc.c26"
uint8_t load_rank;
uint16_t load_offset;
uint8_t cache[16];
uint16_t operand;
uint8_t *write_port;
uint8_t count;
uint8_t diag_rank;
uint8_t diag_phase;
HEAD
for my$r(0..8){$s.="uint8_t diag_color3_$r;\n";}
for my$r(0..8){my$bank=int($r/2);$s.="bank$bank void diag_storage_$r(void) {\nasm diag_blob_$r:;asm .export diag_blob_$r;\n".bytes(@{$kernels[$r]})."}\n";}
my$source_table='asm .byte '.join(',',(0)x18).';';
$s.="bank5 void diag_tables(void) {\nasm diag_sources:;asm .export diag_sources;\n$source_table\n}\n";
$s.=<<'COPY';
bank5 void copy_chunk(void) {
    count := 16;if (load_offset == 928) { count := 9; }
    asm lda.z load_rank;asm asl a;asm tax;
    asm lda diag_sources,x;asm clc;asm adc.z load_offset;asm sta.z operand;
    asm lda diag_sources + 1,x;asm adc.z load_offset + 1;asm sta.z operand + 1;
    asm lda.z load_rank;asm lsr a;asm sta $3f;
    asm ldy #0;asm @read:;asm lda (operand),y;asm sta cache,y;asm iny;asm cpy.z count;asm bne.same @read;
    write_port := (uint8_t *)0x1400;write_port += load_offset;
    asm lda.z load_rank;asm sta $3e;
    asm ldy #0;asm @write:;asm lda cache,y;asm sta (write_port),y;asm iny;asm cpy.z count;asm bne.same @write;
    load_offset += count;if (load_offset == 937) { load_offset := 0;load_rank++; }
}
bank5 void prepare_board(void) {
    COLUBK := 0xf8;COLUPF := 0xd4;CTRLPF := 0x31;
    PF0 := 0;PF1 := 0;PF2 := 0;
    NUSIZ0 := 4;NUSIZ1 := 4;REFP0 := 0;REFP1 := 0;
    VDELP0 := 0;VDELP1 := 0;VDELBL := 0;
    ENAM0 := 0;ENAM1 := 0;ENABL := 0;GRP0 := 0;GRP1 := 0;
    HMCLR := $A;HMP0 := 0x10;HMP1 := 0;
    asm sta WSYNC;asm ldx #12;asm @edge_delay:;asm dex;asm bne.same @edge_delay;asm bit.z $40;
    asm sta.z RESBL;HMBL := 0x10;asm sta WSYNC;asm sta HMOVE;asm sta WSYNC;
    HMCLR := $A;HMP0 := 0x10;
    asm sta WSYNC;asm ldx #11;asm @position_delay:;asm dex;asm bne.same @position_delay;
    asm bit.z $40;asm sta.z RESP0;asm bit.z $40;asm nop;asm bit.z $40;asm sta.z RESP1;
    diag_rank := 255;diag_phase := 0x3c;
}
bank5 void draw_board(void) {
    asm .callstackextra 2;
    asm ldx #0;asm ldy #14;asm lda #0;asm sta WSYNC;
    asm ldx #13;asm @entry_delay:;asm dex;asm bne.same @entry_delay;
    asm bit.z $40;asm ldx #0;asm nop;asm jmp diag_next;
    asm diag_footer:;asm .export diag_footer;
    asm lda #0;asm sta.z PF0;asm sta.z PF1;asm sta.z PF2;asm sta.z ENABL;
    asm sta.z GRP0;asm sta.z GRP1;asm sta.z GRP0;
    asm inc.z diag_rank;asm lda.z diag_rank;asm sta $3e;asm ldx #0;
    asm lda #0;asm jmp diag_setup_wait;
    // First setup line: exact checker masks, zero graphics, select next rank.
    asm diag_next:;asm .export diag_next;
    asm lda #0;asm sta.z PF0;
    asm lda.z diag_phase;asm eor #255;asm sta.z diag_phase;asm sta.z PF2;
    asm and #63;asm sta.z PF1;asm and #2;asm sta.z ENABL;
    asm lda #0;asm sta.z GRP0;asm sta.z GRP1;asm sta.z GRP0;
    asm inc.z diag_rank;asm lda.z diag_rank;asm sta $3e;
    asm lda.z diag_phase;asm and #192;asm tax;asm sta.z PF0;asm lda #0;
    asm diag_setup_wait:;asm sta WSYNC;
COPY
# One blank odd setup line follows the helper, then eight active louvres.
# The helper falls through after WSYNC, directly into odd-entry PF0 clearing.
my@blank=row_code(0,0,1,0);my$even_bytes;
# Find odd-entry STA PF0 immediately following the field LDY #0.
my@cut=grep{$blank[$_]==0x85&&$blank[$_+1]==0x4d&&$_>40&&$blank[$_-2]==0xa0}0..$#blank-1;
@cut==1 or die'blank odd boundary';$even_bytes=$cut[0];
my@head=@blank[$even_bytes..$#blank];
splice@head,-2,2,0x4c,0,0x10; # Same three cycles as BIT; enter active RAM now.
$s.="asm diag_blank_odd:;\n".bytes(@head);
# Finish each rank with a blank louvre. Reload the right-edge mask into X
# in the former two-cycle NOP slot; the active kernel leaves X as a color.
for my$tail(['diag_tail_edge',0xc0,'diag_next'],['diag_tail_plain',0,'diag_next'],
            ['diag_tail_footer',0,'diag_footer'],['diag_tail_done',0,'diag_done']){
 my($label,$edge,$target)=@$tail;my@b=row_code(0,0,1,$target);
 $b[4]==0xea or die'blank prefix NOP';splice@b,4,1,0xa2,$edge;
 $s.="asm $label:;asm .export $label;\n".bytes(@b);
}
$s.=<<'TAIL';
    asm diag_done:;asm .export diag_done;
    asm lda #0;asm sta.z GRP0;asm sta.z GRP1;asm sta.z GRP0;
    asm sta.z PF0;asm sta.z PF1;asm sta.z PF2;asm sta HMCLR;
    asm .repeat 2;asm sta WSYNC;asm .endrepeat;
}
inline void finish_frame(void) { vcs_ntsc_finish_deadline();WSYNC := 0;WSYNC := 0; }
bank5 void main(void) {
    VBLANK := 2;load_rank := 0;load_offset := 0;
    while (load_rank < 9) {
        vcs_ntsc_vsync();vcs_ntsc_begin_vblank();copy_chunk();vcs_ntsc_end_vblank();
        vcs_ntsc_wait_visible_tail_scanlines(192);
        vcs_ntsc_begin_overscan();finish_frame();
    }
TAIL
for my$r(0..8){$s.="diag_color3_$r := ".$spots[$r*9+3]{color}.";\n";}
$s.=<<'TAIL';
    while (1) {
        vcs_ntsc_vsync();vcs_ntsc_begin_vblank();TIM64T := 52;
        prepare_board();vcs_ntsc_end_vblank();draw_board();
        vcs_ntsc_begin_overscan();finish_frame();
    }
}
TAIL
my$return_pattern=join('|',@return_labels);
my$unlinked=$s;$s=~s/([<>])(?:$return_pattern)\b/$1 eq '<'?0:24/ge;
my@manifest_spots=map{my%p=%$_;$p{bitmap}=[map{my$b=sprintf('%08b',$_);$b=~tr/01/.X/;'0b'.$b}@{$_->{bitmap}}];\%p}@spots;
save("$out/chess.c26",$s);save("$out/glyphs.json",JSON::PP->new->canonical->pretty->encode({spots=>\@manifest_spots,background=>0xf8,playfield=>0xd4}));
save("$out/legend.txt",join('',map{my$r=$_;join(' ',map{my$p=$spots[$r*9+$_];sprintf('%-6s:%02X',$p->{glyph},$p->{color})}(8,0..7))."\n"}0..8));
save("$out/palette.txt",join(' ',map{sprintf('%02X',$_->{color})}@spots)."\n");
system("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",'-Map',"$out/chess.map","$out/chess.c26",'-o',"$out/chess.bin")==0 or die"compile\n";
my%address;my$map=load("$out/chess.map");
while($map=~/^\s+\$([0-9A-Fa-f]{4})\s+(diag_blob_\d+)\s+\//gm){$address{$2}=hex$1;}
my@ptr;for my$r(0..8){my$a=$address{"diag_blob_$r"}//die"missing data address $r";push@ptr,$a&255,$a>>8;}
$s=$unlinked;my$table='asm .byte '.join(',',@ptr).';';$s=~s/\Q$source_table\E/$table/ or die'linked source table';
for my$n(@return_labels){$map=~/^\s+\$([0-9A-Fa-f]{4})\s+$n\s+\//m or die"missing return $n";my$target=hex$1;$s=~s/([<>])\Q$n\E\b/$1 eq '<'?($target&255):($target>>8)/ge or die'return fixup';}
save("$out/chess.c26",$s);
system("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",'-Map',"$out/chess.map","$out/chess.c26",'-o',"$out/chess.bin")==0 or die"final compile\n";
my$final_map=load("$out/chess.map");for my$r(0..8){$final_map=~/^\s+\$([0-9A-Fa-f]{4})\s+diag_blob_$r\s+\//m&&hex($1)==$address{"diag_blob_$r"} or die'ROM placement changed after pointer fixup';}
for my$n(@return_labels){
 $map=~/^\s+\$([0-9A-Fa-f]{4})\s+$n\s+\//m or die"missing first-pass $n";my$a=hex$1;
 $final_map=~/^\s+\$([0-9A-Fa-f]{4})\s+$n\s+\//m&&hex($1)==$a or die'fixed return moved after pointer fixup';
}
print"$out/chess.bin\n";
if($ENV{CHECK}){
 system($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
  '-I',"$repo/simulator/mos6502","$repo/experiments/chess-extra/glyph_colors_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$out/cpu")==0 or die'CPU checker compile';
 system("$out/cpu","$out/chess.bin","$out/chess.map","$out/palette.txt")==0 or die'CPU check';
 system($^X,"$repo/experiments/chess-extra/check_glyph_colors.pl",$repo,$out)==0 or die'native check';
}
