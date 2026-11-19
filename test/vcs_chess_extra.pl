#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 300
# expectstdout: vcs_chess_extra ok
# expectexit: 0
use strict;use warnings;use Cwd qw(abs_path);use File::Path qw(make_path);
my($repo,$tmp)=@ARGV;$repo=abs_path($repo);make_path($tmp);$tmp=abs_path($tmp);
for my$case(['tall',0,0,undef],['short',1,0,undef],['mixed-low-edges',1,1,'81'],['mixed-high-alternating',1,2,'aa'],
 ['inherited-start',0,0,undef,1],['inherited-low-art',0,1,undef,1],['inherited-high-art',0,2,undef,1],
 ['inherited-low-edges',0,1,'81',1],['inherited-high-alternating',0,2,'aa',1],['inherited-stripes',0,0,undef,1,1],
 ['style-start',0,0,undef,1,0,1],['style-low-art',0,1,undef,1,0,1],['style-high-art',0,2,undef,1,0,1],
 ['style-low-edges',0,1,'42',1,0,1],['style-high-alternating',0,2,'2a',1,0,1],
 ['style-bw-start',0,0,undef,1,0,1,1],['style-bw-low-art',0,1,undef,1,0,1,1],
 ['style-bw-high-art',0,2,undef,1,0,1,1],['style-bw-edges',0,1,'42',1,0,1,1],
 ['style-view-round-trip',0,0,undef,1,0,1,0,1],['style-bw-round-trip',0,2,undef,1,0,1,1,1]) {
 my($name,$short,$mixed,$pattern,$inherited,$stripes,$style,$flipped,$test_flip)=@$case;
 local$ENV{STYLE}=$style||0;
 local$ENV{FLIPPED}=$flipped||0;local$ENV{TEST_FLIP}=$test_flip||0;
 local$ENV{INHERITED}=$inherited||0;
 local$ENV{STRIPES}=$stripes||0;
 local$ENV{SHORT}=$short;local$ENV{MIXED}=$mixed;local$ENV{CHECK}=1;
 local$ENV{PATTERN};if(defined$pattern){$ENV{PATTERN}=$pattern}else{delete$ENV{PATTERN}}
 open my$f,'-|',$^X,"$repo/experiments/chess-extra/render.pl",$repo,"$tmp/$name" or die$!;
 local$/;my$output=<$f>//'';close$f or die"$name failed\n$output";
 $output=~/pixels, stable frames, startup\/board timing: ok\n\z/ or die"$name verification missing\n$output";
}
sub rom {open my$f,'<:raw',shift or die$!;local$/;return<$f>}
rom("$tmp/style-start/chess.bin")eq rom("$tmp/style-bw-start/chess.bin") or die'viewpoint was baked into separate ROMs';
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
for my$pattern('ff','81','aa') {
 local$ENV{BASELINE}=1;local$ENV{EARLY_HMOVE}=0;local$ENV{PATTERN}=$pattern;
 open my$f,'-|',$^X,"$repo/experiments/chess-extra/sweep.pl",$repo,"$tmp/baseline-label-$pattern" or die$!;
 local$/;my$output=<$f>//'';close$f or die"baseline label $pattern failed\n$output";
 $output=~/^4\t68\t6\t27,91\t60,124\t13,45,109\t75,139$/m or die"baseline label winner missing\n$output";
}
for my$pattern('ff','81','aa') {
 local$ENV{EARLY_HMOVE}=1;local$ENV{PATTERN}=$pattern;
 open my$f,'-|',$^X,"$repo/experiments/chess-extra/sweep.pl",$repo,"$tmp/early-hmove-$pattern" or die$!;
 local$/;my$output=<$f>//'';close$f or die"early HMOVE $pattern failed\n$output";
 $output=~/^9\t68\t6\t27,91\t60,124\t12,45,109\t75,139\t3$/m or die"early HMOVE positions missing\n$output";
}
print"vcs_chess_extra ok\n";
