#!/usr/bin/perl
# One ROM, sixteen independently configured cartridge-RAM timing bands.
use strict;use warnings;use Cwd qw(abs_path);use File::Path qw(make_path);
use JSON::PP qw(encode_json);
my($repo,$tmp)=@ARGV;defined$tmp or die"usage: $0 REPO NEW_OUTPUT_DIRECTORY\n";
$repo=abs_path($repo);!-e$tmp or die'output directory exists';make_path($tmp);$tmp=abs_path($tmp);
require "$repo/test/stella_test_lib.pl";
sub save{open my$f,'>',$_[0]or die$!;print{$f}$_[1];close$f or die$!}
sub load{open my$f,'<:raw',$_[0]or die$!;local$/;return<$f>}
sub run{open my$f,'-|',@_ or die$!;local$/;my$o=<$f>//'';close$f or die"@_ failed\n$o";return$o}
sub exe{my$n=shift;return abs_path($n)if-x$n;for(split/:/,$ENV{PATH}//''){return abs_path("$_/$n")if-x"$_/$n"}die"missing $n"}
my$pattern=defined$ENV{PATTERN}?hex($ENV{PATTERN}):255;
($pattern&128)&&$pattern<=255 or die'PATTERN must be a byte with its high bit set';
# Columns: right RESP completion, NUSIZ change completion, new mode, second change.
my@cases=((map{[$_,0,6,0]}44..49),[57,0,6,0],
 (map{[57,$_,2,0]}50..54),[55,52,2,0],[56,52,2,0],[58,52,2,0],[57,52,0,62]);
# Focus on the old fifth band's earlier edge, varying the left group's
# counter phase too. Each set of four bands has one initial RESP0 phase.
if($ENV{FOCUS}){@cases=();for my$left(22..25){push@cases,map{[$_,0,6,0,$left]}45..48;}}
my$motion=$ENV{EARLY_HMOVE}?1:0;
my$baseline=$ENV{BASELINE}||$motion?1:0;
if($baseline){@cases=();for my$mode(6,4){push@cases,map{[$_,60,$mode,31,30]}65..72;}}
if($motion){@cases=map{[68,60,6,31,30]}0..15;}
@cases==16 or die'case count';
my(@code,@starts,@lengths,@manifest);my$c;
sub emit{my($cycles,@bytes)=@_;$c+=$cycles;push@code,@bytes}
sub pad{my$t=shift;while($t-$c>=4){emit(2,0xea)}emit(3,0x24,0x40)if$t-$c==3;emit(2,0xea)if$t-$c==2;$c==$t or die"cannot pad $c to $t"}
sub strobe{my($cycle,$reg)=@_;my$absolute=$cycle-3-$c==1;pad($cycle-($absolute?4:3));emit($absolute?4:3,$absolute?(0x8d,$reg+0x40,0):(0x85,$reg+0x40))}
sub mode{my($cycle,$value)=@_;my$absolute=$cycle-5-$c==1;pad($cycle-($absolute?6:5));emit(2,0xa9,$value);emit($absolute?4:3,$absolute?(0x8d,0x44,0):(0x85,0x44))}
for my$id(0..15){
 my($reset,$change,$value,$second,$left)=@{$cases[$id]};$left//=25;push@starts,scalar@code;
 if($baseline){
  # Original eight-column RESP schedule, with only the late P0 reset varied.
  # Both players remain visible. Select the extra medium copy after the
  # first line's board artwork, then restore mode 4 after the potential label.
  $c=0;emit(3,0x24,0x40);emit(3,0x24,0x40);emit(2,0xea);
  emit(2,0xa9,$pattern);emit(3,0x85,0x5b);emit(2,0xa9,$pattern);emit(3,0x85,0x5c);
  strobe(30,16);strobe(41,17);mode(60,$value);strobe($reset,16);pad(76);
  $c=0;strobe(3,42)if$motion&&$id>=8;
  emit(2,0xa9,$pattern);emit(3,0x85,0x5b);emit(2,0xa9,$pattern);emit(3,0x85,0x5c);
  strobe(24,17);mode(31,4);strobe(36,16);strobe(46,17);strobe(62,16);strobe(73,17);
  emit(3,0x4c,0,0x10);$c==76 or die'baseline pair budget';
 }else{
 $c=0;emit(3,0x24,0x40);emit(3,0x24,0x40); # Six-cycle bank-entry bridge slot.
 emit(2,0xa9,6);emit(3,0x85,0x44); # Always begin the left group in mode 6.
 emit(2,0xa9,$pattern);emit(3,0x85,0x5b);emit(3,0x86,0x5c); # X stays zero.
 strobe($left,16);strobe(41,17);
 mode($change,$value)if$change&&$change<$reset;
 strobe($reset,16);
 mode($second,2)if$second;
 strobe(73,17);pad(76);
 $c=0;emit(2,0xa9,0);emit(3,0x85,0x5b);emit(2,0xa9,$pattern);emit(3,0x85,0x5c);
 mode(15,6);strobe($left,16);strobe(41,17);
 pad(71);emit(2,0xa9,0);emit(3,0x4c,0,0x10);$c==76 or die'pair budget';
 }
 my$length=@code-$starts[-1];$length*6<=1024 or die'RAM bank overflow';push@lengths,$length;
 push@manifest,{id=>$id,left_resp0=>$left,resp0=>$reset,nusiz_cycle=>$change,nusiz_value=>$value,second_cycle=>$second,
     hmove_cycle=>$motion&&$id>=8?3:0,
     family=>$baseline?'original eight-column schedule':$reset<=49?'two-left / three-right':'three-left / two-right',pair_bytes=>$length};
}
my$data='';
sub array{my($type,$name,@v)=@_;$data.="bank0 const $type $name\[".scalar(@v)."] := {".join(',',@v)."};\n"}
array('uint8_t','sweep_code',@code);array('uint16_t','sweep_start',@starts);array('uint8_t','sweep_length',@lengths);
save("$tmp/cases.tsv",join('',map{join(' ',@$_)."\n"}@cases));
save("$tmp/manifest.json",encode_json({pattern=>$pattern,playfield=>[0x30,0x3c,0x3c],reflected=>1,cases=>\@manifest})."\n");
my$s=<<'ROM';
instantiate "3E/mapper.c26" as mapper (VCS_3E_BANKS:=4)
include "frame_ntsc.c26"
uint8_t rank;uint8_t pair;uint8_t index;uint8_t length;uint8_t value;
uint16_t source_offset;uint16_t offset;uint16_t operand;uint16_t target;
uint8_t *port;
ROM
$s.=$data;
$s.=<<'ROM';
bank0 void read_spec(void) {source_offset := sweep_start[rank];length := sweep_length[rank];}
bank0 void read_byte(void) {value := sweep_code[source_offset];}
bank3 void select_rom(void) {asm lda #0;asm sta $3f;}
bank3 void select_ram(void) {asm lda.z rank;asm sta $3e;}
bank3 void poke(void) {select_ram();port := (uint8_t *)0x1400;port += operand;*port := value;}
bank3 void initialize(void) {
 rank := 0;
 while(rank < 16) {
  offset := 0;pair := 0;
  while(pair < 6) {
   select_rom();read_spec();index := 0;
   while(index < length) {
    select_rom();read_byte();
    operand := offset;poke();offset++;source_offset++;index++;
   }
   // Suppress the two graphics-immediate operands during settling pairs.
   // Their offsets are supplied by the generated template metadata below.
   operand := offset - 4;value := (rank + 1) & 15;poke();
   operand := offset - 2;
   if(pair == 5) {
    if(rank == 15) {asm lda #<sweep_return;}else{asm lda #<sweep_bridge;}
    asm sta.z value;poke();operand++;
    if(rank == 15) {asm lda #>sweep_return;}else{asm lda #>sweep_bridge;}
    asm sta.z value;poke();
   }else{
    target := 0x1000 + offset;
    asm lda.z target;asm sta.z value;poke();operand++;
    asm lda.z target+1;asm sta.z value;poke();
   }
   pair++;
  }
  rank++;
 }
}
bank3 void prepare(void) {
 COLUBK := 0;COLUPF := 8;CTRLPF := 1;
 PF0 := 0x30;PF1 := 0x3c;PF2 := 0x3c;
 GRP0 := 0;GRP1 := 0;VDELP0 := 0;VDELP1 := 0;
 REFP0 := 0;REFP1 := 0;NUSIZ0 := 6;NUSIZ1 := 6;
 ENAM0 := 0;ENAM1 := 0;ENABL := 0;HMCLR := 0;
 COLUP0 := 0x46;COLUP1 := 0x88;rank := 0;select_ram();
}
bank3 page void draw(void) {
 asm .callstackextra 2;
 asm sta WSYNC;
 asm ldx #13;
 asm @align:;asm dex;asm bne.same @align;
 asm bit.z $40;asm ldx #0;asm nop;asm jmp $1000;
 asm sweep_bridge:;asm .export sweep_bridge;asm sta $3e;asm jmp $1004;
 asm sweep_return:;asm .export sweep_return;
 asm lda #0;asm sta GRP0;asm sta GRP1;
 asm sta PF0;asm sta PF1;asm sta PF2;
}
bank3 void main(void) {
 VBLANK := 2;initialize();
 while(1) {
  vcs_ntsc_vsync();vcs_ntsc_begin_vblank();TIM64T := 40;
  prepare();vcs_ntsc_end_vblank();draw();
  vcs_ntsc_begin_overscan();vcs_ntsc_end_overscan();
 }
}
ROM
# Immediate offsets depend on inserted timing padding. Derive them from the
# emitted instruction stream, not byte patterns that might occur in operands.
my@graphics;
for my$id(0..15){
 my$p=$starts[$id];my$end=$p+$lengths[$id];my@found;
 while($p<$end){my$op=$code[$p];if($op==0xa9&&$p+3<$end&&$code[$p+2]==0x85&&($code[$p+3]==0x5b||$code[$p+3]==0x5c)&&$code[$p+1]==$pattern){push@found,$p-$starts[$id]+1;}
  $p+=($op==0xea?1:($op==0x8d||$op==0x4c)?3:2);
 }
 @found==($baseline?4:2) or die'graphics operands';push@graphics,@found;
}
my$stride=$baseline?4:2;
my$lookup='bank0 const uint8_t sweep_graphics['.scalar(@graphics).'] := {'.join(',',@graphics)."};\n".
 "bank0 void read_graphics(void) {index := sweep_graphics[rank * $stride + index];}\n";
$s=~s/(bank0 void read_spec)/$lookup$1/ or die'graphics table';
$s=~s/(   operand := offset - 4;)/if(pair < 2) {
   index := 0;select_rom();read_graphics();operand := offset - length + index;value := 0;poke();
   index := 1;select_rom();read_graphics();operand := offset - length + index;value := 0;poke();
  }
$1/ or die'settling operands';
if($baseline){
 $s=~s/(index := 1;select_rom\(\);read_graphics\(\);operand := offset - length \+ index;value := 0;poke\(\);)/$1
   index := 2;select_rom();read_graphics();operand := offset - length + index;value := 0;poke();
   index := 3;select_rom();read_graphics();operand := offset - length + index;value := 0;poke();/ or die'settling both players';
 # X is the bank index; the eight-cycle bridge replaces BIT/BIT/NOP.
 $s=~s/operand := offset - 4;value := \(rank \+ 1\) & 15;poke\(\);/\/\/ No bank operand in this template./ or die'no bank operand';
 $s=~s/asm sweep_bridge:;asm \.export sweep_bridge;asm sta \$3e;asm jmp \$1004;/asm sweep_bridge:;asm .export sweep_bridge;asm inx;asm stx \$3e;asm jmp \$1005;/ or die'baseline bridge';
 $s=~s/NUSIZ0 := 6;NUSIZ1 := 6;/NUSIZ0 := 4;NUSIZ1 := 4;/ or die'baseline modes';
 if($motion){$s=~s/HMCLR := 0;/HMCLR := 0;HMP0 := 0x10;HMP1 := 0;/ or die'early motion preload';}
}
save("$tmp/sweep.c26",$s);
run("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",'-Map',"$tmp/sweep.map","$tmp/sweep.c26",'-o',"$tmp/sweep.bin");
if($baseline){
 run($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
  '-I',"$repo/simulator/mos6502","$repo/experiments/chess-extra/baseline_probe_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$tmp/baseline_probe_cpu");
 run("$tmp/baseline_probe_cpu","$tmp/sweep.bin",$pattern,$motion)eq"baseline label CPU ok\n" or die'baseline CPU oracle';
}
my$stella=exe($ENV{VCSC_STELLA}||$ENV{STELLA}||'stella');my$xvfb=exe($ENV{VCSC_XVFB}||$ENV{XVFB}||'Xvfb');
my(undef,$display)=vcsc_reserve_x_display(940,40);my$pid=fork();defined$pid or die$!;
if(!$pid){open STDOUT,'>',"$tmp/xvfb.log"or die$!;open STDERR,'>&STDOUT';exec$xvfb,$display,'-ac','-screen','0','1024x768x24';die$!}
END{local$?;if($pid){kill'TERM',$pid;waitpid($pid,0)}unlink glob("$tmp/rawstream-*/capture.raw")if defined$tmp;}
vcsc_xvfb_assert_ready($display,$pid);
local$ENV{DISPLAY}=$display;local$ENV{SDL_VIDEODRIVER}='x11';local$ENV{SDL_AUDIODRIVER}='dummy';local$ENV{VCSC_KEEP_RAWSTREAM}=1;
my$helpers=load("$repo/test/stella_png_sequence.pl");$helpers=~s/\n\@ARGV>=2.*\z//s or die'helper';eval$helpers;die$@if$@;
run(vcsc_stella_capture_launcher($repo,$stella),vcsc_stella_palette_args($repo,"$tmp/user"),
 '-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0','-dev.bankrandom','0','-dev.ramrandom','0',
 '-dev.cpurandom','0','-dev.tiarandom','0','-dev.hsrandom','0','-dev.tiadriven','0','-video','software',
 '-turbo','1','-audio.enabled','0','-bs','3E','-exitlauncher','0','-confirmexit','0','-userdir',"$tmp/user",
 '--capture-frames','200,201,202','--capture-dir',$tmp,"$tmp/sweep.bin");
my($w,$h,$rgb)=decode_rgb("$tmp/frame_00000200.png");$w==160 or die'capture width';
for my$n(201,202){my($nw,$nh,$next)=decode_rgb(sprintf("$tmp/frame_%08d.png",$n));$nw==$w&&$nh==$h&&$next eq$rgb or die'flicker';}
my$pal=load("$repo/test/fixtures/stella/stella.pal");
sub color{my$i=shift;my($r,$g,$b)=unpack('C3',substr($pal,int($i/2)*3,3));$b=int($b-.001*$r-.001*$g);return pack('C3',map{int(($_/255)**1.1333*256+.5)}($r,$g,$b));}
my@colors=map{color($_)}(0,8,0x46,0x88);
my@field_rows=grep{substr($rgb,($_*160+100)*3,3)eq$colors[1]}0..$h-1;@field_rows or die'playfield absent';
my($first_sprite)=grep{my$y=$_;scalar grep{substr($rgb,($y*160+$_)*3,3)eq$colors[2]}0..159}0..$h-1;
defined$first_sprite or die'sprites absent';my$top=$first_sprite-4;
my$left='11000011110000111100';my$bits=$left.reverse($left);
my@row_masks;
for my$y(0..$h-1){my$dy=$y-$top;my@mask;
 for my$x(0..159){my$p=substr($rgb,($y*160+$x)*3,3);my$inside=$dy>=0&&$dy<192;
  my$side=$p eq$colors[2]?0:$p eq$colors[3]?1:-1;
   if($side>=0){$inside&&$dy%12>=4&&($baseline||$side==$dy%2) or die"sprite outside measured pair at $x,$y";push@mask,$baseline?$side+1:1;}
   else{my$bar=$motion&&$inside&&$dy>=96&&$dy%2&&$x<8;
    my$expected=!$bar&&$y>=$field_rows[0]&&$y<=$field_rows[-1]&&substr($bits,int($x/4),1)eq'1'?$colors[1]:$colors[0];$p eq$expected or die"static playfield mismatch $x,$y";push@mask,0;}
 }
 push@row_masks,\@mask if$dy>=0&&$dy<192;
}
my@results;my@desired=(12,44,76,108,140);my$report="id\tleft RESP0\tRESP0\tNUSIZ\@cycle\tP0 origins\tP1 origins\tstatus\toffset sum\n";
if($baseline){
  $report="band\tlate RESP0\tlate NUSIZ0\tP0 first line\tP1 first line\tP0 second line\tP1 second line".($motion?"\tHMOVE cycle":"")."\n";
 for my$id(0..15){my@positions;
  for my$parity(0,1){for my$side(1,2){my$reference;
   for my$pair(2..5){my$m=$row_masks[$id*12+$pair*2+$parity];my@pos;
    for(my$x=0;$x<160;){if($m->[$x]!=$side){$x++;next}my$origin=$x;push@pos,$origin;
     for my$b(0..7){my$expected=($pattern&(128>>$b))?$side:0;
      $origin+$b<160&&($m->[$origin+$b]==$expected||(!$expected&&$m->[$origin+$b]!=$side)) or die"clipped baseline copy band $id at $origin";
     }$x+=8;
    }
    my$key=join(',',@pos);defined$reference&&$key ne$reference and die"unsettled baseline band $id";$reference=$key;
   }
   push@positions,$reference;
  }}
  push@results,{%{$manifest[$id]},positions=>\@positions};
  my@expected_p0=('4,36,109','7,39,109','10,45,109','13,45,109','16,109','19,109','22,109','25,109',
   '36,109','39,109','45,109','45,109','109','109','109','109');
   my$expected=$motion?($id>=8?'27,91|60,124|12,45,109|75,139':'27,91|60,124|13,45,109|75,139'):"27,91|60,124|$expected_p0[$id]|75,139";
   join('|',@positions)eq$expected or die"baseline position regression band $id: ".join('|',@positions)." expected $expected";
   $report.=join("\t",$id+1,$manifest[$id]{resp0},$manifest[$id]{nusiz_value},@positions,($motion?($manifest[$id]{hmove_cycle}):()))."\n";
 }
}else{
for my$id(0..15){my(@origins,$clipped);
 for my$parity(0,1){my$reference;
  for my$pair(2..5){my$m=$row_masks[$id*12+$pair*2+$parity];my@pos;
   for(my$x=0;$x<160;){if(!$m->[$x]){$x++;next}my$origin=$x;push@pos,$origin;
    for my$b(0..7){my$expected=($pattern&(128>>$b))?1:0;$clipped=1 if$origin+$b>=160||$m->[$origin+$b]!=$expected;}$x+=8;
   }
   my$key=join(',',@pos);defined$reference&&$key ne$reference and die"unsettled band $id";$reference=$key;
   $origins[$parity]=\@pos;
  }
 }
 my$correct_p1=join(',',@{$origins[1]})eq'28,60,92,124';my$complete=@{$origins[0]}==5&&!$clipped&&$correct_p1;
 my$score=$complete?0:1000; if($complete){$score+=abs($origins[0][$_]-$desired[$_])for 0..4;}
 my$status=$clipped?'clipped':!$correct_p1?'P1 changed':!$complete?'missing/extra':$score?'complete, off-center':'ideal';
 my$r={%{$manifest[$id]},p0=>$origins[0],p1=>$origins[1],status=>$status,score=>$score};push@results,$r;
 $report.=join("\t",$id,$r->{left_resp0},$r->{resp0},$r->{nusiz_cycle}?"$r->{nusiz_value}\@$r->{nusiz_cycle}":'unchanged',join(',',@{$r->{p0}}),join(',',@{$r->{p1}}),$status,$score)."\n";
}
}
save("$tmp/results.tsv",$report);save("$tmp/results.json",encode_json(\@results)."\n");
my@raw=glob("$tmp/rawstream-*/capture.raw");@raw==1 or die'raw count';open my$f,'<:raw',$raw[0]or die$!;my($last,$checked);
while(read($f,my$head,8)==8){my($tag,$n)=unpack('a4V',$head);read($f,my$b,$n)==$n or die'short chunk';next unless$tag eq'FRAM';my($clock,$frame,$lines)=unpack('Q<Vv',$b);if($frame>=198&&$frame<=203){$lines==262 or die"frame $frame: $lines lines";!defined($last)||$clock-$last==262*76 or die'frame period';$last=$clock;$checked++;}}
close$f;$checked==6 or die'missing timing frames';unlink($raw[0])or die$!;
print$report;print"sweep: static 30/3C/3C playfield, 16 RAM bands, stable frames, 262 lines: ok\n";
