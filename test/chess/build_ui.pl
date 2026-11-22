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
if($ENV{TEST_UI}){
 $s=~s/asm lda SWCHA;/ui_script_joy();/ or die'scripted joystick sample';
 $s=~s/\bSWCHA\b/ui_script_joy()/g;$s=~s/\bINPT4\b/ui_script_button()/g;
 $s=~s/(bank3 void ui_tick\(void\) \{)/$1 if (offset < 300) { offset++; }/ or die'script counter';
  $s.='bank3 uint8_t ui_script_joy(void) { asm lda.z offset + 1;asm bne @idle;asm lda.z offset;asm cmp #12;asm beq @right;asm cmp #30;asm beq @right;asm cmp #48;asm beq @right;asm cmp #148;asm bne @idle;return 239;asm @right:;return 223;asm @idle:;return 255; }'."\n";
  $s.='bank3 uint8_t ui_script_button(void) { asm lda.z offset + 1;asm bne @idle;asm lda.z offset;asm cmp #66;asm beq @pressed;asm cmp #230;asm bne @idle;asm @pressed:;return 0;asm @idle:;return 255; }'."\n";
}
if($ENV{TEST_FLIP}){
 $s=~s/ui_audio\(\);//g;
 $s=~s/ui_pump\(\);prepare_board\(\);/if (ui_sound < 4) { ui_sound++; }ui_pump();prepare_board();/ or die'flip counter';
 $s=~s/(refreshing := 0;read_view\(\);)/$1 if (ui_sound >= 2 && ui_sound < 4) { requested_view ^= 1; }/ or die'flip switch';
}
if($ENV{TEST_ACCENTS}){
 $s=~s/initialize_board\(\);read_view\(\);/initialize_board();
 cell := 0;while (cell < 32) { board[cell] := 0;cell++; }
 board[2] := 6;board[30] := 14;board[13] := 10;board[15] := 32;
 ui_cursor := 28;ui_selected := 26;ui_last := 24;ui_last_to := 31;
 read_view();if (requested_view) { board[13] := 2;board[15] := 160;ui_last := 88; }/ or die'accent fixture';
}
if($ENV{TEST_SPECIAL}){
 my$mode=$ENV{TEST_SPECIAL};$mode=~/\A[1-4]\z/ or die'special mode';
 my$black=$ENV{FLIPPED}?1:0;my$color=$black?0:8;my@board=(0)x64;$board[4]=6;$board[60]=14;
 my($from,$to,$ep);
 if($mode<=2){$from=$black?4:60;$to=$from+($mode==1?2:-2);$board[$from+($mode==1?3:-4)]=$color|2;$ep=255;}
 else{$from=$black?35:27;$ep=$from+($mode==3?-1:1);$to=$ep+($black?8:-8);$board[$from]=$color|1;$board[$ep]=($color^8)|1;}
 my$init=join('',map{'board['.$_.'] := '.($board[2*$_]|($board[2*$_+1]<<4)).';'}0..31);
 $s=~s/initialize_board\(\);read_view\(\);/initialize_board();$init ui_cursor := $to;ui_selected := $from;ui_ep := $ep;read_view();/ or die'special board';
 $s=~s/(bank3 void ui_tick\(void\) \{)/$1 if (offset < 300) { offset++; }/ or die'special counter';
 $s=~s/\bINPT4\b/ui_special_button()/g;
 $s.="bank3 uint8_t ui_special_button(void) { if (offset == 40) { return 0; }return 255; }\n";
}
if($ENV{TEST_RESET}){
 $s=~s/(bank3 void ui_tick\(void\) \{)/$1 if (offset < 300) { offset++; }/ or die'reset fixture counter';
 $s=~s/\bSWCHB\b/ui_reset_switch()/g;
 my$base=$ENV{FLIPPED}?247:255;
 if($ENV{TEST_RESET}==2){
  $s.="bank0 uint8_t ui_reset_switch(void) { if (ui_reset & 2) { ui_reset |= 4; }else { if (ui_reset & 4) { return $base; } }if (offset >= 40) { return ".($base&254)."; }return $base; }\n";
 }else{
  $s.="bank0 uint8_t ui_reset_switch(void) { if (offset >= 40 || (ui_reset & 2)) { return ".($base&254)."; }return $base; }\n";
 }
}
if($ENV{TEST_PROMOTION}){
 my$choice=$ENV{TEST_PROMOTION};$choice=~/\A[1-4]\z/ or die'promotion choice';
 my$black=$ENV{FLIPPED}?1:0;my$from=$black?52:12;my$to=$black?60:4;
 $s=~s/initialize_board\(\);read_view\(\);/initialize_board();cell := 0;while (cell < 32) { board[cell] := 0;cell++; }board[6] := 9;board[26] := 1;ui_reset := 2;ui_selected := $from;ui_cursor := $to;read_view();/ or die'promotion fixture';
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
my@source;
if($ENV{TEST_UI}||$ENV{TEST_FLIP}||$ENV{TEST_ACCENTS}||$ENV{TEST_SPECIAL}||$ENV{TEST_RESET}||$ENV{TEST_PROMOTION}||$ENV{TEST_HOVER}){
 open my$f,'>',"$out/fixture.c26"or die$!;print$f $s;close$f or die$!;@source=("$out/fixture.c26");
}
system($^X,"$example/build.pl",$out,@source)==0 or die'production build';
system($^X,"$repo/test/chess/check_ui.pl",$repo,$out)==0 or die'UI checks';
