#!/usr/bin/perl
# Test-only controls/board fixtures around the production example.
use strict;use warnings;use Cwd qw(abs_path);use File::Path qw(make_path);
my($repo,$out)=@ARGV;$repo=abs_path($repo);!-e$out or die'output directory exists';make_path($out);$out=abs_path($out);
my$example="$repo/examples/06_games/chess";
sub load{open my$f,'<',$_[0]or die$!;local$/;return<$f>}
my$s=load("$example/chess.c26");
system($^X,"$example/make_splash.pl","$example/splash.png","$out/splash.c26")==0 or die'splash generator';
load("$out/splash.c26")eq load("$example/splash.c26")or die'stale generated splash';
$s=~s/include "((?:ui|rules|renderer)\.c26)"/load("$example\/$1")/ge;
# Historical UI/rules fixtures intentionally exercise both sides manually.
# Production turn handling and computer play have their own unmodified-ROM gate.
if(!$ENV{TEST_GAME}){
 $s=~s/ui_game := UI_OPENING_CACHED \* 32;/ui_game := 128;/ or die'manual analysis mode';
}
if(defined$ENV{TEST_LEVEL}){
 my$level=$ENV{TEST_LEVEL};$level=~/\A[0-6]\z/ or die'level fixture';
 my$previous=($level+6)%7;
 $s=~s/ui_level := 1;/ui_level := $previous;/ or die'initial fixture level';
 my$levels=load("$example/levels.c26");
 # Hold Select after startup; the corner persists without a frozen timer.
  my$reads=($levels=~s/\bSWCHB\b/(SWCHB \& 253)/g);
  $reads==2 or die'level Select reads';
 $s=~s/include "levels.c26"/$levels/ or die'level controls';
}
if($ENV{TEST_UI}||$ENV{TEST_SPECIAL}||$ENV{TEST_PROMOTION}||$ENV{TEST_RESET}||$ENV{TEST_FLIP}){
  # Native scripted captures check pixels/frames, not sound. Leave production
  # audio coverage to the unmodified-ROM CPU gate and reclaim its ROM space for
  # synthetic controls rather than moving real turn/raster code between banks.
  $s=~s/ui_audio\(\);//g;
  $s=~s/bank6 void ui_audio\(void\) \{.*?\n\}//s or die'scripted audio worker';
  $s=~s/bank0 const uint8_t ui_(?:mate|draw)_notes\[8\] := \{[^}]*\};\n//g;
  $s=~s/bank0 void ui_end_music\(void\) \{.*?\n\}//s or die'scripted end music';
}
if($ENV{TEST_UI}){
  # Search owns renderer offset while thinking; scripted input needs a distinct
  # saturating byte so an AI score cannot restart the control sequence.
  $s.="uint8_t ui_script_clock;\n";
  # requested_view is dead after the raster and resampled by poll_view next
  # frame. Cache joystick bits 4..7 and active-low Fire in bit 0 here, rather
  # than adding calls/return-value plumbing to the nearly full input bank.
  # ui_sample_joy masks off the low nibble, preserving castling rights.
  ($s=~s/\bSWCHA\b/requested_view/g)==2 or die'scripted joystick samples';
  $s=~s/INPT4 & 128/requested_view \& 1/ or die'scripted fire sample';
  my$counter='asm lda.z ui_script_clock;asm cmp #250;asm bcs @script_clock_done;asm inc.z ui_script_clock;asm @script_clock_done:;';
  if($ENV{TEST_GAME}){$counter='asm lda.z ui_game;asm and #60;asm cmp #32;asm bne @script_clock_done;'.$counter;}
   $s=~s/\bui_tick\(\);/ui_script_input();ui_tick();/ or die'script counter';
   $s.='bank0 void ui_script_input(void) { '.$counter.'
     asm lda.z ui_script_clock;asm cmp #12;asm beq.same @right;asm cmp #30;asm beq.same @right;asm cmp #48;asm beq.same @right;asm cmp #148;asm bne.same @idle;
     asm lda #239;asm bne.same @joy;asm @right:;asm lda #223;asm bne.same @joy;asm @idle:;asm lda #255;
    asm @joy:;asm sta.z requested_view;
     asm lda.z ui_script_clock;asm cmp #66;asm beq.same @fire;asm cmp #230;asm bne.same @done;
    asm @fire:;asm dec.z requested_view;asm @done:;
   }'."\n";
}
if($ENV{TEST_FLIP}){
 $s=~s/ui_audio\(\);//g;
 # Count the same non-search ticks as the former call to ui_computer, after
 # the search decision but before the pause/notice/mobility guards.
 my$turn=load("$example/computer.c26");
 $turn=~s/(if \(!ui_pause\) \{\s*goto pause_done;)/if (ui_sound < 4) { ui_sound++; }$1/ or die'flip counter';
 $s=~s/include "computer.c26"/$turn/ or die'flip turn gate';
 # Put the synthetic switch sample in the space reclaimed from fixture audio,
 # not the full production bank 0 or the opening loader's fixed-ROM bank.
 # The normal sampler's callers and the production polling schedule are retained.
 $s=~s/bank0 void read_view\(void\)/bank6 void read_view(void)/ or die'flip sampler bank';
  $s=~s/(requested_view\s*:=\s*0;\s*if\s*\(!\(SWCHB & 8\)\)\s*\{\s*requested_view\s*:=\s*1;\s*\})/$1 asm lda.z ui_sound;asm cmp #2;asm bcc \@flip_sample_done;asm cmp #4;asm bcs \@flip_sample_done;asm lda.z requested_view;asm eor #1;asm sta.z requested_view;asm \@flip_sample_done:;/ or die'flip switch';
}
if($ENV{TEST_ACCENTS}){
 # Keep the production startup path: replace initial data/constants rather than
 # adding a large board-initialization helper to the nearly full ROM banks.
 my@board=(0)x32;@board[2,30,13,15]=(6,14,$ENV{FLIPPED}?2:10,$ENV{FLIPPED}?160:32);
 my$bytes=join(',',@board);my$last=$ENV{FLIPPED}?88:24;
 $s=~s/(bank2 const uint8_t starting_board\[32\] := \{).*?(\};)/$1$bytes$2/s or die'accent board';
 $s=~s/ui_cursor := 27;\s*ui_selected := 255;/ui_cursor := 28;ui_selected := 26;/ or die'accent selection';
 # A real pickup queues this redraw; starting selected must do so explicitly,
 # since an origin away from the destination cursor no longer animates itself.
 $s=~s/ui_dirty_next := 255;\s*ui_fire := 0;/ui_dirty_next := 26;ui_fire := 0;/ or die'accent origin redraw';
 $s=~s/ui_last := 255;\s*ui_last_to := 255;/ui_last := $last;ui_last_to := 31;/ or die'accent history';
}
if($ENV{TEST_SPECIAL}){
  $s.="uint8_t ui_script_clock;\n";
 my$mode=$ENV{TEST_SPECIAL};$mode=~/\A[1-4]\z/ or die'special mode';
 my$black=$ENV{FLIPPED}?1:0;my$color=$black?0:8;my@board=(0)x64;$board[4]=6;$board[60]=14;
 my($from,$to,$ep);
 if($mode<=2){$from=$black?4:60;$to=$from+($mode==1?2:-2);$board[$from+($mode==1?3:-4)]=$color|2;$ep=255;}
 else{$from=$black?35:27;$ep=$from+($mode==3?-1:1);$to=$ep+($black?8:-8);$board[$from]=$color|1;$board[$ep]=($color^8)|1;}
  my$bytes=join(',',map{$board[2*$_]|($board[2*$_+1]<<4)}0..31);
  $s=~s/(bank2 const uint8_t starting_board\[32\] := \{).*?(\};)/$1$bytes$2/s or die'special board';
  $s=~s/ui_cursor := 27;\s*ui_selected := 255;/ui_cursor := $to;ui_selected := $from;/ or die'special selection';
  $s=~s/ui_dirty_next := 255;\s*ui_fire := 0;/ui_dirty_next := $from;ui_fire := 0;/ or die'special origin redraw';
  $s=~s/ui_ep := 255;\s*ui_promotion := 0;/ui_ep := $ep;ui_promotion := 0;/ or die'special en passant';
  if($ENV{TEST_GAME}){$s=~s/ui_game := UI_OPENING_CACHED \* 32;/ui_game := $black;/ or die'special turn';}
  $s=~s/INPT4 & 128/requested_view \& 1/ or die'special fire sample';
  # Only Fire is synthetic here; joystick sampling remains on the real port.
   $s=~s/(bank3 void ui_tick\(void\) \{)/$1 ui_special_input();/ or die'special counter';
   $s.='bank0 void ui_special_input(void) {
   asm lda.z ui_script_clock;asm cmp #250;asm bcs @clock_done;asm inc.z ui_script_clock;asm @clock_done:;
   asm lda #1;asm sta.z requested_view;asm lda.z ui_script_clock;asm cmp #40;asm bne @done;
   asm dec.z requested_view;asm @done:;
  }'."\n";
}
if($ENV{TEST_RESET}){
  $s.="uint8_t ui_reset_fixture;\n";
  $s=~s/(bank3 void ui_tick\(void\) \{)/$1 if (ui_reset_fixture < 250) { ui_reset_fixture++; }/ or die'reset fixture counter';
   my$base=$ENV{FLIPPED}?247:255;
   # These fixtures vary RESET only: SELECT remains released throughout. Keep
   # its C26 sample constant instead of adding an unnecessary bank
   # call to the nearly full level-input bank. RESET reads still use the helper.
   my$levels=load("$example/levels.c26");
    $levels=~s/if \(SWCHB & 2\)/if ($base \& 2)/ or die'reset Select read';
   # poll_reset runs first each frame and caches this fixture's RESET level in
   # bit 0. Reuse that sampled level here instead of another cross-bank call.
   $levels=~s/if \(!\(SWCHB & 1\)\)/if (ui_reset \& 1)/ or die'reset held level';
   $s=~s/include "levels.c26"/$levels/ or die'reset level controls';
   $s=~s/\bSWCHB\b/ui_reset_switch()/g;
  if($ENV{TEST_RESET}==2){
      $s.="bank6 uint8_t ui_reset_switch(void) { uint8_t switches;asm lda.z ui_reset_fixture;asm cmp #40;asm bcc \@ready;asm cmp #80;asm bcc \@pressed;asm cmp #160;asm bcc \@ready;asm cmp #200;asm bcs \@ready;asm \@pressed:;asm lda #".($base&254).";asm bne \@result;asm \@ready:;asm lda #$base;asm \@result:;switches := \$A;return switches; }\n";
  }else{
     $s.="bank6 uint8_t ui_reset_switch(void) { asm lda.z ui_reset_fixture;asm cmp #40;asm bcc \@ready;asm cmp #80;asm bcs \@ready;return ".($base&254).";asm \@ready:;return $base; }\n";
 }
}
if($ENV{TEST_PROMOTION}){
 my$choice=$ENV{TEST_PROMOTION};$choice=~/\A[1-4]\z/ or die'promotion choice';
 my$black=$ENV{FLIPPED}?1:0;my$from=$black?52:12;my$to=$black?60:4;
 my@board=(0)x32;@board[6,26]=(9,1);my$bytes=join(',',@board);
 $s=~s/(bank2 const uint8_t starting_board\[32\] := \{).*?(\};)/$1$bytes$2/s or die'promotion fixture board';
 $s=~s/ui_cursor := 27;\s*ui_selected := 255;/ui_cursor := $to;ui_selected := $from;/ or die'promotion selection';
 $s=~s/ui_dirty_next := 255;\s*ui_fire := 0;/ui_dirty_next := $from;ui_fire := 0;/ or die'promotion origin redraw';
 $s=~s/ui_reset := 0;\s*ui_level := 1;/ui_reset := 2;ui_level := 1;/ or die'promotion rules mode';
   $s=~s/(bank3 void ui_tick\(void\) \{)/$1 ui_promotion_input();/ or die'promotion counter';
  ($s=~s/\bSWCHA\b/requested_view/g)==2 or die'promotion joystick samples';
  my$press=join('',map{'asm cpx #'.(60+40*$_).';asm beq @pressed;'}0..$choice-2);
  $s.='bank0 void ui_promotion_input(void) {
   asm lda.z offset + 1;asm beq @advance;asm cmp #1;asm bne @clock_done;
   asm lda.z offset;asm cmp #44;asm bcs @clock_done;
   asm @advance:;asm inc.z offset;asm bne @clock_done;asm inc.z offset + 1;asm @clock_done:;
   asm lda #255;asm ldx.z offset + 1;asm bne @done;asm ldx.z offset;
   '.$press.'asm jmp @done;asm @pressed:;asm lda #239;asm @done:;asm sta.z requested_view;
  }'."\n";
}
if($ENV{TEST_HOVER}){
 my$square=($ENV{FLIPPED}?0:56)+$ENV{TEST_HOVER};
 $s=~s/initialize_board\(\);\s*read_view\(\);/initialize_board();ui_cursor := $square;read_view();/ or die'hover fixture';
}
if($ENV{TEST_END}){
 my$black=$ENV{TEST_END_HUMAN}?($ENV{FLIPPED}?1:0):($ENV{FLIPPED}?0:1);
 my@board=(0)x64;$board[$black?0:63]=$black?6:14;$board[$black?18:45]=$black?14:6;
  $board[$black?($ENV{TEST_END}==2?9:17):($ENV{TEST_END}==2?54:46)]=$black?13:5;
  if($ENV{TEST_END_ORIGIN}&&$ENV{TEST_END}==1){
   @board=(0)x64;$board[$black?0:63]=$black?6:14;$board[$black?10:53]=$black?14:6;$board[$black?17:46]=$black?12:4;
  }
 # Change only the fixture's initial board data, not production startup code
 # or its call/stack/timing budget. No extra ROM bytes are needed.
 my$bytes=join(',',map{$board[2*$_]|($board[2*$_+1]<<4)}0..31);
 $s=~s/(bank2 const uint8_t starting_board\[32\] := \{).*?(\};)/$1$bytes$2/s or die'terminal fixture board';
  $s=~s/ui_game := UI_OPENING_CACHED \* 32;/ui_game := $black;/ or die'terminal side';
  if($ENV{TEST_END_ORIGIN}){
   my$from=$black?($ENV{TEST_END}==1?24:10):($ENV{TEST_END}==1?39:53);
   my$to=$black?($ENV{TEST_END}==1?17:9):($ENV{TEST_END}==1?46:54);my$last=$from|($black?64:0);
   $s=~s/ui_cursor := 27;\s*ui_selected := 255;/ui_cursor := $from;ui_selected := 255;/ or die'terminal origin cursor';
   $s=~s/ui_last := 255;\s*ui_last_to := 255;/ui_last := $last;ui_last_to := $to;/ or die'terminal move history';
  }
}
my@source;
if($ENV{TEST_LOUVRE}){
 # Test the real generated RAM kernel with filled glyphs and a distinct hue
 # for every louvre in each logical square, including both halves of file d.
 # Prepare the diagnostic pixels where normal colors are prepared, not inside
 # the fixed-bank RAM-port writer. Neither its size nor its row loop must grow.
 my$fill='kind := 0xd4;
  asm lda.z rank;asm cmp #16;asm bcs @done;asm lda.z startup_scratch + 5;asm cmp #8;asm bcs @done;
  asm and #3;asm cmp #1;asm beq @left;asm cmp #2;asm beq @center;
  asm lda #30;asm bne @fill;asm @left:;asm lda #120;asm bne @fill;asm @center:;asm lda #60;
  asm @fill:;asm ldx #8;asm @row:;asm sta ui_pixels,x;asm dex;asm bpl @row;asm @done:;';
 $s=~s/ir_square_color\(\);/$fill/ or die'louvre fill';
  # Supply only the diagnostic ink in A; exercise the production C26 pointer
  # store and row tail unchanged, including the zero-Y cartridge-write ABI.
  $s=~s/ui_king_ink\(\);\s*\/\/ C26-MIGRATION: renderer\.c26:ir_store:30;[^\n]*\n\s*if \(!\$C\) \{\s*\$A := kind;\s*\}/asm {\n    lda.z rank\n    cmp #16\n    bcs \@test_coordinate_color\n    lda.z startup_scratch + 5\n    cmp #8\n    bcs \@test_coordinate_color\n    txa\n    clc\n    adc.z ui_square\n    asl a\n    asl a\n    asl a\n    asl a\n    ora #14\n    bne \@test_color_ready\n    \@test_coordinate_color:\n    lda.z startup_scratch + 0\n    \@test_color_ready:\n   }/s or die'louvre color store';
}
{
 open my$f,'>',"$out/fixture.c26"or die$!;print$f $s;close$f or die$!;@source=("$out/fixture.c26");
}
system($^X,"$example/build.pl",$out,@source)==0 or die'production build';
if($ENV{TEST_UI}||$ENV{TEST_SPECIAL}||$ENV{TEST_PROMOTION}){
 system($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
  '-I',"$repo/simulator/mos6502","$repo/test/chess/script_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$out/script-cpu")==0 or die'fixture input checker compile';
 my$mode=$ENV{TEST_SPECIAL}?'special':$ENV{TEST_PROMOTION}?"promotion-$ENV{TEST_PROMOTION}":$ENV{TEST_GAME}?'game':'manual';
 system("$out/script-cpu","$out/vcs_chess.3e.bin","$out/chess.map",$mode)==0 or die'fixture input truth table';
}
system($^X,"$repo/test/chess/check_ui.pl",$repo,$out)==0 or die'UI checks';
