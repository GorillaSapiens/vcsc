#!/usr/bin/env perl
# runner: perl @FILE@ @VCSC_CC1@ @TEST_ROOT@
# phase: compile
# expectstdout: direct byte remainder codegen passed
# expectexit: 0
# CC0-1.0.
use strict;
use warnings;
use File::Temp qw(tempdir);

my ($cc1, $test_root) = @ARGV;
my $dir = tempdir('VCSC_remainder_XXXX', TMPDIR => 1, CLEANUP => 1);
open my $source, '>', "$dir/remainder.c26" or die $!;
print {$source} <<'C26';
include "machine_6502.c26"
uint8_t dividend;
uint8_t divisor;
uint8_t result;
void inplace(void) { dividend := dividend % divisor; }
void object_alias(void) { dividend := dividend % dividend; }
void separate_output(void) { result := dividend % divisor; }
void side_effect(void) { dividend := dividend % divisor++; }
void main(void) { }
C26
close $source or die $!;
system($cc1, '-quiet', '-I', $test_root, "$dir/remainder.c26", '-o', "$dir/remainder.s26") == 0
   or die "failed to compile remainder fixture\n";
open my $out, '<', "$dir/remainder.s26" or die $!;
my $asm = do { local $/; <$out> };
sub body {
   my ($name) = @_;
   $asm =~ /^\.proc \Q$name\E\n(.*?)^\.endproc\n/ms or die "missing procedure $name\n";
   return $1;
}
my $direct = body('inplace');
$direct =~ /ldx #8\n.*asl\s+dividend\n.*rol a\n.*sbc\s+divisor\n.*dex\n.*bne \@remainder_bit_/s
   && $direct !~ /jsr|__vcsc_scratch/ or die "missing bounded in-place remainder loop\n$direct";
for my $fn (qw(object_alias separate_output side_effect)) {
   my $fallback = body($fn);
   $fallback =~ /jsr\s+_div8\b/ && $fallback !~ /\@remainder_bit_/
      or die "unsafe in-place reduction in $fn\n$fallback";
}
print "direct byte remainder codegen passed\n";
