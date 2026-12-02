#!/usr/bin/perl
# CC0-1.0. Supervise test.pl without imposing another suite timeout.
# Usage: perl supervise.pl --log FILE --status FILE [--heartbeat SECONDS] -- COMMAND...
# A stale running record means the supervisor itself needs investigation, not a pass.
use strict;
use warnings;
use Getopt::Long qw(GetOptions);
use IO::Select;
use IO::Handle;
use JSON::PP;
use POSIX qw(WNOHANG setpgid);
use Time::HiRes qw(time clock_gettime CLOCK_MONOTONIC);
use Errno qw(EINTR);

my ($log_path, $status_path);
my $heartbeat = 10;
GetOptions('log=s' => \$log_path, 'status=s' => \$status_path,
           'heartbeat=f' => \$heartbeat) or die "invalid supervisor options\n";
defined($log_path) && defined($status_path) && @ARGV && $heartbeat > 0
   or die "usage: $0 --log FILE --status FILE [--heartbeat SECONDS] -- COMMAND...\n";
$log_path ne $status_path or die "log and status must be different files\n";
# Never overwrite evidence from an earlier run.
!-e $log_path && !-e $status_path or die "log/status already exists\n";
open my $log, '>', $log_path or die "open log: $!\n";
$log->autoflush(1);
my $started = clock_gettime(CLOCK_MONOTONIC);
my %record = (state => 'starting', supervisor_pid => $$, command => [@ARGV],
              started_at => time(), log => $log_path);
sub process_start_ticks {
   my ($process) = @_;
   open my $stat, '<', "/proc/$process/stat" or return undef;
   my $line = <$stat>;
   close $stat;
   return undef unless $line =~ /^\d+ \(.*\) (.*)$/;
   my @fields = split /\s+/, $1;
   return $fields[19];
}
$record{supervisor_start_ticks} = process_start_ticks($$);
if (open my $boot, '<', '/proc/sys/kernel/random/boot_id') {
   chomp($record{boot_id} = <$boot>);
   close $boot;
}
my $json = JSON::PP->new->canonical->pretty;
sub save_status {
   $record{updated_at} = time();
   $record{elapsed_seconds} = clock_gettime(CLOCK_MONOTONIC) - $started;
   my $temporary = "$status_path.$$";
   open my $out, '>', $temporary or die "open status: $!\n";
   print {$out} $json->encode(\%record) or die "write status: $!\n";
   close $out or die "close status: $!\n";
   rename $temporary, $status_path or die "publish status: $!\n";
}
save_status();
pipe my $reader, my $writer or die "pipe: $!\n";
my $pid = fork();
defined $pid or die "fork: $!\n";
if (!$pid) {
   close $reader;
   close $log;
   setpgid(0, 0) == 0 or die "set child process group: $!\n";
   open STDIN, '<', '/dev/null' or die "stdin: $!\n";
   open STDOUT, '>&', $writer or die "stdout: $!\n";
   open STDERR, '>&', $writer or die "stderr: $!\n";
   close $writer;
   exec @ARGV;
   die "exec @ARGV: $!\n";
}
close $writer;
setpgid($pid, $pid);
$record{child_pid} = $pid;
$record{child_start_ticks} = process_start_ticks($pid);
$record{state} = 'running';
save_status();
$| = 1;
print "supervisor $$ watching runner $pid; status: $status_path\n";
my $interrupted;
for my $signal (qw(HUP INT TERM)) {
   $SIG{$signal} = sub { $interrupted //= $signal; };
}
my $select = IO::Select->new($reader);
my $pending = '';
my $last_save = clock_gettime(CLOCK_MONOTONIC);
my $last_notice = $last_save;
my ($status, $forwarded);
sub consume {
   my ($chunk) = @_;
   print {$log} $chunk or die "write log: $!\n";
   $record{last_output_at} = time();
   $pending .= $chunk;
   while ($pending =~ s/\A([^\n]*\n)//) {
      my $line = $1;
      $line =~ s/\e\[[0-9;]*[A-Za-z]//g;
      if ($line =~ /\[(\d+)\/(\d+)\].*?\[(pass|FAIL)\]\s+(\S+)/) {
         $record{progress} = {completed => 0 + $1, total => 0 + $2,
                              result => $3, test => $4};
      }
      if ($line =~ /^Summary: (\d+) passed, (\d+) failed, (\d+) total\s*$/) {
         $record{summary} = {passed => 0 + $1, failed => 0 + $2, total => 0 + $3};
      }
   }
}
while (1) {
   if ($interrupted && !$forwarded) {
      $record{supervisor_signal} = $interrupted;
      save_status();
      kill $interrupted, -$pid;
      kill $interrupted, $pid;
      $forwarded = 1;
   }
   for my $fh ($select->can_read(0.25)) {
      my $size = sysread($fh, my $chunk, 65536);
      if (defined($size) && $size) { consume($chunk); }
      elsif (defined($size)) { $select->remove($fh); }
      elsif ($! != EINTR) { die "read runner: $!\n"; }
   }
   my $ended = waitpid($pid, WNOHANG);
   if ($ended == $pid) {
      $status = $?;
      # Drain already-written output, but do not wait forever for inherited
      # pipe handles held by descendants of a runner that died unexpectedly.
      while ($select->can_read(0)) {
         my $size = sysread($reader, my $chunk, 65536);
         last unless defined($size) && $size;
         consume($chunk);
      }
      last;
   }
   $ended >= 0 || $! == EINTR or die "wait runner: $!\n";
   if (clock_gettime(CLOCK_MONOTONIC) - $last_save >= $heartbeat) {
      save_status();
      $last_save = clock_gettime(CLOCK_MONOTONIC);
      if ($last_save - $last_notice >= 60) {
         my $p = $record{progress};
         my $progress = $p ? "$p->{completed}/$p->{total} reported; last: $p->{test}" : 'no results yet';
         printf "supervisor: running %.0fs; %s\n", $record{elapsed_seconds}, $progress;
         $last_notice = $last_save;
      }
   }
}
close $reader;
close $log or die "close log: $!\n";
$record{exit_code} = $status >> 8;
$record{signal} = $status & 127;
$record{finished_at} = time();
my $summary = $record{summary};
my $progress = $record{progress};
my $complete = $summary && $summary->{total} > 0 &&
   $summary->{passed} + $summary->{failed} == $summary->{total} &&
   $progress && $progress->{completed} == $summary->{total} &&
   $progress->{total} == $summary->{total};
if (!$record{signal} && !$interrupted && $complete &&
    $record{exit_code} == ($summary->{failed} ? 1 : 0)) {
   $record{state} = $summary->{failed} ? 'failed' : 'passed';
} else {
   $record{state} = 'incomplete';
}
save_status();
printf "supervisor: %s (runner exit %d, signal %d); log: %s\n",
   $record{state}, $record{exit_code}, $record{signal}, $log_path;
exit($record{state} eq 'passed' ? 0 : $record{state} eq 'failed' ? 1 : 2);
