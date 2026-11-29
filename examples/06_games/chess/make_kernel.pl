#!/usr/bin/perl
# This file is covered under CC0-1.0. See examples/LICENSE.txt.
# CC0-1.0. Generate the accepted 76-cycle, nine-louvre independent-color kernel.
use strict;use warnings;
use FindBin;
my($output)=@ARGV;@ARGV==1 or die"usage: $0 OUTPUT\n";
open my$layout,'<',"$FindBin::Bin/ram_layout.c26" or die"RAM layout: $!";
my$layout_text=do{local$/;<$layout>};close$layout;
$layout_text=~/\bCHESS_RAM_WRITE = \$([0-9a-f]+);?\s*$/mi or die'RAM write-port base';
my$write_base=hex$1;
$layout_text=~/\bCHESS_RAM_READ = \$([0-9a-f]+);?\s*$/mi or die'RAM read-port base';
my$read_base=hex$1;
 # Generate assembler instructions, not a hand-encoded byte stream. Track sizes
 # only to construct the operand-patching tables; the assembler owns encoding.
 my(@code,@glyph,@color,@edge);my($c,$pc)=(0,0);
 my$emit=sub{my($instruction,$size,$cycles)=@_;push@code,"      $instruction\n";$pc+=$size;$c+=$cycles;};
 my$ld=sub{my($op,$v)=@_;$emit->("$op #$v",2,2);};
 my$st=sub{my($op,$reg,$abs)=@_;my$mode=$abs?'a':'z';$emit->("$op.$mode $reg",$abs?3:2,$abs?4:3);};
 my$g=sub{my($col,$op)=@_;$op//='lda';$glyph[$col]=$pc+1;$ld->($op,0);};
 my$p=sub{my($col,$op)=@_;$op//='lda';$color[$col]=$pc+1;$ld->($op,0);};
  # Keep the accepted RESP phases, but prefetch d's glyph in X and NUSIZ=4
  # across the even/odd boundary. This frees the odd line's late PF0 window.
  # Margin ink lasts through cycle 28 for the four-pixel level digit;
  # the bitmap changes at 31, before file b, with unchanged RESP phases.
  # SAX clears PF0's displayed high nibble: A has only edge/bank bits there,
  # while file d's right-shifted seven-bit artwork is below 64. Keep its cycle.
  $c=0;$emit->('nop',1,2);$p->(2,'ldy');$g->(3,'ldx');
   push@code,"      ; Unofficial NMOS SAX stores A & X; -Wa,--illegals is required.\n";
  $st->('SAX','PF0',0);
  $g->(0);$st->('sta','GRP0',0);$p->(0);$st->('sta','COLUP0',0);
 $g->(2);$st->('sta','GRP1',0);$st->('sty','COLUP1',0);
 $c==27 or die'independent even RESP0';$st->('sta','RESP0',0);
  $g->(4);$st->('sta','GRP0',0);$p->(4);$st->('sta','RESP1',1);$st->('sta','COLUP0',0);
  $c==44 or die'even RESP1/palette phase';
  $p->(6);$g->(6,'ldy');$st->('sty','GRP1',0);$st->('sta','COLUP1',0);
 $ld->('lda',6);$st->('sta','NUSIZ0',0);
  push@edge,$pc+1;$ld->('lda',0);$st->('sta','PF0',0);$st->('sta','RESP0',0);
  $c==67 or die'even cleanup RESP0 phase';
   $g->(8);$st->('sta','GRP0',0);$p->(3,'ldy');$ld->('lda',4);
 $c==76 or die"independent even line $c";
  $c=0;$st->('sta','PF0',0);$st->('sty','COLUP1',0);
  $p->(8,'ldy');$st->('sty','COLUP0',0);$g->(1,'ldy');$st->('stx','GRP1',0);
  # INC writes RESP1 twice. Its final strobe has exactly the old NOP+STA phase.
  $p->(1,'ldx');$emit->('inc.a IR_RESP1_STROBE',3,6);
  $c==24 or die'odd first RESP1 phase';
  $st->('stx','COLUP0',1);$c==28 or die'margin ink handoff';
  $st->('sty','GRP0',0);$c==31 or die'file b bitmap handoff';
  $g->(5,'ldx');$st->('sta','RESP0',0);
  $c==36 or die'odd first RESP0 phase';
  $st->('sta','NUSIZ0',0);$p->(5);$g->(7,'ldy');$st->('sta','RESP1',0);
  $c==46 or die'odd second RESP1 phase';
  $st->('stx','GRP0',0);$st->('sta','COLUP0',0);
  push@edge,$pc+1;$ld->('lda',0);$p->(7,'ldx');$st->('sty','GRP1',0);$st->('sta','RESP0',0);
  $c==62 or die'odd cleanup RESP0 phase';
  $st->('sta','PF0',0);$c==65 or die'odd reflected PF0 deadline';
  $st->('stx','COLUP1',0);$c==68 or die'file h color deadline';
  $emit->('inc.z IR_RESP1_STROBE',2,5);
 my$end=$pc;$end==112 or die'row endpoint patch offset';
 $emit->('bit.z $40',2,3);$c==76 or die'independent odd line';
 my$stride=$pc;$stride==114 or die"independent stride $stride";
  # Drop the first NOP, use PHA for two BIT pads, and end in JMP:
  # 9*114 - 1 - 2 + 1 = 1024. JMP avoids RTS fetching the write port at $1400.
 # Base -1 keeps all patch offsets relative to the shared row's omitted NOP.
 # Startup still copies four/five rows in separate bounded phases, but both
 # halves now occupy the same linker-allocated RAM bank without a transition.
  my@base=map{$_*$stride-1-($_>6?$_-6:0)}0..8;
 my$data='enum chess_ram_window { CHESS_RAM_READ_HIGH := '.($read_base>>8)." };\n";
 $data.="// TIA bindings select the \$40 write mirror; .z/.a preserve widths and phases.\n";
 $data.="bank2 void ir_templates(void) {\n".
        "   // RESP1's \$51 mirror: reads return open bus; BOTH INC writes strobe it.\n".
        "   // Use a hardware equate, not the write-only C RESP1 object, for this RMW.\n".
        "   asm {\n      IR_RESP1_STROBE = \$51\n      ir_row:\n      .export ir_row\n".join('',@code).
          "      ir_return:\n      jmp ir_next\n   }\n}\n";
 $data.='bank7 const uint8_t ir_lo[9] := {'.join(',',map{$_&255}@base)."};\n";
 $data.='bank7 const uint8_t ir_hi[9] := {'.join(',',map{($write_base+$_)>>8}@base)."};\n";
 $data.="bank7 const uint8_t ir_first[4] := {0,4,0,4};\n";
 $data.="bank7 const uint8_t ir_count[4] := {4,5,4,5};\n";
 $data.='bank5 const uint8_t ir_glyph[9] := {'.join(',',@glyph)."};\n";
 $data.='bank5 const uint8_t ir_color[9] := {'.join(',',map{defined$_?$_:0}@color)."};\n";
 $data.='bank7 const uint8_t ir_edge[2] := {'.join(',',@edge)."};\n";
open my$f,'>',$output or die$!;print$f "// This file is covered under CC0-1.0. See examples/LICENSE.txt.\n",$data;close$f or die$!;
