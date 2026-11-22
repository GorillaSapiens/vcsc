#!/usr/bin/perl
use strict;use warnings;
sub chess_ui_source {
 my($s,$repo,$tmp)=@_;
 !$ENV{MIXED}&&!defined$ENV{PATTERN} or die'UI uses the real starting board/artwork, not renderer fixtures';
 !($ENV{TEST_UI}&&$ENV{TEST_FLIP}) or die'choose TEST_UI or TEST_FLIP';
 $s=~s/VCS_3E_BANKS:=4/VCS_3E_BANKS:=6/ or die'UI ROM size';
 $s=~s/\bbank3\b/bank5/g;
 open my$frame,'<',"$repo/libraries/vcs/frame_ntsc.c26" or die$!;
 my$frame_source=do{local$/;<$frame>};close$frame;
 $frame_source=~s/static void vcs_ntsc_finish_deadline/bank5 void vcs_ntsc_finish_deadline/g;
 open my$ff,'>',"$tmp/ui_frame.c26" or die$!;print{$ff}$frame_source;close$ff or die$!;
 $s=~s/include "frame_ntsc.c26"/include "$tmp\/ui_frame.c26"/ or die'UI fixed deadline helper';
 $s=~s/bank5 page void draw_board/bank5 void draw_board/ or die'UI board placement';
 $s=~s/refreshing && INTIM > 18/refreshing \&\& INTIM > 22/ or die'UI patch reserve';
 $s=~s/startup_phase == 1 && INTIM < 32/startup_phase == 1 \&\& INTIM < 36/ or die'UI glyph budget';
 $s=~s/startup_phase == 3 && INTIM < 38/startup_phase == 3 \&\& INTIM < 42/ or die'UI color budget';
 $s=~s/bank5 void prepare_board/bank4 void prepare_board/ or die'UI board setup bank';
 $s=~s/bank5 const uint8_t piece_colors/bank4 const uint8_t piece_colors/ or die'UI piece palette bank';
 $s=~s/rank := 0;select_rank\(\);/rank := 0;/ or die'UI RAM selection boundary';
 $s=~s/asm \.repeat 12;asm sta WSYNC;asm \.endrepeat;/asm .repeat 2;asm sta WSYNC;asm .endrepeat;/ or die'UI board tail budget';
 $s=~s/read_side_reload_patch\(\);value := 0x0e;/read_side_reload_patch();value := 0;/ or die'UI black reload';
 $s=~s/(read_side_reload_patch\(\);value := 0;.*?write_operand\(\);)/$1if (rank >= 16) { operand--;value := 0xa0;write_operand(); }/ or die'UI footer reload register';
 $s=~s/asm jmp \$1007;/asm jmp \$1008;/ or die'UI high bridge entry';
 $s=~s/!startup_phase && INTIM < 29/!startup_phase \&\& INTIM < 36/ or die'UI copy reserve';
 $s=~s/bank5 void write_operand\(void\) \{.*?\n\}/bank5 void write_operand(void) {
    select_rank();
    asm lda.z operand;asm sta.z write_port;
    asm clc;asm lda.z operand + 1;asm adc #20;asm sta.z write_port + 1;
    asm ldy #0;asm lda.z value;asm sta (write_port),y;
}/s or die'UI compact operand store';
 $s=~s/bank5 void read_return_byte\(void\) \{.*?\n\}/bank5 void read_return_byte(void) {
    asm ldx.z rank;asm beq.same \@ui_high_return;asm cpx #17;asm beq.same \@ui_board_return;
    asm lda #<chess_bank_bridge;asm ldy #>chess_bank_bridge;asm jmp \@ui_return_part;
    asm \@ui_high_return:;asm lda #<chess_high_bank_bridge;asm ldy #>chess_high_bank_bridge;asm jmp \@ui_return_part;
    asm \@ui_board_return:;asm lda #<chess_board_return;asm ldy #>chess_board_return;
    asm \@ui_return_part:;asm ldx.z startup_phase;asm cpx #5;asm beq.same \@ui_return_low;asm tya;
    asm \@ui_return_low:;asm sta.z value;
}/s or die'UI compact return patch';
 $s=~s/bank5 void startup_work\(void\) \{.*?\n\}/bank5 void startup_work(void) {
    asm \@ui_work:;asm lda.z rank;asm cmp #18;asm bcs \@ui_work_done;
    asm ldx.z startup_phase;asm lda ui_start_reserve,x;
    asm \@ui_have_budget:;asm cmp INTIM;asm bcc.same \@ui_budget_ok;asm beq.same \@ui_budget_ok;asm rts;
    asm \@ui_budget_ok:;asm lda INTIM;asm bmi.same \@ui_work_done;
    asm lda.z rank;asm cmp #16;asm bcc.same \@ui_step;
    asm lda INTIM;asm cmp #35;asm bcc.same \@ui_work_done;
    asm \@ui_step:;initialize_raster_step();asm jmp \@ui_work;
    asm \@ui_work_done:;
}/s or die'UI bounded scheduler';
 $s.="\nbank5 const uint8_t ui_start_reserve[7] := {36,35,35,40,44,35,35};\n";
 $s=~s/(if \(startup_phase == 4\) \{)/$1
    if (rank >= 16) { ui_footer_patch(); }
 / or die'UI footer palette initialization';
 $s.=<<'FOOTER';
bank0 void ui_footer_patch(void) {
    asm lda.z cell;asm asl a;asm tax;
    asm clc;asm lda ui_start_opcode,x;asm adc #1;asm sta.z operand;
    asm lda ui_start_opcode + 1,x;asm adc #0;asm sta.z operand + 1;
    asm lda #70;asm sta.z value;write_operand();
    asm sec;asm lda.z operand;asm sbc #4;asm sta.z operand;
    asm bcs.same @ui_footer_ptr;asm dec.z operand + 1;asm @ui_footer_ptr:;
    asm lda #<ui_red;asm sta.z value;write_operand();
}
bank0 void ui_footer_color(void) {
    asm lda.z cell;asm lsr a;asm lsr a;asm tax;
    asm clc;asm lda ui_nop2_opcode,x;asm adc #1;asm sta.z operand;
    asm lda ui_nop2_opcode + 1,x;asm adc #0;asm sta.z operand + 1;
    asm lda #70;asm sta.z value;write_operand();
}
FOOTER
 $s=~s/(write_operand\(\);)cell\+\+;(\n\s*if \(cell == COLOR_PATCHES\))/$1if (rank >= 16 \&\& !(cell \& 7)) { ui_footer_color(); }cell++;$2/ or die'UI footer color budget';
 $s=~s/vcs_ntsc_vsync\(\);vcs_ntsc_begin_vblank\(\);TIM64T := 40;poll_view\(\);/ui_begin_frame();/ or die'UI frame prologue';
 $s.="bank3 void ui_begin_frame(void) { vcs_ntsc_vsync();vcs_ntsc_begin_vblank();TIM64T := 52;poll_view(); }\n";
 $s=~s/startup_blank\(70\);/startup_blank(58);/ or die'UI wait top budget';
 $s=~s/(vcs_ntsc_begin_overscan\(\);startup_work\(\);)vcs_ntsc_end_overscan\(\);/$1if (rank == 18) { ui_end_overscan(); } else { vcs_ntsc_end_overscan(); }/ or die'UI startup handoff alignment';
 $s=~s/uint8_t board\[32\];/uint8_t board[32];\ninclude "$repo\/experiments\/chess-extra\/ui.c26"/ or die'UI include';
 $s=~s/initialize_board\(\);/ui_initialize();initialize_board();/ or die'UI init';
 # Disable the static renderer fixture; the live patcher supplies the red X
 # at the current cursor; flashing is handled by the live square patcher.
 $s=~s/if \(kind == CURSOR_SQUARE\) \{ kind := 7; \}/if (0) { kind := 7; }/ or die'UI glyph cursor';
 $s=~s/kind == CURSOR_SQUARE/0/g;
 $s=~s/\(!flipped && rank >= 6 && rank < 8\)/0/g;
 $s=~s/\(flipped && rank >= 8 && rank < 10\)/0/g;
 # Reapply the cursor/selection after startup or an orientation rebuild.
 $s=~s/(flipped := requested_view;refreshing := 1;)/$1ui_dirty := ui_cursor;ui_dirty_next := ui_selected;ui_fire := 0;ui_flash := 32;ui_valid := 0;offset := 0;/ or die'UI view marker';
 $s=~s/prepare_refresh\(\);startup_work\(\);/prepare_refresh();ui_flip_work();/ or die'UI fast flip VBLANK';
 $s=~s/(bank1 void draw_refresh\(void\) \{)(.*?)(\n\})/my($head,$body,$tail)=($1,$2,$3);$body=~s{startup_blank\(}{ui_flip_blank(}g;$head.$body.$tail/se or die'UI fast flip visible intervals';
 $s=~s/prepare_board\(\);vcs_ntsc_end_vblank\(\);/ui_pump();prepare_board();select_rank();vcs_ntsc_end_vblank();/ or die'UI patch interval';
 $s=~s/(if \(refreshing\) \{ startup_work\(\); \}vcs_ntsc_end_overscan\(\);)/ui_audio();if (refreshing) { ui_flip_work(); } else { ui_tick();ui_animate(); }ui_end_overscan();/ or die'UI input slot';
 # Derive patch offsets from the real generated raster, not a second copy.
 open my$f,'<',"$tmp/kernel.c26" or die$!;local$/;my$k=<$f>;close$f;
 $k=~s/\bbank3\b/bank5/g;
 open my$kf,'>',"$tmp/kernel.c26" or die$!;print{$kf}$k;close$kf or die$!;
  my%a;for my$n(qw(glyph_operand glyph_square color_operand color_square side_reload_operand mid_reload_operand field_operand reload_operand ui_start_opcode ui_nop1_opcode ui_nop2_opcode)){
  $k=~m/\b$n\[\d+\] := \{([^}]+)\}/ or die"UI $n";$a{$n}=[split/,/,$1];
 }
 my(@g,@d,@co);
 for my$col(0..7){my($gi)=grep{$a{glyph_square}[$_]==$col}0..$#{$a{glyph_square}};
  my($ci)=grep{$a{color_square}[$_]==$col}0..$#{$a{color_square}};
  push@g,$a{glyph_operand}[$gi];push@d,$a{color_operand}[$ci]-$g[-1];
  push@co,$a{color_operand}[$ci];
 }
 my$stride=$a{glyph_operand}[9]-$a{glyph_operand}[0];
 @{$a{glyph_operand}}==45&&@{$a{color_operand}}==40 or die'UI half-rank geometry changed';
 for my$i(9..44){$a{glyph_operand}[$i]-$a{glyph_operand}[$i-9]==$stride or die'UI glyph stride changed';}
 my($label)=grep{$a{glyph_square}[$_]==8}0..$#{$a{glyph_square}};
 my$data="\nbank4 const uint16_t ui_glyph_address[9] := {".join(',',map{0x1400+$_}(@g,$a{glyph_operand}[$label]))."};\n";
 $data.="bank4 const uint8_t ui_color_delta[8] := {".join(',',@d)."};\n";
 $data.="bank4 const uint8_t ui_art_base[8] := {0,9,18,27,36,45,54,63};\n";
 # Reuse exactly the accepted source artwork, with no second hand-maintained font.
 $s=~m/pieces\[72\] := \{([^}]+)\}/ or die'UI artwork';
 $data.="bank4 const uint8_t ui_art[72] := {$1};\n";
 for my$pair(['ui_flip_labels','extra_letters'],['ui_flip_files','extra_numbers']){
  $s=~/\b$pair->[1]\[64\] := \{([^}]+)\}/ or die'UI flip font';
  $data.="bank0 const uint8_t $pair->[0]\[64\] := {$1};\n";
 }
 $s=~m/pieces\[72\] := \{([^}]+)\}/ or die'UI flip artwork';
 $data.="bank0 const uint8_t ui_flip_art[72] := {$1};\nbank0 const uint8_t ui_flip_art_base[8] := {0,9,18,27,36,45,54,63};\n";
 $data.="bank0 const uint16_t ui_flip_address[9] := {".join(',',map{0x1400+$_}(@g,$a{glyph_operand}[$label]))."};\n";
 open my$u,'<',"$repo/experiments/chess-extra/ui.c26" or die$!;my$ui=<$u>;close$u;
 open my$flip,'<',"$repo/experiments/chess-extra/ui_flip.c26" or die$!;$ui.=<$flip>;close$flip;
  open my$rules,'<',"$repo/experiments/chess-extra/ui_rules.c26" or die$!;$ui.=<$rules>;close$rules;
 my%rule_alias;
 $ui=~s/^alias (\w+) (ui_pixels|ui_colors)\[(\d+)\]\n/$rule_alias{$1}="$2 + $3";''/gme;
  # Assembly aliases are addresses; C aliases must remain array lvalues.
  $ui=join('',map{
   my$part=$_;my$asm=$part=~/^asm /;
   for my$name(keys%rule_alias){
    my$replacement=$rule_alias{$name};$replacement=~s/ \+ (\d+)/[$1]/ unless$asm;
    $part=~s/\b\Q$name\E\b/$replacement/g;
   }
   $part;
  }split(/(asm [^;]*;)/,$ui));
 # The rules get two separate ROM banks; executable display RAM is unchanged.
 $s=~s/VCS_3E_BANKS:=6/VCS_3E_BANKS:=8/ or die'UI rules ROM size';
 $ui=~s/bank4 void ui_build_rows/bank5 void ui_build_rows/ or die'UI glyph workspace bank';
 $ui=~s/(bank5 void ui_build_rows\(void\) \{.*?\n\})/my$b=$1;$b=~s{\bui_art\b}{ui_live_art}g;$b=~s{\bui_art_base\b}{ui_live_base}g;$b/se or die'UI glyph ROM data';
 $s=~m/pieces\[72\] := \{([^}]+)\}/ or die'UI live artwork';
 $data.="bank5 const uint8_t ui_live_art[72] := {$1};\nbank5 const uint8_t ui_live_base[8] := {0,9,18,27,36,45,54,63};\n";
 $ui=~s/#UI_STRIDE/#$stride/g;
 $ui=~s/([<>])UI_HALF_STRIDE/$1.($stride*5)/ge;
 require "$repo/experiments/chess-extra/make_ui_palette.pl";
 my$palette=chess_ui_palette(\%a,$stride,\@g,\@co);
 $s=~s/include "\Q$repo\E\/experiments\/chess-extra\/ui.c26"/$data$palette$ui/ or die'UI data';
 if($ENV{TEST_FLIP}){
  # Switch-only fixtures have no audio/input sequence; share their frame
  # counter with the idle sound byte instead of reserving a 129th RIOT byte.
  $s=~s/uint8_t test_view_frames;// or die'UI switch fixture counter';
  $s=~s/\btest_view_frames\b/ui_sound/g;
  $s=~s/ui_audio\(\);// or die'UI switch fixture audio slot';
 }
 # Buffer eight ROM bytes before selecting the RAM write window. This keeps
 # the template out of scarce fixed ROM without switching banks per byte.
 $k=~s/bank5 const uint8_t rank_program/bank4 const uint8_t rank_program/ or die'UI template ROM';
 $k=~/bank4 const uint8_t rank_program\[\d+\] := \{([^}]+)\}/ or die'UI template bytes';
 my@program=split/,/,$1;my@reloc=@program;
 for my$i(0..4){$reloc[1+$i*$stride]='<ui_fire';$reloc[3+$i*$stride]='<ui_white';}
 push@reloc,8; # Mode byte in the template's padded final eight-byte copy.
 my$storage="bank4 void ui_template_data(void) { asm rank_program:;asm .export rank_program;\n";
 while(@reloc){my@line=splice(@reloc,0,16);$storage.='asm .byte '.join(',',@line).";\n";}
 $storage.="}\n";
 $k=~s/bank4 const uint8_t rank_program\[\d+\] := \{[^}]+\};/$storage/ or die'UI relocatable template';
 open $kf,'>',"$tmp/kernel.c26" or die$!;print{$kf}$k;close$kf or die$!;
 my$copy=<<'COPY';
