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
 $s=~s/ui_game := 0;/ui_game := 128;/ or die'manual analysis mode';
}
if(defined$ENV{TEST_LEVEL}){
 my$level=$ENV{TEST_LEVEL};$level=~/\A[0-6]\z/ or die'level fixture';
 my$previous=($level+6)%7;
 $s=~s/ui_level := 1;/ui_level := $previous;/ or die'initial fixture level';
 my$levels=load("$example/levels.c26");
 # Hold Select after startup and freeze only the announcement timeout, allowing
 # an ordinary bounded native capture to inspect every glyph/louvre.
 $levels=~s/\bSWCHB\b/(SWCHB \& 253)/g;
 $levels=~s/ui_notice--;/\/\/ Test fixture holds the banner.\n/ or die'notice timer';
 $s=~s/include "levels.c26"/$levels/ or die'level controls';
}
if($ENV{TEST_UI}){
  # Search owns renderer offset while thinking; scripted input needs a distinct
  # saturating byte so an AI score cannot restart the control sequence.
  $s.="uint8_t ui_script_clock;\n";
 $s=~s/asm lda SWCHA;/ui_script_joy();/ or die'scripted joystick sample';
 $s=~s/\bSWCHA\b/ui_script_joy()/g;$s=~s/\bINPT4\b/ui_script_button()/g;
  my$counter='if (ui_script_clock < 250) { ui_script_clock++; }';
  if($ENV{TEST_GAME}){$counter="if ((ui_game & 32) && !(ui_game & 28)) { $counter }";}
  $s=~s/(bank3 void ui_tick\(void\) \{)/$1 $counter/ or die'script counter';
  $s.='bank3 uint8_t ui_script_joy(void) { asm lda.z ui_script_clock;asm cmp #12;asm beq @right;asm cmp #30;asm beq @right;asm cmp #48;asm beq @right;asm cmp #148;asm bne @idle;return 239;asm @right:;return 223;asm @idle:;return 255; }'."\n";
  $s.='bank3 uint8_t ui_script_button(void) { asm lda.z ui_script_clock;asm cmp #66;asm beq @pressed;asm cmp #230;asm bne @idle;asm @pressed:;return 0;asm @idle:;return 255; }'."\n";
}
if($ENV{TEST_FLIP}){
 $s=~s/ui_audio\(\);//g;
 $s=~s/ui_computer\(\);/if (ui_sound < 4) { ui_sound++; }ui_computer();/ or die'flip counter';
 $s=~s/(refreshing := 0;read_view\(\);)/$1 if (ui_sound >= 2 && ui_sound < 4) { requested_view ^= 1; }/ or die'flip switch';
}
if($ENV{TEST_ACCENTS}){
 $s=~s/initialize_board\(\);read_view\(\);/ui_accent_fixture();/ or die'accent fixture';
 $s.='bank0 void ui_accent_fixture(void) { initialize_board();
 cell := 0;while (cell < 32) { board[cell] := 0;cell++; }
 board[2] := 6;board[30] := 14;board[13] := 10;board[15] := 32;
 ui_cursor := 28;ui_selected := 26;ui_last := 24;ui_last_to := 31;
 read_view();if (requested_view) { board[13] := 2;board[15] := 160;ui_last := 88; } }';
}
if($ENV{TEST_SPECIAL}){
  $s.="uint8_t ui_script_clock;\n";
 my$mode=$ENV{TEST_SPECIAL};$mode=~/\A[1-4]\z/ or die'special mode';
 my$black=$ENV{FLIPPED}?1:0;my$color=$black?0:8;my@board=(0)x64;$board[4]=6;$board[60]=14;
 my($from,$to,$ep);
 if($mode<=2){$from=$black?4:60;$to=$from+($mode==1?2:-2);$board[$from+($mode==1?3:-4)]=$color|2;$ep=255;}
 else{$from=$black?35:27;$ep=$from+($mode==3?-1:1);$to=$ep+($black?8:-8);$board[$from]=$color|1;$board[$ep]=($color^8)|1;}
 my$init='asm ldx #31;asm lda #0;asm @fixture_clear:;asm sta board,x;asm dex;asm bpl.same @fixture_clear;';
 $init.=join('',map{'board['.$_.'] := '.($board[2*$_]|($board[2*$_+1]<<4)).';'}grep{$board[2*$_]||$board[2*$_+1]}0..31);
 my$turn=$ENV{TEST_GAME}?"ui_game := $black;":'';
 $s=~s/initialize_board\(\);read_view\(\);/initialize_board();$init $turn ui_cursor := $to;ui_selected := $from;ui_ep := $ep;read_view();/ or die'special board';
  $s=~s/(bank3 void ui_tick\(void\) \{)/$1 if (ui_script_clock < 250) { ui_script_clock++; }/ or die'special counter';
 $s=~s/\bINPT4\b/ui_special_button()/g;
  $s.="bank3 uint8_t ui_special_button(void) { if (ui_script_clock == 40) { return 0; }return 255; }\n";
}
if($ENV{TEST_RESET}){
 $s.="uint8_t ui_reset_fixture;\n";
 $s=~s/(bank3 void ui_tick\(void\) \{)/$1 if (ui_reset_fixture < 250) { ui_reset_fixture++; }/ or die'reset fixture counter';
 $s=~s/\bSWCHB\b/ui_reset_switch()/g;
 my$base=$ENV{FLIPPED}?247:255;
  if($ENV{TEST_RESET}==2){
   $s.="bank0 uint8_t ui_reset_switch(void) { asm lda.z ui_reset_fixture;asm cmp #40;asm bcc \@ready;asm cmp #80;asm bcc \@pressed;asm cmp #160;asm bcc \@ready;asm cmp #200;asm bcs \@ready;asm \@pressed:;return ".($base&254).";asm \@ready:;return $base; }\n";
  }else{
   $s.="bank0 uint8_t ui_reset_switch(void) { asm lda.z ui_reset_fixture;asm cmp #40;asm bcc \@ready;asm cmp #80;asm bcs \@ready;return ".($base&254).";asm \@ready:;return $base; }\n";
 }
}
if($ENV{TEST_PROMOTION}){
 my$choice=$ENV{TEST_PROMOTION};$choice=~/\A[1-4]\z/ or die'promotion choice';
 my$black=$ENV{FLIPPED}?1:0;my$from=$black?52:12;my$to=$black?60:4;
 $s=~s/initialize_board\(\);read_view\(\);/initialize_board();asm ldx #31;asm lda #0;asm \@promotion_clear:;asm sta board,x;asm dex;asm bpl.same \@promotion_clear;board[6] := 9;board[26] := 1;ui_reset := 2;ui_selected := $from;ui_cursor := $to;read_view();/ or die'promotion fixture';
 $s=~s/(bank3 void ui_tick\(void\) \{)/$1 if (offset < 300) { offset++; }/ or die'promotion counter';
 $s=~s/asm lda SWCHA;/ui_promotion_joy();/ or die'promotion joystick sample';
 $s=~s/\bSWCHA\b/ui_promotion_joy()/g;
 my$press=join(' || ',map{'offset == '.(60+40*$_)}0..$choice-2);
 $press='0' if$choice==1;
 $s.="bank3 uint8_t ui_promotion_joy(void) { if ($press) { return 239; }return 255; }\n";
}
if($ENV{TEST_HOVER}){
 my$square=($ENV{FLIPPED}?0:56)+$ENV{TEST_HOVER};
 $s=~s/initialize_board\(\);read_view\(\);/initialize_board();ui_cursor := $square;read_view();/ or die'hover fixture';
}
if($ENV{TEST_END}){
 my$black=$ENV{TEST_END_HUMAN}?($ENV{FLIPPED}?1:0):($ENV{FLIPPED}?0:1);
 my@board=(0)x64;$board[$black?0:63]=$black?6:14;$board[$black?18:45]=$black?14:6;
 $board[$black?($ENV{TEST_END}==2?9:17):($ENV{TEST_END}==2?54:46)]=$black?13:5;
 my$init='asm ldx #31;asm lda #0;asm @fixture_clear:;asm sta board,x;asm dex;asm bpl.same @fixture_clear;';
 $init.=join('',map{'board['.$_.'] := '.($board[2*$_]|($board[2*$_+1]<<4)).';'}grep{$board[2*$_]||$board[2*$_+1]}0..31);
 $s=~s/initialize_board\(\);read_view\(\);/initialize_board();$init ui_game := $black;read_view();/ or die'terminal fixture';
}
my@source;
if($ENV{TEST_LOUVRE}){
 # Test the real generated RAM kernel with filled glyphs and a distinct hue
 # for every louvre in each logical square, including both halves of file d.
 my$fill='asm lda.z rank;asm cmp #16;asm bcs @test_original;asm lda.z slot;asm cmp #8;asm bcs @test_original;asm and #3;asm cmp #1;asm beq @test_left;asm cmp #2;asm beq @test_center;asm lda #30;asm bne @test_fill;asm @test_left:;asm lda #120;asm bne @test_fill;asm @test_center:;asm lda #60;asm bne @test_fill;asm @test_original:;asm lda ui_pixels,x;asm @test_fill:;asm sta (write_port),y;';
 $s=~s/asm lda ui_pixels,x;asm sta \(write_port\),y;/$fill/ or die'louvre fill';
 $s=~s/asm lda.z refreshing;asm bne \@ir_row_color_default;.*?asm \@ir_row_color_ready:;asm sta \(write_port\),y;/if (rank < 16 \&\& slot < 8) { asm txa;asm clc;asm adc.z ui_square;asm asl a;asm asl a;asm asl a;asm asl a;asm ora #14; }else { asm lda.z kind; }asm sta (write_port),y;/s or die'louvre color store';
}
{
 open my$f,'>',"$out/fixture.c26"or die$!;print$f $s;close$f or die$!;@source=("$out/fixture.c26");
}
system($^X,"$example/build.pl",$out,@source)==0 or die'production build';
system($^X,"$repo/test/chess/check_ui.pl",$repo,$out)==0 or die'UI checks';
