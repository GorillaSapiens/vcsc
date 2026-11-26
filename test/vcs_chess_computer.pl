#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 1200
# expectstdout: vcs_chess_computer ok
# expectexit: 0
use strict;use warnings;use Cwd qw(abs_path);use File::Path qw(make_path);
my($repo,$out)=@ARGV;$repo=abs_path($repo);make_path($out);$out=abs_path($out);
sub run{open my$f,'-|',@_ or die$!;local$/;my$s=<$f>//'';close$f or die"@_ failed\n$s";return$s}
run($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
 '-I',"$repo/simulator/mos6502","$repo/test/chess/game_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$out/cpu");
run($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
 '-I',"$repo/simulator/mos6502","$repo/test/chess/flip_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$out/flip-cpu");
run($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
 '-I',"$repo/simulator/mos6502","$repo/test/chess/level_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$out/level-cpu");
run($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
 '-I',"$repo/simulator/mos6502","$repo/test/chess/mobility_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$out/mobility-cpu");
for my$view(0,1){
 my$dir="$out/view-$view";
 run($^X,"$repo/examples/06_games/chess/build.pl",$dir);
  my$cpu=run("$out/cpu","$dir/vcs_chess.3e.bin","$dir/chess.map",$view);$cpu=~/computer CPU: .*independent rated minimax.*immutable gameplay board and exact frame-boundary history.*reply-scan interruptions.*: ok/ or die$cpu;
   run("$out/level-cpu","$dir/vcs_chess.3e.bin","$dir/chess.map",$view)=~/Level CPU: .*: ok/ or die'persistent level corner regression';
   run("$out/mobility-cpu","$dir/vcs_chess.3e.bin","$dir/chess.map",$view)=~/Mobility CPU: .*status completes, stable frames: ok/ or die'checked human input regression';
  if(!$view){run("$out/flip-cpu","$dir/vcs_chess.3e.bin","$dir/chess.map")=~/production carry\/flip: .*: ok/ or die'carry/flip regression';}
 local$ENV{TEST_GAME}=1;local$ENV{FLIPPED}=$view;
 my$native=run($^X,"$repo/test/chess/check_ui.pl",$repo,$dir);$native=~/[1-9][0-9]{3,} stable 262-line frames/ or die$native;
}
{
 local$ENV{TEST_GAME}=1;local$ENV{TEST_UI}=1;local$ENV{FLIPPED}=0;
 my$result=run($^X,"$repo/test/chess/build_ui.pl",$repo,"$out/human-and-reply");
 $result=~/Fixture controls: game, 65536 state combinations, exact inputs and preserved scratch: ok/ or die$result;
 $result=~/[1-9][0-9]{3,} stable 262-line frames/ or die$result;
}
for my$view(0,1){for my$castle(1,2){
 local$ENV{TEST_GAME}=1;local$ENV{TEST_SPECIAL}=$castle;local$ENV{FLIPPED}=$view;
 my$result=run($^X,"$repo/test/chess/build_ui.pl",$repo,"$out/human-castle-$view-$castle");
 $result=~/Fixture controls: special, 65536 state combinations, exact inputs and preserved scratch: ok/ or die$result;
 $result=~/[1-9][0-9]{3,} stable 262-line frames/ or die$result;
}}
for my$view(0,1){for my$human(0,1){for my$end(1,2){
 local$ENV{TEST_GAME}=1;local$ENV{TEST_END}=$end;local$ENV{TEST_END_HUMAN}=$human;local$ENV{FLIPPED}=$view;
 my$result=run($^X,"$repo/test/chess/build_ui.pl",$repo,"$out/terminal-$view-$human-$end");
 $result=~/[1-9][0-9]{3,} stable 262-line frames/&&$result=~/Native thinking:/ or die$result;
}}}
print"vcs_chess_computer ok\n";
