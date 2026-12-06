#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 120
# expectstdout: fixed void tails passed
# expectexit: 0
# CC0-1.0.
use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
use IPC::Open3;
use Symbol qw(gensym);
my ($repo, $tmp) = @ARGV;
$repo = abs_path($repo);
make_path($tmp);
sub load {
   open my $f, '<:raw', $_[0] or die "$! $_[0]";
   local $/;
   return <$f>;
}
sub run {
   my $err = gensym;
   my $pid = open3(my $in, my $out, $err, @_);
   close $in;
   local $/;
   my $stdout = <$out> // '';
   my $stderr = <$err> // '';
   waitpid($pid, 0);
   $? == 0 or die "@_: $stdout\n$stderr";
   return $stdout;
}
sub symbol {
   my ($map, $name) = @_;
   $map =~ /^\s*\$([0-9a-f]+)\s+\Q$name\E\s/mi or die "missing $name";
   return hex($1);
}
for my $mapper ('3E', '3F', '3EX') {
   my $base = "$tmp/$mapper";
   open my $f, '>', "$base.c26" or die $!;
   print $f <<"SOURCE";
instantiate "$mapper/mapper.c26" as mapper (VCS_${mapper}_BANKS:=4)
uint8_t hits;
uint8_t argument_result;
uint8_t selector\@[none/0x3f];
bank3 void resident(void) {
   hits++;
}
bank3 void arguments(uint8_t value) {
   argument_result := value;
}
bank1 void switched(void) {
   hits++;
}
bank3 void worker(void) {
   switched();
}
bank3 void mapping_write(void) {
   selector := 1;
}
bank3 void assembly_leaf(void) {
   asm {
      nop
   }
}
bank0 void explicit_tail(void) {
   resident();
   return;
}
bank0 void implicit_tail(void) {
   resident();
}
bank0 void argument_tail(uint8_t value) {
   arguments(value);
}
bank0 void switched_tail(void) {
   switched();
}
bank0 void worker_tail(void) {
   worker();
}
bank0 void write_tail(void) {
   mapping_write();
}
bank0 void assembly_tail(void) {
   assembly_leaf();
}
bank0 void non_tail(void) {
   resident();
   hits++;
}
bank0 void branch_tail(uint8_t flag) {
   if (flag) {
      resident();
      return;
   }
   hits++;
}
bank0 void two_tails(uint8_t flag) {
   if (flag) {
      resident();
      return;
   }
   resident();
   return;
}
bank0 void probe(void) {
   explicit_tail();
   implicit_tail();
   argument_tail(73);
   switched_tail();
   worker_tail();
   write_tail();
   assembly_tail();
   non_tail();
   branch_tail(0);
   branch_tail(1);
   two_tails(0);
   two_tails(1);
   hits++;
}
bank3 void simulator_done(void) {
   asm {
      \@forever:
      jmp \@forever
   }
}
bank3 void main(void) {
   hits := 0;
   probe();
   simulator_done();
}
SOURCE
   close $f;
   run("$repo/driver/vcsc", '-I', "$repo/libraries/vcs", '-Map', "$base.map",
      "$base.c26", '-o', "$base.bin");
   my $map = load("$base.map");
   my $rom = load("$base.bin");
   for my $name ('explicit_tail', 'implicit_tail') {
      my $at = symbol($map, $name) - 0x1000;
      ord(substr($rom, $at, 1)) == 0x4c or die "$mapper $name not JMP";
      unpack('v', substr($rom, $at + 1, 2)) == symbol($map, 'resident')
         or die "$mapper $name wrong target";
   }
   my $at = symbol($map, 'argument_tail') - 0x1000;
   $map =~ /CODE\.bank0\.__vcsc_function\$argument_tail load=\$[0-9a-f]+ size=\$([0-9a-f]+)/i
      or die 'missing argument tail layout';
   my $body = substr($rom, $at, hex($1));
   index($body, pack('Cv', 0x4c, symbol($map, 'arguments'))) >= 0
      or die "$mapper argument tail not JMP";
   $map =~ /CODE\.bank0\.__vcsc_function\$two_tails load=\$[0-9a-f]+ size=\$([0-9a-f]+)/i
      or die 'missing multiple-tail layout';
   $body = substr($rom, symbol($map, 'two_tails') - 0x1000, hex($1));
   my $jump = pack('Cv', 0x4c, symbol($map, 'resident'));
   my $first = index($body, $jump);
   $first >= 0 && index($body, $jump, $first + 3) >= 0
      or die "$mapper later tail marker not rebased";
   for my $name ('switched_tail', 'worker_tail', 'write_tail', 'assembly_tail', 'non_tail') {
      my $at = symbol($map, $name) - 0x1000;
      ord(substr($rom, $at, 1)) == 0x20 or die "$mapper $name lost safe fallback";
   }
   my $dump = run("$repo/simulator/vcsc-sim", '--map', "$base.map",
      sprintf('--stop-pc=0x%04x', symbol($map, 'simulator_done')),
      '--dump-on-stop', "$base.bin");
   my %memory;
   for my $line (split /\n/, $dump) {
      next unless $line =~ /^:([0-9a-f]{2})([0-9a-f]{4})00([0-9a-f]*)[0-9a-f]{2}$/i;
      my ($n, $addr, $bytes) = (hex($1), hex($2), $3);
      for my $i (0 .. $n - 1) {
         $memory{$addr + $i} = hex(substr($bytes, 2 * $i, 2));
      }
   }
   ($memory{symbol($map, 'hits')} // -1) == 11 or die "$mapper return/mapping behavior";
   ($memory{symbol($map, 'argument_result')} // -1) == 73 or die "$mapper argument behavior";
}
print "fixed void tails passed\n";
