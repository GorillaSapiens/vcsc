#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 300
# expectstdout: vcs_chess_stella ok
# expectexit: 0
use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
use Compress::Zlib qw(uncompress);
my($repo,$tmp)=@ARGV;$repo=abs_path($repo);make_path($tmp);$tmp=abs_path($tmp);
require "$repo/test/stella_test_lib.pl";
sub slurp {open my$f,'<:raw',$_[0] or die$!;local$/;return<$f>;}
sub save {open my$f,'>',$_[0] or die$!;print{$f}$_[1];close$f or die$!;}
sub run {open my$f,'-|',@_ or die$!;local$/;my$o=<$f>//'';close$f or die "@_ failed\n$o";return$o;}
sub findexe {my$n=shift;return abs_path($n) if-x$n;for(split/:/,$ENV{PATH}//''){return abs_path("$_/$n") if-x"$_/$n";}die"missing $n\n";}
my$stella=findexe($ENV{VCSC_STELLA}||$ENV{STELLA}||'stella');
my$xvfb=findexe($ENV{VCSC_XVFB}||$ENV{XVFB}||'Xvfb');
my$source="$repo/examples/06_games/chess/chess.c26";my$s=slurp($source);
run($^X,"$repo/examples/06_games/chess/make_kernel.pl","$tmp/kernel.c26");
slurp("$tmp/kernel.c26") eq slurp("$repo/examples/06_games/chess/kernel.c26") or die 'stale generated kernel';
run($^X,"$repo/examples/06_games/chess/make_splash.pl","$repo/examples/06_games/chess/splash.png","$tmp/splash.c26");
slurp("$tmp/splash.c26") eq slurp("$repo/examples/06_games/chess/splash.c26") or die 'stale generated splash';
run($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
   '-I',"$repo/simulator/mos6502","$repo/test/vcs_chess.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$tmp/cpu");
my(undef,$display)=vcsc_reserve_x_display(940,40);
my$p=fork();defined$p or die$!;
if(!$p){open STDOUT,'>',"$tmp/xvfb.log" or die$!;open STDERR,'>&STDOUT';exec$xvfb,$display,'-ac','-screen','0','1024x768x24';die$!;}
END {
   local$?;
   if($p){kill'TERM',$p;waitpid($p,0);}
   unlink glob("$tmp/*/rawstream-*/capture.raw") if defined$tmp;
}
vcsc_xvfb_assert_ready($display,$p);
local$ENV{DISPLAY}=$display;local$ENV{SDL_VIDEODRIVER}='x11';local$ENV{SDL_AUDIODRIVER}='dummy';
local$ENV{VCSC_KEEP_RAWSTREAM}=1;
my$helpers=slurp("$repo/test/stella_png_sequence.pl");
$helpers=~s/\n\@ARGV>=2.*\z//s or die 'PNG boundary';eval$helpers;die$@ if$@;
$s=~/pieces\[64\]\s*:=\s*\{(.*?)\};/s or die 'art boundary';
my$a=$1;$a=~s{//[^\n]*}{}g;my@art=map{/^0x/?hex($_):0+$_}$a=~/(0x[0-9a-f]+|\b\d+\b)/g;
@art==64 or die 'art count';
$s=~/CHESS_RED\s+__builtin_ntsc_rgb\(0xff, 0x20, 0x20\)/&&
   $s=~/CHESS_BLUE\s+__builtin_ntsc_rgb\(0x20, 0x40, 0xff\)/ or die 'Tanks palette definitions';
my$pal=slurp("$repo/test/fixtures/stella/stella.pal");
sub color {
   my$i=shift;my($r,$g,$b)=unpack('C3',substr($pal,int($i/2)*3,3));$b=int($b-.001*$r-.001*$g);
   return pack('C3',map{int(($_/255)**1.1333*256+.5)}($r,$g,$b));
}
my@colors=map{color($_)}(0,8,0x46,0x88,0xc3);
# Explicit measured origins, never a fuzzy pixel comparison. Every complete
# eight-bit footprint lies within one pixel of its ideal four-pixel margins.
my@x=(27,45,60,75,91,109,124,139);
for(0..7){abs($x[$_]-(28+16*$_))<=1 or die 'centering bound';}
my@stretch=(8,8,0,1,2,3,4,5,6,7,8,8);
# Decode the source image independently of the sprite-strip converter.
my$png=slurp("$repo/examples/06_games/chess/splash.png");my$compressed='';
substr($png,16,13) eq pack('NNCCCCC',48,96,1,0,0,0,0) or die 'splash image geometry';
for(my$p=8;$p<length$png;) {
   my$n=unpack('N',substr($png,$p,4));
   $compressed.=substr($png,$p+8,$n) if substr($png,$p+4,4) eq'IDAT';$p+=$n+12;
}
my$mono=uncompress($compressed);defined$mono&&length($mono)==672 or die 'splash source inflate';
my@splash_rows=map {
   substr($mono,$_ * 7,1) eq"\0" or die 'source oracle expects unfiltered monochrome PNG';
   unpack('B48',substr($mono,$_ * 7+1,6));
}0..95;
my@loading_rows=('X.. XXX .XX. XX. XXX X...X XXX',
                  'X.. X.X X..X X.X .X. XX..X X..',
                  'X.. X.X XXXX X.X .X. X.X.X X.X',
                  'X.. X.X X..X X.X .X. X..XX X.X',
                  'XXX XXX X..X XX. XXX X...X XXX');
s/ /./g for@loading_rows;
sub splash_pixels {
   my($height,$progress)=@_;my$p="\0"x(160*$height);
   for my$y(0..95) {for my$x(0..47) {
      substr($p,($y+58)*160+$x+56,1)=chr(0x0e) if substr($splash_rows[$y],$x,1) eq'1';
   }}
    for my$y(169..176) {for my$i(0..$progress*4-1) {
      substr($p,$y*160+16+$i,1)=chr(0x88);substr($p,$y*160+143-$i,1)=chr(0x88);
    }}
    for my$y(0..4){for my$x(0..29){
       substr($p,($y+180)*160+$x+65,1)=chr(0x0e) if substr($loading_rows[$y],$x,1) eq'X';
    }}
   return$p;
}
for my$mode(0..2) {
   my$name=('starting','mixed-low','mixed-high')[$mode];my$dir="$tmp/$name";make_path($dir);
   my@back=(2,3,4,5,6,4,3,2);
   my@board=(@back,(1)x8,(0)x32,(9)x8,map{$_|8}@back);
   my$fixture=$s;
   if($mode) {
      my$bias=$mode==2?8:0;
      @board=map {my$r=int($_/8);(1+$r%6)|((((($r+$bias)>>int(($_%8)/2))&1)^($_%2))<<3)}0..63;
      my@packed=map{$board[2*$_]|($board[2*$_+1]<<4)}0..31;
      my$init='bank2 const uint8_t starting_board[32] := {'.join(',',@packed).'};';
      $fixture=~s/bank2 const uint8_t starting_board\[32\] := \{.*?\};/$init/s or die 'fixture initializer';
      # Disable the cursor only for exhaustive color fixtures: otherwise its
      # forced green overlay would remove two odd-line color combinations.
      $fixture=~s/CURSOR_SQUARE :=27/CURSOR_SQUARE :=255/ or die 'fixture cursor';
      $fixture=~s{include "kernel.c26"}{include "$tmp/kernel.c26"} or die 'fixture kernel';
      $fixture=~s{include "splash.c26"}{include "$tmp/splash.c26"} or die 'fixture splash';
      save("$dir/chess.c26",$fixture);
   } else {$board[27]=15;}
   @board==64 or die 'board size';
   my$input=$mode?"$dir/chess.c26":$source;
   run("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",'-Map',"$dir/chess.map",$input,'-o',"$dir/chess.bin");
   run("$tmp/cpu","$dir/chess.bin",$mode) eq "chess CPU ok\n" or die "$name CPU oracle";
   run(vcsc_stella_capture_launcher($repo,$stella),vcsc_stella_palette_args($repo,"$dir/user"),
      '-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0',
      '-dev.bankrandom','0','-dev.ramrandom','0','-dev.cpurandom','0','-dev.tiarandom','0',
      '-dev.hsrandom','0','-dev.tiadriven','0','-video','software','-turbo','1','-audio.enabled','0',
      '-bs','3E','-exitlauncher','0','-confirmexit','0','-userdir',"$dir/user",
      '--capture-frames','5,60,1000,1001,1002','--capture-dir',$dir,"$dir/chess.bin");
   my($w,$h,$rgb)=decode_rgb("$dir/frame_00001000.png");$w==160&&$h>=192 or die 'capture geometry';
   my($top)=grep{substr($rgb,($_*$w+24)*3,3) eq$colors[1]}0..$h-1;
   defined$top or die 'board absent';
   for my$y(0..$h-1) {for my$x(0..159) {
      my$expected=$colors[0];my$dy=$y-$top;
      if($dy>=0&&$dy<192&&$x>=24&&$x<152) {
         my$r=int($dy/24);my$c=int(($x-24)/16);
         $expected=$colors[1] if(($r+$c)%2==0);
         if(($c%2)==($dy%2)) {
            my$bit=$x-$x[$c];my$row=$stretch[int(($dy%24)/2)];
            my$piece=$board[$r*8+$c];my$glyph=$row<8?$art[($piece&7)*8+$row]:0;
            if($bit>=0&&$bit<8&&($glyph&(128>>$bit))) {
               $expected=$colors[!$mode&&$r==3&&$c==3?4:2+(($piece>>3)&1)];
            }
         }
      }
      my$actual=substr($rgb,($y*$w+$x)*3,3);
      $actual eq$expected or die "$name pixel ($x,$y), board dy=$dy: got ".unpack('H*',$actual).' expected '.unpack('H*',$expected)."\n";
   }}
   for my$frame(1001,1002) {my($fw,$fh,$next)=decode_rgb(sprintf("$dir/frame_%08d.png",$frame));$fw==$w&&$fh==$h&&$next eq$rgb or die "$name frame flicker $frame\n";}
   my@raw=glob("$dir/rawstream-*/capture.raw");@raw==1 or die 'raw capture count';
   open my$f,'<:raw',$raw[0] or die$!;my($previous,$checked,$first_board,$splash_frames,$progress);
   while(read($f,my$header,8)==8) {
      my($tag,$n)=unpack('a4V',$header);read($f,my$b,$n)==$n or die 'short raw chunk';
      next unless$tag eq'FRAM';my($clock,$frame,$lines,$crop,$rw,$rh)=unpack('Q<Vvvvv',$b);
      if($frame>=2&&$frame<=1003) {
         $lines==262 or die "$name frame $frame has $lines lines";
         !defined($previous)||$clock-$previous==262*76 or die 'native frame period';
         $previous=$clock;$checked++;
         $crop==23&&$rw==160&&$rh==228 or die 'native raster geometry';
         my$pixels=substr($b,20,$rw*$rh);
         if(index($pixels,chr(8))>=0) { $first_board//=$frame; }
         else {
            !defined($first_board) or die 'splash returned after board';
            my$count=()=$pixels=~/\x88/g;my$next=$count/64;
            $next==int($next)&&$next<=16 or die 'invalid progress footprint';
            !defined($progress)||$next>=$progress or die 'progress moved backwards';
            $pixels eq splash_pixels($rh,$next) or die "$name splash pixels at frame $frame";
            $progress=$next;$splash_frames++;
         }
      }
   }
   close$f;$checked==1002 or die 'missing native timing frames';
   defined($first_board)&&$first_board<=960&&$splash_frames>=60&&$progress>=15 or die 'startup completion / progress';
   unlink($raw[0]) or die$!;
}
print "vcs_chess_stella ok\n";
