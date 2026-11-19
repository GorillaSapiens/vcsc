#!/usr/bin/perl
# Bounded, isolated TIA copy/reset experiment; no production oracle changes.
use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
my($repo,$tmp)=@ARGV;
defined$tmp or die "usage: $0 REPOSITORY NEW_OUTPUT_DIRECTORY\n";
$repo=abs_path($repo);!-e$tmp or die "output directory already exists\n";
make_path($tmp);$tmp=abs_path($tmp);
require "$repo/test/stella_test_lib.pl";
sub save {open my$f,'>',$_[0] or die$!;print{$f}$_[1];close$f or die$!;}
sub load {open my$f,'<:raw',$_[0] or die$!;local$/;return<$f>;}
sub run {open my$f,'-|',@_ or die$!;local$/;my$o=<$f>//'';close$f or die "@_ failed\n$o";return$o;}
sub exe {my$n=shift;return abs_path($n) if-x$n;for(split/:/,$ENV{PATH}//''){return abs_path("$_/$n") if-x"$_/$n";}die"missing $n";}
my$stella=exe($ENV{VCSC_STELLA}||$ENV{STELLA}||'stella');my$xvfb=exe($ENV{VCSC_XVFB}||$ENV{XVFB}||'Xvfb');
my(undef,$display)=vcsc_reserve_x_display(940,40);my$pid=fork();defined$pid or die$!;
if(!$pid){open STDOUT,'>',"$tmp/xvfb.log" or die$!;open STDERR,'>&STDOUT';exec$xvfb,$display,'-ac','-screen','0','1024x768x24';die$!;}
END {local$?;if($pid){kill'TERM',$pid;waitpid($pid,0);}unlink glob("$tmp/*/rawstream-*/capture.raw") if defined$tmp;}
vcsc_xvfb_assert_ready($display,$pid);
local$ENV{DISPLAY}=$display;local$ENV{SDL_VIDEODRIVER}='x11';local$ENV{SDL_AUDIODRIVER}='dummy';local$ENV{VCSC_KEEP_RAWSTREAM}=1;
my$helpers=load("$repo/test/stella_png_sequence.pl");$helpers=~s/\n\@ARGV>=2.*\z//s or die'PNG helper boundary';eval$helpers;die$@ if$@;
my$pattern=defined$ENV{PATTERN}?hex($ENV{PATTERN}):255;
$pattern>0&&$pattern<=255 or die'PATTERN must be a nonzero byte';
run($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
   '-I',"$repo/simulator/mos6502","$repo/experiments/chess-extra/probe_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$tmp/probe_cpu");
my$c;
sub op {my($text,$cycles)=@_;$c+=$cycles;return "asm $text;\n";}
sub pad {my$t=shift;my$s='';while($t-$c>=4){$s.=op('nop',2);}if($t-$c==3){$s.=op('bit.z $40',3);}if($t-$c==2){$s.=op('nop',2);}$c==$t or die"padding $c -> $t";return$s;}
my@cases=(['two-original',4,36,46],['three-12-60',6,25,41],['three-12-57',6,25,40],
   ['three-57-reuse-47',6,25,40,47,73],
   map{["three-reuse-$_",6,25,41,$_,73]}46..49);
push@cases,['three-reuse-57',6,25,41,57,73],
   ['switch-52-resp-57',6,25,41,57,73,52],
   ['switch-54-resp-57',6,25,41,57,73,54],
   ['single-resp-57-then-two',6,25,41,57,73,52,0,62],
   ['resp-57-then-two',6,25,41,57,73,62],
   ['switch-52-resp-55',6,25,41,55,73,52],
   ['switch-52-resp-58',6,25,41,58,73,52];
for my$case(@cases) {
   my($name,$nusiz,$p0,$p1,$reuse,$wrap,$switch,$mode,$second_switch)=@$case;my$dir="$tmp/$name";make_path($dir);
   my$rows='';
   for my$parity(0,1) {
      $c=0;$rows.="asm sta WSYNC;\n";
      $rows.=op('lda #'.($parity?0:$pattern),2).op('sta.z GRP0',3);
       $rows.=op('lda #'.($parity?$pattern:0),2).op('sta.z GRP1',3);
       $rows.=op('lda #6',2).op('sta.z NUSIZ0',3) if defined$switch&&$parity;
      $rows.=pad($p0-3).op('sta.z RESP0',3);
       $rows.=pad($p1-3).op('sta.z RESP1',3);
       $rows.=pad($switch-5).op('lda #'.(defined$mode?$mode:2),2).op('sta.z NUSIZ0',3) if defined$switch&&!$parity&&$switch<$reuse;
       $rows.=pad($reuse-3).op('sta.z RESP0',3) if defined$reuse&&!$parity;
       $rows.=pad($switch-5).op('lda #2',2).op('sta.z NUSIZ0',3) if defined$switch&&!$parity&&$switch>$reuse;
       $rows.=pad($second_switch-5).op('lda #2',2).op('sta.z NUSIZ0',3) if defined$second_switch&&!$parity;
      $rows.=pad($wrap-3).op('sta.z RESP1',3) if defined$wrap&&!$parity;
   }
   my$s=<<"ROM";
include "vcs.c26"
include "frame_ntsc.c26"
void main(void) {
 VBLANK := 2;COLUBK := 0;COLUPF := 8;CTRLPF := 0;
 PF0 := 0;PF1 := 0;PF2 := 0;
 NUSIZ0 := $nusiz;NUSIZ1 := $nusiz;
 REFP0 := 0;REFP1 := 0;VDELP0 := 0;VDELP1 := 0;
 GRP0 := 0;GRP1 := 0;ENAM0 := 0;ENAM1 := 0;ENABL := 0;
 COLUP0 := 0x46;COLUP1 := 0x88;HMCLR := 0;
 while (1) {
  vcs_ntsc_vsync();vcs_ntsc_begin_vblank();
  TIM64T := 41;
  vcs_ntsc_end_vblank();
  asm ldx #96;
  asm \@pair:;
  $rows
  asm dex;
  asm bne.same \@pair;
  asm sta WSYNC;
  GRP0 := 0;GRP1 := 0;
  vcs_ntsc_begin_overscan();vcs_ntsc_end_overscan();
 }
}
ROM
   save("$dir/probe.c26",$s);
   run("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",'-Map',"$dir/probe.map","$dir/probe.c26",'-o',"$dir/probe.bin");
   if(defined$switch){run("$tmp/probe_cpu","$dir/probe.bin",$switch,$reuse,defined$mode?$mode:2,$second_switch||0) eq"switch probe CPU ok\n" or die'probe CPU oracle';}
   run(vcsc_stella_capture_launcher($repo,$stella),vcsc_stella_palette_args($repo,"$dir/user"),
      '-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0',
      '-dev.bankrandom','0','-dev.ramrandom','0','-dev.cpurandom','0','-dev.tiarandom','0',
      '-dev.hsrandom','0','-dev.tiadriven','0','-video','software','-turbo','1','-audio.enabled','0',
      '-bs','4K','-exitlauncher','0','-confirmexit','0','-userdir',"$dir/user",
      '--capture-frames','200,201,202','--capture-dir',$dir,"$dir/probe.bin");
   my($w,$h,$rgb)=decode_rgb("$dir/frame_00000200.png");$w==160 or die'capture width';
   for my$frame(201,202){my($nw,$nh,$next)=decode_rgb(sprintf("$dir/frame_%08d.png",$frame));$nw==$w&&$nh==$h&&$next eq$rgb or die'frame instability';}
   my@raw=glob("$dir/rawstream-*/capture.raw");@raw==1 or die'raw capture count';
   open my$f,'<:raw',$raw[0] or die$!;my($previous,$checked);
   while(read($f,my$head,8)==8){my($tag,$n)=unpack('a4V',$head);read($f,my$b,$n)==$n or die'short chunk';next unless$tag eq'FRAM';my($clock,$frame,$lines)=unpack('Q<Vv',$b);if($frame>=198&&$frame<=203){$lines==262 or die"$name frame $frame: $lines lines";!defined($previous)||$clock-$previous==262*76 or die'frame period';$previous=$clock;$checked++;}}
   close$f;$checked==6 or die'missing timing frames';unlink($raw[0]) or die$!;
   my@measure;
   for my$y(0..$h-1) {
      my@runs;my$last=-2;
      for my$x(0..159) {
         my($r,$g,$b)=unpack('C3',substr($rgb,($y*$w+$x)*3,3));
         next unless$r>$b*2||$b>$r*2;
         my$side=$r>$b?'P0':'P1';
         if($x!=$last+1||$runs[-1][0] ne$side){push@runs,[$side,$x,$x];}else{$runs[-1][2]=$x;}$last=$x;
      }
      push@measure,"y=$y ".join(' ',map{"$_->[0]:$_->[1]-$_->[2]"}@runs) if@runs;
   }
   save("$dir/positions.txt",join("\n",@measure)."\n");
   if(defined$switch) {
      # This is the measured negative result, not a successful five-slot board:
      # the new primary at x=108 is absent; only its +32 copy is rendered.
      my@p0=(12,44,76,3*$reuse-63+32);my@p1=(28,60,92,124);
      @measure>=190 or die'missing probe rows';
      for my$i(4..$#measure-2) {
         $measure[$i]=~/^y=(\d+)/ or die'probe row';my$y=$1;
         my@origins=$i%2?@p1:@p0;
         for my$x(0..159) {
            my$expected=0;
            for my$origin(@origins){my$bit=$x-$origin;$expected=1 if$bit>=0&&$bit<8&&($pattern&(128>>$bit));}
            my($r,$g,$b)=unpack('C3',substr($rgb,($y*$w+$x)*3,3));
            my$actual=$i%2?($b>$r*2?1:0):($r>$b*2?1:0);
            $actual==$expected or die"$name pattern pixel $x,$y";
         }
      }
   }
   print "$name: ",join(' | ',@measure[4..7]),"; stable, 262 lines\n";
}
