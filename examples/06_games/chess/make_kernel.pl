#!/usr/bin/perl
# This file is covered under CC0-1.0. See examples/LICENSE.txt.
# CC0-1.0. Generate the accepted 76-cycle, nine-louvre independent-color kernel.
use strict;use warnings;
my($output,$return)=@ARGV;defined$output or die"usage: $0 OUTPUT [RETURN_ADDRESS]\n";
$return//=0x1800;
 my(@code,@glyph,@color,@edge);my$c;
 my$emit=sub{push@code,@_};
 my$ld=sub{my($op,$v)=@_;$emit->($op,$v);$c+=2;};
 my$st=sub{my($op,$reg,$abs)=@_;$emit->($op+($abs?8:0),0x40+$reg);$emit->(0)if$abs;$c+=$abs?4:3;};
 my$g=sub{my($col,$op)=@_;$op//=0xa9;$glyph[$col]=@code+1;$ld->($op,0);};
 my$p=sub{my($col,$op)=@_;$color[$col]=@code+1;$ld->($op,0);};
 # Same RESP/NUSIZ schedule as the centered diagnostic. The margin GRP
  # store is one cycle shorter, paying for d's immediate color plus a NOP.
 $c=0;$ld->(0xa9,0);$p->(2,0xa0);$emit->(0xea);$c+=2;
 $st->(0x85,13,0);$p->(0,0xa2);
 $g->(0);$st->(0x85,27,0);$st->(0x86,6,0);
 $g->(2);$st->(0x85,28,0);$st->(0x84,7,0);
 $c==27 or die'independent even RESP0';$st->(0x85,16,0);
 $g->(4,0xa2);$st->(0x86,27,0);$p->(4,0xa9);$st->(0x85,17,1);$st->(0x85,6,0);
 $p->(6,0xa2);$g->(6,0xa0);$st->(0x84,28,0);$st->(0x86,7,0);
 $ld->(0xa9,6);$st->(0x85,4,0);
 push@edge,@code+1;$ld->(0xa9,0);$st->(0x85,13,0);$st->(0x85,16,0);
  $g->(8);$st->(0x85,27,0);$p->(3,0xa0);$emit->(0xea);$c+=2;
 $c==76 or die"independent even line $c";
 $c=0;$st->(0x85,13,0);$g->(3);$st->(0x85,28,0);$st->(0x84,7,0);
 $p->(8,0xa9);$st->(0x85,6,0);$g->(1);$p->(1,0xa0);$st->(0x85,17,1);
 $p->(5,0xa2);$st->(0x84,6,0);$st->(0x85,27,0);$st->(0x85,16,1);
 $ld->(0xa9,4);$st->(0x85,4,0);$p->(7,0xa0);$st->(0x85,17,0);
 $g->(5);$st->(0x85,27,0);$st->(0x86,6,0);
 $g->(7);$st->(0x85,28,0);$st->(0x85,16,0);$st->(0x84,7,0);
 push@edge,@code+1;$ld->(0xa9,0);$st->(0x85,13,0);$st->(0x85,17,0);
 my$end=@code;$emit->(0x24,0x40);$c+=3;$c==76 or die'independent odd line';
 my$stride=@code;$stride==117 or die"independent stride $stride";
 my@even=(0);for(0..3){push@even,@code;} # entry at $1001
 splice@even,1+3*$stride+$end,2,0x85,0x3e; # same 3-cycle budget; switch inline
 push@even,0x4c,'<ir_next','>ir_next';
 my@odd;for(0..3){push@odd,@code;}
 splice@odd,3*$stride+$end,2,0x4c,'<ir_next','>ir_next';
 @odd==469 or die'independent rotated boundary';
 push@odd,@code;splice@odd,469+$end,2,0x4c,0,0x10;
 @even==472&&@odd==587 or die'independent templates';
 my@banks=(16,1,17,3,0,5,2,7,4,9,6,11,8,13,10,14,12,15);
 my@base=(1,118,235,352,469,0,117,234,351);
 my$bytes=sub{my@b=@_;my$t='';while(@b){$t.='asm .byte '.join(',',splice(@b,0,16)).";\n";}return$t;};
 my$data='';
 $data.="bank2 void ir_templates(void) {\nasm ir_even:;asm .export ir_even;\n".$bytes->(@even)."asm ir_odd:;asm .export ir_odd;\n".$bytes->(@odd)."}\n";
 $data.='bank7 const uint8_t ir_banks[18] := {'.join(',',@banks)."};\n";
 $data.='bank7 const uint8_t ir_lo[9] := {'.join(',',map{$_&255}@base)."};\n";
 $data.='bank7 const uint8_t ir_hi[9] := {'.join(',',map{0x14+($_>>8)}@base)."};\n";
 $data.='bank7 const uint8_t ir_glyph[9] := {'.join(',',@glyph)."};\n";
 $data.='bank7 const uint8_t ir_color[9] := {'.join(',',map{defined$_?$_:0}@color)."};\n";
 $data.='bank7 const uint8_t ir_edge[2] := {'.join(',',@edge)."};\n";
$data=~s/<ir_next/$return&255/ge;$data=~s/>ir_next/$return>>8/ge;
open my$f,'>',$output or die$!;print$f "// This file is covered under CC0-1.0. See examples/LICENSE.txt.\n",$data;close$f or die$!;
