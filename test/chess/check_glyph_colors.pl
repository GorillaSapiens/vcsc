#!/usr/bin/perl
# CC0-1.0. Native exact-pixel oracle for the 81-color diagnostic.
use strict;use warnings;use Cwd qw(abs_path);use JSON::PP;use Compress::Zlib qw(compress crc32);
my($repo,$out)=@ARGV;$repo=abs_path($repo);$out=abs_path($out);
require "$repo/test/stella_test_lib.pl";
sub load{open my$f,'<:raw',$_[0]or die$!;local$/;return<$f>}
sub run{open my$f,'-|',@_ or die$!;local$/;my$s=<$f>//'';close$f or die"@_ failed\n$s";return$s}
sub exe{my$n=shift;for(split/:/,$ENV{PATH}//''){return abs_path("$_/$n")if-x"$_/$n"}die"missing $n"}
my$stella=exe($ENV{VCSC_STELLA}||$ENV{STELLA}||'stella');my$xvfb=exe($ENV{VCSC_XVFB}||$ENV{XVFB}||'Xvfb');
my(undef,$display)=vcsc_reserve_x_display(940,40);my$pid=fork();defined$pid or die$!;
if(!$pid){open STDOUT,'>',"$out/xvfb.log"or die$!;open STDERR,'>&STDOUT';exec$xvfb,$display,'-ac','-screen','0','1024x768x24';die$!}
END{local$?;if($pid){kill'TERM',$pid;waitpid($pid,0)}}
vcsc_xvfb_assert_ready($display,$pid);
local$ENV{DISPLAY}=$display;local$ENV{SDL_VIDEODRIVER}='x11';local$ENV{SDL_AUDIODRIVER}='dummy';local$ENV{VCSC_KEEP_RAWSTREAM}=1;
my$helper=load("$repo/test/stella_png_sequence.pl");$helper=~s/\n\@ARGV>=2.*\z//s or die'PNG helper';eval$helper;die$@if$@;
run(vcsc_stella_capture_launcher($repo,$stella),vcsc_stella_palette_args($repo,"$out/user"),
 '-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0','-dev.bankrandom','0','-dev.ramrandom','0',
 '-dev.cpurandom','0','-dev.tiarandom','0','-dev.hsrandom','0','-dev.tiadriven','0','-video','software',
 '-turbo','1','-audio.enabled','0','-bs','3E','-tv','color','-exitlauncher','0','-confirmexit','0','-userdir',"$out/user",
 '--capture-frames','700,701,702','--capture-dir',$out,"$out/vcs_chess.3e.bin");
my$manifest=JSON::PP->new->decode(load("$out/glyphs.json"));my@spots=@{$manifest->{spots}};
for my$p(@spots){
 @{$p->{bitmap}}==8 or die'glyph bitmap must have eight rows';
 $p->{bitmap}=[map{/^0b[.X]{8}$/ or die'invalid visual bitmap row';my$b=substr($_,2);$b=~tr/.X/01/;oct('0b'.$b)}@{$p->{bitmap}}];
}
my$pal=load("$repo/test/fixtures/stella/stella.pal");
sub color{my$i=shift;my($r,$g,$b)=unpack('C3',substr($pal,int($i/2)*3,3));$b=int($b-.001*$r-.001*$g);return pack('C3',map{int(($_/255)**1.1333*256+.5)}($r,$g,$b))}
my$bk=color(0xf8);my$pf=color(0xd4);my%colors;my%bitmaps;
for(@spots){!$colors{color($_->{color})}++or die'duplicate visible RGB color';!$bitmaps{join(',',@{$_->{bitmap}})}++or die'duplicate bitmap';$_->{color}!=0xf8&&$_->{color}!=0xd4&&($_->{color}&1)==0 or die'invalid glyph palette'}
for(@spots){my$ink=color($_->{color});$ink ne$bk&&$ink ne$pf or die'disappearing ink';}
@spots==81 or die'spot count';
my($w,$h,$rgb)=decode_rgb("$out/frame_00000700.png");$w==160 or die'capture width';
my($top)=grep{substr($rgb,($_*$w+40)*3,3)eq$pf}0..$h-1;defined$top or die'checkerboard absent';
my@seen=(0)x81;my@bad;my$checked=0;
for my$y($top..$top+179){for my$x(0..159){
 my$r=int(($y-$top)/20);my$dy=($y-$top)%20;my$expected=$bk;
 if($r<8&&$x>=24&&$x<152){my$c=int(($x-24)/16);$expected=$pf if($r+$c)%2==1;}
 if($dy>=2&&$dy<18){my$gy=int(($dy-2)/2);my$parity=$dy%2;
  for my$c(0..8){next if$c<8&&$c%2!=$parity;next if$c==8&&$parity!=1;
   my$i=$r*9+$c;my$p=$spots[$i];my$origin=$c==8?10:28+$c*16;my$bit=$x-$origin;
   next if$bit<0||$bit>=8;
   if($p->{bitmap}[$gy]&(128>>$bit)){$expected=color($p->{color});$seen[$i]++;}
  }
 }
 my$actual=substr($rgb,($y*$w+$x)*3,3);
 if($actual ne$expected){push@bad,sprintf('x%d y%d rank%d dy%d actual%s expected%s',$x,$y,$r,$dy,unpack('H*',$actual),unpack('H*',$expected))if@bad<24;}
 ++$checked;
}}
if(@bad){die"81-color pixels differ (top $top):\n".join("\n",@bad)."\n"}
!grep{!$_}@seen or die'one or more glyphs are invisible';
for my$f(701,702){my($w2,$h2,$rgb2)=decode_rgb(sprintf("$out/frame_%08d.png",$f));$w2==$w&&$h2==$h&&$rgb2 eq$rgb or die'frame-alternating image';}
my@raw=glob("$out/rawstream-*/capture.raw");@raw==1 or die'raw capture count';
open my$f,'<:raw',$raw[0]or die$!;my($last,$frames);$frames=0;
while(read($f,my$header,8)==8){my($tag,$n)=unpack('a4V',$header);read($f,my$b,$n)==$n or die'short raw chunk';next unless$tag eq'FRAM';my($clock,$frame,$lines)=unpack('Q<Vv',$b);next if$frame<2;
 $lines==262 or die"native frame $frame has $lines lines";
 !defined($last)||$clock-$last==262*76 or die'native frame period';$last=$clock;++$frames;
}
close$f;$frames>=700 or die'bounded capture missing frames';
sub chunk{my($tag,$data)=@_;return pack('N',length$data).$tag.$data.pack('N',crc32($tag.$data))}
my$zoom='';for my$y(0..$h-1){my$row='';for my$x(0..$w-1){$row.=substr($rgb,($y*$w+$x)*3,3)x4}$zoom.=("\0".$row)x4;}
open my$png,'>:raw',"$out/preview-4x.png"or die$!;
print{$png}"\x89PNG\r\n\x1a\n",chunk('IHDR',pack('NNCCCCC',$w*4,$h*4,8,2,0,0,0)),chunk('IDAT',compress($zoom)),chunk('IEND','');close$png or die$!;
unlink($raw[0])or die$!;
print"81 distinct glyph bitmaps and visible colors; $checked exact pixels; unchanged checkerboard; $frames stable 262-line frames: ok\n";
