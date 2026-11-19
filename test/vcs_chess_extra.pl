#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 300
# expectstdout: vcs_chess_extra ok
# expectexit: 0
use strict;use warnings;use Cwd qw(abs_path);use File::Path qw(make_path);
my($repo,$tmp)=@ARGV;$repo=abs_path($repo);make_path($tmp);$tmp=abs_path($tmp);
for my$case(['tall',0,0,undef],['short',1,0,undef],['mixed-low-edges',1,1,'81'],['mixed-high-alternating',1,2,'aa']) {
 my($name,$short,$mixed,$pattern)=@$case;
 local$ENV{SHORT}=$short;local$ENV{MIXED}=$mixed;local$ENV{CHECK}=1;
 local$ENV{PATTERN};if(defined$pattern){$ENV{PATTERN}=$pattern}else{delete$ENV{PATTERN}}
 open my$f,'-|',$^X,"$repo/experiments/chess-extra/render.pl",$repo,"$tmp/$name" or die$!;
 local$/;my$output=<$f>//'';close$f or die"$name failed\n$output";
 $output=~/pixels, stable frames, startup\/board timing: ok\n\z/ or die"$name verification missing\n$output";
}
print"vcs_chess_extra ok\n";
