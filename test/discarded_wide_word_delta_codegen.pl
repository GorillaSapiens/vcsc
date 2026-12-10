#!/usr/bin/env perl
# runner: perl @FILE@ @VCSC_CC1@ @TEST_ROOT@
# phase: compile
# expectstdout: discarded wide word delta codegen passed
# expectexit: 0

# Every ordering of four bytes in a `low | (mid << 8) | ...` expression must
# lower to one carry-chained in-place update.  BCD storage is deliberately
# excluded: decimal arithmetic needs the existing SED/CLD path, not binary ADC.

use strict;
use warnings;
use File::Spec;
use File::Temp qw(tempdir);

my ($cc1, $test_root) = @ARGV;
die "usage: $0 vcsc-cc1 test_root\n" if !defined $cc1 || !defined $test_root;

my @permutations;
sub permute {
   my ($prefix, @rest) = @_;
   if (!@rest) {
      push @permutations, $prefix;
      return;
   }
   for my $i (0 .. $#rest) {
      permute($prefix . $rest[$i], @rest[0 .. $i - 1], @rest[$i + 1 .. $#rest]);
   }
}
permute('', 0, 1, 2, 3);
@permutations == 24 or die "expected 24 permutations, got " . scalar(@permutations) . "\n";

my $tmp = tempdir('VCSC_wide_word_delta_XXXX', TMPDIR => 1, CLEANUP => 1);
my $src = File::Spec->catfile($tmp, 'wide.c26');
my $asm = File::Spec->catfile($tmp, 'wide.s26');

open my $fh, '>', $src or die "write $src: $!\n";
print {$fh} qq{include "machine_6502.c26"\n\n};
print {$fh} qq{uint32_t total;\nuint8_t colors[4];\nbcd16_t bcd_total;\nbcd16_t bcd_delta;\n\n};
for my $index (0 .. $#permutations) {
   my @bytes = split //, $permutations[$index];
   my @terms = map { "((uint32_t)colors[$bytes[$_]] << " . (8 * $_) . ")" } 0 .. 3;
   my $value = join(' | ', @terms);
   print {$fh} "void add_$index(void) { total += $value; }\n";
   print {$fh} "void sub_$index(void) { total -= $value; }\n";
}
print {$fh} "void bcd_update(void) { bcd_total += bcd_delta; }\n";
print {$fh} "void main(void) {}\n";
close $fh or die "close $src: $!\n";

system($cc1, '-quiet', '-I', $test_root, $src, '-o', $asm) == 0
   or die "compile wide word delta source failed\n";

open my $afh, '<', $asm or die "read $asm: $!\n";
my $assembly = do { local $/; <$afh> };
close $afh;

sub block {
   my ($name) = @_;
   $assembly =~ /^\.proc \Q$name\E\n(.*?)^\.endproc\n/ms
      or die "missing .proc $name\n";
   return $1;
}

for my $index (0 .. $#permutations) {
   my @bytes = split //, $permutations[$index];
   for my $case (["add_$index", 'adc'], ["sub_$index", 'sbc']) {
      my ($name, $opcode) = @$case;
      my $body = block($name);
      $body !~ /__vcsc_scratch_/ or die "$name still uses expression scratch\n";
      my @ops = ($body =~ /^\s+\Q$opcode\E\s+(\S.*)$/mg);
      @ops == 4 or die "$name emitted " . scalar(@ops) . " $opcode operations, expected 4\n";
      for my $byte (0 .. 3) {
         my $want = $bytes[$byte] ? "colors + $bytes[$byte]" : 'colors';
         $ops[$byte] eq $want or die "$name byte $byte used '$ops[$byte]', expected '$want'\n";
      }
   }
}

my $bcd = block('bcd_update');
$bcd =~ /\bsed\b/ or die "BCD update lost its decimal-adjust path\n";
$bcd !~ /^\s+adc\s+bcd_delta/m or die "BCD update used binary carry chaining\n";

print "discarded wide word delta codegen passed\n";
