#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 180
# expectstdout: 3E+ swapram acceptance passed
# expectexit: 0

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);

my ($repo, $tmp) = @ARGV;
$repo = abs_path($repo);
make_path($tmp);
$tmp = abs_path($tmp);
my $driver = "$repo/driver/vcsc";
my $sim = "$repo/simulator/vcsc-sim";
my $profile = 'instantiate "3E+/mapper.c26" as mapper (VCS_3EPLUS_BANKS:=4)' . "\n";

sub slurp {
   open my $fh, '<:raw', $_[0] or die "read $_[0]: $!\n";
   local $/;
   return <$fh> // '';
}

sub run {
   my ($log, @cmd) = @_;
   my $pid = fork();
   defined($pid) or die "fork: $!\n";
   if (!$pid) {
      open STDOUT, '>', $log or die "write $log: $!\n";
      open STDERR, '>&', \*STDOUT or die "redirect: $!\n";
      exec @cmd or die "exec @cmd: $!\n";
   }
   waitpid($pid, 0) == $pid or die "waitpid: $!\n";
   return $?;
}

sub symbol {
   my ($map, $name) = @_;
   $map =~ /^\s*\$([0-9A-F]{4})\s+\Q$name\E\b/m or die "missing map symbol $name\n";
   return hex($1);
}

sub build {
   my ($name, $segment, $source) = @_;
   my $path = "$tmp/$name";
   open my $fh, '>', "$path.c26" or die "write $path.c26: $!\n";
   print {$fh} $profile, $source;
   close $fh or die "close $path.c26: $!\n";
   my @define = defined($segment) ? ("-DVCS_3EPLUS_SWAPRAM_SEGMENT=$segment") : ();
   return run("$path.build.log", $driver, '-I', "$repo/libraries/vcs", @define,
      '-Map', "$path.map", '--no-list', '--no-sym', '--no-cfg', '-o', "$path.bin", "$path.c26");
}

sub simulate {
   my ($name, $segment, $source) = @_;
   my $path = "$tmp/$name";
   build($name, $segment, $source) == 0 or die "$name build failed:\n" . slurp("$path.build.log");
   my $map = slurp("$path.map");
   my $done = symbol($map, 'simulator_done');
   my $stack = symbol($map, '__call_stack_start');
   my $trap = sprintf('--trap-stack-push=0x0100-0x%04X', 0x100 + $stack - 1);
   my $log = "$path.trace";
   run($log, $sim, '--map', "$path.map", '--vcs-riot', '--trace=2', '--max-cycles=100000',
      sprintf('--stop-pc=0x%04X', $done), $trap, '--dump-on-stop', "$path.bin") == 0
      or die "$name simulator failed (see $log)\n";
   my $trace = slurp($log);
   my %memory;
   while ($trace =~ /^:([0-9A-F]{2})([0-9A-F]{4})00([0-9A-F]+)$/mg) {
      my ($len, $addr, $data) = (hex($1), hex($2), $3);
      @memory{$addr .. $addr + $len - 1} = unpack('C*', pack('H*', substr($data, 0, $len * 2)));
   }
   my $failure = $memory{symbol($map, 'failure')};
   defined($failure) && $failure == 0 or die "$name did not pass (see $log)\n";
   return ($map, $trace);
}

my $main = <<'SRC';
uint8_t failure;
uint8_t swapram_bank(uint8_t *object);
uint8_t *swapram_read_addr(uint8_t *object);
uint8_t *swapram_write_addr(uint8_t *object);
bank0 void simulator_done(void) { while (1) { } }
bank0 void main(void) {
   slot[0] := 0x5a;
   slot[511] := 0xa5;
   if (slot[0] != 0x5a || slot[511] != 0xa5) { failure := 1; }
   if (swapram_bank(slot) != SELECTOR ||
       (uint16_t)swapram_read_addr(slot) != READ_ALIAS ||
       (uint16_t)swapram_write_addr(slot) != WRITE_ALIAS) { failure := 2; }
   asm jmp simulator_done;
}
SRC

