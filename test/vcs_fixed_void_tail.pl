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
   my $ram_select = $mapper eq '3F' ? '' : "      lda #0\n      sta \$3e";
   open my $f, '>', "$base.c26" or die $!;
   print $f <<"SOURCE";
instantiate "$mapper/mapper.c26" as mapper (VCS_${mapper}_BANKS:=4)
uint8_t hits;
uint8_t argument_result;
uint8_t spill;
uint8_t flag;
uint8_t pointer[2];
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
bank3 void chain_leaf(void) {
   asm {
      sty spill
      lda #1
      sta \$3f
$ram_select
      lda #0
      sta pointer
      lda #16
      sta pointer+1
      ldy #0
      lda (pointer),y
      ldy spill
      sty \$3f
   }
}
bank3 void chain_entry(void) {
   asm {
      lda flag
      beq \@direct
      ldy #0
      jmp chain_leaf
      \@direct:
   }
}
bank3 void stack_reader(void) {
   asm {
      tsx
      stx spill
   }
}
bank3 void raw_stack_reader(void) {
   asm {
      lda \$0100
      sta spill
   }
}
bank3 void stack_wrapper(void) {
   asm {
      jmp stack_reader
   }
}
bank3 void nested_call(void) {
   asm {
      jsr assembly_leaf
   }
}
bank3 void stack_push(void) {
   asm {
      pha
      pla
   }
}
bank3 void indirect_jump(void) {
   asm {
      jmp (pointer)
   }
}
bank3 void bad_restore(void) {
   asm {
      lda flag
      beq \@return
      lda #1
      sta \$3f
      \@return:
   }
}
bank3 void bad_spill(void) {
   asm {
      sty spill
      lda #1
      sta spill
      ldy spill
      sty \$3f
   }
}
bank3 void address_immediate(void) {
   asm {
      lda #0
      sta spill
      lda #<spill
      sta \$3f
   }
}
bank3 void unknown_read(void) {
   asm {
      lda (pointer),y
   }
}
bank3 void unknown_write(void) {
   asm {
      sta (pointer),y
   }
}
bank3 void loop(void) {
   asm {
      \@again:
      jmp \@again
   }
}
bank0 void chain_tail(void) {
   chain_entry();
}
bank0 void stack_tail(void) {
   stack_reader();
}
bank0 void raw_stack_tail(void) {
   raw_stack_reader();
}
bank0 void stack_wrapper_tail(void) {
   stack_wrapper();
}
bank0 void nested_call_tail(void) {
   nested_call();
}
bank0 void stack_push_tail(void) {
   stack_push();
}
bank0 void indirect_jump_tail(void) {
   indirect_jump();
}
bank0 void bad_restore_tail(void) {
   bad_restore();
}
bank0 void bad_spill_tail(void) {
   bad_spill();
}
bank0 void address_immediate_tail(void) {
   address_immediate();
}
bank0 void unknown_read_tail(void) {
   unknown_read();
}
bank0 void unknown_write_tail(void) {
   unknown_write();
}
bank0 void loop_tail(void) {
   loop();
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
bank0 void mixed_calls(void) {
   resident();
   hits++;
   resident();
}
bank0 void probe(void) {
   explicit_tail();
   implicit_tail();
   argument_tail(73);
   switched_tail();
   worker_tail();
   write_tail();
   assembly_tail();
   flag := 0;
   chain_tail();
   flag := 1;
   chain_tail();
   bad_restore_tail();
   non_tail();
   branch_tail(0);
   branch_tail(1);
   two_tails(0);
   two_tails(1);
   mixed_calls();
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
   for my $name ('explicit_tail', 'implicit_tail', 'assembly_tail', 'chain_tail') {
      my $at = symbol($map, $name) - 0x1000;
      ord(substr($rom, $at, 1)) == 0x4c or die "$mapper $name not JMP";
      my $target = $name eq 'assembly_tail' ? 'assembly_leaf' : $name eq 'chain_tail' ? 'chain_entry' : 'resident';
      unpack('v', substr($rom, $at + 1, 2)) == symbol($map, $target)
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
   $map =~ /^  EDGE chain_tail -> chain_entry slots=0 /m or die "$mapper tail frame still charged";
   $map =~ /^  EDGE mixed_calls -> resident slots=[12] /m or die "$mapper mixed ordinary/tail edge undercounted";
   for my $name ('switched_tail', 'worker_tail', 'write_tail', 'non_tail',
      'stack_tail', 'raw_stack_tail', 'bad_restore_tail', 'bad_spill_tail',
      'unknown_read_tail', 'unknown_write_tail', 'loop_tail',
      'stack_wrapper_tail', 'nested_call_tail', 'stack_push_tail', 'indirect_jump_tail',
      'address_immediate_tail') {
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
   ($memory{symbol($map, 'hits')} // -1) == 14 or die "$mapper return/mapping behavior";
   ($memory{symbol($map, 'argument_result')} // -1) == 73 or die "$mapper argument behavior";
}
my $local = "$tmp/same-fixed";
open my $f, '>', "$local.c26" or die $!;
print {$f} <<'SOURCE';
instantiate "3E/mapper.c26" as mapper (VCS_3E_BANKS:=4)
align(256) noinit swapram uint8_t mapped[96];
uint8_t pointer_bytes[2];
uint8_t result;
uint8_t ram_select @[none/0x3e];
uint8_t swapram_bank(uint8_t *object);
uint8_t *swapram_read_addr(uint8_t *object);

bank3 void reader(void) {
   asm {
       ldy #32
       lda (pointer_bytes),y
       sta.z result
       bcc @finish
       iny
       lda (pointer_bytes),y
       sta.z result
       @finish:
       lda #1
      sta $3f
   }
}
bank3 void stack_observer(void) {
   asm {
      tsx
      stx.z result
   }
}
bank3 void unsafe_branch_reader(void) {
   asm {
      lda.z result
      beq @read
      lda #1
      sta.z pointer_bytes + 1
      @read:
      ldy #0
      lda (pointer_bytes),y
      sta.z result
   }
}
bank3 void prepare(void) {
   ram_select := swapram_bank(mapped);
   pointer_bytes[0] := (uint8_t)(uint16_t)swapram_read_addr(mapped);
   pointer_bytes[1] := (uint8_t)((uint16_t)swapram_read_addr(mapped) >> 8);
   reader();
}
bank3 void unknown(void) {
   reader();
}
bank3 void mixed_branch(void) {
   pointer_bytes[0] := 128;
   pointer_bytes[1] := 16;
   unsafe_branch_reader();
}
bank3 void stack_alias(void) {
   pointer_bytes[0] := 128;
   pointer_bytes[1] := 5;
   reader();
}
bank3 void cartridge_wrap(void) {
   pointer_bytes[0] := 255;
   pointer_bytes[1] := 31;
   reader();
}
bank3 void observed(void) {
   stack_observer();
}
bank3 void aliased_entry(void) {
   pointer_bytes[0] := 0;
   pointer_bytes[1] := 0x10;
   reader();
}
bank3 void interior_reference(void) {
   asm {
      .word aliased_entry + 4
   }
}
bank3 void main(void) {
   prepare();
   while (1) { }
}
SOURCE
close $f;
run("$repo/driver/vcsc", '-I', "$repo/libraries/vcs", '-Map', "$local.map",
   "$local.c26", '-o', "$local.bin");
my $local_map = load("$local.map");
my $local_rom = load("$local.bin");
for my $name (qw(prepare unknown mixed_branch stack_alias cartridge_wrap observed aliased_entry)) {
   $local_map =~ /CODE\.bank3\.__vcsc_function\$\Q$name\E load=\$([0-9A-F]+) size=\$([0-9A-F]+)/i
      or die "missing same-fixed layout for $name";
   my $at = 3 * 2048 + hex($1) - 0x1800 + hex($2) - 4;
   my $op = $name eq 'prepare' ? 0x4c : 0x20;
    my $target = $name eq 'observed' ? 'stack_observer' :
       $name eq 'mixed_branch' ? 'unsafe_branch_reader' : 'reader';
   substr($local_rom, $at, 4) eq pack('CvC', $op, symbol($local_map, $target), 0x60)
      or die "$name has wrong same-fixed transfer";
   my $slots = $op == 0x4c ? 0 : 1;
   $local_map =~ /^  EDGE \Q$name\E -> \Q$target\E slots=$slots /m
      or die "$name has wrong stack charge";
}
print "fixed void tails passed\n";
