#!/usr/bin/perl
# CC0-1.0. Native pixels/timing for the nine-row independent-color UI.
use strict;use warnings;use Cwd qw(abs_path);use JSON::PP;use Compress::Zlib qw(compress crc32 uncompress);
my($repo,$out)=@ARGV;$repo=abs_path($repo);$out=abs_path($out);
if(!defined$ENV{TEST_TIA_TYPE}&&!defined$ENV{TEST_LEVEL}&&!$ENV{TEST_LOUVRE}&&!$ENV{TEST_GAME}&&!$ENV{TEST_END}&&!$ENV{TEST_UI}&&!$ENV{TEST_FLIP}&&!$ENV{TEST_ACCENTS}&&!$ENV{TEST_SPECIAL}&&!$ENV{TEST_RESET}&&!$ENV{TEST_PROMOTION}&&!$ENV{TEST_HOVER}&&!$ENV{FLIPPED}){
 system($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
  '-I',"$repo/simulator/mos6502","$repo/test/chess/ui_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$out/cpu")==0 or die'CPU checker compile';
 system("$out/cpu","$out/vcs_chess.3e.bin","$out/chess.map")==0 or die'CPU integration check';
}
require "$repo/test/stella_test_lib.pl";
sub load{open my$f,'<:raw',$_[0]or die$!;local$/;return<$f>}
my$layout=load("$out/chess.map");my$rom_bytes=load("$out/vcs_chess.3e.bin");
for my$object(['ui_art',72]){
 my($name,$size)=@$object;my%copy;
 while($layout=~/^\s+region=bank(\d+)\s+bank=bank\d+\s+load=\$([0-9A-Fa-f]+)\s+size=\$[0-9A-Fa-f]+\s+layout=RODATA\.bank\d+\.__vcsc_object\$\Q$name\E\s*$/mg){
  $copy{$1}=substr($rom_bytes,$1*2048+(hex($2)&2047),$size);
 }
 keys(%copy)==2&&exists$copy{0}&&exists$copy{5}&&$copy{0}eq$copy{5}or die"$name must have identical physical copies in banks 0 and 5";
}
print"Replicated artwork: one definition, matching bank-0/bank-5 ROM copies: ok\n";
sub run{open my$f,'-|',@_ or die$!;local$/;my$s=<$f>//'';close$f or die"@_ failed\n$s";return$s}
sub exe{my$n=shift;for(split/:/,$ENV{PATH}//''){return abs_path("$_/$n")if-x"$_/$n"}die"missing $n"}
my$stella=exe($ENV{VCSC_STELLA}||$ENV{STELLA}||'stella');my$xvfb=exe($ENV{VCSC_XVFB}||$ENV{XVFB}||'Xvfb');
my(undef,$display)=vcsc_reserve_x_display(940,40);my$pid=fork();defined$pid or die$!;
if(!$pid){open STDOUT,'>',"$out/xvfb.log"or die$!;open STDERR,'>&STDOUT';exec$xvfb,$display,'-ac','-screen','0','1024x768x24';die$!}
END{local$?;if($pid){kill'TERM',$pid;waitpid($pid,0)}}
vcsc_xvfb_assert_ready($display,$pid);
local$ENV{DISPLAY}=$display;local$ENV{SDL_VIDEODRIVER}='x11';local$ENV{SDL_AUDIODRIVER}='dummy';local$ENV{VCSC_KEEP_RAWSTREAM}=1;
my$helper=load("$repo/test/stella_png_sequence.pl");$helper=~s/\n\@ARGV>=2.*\z//s or die'PNG helper';eval$helper;die$@if$@;
my$capture_frame=$ENV{TEST_GAME}?($ENV{TEST_END}?12000:$ENV{TEST_UI}?40000:20000):1000;
my$tia=$ENV{TEST_TIA_TYPE}//'standard';
$tia=~/\A(?:standard|koolaidman|cosmicark|flashmenu|pesco|quickstep|matchie|indy500|heman)\z/ or die'unknown TIA profile';
local$ENV{VCSC_RAWSTREAM_TIMEOUT}=$ENV{TEST_GAME}?180:60;
local$ENV{VCSC_RAWSTREAM_MAX_BYTES}=$ENV{TEST_GAME}?2147483648:536870912;
run(vcsc_stella_capture_launcher($repo,$stella),vcsc_stella_palette_args($repo,"$out/user"),
 '-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0','-dev.bankrandom','0','-dev.ramrandom','0',
  '-dev.settings','1','-dev.tia.type',$tia,'-dev.tv.jitter','0',
  '-dev.cpurandom','0','-dev.tiarandom','0','-dev.hsrandom','0','-dev.tiadriven','0','-video','software',
 '-turbo','1','-audio.enabled','0','-bs','3E','-tv',$ENV{FLIPPED}?'bw':'color','-exitlauncher','0','-confirmexit','0','-userdir',"$out/user",
 '--capture-frames',join(',',map{$capture_frame+$_}0..2),'--capture-dir',$out,"$out/vcs_chess.3e.bin");
my$pal=load("$repo/test/fixtures/stella/stella.pal");
sub color{my$i=shift;my($r,$g,$b)=unpack('C3',substr($pal,int($i/2)*3,3));$b=int($b-.001*$r-.001*$g);return pack('C3',map{int(($_/255)**1.1333*256+.5)}($r,$g,$b))}
my($bk,$pf)=map{color($_)}(0xf8,0xd4);
# Nearest Stella 7.0 standard NTSC color to RGB #2040ff.
my$progress_blue=0x86;
my$progress_pixel=chr($progress_blue);
my%pieces;my$name;for(split/\n/,load("$repo/test/chess/pieces.txt")){
 next if!length;if(/^[a-z]+$/){$name=$_;next}my$b=$_;$b=~tr/.X/01/;push@{$pieces{$name}},oct('0b'.$b)<<1;
}
unshift@{$pieces{pawn}},0;
my@art=([0,0,0,0,0,0,0,0,0],map{$pieces{$_}}qw(pawn rook knight bishop queen king));
my@back=(2,3,4,5,6,4,3,2);my@board=(@back,(1)x8,(0)x32,(9)x8,map{$_|8}@back);
my$cursor_square=27;
my$completed_depth;
my$checker_dir=$ENV{VCSC_CHESS_CHECKER_DIR}//$out;
sub computer_move{
 my($black,$rights,$ep)=@_;
  if(!-x"$checker_dir/search-oracle"){
  system($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
    '-I',"$repo/simulator/mos6502","$repo/test/chess/search_oracle.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$checker_dir/search-oracle")==0 or die'host search oracle compile';
 }
  if(!defined$completed_depth){
   if(!-x"$checker_dir/native-search-cpu"){
    system($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
     '-I',"$repo/simulator/mos6502","$repo/test/chess/native_search_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$checker_dir/native-search-cpu")==0 or die'native search depth witness compile';
   }
   $completed_depth=run("$checker_dir/native-search-cpu","$out/vcs_chess.3e.bin","$out/chess.map",$ENV{FLIPPED}?1:0);
   $completed_depth=~/\A([0-6])\s*\z/ or die'native completed depth';$completed_depth=$1;
  }
  my$result=run("$checker_dir/search-oracle",join('',map{sprintf('%x',$_)}@board),$black,$rights,$ep,$completed_depth);
 $result=~/\A(\d+) (\d+)\s*\z/ or die'host search result';my($from,$to)=($1,$2);$from<64 or die'expected computer move';
 my$p=$board[$from];
 if(($p&7)==1){$board[$ep]=0 if!$board[$to]&&($from%8)!=($to%8);$p=($p&8)|5 if$to<8||$to>=56;}
 if(($p&7)==6&&abs($to-$from)==2){$board[$from+($to>$from?3:-4)]=0;$board[int(($from+$to)/2)]=($p&8)|2;}
 $board[$to]=$p;$board[$from]=0;$cursor_square=$from;
 return($from,$to);
}
my($computer_from,$computer_to);
if($ENV{TEST_GAME}&&$ENV{FLIPPED}&&!$ENV{TEST_SPECIAL}&&!$ENV{TEST_END}){($computer_from,$computer_to)=computer_move(0,15,255);}
if($ENV{TEST_HOVER}){$cursor_square=($ENV{FLIPPED}?0:56)+$ENV{TEST_HOVER};}
if($ENV{TEST_UI}){$board[51]=0;$board[43]=9;$cursor_square=51;}
if($ENV{TEST_GAME}&&$ENV{TEST_UI}){($computer_from,$computer_to)=computer_move(1,15,255);}
my$selected_square=255;
my($end_king,$end_from,$end_to,$end_ink);
if($ENV{TEST_END}){
 my$black=$ENV{TEST_END_HUMAN}?($ENV{FLIPPED}?1:0):($ENV{FLIPPED}?0:1);
 @board=(0)x64;$end_king=$black?0:63;$board[$end_king]=$black?6:14;$board[$black?18:45]=$black?14:6;
  $board[$black?($ENV{TEST_END}==2?9:17):($ENV{TEST_END}==2?54:46)]=$black?13:5;
  if($ENV{TEST_END_ORIGIN}){
   if($ENV{TEST_END}==1){@board=(0)x64;$board[$end_king]=$black?6:14;$board[$black?10:53]=$black?14:6;$board[$black?17:46]=$black?12:4;}
   $end_from=$black?($ENV{TEST_END}==1?24:10):($ENV{TEST_END}==1?39:53);
   $end_to=$black?($ENV{TEST_END}==1?17:9):($ENV{TEST_END}==1?46:54);$end_ink=$black?0x8e:0x80;$cursor_square=$end_from;
  }
}
if($ENV{TEST_PROMOTION}){@board=(0)x64;$board[12]=9;$board[52]=1;$selected_square=$ENV{FLIPPED}?52:12;$cursor_square=$ENV{FLIPPED}?60:4;}
if($ENV{TEST_RESET}){$cursor_square=27;}
my($special_from,$special_to);
if($ENV{TEST_SPECIAL}){
 @board=(0)x64;$board[4]=6;$board[60]=14;my$black=$ENV{FLIPPED}?1:0;my$color=$black?0:8;
 if($ENV{TEST_SPECIAL}<=2){$special_from=$black?4:60;my$d=$ENV{TEST_SPECIAL}==1?1:-1;$special_to=$special_from+2*$d;$board[$special_from]=0;$board[$special_to]=$color|6;$board[$special_from+$d]=$color|2;}
 else{$special_from=$black?35:27;$special_to=$special_from+($ENV{TEST_SPECIAL}==3?-1:1)+($black?8:-8);$board[$special_to]=$color|1;}
 $cursor_square=$special_from;
 if($ENV{TEST_GAME}&&$ENV{TEST_SPECIAL}<=2){
  ($computer_from,$computer_to)=computer_move(!$black,$black?12:3,255);
 }
}
if($ENV{TEST_ACCENTS}){@board=(0)x64;$board[4]=6;$board[60]=14;$board[26]=$ENV{FLIPPED}?2:10;$board[31]=$ENV{FLIPPED}?10:2;$cursor_square=28;$selected_square=26;}
my@digits=([qw(2 6 2 2 2 2 7)],[qw(6 1 1 2 4 4 7)],[qw(6 1 1 2 1 1 6)],[qw(1 3 5 5 7 1 1)],
 [qw(7 4 4 6 1 1 6)],[qw(3 4 4 6 5 5 2)],[qw(7 1 1 2 2 4 4)],[qw(2 5 5 2 5 5 2)]);
my@files=([qw(00 00 18 04 1c 24 1c 00)],[qw(20 20 38 24 24 24 38 00)],
 [qw(00 00 18 20 20 24 18 00)],[qw(04 04 1c 24 24 24 1c 00)],
 [qw(00 00 18 24 3c 20 1c 00)],[qw(08 14 10 38 10 10 10 00)],
 [qw(00 18 24 24 1c 04 18 00)],[qw(20 20 38 24 24 24 24 00)]);
my@xart=(0,102,66,24,60,24,66,102,0);my$checked=0;
my@corner_digits=([15,9,9,9,15],[6,6,6,6,6],[15,1,15,8,15],
 [15,1,15,1,15],[9,9,15,1,1],[15,8,15,1,15],[15,8,15,9,15]);
for my$frame($capture_frame..$capture_frame+2){my($w,$h,$rgb)=decode_rgb(sprintf("$out/frame_%08d.png",$frame));$w==160 or die'capture width';
 my($top)=grep{substr($rgb,($_*$w+40)*3,3)eq$pf}0..$h-1;defined$top or die'checkerboard absent';
 my@variants;
 for my$hidden(0,1){my@bad;
 for my$y($top..$top+179){for my$x(0..159){
  my$r=int(($y-$top)/20);my$dy=($y-$top)%20;my$expected=$bk;
  if($r<8&&$x>=24&&$x<152){my$c=int(($x-24)/16);$expected=$pf if($r+$c)%2;}
   my$lead=1;
  if($dy>=$lead&&$dy<$lead+18){my$gy=int(($dy-$lead)/2);my$parity=($dy-$lead)%2;
   for my$c(0..8){next if$c<8&&$c%2!=$parity;next if$c==8&&$parity!=1;
    my$origin=$c==8?10:28+16*$c;my$bit=$x-$origin;next if$bit<0||$bit>=8;
     my($bits,$ink)=(0,0xd4);
     if($r==8){
      if($c<8){$bits=hex($files[$ENV{FLIPPED}?7-$c:$c][$gy]//0) if$gy<8;}
      else{my$level=defined$ENV{TEST_LEVEL}?$ENV{TEST_LEVEL}:1;
       my@rows=(32,32,56,0,map{$_<<2}@{$corner_digits[$level]});
       $bits=($rows[$gy]<<2)&255;$ink=$ENV{TEST_LOUVRE}?0xd4:$progress_blue;
      }
     }
     elsif($c==8){$bits=($digits[$ENV{FLIPPED}?$r:7-$r][$gy]//0)<<5 if$gy<7;}
    else{my$sq=$r*8+$c;$sq=63-$sq if$ENV{FLIPPED};my$p=$board[$sq];$bits=$art[$p&7][$gy];$ink=$p&8?14:0;
       if($ENV{TEST_UI}&&!$ENV{TEST_GAME}&&$sq==43){$ink=0x8e;}
       if($ENV{TEST_ACCENTS}&&$sq==31){$ink=$ENV{FLIPPED}?0x8e:0x80;}
       if($ENV{TEST_SPECIAL}&&!$ENV{TEST_GAME}&&$sq==$special_to){$ink=$ENV{FLIPPED}?0x80:0x8e;}
        if(defined$computer_from&&$sq==$computer_to){$ink=$board[$sq]&8?0x8e:0x80;}
        if(defined$end_to&&$sq==$end_to){$ink=$end_ink;}
        if(defined$end_from&&$sq==$end_from){$bits=$xart[$gy];$ink=$end_ink;$bits&=127 if($c&3)==1;$bits&=254 if($c&3)==0||($c&3)==3;}
       if(!$ENV{TEST_END}&&$sq==$cursor_square&&!$hidden){
        $bits=$xart[$gy];$bits&=127 if($c&3)==1;$bits&=254 if($c&3)==0||($c&3)==3;
          $ink=$ENV{TEST_ACCENTS}?0xc6:0x46;
         if($selected_square==255&&!($p&7)){
          if(defined$computer_from&&$sq==$computer_from){$ink=$board[$computer_to]&8?0x8e:0x80;}
          elsif($ENV{TEST_UI}&&!$ENV{TEST_GAME}&&$sq==51){$ink=0x8e;}
          elsif($ENV{TEST_SPECIAL}&&!$ENV{TEST_GAME}&&$sq==$special_from){$ink=$ENV{FLIPPED}?0x80:0x8e;}
         }
       }
         if($sq==$selected_square){
          my$origin_x=$sq!=$cursor_square||$hidden;
          $bits=$origin_x?$xart[$gy]:$art[$p&7][$gy];$ink=$origin_x?($p&8?0x8e:0x80):0xc6;
          if($origin_x){$bits&=127 if($c&3)==1;$bits&=254 if($c&3)==0||($c&3)==3;}
         }
       if($sq==$cursor_square&&$sq!=$selected_square){
        if($selected_square!=255){$bits=$art[$board[$selected_square]&7][$gy];$ink=0xc6;}
         elsif(!$hidden&&($p&7)&&!!($p&8)!=!!$ENV{FLIPPED}&&(!$ENV{TEST_HOVER}||$ENV{TEST_HOVER}==1)){$ink=0xc6;}
       }
       if($ENV{TEST_PROMOTION}&&$sq==$cursor_square){my@choices=(5,2,4,3);$bits=$art[$choices[$ENV{TEST_PROMOTION}-1]][$gy];$ink=0xc6;}
        if(defined$end_king&&$sq==$end_king){
         $ink=$gy<3?0x46:($p&8?14:0);
         my@king=($ENV{TEST_END}==2?(10,4,10):(14,10,14),24,126,24,24,24,126);
         $bits=$king[$gy];
         $bits&=127 if($c&3)==1;$bits&=254 if($c&3)==0||($c&3)==3;
        }
    }
     if($ENV{TEST_LOUVRE}&&$r<8&&$c<8){my$sq=$r*8+$c;$sq=63-$sq if$ENV{FLIPPED};$bits=60;$ink=((($sq+$gy)&15)<<4)|14;}
     $expected=color($ink) if$bits&(128>>$bit);
   }
  }
  my$actual=substr($rgb,($y*$w+$x)*3,3);
  push@bad,sprintf('x%d y%d rank%d dy%d actual%s expected%s',$x,$y,$r,$dy,unpack('H*',$actual),unpack('H*',$expected))if$actual ne$expected&&@bad<24;
 }}
 push@variants,\@bad;
 }
 if(@{$variants[0]}&&@{$variants[1]}){my$bad=@{$variants[0]}<@{$variants[1]}?$variants[0]:$variants[1];die"independent UI pixels (top $top):\n".join("\n",@$bad)."\n";}
 $checked+=160*180;
}
my@raw=glob("$out/rawstream-*/capture.raw");@raw==1 or die'raw capture count';
open my$f,'<:raw',$raw[0]or die$!;my($last,$frames);$frames=0;
my($splash_level,$splash_steps,$splash_frames,$board_seen)=(0,0,0,0);my%background;
my($solid_frames,$solid_changes,$solid_run,$solid_color,$solid_last,$solid_spans)=(0,0,0,undef,0,0);
# Independently decode the supplied monochrome artwork, not generated strips.
my$png_source=load("$repo/examples/06_games/chess/splash.png");my$compressed='';
substr($png_source,16,13)eq pack('NNCCCCC',48,96,1,0,0,0,0)or die'splash geometry';
for(my$p=8;$p<length$png_source;){my$n=unpack('N',substr($png_source,$p,4));$compressed.=substr($png_source,$p+8,$n)if substr($png_source,$p+4,4)eq'IDAT';$p+=$n+12;}
my$mono=uncompress($compressed);defined$mono&&length($mono)==672 or die'splash inflate';
my@splash_rows=map{substr($mono,$_ * 7,1)eq"\0"or die'splash PNG filter';unpack('B48',substr($mono,$_ * 7+1,6))}0..95;
my@loading_rows=('X... .XX. .XX. XXX. XXX X...X .XXX','X... X..X X..X X..X .X. XX..X X...','X... X..X XXXX X..X .X. X.X.X X.XX','X... X..X X..X X..X .X. X..XX X..X','XXXX .XX. X..X XXX. XXX X...X .XX.');
s/ /./g for@loading_rows;
my%splash_cache;
sub splash_pixels{
 my($height,$progress)=@_;my$key="$height/$progress";return$splash_cache{$key}if exists$splash_cache{$key};my$p="\0"x(160*$height);
 for my$y(0..95){for my$x(0..47){substr($p,($y+58)*160+$x+56,1)=chr(0x0e)if substr($splash_rows[$y],$x,1)eq'1';}}
 for my$y(170..177){for my$i(0..$progress*4-1){substr($p,$y*160+16+$i,1)=$progress_pixel;substr($p,$y*160+143-$i,1)=$progress_pixel;}}
  for my$y(0..4){for my$x(0..33){substr($p,($y+182)*160+$x+63,1)=chr(0x0e)if substr($loading_rows[$y],$x,1)eq'X';}}
 return$splash_cache{$key}=$p;
}
while(read($f,my$header,8)==8){my($tag,$n)=unpack('a4V',$header);read($f,my$b,$n)==$n or die'short raw chunk';next unless$tag eq'FRAM';my($clock,$frame,$lines)=unpack('Q<Vv',$b);next if$frame<2;
 $lines==262 or die"native frame $frame has $lines lines";
 !defined($last)||$clock-$last==262*76 or die"native frame $frame period";$last=$clock;++$frames;
 if(!$board_seen){
  my(undef,undef,undef,undef,$width,$height)=unpack('Q<Vvvvv',$b);
  my$pixels=substr($b,20,$width*$height);
    my$beige=($pixels=~tr/\xf0\xf2\xf4\xf6\xf8\xfa//);
  if($beige>1000){$board_seen=1;$splash_level==16&&$splash_steps==16 or die'splash did not visibly finish before board';}
  else {
   # The splash's only blue playfield pixels are its eight-line mirrored
   # progress bar: one additional cell contributes exactly 64 pixels.
   my$blue=()=$pixels=~/\Q$progress_pixel\E/g;$blue%64==0 or die"malformed native splash bar at frame $frame";
   my$level=$blue/64;
   if($pixels ne splash_pixels($height,$level)){my$expected=splash_pixels($height,$level);my($first)=grep{substr($pixels,$_,1)ne substr($expected,$_,1)}0..length($pixels)-1;die"splash artwork/caption at frame $frame differs at ".($first%160).','.int($first/160);}
   $level>= $splash_level&&$level<= $splash_level+1&&$level<=16 or die"native splash bar retreated/skipped at frame $frame ($splash_level -> $level)";
   ++$splash_steps if$level>$splash_level;$splash_level=$level;++$splash_frames;
  }
  }
   if($board_seen){my$p=ord(substr($b,20+24*160,1));++$background{$p};}
   if($board_seen&&$ENV{TEST_GAME}){
    my(undef,undef,undef,undef,$width,$height)=unpack('Q<Vvvvv',$b);my$pixels=substr($b,20,$width*$height);
     my$solid=substr($pixels,21*160,184*160);my$color=substr($solid,0,1);
     my$is_solid=length($solid)==184*160&&$solid eq$color x(184*160);
     if($is_solid){
      ++$solid_frames;
      if($solid_last==$frame-1){
       if($solid_color ne$color){$solid_run%60==0 or die"thinking color changed early at frame $frame";++$solid_changes;$solid_run=0;}
       }else{$solid_run=0;++$solid_spans;}
      ++$solid_run;$solid_color=$color;$solid_last=$frame;
     }
     my$greens=($pixels=~tr/\xd4//);
     if($width==160&&$greens>5000&&!$is_solid){
     my($top)=grep{ord(substr($pixels,$_ * 160+40,1))==0xd4}0..$height-1;
      defined$top&&$top+180<=$height or die'board geometry';
     for my$row(0..179){
      my$left=ord(substr($pixels,($top+$row)*160,1));my$right=ord(substr($pixels,($top+$row)*160+159,1));
       $left==0xf8&&$left==$right or die"normal board background at frame $frame row $row";
       if($row<160){my$x=int($row/20)%2?24:40;ord(substr($pixels,($top+$row)*160+$x,1))==0xd4 or die'restored board changed dark-green squares';}
     }
    }
   }
}
close$f;$frames>=1000 or die'bounded capture missing frames';
$board_seen&&$splash_frames>100 or die'missing native splash progress coverage';
if($ENV{TEST_GAME}){
 $background{0xf8}or die'normal beige not restored';
   # Both computer search and the human turn-entry availability cache use the
   # same solid screen; all work must finish before normal control resumes.
   if(!$ENV{TEST_END}&&($ENV{FLIPPED}||$ENV{TEST_UI}||$ENV{TEST_SPECIAL})){$solid_frames or die'missing solid thinking screen';}
   if(!$ENV{TEST_END}&&!$ENV{TEST_UI}&&!$ENV{TEST_SPECIAL}){
    my$expected=$ENV{FLIPPED}?1:0;
    $solid_spans==$expected or die"expected $expected opening thinking spans ($solid_spans spans)";
   }
   if($ENV{TEST_UI}&&!$ENV{TEST_END}&&!$ENV{TEST_SPECIAL}){
    my$expected=$ENV{FLIPPED}?2:1;
    $solid_spans==$expected or die"expected $expected uninterrupted move/reply handoffs ($solid_spans spans)";
   }
   if($ENV{FLIPPED}&&!$ENV{TEST_END}&&!$ENV{TEST_SPECIAL}){$solid_changes or die'missing random thinking color changes';}
   print"Native thinking: $solid_frames solid frames, $solid_changes slow color changes, normal board restored: ok\n";
}
print"Native splash progress: $splash_frames frames, all 16 cells in order: ok\n";
sub chunk{my($tag,$data)=@_;return pack('N',length$data).$tag.$data.pack('N',crc32($tag.$data))}
my($w,$h,$rgb)=decode_rgb(sprintf("$out/frame_%08d.png",$capture_frame));my$zoom='';
for my$y(0..$h-1){my$row='';for my$x(0..$w-1){$row.=substr($rgb,($y*$w+$x)*3,3)x4}$zoom.=("\0".$row)x4;}
open my$png,'>:raw',"$out/preview-4x.png"or die$!;
print{$png}"\x89PNG\r\n\x1a\n",chunk('IHDR',pack('NNCCCCC',$w*4,$h*4,8,2,0,0,0)),chunk('IDAT',compress($zoom)),chunk('IEND','');close$png or die$!;
unlink$raw[0]or die$!;
print"independent UI: $checked exact pixels, full nine-row artwork, $frames stable 262-line frames: ok\n";