bank4 void copy_program_chunk(void) {
    asm lda #16;asm sta.z source;
    UI_LAST_CHUNK
    asm lda.z offset;asm sta.z write_port;
    asm clc;asm lda.z offset + 1;asm adc #20;asm sta.z write_port + 1;
    asm clc;asm lda #<rank_program;asm adc.z offset;asm sta.z operand;
    asm lda #>rank_program;asm adc.z offset + 1;asm sta.z operand + 1;
    asm ldy #0;
    asm @ui_copy_chunk:;asm lda #4;asm sta $3f;
COPY
 for my$i(0..7){$copy.="asm lda (operand),y;asm sta.z ui_pixels + $i;asm iny;\n";}
 $copy.="asm tya;asm sec;asm sbc #8;asm sta.z cell;ui_copy_eight();asm ldy.z cell;\n";
 $copy.="asm cpy.z source;asm bcc \@ui_copy_chunk;\nasm clc;asm lda.z offset;asm adc.z source;asm sta.z offset;asm bcc.same \@ui_copy_advanced;asm inc.z offset + 1;asm \@ui_copy_advanced:;\n";
 $k=~/PROGRAM_BYTES := (\d+)/ or die'UI program length';my$bytes=$1;my$last=$bytes&~15;
 my$last_chunk=sprintf('asm lda.z offset + 1;asm cmp #%d;asm bne.same @ui_full_chunk;asm lda.z offset;asm cmp #%d;asm bne.same @ui_full_chunk;asm lda #%d;asm sta.z source;asm @ui_full_chunk:;',$last>>8,$last&255,$bytes-$last);
 $copy=~s/UI_LAST_CHUNK/$last_chunk/ or die'UI final copy size';
 $copy.="}\n";
 $s.="bank5 void ui_copy_eight(void) { select_rank();asm ldy.z cell;asm ldx #0;\n";
 $s.="asm \@ui_copy_bytes:;asm lda ui_pixels,x;asm sta (write_port),y;asm iny;asm inx;asm cpx #8;asm bcc.same \@ui_copy_bytes;\n";
 $s.="asm sty.z cell;asm lda #4;asm sta \$3f;\n}\n";
 $s=~s/bank5 void copy_program_chunk\(void\) \{.*?\n\}/$copy/s or die'UI buffered copy';
  if($ENV{TEST_UI}){
   $s=~s/asm lda SWCHA;/ui_script_joy();/ or die'UI scripted joystick sample';
  $s=~s/\bSWCHA\b/ui_script_joy()/g;$s=~s/\bINPT4\b/ui_script_button()/g;
  $s=~s/(bank3 void ui_tick\(void\) \{)/$1
    if (offset < 300) { offset++; }
 / or die'UI scripted controls';
  $s.="bank3 uint8_t ui_script_joy(void) { if (offset == 12 || offset == 30 || offset == 48) { return 223; }if (offset == 148) { return 239; }return 255; }\n";
  $s.="bank3 uint8_t ui_script_button(void) { if (offset == 66 || offset == 230) { return 0; }return 255; }\n";
 }
 # Fixed ROM is now bank 7. Rules/live glyphs deliberately remain banks 6/5.
 $s=~s/\bbank5\b/bank7/g;
 $s=~s/bank7 const uint8_t ui_live_/bank5 const uint8_t ui_live_/g;
 $s=~s/bank7 void ui_build_rows/bank5 void ui_build_rows/g;
 $s=~s/bank7 void ui_flip_work/bank5 void ui_flip_work/g;
 $k=~s/\bbank5\b/bank7/g;
 open $kf,'>',"$tmp/kernel.c26" or die$!;print{$kf}$k;close$kf or die$!;
 $frame_source=~s/\bbank5\b/bank7/g;
 open $ff,'>',"$tmp/ui_frame.c26" or die$!;print{$ff}$frame_source;close$ff or die$!;
  $s=~s/bank6 void ui_rules_shape/bank5 void ui_rules_shape/ unless $ENV{INDEPENDENT};
  $s=~s/bank7 void select_rank/inline void select_rank/ unless $ENV{INDEPENDENT};
  if(!$ENV{INDEPENDENT}) {
   # The legacy kernel fills RIOT RAM. Read the switch directly rather than
   # retaining a redundant one-byte copy between read_view and poll_view.
   $s=~s/uint8_t requested_view;//;
   $s=~s/bank\d+ void read_view\(void\) \{.*?\n\}//s or die'legacy view helper';
   $s=~s/read_view\(\);//g;
   my$view='(!(SWCHB & 8))';
   if($ENV{TEST_FLIP}) {
    $s=~s/if \(ui_sound >= 2 && ui_sound < 4\) \{ requested_view \^= 1; \}// or die'legacy flip fixture view';
    $view=$ENV{FLIPPED}?'(!(ui_sound >= 2 && ui_sound < 4))':'(ui_sound >= 2 && ui_sound < 4)';
   }
   $s=~s/\brequested_view\b/$view/g;
  }
  return$s;
}
1;
