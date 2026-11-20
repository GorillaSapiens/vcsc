#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 300
# expectstdout: vcs_chess_ui ok
# expectexit: 0
use strict;use warnings;use Cwd qw(abs_path);use File::Path qw(make_path);
my($repo,$tmp)=@ARGV;$repo=abs_path($repo);make_path($tmp);$tmp=abs_path($tmp);
for my$case(['start',0,0,0],['bw-start',1,0,0],['round-trip',0,1,0],['bw-round-trip',1,1,0],['moves',0,0,1]){
 my($name,$flipped,$flip,$moves)=@$case;local$ENV{TEST_UI}=$moves;
 local@ENV{qw(STYLE UI CHECK FLIPPED TEST_FLIP MIXED SHORT STRIPES INHERITED PATTERN)}=(1,1,1,$flipped,$flip,0,0,0,0,undef);
 delete$ENV{PATTERN};
 open my$f,'-|',$^X,"$repo/experiments/chess-extra/render.pl",$repo,"$tmp/$name" or die$!;
 local$/;my$out=<$f>//'';close$f or die"$name failed\n$out";
 $out=~/pixels, stable frames, startup\/board timing: ok\n\z/ or die"$name missing checks\n$out";
}
sub rom{open my$f,'<:raw',shift or die$!;local$/;return<$f>}
my$rom=rom("$tmp/start/chess.bin");length($rom)==12288 or die'UI ROM size';
$rom eq rom("$tmp/bw-start/chess.bin") or die'view must not change ROM';
print"vcs_chess_ui ok\n";
