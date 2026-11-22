#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 240
# expectstdout: vcs_chess_ui ok
# expectexit: 0
use strict;use warnings;
my($repo,$tmp)=@ARGV;
my@cases=(['normal',0,0,0,0,0],['bw',1,0,0,0,0],['move',0,1,0,0,0],['flip',0,0,1,0,0],['accents',0,0,0,1,0],['accents-bw',1,0,0,1,0]);
for my$view(0,1){for my$mode(1..4){push@cases,["special-$view-$mode",$view,0,0,0,$mode];}}
for my$case(@cases){
 local@ENV{qw(FLIPPED TEST_UI TEST_FLIP TEST_ACCENTS TEST_SPECIAL)}=@$case[1..5];
 open my$f,'-|',$^X,"$repo/test/chess/build_ui.pl",$repo,"$tmp/$case->[0]"or die$!;
 local$/;my$result=<$f>//'';close$f or die"independent UI $case->[0] failed\n$result";
 $result=~/independent UI: 86400 exact pixels, full nine-row artwork, \d+ stable 262-line frames: ok/ or die"missing native evidence\n$result";
 $result=~/Native splash progress: \d+ frames, all 16 cells in order: ok/ or die"missing native splash progress evidence\n$result";
  if($case->[0]eq'normal'){$result=~/independent UI CPU: .*: ok/&&$result=~/Rules ROM: 35776 candidate moves/&&$result=~/Special moves: .*: ok/ or die"missing CPU evidence\n$result";}
}
sub rom{open my$f,'<:raw',$_[0]or die$!;local$/;return<$f>}
my$normal=rom("$tmp/normal/chess.bin");length($normal)==16384 or die'production ROM size';
$normal eq rom("$tmp/bw/chess.bin")or die'viewpoint must not be baked into separate ROMs';
print"vcs_chess_ui ok\n";
