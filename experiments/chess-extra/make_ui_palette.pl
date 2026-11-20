#!/usr/bin/perl
use strict;use warnings;
sub chess_ui_palette {
 my($a,$stride,$g,$co)=@_;
 my($start,$n1,$n2)=map{$a->{$_}[0]}qw(ui_start_opcode ui_nop1_opcode ui_nop2_opcode);
 my($side,$mid,$field,$reload)=map{$a->{$_}[0]}qw(side_reload_operand mid_reload_operand field_operand reload_operand);
 my$out="bank5 void ui_palette_half(void) {\n";
 $out.=sprintf("asm lda \$%04x;asm sta.z slot;\n",0x1000+5*$stride+1);
 my$write=sub{my($value,@addresses)=@_;$out.="asm lda $value;\n";
  for my$addr(@addresses){for my$row(0..4){$out.=sprintf("asm sta \$%04x;\n",0x1400+$addr+$row*$stride);}}
 };
 my($sequence,@ends)=(0);
 my$begin=sub{my($var,@values)=@_;my$id=++$sequence;push@ends,$id;
  $out.="asm lda.z $var;\n";
  if(!@values){$out.="asm beq.same \@ui_pal_end_$id;\n";}
  else {for my$i(0..$#values){$out.="asm cmp #$values[$i];\n";$out.=$i==$#values?"asm bne \@ui_pal_end_$id;\n":"asm beq.same \@ui_pal_take_$id;\n";}$out.="asm \@ui_pal_take_$id:;\n";}
 };
 my$end=sub{my$id=pop@ends;$out.="asm \@ui_pal_end_$id:;\n";};
 for my$c(0..7){$write->($c<6?"ui_colors + $c":$c==6?'operand':'operand + 1',$co->[$c]);}
 # Undo only the previous cursor's changes, rather than rewriting the entire
 # palette setup. Each case remains a bounded atomic VBLANK update.
 $begin->('slot',0,2);
 $write->('#160',$start,$mid-1);$write->('#14',$start+1,$mid);
 $write->('#70',$co->[4]+1);
 $end->();$begin->('slot',1);$write->('#14',$reload);
 $end->();$begin->('slot',3);$write->('#14',$field);
 $end->();$begin->('slot',4);
 $write->('#169',$g->[4]-1);$write->('#133',$g->[4]+1);
 $write->('#162',$side-1);$write->('#0',$side);$write->('#160',$mid-1);$write->('#14',$mid);
 $end->();$begin->('slot',6);
 $write->('#169',$g->[6]-1);$write->('#133',$g->[6]+1);$write->('#160',$mid-1);$write->('#14',$mid);
 $end->();$begin->('slot',5,7);
 $write->('#160',$reload-1);$write->('#14',$reload,$n2+1);$write->('#162',$n1);$write->('#0',$n1+1);
 for my$v([14,$start+1],[70,$co->[4]+1],[160,$mid-1],[14,$mid]){$out.=sprintf("asm lda #%d;asm sta \$%04x;\n",$v->[0],0x1400+$v->[1]);}
 $end->();$begin->('ui_mode',0,2);
 $write->('#70',$start+1);
 $begin->('next_rank');$write->('#162',$start);$end->();
 $write->('#160',$co->[4]);$write->('#14',$co->[4]+1);
 $write->('ui_colors + 4',$co->[4]+2);$write->('#70',$co->[4]+3);
 $end->();$begin->('ui_mode',1);$write->('#70',$reload);
 $end->();$begin->('ui_mode',3);$write->('#70',$field);
 $end->();$begin->('ui_mode',4);
 $write->('#162',$g->[4]-1,$mid-1);$write->('#134',$g->[4]+1);
 $write->('#169',$side-1);$write->('#70',$side);$write->('#0',$mid);
 $end->();$begin->('ui_mode',6);
 $write->('#169',$mid-1);$write->('#70',$mid);$write->('#160',$g->[6]-1);$write->('#132',$g->[6]+1);
 $end->();$begin->('ui_mode',5,7);
 $write->('#162',$reload-1);$write->('next_rank',$reload);
 $write->('#160',$n1);$write->('source',$n1+1);$write->('#70',$n2+1);
 $begin->('next_rank');
 # The bridge skips the initial register-reset instructions. When odd-line
 # columns 5/7 leave X white, invert the first pair's register assignment on
 # the half-rank entry row, then restore the ordinary pair before column 4.
 for my$c(0,2){$out.=sprintf("asm lda.z ui_colors + %d;asm eor #2;asm sta \$%04x;\n",$c,0x1400+$co->[$c]);}
 $out.=sprintf("asm lda #0;asm sta \$%04x;\n",0x1400+$start+1);
 for my$v([160,$co->[4]],[14,$co->[4]+1],[70,$co->[4]+3]){$out.=sprintf("asm lda #%d;asm sta \$%04x;\n",$v->[0],0x1400+$v->[1]);}
 $out.=sprintf("asm lda.z ui_colors + 4;asm sta \$%04x;\n",0x1400+$co->[4]+2);
 $end->();$end->();
 $out.=sprintf("asm lda.z ui_repeat;asm sta \$%04x;\n}\n",0x1400+5*$stride+1);
 $out=~s/\bui_mode\b/ui_repeat/g;
 return$out;
}
1;
