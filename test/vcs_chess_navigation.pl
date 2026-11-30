#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 600
# expectstdout: vcs_chess_navigation ok
# expectexit: 0
# Serial runtime is about 147 seconds; allow parallel-suite CPU contention.
use strict;use warnings;use Cwd qw(abs_path);use File::Path qw(make_path);
my($repo,$out)=@ARGV;$repo=abs_path($repo);make_path($out);$out=abs_path($out);
sub run{system(@_)==0 or die"@_ failed\n"}
sub load{open my$f,'<',$_[0]or die$!;local$/;return<$f>}
run($^X,"$repo/examples/06_games/chess/make_navigation.pl","$out/navigation_tables.c26");
load("$out/navigation_tables.c26")eq load("$repo/examples/06_games/chess/navigation_tables.c26")or die'stale navigation tables';
run($^X,"$repo/examples/06_games/chess/build.pl",$out);
run($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
 '-I',"$repo/simulator/mos6502","$repo/test/chess/navigation_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$out/navigation-cpu");
run("$out/navigation-cpu","$out/vcs_chess.3e.bin","$out/chess.map");
run($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
 '-I',"$repo/simulator/mos6502","$repo/test/chess/ui_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$out/ui-cpu");
open my$staging,'-|',"$out/ui-cpu","$out/vcs_chess.3e.bin","$out/chess.map",'--bishop-only' or die$!;
my$staging_result=do{local$/;<$staging>//''};close$staging or die"cardinal staging integration failed\n$staging_result";
print$staging_result;
$staging_result=~/Knight CPU: both views, cardinal staging, illegal Fire rejection, both L-shaped entry paths, boundary buzz and cancellation: ok/
 or die"missing knight staging integration evidence\n$staging_result";
run("$out/ui-cpu","$out/vcs_chess.3e.bin","$out/chess.map",'--selection-only');
run("$out/ui-cpu","$out/vcs_chess.3e.bin","$out/chess.map",'--audio-only');
run("$out/ui-cpu","$out/vcs_chess.3e.bin","$out/chess.map",'--hover-cache-only');
run("$out/ui-cpu","$out/vcs_chess.3e.bin","$out/chess.map",'--joystick-only');
print"vcs_chess_navigation ok\n";
