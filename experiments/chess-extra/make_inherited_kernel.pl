#!/usr/bin/perl
# Original eight-column allocation plus an inherited P0 label, early HMOVE.
use strict;use warnings;
my(@code,@glyph,@field,@color,@bank,@reload,@edge,@side_reload,@mid_reload,@ui_start,@ui_nop1,@ui_nop2);my($c,$jump);my$style=$ENV{STYLE}?1:0;my$rows=$style?5:6;my$ui=$style&&$ENV{UI};
sub emit{push@code,@_}sub lda{emit(0xa9,shift);$c+=2}
sub sta{emit(0x85,0x40+shift);$c+=3}
sub abssta{emit(0x8d,0x40+shift,0);$c+=4}
sub nop{emit(0xea);$c+=2}sub bit{emit(0x24,0x40);$c+=3}
sub pad{my$t=shift;while($t-$c>=4){nop()}bit()if$t-$c==3;nop()if$t-$c==2;$c==$t or die"pad $c -> $t"}
sub glyph{push@glyph,[scalar(@code)+1,@_];lda(0)}
sub color{my($square,$reg,$abs)=@_;push@color,[scalar(@code),$square];emit($abs?0x8e:0x86,0x40+$reg);emit(0)if$abs;$c+=$abs?4:3}
for my$r(0..$rows-1){
 $c=0;if($ui){emit(0xa6,0,0xa4,0);$c+=6}else{bit();bit()}
 if($style){emit(0x86,0x4d);$c+=3;if($ui){push@ui_start,scalar(@code);emit(0xa0,14);$c+=2}else{nop()}}
 glyph(0,$r);sta(0x1b);color(0,6);
 glyph(2,$r);sta(0x1c);color(2,7);
 pad(27);sta(0x10);
 glyph(4,$r);sta(0x1b);
 if($style){
   push@side_reload,scalar(@code)+1;emit($ui?0xa2:0xa0,$ui?0:0x0e);$c+=2;
  abssta(0x11);color(4,6);
  push@mid_reload,scalar(@code)+1;emit(0xa0,0x0e);$c+=2;
  glyph(6,$r);sta(0x1c);color(6,7);
  lda(6);sta(4);push@edge,scalar(@code)+1;lda(0);sta(13);abssta(0x10);
 }else{
  color(4,6);sta(0x11);glyph(6,$r);sta(0x1c);color(6,7);
  push@field,[scalar(@code)+1,3];lda(0);
  pad(60);lda(6);sta(4);sta(0x10);
 }
 glyph(8,$r);
 if($style){abssta(0x1b);push@field,[scalar(@code)+1,3];emit(0xa0,0x0e);$c+=2}
 else{sta(0x1b);pad(76)}
 $c==76 or die'even budget';
 $c=0;if($style){emit(0x86,0x4d);$c+=3}else{sta(0x2a)}
 # Prepare P1 early, leaving A free to carry column 2 past the label.
 glyph(3,$r);sta(0x1c);color(3,7);
 lda($style?0x46:0xc3);sta(6);glyph(1,$r);
 if($style){
   push@reload,scalar(@code)+1;emit(0xa0,0x0e);$c+=2;abssta(0x11);
   if($ui){push@ui_nop1,scalar(@code);emit(0xa2,0);$c+=2}else{nop()}color(1,6);sta(0x1b);
   abssta(0x10);lda(4);sta(4);if($ui){push@ui_nop2,scalar(@code);emit(0xa0,14);$c+=2}else{nop()}sta(0x11);
 }else{
  pad(20);abssta(0x11);color(1,6,1);sta(0x1b);
  lda(4);sta(0x10);sta(4);pad(42);abssta(0x11);
 }
 glyph(5,$r);sta(0x1b);color(5,6);
 glyph(7,$r);sta(0x1c);sta(0x10);color(7,7);
 push@bank,[scalar(@code)+1,0];lda(0);if($style){sta(13)}else{pad(70)}sta(0x11);
 if($r==$rows-1){$jump=@code+1;emit(0x4c,0,0x18);$c+=3}else{bit()}
 $c==76 or die'odd budget';
}
@code<=768 or die'program exceeds three-page startup copy';
my$out=shift@ARGV or die"usage: $0 OUTPUT\n";
open my$f,'>',$out or die$!;
print{$f}"// Inherited-label kernel; generated, not production.\n";
print{$f}"enum chess_program_layout { PROGRAM_BYTES := ".scalar(@code).", RETURN_JUMP := $jump };\n";
print{$f}"enum chess_patch_counts { GLYPH_PATCHES := ".scalar(@glyph).", FIELD_PATCHES := ".scalar(@field).", COLOR_PATCHES := ".scalar(@color).", BANK_PATCHES := ".scalar(@bank)." };\n";
sub array{my($type,$name,@v)=@_;my$b=$name eq'rank_program'?'bank3':$name=~/^splash_/?'bank1':$name=~/^startup_/?'bank2':'bank0';print{$f}"$b const $type $name\[".scalar(@v)."] := {".join(',',@v)."};\n"}
array('uint8_t','rank_program',@code);
array('uint16_t','reload_operand',@reload)if$style;
array('uint16_t','edge_operand',@edge)if$style;
array('uint16_t','side_reload_operand',@side_reload)if$style;
array('uint16_t','mid_reload_operand',@mid_reload)if$style;
if($ui){array('uint16_t','ui_start_opcode',@ui_start);array('uint16_t','ui_nop1_opcode',@ui_nop1);array('uint16_t','ui_nop2_opcode',@ui_nop2);}
for my$spec(['glyph',\@glyph],['field',\@field],['color',\@color],['bank',\@bank]){
 my($n,$a)=@$spec;array('uint16_t',"${n}_operand",map{$_->[0]}@$a);
 array('uint8_t',"${n}_square",map{$_->[1]}@$a)if$n eq'glyph'||$n eq'color';
 array('uint8_t',"${n}_row",map{$_->[2]}@$a)if$n eq'glyph';
 array('uint8_t',"${n}_slot",map{$_->[1]}@$a)if$n eq'field';
}
my$banks=$style?18:16;
array('uint8_t','splash_progress_1',map{$_>=8?255:(255<<(8-$_))&255}0..$banks);
array('uint8_t','splash_progress_2',map{$_<=8?0:$_>=16?255:(1<<($_-8))-1}0..$banks);
array('uint8_t','startup_square_byte',map{$_>>1}0..63);
array('uint8_t','startup_high_nibble',map{$_>>4}0..255);
array('uint8_t','startup_rank_base',map{($_>>1)*8}0..$banks-1);
array('uint8_t','startup_glyph_base',map{$_*9}0..7);
close$f or die$!;
