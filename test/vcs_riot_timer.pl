#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: RIOT timer ok
# expectexit: 0

use strict;
use warnings;

my($repo,$tmp)=@ARGV;
my$mos="$repo/simulator/mos6502";
my$cpu=-f "$mos/mos6502.o" ? "$mos/mos6502.o" : "$mos/mos6502.cpp";
my$test="$tmp/riot-timer";
system($ENV{CXX}||'c++','-std=c++17','-DILLEGAL_OPCODES','-I',$mos,
   "$repo/test/vcs_riot_timer.cpp",$cpu,'-o',$test)==0 or die "build RIOT timer test\n";
exec($test) or die "run RIOT timer test: $!\n";
