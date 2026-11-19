#!/usr/bin/perl
# Experimental five/four-copy louvres. Production generator stays unchanged.
use strict;use warnings;
my(@code,@glyph,@field,@color,@bank);my($jump,$c);
sub emit{push@code,@_}sub lda{emit(0xa9,shift);$c+=2}
sub sta{emit(0x85,0x40+shift);$c+=3}sub abssta{emit(0x8d,0x40+shift,0);$c+=4}
sub nop{emit(0xea);$c+=2}sub bit{emit(0x24,0x40);$c+=3}
sub pad{my$t=shift;while($t-$c>=4){nop()}bit()if$t-$c==3;nop()if$t-$c==2;$c==$t or die"pad $c -> $t"}
sub glyph{push@glyph,[scalar(@code)+1,@_];lda(0)}
sub field{push@field,[scalar(@code)+1,shift];lda(0)}
sub color{my($square,$reg,$absolute)=@_;push@color,[scalar(@code),$square];emit($absolute?0x8e:0x86,0x40+$reg);emit(0)if$absolute;$c+=$absolute?4:3}
my$rows=$ENV{SHORT}?5:6;
for my$r(0..$rows-1){
 # A bank handoff reaches the first body's cycle 7; later rows use their
 # six entry cycles to reload green. Five-pixel labels finish before c28.
 $c=$r==0?1:0;if(!$r){bit();bit()}else{lda(0xc3);abssta(6)}
 lda(0);sta(0x0d);field(0);sta(0x0e);
 glyph(8,$r);sta(0x1b);glyph(1,$r);nop()if$r;color(1,6,!$r);sta(0x1b);
 field(2);sta(0x0e);glyph(3,$r);sta(0x1b);color(3,6);sta(0x10);
 glyph(5,$r);nop();sta(0x1b);color(5,6);glyph(7,$r);sta(0x1b);color(7,6);
 field(3);sta(0x0d);sta(0x11);bit();$c==76 or die"five-copy line $c";
 $c=0;lda(0);sta(0x0d);sta(0x1b);field(0);sta(0x0e);
 glyph(0,$r);sta(0x1c);color(0,7);abssta(0x10);
 field(2);sta(0x0e);glyph(2,$r);color(2,7);sta(0x1c);sta(0x11);
 glyph(4,$r);sta(0x1c);color(4,7);
 if($r==$rows-1){
  field(3);sta(0x0d);glyph(6,$r);sta(0x1c);color(6,7);
  lda(0xc3);sta(6);lda(0);sta(0x1c);
 }else{
  glyph(6,$r);bit();sta(0x1c);color(6,7);field(3);sta(0x0d);lda(0);abssta(0x1c);
 }
 push@bank,[scalar(@code)+1,0]if$r==$rows-1;field(3);
 if($r==$rows-1){$jump=@code+1;emit(0x4c,0,0x18);$c+=3}else{bit()}
 $c==($r==$rows-1?77:76) or die"four-copy line $c";
}
@code<=1024 or die'oversize';open my$f,'>',shift@ARGV or die$!;
print{$f}"enum chess_program_layout { PROGRAM_BYTES := ".scalar(@code).", RETURN_JUMP := $jump };\n";
print{$f}"enum chess_patch_counts { GLYPH_PATCHES := ".scalar(@glyph).", FIELD_PATCHES := ".scalar(@field).", COLOR_PATCHES := ".scalar(@color).", BANK_PATCHES := ".scalar(@bank)." };\n";
sub array{my($type,$name,@v)=@_;my$bank=$name eq'rank_program'?'bank3':$name=~/^splash_/?'bank1':$name=~/^startup_/?'bank2':'bank0';print{$f}"$bank const $type $name\[".scalar(@v)."] := {\n";while(@v){print{$f}' '.join(',',map{sprintf('0x%02x',$_)}splice(@v,0,16)).",\n"}print{$f}"};\n"}
array('uint8_t','rank_program',@code);
for my$spec(['glyph',\@glyph],['field',\@field],['color',\@color],['bank',\@bank]){my($n,$a)=@$spec;array('uint16_t',"${n}_operand",map{$_->[0]}@$a);array('uint8_t',"${n}_square",map{$_->[1]}@$a)if$n eq'color'||$n eq'glyph';array('uint8_t',"${n}_row",map{$_->[2]}@$a)if$n eq'glyph';array('uint8_t',"${n}_slot",map{$_->[1]}@$a)if$n eq'field';}
my@progress=map{$ENV{SHORT}?int($_*16/18):$_}0..($ENV{SHORT}?18:16);
array('uint8_t','splash_progress_1',map{$_>=8?255:(255<<(8-$_))&255}@progress);
array('uint8_t','splash_progress_2',map{$_<=8?0:(1<<($_-8))-1}@progress);
array('uint8_t','startup_square_byte',map{$_>>1}0..63);
array('uint8_t','startup_high_nibble',map{$_>>4}0..255);
array('uint8_t','startup_rank_base',map{($_>>1)*8}0..($ENV{SHORT}?17:15));
array('uint8_t','startup_glyph_base',map{$_*8}0..7);
close$f or die$!;