for my $segment (0 .. 3) {
   my $read = 0x1000 + $segment * 0x400;
   my $write = $read + 0x200;
   for my $bank (0 .. 63) {
      my $id = 64 * $segment + $bank;
      my $name = sprintf('selector-%02x', $id);
      my $prefix = join('', map { "noinit swapram uint8_t pad$_\[512];\n" } 0 .. $bank - 1);
      my $case = $main;
      $case =~ s/\bSELECTOR\b/$id/;
      $case =~ s/\bREAD_ALIAS\b/$read/;
      $case =~ s/\bWRITE_ALIAS\b/$write/;
      my ($map, $trace) = simulate($name, $segment || undef,
         $prefix . "noinit swapram uint8_t slot[512];\n" . $case);
      my $logical = sprintf('%05X', $id * 512);
      my $windows = sprintf('read_window=$%04X write_window=$%04X', $read, $write);
      $map =~ /\$slot logical=\$$logical swapram-bank=$id swapram-offset=\$0000 size=\$0200\b/ &&
      $map =~ /logical_size=\$08000 .*bank_size=\$0200 banks=64 \Q$windows\E/m
         or die "$name has incorrect swapram placement\n";
      my @selectors = map { hex($_) } $trace =~ /^write \$([0-9a-f]{2}) -> \$003e$/mg;
      @selectors == 4 && !grep($_ != $id, @selectors)
         or die "$name emitted incorrect RAM selectors: @selectors\n";
      for my $pair ([$write, '5a'], [$write + 511, 'a5']) {
         my $addr = sprintf('%04x', $pair->[0]);
         $trace =~ /^write \$$pair->[1] -> \$$addr$/m or die "$name wrote the wrong alias\n";
      }
   }

   for my $size (1, 255, 256, 257, 511, 512) {
      my $source = "swapram uint8_t slot[$size];\n" . <<'SRC';
uint8_t failure;
bank0 void simulator_done(void) { while (1) { } }
bank0 void main(void) {
   if (slot[0] != 0) { failure := 1; }
   asm jmp simulator_done;
}
SRC
      my $name = "zero-$segment-$size";
      my (undef, $trace) = simulate($name, $segment, $source);
      my @writes = grep { $_ >= $write && $_ < $write + 512 }
         map { hex($_) } $trace =~ /^write \$00 -> \$([0-9a-f]{4})$/mg;
      join(',', @writes) eq join(',', $write .. $write + $size - 1)
         or die "$name zero-fill did not write exactly $size bytes\n";
   }

   # The caller may itself live in the window being replaced. It must
   # resume in the right ROM after both the helper and the outer bank call.
   my $caller = ('bank1', 'bank3', 'bank2', 'bank1')[$segment];
   my $restore = <<'SRC';
uint8_t failure;
uint8_t continued;
noinit swapram uint16_t words[4];
noinit swapram uint24_t wide;
noinit swapram uint32_t widest;
CALLER void worker(void) {
   uint8_t index := 3;
   words[index] := 0xcafe;
   wide := 0xabcdef;
   widest := 0x98765432;
   if (words[index] != 0xcafe || wide != 0xabcdef || widest != 0x98765432) { failure := 1; }
   continued := 0x5a;
}
bank0 void simulator_done(void) { while (1) { } }
bank0 void main(void) {
   worker();
   if (continued != 0x5a || words[3] != 0xcafe) { failure := 2; }
   asm jmp simulator_done;
}
SRC
   $restore =~ s/\bCALLER\b/$caller/;
   simulate("restore-$segment", $segment, $restore);
}

my $oversize = join('', map { "noinit swapram uint8_t pad$_\[512];\n" } 0 .. 63);
build('oversize', 3, $oversize . "noinit swapram uint8_t slot[512];\n" .
   "bank0 void main(void) { slot[0] := 1; while (1) { } }\n") != 0 &&
   slurp("$tmp/oversize.build.log") =~ /swapram region 'swapram' overflow .*capacity \$08000/
   or die "allocator did not reject more than 32 KiB of requested swapram\n";

print "3E+ swapram acceptance passed\n";
