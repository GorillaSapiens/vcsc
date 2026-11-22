#!/usr/bin/perl
# CC0-1.0. Independent-color renderer adapter; the existing UI/rules stay live.
use strict;use warnings;
sub chess_independent_ui {
 my($s,$repo,$out)=@_;
 $ENV{SETUP_PROBE}=3 unless defined$ENV{SETUP_PROBE};
 defined($ENV{SETUP_PROBE})&&$ENV{SETUP_PROBE}!~/\A[0123]\z/ and die'SETUP_PROBE must be 0, 1, 2, or 3';
 my(@code,@glyph,@color,@edge);my$c;
 my$emit=sub{push@code,@_};
 my$ld=sub{my($op,$v)=@_;$emit->($op,$v);$c+=2;};
 my$st=sub{my($op,$reg,$abs)=@_;$emit->($op+($abs?8:0),0x40+$reg);$emit->(0)if$abs;$c+=$abs?4:3;};
 my$g=sub{my($col,$op)=@_;$op//=0xa9;$glyph[$col]=@code+1;$ld->($op,0);};
 my$p=sub{my($col,$op)=@_;$color[$col]=@code+1;$ld->($op,0);};
 # Same RESP/NUSIZ schedule as the centered diagnostic. The margin GRP
 # store is one cycle shorter, paying for a cartridge-RAM color read for d.
 $c=0;$ld->(0xa9,0);$p->(2,0xa0);$emit->(0xea);$c+=2;
 $st->(0x85,13,0);$p->(0,0xa2);
 $g->(0);$st->(0x85,27,0);$st->(0x86,6,0);
 $g->(2);$st->(0x85,28,0);$st->(0x84,7,0);
 $c==27 or die'independent even RESP0';$st->(0x85,16,0);
 $g->(4,0xa2);$st->(0x86,27,0);$p->(4,0xa9);$st->(0x85,17,1);$st->(0x85,6,0);
 $p->(6,0xa2);$g->(6,0xa0);$st->(0x84,28,0);$st->(0x86,7,0);
 $ld->(0xa9,6);$st->(0x85,4,0);
 push@edge,@code+1;$ld->(0xa9,0);$st->(0x85,13,0);$st->(0x85,16,0);
 $g->(8);$st->(0x85,27,0);$emit->(0xac,0xe8,0x13);$c+=4;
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
 # Old renderer functions/data have no callers after the adapter replaces
 # startup, draw, live patching, and flips. Remove them rather than consume
 # ROM with a second rendering implementation.
 my%keep=map{$_=>1}qw(ui_initialize ui_audio ui_animate ui_read ui_write ui_tick ui_sample_joy ui_apply_move ui_end_overscan ui_begin_frame
  ui_rules_step ui_rule_begin ui_rule_geometry ui_rule_ray ui_rule_virtual ui_rule_attacked
  initialize_board read_board read_view poll_view prepare_refresh draw_refresh startup_blank startup_clear
  prepare_splash draw_splash ui_flip_blank);
 # Preserve all rule functions (their names may grow with the validator).
 my@remove;
 while($s=~/\b(?:bank\d+\s+|inline\s+|page\s+)*void\s+(\w+)\([^\n{]*\)\s*\{/g){
  my($name,$start,$end,$depth)=($1,$-[0],pos($s),1);
  while($depth&&$end<length$s){my$ch=substr($s,$end++,1);$depth++if$ch eq'{';$depth--if$ch eq'}';}
  $depth==0 or die"unclosed function $name";
  push@remove,[$start,$end-$start]unless$keep{$name}||$name=~/^ui_rule/;
  pos($s)=$end;
 }
 for(reverse@remove){substr($s,$_->[0],$_->[1],'');}
 # Remove old renderer data but keep accepted artwork, coordinate fonts,
 # splash and progress data, and the independent rules' constant tables.
 $s=~s{^bank\d+ const (?:uint8_t|uint16_t) (\w+)\[\d+\] := \{[^\}]*\};}{
  my($whole,$name)=($&,$1);$name=~/^(?:starting_board|pieces|extra_letters|extra_numbers|ui_live_art|ui_live_base|ui_flip_art|ui_flip_art_base|ui_flip_labels|ui_flip_files|splash_|wait_|ui_rule)/?$whole:'';
 }gme;
 # The included old kernel still contains tables, so replace that include
 # with just the progress tables used by the accepted loading screens.
 open my$k,'<',"$out/kernel.c26"or die$!;my$oldkernel=do{local$/;<$k>};close$k;
 my$progress=join("\n",$oldkernel=~/^(bank\d+ const uint8_t (?:splash_progress_\d+|startup_square_byte|startup_high_nibble)\[\d+\] := \{[^}]*\};)/gm);
 $s=~s{include "\Q$out\E/kernel.c26"}{$progress} or die'independent kernel include';
 # Functions with non-void return values: only board/controller/rules need
 # to survive; compiler startup helper declarations are otherwise unused.
 $s=~s/^bank\d+ (?:uint8_t|uint16_t) (?!ui_rule|ui_script)\w+\([^\n{]*\)\s*\{.*?^\}//gms;
 my$bytes=sub{my@b=@_;my$t='';while(@b){$t.='asm .byte '.join(',',splice(@b,0,16)).";\n";}return$t;};
 my$data='';
 $data.="bank2 void ir_templates(void) {\nasm ir_even:;asm .export ir_even;\n".$bytes->(@even)."asm ir_odd:;asm .export ir_odd;\n".$bytes->(@odd)."}\n";
 $data.='bank7 const uint8_t ir_banks[18] := {'.join(',',@banks)."};\n";
 $data.='bank7 const uint8_t ir_lo[9] := {'.join(',',map{$_&255}@base)."};\n";
 $data.='bank7 const uint8_t ir_hi[9] := {'.join(',',map{0x14+($_>>8)}@base)."};\n";
 $data.='bank7 const uint8_t ir_glyph[9] := {'.join(',',@glyph)."};\n";
 $data.='bank7 const uint8_t ir_color[9] := {'.join(',',map{defined$_?$_:0}@color)."};\n";
 $data.='bank7 const uint8_t ir_edge[2] := {'.join(',',@edge)."};\n";
 $s.=$data;
 open my$f,'<',"$repo/experiments/chess-extra/independent_ui.c26"or die$!;my$adapter=do{local$/;<$f>};close$f;
 $adapter=~s/IR_STRIDE/$stride/g;
 $adapter=~s/IR_END/$end/g;
 if(($ENV{SETUP_PROBE}||0)==1) {
  $adapter=~s/asm nop;asm jmp ir_next;/asm nop;asm jmp ir_setup_start;/ or die'probe first rank entry';
  my$tail=<<'PROBE';
    // One blank line BELOW the glyphs, without RESP or COLUP writes.
    asm ir_next:;asm .export ir_next;
    asm lda #0;asm sta.z PF0;asm sta.z GRP0;asm sta.z GRP1;
    asm ldx.z rank;asm lda ir_draw_edge,x;
    asm .repeat 23;asm nop;asm .endrepeat;asm bit.z $40;
    asm sta.z PF0;asm bit.z $40;asm jmp ir_setup_start;
    asm ir_setup_start:;
PROBE
  $adapter=~s/asm ir_next:;asm \.export ir_next;/$tail/ or die'probe tail line';
  $adapter=~s/asm lda ir_draw_edge,x;asm tax;asm sta\.z PF0;asm lda #0;asm sta WSYNC;.*?asm jmp \$1001;/asm lda ir_draw_edge,x;asm tax;asm sta.z PF0;asm lda.z ui_fire;asm nop;asm bit.z \$40;asm jmp \$1001;/s or die'probe omit positioning line';
 }
 if(($ENV{SETUP_PROBE}||0)>=2) {
  # No setup line above the glyphs. The final padding line changes PF2
  # only after its right-hand pixels, then PF1, then the edge ball.
  $adapter=~s/rank := 255;next_rank := 0x3c;/rank := 0;next_rank := 0x3c;/ or die'probe initial rank';
  my$entry=<<'ENTRY';
    asm lda #16;asm sta $3e;
    asm ldx #0;asm ldy #14;asm lda #0;asm sta WSYNC;
    asm ldx #10;asm @entry_delay:;asm dex;asm bne.same @entry_delay;
    asm nop;asm nop;asm lda #195;asm sta.z PF2;asm bit.z $40;
    asm lda #3;asm sta.z PF1;asm lda #2;asm sta.z ENABL;asm jmp $1001;
ENTRY
  $adapter=~s/asm ldx #0;asm ldy #14;asm lda #0;asm sta WSYNC;.*?asm nop;asm jmp ir_next;/$entry/s or die'probe zero-lead entry';
  my$tail=<<'TAIL';
    // First trailing blank line: retain this rank's checkerboard.
    asm ir_next:;asm .export ir_next;
    asm lda #0;asm sta.z PF0;asm sta.z GRP0;asm sta.z GRP1;
    asm ldx.z rank;asm lda ir_draw_edge,x;
    asm .repeat 23;asm nop;asm .endrepeat;asm bit.z $40;
    asm sta.z PF0;asm bit.z $40;asm jmp ir_prepare_next;
    // Second trailing blank line: late writes preserve the old rank,
    // while preparing the next rank to start directly with graphics.
    asm ir_prepare_next:;
    asm lda #0;asm sta.z PF0;asm ldy.z rank;asm lda ir_draw_edge,y;asm sta.z value;
    asm iny;asm sty.z rank;asm cpy #9;asm bcs @ir_finish_rank;
    asm lda ir_draw_banks,y;asm sta $3e;
    asm ldx ir_draw_pf1,y;asm lda ir_draw_ball,y;asm sta.z next_rank;
    asm lda ir_draw_pf2,y;asm ldy.z next_rank;
    asm .repeat 4;asm nop;asm .endrepeat;
    asm sta.z PF2;asm lda.z value;asm sta.z PF0;asm stx.z PF1;asm .byte 140,95,0;asm jmp $1001;
    asm @ir_finish_rank:;asm sta WSYNC;asm jmp ir_done;
TAIL
  $adapter=~s/asm ir_next:;asm \.export ir_next;.*?(?=asm ir_done:;)/$tail/s or die'probe trailing transitions';
  if($ENV{SETUP_PROBE}==3) {
   # Move only the padding line: keep the late checker transition after
   # the glyphs, then pad before the next rank's first active louvre.
   $adapter=~s/asm ir_next:;asm \.export ir_next;/asm ir_lead_blank:;/ or die'leading padding label';
   $adapter=~s/asm ir_prepare_next:;/asm ir_next:;asm .export ir_next;/ or die'trailing transition label';
   $adapter=~s/asm lda #0;asm sta\.z PF0;asm ldy\.z rank;/asm lda #0;asm sta.z PF0;asm sta.z GRP0;asm sta.z GRP1;asm ldy.z rank;/ or die'trailing glyph clear';
   $adapter=~s/asm \.repeat 4;asm nop;asm \.endrepeat;/asm nop;/ or die'trailing clear cycle budget';
   $adapter=~s/asm jmp \$1001;/asm jmp ir_lead_blank;/g;
   $adapter=~s/asm jmp ir_prepare_next;/asm jmp \$1001;/ or die'leading padding exit';
  }
 }
 if($ENV{TEST_FLIP}) {
  $adapter=~s/ui_audio\(\);//g;
  $adapter=~s/ui_pump\(\);prepare_board\(\);/if (ui_sound < 4) { ui_sound++; }ui_pump();prepare_board();/ or die'independent flip fixture';
 }
 if($ENV{TEST_ACCENTS}) {
  $adapter=~s/initialize_board\(\);read_view\(\);/initialize_board();
   cell := 0;while (cell < 32) { board[cell] := 0;cell++; }
   board[2] := 6;board[30] := 14;board[13] := 10;board[15] := 32;
   ui_cursor := 28;ui_selected := 26;ui_last := 24;ui_last_to := 31;
   read_view();if (requested_view) { board[13] := 2;board[15] := 160;ui_last := 88; }/ or die'independent simultaneous accents fixture';
 }
 if($ENV{TEST_SPECIAL}) {
  my$mode=$ENV{TEST_SPECIAL};$mode=~/\A[1-4]\z/ or die'TEST_SPECIAL must be 1..4';
  my$black=$ENV{FLIPPED}?1:0;my$color=$black?0:8;
  my@board=(0)x64;$board[4]=6;$board[60]=14;
  my($from,$to,$ep);
  if($mode<=2){$from=$black?4:60;$to=$from+($mode==1?2:-2);$board[$from+($mode==1?3:-4)]=$color|2;$ep=255;}
  else{$from=$black?35:27;$ep=$from+($mode==3?-1:1);$to=$ep+($black?8:-8);$board[$from]=$color|1;$board[$ep]=($color^8)|1;}
  my$init=join('',map{'board['.$_.'] := '.($board[2*$_]|($board[2*$_+1]<<4)).';'}0..31);
  $adapter=~s/initialize_board\(\);read_view\(\);/initialize_board();$init ui_cursor := $to;ui_selected := $from;ui_ep := $ep;read_view();/ or die'special fixture board';
  $s=~s/(bank3 void ui_tick\(void\) \{)/$1 if (offset < 300) { offset++; }/ or die'special fixture frame counter';
  $s=~s/\bINPT4\b/ui_special_button()/g;
  $s.="bank3 uint8_t ui_special_button(void) { if (offset == 40) { return 0; }return 255; }\n";
 }
 $s.=$adapter;
 $s=~s/asm ldy\.z rank;(\s*asm ldx #8;)/asm ir_splash_progress:;asm .export ir_splash_progress;asm ldy.z ui_repeat;$1/ or die'monotonic splash progress';
 $s=~s/uint8_t ui_white;|uint8_t ui_red;|ui_white := 14;|ui_red := 70;//g;
 # render.pl resolves raw-byte return operands in a checked second link.
 # This avoids an unwanted near-relocation affinity between template ROM
 # bank 2 and the fixed renderer bank.
 open my$manifest,'>',"$out/independent-layout.json"or die$!;
 require JSON::PP;print{$manifest}JSON::PP->new->canonical->pretty->encode({banks=>\@banks,base=>\@base,glyph=>\@glyph,color=>\@color,stride=>$stride,edge=>\@edge});close$manifest;
 return$s;
}
1;
