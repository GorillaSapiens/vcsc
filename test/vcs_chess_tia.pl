#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 1200
# expectstdout: vcs_chess_tia ok
# expectexit: 0
use strict;use warnings;
my($repo,$out)=@ARGV;
open my$f,'-|',$^X,"$repo/test/chess/check_tia.pl",$repo,$out or die$!;
local$/;my$result=<$f>//'';close$f or die"delayed-playfield TIA failed\n$result";
$result=~/chess TIA profiles ok/ or die"missing TIA evidence\n$result";
print"vcs_chess_tia ok\n";
