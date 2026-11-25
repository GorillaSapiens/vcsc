#!/usr/bin/perl
# Exact native regression for delayed-playfield TIA compatibility.
# Usage: perl test/chess/check_tia.pl REPO OUTPUT_DIRECTORY
use strict;use warnings;
my($repo,$out)=@ARGV;
# Reuse the exact full-board pixel oracle, not a looser profile-specific image.
# Standard-profile coverage remains in vcs_chess_ui.pl and louvre_colors.pl.
# Vacating d2 makes the shared sprite switch from black (empty d2) to white
# (h2's pawn); in the opening both are white, masking a late color write.
for my$case(['white',0,0,0],['black',1,0,0],['louvres',0,1,0],['louvres-bw',1,1,0],['reply',0,0,1],['corner',0,0,0,6],['corner-bw',1,0,0,6]){
 local@ENV{qw(TEST_TIA_TYPE FLIPPED TEST_LOUVRE TEST_UI TEST_GAME)}=('pesco',@$case[1,2,3,3]);
 local$ENV{TEST_LEVEL};
 if(defined$case->[4]){$ENV{TEST_LEVEL}=$case->[4];}else{delete$ENV{TEST_LEVEL};}
 open my$f,'-|',$^X,"$repo/test/chess/build_ui.pl",$repo,"$out/$case->[0]" or die$!;
 local$/;my$result=<$f>//'';close$f or die"Pesco $case->[0] failed\n$result";
 $result=~/independent UI: 86400 exact pixels, full nine-row artwork, \d+ stable 262-line frames: ok/
  or die"missing Pesco pixel/timing evidence\n$result";
}
print"chess TIA profiles ok\n";
