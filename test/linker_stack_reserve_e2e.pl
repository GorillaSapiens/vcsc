#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: stack reserve covers every call
# expectexit: 0
#
# Bug 70: the linker's hardware-stack reserve must be at least the stack the
# program really uses. Builds each program in bug70/, runs it in vcsc-sim with a
# register trace, and compares the lowest SP with the reserve in the map.
# RAM needn't be full, and vcsc-sim's separate stack page doesn't matter here.
#
# usage: perl linker_stack_reserve_e2e.pl REPO TMP
#        (REPO: a built source tree, or an unpacked package with bin/ and libraries/)

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Basename qw(dirname);
use File::Path qw(make_path);

my $repo = abs_path(shift @ARGV // die "usage: $0 REPO TMP\n");
my $tmp = shift @ARGV // die "usage: $0 REPO TMP\n";
make_path($tmp);
$tmp = abs_path($tmp);
my $src = abs_path(dirname($0)) . '/bug70';
my $packaged = -d "$repo/bin";
my $driver = $packaged ? "$repo/bin/vcsc" : "$repo/driver/vcsc";
my $sim = $packaged ? "$repo/bin/vcsc-sim" : "$repo/simulator/vcsc-sim";
my $limit = 60_000;    # instructions; the frame loops never end by themselves

# program, define, stack bytes it uses (measured), what calls the uncounted code
my @cases = (
   ['div8',            'GUARD=80',  6, 'divide helper'],
   ['mul8',            'GUARD=80',  6, 'multiply helper'],
   ['fingerprint_pad', 'PAD=1',     6, '24-bit shift helper'],
   ['swapaccess',      'GUARD=80',  8, 'swapram read and write'],
   ['swapinit',        'GUARD=80', 10, 'swapram start-up initializer'],
);

my $bad = 0;
for my $case (@cases) {
   my ($name, $define, $want, $what) = @$case;
   my $bin = "$tmp/$name.bin";
   my $map = "$tmp/$name.map";
   my $log = "$tmp/$name.log";
   unlink $bin, $map;
   system("\"$driver\" -I \"$repo/libraries/vcs\" -Wa,--illegals -D$define -Map \"$map\" "
      . "\"$src/$name.c26\" -o \"$bin\" > \"$log\" 2>&1") == 0
      or die "$name: build failed, see $log\n";
   open(my $m, '<', $map) or die "read $map: $!\n";
   my $text = do { local $/; <$m> };
   close($m);
   my ($reserve) = $text =~ /region=ram depth=\d+ bytes=\$([0-9A-F]+)/
      or die "$name: no CALL STACK entry in $map\n";
   $reserve = hex $reserve;
   my ($done) = $text =~ /^\s+\$([0-9A-F]{4})\s+simulator_done\s/m;
   my @cmd = ($sim, '--trace=4', "--map=$map");
   push @cmd, "--stop-pc=0x$done" if defined $done;

   # TRACE_OP_REGS = 4: one register line per instruction
   my $pid = open(my $t, '-|', @cmd, $bin)
      or die "$name: cannot run $sim: $!\n";
   my ($count, $low) = (0, undef);
   while (my $line = <$t>) {
      next unless $line =~ /SP:\$([0-9a-f]{2})/;
      my $sp = hex $1;
      last if ++$count > $limit;
      if (!defined $low) { $low = $sp if $sp == 0xff; next; }   # start-up's TXS
      $low = $sp if $sp < $low;
   }
   kill 'KILL', $pid;    # the frame loops never end, and close() waits
   close($t);
   defined $low or die "$name: no SP in the trace\n";
   my $used = 0xff - $low;
   $used == $want
      or print "$name: note: uses $used bytes, $want when the test was written\n";
   my $ok = $used <= $reserve;
   $bad++ unless $ok;
   printf "%-4s %-16s uses %2d, reserved %2d  (%s)\n",
      $ok ? 'ok' : 'BAD', $name, $used, $reserve, $what;
}
if ($bad) {
   print "$bad of ", scalar(@cases), " programs use more stack than the linker reserves\n";
   exit 1;
}
print "stack reserve covers every call\n";
