#!/usr/bin/perl
# runner: perl @FILE@
# phase: e2e
# timeout: 45
# expectstdout: runner simulator selection ok
# expectexit: 0
# CC0-1.0. Verify the iteration gate's C26 e2e-only filter.
use strict;
use warnings;
use File::Temp qw(tempdir);
use FindBin qw($Bin);

my $tmp = tempdir('vcsc_runner_selection_XXXX', TMPDIR => 1, CLEANUP => 1);
my $report = "$tmp/timings.tsv";
system($^X, "$Bin/test.pl", '--simulator-only', '--timings', $report,
   "$Bin/e2e_enum_verify.c26", "$Bin/enum_backing_codegen_test.c26",
   "$Bin/fixtures/runner_fixture_fast.test") == 0
   or die "simulator selection runner failed: $?\n";
open my $f, '<', $report or die $!;
my @rows = <$f>;
@rows == 2 && $rows[1] =~ /\tpass\te2e\te2e_enum_verify\.c26\s*$/
   or die "simulator filter included a compile or generic case\n";
print "runner simulator selection ok\n";
