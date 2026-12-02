#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 45
# expectexit: 0
# expectstdout: runner supervisor diagnostics ok
# CC0-1.0. Missing summaries and fatal signals must never count as passes.
use strict;
use warnings;
use JSON::PP;
use Time::HiRes qw(time sleep);
my ($repo, $tmp) = @ARGV;
sub save {
   open my $f, '>', $_[0] or die $!;
   print {$f} $_[1] or die $!;
   close $f or die $!;
}
sub record {
   open my $f, '<', $_[0] or die $!;
   local $/;
   return decode_json(<$f>);
}
my $count = 0;
for my $case (
   ['passed', 0, 'print "[1/1] [pass] sample\nSummary: 1 passed, 0 failed, 1 total\n";'],
   ['failed', 1, 'print "[1/1] [FAIL] sample\nSummary: 0 passed, 1 failed, 1 total\n"; exit 1;'],
   ['incomplete', 2, 'print "[1/2] [pass] sample\n";'],
   ['incomplete', 2, 'exit 7;'],
   ['incomplete', 2, 'kill "KILL", $$; sleep 1;'],
   ['incomplete', 2, 'print "[1/2] [pass] sample\nSummary: 1 passed, 0 failed, 1 total\n";'],
   ['incomplete', 2, 'print "[1/1] [pass] sample\nSummary: 1 passed, 0 failed, 1 total\n"; exit 7;'],
) {
   my ($state, $exit, $source) = @$case;
   my $base = "$tmp/case-" . ++$count;
   save("$base.pl", $source);
   open my $out, '-|', $^X, "$repo/test/supervise.pl", '--log', "$base.log",
      '--status', "$base.json", '--', $^X, "$base.pl" or die $!;
   { local $/; my $text = <$out>; }
   close $out;
   ($? >> 8) == $exit && !($? & 127) or die "wrong supervisor exit for $state\n";
   my $r = record("$base.json");
   $r->{state} eq $state && exists $r->{exit_code} && exists $r->{signal}
      or die "missing final diagnostics for $state\n";
   $r->{signal} == 9 or die "fatal signal not recorded\n" if $source =~ /KILL/;
}
# Observe a heartbeat while the runner is quiet, then terminate that runner.
# The supervisor must survive, reap it, and persist an incomplete result.
my $base = "$tmp/heartbeat";
save("$base.pl", '$|=1; print "[1/2] [pass] sample\n"; sleep 30;');
my $pid = fork();
defined $pid or die $!;
if (!$pid) {
   open STDOUT, '>', "$base.out" or die $!;
   exec $^X, "$repo/test/supervise.pl", '--log', "$base.log", '--status', "$base.json",
      '--heartbeat', '0.1', '--', $^X, "$base.pl";
   die $!;
}
my $deadline = time() + 10;
my $r;
while (time() < $deadline) {
   if (-f "$base.json") {
      $r = record("$base.json");
      last if $r->{state} eq 'running' && $r->{progress} && $r->{elapsed_seconds} > 0.2;
   }
   sleep 0.05;
}
$r && $r->{progress} && $r->{elapsed_seconds} > 0.2 or die "no live heartbeat\n";
kill 'KILL', $r->{child_pid} or die "kill runner: $!\n";
waitpid($pid, 0) == $pid or die $!;
($? >> 8) == 2 or die "killed runner counted as complete\n";
$r = record("$base.json");
$r->{state} eq 'incomplete' && $r->{signal} == 9 && $r->{progress}->{completed} == 1
   or die "missing partial progress/fatal-signal evidence\n";
print "runner supervisor diagnostics ok\n";
