#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 180
# expectexit: 0
# expectstdout: cached hover actual-code checks passed: 32768
# CC0-1.0. Exhaustive flags/views/squares around the production banked reader.
use strict;
use warnings;
use Cwd qw(abs_path);
my ($repo, $tmp) = @ARGV;
$repo = abs_path($repo);
$tmp = abs_path($tmp);
local $ENV{VCSC} = "$repo/driver/vcsc";
local $ENV{VCS_DIR} = "$repo/libraries/vcs";
open my $build, '-|', $^X, "$repo/examples/06_games/chess/build.pl", "$tmp/rom" or die $!;
{ local $/; my $output = <$build>; }
close $build or die "chess build failed\n";
my $mos = "$repo/simulator/mos6502";
system($ENV{CXX} // 'c++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-pedantic',
       '-DILLEGAL_OPCODES', "-I$mos", "$repo/test/chess/cached_hover_cpu.cpp",
       (-f "$mos/mos6502.o" ? "$mos/mos6502.o" : "$mos/mos6502.cpp"), '-o', "$tmp/cached-hover") == 0
   or die "cached-hover CPU witness build failed\n";
system("$tmp/cached-hover", "$tmp/rom/vcs_chess.3e.bin", "$tmp/rom/chess.map") == 0
   or die "cached-hover CPU witness failed\n";
