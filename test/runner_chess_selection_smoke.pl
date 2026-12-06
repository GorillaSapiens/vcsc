#!/usr/bin/perl
# runner: perl @FILE@
# phase: e2e
# timeout: 45
# expectstdout: runner chess selection ok
# expectexit: 0
# CC0-1.0. Verify chess selection without running native gameplay tests.
use strict;
use warnings;
use File::Temp qw(tempdir);
use FindBin qw($Bin);

# A parent directory containing "chess" must not classify ordinary tests as chess.
my $tmp = tempdir('vcsc_chess_selection_XXXX', TMPDIR => 1, CLEANUP => 1);
my @names = qw(ordinary.test vcs_chess_fixture.test vcs_chess_fixture.pl);
for my $name (@names) {
   open my $f, '>', "$tmp/$name" or die $!;
   print {$f} "# runner: perl -e \"exit 0\"\n# phase: e2e\n# expectexit: 0\n";
   close $f or die $!;
}
sub selected {
   my ($label, $options, $expected, @paths) = @_;
   my $report = "$tmp/$label.tsv";
   system($^X, "$Bin/test.pl", @$options, '--timings', $report, @paths) == 0
      or die "$label selection failed: $?\n";
   open my $f, '<', $report or die $!;
   my @rows = <$f>;
   shift @rows;
   my @actual = sort map { chomp; /\t([^\t]+)$/; $1 =~ s{.*/}{}r } @rows;
   "@actual" eq join(' ', sort @$expected)
      or die "$label selected @actual, expected @$expected\n";
}
selected('default', [], \@names, map { "$tmp/$_" } @names);
selected('exclude', ['--exclude-chess'], ['ordinary.test'], $tmp);
selected('chess', ['--chess-only'], [@names[1, 2]], $tmp);
selected('e2e', ['--e2e-only', '--exclude-chess'], ['ordinary.test'], $tmp);
selected('compile', ['--compile-only', '--exclude-chess'],
   ['enum_backing_codegen_test.c26'], "$Bin/enum_backing_codegen_test.c26", $tmp);
selected('simulator', ['--simulator-only', '--exclude-chess'],
   ['e2e_enum_verify.c26'], "$Bin/e2e_enum_verify.c26", $tmp);
print "runner chess selection ok\n";
