#!/usr/bin/perl
# This file is covered under CC0-1.0. See examples/LICENSE.txt.
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 600
# expectstdout: vcs_chess_louvre_colors ok
# expectexit: 0
use strict;use warnings;
my($repo,$tmp)=@ARGV;
for my$view(0,1){for my$flip(0,1){
 local@ENV{qw(TEST_LOUVRE FLIPPED TEST_FLIP)}=(1,$view,$flip);
 open my$f,'-|',$^X,"$repo/test/chess/build_ui.pl",$repo,"$tmp/view-$view-flip-$flip" or die$!;
 local$/;my$result=<$f>//'';close$f or die"louvre colors view $view flip $flip failed\n$result";
 $result=~/independent UI: 86400 exact pixels, full nine-row artwork, \d+ stable 262-line frames: ok/
  or die"missing per-louvre pixel/timing evidence\n$result";
}}
print"vcs_chess_louvre_colors ok\n";
