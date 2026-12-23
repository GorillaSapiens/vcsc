#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: unqualified callers return to their own bank
# expectexit: 0
#
# Bug 71: on 3E, 3F and 3EX, a function with no bank qualifier calls a fixed-bank
# function that changes the lower bank, and the return goes to the wrong bank.
# Each program runs twice: as written, and as a control with autof() marked bank0.
# marker must be 73. Refusing to link the unqualified one counts as fixed too.
#
# usage: perl linker_unqualified_caller_bank_e2e.pl REPO TMP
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
my $src = abs_path(dirname($0)) . '/bug71';
my $packaged = -d "$repo/bin";
my $driver = $packaged ? "$repo/bin/vcsc" : "$repo/driver/vcsc";
my $sim = $packaged ? "$repo/bin/vcsc-sim" : "$repo/simulator/vcsc-sim";
my $limit = 60_000;    # instructions, in case a wrong return runs forever

sub slurp {
   my ($path) = @_;
   open(my $fh, '<', $path) or die "read $path: $!\n";
   local $/;
   return scalar <$fh>;
}

# Returns the final marker, or a line saying what stopped the program.
sub run {
   my ($bin, $map) = @_;
   my $text = slurp($map);
   my ($done) = $text =~ /^\s+\$([0-9A-F]{4})\s+simulator_done\s/m or die "no simulator_done in $map\n";
   my ($marker) = $text =~ /^\s+\$([0-9A-F]{4})\s+marker\s/m or die "no marker in $map\n";
   $marker = hex $marker;
   my $err = "$bin.err";
   open(my $saved, '>&', \*STDERR) or die "dup: $!\n";
   open(STDERR, '>', $err) or die "write $err: $!\n";
   my $pid = open(my $t, '-|', $sim, '--trace=4', "--map=$map", "--stop-pc=0x$done", '--dump-on-stop', $bin);
   open(STDERR, '>&', $saved) or die "restore: $!\n";
   $pid or die "cannot run $sim\n";
   my ($count, $value) = (0, undef);
   while (my $line = <$t>) {
      if ($line =~ /SP:\$/) { last if ++$count > $limit; }
      elsif ($line =~ /^:([0-9A-Fa-f]{2})([0-9A-Fa-f]{4})00([0-9A-Fa-f]*)/) {
         my ($n, $at, $data) = (hex $1, hex $2, $3);
         $value = hex substr($data, 2 * ($marker - $at), 2) if $marker >= $at && $marker < $at + $n;
      }
   }
   kill 'KILL', $pid if $count > $limit;
   close($t);
   return $value if defined $value;
   return "never finished" if $count > $limit;
   my ($why) = grep { /\S/ } split /\n/, slurp($err);
   return "crashed: " . ($why // 'no message');
}

my ($bad, $total) = (0, 0);
for my $case (['fixed_callee_banks', '3F', '3E', '3EX'], ['fixed_callee_swapram', '3E', '3EX']) {
   my ($name, @mappers) = @$case;
   for my $mapper (@mappers) {
      for my $control (0, 1) {
         my $code = slurp("$src/$name.c26");
         $code =~ s{"\w+/mapper\.c26" as mapper \(VCS_\w+_BANKS}{"$mapper/mapper.c26" as mapper (VCS_${mapper}_BANKS}
            or die "$name: no mapper line\n";
         if ($control) { $code =~ s/^void autof/bank0 void autof/m or die "$name: no autof\n"; }
         my $o = "$tmp/$name-$mapper" . ($control ? '-control' : '');
         unlink "$o.bin", "$o.map";
         open(my $fh, '>', "$o.c26") or die "write $o.c26: $!\n";
         print {$fh} $code;
         close($fh);
         my $rc = system("\"$driver\" -I \"$repo/libraries/vcs\" -Map \"$o.map\" \"$o.c26\" -o \"$o.bin\" > \"$o.log\" 2>&1");
         my ($ok, $got);
         if ($rc != 0) {
            my ($why) = grep { /vcsc-ld:/ } split /\n/, slurp("$o.log");
            die "$o: build failed, see $o.log\n" if $control || !defined $why;
            ($ok, $got) = (1, "refused: $why");
         } else {
            $got = run("$o.bin", "$o.map");
            $ok = $got eq '73';
            $got = "marker = $got" if $got =~ /^\d+$/;
         }
         $total++;
         $bad++ unless $ok;
         printf "%-4s %-20s %-3s %-12s %s\n", $ok ? 'ok' : 'BAD', $name, $mapper,
            $control ? 'bank0 autof' : 'plain autof', $got;
      }
   }
}
if ($bad) {
   print "$bad of $total programs went wrong\n";
   exit 1;
}
print "unqualified callers return to their own bank\n";
