#!/usr/bin/perl
# This file is covered under CC0-1.0. See examples/LICENSE.txt.
# Convert the supplied 48x96 monochrome PNG to six page-safe sprite strips.
use strict;
use warnings;
use Compress::Zlib qw(uncompress);
my($input,$output)=@ARGV;
defined$output or die "usage: $0 INPUT.png OUTPUT.c26\n";
open my$in,'<:raw',$input or die$!;local$/;my$png=<$in>;close$in;
substr($png,0,8) eq "\x89PNG\r\n\x1a\n" or die 'PNG signature';
my($data,$header)=('','');
for(my$p=8;$p<length$png;) {
   my$n=unpack('N',substr($png,$p,4));my$t=substr($png,$p+4,4);
   my$b=substr($png,$p+8,$n);length($b)==$n or die 'short PNG chunk';
   $header=$b if$t eq'IHDR';$data.=$b if$t eq'IDAT';$p+=$n+12;
}
my($w,$h,$depth,$color,$compression,$filter,$interlace)=unpack('NNCCCCC',$header);
$w==48&&$h==96&&$depth==1&&$color==0&&!$compression&&!$filter&&!$interlace
   or die 'expected noninterlaced 48x96 1-bit grayscale PNG';
my$raw=uncompress($data);defined$raw&&length($raw)==96*7 or die 'PNG inflate';
my@planes=map{[]}0..5;my@previous=(0)x6;
for my$y(0..95) {
   my($type,@bytes)=unpack('C7',substr($raw,$y*7,7));$type<=4 or die 'PNG filter';
   for my$x(0..5) {
      my$a=$x?$bytes[$x-1]:0;my$b=$previous[$x];my$c=$x?$previous[$x-1]:0;
      my$p=$a+$b-$c;my($pa,$pb,$pc)=map{abs($p-$_)}($a,$b,$c);
      my$predict=$pa<=$pb&&$pa<=$pc?$a:$pb<=$pc?$b:$c;
      $bytes[$x]=($bytes[$x]+(0,$a,$b,int(($a+$b)/2),$predict)[$type])&255;
      push@{$planes[$x]},$bytes[$x];
   }
   @previous=@bytes;
}
# Append five small caption rows to the existing page-safe strips. Each
# strip still fits in one page, so neither drawing loop gains page crosses.
# LOADING caption glyphs, top to bottom. X = ink, . = transparent.
# Each glyph uses its widest row; keep one blank column between letters and
# center the complete caption within 48 pixels as the artwork changes.
# Strings keep the visual C26 bitmap notation readable in this Perl generator.
my%font=(
   L=>[
      '0b....X...',
      '0b....X...',
      '0b....X...',
      '0b....X...',
      '0b....XXXX',
   ],
   O=>[
      '0b.....XX.',
      '0b....X..X',
      '0b....X..X',
      '0b....X..X',
      '0b.....XX.',
   ],
   A=>[
      '0b.....XX.',
      '0b....X..X',
      '0b....XXXX',
      '0b....X..X',
      '0b....X..X',
   ],
   D=>[
      '0b....XXX.',
      '0b....X..X',
      '0b....X..X',
      '0b....X..X',
      '0b....XXX.',
   ],
   I=>[
      '0b.....XXX',
      '0b......X.',
      '0b......X.',
      '0b......X.',
      '0b.....XXX',
   ],
   N=>[
      '0b...X...X',
      '0b...XX..X',
      '0b...X.X.X',
      '0b...X..XX',
      '0b...X...X',
   ],
   G=>[
      '0b.....XXX',
      '0b....X...',
      '0b....X.XX',
      '0b....X..X',
      '0b.....XX.',
   ],
);
for my$rows(values%font){for(@$rows){tr/.X/01/;$_=oct($_);}}
my%width;
for my$letter(keys%font){
   my$extent=0;$extent|=$_ for @{$font{$letter}};
   $width{$letter}=length(sprintf('%b',$extent));
}
my@caption=split//,'LOADING';
my$caption_width=@caption-1;$caption_width+=$width{$_} for @caption;
$caption_width<=48 or die 'LOADING caption exceeds 48 pixels';
my$left=int((48-$caption_width)/2);
for my$y(0..4){
   my$bits='0'x$left;
   $bits.=join('0',map{sprintf('%0*b',$width{$_},$font{$_}[$y])}@caption);
   $bits.='0'x(48-length$bits);
   for my$i(0..5){push@{$planes[$i]},oct('0b'.substr($bits,$i*8,8));}
}
open my$out,'>',$output or die$!;
print{$out}"// Generated from splash.png by make_splash.pl; do not edit.\n";
print{$out}"// This file is covered under CC0-1.0. See examples/LICENSE.txt.\n";
print{$out}"// X = ink, . = transparent; each strip is eight pixels wide, rows top to bottom.\n";
for my$i(0..5) {
   print{$out}"// Strip $i: splash columns ".($i*8)."..".($i*8+7).", followed by LOADING caption.\n";
   print{$out}"bank1 page const uint8_t splash_bitmap_$i\[101\] := {\n";
   for my$y(0..100){
      my$bits=sprintf('%08b',$planes[$i][$y]);$bits=~tr/01/.X/;
      my$label=$y<96?"Splash row $y":"LOADING row ".($y-96);
      print{$out}"   0b$bits, // $label\n";
   }
   print{$out}"};\n";
}
close$out or die$!;
