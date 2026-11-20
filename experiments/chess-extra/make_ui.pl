#!/usr/bin/perl
use strict;use warnings;
sub chess_ui_source {
 my($s,$repo,$tmp)=@_;
 !$ENV{MIXED}&&!defined$ENV{PATTERN} or die'UI uses the real starting board/artwork, not renderer fixtures';
 !($ENV{TEST_UI}&&$ENV{TEST_FLIP}) or die'choose TEST_UI or TEST_FLIP';
 $s=~s/VCS_3E_BANKS:=4/VCS_3E_BANKS:=6/ or die'UI ROM size';
 $s=~s/\bbank3\b/bank5/g;
 $s=~s/bank5 page void draw_board/bank5 void draw_board/ or die'UI board placement';
 $s=~s/refreshing && INTIM > 18/refreshing \&\& INTIM > 22/ or die'UI patch reserve';
 $s=~s/startup_phase == 1 && INTIM < 32/startup_phase == 1 \&\& INTIM < 36/ or die'UI glyph budget';
 $s=~s/startup_phase == 3 && INTIM < 38/startup_phase == 3 \&\& INTIM < 42/ or die'UI color budget';
 $s=~s/bank5 void prepare_board/bank4 void prepare_board/ or die'UI board setup bank';
 $s=~s/bank5 const uint8_t piece_colors/bank4 const uint8_t piece_colors/ or die'UI piece palette bank';
 $s=~s/rank := 0;select_rank\(\);/rank := 0;/ or die'UI RAM selection boundary';
 $s=~s/uint8_t board\[32\];/uint8_t board[32];\ninclude "$repo\/experiments\/chess-extra\/ui.c26"/ or die'UI include';
 $s=~s/initialize_board\(\);/ui_initialize();initialize_board();/ or die'UI init';
 # The old red X was a static renderer fixture. UI markers live in each
 # square's spare glyph row and do not obscure the actual piece artwork.
 $s=~s/if \(kind == CURSOR_SQUARE\) \{ kind := 7; \}/if (0) { kind := 7; }/ or die'UI glyph cursor';
 $s=~s/kind == CURSOR_SQUARE/0/g;
 $s=~s/\(!flipped && rank >= 6 && rank < 8\)/0/g;
 $s=~s/\(flipped && rank >= 8 && rank < 10\)/0/g;
 # Reapply the cursor/selection after startup or an orientation rebuild.
 $s=~s/(flipped := requested_view;refreshing := 1;)/$1ui_dirty := ui_cursor;ui_dirty_next := ui_selected;ui_fire := 0;ui_phase := 0;/ or die'UI view marker';
 $s=~s/prepare_board\(\);vcs_ntsc_end_vblank\(\);/ui_pump();prepare_board();select_rank();vcs_ntsc_end_vblank();/ or die'UI patch interval';
 $s=~s/(if \(refreshing\) \{ startup_work\(\); \}vcs_ntsc_end_overscan\(\);)/if (refreshing) { startup_work(); } else { ui_tick(); }vcs_ntsc_end_overscan();/ or die'UI input slot';
 # Derive patch offsets from the real generated raster, not a second copy.
 open my$f,'<',"$tmp/kernel.c26" or die$!;local$/;my$k=<$f>;close$f;
 $k=~s/\bbank3\b/bank5/g;
 open my$kf,'>',"$tmp/kernel.c26" or die$!;print{$kf}$k;close$kf or die$!;
 my%a;for my$n(qw(glyph_operand glyph_square color_operand color_square)){
  $k=~m/\b$n\[\d+\] := \{([^}]+)\}/ or die"UI $n";$a{$n}=[split/,/,$1];
 }
 my(@g,@d);
 for my$col(0..7){my($gi)=grep{$a{glyph_square}[$_]==$col}0..$#{$a{glyph_square}};
  my($ci)=grep{$a{color_square}[$_]==$col}0..$#{$a{color_square}};
  push@g,$a{glyph_operand}[$gi];push@d,$a{color_operand}[$ci]-$g[-1];
 }
 my$stride=$a{glyph_operand}[9]-$a{glyph_operand}[0];
 @{$a{glyph_operand}}==45&&@{$a{color_operand}}==40 or die'UI half-rank geometry changed';
 for my$i(9..44){$a{glyph_operand}[$i]-$a{glyph_operand}[$i-9]==$stride or die'UI glyph stride changed';}
 my$data="\nbank4 const uint16_t ui_glyph_address[8] := {".join(',',map{0x1400+$_}@g)."};\n";
 $data.="bank4 const uint8_t ui_color_delta[8] := {".join(',',@d)."};\n";
 $data.="bank4 const uint8_t ui_art_base[8] := {0,9,18,27,36,45,54,63};\n";
 # Reuse exactly the accepted source artwork, with no second hand-maintained font.
 $s=~m/pieces\[72\] := \{([^}]+)\}/ or die'UI artwork';
 $data.="bank4 const uint8_t ui_art[72] := {$1};\n";
 open my$u,'<',"$repo/experiments/chess-extra/ui.c26" or die$!;my$ui=<$u>;close$u;
 $ui=~s/#UI_STRIDE/#$stride/g;
 $ui=~s/([<>])UI_HALF_STRIDE/$1.($stride*5)/ge;
 $s=~s/include "\Q$repo\E\/experiments\/chess-extra\/ui.c26"/$data$ui/ or die'UI data';
 if($ENV{TEST_UI}){
  $s=~s/(uint8_t ui_cursor;)/uint8_t ui_test_frame;uint8_t ui_test_joy;uint8_t ui_test_button;\n$1/ or die'UI script state';
  $s=~s/(bank3 void ui_initialize\(void\) \{)/$1ui_test_frame := 0;/ or die'UI script initialize';
  $s=~s/\bSWCHA\b/ui_test_joy/g;$s=~s/\bINPT4\b/ui_test_button/g;
  $s=~s/(bank3 void ui_tick\(void\) \{)/$1
    if (ui_test_frame < 200) { ui_test_frame++; }
    ui_test_joy := 255;ui_test_button := 255;
    if (ui_test_frame == 12 || ui_test_frame == 30 || ui_test_frame == 48) { ui_test_joy := 223; }
    if (ui_test_frame == 66 || ui_test_frame == 102) { ui_test_button := 0; }
    if (ui_test_frame == 84) { ui_test_joy := 239; }
 / or die'UI scripted controls';
 }
 return$s;
}
1;
