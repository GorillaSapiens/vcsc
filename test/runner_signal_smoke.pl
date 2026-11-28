#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 45
# expectstdout: runner signal termination diagnostics ok
# expectexit: 0
# CC0-1.0. A signal is not a successful zero exit, with or without output checks.
use strict;use warnings;
my($repo,$tmp)=@ARGV;
my$helper="$tmp/killed.pl";open my$f,'>',$helper or die$!;
print$f 'kill "KILL",$$; die "signal did not terminate helper";';close$f or die$!;
# Cover both misleading missing-output diagnostics and the more dangerous case
# where an expected zero exit with no output assertions silently passed.
for my$expect_output(0,1){
 my$fixture="$tmp/signal-$expect_output.test";open$f,'>',$fixture or die$!;
 print$f "# runner: perl $helper\n# phase: e2e\n# expectexit: 0\n";
 print$f "# expectstdout: never printed\n" if$expect_output;close$f or die$!;
 open my$p,'-|',$^X,"$repo/test/test.pl",'--jobs','1','--e2e-only','--timings','0',$fixture or die$!;
 my$output=do{local$/;<$p>};close$p;my$status=$?;
 ($status>>8)==1&&$output=~/command exit code 0 signal 9 expected 0/ or die"signal termination not diagnosed: $output";
 $output!~/stdout missing fragment/ or die"signal was hidden by output assertions: $output";
}
print"runner signal termination diagnostics ok\n";
