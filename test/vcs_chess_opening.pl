#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: vcs_chess_opening ok
# expectexit: 0
use strict;use warnings;use File::Path qw(make_path);
use FindBin;use lib $FindBin::Bin;use ExampleAssembly qw(assembly_statements);
my($repo,$out)=@ARGV;make_path($out);
my$example="$repo/examples/06_games/chess";
sub load{open my$f,'<',$_[0]or die$!;local$/;return<$f>}
sub generate{system($^X,"$example/make_opening.pl",$_[0],"$out/opening.c26")==0 or die'opening generation';}
generate("$example/chess.c26");
for(qw(opening.c26 opening_config.c26)){load("$out/$_")eq load("$example/$_")or die"stale generated $_";}
system($^X,"$example/make_kernel.pl","$out/kernel.c26")==0 or die'kernel generation';
load("$out/kernel.c26")eq load("$example/kernel.c26")or die'stale generated symbolic kernel';
grep($_ eq 'jmp ir_next',assembly_statements(load("$out/kernel.c26"))) or die'kernel return must remain a named symbolic jump';
my$opening=load("$out/opening.c26");
my($green)=$opening=~/^bank5 void ui_opening_green\(void\) \{\n(.*?)^\}/ms;
defined($green)&&(()=$green=~/^\s*ui_opening_write\(\);\s*$/mg)==3&&!assembly_statements($opening)
   or die'opening green must use three symbolic C26 calls without assembly';
load("$out/opening_config.c26")=~/UI_OPENING_CACHED := 1/ or die'opening cache disabled';
my$s=load("$example/chess.c26");$s=~s/0x32,0x54/0x30,0x54/ or die'custom board fixture';
open my$f,'>',"$out/custom.c26"or die$!;print $f $s;close$f or die$!;
generate("$out/custom.c26");load("$out/opening_config.c26")=~/UI_OPENING_CACHED := 0/ or die'custom board used standard cache';
$s=load("$example/chess.c26")."\n// Test-only manual turn mode.\nui_game := 128;\n";
open $f,'>',"$out/manual.c26"or die$!;print $f $s;close$f or die$!;
generate("$out/manual.c26");load("$out/opening_config.c26")=~/UI_OPENING_CACHED := 0/ or die'manual mode used standard cache';
print"vcs_chess_opening ok\n";
