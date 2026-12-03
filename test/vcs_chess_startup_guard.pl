#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 120
# expectexit: 0
# expectstdout: chess startup guard: exact bytes and exhaustive rank/timer gating ok
# CC0-1.0. Independent oracle for the production startup guard, not source text.
use strict;
use warnings;
my ($repo, $tmp) = @ARGV;
system($^X, "$repo/examples/06_games/chess/build.pl", "$tmp/rom") == 0
   or die "startup ROM build failed\n";
sub load {
   open my $f, '<:raw', $_[0] or die $!;
   local $/;
   return <$f>;
}
my $map = load("$tmp/rom/chess.map");
my $rom = load("$tmp/rom/vcs_chess.3e.bin");
$map =~ /CODE\.bank7\.__vcsc_function\$startup_work\s+load=\$([0-9a-f]+)\s+size=\$008B\b/i
   or die "startup_work must remain exactly 139 bytes\n";
my $entry = hex($1);
sub symbol {
   my ($name) = @_;
   $map =~ /^\s+\$([0-9a-f]+)\s+\Q$name\E\s+\//mi or die "missing $name\n";
   return hex($1);
}
my $rank_address = symbol('rank');
my $pending_address = symbol('ui_pending');
$rank_address < 256 && $pending_address < 256 or die "guard operands must be zero page\n";
my $guard = substr($rom, 7 * 2048 + $entry - 0x1800, 16);
$guard eq pack('C*', 0xa5, $rank_address, 0xc9, 18, 0xf0, 7,
   0xad, 0x84, 2, 0xc9, 35, 0xb0, 1, 0x60, 0xe6, $pending_address)
   or die "startup guard must retain its original 16-byte instruction sequence\n";
my @code = unpack('C*', $guard);
# Execute the actual guard bytes. Only its eight opcodes are needed; unknown
# instructions fail closed. Track RIOT reads separately from ordinary RAM.
sub execute_guard {
   my ($rank, $timer, $pending) = @_;
   my ($pc, $a, $carry, $zero, $reads, $returned) = (0, 0, 0, 0, 0, 0);
   while ($pc < @code) {
      my $op = $code[$pc++];
      if ($op == 0xa5) {
         $code[$pc++] == $rank_address or die 'unexpected RAM load';
         $a = $rank;
      }
      elsif ($op == 0xad) {
         ($code[$pc++] | $code[$pc++] << 8) == 0x284 or die 'unexpected hardware read';
         $a = $timer;
         $reads++;
      }
      elsif ($op == 0xc9) {
         my $rhs = $code[$pc++];
         $carry = $a >= $rhs;
         $zero = $a == $rhs;
      }
      elsif ($op == 0xf0 || $op == 0xb0) {
         my $displacement = $code[$pc++];
         $displacement -= 256 if $displacement & 128;
         $pc += $displacement if $op == 0xf0 ? $zero : $carry;
      }
      elsif ($op == 0x60) {
         $returned = 1;
         last;
      }
      elsif ($op == 0xe6) {
         $code[$pc++] == $pending_address or die 'unexpected RAM write';
         $pending = ($pending + 1) & 255;
      }
      else {
         die "unexpected guard opcode $op\n";
      }
   }
   return ($pending, $reads, $returned);
}
for my $rank (0..255) {
   for my $timer (0..255) {
      for my $pending (0, 255) {
         my ($actual, $reads, $returned) = execute_guard($rank, $timer, $pending);
         my $ready = $rank != 18 && $timer >= 35;
         $actual == (($pending + $ready) & 255) && $returned == !$ready
            && $reads == ($rank != 18)
            or die "startup gating mismatch: $rank/$timer/$pending\n";
      }
   }
}
for my $pending (0..255) {
   my ($actual) = execute_guard(0, 35, $pending);
   $actual == (($pending + 1) & 255) or die 'pending wrap mismatch';
}
my $offset_address = symbol('offset');
$offset_address < 255 or die 'completion word must fit in zero page';
my $routine = substr($rom, 7 * 2048 + $entry - 0x1800, 139);
my $completion_start = index($routine, pack('C*', 0xa5, $offset_address + 1, 0xd0));
$completion_start >= 0 or die 'missing high-byte-first completion guard';
my $done = 138 - $completion_start;
substr($routine, 138, 1) eq pack('C', 0x60) or die 'completion target must be final RTS';
my @completion = unpack('C*', substr($routine, $completion_start, 14));
pack('C*', @completion) eq pack('C*',
   0xa5, $offset_address + 1, 0xd0, $done - 4,
   0xa5, $offset_address, 0xc9, 9, 0xd0, $done - 10,
   0xe6, $rank_address, 0xe6, $rank_address)
   or die 'completion guard must retain its original 14-byte instruction sequence';
sub execute_completion {
   my ($word, $rank) = @_;
   my ($pc, $a, $zero, $reads) = (0, 0, 0, 0);
   while ($pc < @completion) {
      my $op = $completion[$pc++];
      if ($op == 0xa5) {
         my $address = $completion[$pc++];
         $a = $address == $offset_address + 1 ? $word >> 8 : $word & 255;
         $zero = $a == 0;
         $reads++;
      }
      elsif ($op == 0xc9) {
         $zero = $a == $completion[$pc++];
      }
      elsif ($op == 0xd0) {
         my $delta = $completion[$pc++];
         $delta -= 256 if $delta & 128;
         $pc += $delta unless $zero;
      }
      elsif ($op == 0xe6) {
         $completion[$pc++] == $rank_address or die 'unexpected completion write';
         $rank = ($rank + 1) & 255;
         $zero = $rank == 0;
      }
      else {
         die "unexpected completion opcode $op";
      }
   }
   $pc == 14 || $pc == $done or die 'unexpected completion destination';
   return ($rank, $pc == 14, $reads);
}
for my $word (0..65535) {
   my ($rank, $completed, $reads) = execute_completion($word, 37);
   $rank == (37 + 2 * ($word == 9)) && $completed == ($word == 9) &&
      $reads == ($word < 256 ? 2 : 1) or die "completion mismatch at $word";
}
for my $before (0..255) {
   my ($rank, $completed) = execute_completion(9, $before);
   $rank == (($before + 2) & 255) && $completed or die 'completion rank wrap mismatch';
}
print "chess startup guard: exact bytes and exhaustive rank/timer gating ok\n";
