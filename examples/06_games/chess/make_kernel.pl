#!/usr/bin/perl
# This file is covered under CC0-1.0. See examples/LICENSE.txt.
# CC0-1.0. Generate the accepted 76-cycle, nine-louvre independent-color kernel.
use strict;use warnings;
use FindBin;
my($output)=@ARGV;@ARGV==1 or die"usage: $0 OUTPUT\n";
open my$layout,'<',"$FindBin::Bin/ram_layout.c26" or die"RAM layout: $!";
my$layout_text=do{local$/;<$layout>};close$layout;
$layout_text=~/asm CHESS_RAM_WRITE = \$([0-9a-f]+);/i or die'RAM write-port base';
my$write_base=hex$1;
$layout_text=~/asm CHESS_RAM_READ = \$([0-9a-f]+);/i or die'RAM read-port base';
my$read_base=hex$1;
 my(@code,@glyph,@color,@edge);my$c;
 my$emit=sub{push@code,@_};
 my$ld=sub{my($op,$v)=@_;$emit->($op,$v);$c+=2;};
 my$st=sub{my($op,$reg,$abs)=@_;$emit->($op+($abs?8:0),0x40+$reg);$emit->(0)if$abs;$c+=$abs?4:3;};
 my$g=sub{my($col,$op)=@_;$op//=0xa9;$glyph[$col]=@code+1;$ld->($op,0);};
  my$p=sub{my($col,$op)=@_;$op//=0xa9;$color[$col]=@code+1;$ld->($op,0);};
  # Keep the accepted RESP phases, but prefetch d's glyph in X and NUSIZ=4
  # across the even/odd boundary. This frees the odd line's late PF0 window.
  # Margin ink lasts through cycle 28 for the four-pixel level digit;
  # the bitmap changes at 31, before file b, with unchanged RESP phases.
  # SAX clears PF0's displayed high nibble: A has only edge/bank bits there,
  # while file d's right-shifted seven-bit artwork is below 64. Keep its cycle.
  $c=0;$emit->(0xea);$c+=2;$p->(2,0xa0);$g->(3,0xa2);
  $st->(0x87,13,0);
  $g->(0);$st->(0x85,27,0);$p->(0);$st->(0x85,6,0);
 $g->(2);$st->(0x85,28,0);$st->(0x84,7,0);
 $c==27 or die'independent even RESP0';$st->(0x85,16,0);
  $g->(4);$st->(0x85,27,0);$p->(4,0xa9);$st->(0x85,17,1);$st->(0x85,6,0);
  $c==44 or die'even RESP1/palette phase';
  $p->(6);$g->(6,0xa0);$st->(0x84,28,0);$st->(0x85,7,0);
 $ld->(0xa9,6);$st->(0x85,4,0);
  push@edge,@code+1;$ld->(0xa9,0);$st->(0x85,13,0);$st->(0x85,16,0);
  $c==67 or die'even cleanup RESP0 phase';
   $g->(8);$st->(0x85,27,0);$p->(3,0xa0);$ld->(0xa9,4);
 $c==76 or die"independent even line $c";
  $c=0;$st->(0x85,13,0);$st->(0x84,7,0);
  $p->(8,0xa0);$st->(0x84,6,0);$g->(1,0xa0);$st->(0x86,28,0);
  # INC writes RESP1 twice. Its final strobe has exactly the old NOP+STA phase.
  $p->(1,0xa2);$emit->(0xee,0x51,0);$c+=6;
  $c==24 or die'odd first RESP1 phase';
  $st->(0x86,6,1);$c==28 or die'margin ink handoff';
  $st->(0x84,27,0);$c==31 or die'file b bitmap handoff';
  $g->(5,0xa2);$st->(0x85,16,0);
  $c==36 or die'odd first RESP0 phase';
  $st->(0x85,4,0);$p->(5);$g->(7,0xa0);$st->(0x85,17,0);
  $c==46 or die'odd second RESP1 phase';
  $st->(0x86,27,0);$st->(0x85,6,0);
  push@edge,@code+1;$ld->(0xa9,0);$p->(7,0xa2);$st->(0x84,28,0);$st->(0x85,16,0);
  $c==62 or die'odd cleanup RESP0 phase';
  $st->(0x85,13,0);$c==65 or die'odd reflected PF0 deadline';
  $st->(0x86,7,0);$c==68 or die'file h color deadline';
  $emit->(0xe6,0x51);$c+=5;
 my$end=@code;$end==112 or die'row endpoint patch offset';
 $emit->(0x24,0x40);$c+=3;$c==76 or die'independent odd line';
 my$stride=@code;$stride==114 or die"independent stride $stride";
  # Drop the first NOP, use PHA for two BIT pads, and end in JMP:
  # 9*114 - 1 - 2 + 1 = 1024. JMP avoids RTS fetching the write port at $1400.
 # Base -1 keeps all patch offsets relative to the shared row's omitted NOP.
 # Startup still copies four/five rows in separate bounded phases, but both
 # halves now occupy the same linker-allocated RAM bank without a transition.
  my@base=map{$_*$stride-1-($_>6?$_-6:0)}0..8;
 my$bytes=sub{my@b=@_;my$t='';while(@b){$t.='asm .byte '.join(',',splice(@b,0,16)).";\n";}return$t;};
 my$data='enum chess_ram_window { CHESS_RAM_READ_HIGH := '.($read_base>>8)." };\n";
 $data.="bank2 void ir_templates(void) {\nasm ir_row:;asm .export ir_row;\n".$bytes->(@code).
         "asm ir_return:;asm .byte \$4c,<ir_next,>ir_next;\n}\n";
 $data.='bank7 const uint8_t ir_lo[9] := {'.join(',',map{$_&255}@base)."};\n";
 $data.='bank7 const uint8_t ir_hi[9] := {'.join(',',map{($write_base+$_)>>8}@base)."};\n";
 $data.="bank7 const uint8_t ir_first[4] := {0,4,0,4};\n";
 $data.="bank7 const uint8_t ir_count[4] := {4,5,4,5};\n";
 $data.='bank5 const uint8_t ir_glyph[9] := {'.join(',',@glyph)."};\n";
 $data.='bank5 const uint8_t ir_color[9] := {'.join(',',map{defined$_?$_:0}@color)."};\n";
 $data.='bank7 const uint8_t ir_edge[2] := {'.join(',',@edge)."};\n";
open my$f,'>',$output or die$!;print$f "// This file is covered under CC0-1.0. See examples/LICENSE.txt.\n",$data;close$f or die$!;
