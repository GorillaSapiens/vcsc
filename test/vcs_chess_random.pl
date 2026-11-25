#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 240
# expectstdout: vcs_chess_random ok
# expectexit: 0
use strict;use warnings;use Cwd qw(abs_path);use File::Path qw(make_path);
my($repo,$out)=@ARGV;$repo=abs_path($repo);make_path($out);$out=abs_path($out);
sub run{system(@_)==0 or die"@_ failed\n"}
run($^X,"$repo/examples/06_games/chess/build.pl",$out);
run($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
 '-I',"$repo/simulator/mos6502","$repo/test/chess/random_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$out/random-cpu");
run("$out/random-cpu","$out/vcs_chess.3e.bin","$out/chess.map");
print"vcs_chess_random ok\n";
