#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 240
# expectstdout: vcs_chess_glyph_colors ok
# expectexit: 0
use strict;use warnings;
my($repo,$tmp)=@ARGV;
local$ENV{CHECK}=1;
open my$f,'-|',$^X,"$repo/experiments/chess-extra/glyph_colors.pl",$repo,"$tmp/display"or die$!;
local$/;my$result=<$f>//'';close$f or die"81-color diagnostic failed\n$result";
$result=~/81-color CPU: .*: ok\n/&&$result=~/81 distinct glyph bitmaps and visible colors; .* stable 262-line frames: ok\n/ or die"missing independent checks\n$result";
print"vcs_chess_glyph_colors ok\n";
