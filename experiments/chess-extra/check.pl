#!/usr/bin/perl
# Independent exact pixels, stable frames, and native timing for the prototype.
use strict;use warnings;use Cwd qw(abs_path);
my($repo,$tmp)=@ARGV;$repo=abs_path($repo);$tmp=abs_path($tmp);
my$flipped=$ENV{FLIPPED}?1:0;
my$capture=$ENV{TEST_FLIP}?($ENV{UI}?3000:2000):$ENV{UI}?1800:1000;
require "$repo/test/stella_test_lib.pl";
sub load{open my$f,'<:raw',shift or die$!;local$/;return<$f>}
sub run{open my$f,'-|',@_ or die$!;local$/;my$o=<$f>//'';close$f or die"@_ failed\n$o";return$o}
sub exe{my$n=shift;return abs_path($n)if-x$n;for(split/:/,$ENV{PATH}//''){return abs_path("$_/$n")if-x"$_/$n"}die"missing $n"}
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
  '-turbo','1','-audio.enabled','0','-bs','3E','-tv',$flipped?'bw':'color','-exitlauncher','0','-confirmexit','0','-userdir',"$tmp/user",
  '--capture-frames',join(',',($ENV{TEST_FLIP}?1100:()),map{$capture+$_}0..2),'--capture-dir',$tmp,"$tmp/chess.bin");
my($w,$h,$rgb)=decode_rgb(sprintf("$tmp/frame_%08d.png",$capture));$w==160 or die'width';
my$pal=load("$repo/test/fixtures/stella/stella.pal");
sub color{my$i=shift;my($r,$g,$b)=unpack('C3',substr($pal,int($i/2)*3,3));$b=int($b-.001*$r-.001*$g);return pack('C3',map{int(($_/255)**1.1333*256+.5)}($r,$g,$b));}
my@colors=map{color($_)}(0,8,0x46,0x88,0xc3);
my$s=load("$tmp/chess.c26");
my$style=$s=~/INHERITED_STYLE/;
@colors=map{color($_)}(0xf8,0xd4,0,0x0e,0x46,0xc6)if$style;
my$checker=$s=~/INHERITED_CHECKER/;
my$inherited=$checker||$s=~/INHERITED_STATIC_REFERENCE/;
my$top_x=$style?40:24;
my($top)=grep{substr($rgb,($_*$w+$top_x)*3,3)eq$colors[1]}0..$h-1;defined$top or die'board absent';
my@field_rows;
my@background_rows=$style?grep{substr($rgb,($_*$w+159)*3,3)eq$colors[0]}0..$h-1:();
if($inherited){
 @field_rows=grep{substr($rgb,($_*$w+100)*3,3)eq$colors[1]}0..$h-1;
 if($checker){($top)=grep{substr($rgb,($_*$w+$top_x)*3,3)eq$colors[1]}0..$h-1;defined$top or die'inherited board absent';}
  else{my($first)=grep{substr($rgb,($_*$w+12)*3,3)eq$colors[4]}0..$h-1;
  defined$first or die'inherited label absent';$top=$first-5;}
}
sub array{my$n=shift;$s=~/\b$n\[(\d+)\]\s*:=\s*\{(.*?)\};/s or die"array $n";my($count,$a)=($1,$2);$a=~s{//[^\n]*}{}g;my@v=map{/^0x/?hex($_):0+$_}$a=~/(0x[0-9a-f]+|\b\d+\b)/g;@v==$count or die'array size';return@v}
my@art=array('pieces');my@font=array('extra_letters');
my$piece_rows=$s=~/PIECE_ROWS :=9/?9:8;
if($inherited&&!defined$ENV{PATTERN}){
 my@golden=((0)x9,
  map{hex$_}qw(00 00 00 18 3c 3c 18 3c 7e
   5a 5a 3c 3c 3c 3c 3c 7e 7e
   1c 3e 7e 6e 1e 3e 3c 7e 7e
   10 30 34 3c 3c 18 18 3c 7e
   18 5a 3c 18 18 3c 18 3c 7e
   18 18 7e 7e 18 3c 18 3c 7e));
 join(',',@art[0..62])eq join(',',@golden) or die'user artwork / centering regression';
}
my$short=$s=~/SQUARE_SCANLINES :=20/;my@numbers=$short?array('extra_numbers'):();
if($style){
 !(grep{$_&0x81}@art) or die'styled artwork needs blank edge bits for lossless shifts';
 for my$i(0..7){
  my($letters,$digits)=(0,0);
  for my$row(0..7){my$l=$font[$i*8+$row];my$n=$numbers[$i*8+$row];
    !($l&0xc7)&&!($n&0xc3) or die'coordinate glyph outside centered bounds';
   $letters|=$l;$digits|=$n;
  }
   ($letters&0x28)==0x28&&($digits&0x24)==0x24 or die'coordinate glyph width / centering';
  }
 my@ranks=map{hex$_}qw(10 28 28 10 28 28 10 00 38 08 08 10 10 20 20 00
  18 20 20 30 28 28 10 00 38 20 20 30 08 08 30 00
  08 18 28 28 38 08 08 00 30 08 08 10 08 08 30 00
  30 08 08 10 20 20 38 00 10 30 10 10 10 10 38 00);
  my@files=map{hex$_}qw(00 00 18 04 1c 24 1c 00 20 20 38 24 24 24 38 00
   00 00 18 20 20 24 18 00 04 04 1c 24 24 24 1c 00
   00 00 18 24 3c 20 1c 00 08 14 10 38 10 10 10 00
   00 18 24 24 1c 04 18 00 20 20 38 24 24 24 24 00);
 join(',',@font)eq join(',',@ranks) or die'rank labels must read 8..1';
 join(',',@numbers)eq join(',',@files) or die'file labels must read A..H';
}
if(!($ENV{UI}&&($ENV{TEST_FLIP}||$ENV{TEST_UI}))){
run($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
  '-I',"$repo/simulator/mos6502","$repo/experiments/chess-extra/".($ENV{UI}?'ui_cpu.cpp':$inherited?'inherited_cpu.cpp':'cpu.cpp'),"$repo/simulator/mos6502/mos6502.cpp",'-o',"$tmp/cpu");
my$cpu_result=$ENV{UI}?run("$tmp/cpu","$tmp/chess.bin","$tmp/chess.map"):$inherited?run("$tmp/cpu","$tmp/chess.bin",$ENV{MIXED}||0,$checker?1:0,$style?1:0,$flipped?1:0,$ENV{TEST_FLIP}?1:0):run("$tmp/cpu","$tmp/chess.bin",$short?1:0,$ENV{MIXED}||0);
($ENV{UI}?$cpu_result=~/UI CPU .*: ok\n\z/:$cpu_result eq($inherited?"inherited CPU ok\n":"extra CPU ok\n")) or die'CPU oracle';
}
my@back=(2,3,4,5,6,4,3,2);my@board=(@back,(1)x8,(0)x32,(9)x8,map{$_|8}@back);
my$ui_cursor=$ENV{TEST_UI}?43:27;my$ui_selected=255;my$ui_hidden=0;my$ui_last=$ENV{TEST_UI}?51:255;
if($ENV{TEST_UI}){$board[43]=9;$board[51]=0;}
if(my$mode=$ENV{MIXED}){my$bias=$mode==2?8:0;@board=map{my$r=int($_/8);(1+$r%6)|((((($r+$bias)>>int(($_%8)/2))&1)^($_%2))<<3)}0..63;}
my@x=(28,44,60,78,92,110,124,142);my@stretch=$short?(8,0,1,2,3,4,5,6,7,8):(8,8,0,1,2,3,4,5,6,7,8,8);
@x=(27,45,60,75,91,109,124,139)if$inherited;
@x=(28,44,60,76,92,108,124,140)if$style;
@stretch=(9,9,0,1,2,3,4,5,6,7,8,9)if$piece_rows==9;
@stretch=(9,0,1,2,3,4,5,6,7,8)if$style;
my$pf_bits='11000011110000111100';$pf_bits.=reverse($pf_bits);
my$cell_height=$short?20:24;my$board_height=8*$cell_height;
if($style){
 substr($rgb,(($top+159)*$w+151)*3,3)eq$colors[0] or die'lower-right square must be light';
 substr($rgb,(($top+159)*$w+24)*3,3)eq$colors[1] or die'lower-left square must be dark';
}
my$suppress_marker=0;
sub expected_pixel {
 my($x,$y,$view)=@_;
  my$expected=$colors[0];my$dy=$y-$top;
  $expected=color(0)if$style&&($y<$background_rows[0]||$y>$background_rows[-1]);
  if($inherited&&!$checker){my$bar=$dy>=0&&$dy<192&&$dy%2&&$x<8;
   $expected=$colors[1]if!$bar&&$y>=$field_rows[0]&&$y<=$field_rows[-1]&&substr($pf_bits,int($x/4),1)eq'1';
  }
  if($dy>=0&&$dy<$board_height){my$r=int($dy/$cell_height);my$row=$stretch[int(($dy%$cell_height)/2)];
   if($checker&&$x>=($style?24:8)&&$x<152){my$c=int(($x-24)/16);$c=-1 if$x<24;$expected=$colors[1]if($r+$c)%2==($style?1:0);}
   if($x>=24&&$x<152){my$c=int(($x-24)/16);$expected=$colors[1]if!$inherited&&($r+$c)%2==0;
      if($inherited?(($c%2)==($dy%2)):(($c%2)!=($dy%2))){my$bit=$x-$x[$c];my$square=$r*8+$c;$square=63-$square if$style&&$view;my$p=$board[$square];my$piece_row=$row;
      if($piece_rows==9&&$c%2){my@odd_stretch=$style?(0,1,2,3,4,5,6,7,8,9):(9,0,1,2,3,4,5,6,7,8,9,9);$piece_row=$odd_stretch[int(($dy%$cell_height)/2)];}
         my$cursor=$style&&$square==($ENV{UI}?$ui_cursor:27)&&!($ENV{UI}&&($suppress_marker||$ui_hidden));my$kind=$cursor?7:($p&7);
         $kind=0 if$ENV{UI}&&$ui_hidden&&$square==$ui_selected&&$square!=$ui_cursor;
       my$glyph=$piece_row<$piece_rows?$art[$kind*$piece_rows+$piece_row]:0;
        $glyph|=$piece_row%2?0x22:0x88 if$ENV{UI}&&$square==$ui_last&&$kind!=7&&$piece_row<9;
        my$ink=2+(($p>>3)&1);
        $ink=3 if$ENV{UI}&&$square==$ui_last&&!($p&7); # Scripted last mover is White.
        $ink=4 if$ENV{UI}&&$ui_last!=255&&($square==$ui_last||$square==43);
       my$tint=$ENV{UI}&&$ui_selected==51&&$ui_cursor==43?5:4;
       $expected=$colors[$cursor?$tint:$ink]if$bit>=0&&$bit<8&&($glyph&(128>>$bit));}
  }
   my$label=12;
    my$label_rank=$style&&$view?7-$r:$r;
    if(($dy%2)==($inherited?1:0)&&$x>=$label&&$x<$label+8&&$row<8&&($font[$label_rank*8+$row]&(128>>($x-$label)))){$expected=$colors[4];}
 }
 if($short&&$dy>=160&&$dy<180&&$x>=24&&$x<152){my$c=int(($x-24)/16);my$bit=$x-$x[$c];my$row=$stretch[int(($dy-160)/2)];
    if($style){my@footer=$c%2?(9,0,1,2,3,4,5,6,9,9):(9,9,0,1,2,3,4,5,6,9);$row=$footer[int(($dy-160)/2)];}
    my$label_file=$style&&$view?7-$c:$c;
    $expected=$colors[4]if($style?($c%2)==($dy%2):($c%2)!=($dy%2))&&$row<8&&$bit>=0&&$bit<8&&($numbers[$label_file*8+$row]&(128>>$bit));
 }
 return$expected;
}
my@final_ui_pixels;
if($ENV{TEST_UI}){
 for my$hidden(0,1){$ui_hidden=$hidden;my$out='';for my$y(0..$h-1){for my$x(0..159){$out.=expected_pixel($x,$y,$flipped);}}push@final_ui_pixels,$out;}
 $ui_hidden=$rgb eq$final_ui_pixels[0]?0:1;
}
for my$y(0..$h-1){for my$x(0..159){
  my$expected=expected_pixel($x,$y,$flipped);my$actual=substr($rgb,($y*$w+$x)*3,3);$actual eq$expected or die"pixel $x,$y dy=".($y-$top)." got ".unpack('H*',$actual).' expected '.unpack('H*',$expected)."\n";
}}
for my$frame($capture+1,$capture+2){my($nw,$nh,$next)=decode_rgb(sprintf("$tmp/frame_%08d.png",$frame));$nw==$w&&$nh==$h&&($ENV{TEST_UI}?($next eq$final_ui_pixels[0]||$next eq$final_ui_pixels[1]):$next eq$rgb) or die'unexpected flicker';}
my(@ui_states,$ui_stage);$ui_stage=0;
if($ENV{TEST_UI}){
  my%tia;@tia{@colors}=map{chr$_}(0xf8,0xd4,0,0x0e,0x46,0xc6);
  for my$state([35,255,0,0],[51,51,0,0],[51,51,0,1],[51,51,0,0],[43,51,0,0],[43,51,0,1],[43,255,1,0]){
   my($cursor,$selected,$moved,$hidden)=@$state;$ui_cursor=$cursor;$ui_selected=$selected;$ui_hidden=$hidden;$ui_last=$moved?51:255;$board[43]=$moved?9:0;$board[51]=$moved?0:9;
  my$out='';for my$y(0..$h-1){for my$x(0..159){$out.=$tia{expected_pixel($x,$y,0)};}}push@ui_states,$out;
 }
}
my@raw=glob("$tmp/rawstream-*/capture.raw");@raw==1 or die'raw capture count';open my$f,'<:raw',$raw[0]or die$!;my($last,$checked);
my(@view_pixels,@bare_pixels,@segments,@blank_runs,@wait_pixels);my($blank,$last_level)=(0,-1);
if($ENV{TEST_FLIP}){
  my%tia;@tia{@colors}=map{chr$_}(0xf8,0xd4,0,0x0e,0x46,0xc6);
 for my$view(0,1){my$out='';for my$y(0..$h-1){for my$x(0..159){$out.=$tia{expected_pixel($x,$y,$view)};}}push@view_pixels,$out;}
 if($ENV{UI}){local$ENV{UI}=1;$suppress_marker=1;for my$view(0,1){my$out='';for my$y(0..$h-1){for my$x(0..159){$out.=$tia{expected_pixel($x,$y,$view)};}}push@bare_pixels,$out;}$suppress_marker=0;}
 my$font_source=load("$repo/libraries/vcs/fonts/big_ascii.c26");my%glyph;
 for my$c(split//,' PLEASEWAIT'){next if exists$glyph{$c};my$code=sprintf('%02X',ord$c);
  $font_source=~m{// 0x\Q$code\E .*?VCS_FONT_GLYPH\((.*?)\)}s or die'wait oracle font';
  my@rows=$1=~/0b([.X]{8})/g;@rows==16 or die'wait oracle height';$glyph{$c}=\@rows;
 }
 my$base="\0"x($w*$h);
 for my$line(0,1){my$text=$line?' WAIT ':'PLEASE';for my$i(0..5){my$g=$glyph{substr($text,$i,1)};
  for my$y(0..15){for my$x(0..7){substr($base,(73+$line*16+$y)*$w+36+$i*16+$x,1)=chr(0x0e)if substr($g->[$y],$x,1)eq'X';}}
 }}
 for my$level(0..16){my$p=$base;for my$y(111..118){for my$x(0..$level*4-1){substr($p,$y*$w+16+$x,1)=chr(0x88);substr($p,$y*$w+143-$x,1)=chr(0x88);}}push@wait_pixels,$p;}
}
while(read($f,my$head,8)==8){my($tag,$n)=unpack('a4V',$head);read($f,my$b,$n)==$n or die'short chunk';next unless$tag eq'FRAM';my($clock,$frame,$lines)=unpack('Q<Vv',$b);if($frame>=2&&$frame<=$capture+3){$lines==262 or die"frame $frame: $lines lines";!defined($last)||$clock-$last==262*76 or die'period';$last=$clock;$checked++;
 if($ENV{TEST_UI}&&$ui_stage<@ui_states){my(undef,undef,undef,$crop,$rw,$rh)=unpack('Q<Vvvvv',$b);$crop==23&&$rw==$w&&$rh==$h or die'UI raster geometry';my$p=substr($b,20,$rw*$rh);$ui_stage++ if$p eq$ui_states[$ui_stage];}
 if($ENV{TEST_FLIP}){my(undef,undef,undef,$crop,$rw,$rh)=unpack('Q<Vvvvv',$b);$crop==23&&$rw==$w&&$rh==$h or die'view raster geometry';my$p=substr($b,20,$rw*$rh);
   if(index($p,chr(0xd4))>=0){my$view=($p eq$view_pixels[0]||($ENV{UI}&&$p eq$bare_pixels[0]))?0:($p eq$view_pixels[1]||($ENV{UI}&&$p eq$bare_pixels[1]))?1:die"partial/incorrect board during flip at frame $frame";
    if(!@segments||$segments[-1]!=$view){push@segments,$view;if($blank){$ENV{UI}||$last_level>=15 or die'wait progress did not approach completion';push@blank_runs,$blank;$blank=0;$last_level=-1;}}
  }elsif(@segments){my$count=()=$p=~/\x88/g;my$level=$count/64;$level==int($level)&&$level<=16 or die'invalid wait progress';
   $p eq$wait_pixels[$level] or die"incorrect PLEASE WAIT/progress pixels at frame $frame";
   $level>=$last_level or die'wait progress moved backwards';$last_level=$level;
    $blank++;$blank<=($ENV{UI}?24:360) or die'view refresh exceeded its frame budget';}
 }
}}
close$f;$checked==$capture+2 or die'missing frames';unlink($raw[0])or die$!;
$ui_stage==7 or die'missing exact red-X / piece / selection flash states' if$ENV{TEST_UI};
if($ENV{TEST_FLIP}){
 join(',',@segments)eq join(',',$flipped,1-$flipped,$flipped)&&@blank_runs==2 or die'missing bidirectional view transitions';
 open my$v,'>',"$tmp/view_transitions.txt"or die$!;print{$v}"views: ",join(',',@segments),"\nwait-screen frames: ",join(',',@blank_runs),"\n";close$v or die$!;
}
print($style?'inherited checkerboard + 8..1 + A..H':$checker?'inherited checkerboard + H..A':$inherited?'inherited static-reference board + H..A':'extra board + H..A');
print($short&&!$style?' + 1..8':'');print" pixels, stable frames, startup/board timing: ok\n";
