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
 $s.="bank3 uint8_t ui_script_joy(void) { if (offset == 12 || offset == 30 || offset == 48) { return 223; }if (offset == 148) { return 239; }return 255; }\n";
 $s.="bank3 uint8_t ui_script_button(void) { if (offset == 66 || offset == 230) { return 0; }return 255; }\n";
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
my@source;
if($ENV{TEST_UI}||$ENV{TEST_FLIP}||$ENV{TEST_ACCENTS}||$ENV{TEST_SPECIAL}){
 open my$f,'>',"$out/fixture.c26"or die$!;print$f $s;close$f or die$!;@source=("$out/fixture.c26");
}
system($^X,"$example/build.pl",$out,@source)==0 or die'production build';
system($^X,"$repo/test/chess/check_ui.pl",$repo,$out)==0 or die'UI checks';
