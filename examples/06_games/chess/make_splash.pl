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
my%font=(L=>[4,4,4,4,7],O=>[7,5,5,5,7],A=>[6,9,15,9,9],
         D=>[6,5,5,5,6],I=>[7,2,2,2,7],N=>[17,25,21,19,17],G=>[7,4,5,5,7]);
for my$y(0..4){
   my$bits='0'x9;
   $bits.=join('0',map{sprintf('%0*b',$_ eq'N'?5:$_ eq'A'?4:3,$font{$_}[$y])}split//,'LOADING');
   $bits.='0'x9;
   for my$i(0..5){push@{$planes[$i]},oct('0b'.substr($bits,$i*8,8));}
}
open my$out,'>',$output or die$!;
print{$out}"// Generated from splash.png by make_splash.pl; do not edit.\n";
print{$out}"// This file is covered under CC0-1.0. See examples/LICENSE.txt.\n";
for my$i(0..5) {
   print{$out}"bank1 page const uint8_t splash_bitmap_$i\[101\] := {\n";
   my@bytes=@{$planes[$i]};while(@bytes){print{$out}'   '.join(',',map{sprintf('0x%02x',$_)}splice(@bytes,0,16)).",\n";}
   print{$out}"};\n";
}
close$out or die$!;
