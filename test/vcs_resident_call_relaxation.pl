#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 120
# expectstdout: resident call relaxation passed
# expectexit: 0
# CC0-1.0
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
   open my $f, '<:raw', $_[0] or die "$_[0]: $!";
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
   my @roms;
   for my $inline (0, 1) {
      my $base = "$tmp/$mapper-$inline";
      my $payload = $inline ? '.banktarget resident' : '';
       my $restore_payload = $inline ? '.banktarget restore_zero' : '';
       my $restore_y_payload = $inline ? '.banktarget restore_y_zero' : '';
      open my $f, '>', "$base.c26" or die $!;
      print $f <<"SOURCE";
instantiate "$mapper/mapper.c26" as mapper (VCS_${mapper}_BANKS:=4)
uint8_t hits;
uint8_t loops;
uint8_t marker;
uint8_t y_result;
uint8_t writer_byte;
uint8_t pointer[2];
bank3 void resident(void) {
   hits++;
}
bank1 void switched(void) {
   hits++;
}
// A resident body can leave a different lower bank selected. Both of these
// calls require their bridge even though the entry point is always visible.
bank3 void mapping_worker(void) {
   switched();
}
bank3 void restore_one(void) {
   asm {
      lda #1
      sta \$3f
   }
}
// This suffix restores bank zero, so only its bank-zero call may shrink.
bank3 void restore_zero(void) {
   asm {
      lda #0
      sta \$3f
   }
}
// The writer restores the caller with Y so the byte in A survives. The
// indexed store keeps this from qualifying as a mapper-neutral leaf.
bank3 void restore_y_zero(void) {
   asm {
      ldx #0
      sta writer_byte,x
      ldy #0
      sty \$3f
      cmp #0
   }
}
// A branch that skips the immediate load invalidates the suffix proof.
bank3 void bypass_y_restore(void) {
   asm {
      ldy #1
      bne \@store
      ldy #0
      \@store:
      sty \$3f
      cmp #0
   }
}
bank0 void y_probe(void) {
   asm {
      lda #128
      jsr restore_y_zero
      $restore_y_payload
      bmi \@result
      lda #0
      \@result:
      sta y_result
      jsr bypass_y_restore
      .banktarget bypass_y_restore
      inc hits
   }
}
bank1 void wrong_y_probe(void) {
   asm {
      lda y_result
      jsr restore_y_zero
      .banktarget restore_y_zero
      inc hits
   }
}
// An addressable inline payload must not be erased.
bank0 void protected_probe(void) {
   asm {
      lda #<\@payload
      sta pointer
      lda #>\@payload
      sta pointer+1
      jsr resident
      \@payload:
      .banktarget resident
   }
}
bank0 void probe(void) {
   asm {
      lda #2
      sta loops
      \@again:
      jsr resident
      $payload
      dec loops
      bne \@again
      lda #<\@after
      sta pointer
      lda #>\@after
      sta pointer+1
      jsr resident
      $payload
      jmp \@after
      .byte 0, 0, 0
      \@after:
      lda #73
      sta marker
      jsr switched
      .banktarget switched
      jsr mapping_worker
      .banktarget mapping_worker
      jsr restore_one
      .banktarget restore_one
      jsr restore_zero
      $restore_payload
      rts
   }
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
    y_probe();
    wrong_y_probe();
   restore_zero();
   simulator_done();
}
SOURCE
      close $f;
      run("$repo/driver/vcsc", '-I', "$repo/libraries/vcs", '-Map', "$base.map",
          "$base.c26", '-o', "$base.bin");
      my $map = load("$base.map");
      push @roms, load("$base.bin");
      # The resident calls shrink, but the selectable-bank inline call remains.
      $map =~ /CODE\.bank0\.__vcsc_function\$probe load=\$[0-9A-F]+ size=\$0037\b/
         or die "$mapper probe size did not retain exactly the unsafe payloads\n";
       $map =~ /CODE\.bank0\.__vcsc_function\$protected_probe load=\$[0-9A-F]+ size=\$000F\b/
          or die "$mapper removed an addressable payload\n";
       $map =~ /CODE\.bank0\.__vcsc_function\$y_probe load=\$[0-9A-F]+ size=\$0014\b/
          or die "$mapper failed to relax only the unconditional Y restore\n";
       $map =~ /CODE\.bank1\.__vcsc_function\$wrong_y_probe load=\$[0-9A-F]+ size=\$000B\b/
          or die "$mapper relaxed a restore to the wrong caller bank\n";
      my $dump = run("$repo/simulator/vcsc-sim", '--map', "$base.map",
         sprintf('--stop-pc=0x%04x', symbol($map, 'simulator_done')),
         '--dump-on-stop', "$base.bin");
      my %memory;
      for my $line (split /\n/, $dump) {
         next unless $line =~ /^:([0-9A-F]{2})([0-9A-F]{4})00([0-9A-F]*)[0-9A-F]{2}$/i;
         my ($n, $at, $bytes) = (hex($1), hex($2), $3);
         for my $i (0 .. $n - 1) {
            $memory{$at + $i} = hex(substr($bytes, 2 * $i, 2));
         }
      }
       ($memory{symbol($map, 'hits')} // -1) == 7 or die "$mapper call/return behavior";
       ($memory{symbol($map, 'marker')} // -1) == 73 or die "$mapper branch behavior";
       ($memory{symbol($map, 'y_result')} // -1) == 128 or die "$mapper Y restore lost A or its flags";
   }
   $roms[0] eq $roms[1] or die "$mapper relaxed ROM differs from direct-call oracle";
}

# A pinned bank must get credit for the removed three-byte record before the
# capacity check. This case fits exactly after relaxing the ordinary C call.
my $tight = "$tmp/tight";
open my $fixture, '>', "$tight.c26" or die $!;
print {$fixture} <<'C26';
instantiate "3E/mapper.c26" as mapper (VCS_3E_BANKS:=4)
bank0 const uint8_t padding[1914] := {1};
uint8_t hits;
noinit swapram uint8_t read_cell[1];
bank3 void restore(void) {
   asm {
      lda #.swapram_bank(read_cell)
      sta $3e
      ldy #0
      lda .swapram_read_addr(read_cell),x
      sty $3f
      sec
   }
}
bank3 void bypass_restore(void) {
   asm {
      ldy #2
      bne @load
      ldy #1
      @load:
      lda .swapram_read_addr(read_cell),x
      sty $3f
      sec
   }
}
bank1 void wrong_or_bypassed(void) {
   restore();
   bypass_restore();
   hits++;
}
bank0 void tight_probe(void) {
   restore();
   hits++;
}
bank3 void main(void) {
   tight_probe();
}
C26
close $fixture;
run("$repo/driver/vcsc", '-I', "$repo/libraries/vcs", '-Map', "$tight.map",
    "$tight.c26", '-o', "$tight.bin");
my $tight_map = load("$tight.map");
$tight_map =~ /CODE\.bank0\.__vcsc_function\$tight_probe load=\$[0-9A-F]+ size=\$0006\b/
   && $tight_map =~ /^\s+bank0\s+used=1920 bytes.*free=0 bytes/m
   or die "3E pinned bank must fit exactly after Y restore relaxation\n";
$tight_map =~ /CODE\.bank1\.__vcsc_function\$wrong_or_bypassed load=\$[0-9A-F]+ size=\$000F\b/
    or die "3E mapped read needs call records for a wrong caller or a skipped Y load\n";

for my $mapper ('3E', '3EX') {
   my $base = "$tmp/ram-cell-$mapper";
   open my $f, '>', "$base.c26" or die $!;
   print {$f} qq{instantiate "$mapper/mapper.c26" as mapper (VCS_${mapper}_BANKS:=4)\n};
   print {$f} <<'C26';
uint8_t caller_rom;
uint8_t hits;
noinit swapram uint8_t record[64];
bank3 void restore_input_y(void) {
   asm {
      sty.z caller_rom
      lda #.swapram_bank(record)
      sta $3e
      lda #0
      ldy.z caller_rom
      sty $3f
   }
}
bank0 void checked_literal_y(void) {
   asm {
      ldy #0
      jsr restore_input_y
      .banktarget restore_input_y
      beq @done
      inc hits
      @done:
   }
}
bank0 void skipped_literal_y(void) {
   asm {
      ldy #1
      bne @call
      ldy #0
      @call:
      jsr restore_input_y
      .banktarget restore_input_y
      beq @done
      inc hits
      @done:
   }
}
bank0 void wrong_literal_y(void) {
   asm {
      ldy #1
      jsr restore_input_y
      .banktarget restore_input_y
      beq @done
      inc hits
      @done:
   }
}
bank3 void write_loop(void) {
   asm {
      tay
      lda #.swapram_bank(record)
      sta $3e
      tya
      @again:
      sta .swapram_write_addr(record),x
      dex
      bne @again
      ldy.z caller_rom
      sty $3f
   }
}
bank3 void overwrite_rom(void) {
   asm {
      sta.z caller_rom
      ldy.z caller_rom
      sty $3f
   }
}
bank3 void write_once(void) {
   asm {
      tay
      lda #.swapram_bank(record)
      sta $3e
      tya
      sta .swapram_write_addr(record),x
      ldy.z caller_rom
      sty $3f
   }
}
bank3 void observe_stack(void) {
   asm {
      tsx
      ldy.z caller_rom
      sty $3f
   }
}
bank3 void skip_reload(void) {
   asm {
      bne @restore
      ldy.z caller_rom
      @restore:
      sty $3f
   }
}
bank0 void known_rom(void) {
   caller_rom := 0;
   $X := 3;
   $A := 42;
   write_loop();
   hits++;
}
bank0 void known_rom_asm(void) {
   asm {
      lda #0
      sta.z caller_rom
      ldx #3
      lda #42
      jsr write_loop
   }
   hits++;
}
bank0 void mixed_rom(void) {
   caller_rom := 0;
   $X := 3;
   $A := 42;
   write_loop();
   write_loop();
   hits++;
}
bank0 void known_repeat(void) {
   caller_rom := 0;
   $X := 3;
   $A := 42;
   asm {
      @again:
      jsr write_once
      .banktarget write_once
      dex
      bne @again
      ldx #5
      jsr write_once
      .banktarget write_once
   }
}
bank0 void changed_on_backedge(void) {
   asm {
      lda #0
      sta.z caller_rom
      ldx #3
      @again:
      jsr write_once
      .banktarget write_once
      lda #1
      sta.z caller_rom
      dex
      bne @again
   }
}
bank0 void conditional_second(void) {
   asm {
      lda #0
      sta.z caller_rom
      jsr write_once
      .banktarget write_once
      bne @second
      lda #1
      sta.z caller_rom
      @second:
      jsr write_once
      .banktarget write_once
   }
}
bank0 void unknown_rom(void) {
   write_loop();
   hits++;
}
bank0 void wrong_rom(void) {
   caller_rom := 1;
   write_loop();
   hits++;
}
bank0 void mutated_rom(void) {
   caller_rom := 0;
   overwrite_rom();
   hits++;
}
bank0 void stack_observer(void) {
   caller_rom := 0;
   observe_stack();
   hits++;
}
bank0 void bypassed_reload(void) {
   caller_rom := 0;
   skip_reload();
   hits++;
}
bank3 void main(void) {
   known_rom();
   known_rom_asm();
   known_repeat();
}
C26
   close $f;
   run("$repo/driver/vcsc", '-I', "$repo/libraries/vcs", '-Map', "$base.map",
       "$base.c26", '-o', "$base.bin");
   my $map = load("$base.map");
   for my $pin ([known_rom=>14], [known_rom_asm=>14], [mixed_rom=>20], [known_repeat=>20],
                 [changed_on_backedge=>20], [conditional_second=>20], [unknown_rom=>9], [wrong_rom=>13],
                [mutated_rom=>13], [stack_observer=>13], [bypassed_reload=>13],
                [checked_literal_y=>10], [skipped_literal_y=>17], [wrong_literal_y=>13]) {
      my ($name, $bytes) = @$pin;
      $map =~ /CODE\.bank0\.__vcsc_function\$\Q$name\E load=\$[0-9A-F]+ size=\$([0-9A-F]+)\b/
         && hex($1) == $bytes or die "$mapper $name did not preserve the expected mapper call form\n";
   }
   for my $name (qw(known_rom known_rom_asm)) {
      $map =~ /^  EDGE \Q$name\E -> write_loop slots=1 .*$/m && $& !~ /bank-bridge=yes/
         or die "$mapper $name must count exactly one ordinary JSR frame\n";
   }
   $map =~ /^  EDGE mixed_rom -> write_loop slots=2 .*bank-bridge=yes$/m
      or die "$mapper a checked site must not mask a fallback bridge on the same edge\n";
   $map =~ /^\s*\$0003\s+__call_stack_weighted_depth\b/m &&
      $map =~ /^\s*\$0001\s+__call_stack_bank_extra_slots\b/m
      or die "$mapper resident JSR added a bridge to the deepest path\n";
}

for my $mapper ('3E', '3EX') {
   my $suffix = "$tmp/mapper-suffix-$mapper";
   open my $f, '>', "$suffix.c26" or die $!;
   print {$f} qq{instantiate "$mapper/mapper.c26" as mapper (VCS_${mapper}_BANKS:=4)\n};
   print {$f} <<'C26';
uint8_t selector @[none/0x3f];
uint8_t hits;
bank3 void fixed_suffix(void);
bank3 void observes_stack(void);
bank0 void switched_suffix(void);
bank3 void fixed_holder(void) {
   hits++;
   asm fixed_suffix:;
   asm .export fixed_suffix;
   selector := 0;
}
bank3 void unsafe_holder(void) {
   hits++;
   asm observes_stack:;
   asm .export observes_stack;
   $X := $S;
   selector := 0;
}
bank0 void switched_holder(void) {
   hits++;
   asm switched_suffix:;
   asm .export switched_suffix;
   selector := 0;
}
bank3 void fixed_probe(void) {
   while (hits) { hits--; }
   fixed_suffix();
}
bank3 void unsafe_probe(void) {
   observes_stack();
}
bank0 void switched_probe(void) {
   switched_suffix();
}
bank3 void chain_leaf(void) {
   selector := 0;
   asm nop;
}
bank3 void chain_bridge(void) {
   hits := 42;
   chain_leaf();
}
bank3 void chain_prepare(void) {
   hits--;
}
bank3 void chain_probe(void) {
   chain_prepare();
   chain_bridge();
}
bank3 void stack_leaf(void) {
   $X := $S;
}
bank3 void stack_bridge(void) {
   asm jmp stack_leaf;
}
bank3 void stack_probe(void) {
   stack_bridge();
}
bank3 void main(void) {
   fixed_probe();
   unsafe_probe();
   switched_probe();
   chain_probe();
   stack_probe();
}
C26
   close $f;
   run("$repo/driver/vcsc", '-I', "$repo/libraries/vcs", '-Map', "$suffix.map",
       "$suffix.c26", '-o', "$suffix.bin");
   my $map = load("$suffix.map");
   my $bin = load("$suffix.bin");
   for my $case (['fixed_probe','fixed_suffix',3,0x4c,0],
                 ['unsafe_probe','observes_stack',3,0x20,1],
                 ['switched_probe','switched_suffix',0,0x20,1],
                 ['chain_probe','chain_bridge',3,0x4c,0],
                 ['stack_probe','stack_bridge',3,0x20,1]) {
      my ($caller, $callee, $bank, $opcode, $slots) = @$case;
      $map =~ /CODE\.bank$bank\.__vcsc_function\$\Q$caller\E load=\$([0-9A-F]+) size=\$([0-9A-F]+)/
         or die "$mapper missing $caller";
      my $offset = $bank * 2048 + hex($1) - ($bank ? 0x1800 : 0x1000) + hex($2) - 4;
      substr($bin, $offset, 4) eq pack('CvC', $opcode, symbol($map, $callee), 0x60)
         && $map =~ /^\s+EDGE \Q$caller\E -> \Q$callee\E slots=$slots\b/m
         or die "$mapper wrong transfer or frame count for $caller";
   }
}

print "resident call relaxation passed\n";
