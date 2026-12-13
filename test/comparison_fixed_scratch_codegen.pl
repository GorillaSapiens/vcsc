#!/usr/bin/env perl
# runner: perl @FILE@ @VCSC_CC1@ @TEST_ROOT@
# phase: compile
# expectstdout: comparison fixed scratch codegen passed
# expectexit: 0

# Signed fixed-width comparisons compare sign-flipped high bytes, reusing the
# RHS high scratch byte, then fall back to ordinary byte compares.  The 32-bit
# form uses the same rule.  Unsigned comparisons never flip the sign bit.

use strict;
use warnings;
use File::Spec;
use File::Temp qw(tempdir);

my ($cc1, $test_root) = @ARGV;
die "usage: $0 vcsc-cc1 test_root\n" if !defined $cc1 || !defined $test_root;

my $tmp = tempdir('VCSC_compare_scratch_XXXX', TMPDIR => 1, CLEANUP => 1);
my $src = File::Spec->catfile($tmp, 'compare.c26');
my $asm = File::Spec->catfile($tmp, 'compare.s26');

open my $fh, '>', $src or die "write $src: $!\n";
print {$fh} <<'C26';
include "machine_6502.c26"
void s16(int16_t a, int16_t b) { if (a < b) { } }
void u16(uint16_t a, uint16_t b) { if (a < b) { } }
void s32(int32_t a, int32_t b) { if (a < b) { } }
void u32(uint32_t a, uint32_t b) { if (a < b) { } }
void goto_s16(int16_t a, int16_t b) { if (a < b) { goto out; } a := 1; out:; }
void shared_s16(int16_t a, int16_t b, int16_t score) {
   if (a < score) { a := score; }
   if (b < score) { b := score; }
}
void changing_s16(int16_t a, int16_t b, int16_t score) {
   if (a < score) { score := a; }
   if (b < score) { b := score; }
}
int16_t external_score;
void change_score(int16_t score) { external_score := score; }
void calling_s16(int16_t a, int16_t b) {
   if (a < external_score) { change_score(a); }
   if (b < external_score) { b := external_score; }
}
void main(void) { }
C26
close $fh or die "close $src: $!\n";

system($cc1, '-quiet', '-I', $test_root, $src, '-o', $asm) == 0
   or die "compile comparison source failed\n";

open my $afh, '<', $asm or die "read $asm: $!\n";
my $assembly = do { local $/; <$afh> };
close $afh;

sub block {
   my ($name) = @_;
   $assembly =~ /^\.proc \Q$name\E\n(.*?)^\.endproc\n/ms
      or die "missing .proc $name\n";
   return $1;
}

for my $case ([ 's16', 2, 1 ], [ 'u16', 2, 0 ],
              [ 's32', 4, 1 ], [ 'u32', 4, 0 ]) {
   my ($name, $size, $signed) = @$case;
   my $body = block($name);
   $body !~ /\@cmp_same_sign_/ or die "$name kept the old sign branch\n";
   $body !~ /^\s+lda\s+#\$0[01]/m or die "$name materialized the comparison result\n";
   $body !~ /jsr\s+_(?:lt|push|pop)/ or die "$name used a machine helper\n";
   my @cmps = ($body =~ /^\s+cmp\s+__vcsc_scratch_\w+(?:\s*\+\s*\d+)?/mg);
   my $expected_cmps = $signed ? 1 : 0;
   @cmps == $expected_cmps
      or die "$name emitted " . scalar(@cmps) . " scratch compares, expected $expected_cmps\n";
   my @flips = ($body =~ /^\s+eor\s+#\$80/mg);
   @flips == ($signed ? 2 : 0)
      or die "$name emitted " . scalar(@flips) . " sign flips, expected " . ($signed ? 2 : 0) . "\n";
}

my $goto_body = block('goto_s16');
$goto_body =~ /bcc \@user_out/ or die "goto condition did not branch directly to its target\n";
$goto_body !~ /jmp \@user_out/ or die "goto condition still routed through a jump\n";

for my $case (['shared_s16', 3], ['changing_s16', 4], ['calling_s16', 4]) {
   my ($name, $expected) = @$case;
   my @flips = (block($name) =~ /^\s+eor\s+#\$80/mg);
   @flips == $expected or die "$name expected $expected high-byte sign flips, got " . scalar(@flips) . "\n";
}

print "comparison fixed scratch codegen passed\n";
