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
open my$p,'-|',$^X,"$repo/experiments/chess-extra/probe.pl",$repo,"$tmp/positions" or die$!;
{local$/;my$output=<$p>//'';close$p or die"position probes failed\n$output";}
for my$case(['three-57-reuse-47','P1:28-35 P1:89-96 P1:121-128',5],['three-reuse-47','P1:28-35 P1:60-67 P1:92-99 P1:124-131',5],
 ['switch-52-resp-57','P0:12-19 P0:44-51 P0:76-83 P0:140-147',4],
 ['switch-54-resp-57','P0:12-19 P0:44-51 P0:76-83 P0:140-147',4],
 ['single-resp-57-then-two','P0:12-19 P0:44-51 P0:76-83 P0:140-147',4],
 ['resp-57-then-two','P0:12-19 P0:44-51 P0:76-83 P0:140-147',4]) {
 my($name,$expected,$first)=@$case;
 open my$f,'<',"$tmp/positions/$name/positions.txt" or die$!;my@rows=<$f>;close$f;
 @rows>=190 or die'missing position rows';
 for(my$i=$first;$i<@rows-2;$i+=2){$rows[$i]=~/\Q$expected\E\s*\z/ or die"$name copy-count / origin regression: $rows[$i]";}
}
print"vcs_chess_extra ok\n";
