#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: compile
# expectstdout: contextual integer literal range ok
# expectexit: 0

use strict;
use warnings;
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);

my ($repo, $tmp) = @ARGV;
my $cc1 = File::Spec->catfile($repo, 'compiler', 'vcsc-cc1');
my $include = File::Spec->catdir($repo, 'test');

sub compile_case {
   my ($name, $code, $diagnostic) = @_;
   my $src = File::Spec->catfile($tmp, "$name.c26");
   my $out = File::Spec->catfile($tmp, "$name.s26");
   open(my $fh, '>', $src) or die "cannot write $src: $!\n";
   print {$fh} qq{include "machine_6502.c26"\n$code\n};
   close($fh) or die "cannot close $src: $!\n";
   my $err = gensym();
   my $pid = open3(my $in, my $stdout, $err, $cc1, '-quiet', '-I', $include, '-o', $out, $src);
   close($in);
   local $/;
   my $log = (<$stdout> // '') . (<$err> // '');
   waitpid($pid, 0);
   my $status = $?;
   if (defined($diagnostic)) {
      die "$name: expected an error containing '$diagnostic'\n$log"
         unless ($status >> 8) && index($log, $diagnostic) >= 0;
   }
   else {
      die "$name: expected success\n$log" if $status;
   }
}

my $signed = "outside the range of 'int8_t'";
compile_case('positive', 'int8_t value := 200; void main(void) {}', $signed);
compile_case('negative', 'int8_t value := -200; void main(void) {}', $signed);
compile_case('local', 'void main(void) { int8_t value := -200; }', $signed);
compile_case('assign', 'int8_t value; void main(void) { value := 200; }', $signed);
compile_case('compare', 'int8_t value; void main(void) { if (value < 200) { value := 0; } }', $signed);
compile_case('reverse_compare', 'int8_t value; uint8_t flag; void main(void) { flag := -200 <= value; }', $signed);
compile_case('folded_compare', 'const int8_t value := 5; uint8_t flag; void main(void) { flag := value < 200; }', $signed);
compile_case('unsigned_negative', 'uint8_t value := -1; void main(void) {}', "outside the range of 'uint8_t'");

compile_case('bounds_and_casts', <<'C26', undef);
int8_t low := -128;
int8_t high := 127;
int8_t wrapped := (int8_t)200;
uint8_t byte_value := (uint8_t)-1;

void main(void) {
   int8_t local_value := (int8_t)-200;
   if (local_value < (int8_t)200) { local_value := -128; }
}
C26

print "contextual integer literal range ok\n";
