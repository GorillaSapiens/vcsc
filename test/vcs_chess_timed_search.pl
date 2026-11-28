#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 240
# expectexit: 0
# expectstdout: timed chess search tests passed
# CC0-1.0. Exercise the real ROM, not a host implementation of its clock.
use strict;use warnings;use Cwd qw(abs_path);use File::Path qw(make_path);
my($repo,$out)=@ARGV;$repo=abs_path($repo);make_path($out);$out=abs_path($out);
sub run{open my$f,'-|',@_ or die$!;local$/;my$s=<$f>//'';close$f or die"@_ failed\n$s";return$s}
run($^X,"$repo/examples/06_games/chess/build.pl",$out);
run($ENV{CXX}||'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic','-DILLEGAL_OPCODES',
 '-I',"$repo/simulator/mos6502","$repo/test/chess/timed_cpu.cpp","$repo/simulator/mos6502/mos6502.cpp",'-o',"$out/timed-cpu");
print STDERR run("$out/timed-cpu","$out/vcs_chess.3e.bin","$out/chess.map");
print"timed chess search tests passed\n";
