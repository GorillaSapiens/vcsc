#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 600
# expectstdout: vcsc-disas regression suite ok
# expectexit: 0

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path remove_tree);
use File::Copy qw(copy);
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);

my $repo = abs_path($ARGV[0] // die "missing repo\n");
my $tmp = $ARGV[1] // die "missing temp directory\n";
make_path($tmp) if !-d $tmp;

my $disas = File::Spec->catfile($repo, 'disassembler', 'vcsc-disas');
my $roundtrip = File::Spec->catfile($repo, 'disassembler', 'roundtrip.pl');
my $as = File::Spec->catfile($repo, 'assembler', 'vcsc-as');
-f $disas or die "missing $disas\n";
-f $roundtrip or die "missing $roundtrip\n";
-f $as or die "missing $as\n";

sub slurp {
   my ($path) = @_;
   open(my $fh, '<:raw', $path) or die "could not open $path: $!\n";
   local $/;
   my $x = <$fh>;
   close($fh);
   return $x;
}

sub write_bin {
   my ($path, $bytes) = @_;
   open(my $fh, '>:raw', $path) or die "could not create $path: $!\n";
   print {$fh} $bytes;
   close($fh);
}

sub put16 {
   my ($sref, $off, $v) = @_;
   substr($$sref, $off, 2, pack('v', $v));
}

sub make_rom {
   my ($size, $origin, $code_off, $code) = @_;
   my $rom = chr(0xEA) x $size;
   substr($rom, $code_off, length($code), $code);
   my $bank_size = $size == 2048 ? 2048 : ($size >= 4096 && ($size % 4096) == 0 ? 4096 : $size);
   my $banks = int($size / $bank_size);
   for my $b (0 .. $banks - 1) {
      my $base = $b * $bank_size;
      my $vec = $bank_size - 6;
      put16(\$rom, $base + $vec + 0, $origin + $code_off);
      put16(\$rom, $base + $vec + 2, $origin + $code_off);
      put16(\$rom, $base + $vec + 4, $origin + $code_off);
      # Ordinary synthetic banked fixtures must not accidentally carry the
      # F8SC/F6SC/F4SC duplicated-hidden-window structural signature merely
      # because make_rom fills otherwise-unused bytes with NOP.
      if ($size > 4096 && $bank_size == 4096 &&
          !($b == 0 && $code_off <= 0x80 &&
            $code_off + length($code) > 0x80)) {
         substr($rom, $base + 0x80, 1, "\x18");
      }
   }
   return $rom;
}

sub make_ar_load {
   my ($start, $control, $load_id, $bank_byte, $page) = @_;
   length($page) == 256 or die "AR page must be 256 bytes\n";
   my $data = $page . (chr(0) x (8192 - 256));
   my $header = chr(0) x 256;
   substr($header, 0, 1, chr($start & 0xff));
   substr($header, 1, 1, chr(($start >> 8) & 0xff));
   substr($header, 2, 1, chr($control & 0xff));
   substr($header, 3, 1, chr(1));
   substr($header, 5, 1, chr($load_id & 0xff));
   my $sum7 = 0;
   $sum7 = ($sum7 + ord(substr($header, $_, 1))) & 0xff for 0 .. 7;
   substr($header, 4, 1, chr((0x55 - $sum7) & 0xff));
   substr($header, 16, 1, chr($bank_byte & 0xff));
   my $psum = 0;
   $psum = ($psum + ord(substr($page, $_, 1))) & 0xff for 0 .. 255;
   substr($header, 64, 1, chr((0x55 - $psum - $bank_byte) & 0xff));
   return $data . $header;
}

sub break_sc_layout {
   my ($sref) = @_;
   my $size = length($$sref);
   return if $size < 8192 || ($size % 4096) != 0;
   for my $b (0 .. int($size / 4096) - 1) {
      substr($$sref, $b * 4096 + 0x80, 1, "\x18");
   }
}

sub require_re {
   my ($text, $re, $what) = @_;
   die "missing $what\n" if $text !~ $re;
}

sub capture_command {
   my (@cmd) = @_;
   my $err = gensym;
   my $pid = open3(my $in, my $out, $err, @cmd);
   close($in);
   local $/;
   my $stdout = <$out>;
   my $stderr = <$err>;
   $stdout = '' if !defined($stdout);
   $stderr = '' if !defined($stderr);
   waitpid($pid, 0);
   return ($? >> 8, $? & 127, $stdout, $stderr);
}

sub run_ok {
   my (@cmd) = @_;
   my ($rc, $sig, $stdout, $stderr) = capture_command(@cmd);
   $rc == 0 && $sig == 0
      or die "command failed: @cmd\nstdout:\n$stdout\nstderr:\n$stderr";
}

my $in = File::Spec->catdir($tmp, 'disas-in');
my $out = File::Spec->catdir($tmp, 'disas-out');
remove_tree($in, $out);
make_path($in, $out);

# Plain 1K/2K/4K and ordinary F8/F6/F4 sizes.
# Stella's generic 4K cartridge accepts preservation dumps a couple of bytes
# either side of the canonical size: overlong inputs are truncated for runtime
# mapping and short inputs are zero-filled.  VCSC must use the same logical 4K
# image for analysis while preserving the exact physical file length/bytes.
my $odd4k_base = make_rom(4096, 0xF000, 0x0040, "\xA9\x42\x85\x80\x60");
write_bin(File::Spec->catfile($in, 'odd4k_over.bin'), $odd4k_base . "\x12\x34");
write_bin(File::Spec->catfile($in, 'odd4k_under.bin'), substr($odd4k_base, 0, 4094));

my $plain1k = make_rom(1024, 0xFC00, 0x0040, "\xA9\x42\x60");
# Keep NMI-only and IRQ/BRK-only routines that RESET cannot reach.  The 6507
# bonds out neither an NMI nor an IRQ input, so neither vector is an initial
# executable root; IRQ/BRK becomes executable only after reachable BRK.
substr($plain1k, 0x0080, 3, "\xA9\x99\x60");
substr($plain1k, 0x0090, 3, "\xA9\x88\x60");
put16(\$plain1k, 0x03FA, 0xFC90);
put16(\$plain1k, 0x03FE, 0xFC80);
write_bin(File::Spec->catfile($in, 'plain1k.bin'), $plain1k);

# Some real cartridges deliberately store RESET=$0000.  The RESET vector's
# high-byte fetch leaves $00 on the data bus; the opcode fetch from write-only
# TIA $0000 is therefore open-bus $00 (BRK), and startup continues through the
# IRQ/BRK vector.  Automatic mapper viability must recognize that deterministic
# hardware bootstrap instead of requiring RESET itself to name cartridge ROM.
my $reset_open_bus_brk = make_rom(4096, 0xF000, 0x0100,
   "\x78\xD8\x4C\x00\xF1"); # SEI; CLD; JMP $F100
put16(\$reset_open_bus_brk, 0x0FFA, 0x0000);
put16(\$reset_open_bus_brk, 0x0FFC, 0x0000);
put16(\$reset_open_bus_brk, 0x0FFE, 0xF100);
write_bin(File::Spec->catfile($in, 'reset_open_bus_brk.bin'),
          $reset_open_bus_brk);

# Concrete RESET discovery torture fixture.  The startup establishes SP=$FF,
# clears the entire mirrored stack/RIOT-RAM page with TSX/PHA, then uses BRK as
# a one-byte subroutine call.  The IRQ handler decrements the mirrored saved-PC
# low byte at $FE before RTI, changing BRK's architectural PC+2 return into
# PC+1.  Static CFG deliberately stops at BRK; concrete execution must recover
# the continuation, copy seven ROM bytes to RIOT RAM $80-$86, and execute the
# generated payload at $0080.
my $concrete_payload = chr(0xEA) x 1024;
substr($concrete_payload, 0x0000, 7,
   "\x85\x19\x95\x1B\x4C\x80\x00"); # RAM payload: STA AUDV0; STA GRP0,X; JMP $0080
substr($concrete_payload, 0x0040, 3,
   "\xC6\xFE\x40");                   # IRQ: DEC $FE; RTI
substr($concrete_payload, 0x0080, 26,
   "\xD8" .                           # CLD
   "\xA9\x00" .                       # LDA #0
   "\xAA" .                           # TAX
   "\xCA" .                           # DEX -> X=$FF
   "\x9A" .                           # TXS -> SP=$FF
   "\xBA\x48\xD0\xFC" .             # TSX; PHA; BNE back to TSX
   "\xA9\x3B" .                       # LDA #$3B
   "\x00" .                           # BRK; IRQ changes saved return to PC+1
   "\xA2\x07" .                       # concrete-only continuation: LDX #7
   "\xBD\xFF\xFB" .                  # LDA $FBFF,X -> source $FC00-$FC06
   "\x95\x7F" .                       # STA $7F,X -> RIOT RAM $80-$86
   "\xCA\xD0\xF8" .                  # DEX; BNE copy loop
   "\x4C\x80\x00");                  # JMP $0080
put16(\$concrete_payload, 0x03FA, 0xFC40);
put16(\$concrete_payload, 0x03FC, 0xFC80);
put16(\$concrete_payload, 0x03FE, 0xFC40);
write_bin(File::Spec->catfile($in, 'concrete_payload.bin'), $concrete_payload);

# H1 hybrid-analysis fixture.  Neutral SWCHA leaves the loader path untaken,
# while one active-low joystick scenario takes it.  The loader first uses the
# same BRK/IRQ/RTI saved-PC trick as the real 1K removable-cartridge title, then
# copies five ROM bytes into RIOT RAM and jumps to them.  This pins three H1
# promises together: external-input branches remain explorable, a known-SP BRK
# continuation is statically provable, and alternate concrete input discovery
# can recover dynamically executed RAM code with ROM provenance.
my $h1_input_payload = chr(0xEA) x 1024;
substr($h1_input_payload, 0x0000, 5,
   "\xA9\x42\x85\x90\x60");       # RAM payload: LDA #$42; STA $90; RTS
substr($h1_input_payload, 0x0040, 3,
   "\xC6\xFE\x40");                 # IRQ: DEC $FE; RTI
substr($h1_input_payload, 0x0080, 27,
   "\xA2\xFF" .                       # LDX #$FF
   "\x9A" .                           # TXS -> known SP=$FF
   "\x2C\x80\x02" .                 # BIT SWCHA
   "\x10\x03" .                       # BPL loader when joystick bit 7 is low
   "\x4C\x83\xFC" .                 # neutral input: poll forever
   "\xA9\x3B" .                       # loader: LDA #$3B
   "\x00" .                           # BRK; IRQ changes saved PC+2 to PC+1
   "\xA2\x05" .                       # statically proven BRK continuation
   "\xBD\xFF\xFB" .                 # LDA $FBFF,X -> source $FC00-$FC04
   "\x95\x7F" .                       # STA $7F,X -> RIOT RAM $80-$84
   "\xCA\xD0\xF8" .                 # DEX; BNE copy loop
   "\x4C\x80\x00");                 # JMP $0080
put16(\$h1_input_payload, 0x03FA, 0xFC40);
put16(\$h1_input_payload, 0x03FC, 0xFC80);
put16(\$h1_input_payload, 0x03FE, 0xFC40);
write_bin(File::Spec->catfile($in, 'h1_input_payload.bin'), $h1_input_payload);


# Console-switch concrete scenarios.  The maintained COLOR/BW and difficulty
# switches have no universally known startup position, so concrete discovery
# must try all 2^3 combinations with SELECT/RESET released.  In the all-low
# combination this fixture generates one VBLANK assertion per synthetic frame
# and accepts SELECT only if it is released through frames 1-9, pressed through
# frames 10-19, and released again through frames 20-29.  Only a true
# 10-frame/10-frame/10-frame pulse writes RAM $93.  The historical
# 8192/16384-instruction pulse misses the frame-10 window and parks in failure.
my $console_switches = chr(0xEA) x 1024;
substr($console_switches, 0x0080, 108,
   "\xA9\x00\x85\x90\x85\x91" . # frame=0; phase=0
   "\xA9\x02\x85\x01" .         # loop: assert VBLANK
   "\xA9\x00\x85\x01" .         # clear VBLANK
   "\xE6\x90" .                   # ++frame
   "\xAD\x82\x02\x29\xC8" .   # maintained COLOR/BW+difficulty bits
   "\xD0\xEF" .                   # other combinations: next frame
   "\xA5\x90\xC9\x0A\x90\x15" . # frame < 10 -> released check
   "\xC9\x14\x90\x1B" .       # frame < 20 -> pressed check
   "\xC9\x1E\x90\x29" .       # frame < 30 -> released-again check
   "\xA5\x91\xC9\x02\xD0\x3E" . # all three phases observed?
   "\xA9\x5A\x85\x93" .         # reached only after full 10/10/10 pulse
   "\x4C\xE9\xFC" .              # park
   "\xAD\x82\x02\x29\x02\xF0\x29" . # pre10: SELECT must be released
   "\x4C\x86\xFC" .
   "\xAD\x82\x02\x29\x02\xD0\x1F" . # 10..19: SELECT must be pressed
   "\xA5\x91\xD0\xBF" .       # keep phase/failure marker once set
   "\xA9\x01\x85\x91\x4C\x86\xFC" .
   "\xAD\x82\x02\x29\x02\xF0\x0D" . # 20..29: SELECT must be released
   "\xA5\x91\xC9\x01\xD0\xAB" .
   "\xA9\x02\x85\x91\x4C\x86\xFC" .
   "\xA9\xFF\x85\x91\x4C\x86\xFC" . # mark timing failure, keep framing
   "\x4C\xE9\xFC");              # park forever after frame 30
put16(\$console_switches, 0x03FA, 0xFC80);
put16(\$console_switches, 0x03FC, 0xFC80);
put16(\$console_switches, 0x03FE, 0xFC80);
write_bin(File::Spec->catfile($in, 'console_switches.bin'), $console_switches);

# Baseline VBLANK dwell regression.  Static reachability settles during the
# delay loop long before the tenth frame marker.  Concrete discovery must not
# declare the baseline converged once VBLANK use has been observed until ten
# VBLANK assertion edges occur; only then does execution jump into the RAM
# payload.  The old 16384-stale-instruction-only rule stopped several frames
# too early and never reached $00A0.
my $baseline_vblank = chr(0xEA) x 1024;
substr($baseline_vblank, 0x0080, 61,
   "\xA9\xA9\x85\xA0" .           # RAM $A0: LDA #$5A
   "\xA9\x5A\x85\xA1" .
   "\xA9\x85\x85\xA2" .           # RAM $A2: STA $91
   "\xA9\x91\x85\xA3" .
   "\xA9\x4C\x85\xA4" .           # RAM $A4: JMP $00A0
   "\xA9\xA0\x85\xA5" .
   "\xA9\x00\x85\xA6" .
   "\xA9\x00\x85\x90" .           # frame counter
   "\xA0\x08" .                     # frame: LDY #8
   "\xA2\xFF" .                     # outer: LDX #$FF
   "\xCA\xD0\xFD" .                # inner: DEX / BNE inner
   "\x88\xD0\xF8" .                # DEY / BNE outer
   "\xA9\x02\x85\x01" .           # assert VBLANK
   "\xA9\x00\x85\x01" .           # clear VBLANK
   "\xE6\x90\xA5\x90\xC9\x0A" . # ++frame; CMP #10
   "\xD0\xE6" .                     # BNE frame
   "\x4C\xA0\x00");               # JMP $00A0 after tenth assertion
put16(\$baseline_vblank, 0x03FA, 0xFC80);
put16(\$baseline_vblank, 0x03FC, 0xFC80);
put16(\$baseline_vblank, 0x03FE, 0xFC80);
write_bin(File::Spec->catfile($in, 'baseline_vblank.bin'), $baseline_vblank);

# H2 fixed-point fixture.  Concrete RESET execution sees TIA read $00 as zero
# and parks at $FD04.  Static analysis correctly treats the TIA read as unknown
# and explores the BNE-only loader.  That loader makes every abstract CPU flag,
# register, SP, and all 128 RIOT-RAM bytes exact before copying a five-byte ROM
# payload to RAM and jumping to it.  H2 must use that exact static state as a
# concrete continuation seed, execute the RAM payload, then feed any newly
# observed cartridge targets back into static analysis without inventing state.
my $h2_fixed_point = chr(0xEA) x 1024;
substr($h2_fixed_point, 0x0000, 5, "\xA9\x42\x85\x90\x60");
my $h2_code =
   "\xA5\x00" .                     # LDA TIA $00: static unknown, concrete zero
   "\xD0\x0C" .                     # BNE $FD10: static-only loader edge
   "\x4C\x04\xFD";                 # concrete RESET path parks forever
$h2_code .= "\xEA" x (0x10 - length($h2_code));
$h2_code .= "\xA9\x00";
for my $addr (0x80 .. 0xFF) {
   $h2_code .= pack('CC', 0x85, $addr); # make all RIOT RAM exact
}
$h2_code .=
   "\xA2\x7F\x9A" .                 # exact SP
   "\xA2\x11\xA0\x22" .           # exact X/Y
   "\xD8\x18\xB8\xA9\x01";      # exact D/C/V/N/Z and A
for my $i (0 .. 4) {
   $h2_code .= pack('C*', 0xAD, $i, 0xFC, 0x85, 0x80 + $i);
}
$h2_code .= "\x4C\x80\x00";       # enter copied payload
substr($h2_fixed_point, 0x0100, length($h2_code), $h2_code);
put16(\$h2_fixed_point, 0x03FA, 0xFD04);
put16(\$h2_fixed_point, 0x03FC, 0xFD00);
put16(\$h2_fixed_point, 0x03FE, 0xFD04);
write_bin(File::Spec->catfile($in, 'h2_fixed_point.bin'), $h2_fixed_point);
write_bin(File::Spec->catfile($in, 'plain2k.bin'), make_rom(2048, 0xF800, 0x0100, "\xA9\x42\x60"));
write_bin(File::Spec->catfile($in, 'plain4k.bin'), make_rom(4096, 0xF000, 0x0100, "\xA9\x42\x60"));
# A common preservation/dump form stores a mirrored 2K cartridge twice in a
# 4K file.  This is structurally exact, not heuristic: when both 2K halves are
# byte-identical, analyze one logical 2K image but preserve the second physical
# copy verbatim so round trip remains 4096 bytes and byte exact.
my $doubled_2k_half = make_rom(2048, 0xF800, 0x0100, "\xA9\x2A\x60");
write_bin(File::Spec->catfile($in, 'doubled2k.bin'),
          $doubled_2k_half . $doubled_2k_half);
# Stella likewise collapses an 8K image whose two 4K halves are exactly
# identical to one logical 4K cartridge.  Include a UA-looking opcode in the
# logical image so the structural duplicate rule must run before 8K mapper
# heuristics; preserve the duplicate second half verbatim for round trip.
my $doubled_4k_half = make_rom(4096, 0xF000, 0x0100, "\xAD\xC0\x02\x60");
write_bin(File::Spec->catfile($in, 'doubled4k.bin'),
          $doubled_4k_half . $doubled_4k_half);
# A1 generalizes duplicate preservation beyond the historical one-step 2K/4K
# cases.  Four identical 2K copies require two recursive halvings and must be
# analyzed as one 2K payload while all four physical copies retain provenance
# and exact output bytes.
my $recursive_dup_2k = make_rom(2048, 0xF800, 0x0100, "\xA9\x37\x85\x90\x60");
write_bin(File::Spec->catfile($in, 'recursive_duplicate_8k.bin'),
          $recursive_dup_2k x 4);
# A physical F6 image with one erased bank pins A1's bank-accounting record.
# It is exercised through an explicit mapper below so this test measures only
# duplicate/fill provenance rather than mapper inference.
my $fill_bank_f6 = make_rom(16384, 0xF000, 0x0100, "\xA9\x61\x85\x91\x60");
substr($fill_bank_f6, 0, 4096, "\xFF" x 4096);
substr($fill_bank_f6, 4096 + 0x0081, 1, "\x11");
substr($fill_bank_f6, 8192 + 0x0081, 1, "\x22");
substr($fill_bank_f6, 12288 + 0x0081, 1, "\x33");
write_bin(File::Spec->catfile($in, 'fill_bank_f6.bin'), $fill_bank_f6);
# A2 must retain structurally possible mapper models that the legacy flow
# refiner never compared.  24K defaults to FA2 today, but FC/3F/3E also
# physically fit and therefore belong in the preselection set for A3.
my $a2_structural_24k = make_rom(24576, 0xF000, 0x0300,
   "\xA9\x62\x85\x92\x60");
write_bin(File::Spec->catfile($in, 'a2_structural_24k.bin'), $a2_structural_24k);
# A3 follows a branch exactly when the relevant flag is known and forks both
# feasible successors when it is not.  These two otherwise-tiny fixtures pin
# that distinction in the hypothesis-local state-space summary.
my $a3_unknown_branch = make_rom(4096, 0xF000, 0x0100,
   pack('C*',
      0xA5, 0x80,       # LDA $80: initial RIOT RAM is unknown to static A3
      0xD0, 0x03,       # BNE $F107: Z is unknown, so both edges are feasible
      0xA9, 0x11, 0x60, # fall-through path
      0xA9, 0x22, 0x60  # taken path
   ));
write_bin(File::Spec->catfile($in, 'a3_unknown_branch.bin'), $a3_unknown_branch);
my $a3_known_branch = make_rom(4096, 0xF000, 0x0100,
   pack('C*',
      0x18,             # CLC: C is known clear
      0x90, 0x01,       # BCC $F104: exactly one feasible edge
      0x02,             # JAM on the impossible fall-through edge
      0x60              # target: RTS
   ));
write_bin(File::Spec->catfile($in, 'a3_known_branch.bin'), $a3_known_branch);

# A5 lifts detached-island liveness into mapper-hypothesis execution.  A dead
# branch edge must not poison a viable sibling; when every feasible successor is
# JAM, the RESET startup is dead and rejection propagates to the root.
my $a5_one_jam_arm = make_rom(4096, 0xF000, 0x0100,
   pack('C*',
      0xA5,0x80,       # LDA unknown RIOT RAM -> Z unknown
      0xD0,0x01,       # BNE skips the JAM on one feasible arm
      0x02,            # dead fall-through
      0x60));          # viable taken arm
write_bin(File::Spec->catfile($in, 'a5_one_jam_arm.bin'), $a5_one_jam_arm);

my $a5_all_jam_arms = make_rom(4096, 0xF000, 0x0100,
   pack('C*',
      0xA5,0x80,
      0xD0,0x01,
      0x02,
      0x02));
write_bin(File::Spec->catfile($in, 'a5_all_jam_arms.bin'), $a5_all_jam_arms);

# Known branch state follows exactly one edge; the impossible JAM arm should
# not even count as a reached halt path.
my $a5_known_branch = make_rom(4096, 0xF000, 0x0100,
   pack('C*',
      0x38,            # SEC -> C known set
      0x90,0x01,       # BCC not taken
      0x60,            # viable fall-through
      0x02));          # impossible taken arm
write_bin(File::Spec->catfile($in, 'a5_known_branch.bin'), $a5_known_branch);

# Hard path rejection: execution cannot continue in non-executable hardware
# space.  Undefined TIA reads remain legal unknown/open-bus-like cycles, and
# writes to ordinary cartridge ROM are electrically legal bus cycles that the
# ROM simply ignores; neither case should kill an established RESET path.
my $a5_bad_jump = make_rom(4096, 0xF000, 0x0100,
   pack('C*', 0x4C,0x00,0x20));  # $2000 aliases non-executable hardware space
write_bin(File::Spec->catfile($in, 'a5_bad_jump.bin'), $a5_bad_jump);
my $a5_bad_read = make_rom(4096, 0xF000, 0x0100,
   pack('C*', 0xA5,0x3E,0x60));  # undefined TIA read: legal bus cycle, unknown value
write_bin(File::Spec->catfile($in, 'a5_bad_read.bin'), $a5_bad_read);
my $a5_rom_write_ignored = make_rom(4096, 0xF000, 0x0100,
   pack('C*', 0x8D,0x00,0xF2,0x60)); # ordinary cartridge ROM ignores writes
write_bin(File::Spec->catfile($in, 'a5_rom_write_ignored.bin'), $a5_rom_write_ignored);
my $a5_rom_rmw_ignored = make_rom(4096, 0xF000, 0x0100,
   pack('C*', 0xEE,0x00,0xF2,0x60)); # ROM read is real; RMW write is ignored
write_bin(File::Spec->catfile($in, 'a5_rom_rmw_ignored.bin'), $a5_rom_rmw_ignored);

# Infinite coherent loops are viable hypothesis execution, not failed paths.
# A5 therefore uses a greatest fixed point for RESET execution while detached
# island promotion remains terminal/established-evidence based.
my $a5_closed_loop = make_rom(4096, 0xF000, 0x0100,
   pack('C*', 0x4C,0x00,0xF1));
write_bin(File::Spec->catfile($in, 'a5_closed_loop.bin'), $a5_closed_loop);

# JSR is conjunctive: an executable-RAM callee may be unresolved/weak, but the
# return continuation must still be viable.  A JAM continuation therefore kills
# the call site instead of letting the weak RAM leg excuse it.
my $a5_jsr_ram_bad_return = make_rom(4096, 0xF000, 0x0100,
   pack('C*', 0x20,0x80,0x00,0x02));
write_bin(File::Spec->catfile($in, 'a5_jsr_ram_bad_return.bin'),
   $a5_jsr_ram_bad_return);
my $a5_jsr_ram_good_return = make_rom(4096, 0xF000, 0x0100,
   pack('C*', 0x20,0x80,0x00,0x60));
write_bin(File::Spec->catfile($in, 'a5_jsr_ram_good_return.bin'),
   $a5_jsr_ram_good_return);

# Native split cartridge RAM is directional but both aliases are legal reads.
# FA's $1000-$10FF write alias returns an unpredictable read value and
# overwrites the backing RAM byte; $1100-$11FF returns the stored RAM value.
my $a5_fa_write_port_read = make_rom(12288, 0xF000, 0x0300, "\x60");
substr($a5_fa_write_port_read, 2 * 4096 + 0x0300, 4,
   pack('C*', 0xAD,0x00,0x10,0x60));
write_bin(File::Spec->catfile($in, 'a5_fa_write_port_read.bin'), $a5_fa_write_port_read);
my $a5_fa_good_ports = make_rom(12288, 0xF000, 0x0300, "\x60");
substr($a5_fa_good_ports, 2 * 4096 + 0x0300, 7,
   pack('C*', 0xAD,0x00,0x11, 0x8D,0x00,0x10, 0x60));
write_bin(File::Spec->catfile($in, 'a5_fa_good_ports.bin'), $a5_fa_good_ports);

# A4 carries physical ROM-byte provenance through registers and RAM.  This
# synthetic Congo-Bongo-style F8 image deliberately has no literal F8 selector
# instruction in ROM: bank 1 constructs `LDA $FFF8 ; JMP $F0E0` in RIOT RAM
# and transfers control there.  Hypothesis-local execution must retain each
# source byte, execute the generated routine, and discover the real F8 switch.
my $a4_generated_f8 = chr(0xEA) x 8192;
my $a4_stub_builder = pack('C*',
   0xA9,0xAD, 0x85,0xF0,
   0xA9,0xF8, 0x85,0xF1,
   0xA9,0xFF, 0x85,0xF2,
   0xA9,0x4C, 0x85,0xF3,
   0xA9,0xE0, 0x85,0xF4,
   0xA9,0xF0, 0x85,0xF5,
   0x4C,0xF0,0x00);
substr($a4_generated_f8, 4096 + 0x0100, length($a4_stub_builder), $a4_stub_builder);
substr($a4_generated_f8, 0x00E0, 5, pack('C*', 0xA9,0x47,0x85,0x1B,0x60));
# Make the two physical banks distinct and avoid accidental SC structure.
substr($a4_generated_f8, 0x0080, 1, "\x18");
substr($a4_generated_f8, 4096 + 0x0080, 1, "\x38");
for my $b (0 .. 1) {
   my $base = $b * 4096;
   my $reset = $b == 1 ? 0xF100 : 0xF0E0;
   put16(\$a4_generated_f8, $base + 0x0FFA, $reset);
   put16(\$a4_generated_f8, $base + 0x0FFC, $reset);
   put16(\$a4_generated_f8, $base + 0x0FFE, $reset);
}
write_bin(File::Spec->catfile($in, 'a4_generated_f8.bin'), $a4_generated_f8);

# ROM -> RIOT RAM -> reload -> GRP1 must preserve the original ROM source.
my $a4_riot_grp = make_rom(4096, 0xF000, 0x0100,
   pack('C*', 0xAD,0x00,0xF2, 0x85,0x80, 0xA5,0x80, 0x85,0x1C, 0x60));
substr($a4_riot_grp, 0x0200, 1, "\x5A");
write_bin(File::Spec->catfile($in, 'a4_riot_grp.bin'), $a4_riot_grp);

# G1: alternate feasible branches may feed different ROM bytes into the same
# register, reconverge, stage through RIOT RAM, and finally reach GRP0.  Exact
# provenance becomes unknown at the join, but display provenance must retain
# the finite may-source set so both ROM origins are classified as graphics.
my $g1_multi_origin_grp = make_rom(4096, 0xF000, 0x0100,
   pack('C*',
      0xA5,0x80,             # LDA $80 -- unknown input, so BEQ forks
      0xF0,0x06,             # BEQ arm2
      0xAD,0x00,0xF2,       # arm1: LDA $F200
      0x4C,0x0D,0xF1,       # JMP join
      0xAD,0x01,0xF2,       # arm2: LDA $F201
      0x85,0x81,             # join: STA $81
      0xA5,0x81,             # LDA $81
      0x85,0x1B,             # STA GRP0
      0x60));
substr($g1_multi_origin_grp, 0x0200, 2, pack('C*', 0x3C, 0xC3));
write_bin(File::Spec->catfile($in, 'g1_multi_origin_grp.bin'),
          $g1_multi_origin_grp);


# G2: startup code copies a compact pointer block from ROM into zero page with
# LDA table,X / STA zp,X.  Later code changes only the low bytes while inheriting
# the copied high bytes.  The first pointer uses an indexed ROM selection plus
# ADC; the second uses a bounded SBC adjustment.  Both indirect consumers stage
# through RIOT RAM before reaching GRP0/GRP1, so pointer recovery—not a direct
# ROM load or bitmap-shape guess—must establish the sprite bytes.
my $g2_pointer_block = make_rom(4096, 0xF000, 0x0100,
   pack('C*',
      0xD8,                  # CLD -- pointer arithmetic is binary
      0xA2,0x03,             # LDX #3
      0xBD,0x80,0xF2,       # copy: LDA $F280,X
      0x95,0xB0,             #       STA $B0,X
      0xCA,                  #       DEX
      0x10,0xF8,             #       BPL copy
      0xA2,0x01,             # LDX #1
      0xBD,0x90,0xF2,       # LDA $F290,X -> $08
      0x18,                  # CLC
      0x65,0xB0,             # ADC $B0 -> $08
      0x85,0xB0,             # STA pointer low, high inherited in $B1
      0xA0,0x07,             # LDY #7
      0xB1,0xB0,             # sprite1: LDA ($B0),Y
      0x85,0x82,             # STA staged byte
      0xA5,0x82,             # LDA staged byte
      0x85,0x1C,             # STA GRP1
      0x88,                  # DEY
      0x10,0xF5,             # BPL sprite1
      0xA5,0xB2,             # LDA second pointer low
      0x38,                  # SEC
      0xE9,0x08,             # SBC #$08
      0x85,0xB2,             # STA pointer low, high inherited in $B3
      0xA0,0x07,             # LDY #7
      0xB1,0xB2,             # sprite2: LDA ($B2),Y
      0x85,0x83,             # STA staged byte
      0xA5,0x83,             # LDA staged byte
      0x85,0x1B,             # STA GRP0
      0x88,                  # DEY
      0x10,0xF5,             # BPL sprite2
      0x60));                # RTS
substr($g2_pointer_block, 0x0280, 4, pack('C*', 0x00,0xF3,0x40,0xF3));
substr($g2_pointer_block, 0x0290, 2, pack('C*', 0x00,0x08));
substr($g2_pointer_block, 0x0308, 8,
   pack('C*', 0x18,0x3C,0x7E,0xDB,0xFF,0x66,0x24,0x18));
substr($g2_pointer_block, 0x0338, 8,
   pack('C*', 0x81,0x42,0x24,0x18,0x18,0x24,0x42,0x81));
write_bin(File::Spec->catfile($in, 'g2_pointer_block.bin'), $g2_pointer_block);

# G2: split low/high assignments on alternate feasible paths form a finite
# pointer domain.  The high byte is common, while either low byte may reach the
# joined indirect graphics consumer.  Both targets must remain candidates.
my $g2_split_pointer = make_rom(4096, 0xF000, 0x0100,
   pack('C*',
      0xA9,0xF3, 0x85,0xB1, # common high byte
      0xA5,0x80,             # unknown input
      0xF0,0x07,             # BEQ low2
      0xA9,0x00, 0x85,0xB0, # low1
      0x4C,0x13,0xF1,       # JMP join
      0xA9,0x10, 0x85,0xB0, # low2
      0xA0,0x07,             # join: LDY #7
      0xB1,0xB0,             # LDA ($B0),Y
      0x85,0x82,             # stage
      0xA5,0x82,
      0x85,0x1B,             # GRP0
      0x88,
      0x10,0xF5,
      0x60));
substr($g2_split_pointer, 0x0300, 8,
   pack('C*', 0x3C,0x66,0xC3,0x81,0x81,0xC3,0x66,0x3C));
substr($g2_split_pointer, 0x0310, 8,
   pack('C*', 0x18,0x24,0x42,0x81,0x81,0x42,0x24,0x18));
write_bin(File::Spec->catfile($in, 'g2_split_pointer.bin'), $g2_split_pointer);

# G5: presentation must annotate a proven sprite span without stealing the
# primary representation from overlapping executable bytes.  The eight bytes at
# $F200 are a real subroutine and are also consumed by an 8-row GRP0 loop.
my $g5_code_sprite_overlap = make_rom(4096, 0xF000, 0x0100,
   pack('C*',
      0x20,0x00,0xF2,       # JSR $F200 -- establishes code there
      0xA0,0x07,            # LDY #7
      0xB9,0x00,0xF2,       # sprite: LDA $F200,Y
      0x85,0x1B,            # STA GRP0
      0x88,                  # DEY
      0x10,0xF8,            # BPL sprite
      0x60));
substr($g5_code_sprite_overlap, 0x0200, 8,
   pack('C*', 0xA9,0x42,0x85,0x80,0xA9,0x24,0x60,0xEA));
write_bin(File::Spec->catfile($in, 'g5_code_sprite_overlap.bin'),
          $g5_code_sprite_overlap);

# A8 generalizes provenance presentation beyond sprite graphics.  Carry a ROM
# source through RIOT RAM into AUDC0; the source is established data evidence
# but must not be mislabeled as graphics.
my $a8_riot_audio = make_rom(4096, 0xF000, 0x0100,
   pack('C*', 0xAD,0x00,0xF2, 0x85,0x80, 0xA5,0x80, 0x85,0x15, 0x60));
substr($a8_riot_audio, 0x0200, 1, "\x07");
write_bin(File::Spec->catfile($in, 'a8_riot_audio.bin'), $a8_riot_audio);

# Inherent FA cartridge RAM uses disjoint aliases.  The ROM table byte stored
# through $1000 and reloaded through $1100 must still be the source reaching
# GRP0; this pins path-local cartridge-RAM provenance, not merely RIOT RAM.
my $a4_fa_code = pack('C*', 0xAD,0x00,0xF5, 0x8D,0x00,0x10,
                              0xAD,0x00,0x11, 0x85,0x1B, 0x60);
my $a4_fa_cartram = make_rom(12288, 0xF000, 0x0300, $a4_fa_code);
# FA powers up in physical bank 2; make_rom only seeds code into bank 0.
substr($a4_fa_cartram, 2 * 4096 + 0x0300, length($a4_fa_code), $a4_fa_code);
for my $b (0 .. 2) {
   substr($a4_fa_cartram, $b * 4096 + 0x0500, 1, chr(0x60 + $b));
}
write_bin(File::Spec->catfile($in, 'a4_fa_cartram.bin'), $a4_fa_cartram);

# G1 also keeps alternate feasible sources through split cartridge RAM.  FA's
# write/read aliases deliberately force provenance to survive a cart-RAM stage
# after the branch join rather than relying on RIOT RAM behavior.
my $g1_fa_multi_code = pack('C*',
   0xA5,0x80,             # LDA $80 -- unknown input
   0xF0,0x06,             # BEQ arm2
   0xAD,0x00,0xF5,       # arm1: LDA $F500
   0x4C,0x0D,0xF3,       # JMP join
   0xAD,0x01,0xF5,       # arm2: LDA $F501
   0x8D,0x00,0x10,       # join: STA FA write alias
   0xAD,0x00,0x11,       # LDA FA read alias
   0x85,0x1B,             # STA GRP0
   0x60);
my $g1_fa_multi = make_rom(12288, 0xF000, 0x0300, $g1_fa_multi_code);
substr($g1_fa_multi, 2 * 4096 + 0x0300, length($g1_fa_multi_code),
       $g1_fa_multi_code);
for my $b (0 .. 2) {
   substr($g1_fa_multi, $b * 4096 + 0x0500, 2,
          pack('C*', 0x30 + $b, 0xC0 + $b));
}
write_bin(File::Spec->catfile($in, 'g1_fa_multi_origin.bin'), $g1_fa_multi);

# Split-RAM side effects must affect provenance, not merely mapper viability.
# Reading FA's write alias returns an unpredictable value and overwrites the
# backing byte, so a later normal read must not retain the original ROM source.
my $fa_rwp_destroy_code = pack('C*',
   0xAD,0x00,0xF5,       # LDA $F500 -- known ROM source
   0x8D,0x00,0x10,       # STA $1000 -- seed FA RAM byte 0
   0xAD,0x00,0x10,       # LDA $1000 -- RWP read randomizes backing byte 0
   0xAD,0x00,0x11,       # LDA $1100 -- source must now be unknown
   0x85,0x1B,             # STA GRP0
   0x60);
my $fa_rwp_destroy = make_rom(12288, 0xF000, 0x0300, $fa_rwp_destroy_code);
substr($fa_rwp_destroy, 2 * 4096 + 0x0300, length($fa_rwp_destroy_code),
       $fa_rwp_destroy_code);
for my $b (0 .. 2) {
   substr($fa_rwp_destroy, $b * 4096 + 0x0500, 1, chr(0x50 + $b));
}
write_bin(File::Spec->catfile($in, 'fa_rwp_destroy_provenance.bin'),
          $fa_rwp_destroy);

# The same destruction must be conservative when the absolute index is
# unknown: $1000,X can touch any FA write-alias byte, including byte 0.
my $fa_rwp_indexed_code = pack('C*',
   0xAD,0x00,0xF5,       # LDA $F500
   0x8D,0x00,0x10,       # STA $1000
   0xA6,0x80,             # LDX $80 -- unknown path input
   0xBD,0x00,0x10,       # LDA $1000,X -- possible RWP side effect on byte 0
   0xAD,0x00,0x11,       # LDA $1100
   0x85,0x1B,             # STA GRP0
   0x60);
my $fa_rwp_indexed = make_rom(12288, 0xF000, 0x0300, $fa_rwp_indexed_code);
substr($fa_rwp_indexed, 2 * 4096 + 0x0300, length($fa_rwp_indexed_code),
       $fa_rwp_indexed_code);
for my $b (0 .. 2) {
   substr($fa_rwp_indexed, $b * 4096 + 0x0500, 1, chr(0x58 + $b));
}
write_bin(File::Spec->catfile($in, 'fa_rwp_indexed_destroy_provenance.bin'),
          $fa_rwp_indexed);

# Writing FA's read alias is a legal ignored write.  It must not destroy the
# source previously stored through the write alias.
my $fa_read_alias_ignore_code = pack('C*',
   0xAD,0x00,0xF5,       # LDA $F500 -- known ROM source
   0x8D,0x00,0x10,       # STA $1000 -- seed FA RAM byte 0
   0xA9,0x00,             # unrelated value
   0x8D,0x00,0x11,       # STA $1100 -- ignored by hardware
   0xAD,0x00,0x11,       # LDA $1100 -- original source survives
   0x85,0x1B,             # STA GRP0
   0x60);
my $fa_read_alias_ignore = make_rom(12288, 0xF000, 0x0300,
                                    $fa_read_alias_ignore_code);
substr($fa_read_alias_ignore, 2 * 4096 + 0x0300,
       length($fa_read_alias_ignore_code), $fa_read_alias_ignore_code);
for my $b (0 .. 2) {
   substr($fa_read_alias_ignore, $b * 4096 + 0x0500, 1, chr(0x68 + $b));
}
write_bin(File::Spec->catfile($in, 'fa_read_alias_write_ignored_provenance.bin'),
          $fa_read_alias_ignore);

# An unknown absolute index on a cartridge-RAM store can overwrite any byte in
# the indexed write-alias range.  Exact provenance for every possibly targeted
# backing byte must therefore be discarded rather than surviving by accident.
my $fa_unknown_index_store_code = pack('C*',
   0xAD,0x00,0xF5,       # LDA $F500 -- known ROM source
   0x8D,0x00,0x10,       # STA $1000 -- seed FA RAM byte 0
   0xA6,0x80,             # LDX $80 -- unknown path input
   0xA9,0x00,             # unrelated replacement value
   0x9D,0x00,0x10,       # STA $1000,X -- may overwrite byte 0
   0xAD,0x00,0x11,       # LDA $1100
   0x85,0x1B,             # STA GRP0
   0x60);
my $fa_unknown_index_store = make_rom(12288, 0xF000, 0x0300,
                                      $fa_unknown_index_store_code);
substr($fa_unknown_index_store, 2 * 4096 + 0x0300,
       length($fa_unknown_index_store_code), $fa_unknown_index_store_code);
for my $b (0 .. 2) {
   substr($fa_unknown_index_store, $b * 4096 + 0x0500, 1, chr(0x70 + $b));
}
write_bin(File::Spec->catfile($in,
   'fa_unknown_index_store_destroys_provenance.bin'), $fa_unknown_index_store);

# Superchip's write alias hides physical ROM just as surely as native split
# RAM.  Reading it is an unpredictable/destructive RWP access; neither the
# hidden byte at $F000 nor the hidden duplicate at $F080 may become graphics
# merely because the loaded value is then written to GRP0/GRP1.
my $sc_rwp_hidden_rom = make_rom(4096, 0xF000, 0x0100, pack('C*',
   0xAD,0x00,0xF5,       # LDA $F500
   0x8D,0x00,0xF0,       # STA $F000 -- seed SC RAM byte 0
   0xAD,0x00,0xF0,       # LDA $F000 -- destructive write-port read
   0x85,0x1B,             # STA GRP0
   0xAD,0x80,0xF0,       # LDA $F080 -- normal RAM read after destruction
   0x85,0x1C,             # STA GRP1
   0x60));
substr($sc_rwp_hidden_rom, 0x0000, 1, "\x3C");
substr($sc_rwp_hidden_rom, 0x0500, 1, "\x7E");
write_bin(File::Spec->catfile($in, 'sc_rwp_hidden_rom_not_graphics.bin'),
          $sc_rwp_hidden_rom);
# Multi-game images are containers, not one bankswitched CPU address space.
# Four distinct, independently rooted 2K components must be split/analyzed
# separately while the outer source preserves the exact concatenation.
my $multicart_4in1 = '';
for my $game (0 .. 3) {
   $multicart_4in1 .= make_rom(2048, 0xF800, 0x0100,
      pack('C*', 0xA9, 0x40 + $game, 0x85, 0x80 + $game, 0x60));
}
write_bin(File::Spec->catfile($in, 'multicart_4in1.bin'), $multicart_4in1);

# A 64K image can also be eight externally selected 8K games.  Keep a real
# 8IN1 fixture beside the F0 collision below so strengthening F0 detection
# cannot simply turn every plausible 64K container into one F0 cartridge.
my $multicart_8in1 = '';
for my $game (0 .. 7) {
   my $slice = make_rom(8192, 0xF000, 0x0100,
      pack('C*', 0xA9, 0x50 + $game, 0x85, 0x88 + $game, 0x60));
   substr($slice, 4096 + 0x0100, 5,
      pack('C*', 0xA9, 0x50 + $game, 0x85, 0x88 + $game, 0x60));
   substr($slice, 0x0081, 1, chr($game));
   $multicart_8in1 .= $slice;
}
write_bin(File::Spec->catfile($in, 'multicart_8in1.bin'), $multicart_8in1);

# F0 and 8IN1 collide at 64K.  This image deliberately has eight distinct,
# independently executable 8K slices, so an evidence-free whole-image analysis
# looks exactly like an 8IN1 container.  But every physical 4K bank contains an
# F0 switch stub using STA $FFF0.  F0 powers up in bank 15; that store advances
# to bank 0 and the next opcode at $F103 is RTS.  Repeated direct $1FF0/$FFF0
# accesses are positive CPU-visible F0 evidence and must beat the external
# container interpretation.
my $f0_vs_8in1 = chr(0xEA) x 65536;
for my $bank (0 .. 15) {
   my $base = $bank * 4096;
   substr($f0_vs_8in1, $base + 0x0100, 4, "\x8D\xF0\xFF\x60");
   substr($f0_vs_8in1, $base + 0x0080, 2, pack('C*', 0x18, $bank));
   put16(\$f0_vs_8in1, $base + 0x0FFA, 0xF100);
   put16(\$f0_vs_8in1, $base + 0x0FFC, 0xF100);
   put16(\$f0_vs_8in1, $base + 0x0FFE, 0xF100);
}
write_bin(File::Spec->catfile($in, 'f0_vs_8in1.bin'), $f0_vs_8in1);
# Two independently valid 4K cartridges inside one 8K file are deliberately
# ambiguous with an ordinary F8 cartridge when the whole-image flow does not
# prove CPU-visible bank switching.  Automatic analysis must retain F8 while
# reporting the viable 2IN1 topology; --container 2IN1 resolves it explicitly.
my $multicart_2in1_a = make_rom(4096, 0xF000, 0x0100,
   pack('C*', 0xA9, 0x41, 0x85, 0x81, 0x60));
my $multicart_2in1_b = make_rom(4096, 0xF000, 0x0100,
   pack('C*', 0xA9, 0x42, 0x85, 0x82, 0x60));
# Avoid accidentally manufacturing the legacy duplicated-prefix Superchip
# signature in otherwise NOP-filled synthetic banks.
substr($multicart_2in1_a, 0x0080, 1, "\x18");
substr($multicart_2in1_b, 0x0080, 1, "\x38");
my $multicart_2in1 = $multicart_2in1_a . $multicart_2in1_b;
write_bin(File::Spec->catfile($in, 'multicart_2in1_ambiguous.bin'),
          $multicart_2in1);
# Manual analysis hints: a byte sequence that is intentionally a pointer
# table but has no automatic low/high builder, plus a generic data table.
my $manual_hints = make_rom(4096, 0xF000, 0x0100, "\xA9\x42\x60");
substr($manual_hints, 0x0200, 6, pack('v3', 0xF100, 0xF100, 0xF100));
substr($manual_hints, 0x0300, 16, pack('C*', 0 .. 15));
write_bin(File::Spec->catfile($in, 'manual_hints.bin'), $manual_hints);
# Vector targets may legally point into the high byte of another vector.
# $FFFF is especially useful as a sentinel and must not produce an unresolved
# L_FFFF label merely because the high byte lives inside the IRQ .word.
my $vector_interior = make_rom(4096, 0xF000, 0x0100, "\x00"); # reachable BRK promotes IRQ vector
put16(\$vector_interior, 0xFFE, 0xFFFF);
write_bin(File::Spec->catfile($in, 'vector_interior.bin'), $vector_interior);

# Vector-table bytes can themselves be executable code.  This is not merely a
# theoretical overlap: commercial cartridges use vector bytes as tiny helpers.
# The NMI value below is $604A, but the physical bytes are also LSR A / RTS and
# both addresses are called explicitly.  The source emitter must split the
# vector container so L_FFFA and L_FFFB can be real instruction labels.
my $vector_exec = make_rom(4096, 0xF000, 0x0100,
   "\x20\xFA\xFF\x20\xFB\xFF\x60");
substr($vector_exec, 0xFFA, 2, "\x4A\x60");
put16(\$vector_exec, 0xFFC, 0xF000);
put16(\$vector_exec, 0xFFE, 0xF000);
write_bin(File::Spec->catfile($in, 'vector_exec.bin'), $vector_exec);
write_bin(File::Spec->catfile($in, 'origin_d000.bin'), make_rom(4096, 0xD000, 0x0234, "\xA9\x17\x60"));
write_bin(File::Spec->catfile($in, 'f8.bin'), make_rom(8192, 0xF000, 0x0100, "\xAD\xF8\x1F\x60"));

# VCSC-generated banked images deliberately replace the final physical bank's
# unbonded NMI-vector bytes with a mapper signature.  RESET and IRQ still point
# at equal-size adjacent linker bridge slots.  The complete three-slot shape is
# positive structural code evidence even though NMI is not a hardware root and
# this fixture never executes BRK.
my $vcsc_f8_bridge = chr(0xFF) x 8192;
break_sc_layout(\$vcsc_f8_bridge);
my $bridge =
   "\x2C\xF9\x1F\x4C\x20\xF1" . # NMI: BIT $1FF9; JMP $F120
   "\x2C\xF9\x1F\x4C\x00\xF1" . # RESET: BIT $1FF9; JMP $F100
   "\x2C\xF9\x1F\x4C\x20\xF1";  # IRQ: BIT $1FF9; JMP $F120
for my $base (0, 4096) {
   substr($vcsc_f8_bridge, $base + 0x0FE0, length($bridge), $bridge);
}
substr($vcsc_f8_bridge, 0x1000 + 0x0100, 1, "\x60");
substr($vcsc_f8_bridge, 0x1000 + 0x0120, 1, "\x60");
put16(\$vcsc_f8_bridge, 0x0FFA, 0xFFE0);
put16(\$vcsc_f8_bridge, 0x0FFC, 0xFFE6);
put16(\$vcsc_f8_bridge, 0x0FFE, 0xFFEC);
substr($vcsc_f8_bridge, 0x1FF8, 4, "F8\0\0");
put16(\$vcsc_f8_bridge, 0x1FFC, 0xFFE6);
put16(\$vcsc_f8_bridge, 0x1FFE, 0xFFEC);
write_bin(File::Spec->catfile($in, 'vcsc_f8_vector_bridge.bin'), $vcsc_f8_bridge);

# Tigervision 3F maps a value-selected 2K bank at $F000-$F7FF and fixes the
# final physical 2K at $F800-$FFFF.  RESET starts in the fixed bank, explicitly
# selects lower bank 1 twice (also satisfying Stella's STA-$3F detector), jumps
# into it, then selects bank 2.  Bank 1's physical continuation is JAM while
# bank 2 contains the actual next opcode, proving that the selector is a CFG
# edge rather than an execution-line terminator.  Nonuniform filler avoids
# accidentally creating the Superchip duplicated-prefix signature.
my $threef = join('', map { chr(($_ * 73 + 19) & 0xff) } 0 .. 8191);
substr($threef, 1 * 2048 + 0x0100, 5, "\xA9\x02\x85\x3F\x02");
substr($threef, 2 * 2048 + 0x0104, 3, "\xA9\x42\x60");
substr($threef, 3 * 2048 + 0x0100, 11,
   "\xA9\x01\x85\x3F" .
   "\xA9\x01\x85\x3F" .
   "\x4C\x00\xF1");
for my $v (0, 2, 4) {
   put16(\$threef, 3 * 2048 + 0x07FA + $v, 0xF900);
}
write_bin(File::Spec->catfile($in, 'threef.bin'), $threef);


# The fixed final 2K bank can also be selected into 3F's lower window.  A
# relative branch near the end of that lower-window alias can cross into the
# fixed upper window.  Runtime $F7E7 + BPL $38 targets cartridge address $F821;
# the same physical bytes are emitted under bank 3's fixed .rorg at $FFE7, where
# naively recomputing the operand would invent BPL $0021.  That symbolic branch
# is not representable under the one physical-bank presentation and must stay
# raw.  This is distinct from a genuine unbanked 16-bit $FFxx->$00xx branch.
my $threef_alias_branch = join('', map { chr(($_ * 29 + 11) & 0xff) } 0 .. 8191);
substr($threef_alias_branch, 3 * 2048 + 0x0021, 1, "\x60");
substr($threef_alias_branch, 3 * 2048 + 0x0100, 11,
   "\xA9\x03\x85\x3F" .
   "\xA9\x03\x85\x3F" .
   "\x4C\xE7\xF7");
substr($threef_alias_branch, 3 * 2048 + 0x07E7, 3, "\x10\x38\x60");
for my $v (0, 2, 4) {
   put16(\$threef_alias_branch, 3 * 2048 + 0x07FA + $v, 0xF900);
}
write_bin(File::Spec->catfile($in, 'threef_alias_branch.bin'), $threef_alias_branch);

# Mapper-context abstract-state precision.  Two statically possible paths enter
# the same fixed-bank routine with different lower-bank selections and matching
# X values.  STX $3F must therefore retain X separately for mapper context 1
# and context 3: one continuation enters physical bank 1, while the other
# legally selects the final physical bank into 3F's lower window.  The old
# per-physical-byte state lattice let whichever fixed-bank visit ran last erase
# the other context, losing B1_F180 entirely.
my $threef_context_state = chr(0x02) x 8192;
substr($threef_context_state, 1 * 2048 + 0x0180, 5,
   "\xA9\x11\x85\x90\x60");
substr($threef_context_state, 3 * 2048 + 0x0100, 23,
   "\xAD\x80\x02" .              # LDA SWCHA: abstractly input-dependent
   "\x30\x09" .                  # BMI path selecting final physical bank
   "\xA9\x01\x85\x3F" .        # lower bank 1
   "\xA2\x01" .                  # X carries selector through fixed code
   "\x4C\x20\xF9" .
   "\xA9\x03\x85\x3F" .        # lower bank 3 = final physical bank
   "\xA2\x03" .
   "\x4C\x20\xF9");
substr($threef_context_state, 3 * 2048 + 0x0120, 5,
   "\x86\x3F\x4C\x80\xF1");   # STX $3F; JMP $F180
substr($threef_context_state, 3 * 2048 + 0x0180, 5,
   "\xA9\x33\x85\x93\x60");
for my $v (0, 2, 4) {
   put16(\$threef_context_state, 3 * 2048 + 0x07FA + $v, 0xF900);
}
write_bin(File::Spec->catfile($in, 'threef_context_state.bin'),
          $threef_context_state);

# 3F is not intrinsically an 8K scheme.  Exercise a 32K/16-bank image so the
# CFG state and emitter cannot accidentally bake in four physical 2K banks.
my $threef32 = join('', map { chr(($_ * 41 + 7) & 0xff) } 0 .. 32767);
substr($threef32, 14 * 2048 + 0x0100, 5, "\xA9\x03\x85\x3F\x02");
substr($threef32,  3 * 2048 + 0x0104, 3, "\xA9\x55\x60");
substr($threef32, 15 * 2048 + 0x0100, 11,
   "\xA9\x0E\x85\x3F" .
   "\xA9\x0E\x85\x3F" .
   "\x4C\x00\xF1");
for my $v (0, 2, 4) {
   put16(\$threef32, 15 * 2048 + 0x07FA + $v, 0xF900);
}
write_bin(File::Spec->catfile($in, 'threef32.bin'), $threef32);

# Tigervision 3E extends 3F with an exact $3E RAM-bank selector.  The lower
# 2K window can be switched from ROM to one of 32 external 1K RAM banks; in
# RAM mode $F000-$F3FF reads and $F400-$F7FF writes the same 1K.  Keep the
# selector routine in the fixed final 2K so switching RAM does not make the
# following instruction unknowable, then restore ROM bank 1 and enter it.
my $threee = join('', map { chr(($_ * 59 + 23) & 0xff) } 0 .. 8191);
substr($threee, 1 * 2048 + 0x0100, 3, "\xA9\x42\x60");
substr($threee, 3 * 2048 + 0x0100, 22,
   "\xA9\x02\x85\x3E" .       # select RAM bank 2
   "\xAD\x00\xF0" .            # read RAM alias
   "\x8D\x00\xF4" .            # write same RAM through write alias
   "\xA9\x01\x85\x3F" .       # restore ROM bank 1
   "\xA9\x01\x85\x3F" .       # repeated ROM selector signature
   "\x4C\x00\xF1");
for my $v (0, 2, 4) {
   put16(\$threee, 3 * 2048 + 0x07FA + $v, 0xF900);
}
write_bin(File::Spec->catfile($in, 'threee.bin'), $threee);

# A 3E RAM bank exposes distinct read and write aliases, so an RMW against
# either half has alias-dependent RMW semantics.  Keep the RMW in the fixed
# final 2K after selecting RAM so a forced 3E analysis records the access.
my $threee_rmw = chr(0xEA) x 8192;
substr($threee_rmw, 3 * 2048 + 0x0100, 17,
   "\xA9\x02\x85\x3E" .       # select RAM bank 2
   "\xEE\x00\xF0" .            # INC read alias: legal RMW; write phase ignored
   "\xA9\x01\x85\x3F" .       # restore ROM bank 1
   "\xA9\x01\x85\x3F" .       # repeated ROM selector signature
   "\x60");
for my $v (0, 2, 4) {
   put16(\$threee_rmw, 3 * 2048 + 0x07FA + $v, 0xF900);
}
write_bin(File::Spec->catfile($in, 'threee_rmw.bin'), $threee_rmw);

# Activision/SCABS FE delays the bank decision by one bus cycle after the
# stack-page $01FE access.  In the released-cart JSR idiom, JSR's low return
# address push hits $01FE and the following target-high byte supplies the bank
# bit.  This Decathlon-shaped sequence switches from bank 0 to bank 1 while the
# target bytes in the old mapping are JAM; RTS must return to bank 0.
my $fe = chr(0xEA) x 8192;
break_sc_layout(\$fe);
substr($fe, 0x0000, 1, "\x02");
substr($fe, 0x1000 + 0x0000, 3, "\xA9\x55\x60");
substr($fe, 0x0100, 11,
   "\xA2\xFF\x9A" .        # LDX #$FF; TXS: next JSR low-return push uses $01FE
   "\x20\x00\xD0" .        # JSR $D000: following target-high byte selects FE bank 1
   "\xC6\xC5" .            # DEC $C5 completes Stella's Decathlon FE signature
   "\xA9\x42\x60");        # caller continuation remains in bank 0
for my $v (0, 2, 4) {
   put16(\$fe, 0x0FFA + $v, 0xF100);
   put16(\$fe, 0x1FFA + $v, 0x0000);
}
write_bin(File::Spec->catfile($in, 'fe_flow.bin'), $fe);

# M-Network E7 maps a selectable lower 2K plus a fixed final 2K, with RAM
# overlays in both regions.  Cover all three released ROM sizes because the
# selector-to-physical-bank mapping differs for 8K, 12K, and 16K carts.
my $e7_8k = join('', map { chr(($_ * 31 + 11) & 0xff) } 0 .. 8191);
substr($e7_8k, 1 * 2048 + 0x0100, 3, "\xA9\x42\x60");
substr($e7_8k, 3 * 2048 + 0x0200, 6,
   "\xAD\xE5\xFF" .          # 8K: $1FE5 selects lower physical bank 1
   "\x4C\x00\xF1");
for my $v (0, 2, 4) {
   put16(\$e7_8k, 3 * 2048 + 0x07FA + $v, 0xFA00);
}
write_bin(File::Spec->catfile($in, 'e7_8k.bin'), $e7_8k);

my $e7_12k = join('', map { chr(($_ * 47 + 29) & 0xff) } 0 .. 12287);
substr($e7_12k, 4 * 2048 + 0x0100, 3, "\xA9\x43\x60");
substr($e7_12k, 5 * 2048 + 0x0200, 9,
   "\xAD\xE2\xFF" .          # 12K quirk: $1FE2 aliases physical bank 0
   "\xAD\xE6\xFF" .          # and $1FE6 selects physical bank 4
   "\x4C\x00\xF1");
for my $v (0, 2, 4) {
   put16(\$e7_12k, 5 * 2048 + 0x07FA + $v, 0xFA00);
}
write_bin(File::Spec->catfile($in, 'e7_12k.bin'), $e7_12k);

my $e7_16k = join('', map { chr(($_ * 53 + 17) & 0xff) } 0 .. 16383);
substr($e7_16k, 5 * 2048 + 0x0100, 3, "\xA9\x44\x60");
substr($e7_16k, 7 * 2048 + 0x0200, 27,
   "\xAD\xE7\xFF" .          # lower window -> 1K RAM
   "\x8D\x00\xF0" .          # lower RAM write alias
   "\xAD\x00\xF4" .          # lower RAM read alias
   "\xAD\xE9\xFF" .          # fixed 256-byte RAM block 1
   "\x8D\x00\xF8" .          # fixed RAM write alias
   "\xAD\x00\xF9" .          # fixed RAM read alias
   "\xAD\xE5\xFF" .          # restore lower ROM physical bank 5
   "\x4C\x00\xF1");
for my $v (0, 2, 4) {
   put16(\$e7_16k, 7 * 2048 + 0x07FA + $v, 0xFA00);
}
write_bin(File::Spec->catfile($in, 'e7_16k.bin'), $e7_16k);

# Both E7 RAM regions are split read/write aliases.  A single-address 6502
# RMW is legal in either region with alias-dependent side effects; pin both.
my $e7_rmw = chr(0xEA) x 16384;
substr($e7_rmw, 7 * 2048 + 0x0200, 18,
   "\xAD\xE7\xFF" .          # lower RAM selected
   "\xEE\x00\xF4" .          # INC lower read alias: write phase ignored
   "\xAD\xE9\xFF" .          # fixed RAM block 1 selected
   "\xEE\x00\xF9" .          # INC fixed read alias: write phase ignored
   "\xAD\xE5\xFF" .          # restore ROM bank 5
   "\x60");
for my $v (0, 2, 4) {
   put16(\$e7_rmw, 7 * 2048 + 0x07FA + $v, 0xFA00);
}
write_bin(File::Spec->catfile($in, 'e7_rmw.bin'), $e7_rmw);


# Mapper inference must use executable control flow, not raw byte substrings.
# CPX #$2C followed by this BCS happens to contain 2C B0 0F, the historical
# UA BIT-$0FB0 signature, across an instruction boundary.  This is nevertheless
# an F8 cartridge: LDA $1FF9 changes the bank supplying the next opcode.  The
# old-bank next byte is deliberately JAM; bank 1 contains the real continuation.
my $f8_false_ua = chr(0xEA) x 8192;
break_sc_layout(\$f8_false_ua);
substr($f8_false_ua, 0x0100, 10,
   "\xA2\x00" .                 # LDX #0
   "\xE0\x2C" .                 # CPX #$2C
   "\xB0\x0F" .                 # BCS F115; raw bytes include 2C B0 0F
   "\xAD\xF9\x1F" .            # LDA $1FF9: F8 -> bank 1
   "\x02");                      # JAM only if the switch is ignored
substr($f8_false_ua, 0x0115, 1, "\x60");
substr($f8_false_ua, 0x1000 + 0x0109, 9,
   "\xA9\x42\xAA\xA8\xE8\xCA\xC8\x88\x60");
# Only bank 0 has a plausible RESET vector, so competing hypotheses begin from
# the same physical execution path rather than winning on vector-shaped filler.
for my $v (0, 2, 4) {
   put16(\$f8_false_ua, 0x0FFA + $v, 0xF100);
   put16(\$f8_false_ua, 0x1FFA + $v, 0x0000);
}
write_bin(File::Spec->catfile($in, 'f8_false_ua_flow.bin'), $f8_false_ua);

# A raw UA-family byte signature is only candidate evidence.  It must not erase
# a narrower mapper whose established selector actually changes banks.  This
# models an ordinary F8 image with an unreachable LDA $02C0 byte sequence in
# data: both no-switch continuations are locally harmless, so the decision must
# come from F8's real $1FF9 bank-changing edge rather than a JAM escape.
my $f8_raw_ua_data = chr(0xEA) x 8192;
break_sc_layout(\$f8_raw_ua_data);
substr($f8_raw_ua_data, 0x0100, 6,
   "\xAD\xF9\x1F" .            # LDA $1FF9: F8 -> bank 1
   "\xA9\x11\x60");             # harmless no-switch continuation
substr($f8_raw_ua_data, 0x1000 + 0x0103, 3,
   "\xA9\x42\x60");             # actual F8 continuation in bank 1
substr($f8_raw_ua_data, 0x0800, 3, "\xAD\xC0\x02"); # unreachable raw UA signature
for my $v (0, 2, 4) {
   put16(\$f8_raw_ua_data, 0x0FFA + $v, 0xF100);
   put16(\$f8_raw_ua_data, 0x1FFA + $v, 0x0000);
}
write_bin(File::Spec->catfile($in, 'f8_raw_ua_data.bin'), $f8_raw_ua_data);

# Branch-edge state must constrain the tested flag.  This F8 RESET path
# switches into bank 0, reads the unknown RIOT timer, then uses mutually
# exhaustive BMI/BPL tests.  If BMI falls through, N is necessarily clear and
# BPL must be taken; the intervening JAM byte is data and is unreachable.  A
# path-insensitive fork that forgets the first branch condition falsely kills
# the otherwise-correct F8 mapper hypothesis.
my $f8_branch_edge = chr(0xEA) x 8192;
break_sc_layout(\$f8_branch_edge);
substr($f8_branch_edge, 0x1000 + 0x0100, 4,
   "\xAD\xF8\xFF\x02");                    # F8 -> bank0; old-bank JAM
substr($f8_branch_edge, 0x0103, 9,
   "\xAD\x84\x02" .                        # LDA INTIM: N unknown
   "\x30\xFB" .                              # BMI F103
   "\x10\x01" .                              # BPL F10B if BMI fell through
   "\x02" .                                      # impossible fallthrough JAM
   "\x60");                                      # F10B: RTS
for my $v (0, 2, 4) {
   put16(\$f8_branch_edge, 0x0FFA + $v, 0x0000);
   put16(\$f8_branch_edge, 0x1FFA + $v, 0xF100);
}
write_bin(File::Spec->catfile($in, 'f8_branch_edge_flags.bin'), $f8_branch_edge);

# Positive mapper flow must outrank a merely possible JAM caused by incomplete
# abstract data state.  Raw bytes elsewhere make the legacy detector say E0.
# The E0 RESET path never executes an E0 selector and returns immediately.  F8
# instead performs a real bank-1 -> bank-0 selector transition, then branches on
# unknown RAM; one over-approximated branch reaches JAM while the other returns.
# The possible JAM must not erase the demonstrated F8 switching mechanism.
my $f8_cross_vs_possible_jam = chr(0x02) x 8192;
break_sc_layout(\$f8_cross_vs_possible_jam);
substr($f8_cross_vs_possible_jam, 0x0400, 3, "\x8D\xE0\x1F"); # raw E0 signature only
substr($f8_cross_vs_possible_jam, 0x1000 + 0x0100, 4,
   "\xAD\xF8\x1F\x60");                  # F8: switch bank1 -> bank0; E0: RTS
substr($f8_cross_vs_possible_jam, 0x0103, 6,
   "\xA5\x80" .                             # unknown RAM value
   "\xD0\x01" .                             # BNE -> RTS; fallthrough is possible JAM
   "\x02" .                                   # possible, not proven, JAM path
   "\x60");                                   # valid continuation
for my $v (0, 2, 4) {
   put16(\$f8_cross_vs_possible_jam, 0x0FFA + $v, 0x0000);
   put16(\$f8_cross_vs_possible_jam, 0x1FFA + $v, 0xF100);
}
write_bin(File::Spec->catfile($in, 'f8_cross_switch_possible_jam.bin'),
          $f8_cross_vs_possible_jam);

# Concrete execution takes BEQ because RIOT RAM starts at zero.  Static RESET
# analysis does not know that RAM value, so historically it promoted both arms
# and called the never-observed fallthrough JAM established code.  An unknown
# branch arm that was not seen concretely now gets a mapper-aware sanity walk;
# this fallthrough must be rejected without rejecting the branch or cartridge.
my $static_branch_jam = make_rom(4096, 0xF000, 0x0100,
   "\xA5\x80" .                            # LDA $80: abstractly unknown, concretely 0
   "\xF0\x01" .                            # BEQ F105: concrete arm
   "\x02" .                                  # never-observed JAM fallthrough
   "\x60");                                  # F105: RTS
write_bin(File::Spec->catfile($in, 'static_branch_unobserved_jam.bin'),
          $static_branch_jam);

# Same confidence rule through an unconditional jump: the unobserved fall arm
# jumps to JAM rather than containing it directly.  Validation must follow the
# deterministic JMP before deciding the edge is bad.
my $static_branch_jmp_jam = make_rom(4096, 0xF000, 0x0100,
   "\xA5\x80" .                            # LDA $80
   "\xF0\x03" .                            # BEQ F107: concrete arm
   "\x4C\x10\xF1" .                       # unobserved JMP F110
   "\x60");                                  # F107: RTS
substr($static_branch_jmp_jam, 0x0110, 1, "\x02");
write_bin(File::Spec->catfile($in, 'static_branch_unobserved_jmp_jam.bin'),
          $static_branch_jmp_jam);

# Critical mapper caveat: an unobserved branch arm is good even when the byte
# physically following a selector is JAM in the old F8 bank.  The LDA $1FF8
# switches bank 1 -> bank 0; the next opcode at F107 must therefore be fetched
# from bank 0, where it is RTS.  Rejecting the old-bank JAM would be a false
# negative caused by validating bytes instead of mapper-aware execution flow.
my $static_branch_hotspot = chr(0xEA) x 8192;
break_sc_layout(\$static_branch_hotspot);
substr($static_branch_hotspot, 0x1000 + 0x0100, 10,
   "\xA5\x80" .                            # LDA $80: concrete zero
   "\xF0\x05" .                            # BEQ F109: concrete arm
   "\xAD\xF8\x1F" .                       # unobserved arm selects bank 0
   "\x02" .                                  # bank-1 F107 JAM: must never be fetched
   "\xEA" .                                  # F108
   "\x60");                                  # bank-1 F109 concrete RTS
substr($static_branch_hotspot, 0x0107, 1, "\x60"); # bank-0 F107 actual successor
# Stamp VCSC's explicit F8 signature so concrete discovery is trusted for this
# synthetic banked image.  The four-byte signature intentionally occupies the
# otherwise-unused NMI vector bytes at $FFF8-$FFFB; RESET/IRQ remain ordinary.
substr($static_branch_hotspot, 0x1FF8, 4, "F8\0\0");
put16(\$static_branch_hotspot, 0x1FFC, 0xF100);
put16(\$static_branch_hotspot, 0x1FFE, 0xF100);
write_bin(File::Spec->catfile($in, 'static_branch_hotspot_avoids_jam.bin'),
          $static_branch_hotspot);

# UASW can be inferred from execution semantics even without a raw detector
# signature.  Under UASW, reading $0220 selects bank 1; under UA it selects
# bank 0, while the other 8K hypotheses do not make this transition.  The
# physical byte after the selector is JAM only in the losing hypotheses.
my $uasw_flow = chr(0xEA) x 8192;
break_sc_layout(\$uasw_flow);
substr($uasw_flow, 0x0100, 4, "\xAD\x20\x02\x02");
substr($uasw_flow, 0x1000 + 0x0103, 1, "\x60");
for my $v (0, 2, 4) {
   put16(\$uasw_flow, 0x0FFA + $v, 0xF100);
   put16(\$uasw_flow, 0x1FFA + $v, 0x0000);
}
write_bin(File::Spec->catfile($in, 'uasw_flow_only.bin'), $uasw_flow);

# Raw UA-family signatures establish the family but do not by themselves
# distinguish the two selector polarities.  Under ordinary UA, $02C0 selects
# bank 1; under UASW it selects bank 0.  The losing variant therefore fetches
# JAM from the old bank while the correct variant reaches RTS in bank 1.
my $ua_raw_variant = chr(0xEA) x 8192;
break_sc_layout(\$ua_raw_variant);
substr($ua_raw_variant, 0x0100, 4, "\xAD\xC0\x02\x02");
substr($ua_raw_variant, 0x1000 + 0x0103, 1, "\x60");
for my $v (0, 2, 4) {
   put16(\$ua_raw_variant, 0x0FFA + $v, 0xF100);
   put16(\$ua_raw_variant, 0x1FFA + $v, 0x0000);
}
write_bin(File::Spec->catfile($in, 'ua_raw_variant.bin'), $ua_raw_variant);

# $021F,X is one of the historical UA detector signatures.  With X=1 its
# effective $0220 access selects bank 1 only under the swapped UASW polarity.
# This pins behavioral variant selection without relying on VCSC tail metadata.
my $uasw_raw_variant = chr(0xEA) x 8192;
break_sc_layout(\$uasw_raw_variant);
substr($uasw_raw_variant, 0x0100, 6, "\xA2\x01\xBD\x1F\x02\x02");
substr($uasw_raw_variant, 0x1000 + 0x0105, 1, "\x60");
for my $v (0, 2, 4) {
   put16(\$uasw_raw_variant, 0x0FFA + $v, 0xF100);
   put16(\$uasw_raw_variant, 0x1FFA + $v, 0x0000);
}
write_bin(File::Spec->catfile($in, 'uasw_raw_variant.bin'), $uasw_raw_variant);

# Parker Brothers E0 is a segmented mapper, not a whole-4K bank switch.  RESET
# executes from fixed physical bank 7, jumps into default segment 0 (bank 4),
# then LDA $FFE0 replaces that segment with bank 0.  The byte physically after
# the selector in bank 4 is JAM; the actual next fetch comes from bank 0.
my $e0_flow = chr(0x02) x 8192;
break_sc_layout(\$e0_flow);
substr($e0_flow, 7 * 1024, 3, "\x4C\x00\xF1");          # fixed bank7: JMP $F100
substr($e0_flow, 4 * 1024 + 0x0100, 4, "\xAD\xE0\xFF\x02");
substr($e0_flow, 0x0103, 12,
   "\xAD\xE9\xFF" .                                  # E0 segment1 selector/signature
   "\xA9\x42\xAA\xA8\xE8\xCA\xC8\x88\x60");
for my $v (0, 2, 4) {
   put16(\$e0_flow, 7 * 1024 + 0x03FA + $v, 0xFC00);
}
write_bin(File::Spec->catfile($in, 'e0_flow_only.bin'), $e0_flow);

# An ordinary F8 program can use indexed ROM reads in the E0 selector address
# range.  Under a wrongly assumed E0 mapping, LDA $FFE6,Y below changes segment
# 0 from physical bank 4 to bank 6 and makes the model look self-consistent.
# Indexed traffic is deliberately not a Stella E0 detector signature, so it
# must not bootstrap E0 family admission from model-dependent execution alone.
my $f8_indexed_e0_alias = chr(0xEA) x 8192;
break_sc_layout(\$f8_indexed_e0_alias);
substr($f8_indexed_e0_alias, 0x1000 + 0x0100, 6,
   "\xA0\x00" .                         # LDY #0
   "\xB9\xE6\xFF" .                   # LDA $FFE6,Y: ordinary F8 ROM read
   "\x60");                              # F8 continuation
substr($f8_indexed_e0_alias, 6 * 1024 + 0x0105, 1, "\x60");
for my $v (0, 2, 4) {
   put16(\$f8_indexed_e0_alias, 0x0FFA + $v, 0x0000);
   put16(\$f8_indexed_e0_alias, 0x1FFA + $v, 0xF100);
}
write_bin(File::Spec->catfile($in, 'f8_indexed_e0_alias.bin'),
          $f8_indexed_e0_alias);

# Stella checks its narrow E0 signatures before its special 8K-E7 signatures.
# This fixture intentionally contains both.  E0 sees one possible JAM arm but
# also established E0 selector traffic; E7 must not steal the image merely
# because its alternative mapping makes that speculative arm look cleaner.
my $e0_e7_signature_precedence = chr(0xEA) x 8192;
break_sc_layout(\$e0_e7_signature_precedence);
substr($e0_e7_signature_precedence, 7 * 1024, 12,
   "\xAD\xE4\xFF" .                    # 8K E7 detector signature
   "\x8D\xE9\xFF" .                    # canonical E0 STA $FFE9 signature
   "\xA5\x80" .                         # abstractly unknown RAM value
   "\xD0\x01" .                         # BNE -> RTS; fallthrough may JAM
   "\x02" .                               # possible JAM path
   "\x60");                               # valid continuation
for my $v (0, 2, 4) {
   put16(\$e0_e7_signature_precedence, 7 * 1024 + 0x03FA + $v, 0xFC00);
}
write_bin(File::Spec->catfile($in, 'e0_e7_signature_precedence.bin'),
          $e0_e7_signature_precedence);

# The same rule must work for a speculative island.  The detached routine is
# in physical bank 4 at runtime $F203.  Its E0 selector changes segment 0 to
# bank 0; the old-bank next byte is JAM, while bank 0 contains the continuation.
my $e0_island = chr(0xEA) x 8192;
break_sc_layout(\$e0_island);
substr($e0_island, 7 * 1024, 1, "\x60");               # mapper-neutral RESET path
for my $v (0, 2, 4) {
   put16(\$e0_island, 7 * 1024 + 0x03FA + $v, 0xFC00);
   # Presentation-origin evidence for physical bank 4; E0 ignores these as
   # hardware vectors, but they make the synthetic island's runtime $F2xx
   # placement unambiguous to the source emitter.
   put16(\$e0_island, 4 * 1024 + 0x03FA + $v, 0xF203);
}
substr($e0_island, 4 * 1024 + 0x0200, 7,
   "\x02\x12\x22" .                                  # rejected-start barrier
   "\xAD\xE0\xFF" .                                  # E0 -> bank0 in segment0
   "\x02");                                           # old-bank JAM, never fetched
substr($e0_island, 0x0206, 12,
   "\xAD\xE9\xFF" .                                  # selector + E0 signature
   "\xA9\x42\xAA\xA8\xE8\xCA\xC8\x88\x60");
write_bin(File::Spec->catfile($in, 'e0_speculative_banked_island.bin'), $e0_island);

# A plain F8 ROM may legitimately read ordinary ROM in $F080-$F0FF.
# Read-window-looking evidence alone must not promote it to Superchip.
write_bin(File::Spec->catfile($in, 'f8_sc_read_only.bin'),
   make_rom(8192, 0xF000, 0x0100, "\xAD\x80\xF0\xAD\xF8\x1F\x60"));

# Ordinary banked ROMs may also write cartridge space.  A write to the
# Superchip-looking $x000-$x07F alias is not enough by itself: automatic
# semantic promotion requires established use of the $x080-$x0FF read alias as
# well.  Pin that rule at every
# F8/F6/F4 size because corpus false positives occurred in all three families.
write_bin(File::Spec->catfile($in, 'f8_sc_write_only.bin'),
   make_rom(8192, 0xF000, 0x0100, "\x8D\x20\xF0\xAD\xF8\x1F\x60"));
write_bin(File::Spec->catfile($in, 'f6_sc_write_only.bin'),
   make_rom(16384, 0xF000, 0x0100, "\x8D\x20\xF0\xAD\xF6\x1F\x60"));
write_bin(File::Spec->catfile($in, 'f4_sc_write_only.bin'),
   make_rom(32768, 0xF000, 0x0100, "\x8D\x20\xF0\xAD\xF4\x1F\x60"));

# The two aliases need not use the same RAM offset.  This is still genuine
# split-address SC behavior and must not be rejected just because no individual
# byte is observed on both sides of the analysis.
write_bin(File::Spec->catfile($in, 'f8sc_disjoint_offsets.bin'),
   make_rom(8192, 0xF000, 0x0100,
      "\x8D\x20\xF0\xAD\xA1\xF0\xAD\xF8\x1F\x60"));

# RMW instructions are legal on either Superchip alias.  On the write alias
# the read phase randomizes the backing byte before the write phase; on the
# read alias the read is real and the write phase is ignored.  RMW is therefore
# diagnostic/neutral evidence, not a mapper contradiction or positive SC proof.
write_bin(File::Spec->catfile($in, 'plain4k_sc_rmw_only.bin'),
   make_rom(4096, 0xF000, 0x0100, "\x0E\x00\xF0\x60"));
write_bin(File::Spec->catfile($in, 'plain4k_sc_rmw_write_alias.bin'),
   make_rom(4096, 0xF000, 0x0100,
      "\x8D\x20\xF0" .      # SC-looking write evidence
      "\xEE\x40\xF0" .      # legal RMW on write alias
      "\x60"));
write_bin(File::Spec->catfile($in, 'plain4k_sc_rmw_read_alias.bin'),
   make_rom(4096, 0xF000, 0x0100,
      "\x8D\x20\xF0" .      # SC-looking write evidence
      "\xEE\x80\xF0" .      # legal RMW on read alias
      "\x60"));

# Even paired semantic SC evidence must not override established RESET/control
# flow through the SC write port: instruction fetch there proves those physical
# ROM bytes are intended to execute and therefore vetoes automatic SC.
write_bin(File::Spec->catfile($in, 'plain4k_sc_write_port_exec.bin'),
   make_rom(4096, 0xF000, 0x0000, "\x8D\x20\xF0\xAD\xA0\xF0\x60"));

# Historical Stella 4KSC images use ASCII "SC" in the unbonded NMI-vector
# bytes at $FFFA-$FFFB.  This is explicit mapper metadata just like VCSC's
# newer 4-byte "4KSC" signature, and must work without semantic SC accesses.
my $stella_4ksc_marker = make_rom(4096, 0xF000, 0x0100, "\xA9\x42\x60");
substr($stella_4ksc_marker, 0x0080, 1, "\x18"); # do not rely on prefix duplication
substr($stella_4ksc_marker, 0x0FFA, 2, "SC");
write_bin(File::Spec->catfile($in, 'stella_4ksc_marker.bin'), $stella_4ksc_marker);
write_bin(File::Spec->catfile($in, 'f6.bin'), make_rom(16384, 0xF000, 0x0100, "\xAD\xF6\x1F\x60"));

# SpectraVideo CompuMate: four 4K ROM banks are selected through SWCHA D1:D0.
# Bank 3 powers up with RAM disabled.  The startup write selects bank 0, where
# the continuation returns; without the CM switch the bank-3 continuation is a
# HLT.  Repeated SWCHA/SWACNT byte patterns provide independent CM-family
# evidence without relying on the 16K size.
my $cm = chr(0xEA) x 16384;
for my $b (0 .. 3) {
   my $base = $b * 4096;
   substr($cm, $base + 0x80, 1, chr(0x20 + $b));
   for my $v (0, 2, 4) {
      put16(\$cm, $base + 0x0FFA + $v, 0xF100);
   }
}
substr($cm, 3 * 4096 + 0x0100, 6, "\xA9\x10\x8D\x80\x02\x02");
substr($cm, 0 * 4096 + 0x0105, 1, "\x60");
my $cm_protocol = ("\x8D\x80\x02" x 4) .
                  ("\xAD\x80\x02" x 4) .
                  "\x8D\x81\x02";
substr($cm, 1 * 4096 + 0x0300, length($cm_protocol), $cm_protocol);
write_bin(File::Spec->catfile($in, 'cm.bin'), $cm);

# CM software commonly preserves controller-input bits while changing only the
# bank-select bits.  This leaves a partially-known SWCHA value: D1:D0 are known
# after AND #$FC, while the upper input bits remain unknown.  Execution in the
# lower 2K needs only D1:D0, so the analysis must still follow the switch to
# bank 0 instead of requiring all eight SWCHA bits to be known.
my $cm_masked = chr(0xEA) x 16384;
for my $b (0 .. 3) {
   my $base = $b * 4096;
   substr($cm_masked, $base + 0x80, 1, chr(0x30 + $b));
   for my $v (0, 2, 4) {
      put16(\$cm_masked, $base + 0x0FFA + $v, 0xF100);
   }
}
substr($cm_masked, 3 * 4096 + 0x0100, 9,
   "\xAD\x80\x02" .      # LDA SWCHA: controller bits unknown
   "\x29\xFC" .          # bank D1:D0 become known zero
   "\x8D\x80\x02" .   # STA SWCHA: select bank 0
   "\x02");               # old bank continuation must not execute
substr($cm_masked, 0 * 4096 + 0x0108, 1, "\x60");
substr($cm_masked, 1 * 4096 + 0x0300, length($cm_protocol), $cm_protocol);
write_bin(File::Spec->catfile($in, 'cm_masked.bin'), $cm_masked);

# A wrong mapper must not win merely because it traces less code.  Both F6 and
# JANE are viable here: the ordinary 16K/F6 reset path in bank 3 exits the
# statically decoded cartridge window, while JANE's fixed startup bank 1 simply
# returns.  There is no JANE signature or JANE-specific selector evidence, so
# fewer dynamic exits would be exactly backwards: the truncated JANE CFG is not
# positive mapper evidence.  Preserve the normal 16K default, F6.
my $f6_jane_exit_tie = chr(0xEA) x 16384;
break_sc_layout(\$f6_jane_exit_tie);
substr($f6_jane_exit_tie, 0 * 4096 + 0x0100, 1, "\x60");
substr($f6_jane_exit_tie, 1 * 4096 + 0x0100, 1, "\x60");
substr($f6_jane_exit_tie, 2 * 4096 + 0x0100, 1, "\x60");
substr($f6_jane_exit_tie, 3 * 4096 + 0x0100, 3, "\x4C\x80\x00");
for my $b (0 .. 3) {
   for my $v (0, 2, 4) {
      put16(\$f6_jane_exit_tie, $b * 4096 + 0x0FFA + $v, 0xF100);
   }
}
write_bin(File::Spec->catfile($in, 'f6_jane_exit_tie.bin'), $f6_jane_exit_tie);


# A coherent JANE startup-bank interpretation is not mapper evidence by itself.
# This fixture deliberately makes the ordinary F6 power-on bank halt while
# JANE's fixed bank 1 returns cleanly, but contains neither the Stella JANE
# signature nor an established access to JANE's unique $1FF0/$1FF1 selectors.
# Automatic inference must keep the normal 16K default, F6, rather than rescue
# the image by choosing whichever startup bank happens to decode farther.
my $f6_jane_no_evidence = chr(0xEA) x 16384;
break_sc_layout(\$f6_jane_no_evidence);
substr($f6_jane_no_evidence, 1 * 4096 + 0x0100, 1, "\x60");
substr($f6_jane_no_evidence, 3 * 4096 + 0x0100, 1, "\x02");
for my $b (0 .. 3) {
   for my $v (0, 2, 4) {
      put16(\$f6_jane_no_evidence, $b * 4096 + 0x0FFA + $v, 0xF100);
   }
}
write_bin(File::Spec->catfile($in, 'f6_jane_no_evidence_rescue.bin'),
   $f6_jane_no_evidence);



write_bin(File::Spec->catfile($in, 'f4.bin'), make_rom(32768, 0xF000, 0x0100, "\xAD\xF4\x1F\x60"));

# CBS RAM Plus / FA: three 4K banks, selectors $1FF8-$1FFA, 256 bytes
# of RAM with write $1000-$10FF and read $1100-$11FF.  The first $200
# physical bytes of each bank are therefore hidden from runtime ROM fetches.
# Use distinct mirrored 6507 origins to prove origin inference is not tied to
# $F000, and chain bank2 -> bank0 -> bank1 through FA hotspots.
my $fa = "\x02" x 12288;
for my $b (0 .. 2) {
   my $base = $b * 4096;
   my $origin = 0x3000 + $b * 0x2000;
   substr($fa, $base + 0x0208, 0x0B, "\xEA" x 0x0B);
   for my $v (0, 2, 4) {
      put16(\$fa, $base + 0x0FFA + $v, $origin + 0x0208);
   }
}
substr($fa, 0x2000 + 0x0208, 3, "\xAD\xF8\x1F"); # bank2 -> bank0
substr($fa, 0x0000 + 0x020B, 3, "\xAD\xF9\x1F"); # bank0 -> bank1
substr($fa, 0x1000 + 0x020E, 1, "\x60");             # bank1 RTS
write_bin(File::Spec->catfile($in, 'fa.bin'), $fa);

# Native split-address cartridge RAM has alias-dependent but legal RMW
# behavior.  FA's split is $F000-$F0FF write / $F100-$F1FF read.  Exercise
# both aliases so the diagnostic count stays pinned without vetoing FA.
my $fa_rmw_write = $fa;
substr($fa_rmw_write, 2 * 4096 + 0x0208, 4, "\xEE\x20\xF0\x60");
write_bin(File::Spec->catfile($in, 'fa_rmw_write.bin'), $fa_rmw_write);
my $fa_rmw_read = $fa;
substr($fa_rmw_read, 2 * 4096 + 0x0208, 4, "\xEE\x20\xF1\x60");
write_bin(File::Spec->catfile($in, 'fa_rmw_read.bin'), $fa_rmw_read);

# CV competes with ordinary mirrored 2K ROM.  A deliberate CV tail signature
# plus legal RMW on either split-RAM alias must remain viable CV; RMW itself is
# diagnostic rather than positive or contradictory mapper evidence.
for my $case ([cv_rmw_read => 0xF020], [cv_rmw_write => 0xF420]) {
   my ($name, $addr) = @$case;
   my $rom = make_rom(2048, 0xF800, 0x0100, pack('C v C', 0xEE, $addr, 0x60));
   substr($rom, 0x07F8, 4, "CV\0\0");
   write_bin(File::Spec->catfile($in, "$name.bin"), $rom);
}

# Stella accepts two 4K storage forms for the intrinsically 2K CV mapper.
# A doubled 2K image is analyzed as the final 2K ROM and preserved exactly;
# the MagiCard-style save image stores initial cartridge RAM/padding in the
# first 2K and the actual CV ROM in the final 2K.
my $cv_2k = make_rom(2048, 0xF800, 0x0100, "\xA9\x42\x99\x00\xF4\x60");
my $cv_doubled_4k = $cv_2k . $cv_2k;
write_bin(File::Spec->catfile($in, 'cv_doubled_4k.bin'), $cv_doubled_4k);
my $cv_saved_prefix = join('', map { chr(($_ * 37 + 11) & 255) } 0 .. 1023) . ("\xFF" x 1024);
my $cv_saved_4k = $cv_saved_prefix . $cv_2k;
write_bin(File::Spec->catfile($in, 'cv_saved_4k.bin'), $cv_saved_4k);

# A bank origin can be inferred from absolute JMP evidence even when that bank
# has unusable vectors.  Bank 1 keeps one real RESET path so the cartridge still
# contains established executable code under the zero-instruction success rule.
my $jmp_origins = chr(0xEA) x 8192;
break_sc_layout(\$jmp_origins);
substr($jmp_origins, 0x0100, 3, pack('C v', 0x4C, 0xD234));
substr($jmp_origins, 0x1000 + 0x0100, 3, pack('C v', 0x4C, 0xF456));
for my $v (0, 2, 4) {
   put16(\$jmp_origins, 0x0FFA + $v, 0x0000);
   put16(\$jmp_origins, 0x1FFA + $v, 0xF100);
}
write_bin(File::Spec->catfile($in, 'jmp_origin_f8.bin'), $jmp_origins);

# DPC is uniquely recognizable by its 10K/10495-byte physical layout.  The
# first 8K are two F8-style 4K program banks; the following 2K are DPC data
# ROM and the standard dump carries a final 255-byte RNG table.
my $dpc = chr(0xEA) x 10495;
substr($dpc, 0x0880, 7, "\xAD\x00\x10\xAD\xF9\x1F\x60");
substr($dpc, 0x1000 + 0x0880, 7, "\xAD\x01\x10\xAD\xF8\x1F\x60");
for my $v (0, 2, 4) {
   put16(\$dpc, 0x0FFA + $v, 0xD880);
   put16(\$dpc, 0x1FFA + $v, 0xF880);
}
for my $i (0x2000 .. 0x28FE) {
   substr($dpc, $i, 1, chr(($i * 29 + 7) & 255));
}
write_bin(File::Spec->catfile($in, 'dpc.bin'), $dpc);

# Wickstead Design / Pursuit of the Pink Panther has two file forms in Stella.
# WDSW is the historical 8K+3 preservation dump: its physical 1K chunks 2/3
# are reversed and the last three bytes are outside the emulated ROM.  WD is
# the corrected 8192-byte ordering and is detected by Stella's LDA $39; JMP
# signature.  Both use the same four-segment hardware and delayed TIA selector.
# Power-on arrangement 0 maps logical 0,0,1,3, so the WDSW vector in physical
# file chunk 2 (logical bank 3 after correction) enters bank 0 at bus $1400.
my $wdsw = chr(0x02) x 8195;
substr($wdsw, 0x0000, 6, "\xA5\x39\x4C\x05\xD4\x60");
substr($wdsw, 0x0400 + 3, 1, "\x60");
for my $v (0, 2, 4) {
   put16(\$wdsw, 0x0800 + 0x03FA + $v, 0xD400);
}
substr($wdsw, 8192, 3, "\x12\x34\x56");
write_bin(File::Spec->catfile($in, 'wdsw_bad_dump.bin'), $wdsw);

# Correct the historical dump to Stella's ordinary 8K WD file layout by
# swapping physical chunks 2/3 and removing the three preservation bytes.
my $wd = substr($wdsw, 0, 8192);
my $wd_chunk2 = substr($wd, 2 * 1024, 1024);
my $wd_chunk3 = substr($wd, 3 * 1024, 1024);
substr($wd, 2 * 1024, 1024, $wd_chunk3);
substr($wd, 3 * 1024, 1024, $wd_chunk2);
write_bin(File::Spec->catfile($in, 'wd.bin'), $wd);

# WD deliberately latches reads from TIA $30-$3F.  $3E/$3F are not ordinary
# readable TIA registers, but under WD they are mapper selectors and therefore
# positive mapper-aware evidence rather than invalid-hardware evidence.
my $wd_speculative_hotspot = $wd;
substr($wd_speculative_hotspot, 0x0200, 5, "\x02\x12\x22\xA5\x3E");
# Reading $3E selects WD arrangement 6; its $1000 segment comes from physical
# bank 2, so put the post-hotspot continuation at the same runtime PC there.
substr($wd_speculative_hotspot, 2 * 1024 + 0x0205, 7,
   "\xAA\xE8\xCA\xA8\xC8\x88\x60");
write_bin(File::Spec->catfile($in, 'wd_speculative_hotspot.bin'),
   $wd_speculative_hotspot);

# The WD exception is direction-sensitive: WD latches reads, not writes.
# Therefore STA $3E remains an invalid ordinary TIA write in detached code.
my $wd_speculative_wrong_direction = $wd;
substr($wd_speculative_wrong_direction, 0x0200, 14,
   "\x02\x12\x22" .
   "\xA9\x01\x85\x3E\xAA\xE8\xCA\xA8\xC8\x88\x60");
my $wd_wrong_direction_bin = File::Spec->catfile($tmp, 'wd_speculative_wrong_direction.bin');
write_bin($wd_wrong_direction_bin, $wd_speculative_wrong_direction);

my $wdsw_rmw_read = $wdsw;
substr($wdsw_rmw_read, 0x0000, 4, "\xEE\x20\xF0\x60");
write_bin(File::Spec->catfile($in, 'wdsw_rmw_read.bin'), $wdsw_rmw_read);
my $wdsw_rmw_write = $wdsw;
substr($wdsw_rmw_write, 0x0000, 4, "\xEE\x60\xF0\x60");
write_bin(File::Spec->catfile($in, 'wdsw_rmw_write.bin'), $wdsw_rmw_write);


# Amiga Power Play FC stages a target bank through $1FF8/$1FF9 and changes
# the visible 4K bank only when $1FFC is accessed.  Deliberate JAMs in the old
# bank immediately after each commit prove that the next opcode comes from the
# newly committed bank, while the NOP before the first commit proves staging
# alone does not change the active bank.
my $fc = chr(0xEA) x 32768;
my $fc_entry = 0x0100;
my $fc_code =
   "\xA9\x1A" .             # LDA #$1A
   "\x8D\xF8\x1F" .        # STA $1FF8 -> pending low = 2
   "\x4A\x4A" .             # LSR; LSR -> A = 6
   "\x8D\xF9\x1F" .        # STA $1FF9 -> oversized-high fallback => target 6
   "\xEA" .                 # still bank 0 before commit
   "\xAD\xFC\x1F";          # LDA $1FFC -> commit bank 6
substr($fc, $fc_entry, length($fc_code), $fc_code);
my $fc_after_read = $fc_entry + length($fc_code);
substr($fc, $fc_after_read, 1, "\x02"); # old-bank continuation is JAM
my $fc6_code =
   "\xA9\x03" .             # LDA #3
   "\x8D\xF8\x1F" .        # stage target 3, bank 6 still active
   "\x8D\xFC\x1F";          # write $1FFC -> commit bank 3
substr($fc, 6 * 4096 + $fc_after_read, length($fc6_code), $fc6_code);
my $fc_after_write = $fc_after_read + length($fc6_code);
substr($fc, 6 * 4096 + $fc_after_write, 1, "\x02"); # old bank 6 is JAM
substr($fc, 3 * 4096 + $fc_after_write, 1, "\x60"); # committed bank 3 RTS
for my $v (0, 2, 4) {
   put16(\$fc, 0x0FFA + $v, 0xF000 + $fc_entry);
}
write_bin(File::Spec->catfile($in, 'fc.bin'), $fc);

# A single read of FC's commit address is not evidence of the staged FC
# protocol.  In a one-bank image it is observationally the same ROM read as
# plain 4K and must not bootstrap FC from its own hypothetical decode.
my $fc_commit_only = make_rom(4096, 0xF000, 0x0100,
   "\xAD\xFC\x1F\x60");
write_bin(File::Spec->catfile($in, 'fc_commit_only_4k.bin'), $fc_commit_only);

# Likewise, CV must not prove itself merely by relabeling an ordinary 4K ROM
# read as its split cartridge-RAM read port.  There is deliberately no CV tail
# or Stella-style indexed-store signature here.
my $cv_uncorroborated_ram = make_rom(4096, 0xF000, 0x0900,
   "\xAD\x00\xF2\x60");
write_bin(File::Spec->catfile($in, 'cv_uncorroborated_ram.bin'),
   $cv_uncorroborated_ram);

# E7's fixed split-RAM window likewise overlaps ordinary cartridge-space
# traffic under F8.  Without an E7 selector/signature, relabeling those cycles
# as RAM is not independent mapper evidence.
my $e7_uncorroborated_ram = make_rom(8192, 0xF000, 0x0100,
   "\x8D\x00\xF8\xAD\x00\xF9\x60");
break_sc_layout(\$e7_uncorroborated_ram);
write_bin(File::Spec->catfile($in, 'e7_uncorroborated_ram.bin'),
   $e7_uncorroborated_ram);

# GameLine can reinterpret ordinary RIOT-mirror reads as segment selectors and
# subsequent cart reads as RAM.  Those model-relative facts cannot make GL beat
# an otherwise viable plain 4K image without independent GL evidence.
my $gl_uncorroborated_ram = make_rom(4096, 0xF000, 0x0100,
   "\xAD\x84\x05" .       # under GL: segment 1 -> RAM bank 4
   "\xAD\x00\xF4" .       # under GL: read that RAM window
   "\x60");
write_bin(File::Spec->catfile($in, 'gl_uncorroborated_ram.bin'),
   $gl_uncorroborated_ram);

# A noncanonical UA-family alias can make a second physical bank reachable and
# manufacture complete coverage. The losing F8 startup state is deliberately
# dead, but this $02A0 read is neither a canonical $0220/$0240 access nor an
# established legacy byte signature, and it does not provide a switch-save.
my $uasw_uncorroborated_coverage = chr(0xEA) x 8192;
break_sc_layout(\$uasw_uncorroborated_coverage);
substr($uasw_uncorroborated_coverage, 0x0100, 4, "\xAD\xA0\x02\x60");
substr($uasw_uncorroborated_coverage, 0x1000 + 0x0103, 1, "\x60");
for my $v (0, 2, 4) {
   put16(\$uasw_uncorroborated_coverage, 0x0FFA + $v, 0xF100);
   put16(\$uasw_uncorroborated_coverage, 0x1FFA + $v, 0x0000);
}
write_bin(File::Spec->catfile($in, 'uasw_uncorroborated_coverage.bin'),
   $uasw_uncorroborated_coverage);

# 0FA0 is also a broad partial-address decoder, so modeled coverage alone is
# not identity evidence.  But Stella's established direct $0FC0 access
# signature is independent raw-image corroboration and must be carried into
# A7.  F8 deliberately has complete startup-union coverage here without any F8
# hotspot; 0FA0 starts in bank 1, executes the signed $0FC0 access, then uses
# $0FA0 to reach bank 0.  The static prior must therefore break the execution
# tie in favor of 0FA0 rather than generic F8 coverage.
my $zerofa0_detector_prior = chr(0xEA) x 8192;
break_sc_layout(\$zerofa0_detector_prior);
substr($zerofa0_detector_prior, 0x0000 + 0x0100, 1, "\x60");
substr($zerofa0_detector_prior, 0x0000 + 0x0106, 1, "\x60");
substr($zerofa0_detector_prior, 0x1000 + 0x0100, 7,
   "\x8D\xC0\x0F" .       # STA $0FC0: established 0FA0 detector signature
   "\x8D\xA0\x0F" .       # STA $0FA0: select bank 0 under 0FA0
   "\x60");                  # F8 bank-1 continuation
for my $v (0, 2, 4) {
   put16(\$zerofa0_detector_prior, 0x0FFA + $v, 0xF100);
   put16(\$zerofa0_detector_prior, 0x1FFA + $v, 0xF100);
}
write_bin(File::Spec->catfile($in, 'zerofa0_detector_prior.bin'),
   $zerofa0_detector_prior);

# 0840 has the same A7 contract: broad-decoder execution needs independent
# corroboration, and its established repeated direct-selector detector is that
# corroboration.  F8 again has complete startup-union coverage without an F8
# hotspot, while 0840 starts in bank 0 and uses $0840 to reach bank 1.
my $m0840_detector_prior = chr(0xEA) x 8192;
break_sc_layout(\$m0840_detector_prior);
substr($m0840_detector_prior, 0x0000 + 0x0100, 10,
   "\xAD\x00\x08" .       # LDA $0800
   "\xAD\x00\x08" .       # repeated direct selector: established 0840 signature
   "\xAD\x40\x08" .       # LDA $0840: select bank 1 under 0840
   "\x60");                  # F8 bank-0 continuation
substr($m0840_detector_prior, 0x1000 + 0x0100, 1, "\x60");
substr($m0840_detector_prior, 0x1000 + 0x0109, 1, "\x60");
for my $v (0, 2, 4) {
   put16(\$m0840_detector_prior, 0x0FFA + $v, 0xF100);
   put16(\$m0840_detector_prior, 0x1FFA + $v, 0xF100);
}
write_bin(File::Spec->catfile($in, 'm0840_detector_prior.bin'),
   $m0840_detector_prior);

# FE's delayed $01FE latch means an ordinary JSR can be reinterpreted as a bank
# change by the FE model.  A target-high byte by itself is not family-specific
# evidence; absent FE raw metadata/signature the hypothesis must not self-prove.
my $fe_uncorroborated_jsr = chr(0xEA) x 8192;
break_sc_layout(\$fe_uncorroborated_jsr);
substr($fe_uncorroborated_jsr, 0x0100, 4, "\x20\x00\xD2\x60");
substr($fe_uncorroborated_jsr, 0x1000 + 0x0200, 1, "\x60");
for my $v (0, 2, 4) {
   put16(\$fe_uncorroborated_jsr, 0x0FFA + $v, 0xF100);
   put16(\$fe_uncorroborated_jsr, 0x1FFA + $v, 0xF100);
}
write_bin(File::Spec->catfile($in, 'fe_uncorroborated_jsr.bin'),
   $fe_uncorroborated_jsr);

# CDF/CDFJ is not implemented yet.  Stella's established detector uses three
# occurrences of "CDF" for the family; a supported 32K fallback must therefore
# quarantine this image as unknown/raw rather than manufacture F4 code from it.
my $unsupported_cdf = make_rom(32768, 0xF000, 0x0100,
   "\x4C\x00\xF1");
substr($unsupported_cdf, 0x0300, 9, 'CDFCDFCDF');
write_bin(File::Spec->catfile($in, 'unsupported_cdf.bin'), $unsupported_cdf);

# DPC+ is also ARM-assisted and unsupported.  Its established detector uses two
# literal DPC+ markers in a 32K image; this must quarantine rather than fall
# through to the ordinary F4 topology.
my $unsupported_dpcp = make_rom(32768, 0xF000, 0x0100,
   "\x4C\x00\xF1");
substr($unsupported_dpcp, 0x0200, 4, 'DPC+');
substr($unsupported_dpcp, 0x0400, 4, 'DPC+');
write_bin(File::Spec->catfile($in, 'unsupported_dpcp.bin'), $unsupported_dpcp);

# A7 conflict regression.  F4 has one A5-live startup state but no F4 selector,
# signature, or complete bank accounting.  The fixed-final-bank 3E/3F models
# both halt immediately from RESET, while unreachable bytes still carry the
# established 3E detector signature (STA $3E plus two STA $3F).  Hard execution
# contradictions remain hard, but the weak lone F4 survivor must not become a
# confident size fallback in the face of that independent conflicting signal.
my $detector_conflict = chr(0xEA) x 32768;
for my $b (0 .. 7) {
   my $base = $b * 4096;
   for my $j (0 .. 31) {
      substr($detector_conflict, $base + 0x0200 + $j, 1,
         chr(($b * 37 + $j * 11) & 0xff));
   }
   if ($b == 7) {
      substr($detector_conflict, $base + 0x0100, 3, "\x4C\x00\xF1");
      put16(\$detector_conflict, $base + 0x0FFA, 0xF100);
      put16(\$detector_conflict, $base + 0x0FFC, 0xF100);
      put16(\$detector_conflict, $base + 0x0FFE, 0xF100);
   }
   else {
      put16(\$detector_conflict, $base + 0x0FFA, 0x0000);
      put16(\$detector_conflict, $base + 0x0FFC, 0x0000);
      put16(\$detector_conflict, $base + 0x0FFE, 0x0000);
   }
}
substr($detector_conflict, 0x0100, 1, "\x02"); # 3E/3F RESET lower-bank path halts
substr($detector_conflict, 0x1300, 6,
   "\x85\x3E\x85\x3F\x85\x3F");
write_bin(File::Spec->catfile($in, 'detector_conflict_raw.bin'),
   $detector_conflict);

# The same 3E fingerprint is affirmative protocol evidence when 3E itself is
# viable.  Give F4 perfect union coverage through its eight legal startup banks
# while 3E sees only its fixed final 2K; coverage alone must not outvote the
# independent $3E/$3F protocol fingerprint.
my $threee_vs_f4_coverage = chr(0xEA) x 32768;
for my $b (0 .. 7) {
   my $base = $b * 4096;
   substr($threee_vs_f4_coverage, $base + 0x0900, 1, "\x60");
   put16(\$threee_vs_f4_coverage, $base + 0x0FFA, 0xF900);
   put16(\$threee_vs_f4_coverage, $base + 0x0FFC, 0xF900);
   put16(\$threee_vs_f4_coverage, $base + 0x0FFE, 0xF900);
   substr($threee_vs_f4_coverage, $base + 0x80, 1, "\x18");
}
substr($threee_vs_f4_coverage, 0x0200, 6,
   "\x85\x3E\x85\x3F\x85\x3F");
write_bin(File::Spec->catfile($in, 'threee_vs_f4_coverage.bin'),
   $threee_vs_f4_coverage);

# All eight conditional branches, each in both same-page and cross-page cases.
my @branch_ops = (0x10, 0x30, 0x50, 0x70, 0x90, 0xB0, 0xD0, 0xF0);
my $branch = chr(0xEA) x 4096;
my $main = 0x020;
my $cursor = $main;
for my $i (0 .. $#branch_ops) {
   my $same = 0x810 + $i * 0x100;
   my $cross = 0x0FD + $i * 0x100;
   substr($branch, $cursor, 3, pack('C v', 0x20, 0xF000 + $same)); $cursor += 3;
   substr($branch, $cursor, 3, pack('C v', 0x20, 0xF000 + $cross)); $cursor += 3;
   substr($branch, $same, 4, pack('C C C C', $branch_ops[$i], 1, 0xEA, 0x60));
   substr($branch, $cross, 3, pack('C C C', $branch_ops[$i], 1, 0xEA));
   substr($branch, $cross + 3, 1, "\x60");
}
substr($branch, $cursor, 1, "\x60");
put16(\$branch, 0xFFA, 0xF000 + $main);
put16(\$branch, 0xFFC, 0xF000 + $main);
put16(\$branch, 0xFFE, 0xF000 + $main);
write_bin(File::Spec->catfile($in, 'branches.bin'), $branch);

# A relative branch may wrap the 16-bit CPU PC from $FFxx into $00xx.  The
# disassembler should preserve the real short branch and its .cross contract;
# vcsc-as must encode the wrapped displacement rather than relaxing it long.
my $branch_wrap = make_rom(4096, 0xF000, 0x0FF0, "\x10\x20\x60");
write_bin(File::Spec->catfile($in, 'branch_wrap_ffff.bin'), $branch_wrap);

# Reachable overlapping BIT-skip stream.
my $bit = make_rom(4096, 0xF000, 0x0100,
   "\xA5\x80" .       # LDA $80
   "\xD0\x03" .       # BNE F107
   "\xA2\x01" .       # LDX #1
   "\x2C" .           # BIT abs swallows A2 02 on fallthrough
   "\xA2\x02" .       # alternate entry
   "\x86\x81\x60");
write_bin(File::Spec->catfile($in, 'bit_skip.bin'), $bit);

# Generic non-BIT overlap: branch into the operand of LDA absolute, where the
# operand bytes are themselves LDA #$42 on the alternate path.
my $overlap = make_rom(4096, 0xF000, 0x0100,
   "\xD0\x03" .          # BNE F105
   "\xEA\xEA" .          # fallthrough padding
   "\xAD\xA9\x42" .   # LDA $42A9; inner stream begins at A9
   "\x60");
write_bin(File::Spec->catfile($in, 'generic_overlap.bin'), $overlap);

# Operand at F101 is executable metadata and is also deliberately read as data.
my $cad = make_rom(4096, 0xF000, 0x0100,
   "\xA9\x42" .              # F100 LDA #$42
   "\x20\x08\xF1" .        # F102 JSR F108
   "\x60\xEA\xEA" .        # F105
   "\xAD\x01\xF1\x60"); # F108 LDA F101
write_bin(File::Spec->catfile($in, 'code_as_data.bin'), $cad);

# Clean fixture for exhaustive code/data overlap-mask presentation tests.
# Neither instruction is naturally read as data; --data supplies every mask.
my $cad_masks = make_rom(4096, 0xF000, 0x0100,
   "\xA9\x42" .              # F100 LDA #$42 (2 bytes)
   "\x20\x08\xF1" .        # F102 JSR F108 (3 bytes)
   "\x60\xEA\xEA" .        # F105
   "\x60");                    # F108 RTS
write_bin(File::Spec->catfile($in, 'code_data_masks.bin'), $cad_masks);

# Known zero-page pointer state should resolve an indirect ROM read without
# pessimistically marking the entire cartridge possibly referenced.  The rest
# of the padding is therefore provably unreferenced.
my $known_ptr = make_rom(4096, 0xF000, 0x0100,
   "\xA9\x00\x85\x80" .      # low pointer byte := $00
   "\xA9\xF2\x85\x81" .      # high pointer byte := $F2
   "\xA0\x00" .                 # Y := 0
   "\xB1\x80\x60");            # LDA ($80),Y; RTS
substr($known_ptr, 0x0200, 1, "\x5A");
write_bin(File::Spec->catfile($in, 'known_indirect_data.bin'), $known_ptr);

# Countdown-indexed graphics table.  The load feeds GRP0 and the DEY/BPL loop
# proves an eight-byte span, which should be emitted one visual row per line.
my $sprite = make_rom(4096, 0xF000, 0x0100,
   "\xA0\x07" .                 # LDY #7
   "\xB9\x00\xF2" .           # LDA $F200,Y
   "\x85\x1B" .                 # STA GRP0
   "\x88" .                         # DEY
   "\x10\xF8" .                 # BPL F102
   "\x60");                        # RTS
substr($sprite, 0x0200, 8,
   pack('C*', 0x3C, 0x66, 0xC3, 0xDB, 0xDB, 0xC3, 0x66, 0x3C));
write_bin(File::Spec->catfile($in, 'sprite_rows.bin'), $sprite);


# G3: the source-index initializer need not sit immediately before the load.
# This 16-row GRP0 loop has unrelated X setup between LDY and the indexed load;
# consumer-loop analysis must prove exactly 16 rows instead of falling back to
# an arbitrary 32-byte graphics window.
my $sprite16 = make_rom(4096, 0xF000, 0x0100,
   "\xA0\x0F" .                 # LDY #15
   "\xA2\x03" .                 # unrelated LDX setup
   "\xB9\x00\xF2" .           # LDA $F200,Y
   "\x85\x1B" .                 # STA GRP0
   "\x88" .                         # DEY
   "\x10\xF8" .                 # BPL load
   "\x60");                        # RTS
substr($sprite16, 0x0200, 32,
   pack('C*',
      0x00,0x18,0x3C,0x7E,0xDB,0xFF,0xDB,0x7E,
      0x3C,0x18,0x18,0x3C,0x7E,0xFF,0x42,0x00,
      (0xA5) x 16));
write_bin(File::Spec->catfile($in, 'sprite16_rows.bin'), $sprite16);

# G3: increasing index loops can prove a span from an explicit compare limit.
# X consumes rows 0..11 and stops at CPX #12.
my $sprite_limit = make_rom(4096, 0xF000, 0x0100,
   "\xA2\x00" .                 # LDX #0
   "\xBD\x40\xF2" .           # LDA $F240,X
   "\x85\x1C" .                 # STA GRP1
   "\xE8" .                         # INX
   "\xE0\x0C" .                 # CPX #12
   "\xD0\xF6" .                 # BNE load
   "\x60");                        # RTS
substr($sprite_limit, 0x0240, 32,
   pack('C*',
      0x18,0x3C,0x7E,0xFF,0xDB,0x99,0xBD,0xA5,
      0xA5,0xBD,0x99,0x7E,
      (0x5A) x 20));
write_bin(File::Spec->catfile($in, 'sprite_limit_rows.bin'), $sprite_limit);

# G3: a copy loop may be bounded by a different index register from the source
# index.  The upper eight rows are copied from ($80),Y into RIOT RAM with X as
# the loop counter, then consumed by a later GRP1 loop; the lower eight rows are
# consumed directly.  Together the proven paths cover exactly the 16-byte ROM
# sprite rather than a guessed 32-byte range.
my $sprite_buffer_copy = make_rom(4096, 0xF000, 0x0100,
   "\xA9\x80\x85\x80" .       # pointer low := $80
   "\xA9\xF2\x85\x81" .       # pointer high := $F2
   "\xA0\x0F" .                 # Y := 15 (source index)
   "\xA2\x07" .                 # X := 7 (copy count)
   "\xB1\x80" .                 # copy: LDA ($80),Y
   "\x95\xA0" .                 # STA $A0,X
   "\x88\xCA" .                 # DEY / DEX
   "\x10\xF8" .                 # BPL copy
   "\xA0\x07" .                 # Y := 7
   "\xB1\x80" .                 # lower: LDA ($80),Y
   "\x85\x1C" .                 # STA GRP1
   "\x88\x10\xF9" .           # DEY / BPL lower
   "\xA2\x07" .                 # X := 7
   "\xB5\xA0" .                 # upper: LDA $A0,X
   "\x85\x1C" .                 # STA GRP1
   "\xCA\x10\xF9" .           # DEX / BPL upper
   "\x60");                        # RTS
substr($sprite_buffer_copy, 0x0280, 32,
   pack('C*',
      0x00,0x18,0x3C,0x7E,0xDB,0xFF,0xDB,0x7E,
      0x3C,0x18,0x24,0x42,0x81,0xC3,0x66,0x3C,
      (0x96) x 16));
write_bin(File::Spec->catfile($in, 'sprite_buffer_copy.bin'), $sprite_buffer_copy);

# A bitmap-looking table that never reaches a TIA graphics register must stay
# ordinary numeric data; appearance alone is not sprite evidence.
my $not_sprite = make_rom(4096, 0xF000, 0x0100,
   "\xA0\x07" .                 # LDY #7
   "\xB9\x00\xF2" .           # LDA $F200,Y
   "\x85\x80" .                 # STA ordinary RAM
   "\x88\x10\xF8\x60");    # DEY/BPL; RTS
substr($not_sprite, 0x0200, 8,
   pack('C*', 0x3C, 0x66, 0xC3, 0xDB, 0xDB, 0xC3, 0x66, 0x3C));
write_bin(File::Spec->catfile($in, 'not_sprite.bin'), $not_sprite);

# Graphics provenance survives simple ALU transforms and preserves the exact
# TIA sinks.  The masked byte is written to PF0/PF1/PF2 before the loop repeats.
my $graphics_mask = make_rom(4096, 0xF000, 0x0100,
   "\xA0\x07" .                 # LDY #7
   "\xB9\x00\xF2" .           # LDA $F200,Y
   "\x29\xF0" .                 # AND #$F0
   "\x85\x0D" .                 # STA PF0
   "\x85\x0E" .                 # STA PF1
   "\x85\x0F" .                 # STA PF2
   "\x88\x10\xF2\x60");    # DEY/BPL F102; RTS
substr($graphics_mask, 0x0200, 8,
   pack('C*', 0xF0, 0xE0, 0xC0, 0x80, 0x10, 0x30, 0x70, 0xF0));
write_bin(File::Spec->catfile($in, 'graphics_mask.bin'), $graphics_mask);

# A six-pointer GRP renderer may treat adjacent 8xN strips as one wider image.
# The setup loop writes low bytes $50,$60,...,$A0 into an interleaved pointer
# block while fixed high bytes remain $F3; the renderer consumes all six
# pointers side-by-side with a memory-backed Y counter that counts 7 down to 0.
# Composite recovery should mark the full six 16-byte strips, preserve their
# sprite sink provenance, and preview rows in display order rather than storage
# order.
my $composite_sprite = make_rom(4096, 0xF000, 0x0100,
   pack('C*',
      0xA9,0xF3,0x85,0xC1, 0xA9,0xF3,0x85,0xC3,
      0xA9,0xF3,0x85,0xC5, 0xA9,0xF3,0x85,0xC7,
      0xA9,0xF3,0x85,0xC9, 0xA9,0xF3,0x85,0xCB,
      0xA0,0x00,             # LDY #0
      0x98,                  # TYA
      0x18,                  # CLC
      0x69,0xA0,             # ADC #$A0 (last strip low byte)
      0xA2,0x0A,             # LDX #10 -> six even pointer offsets
      0x95,0xC0,             # setup: STA $C0,X
      0x38,                  # SEC
      0xE9,0x10,             # SBC #$10 -> 16-byte strip stride
      0xCA,0xCA,             # DEX / DEX
      0x10,0xF7,             # BPL setup
      0x20,0x2D,0xF1,        # JSR renderer
      0x60,                  # RTS
      0xA9,0x07,0x85,0xF7,  # renderer: row counter := 7
      0xA4,0xF7,             # row: LDY $F7
      0xB1,0xC0,0x85,0x1B,  # strip 0 -> GRP0
      0xB1,0xC2,0x85,0x1C,  # strip 1 -> GRP1
      0xB1,0xC4,0x85,0x1B,  # strip 2 -> GRP0
      0xB1,0xC6,0x85,0x1C,  # strip 3 -> GRP1
      0xB1,0xC8,0x85,0x1B,  # strip 4 -> GRP0
      0xB1,0xCA,0x85,0x1C,  # strip 5 -> GRP1
      0xC6,0xF7,             # DEC $F7
      0x10,0xE2,             # BPL row
      0x60));                # RTS
for my $strip (0 .. 5) {
   my @rows = (0x00) x 16;
   $rows[0] = 0x01 << $strip;
   $rows[15] = 0x80 >> $strip;
   substr($composite_sprite, 0x0350 + 0x10 * $strip, 16, pack('C*', @rows));
}
write_bin(File::Spec->catfile($in, 'composite_sprite.bin'), $composite_sprite);

# X/Y loads and stores are legitimate graphics paths too.  This table is loaded
# through X and written directly to GRP1 through STX.
my $graphics_stx = make_rom(4096, 0xF000, 0x0100,
   "\xA0\x07" .                 # LDY #7
   "\xBE\x20\xF2" .           # LDX $F220,Y
   "\x86\x1C" .                 # STX GRP1
   "\x88\x10\xF8\x60");    # DEY/BPL F102; RTS
substr($graphics_stx, 0x0220, 8,
   pack('C*', 0x18, 0x3C, 0x7E, 0xDB, 0xFF, 0x24, 0x24, 0x24));
write_bin(File::Spec->catfile($in, 'graphics_stx.bin'), $graphics_stx);

# Register transfers retain graphics provenance: A loaded from ROM is copied into
# X before STX publishes it to GRP1.
my $graphics_transfer = make_rom(4096, 0xF000, 0x0100,
   "\xA0\x07" .                 # LDY #7
   "\xB9\x30\xF2" .           # LDA $F230,Y
   "\xAA" .                         # TAX
   "\x86\x1C" .                 # STX GRP1
   "\x88\x10\xF7\x60");    # DEY/BPL F102; RTS
substr($graphics_transfer, 0x0230, 8,
   pack('C*', 0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81));
write_bin(File::Spec->catfile($in, 'graphics_transfer.bin'), $graphics_transfer);

# The symmetric Y-register path is valid too: LDY absolute,X feeding STY GRP0.
my $graphics_sty = make_rom(4096, 0xF000, 0x0100,
   "\xA2\x07" .                 # LDX #7
   "\xBC\x28\xF2" .           # LDY $F228,X
   "\x84\x1B" .                 # STY GRP0
   "\xCA\x10\xF8\x60");    # DEX/BPL F102; RTS
substr($graphics_sty, 0x0228, 8,
   pack('C*', 0x7E, 0x42, 0x5A, 0x5A, 0x42, 0x42, 0x7E, 0x00));
write_bin(File::Spec->catfile($in, 'graphics_sty.bin'), $graphics_sty);

# A runtime-indexed font/table gets a bounded graphics range.  The explicit
# routine at F210 supplies a hard end boundary, so exactly 16 font bytes should
# become visual rows even though X is not statically known.
my $font_rows = make_rom(4096, 0xF000, 0x0100,
   "\xAD\x80\x02" .           # LDA SWCHA
   "\x29\x0F\xAA" .           # AND #$0F / TAX
   "\xBD\x00\xF2" .           # LDA $F200,X
   "\x85\x1B" .                 # STA GRP0
   "\x20\x10\xF2\x60");    # JSR F210; RTS
substr($font_rows, 0x0200, 16,
   pack('C*',
      0x3C,0x66,0x6E,0x76,0x66,0x66,0x3C,0x00,
      0x18,0x38,0x18,0x18,0x18,0x18,0x3C,0x00));
substr($font_rows, 0x0210, 1, "\x60");
write_bin(File::Spec->catfile($in, 'font_rows.bin'), $font_rows);

# Dynamic animation pointers often use a ROM low-byte table plus a constant high
# byte.  X is deliberately unknown here; all three eight-row frames must still
# be recognized because the low-byte table has an exact $08 stride and the
# resulting pointer feeds GRP0 through ($80),Y.
my $pointer_frames = make_rom(4096, 0xF000, 0x0100,
   "\xAD\x80\x02" .           # LDA SWCHA
   "\x29\x03\xAA" .           # AND #3 / TAX (runtime index)
   "\xBD\x40\xF2" .           # LDA $F240,X
   "\x85\x80" .                 # STA pointer low
   "\xA9\xF2\x85\x81" .       # pointer high := $F2
   "\xA0\x07" .                 # LDY #7
   "\xB1\x80" .                 # LDA ($80),Y
   "\x85\x1B" .                 # STA GRP0
   "\x20\x43\xF2\x60");      # make F243 a known boundary
substr($pointer_frames, 0x0240, 3, pack('C*', 0x80, 0x88, 0x90));
substr($pointer_frames, 0x0243, 1, "\x60");
substr($pointer_frames, 0x0280, 24,
   pack('C*',
      0x00,0x18,0x3C,0x7E,0xDB,0x18,0x18,0x00,
      0x00,0x3C,0x66,0xC3,0xC3,0x66,0x3C,0x00,
      0x00,0x7E,0x42,0x5A,0x5A,0x42,0x7E,0x00));
write_bin(File::Spec->catfile($in, 'pointer_frames.bin'), $pointer_frames);


# G4: a runtime selector constrained to four values indexes a ROM offset table.
# Those offsets are added to a fixed pointer low-byte base, and the resulting
# pointers feed a loop-proven 16-row GRP0 consumer.  Only the four selector
# entries established by AND #3 are members of the sprite family; adjacent
# table-looking bytes deliberately point at bitmap-shaped random data and must
# not be promoted.
my $g4_selector_family = make_rom(4096, 0xF000, 0x0100,
   "\xD8" .                         # CLD -- pointer arithmetic is binary
   "\xAD\x80\x02" .           # LDA SWCHA (runtime selector source)
   "\x29\x03\xAA" .           # AND #3 / TAX => exact domain {0,1,2,3}
   "\xBD\x40\xF2" .           # LDA $F240,X (offset table)
   "\x18\x69\x80" .           # CLC / ADC #$80
   "\x85\x80" .                 # STA pointer low
   "\xA9\xF2\x85\x81" .       # pointer high := $F2
   "\xA0\x0F" .                 # LDY #15
   "\xB1\x80" .                 # sprite: LDA ($80),Y
   "\x85\x1B" .                 # STA GRP0
   "\x88\x10\xF9" .           # DEY / BPL sprite
   "\x20\x48\xF2\x60");      # JSR F248 boundary / RTS
substr($g4_selector_family, 0x0240, 8,
   pack('C*', 0x00,0x20,0x40,0x60, 0x10,0x30,0x50,0x70));
substr($g4_selector_family, 0x0248, 1, "\x60");
for my $base (0x0280, 0x02A0, 0x02C0, 0x02E0) {
   substr($g4_selector_family, $base, 16,
      pack('C*', 0x00,0x18,0x3C,0x7E,0xDB,0xFF,0xDB,0x7E,
                 0x3C,0x18,0x24,0x42,0x81,0xC3,0x66,0x3C));
}
# Attractive but unselected neighbors corresponding to the four bytes after
# the proven selector table.  If G4 overreads the table these become false
# sprite families.
for my $base (0x0290, 0x02B0, 0x02D0, 0x02F0) {
   substr($g4_selector_family, $base, 16,
      pack('C*', 0x3C,0x66,0xC3,0xDB,0xDB,0xC3,0x66,0x3C,
                 0x18,0x24,0x42,0x81,0x81,0x42,0x24,0x18));
}
write_bin(File::Spec->catfile($in, 'g4_selector_family.bin'), $g4_selector_family);

# G5 real-corpus closeout: ROM address order is not execution order.  RESET
# first calls a selector initializer located *after* the later pointer-building
# code in the image; the pointer-building code itself lives after the display
# kernel and jumps backward to it.  Several forward branches converge on the
# indexed tables, while a bounded mask stored in zero page contributes a finite
# ADC offset.  The complete finite family must still be recovered without
# reading attractive neighboring patterns outside that family.
my $g5_joined_pointer_family = make_rom(4096, 0xF000, 0x0100,
   pack('C*',
      0x20,0x80,0xF3,       # JSR $F380 selector init (lexically later)
      0x4C,0x00,0xF3));     # JMP $F300 pointer setup
substr($g5_joined_pointer_family, 0x0180, 12,
   pack('C*',
      0xA0,0x07,            # LDY #7
      0xB1,0xB0,            # loop: LDA ($B0),Y
      0x85,0x1B,            # STA GRP0
      0x88,                 # DEY
      0x10,0xF9,            # BPL loop
      0x4C,0x00,0xF3));     # JMP $F300 (kernel is lexically earlier)
substr($g5_joined_pointer_family, 0x0300, 36,
   pack('C*',
      0xA5,0x90,            # X path 0..3 from selector variable
      0xAA,                 # TAX
      0xA5,0x80,            # unknown branch condition
      0xF0,0x06,            # BEQ join, preserving X=0..3
      0xA2,0x04,            # alternate X=4
      0xD0,0x02,            # BNE join (known nonzero)
      0xEA,0xEA,            # fallthrough filler; X still 4
      0xAD,0x80,0x02,       # join: unknown A
      0x3D,0x00,0xF5,       # AND mask_table,X
      0x85,0x92,            # finite masked offset in zero page
      0xBD,0x10,0xF5,       # LDA offset_table,X
      0x18,                 # CLC
      0x65,0x92,            # ADC finite offset (D may be unknown)
      0x85,0xB0,            # pointer low
      0xA9,0xF4,0x85,0xB1, # pointer high
      0x4C,0x80,0xF1));     # JMP display kernel
substr($g5_joined_pointer_family, 0x0380, 8,
   pack('C*',
      0xAD,0x80,0x02,       # runtime selector source
      0x29,0x03,            # exact finite domain 0..3
      0x85,0x90,            # selector variable
      0x60));               # RTS
substr($g5_joined_pointer_family, 0x0500, 5,
   pack('C*', 0x00,0x10,0x00,0x10,0x00));
substr($g5_joined_pointer_family, 0x0510, 5,
   pack('C*', 0x00,0x20,0x40,0x60,0x80));
for my $base (map { 0x0400 + 0x10 * $_ } 0 .. 9) {
   substr($g5_joined_pointer_family, $base, 8,
      pack('C*', 0x00,0x18,0x3C,0x7E,0xDB,0x66,0x24,0x18));
}
# Deliberately attractive but unreachable neighboring patterns.
for my $base (0x04A0, 0x04B0) {
   substr($g5_joined_pointer_family, $base, 8,
      pack('C*', 0x3C,0x66,0xC3,0x81,0x81,0xC3,0x66,0x3C));
}
write_bin(File::Spec->catfile($in, 'g5_joined_pointer_family.bin'),
          $g5_joined_pointer_family);

# A long, coherent fixed-height font is strong structural graphics evidence even
# when pointer arithmetic is too dynamic to prove a short direct TIA data-flow
# path.  A single bitmap-shaped object is still not sufficient (not_sprite.bin).
# Start the table immediately after ordinary raw bytes so the emitter regression
# also proves a raw .byte run cannot swallow the first glyph.
my $structural_font = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($structural_font, 0x02F8, 8, pack('C*', 1,2,4,8,16,32,64,128));
substr($structural_font, 0x0300, 64,
   pack('C*',
      0x3C,0x66,0x66,0x66,0x66,0x66,0x66,0x3C,
      0x3C,0x18,0x18,0x18,0x18,0x18,0x38,0x18,
      0x7E,0x60,0x60,0x3C,0x06,0x06,0x46,0x3C,
      0x3C,0x46,0x06,0x0C,0x0C,0x06,0x46,0x3C,
      0x0C,0x0C,0x0C,0x7E,0x4C,0x2C,0x1C,0x0C,
      0x7C,0x46,0x06,0x06,0x7C,0x60,0x60,0x7E,
      0x3C,0x66,0x66,0x66,0x7C,0x60,0x62,0x3C,
      0x18,0x18,0x18,0x18,0x0C,0x06,0x42,0x7E));
write_bin(File::Spec->catfile($in, 'structural_font.bin'), $structural_font);

# Strong graphics provenance may cover only the first part of a larger aligned
# font.  Structural recognition must extend through the whole coherent table
# rather than refusing to start merely because the first glyphs were already
# classified as graphics.  Unknown X makes the absolute-indexed load conservatively
# mark the first 32 bytes; the table itself contains ten 8-byte decimal glyphs.
my $structural_font_overlap = make_rom(4096, 0xF000, 0x0100,
   "\xBD\x00\xF3" .           # LDA $F300,X (X unknown)
   "\x85\x1B" .                 # STA GRP0
   "\x60");                      # RTS
substr($structural_font_overlap, 0x0300, 80,
   pack('C*',
      0x3C,0x66,0x66,0x66,0x66,0x66,0x66,0x3C,
      0x3C,0x18,0x18,0x18,0x18,0x18,0x38,0x18,
      0x7E,0x60,0x60,0x3C,0x06,0x06,0x46,0x3C,
      0x3C,0x46,0x06,0x0C,0x0C,0x06,0x46,0x3C,
      0x0C,0x0C,0x0C,0x7E,0x4C,0x2C,0x1C,0x0C,
      0x7C,0x46,0x06,0x06,0x7C,0x60,0x60,0x7E,
      0x3C,0x66,0x66,0x66,0x7C,0x60,0x62,0x3C,
      0x18,0x18,0x18,0x18,0x0C,0x06,0x42,0x7E,
      0x3C,0x66,0x66,0x3C,0x3C,0x66,0x66,0x3C,
      0x3C,0x46,0x06,0x3E,0x66,0x66,0x66,0x3C));
write_bin(File::Spec->catfile($in, 'structural_font_overlap.bin'),
          $structural_font_overlap);

# Random-looking data with no TIA graphics provenance stays numeric even when
# indexed like a table.
my $random_table = make_rom(4096, 0xF000, 0x0100,
   "\xA0\x0F" .                 # LDY #15
   "\xB9\x40\xF2" .           # LDA $F240,Y
   "\x85\x80" .                 # STA ordinary RAM
   "\x88\x10\xF8\x60");    # DEY/BPL; RTS
substr($random_table, 0x0240, 16,
   pack('C*', 0x93,0x07,0xE1,0x4C,0xB6,0x2A,0xD8,0x55,
              0x01,0xFE,0x73,0x8D,0xC2,0x39,0xA4,0x60));
write_bin(File::Spec->catfile($in, 'random_table.bin'), $random_table);

# Compressed/transformed-looking bytes whose route to GRP0 crosses a subroutine
# remain numeric.  The conservative detector must not invent direct graphics
# provenance across a call whose effects are not proven.
my $compressed = make_rom(4096, 0xF000, 0x0100,
   "\xA0\x07" .                 # LDY #7
   "\xB9\x60\xF2" .           # LDA $F260,Y
   "\x20\x80\xF1" .           # JSR transform
   "\x85\x1B" .                 # STA GRP0
   "\x88\x10\xF5\x60");    # DEY/BPL F102; RTS
substr($compressed, 0x0180, 4, "\x49\x5A\x2A\x60"); # EOR/ROL/RTS
substr($compressed, 0x0260, 8,
   pack('C*', 0xD3,0x11,0x8E,0x70,0x2C,0xF5,0x49,0xA6));
write_bin(File::Spec->catfile($in, 'compressed_table.bin'), $compressed);

# Static tracing must stop cleanly when execution leaves cartridge ROM.
my $dynamic_exit = make_rom(4096, 0xF000, 0x0100,
   "\x4C\x80\x00");            # JMP $0080 (RIOT RAM)
write_bin(File::Spec->catfile($in, 'dynamic_exit.bin'), $dynamic_exit);

# Canonical and mirrored hardware accesses, including the conventional
# $40-$6C TIA write mirror and RIOT.
my $hw = make_rom(4096, 0xF000, 0x0100,
   "\x85\x09" .             # STA COLUBK
   "\x85\x49" .             # STA COLUBK + $40
   "\x95\x44" .             # STA NUSIZ0 + $40,X
   "\x9D\x44\x00" .       # STA.ax NUSIZ0 + $40,X
   "\x8D\x09\x01" .       # STA.a COLUBK mirror
   "\xAD\x3C\x03" .       # LDA.a INPT4 mirror
   "\xAD\x80\x03" .       # LDA.a SWCHA mirror
   "\x8D\x96\x03" .       # STA.a TIM64T mirror
   "\x0E\x30\x01" .       # ASL.a TIA read/write mirror
   "\xEE\x80\x03" .       # INC.a RIOT read/write mirror
   "\x60");
write_bin(File::Spec->catfile($in, 'hardware.bin'), $hw);

# Ordinary zero-page suffixes are redundant, but an explicitly wide opcode with
# a low operand must retain its absolute-mode suffix so relaxation cannot change
# the original bytes.
my $mode_relax = make_rom(4096, 0xF000, 0x0100,
   "\x95\x80" .             # STA $80,X (zero page,X)
   "\x9D\x80\x00" .       # STA.ax $0080,X (absolute,X)
   "\xA5\x80" .             # LDA $80 (zero page)
   "\xAD\x80\x00" .       # LDA.a $0080 (absolute)
   "\x60");
write_bin(File::Spec->catfile($in, 'mode_relaxation.bin'), $mode_relax);

# Speculative island discovery: three consecutive candidate starts that decode
# directly as CPU-locking opcodes form a sequential-flow barrier.  The first
# nontrivial safe routine immediately after that barrier should be promoted as
# lower-confidence unreachable code even though normal vectors never reference it.
my $island = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island, 0x0200, 12,
   "\x02\x12\x22" .
   "\xA9\x42\xAA\xA8\xE8\xCA\xC8\x88\x60");
write_bin(File::Spec->catfile($in, 'speculative_island.bin'), $island);


# The same bank-transition semantics apply while rendering speculative islands.
# A candidate in bank 0 reads the F8 selector and execution continues at the same
# logical PC in bank 1.  The byte at that PC in the old bank is JAM and must not
# poison island validation.  The detached selector itself must not vote on mapper
# inference; F8 comes from the independently established size/topology decision.
my $banked_island = make_rom(8192, 0xF000, 0x0100, "\x60");
substr($banked_island, 0x1000 + 0x0100, 1, "\x60");
substr($banked_island, 0x0200, 7,
   "\x02\x12\x22" .             # barrier
   "\xAD\xF9\x1F" .             # F8 -> bank 1
   "\x02");                      # old-bank JAM, never fetched after switch
substr($banked_island, 0x1000 + 0x0206, 9,
   "\xA9\x42\xAA\xA8\xE8\xCA\xC8\x88\x60");
write_bin(File::Spec->catfile($in, 'speculative_banked_island.bin'), $banked_island);

# A same-sized foreign 6502 blob can contain perfectly valid detached routines,
# but if its RESET vector does not establish cartridge code those routines must
# not resurrect mapper viability or make the disassembly successful.
my $no_reset_island = chr(0xEA) x 16384;
break_sc_layout(\$no_reset_island);
substr($no_reset_island, 0x0200, 12,
   "\x02\x12\x22" .
   "\xA9\x42\xAA\xA8\xE8\xCA\xC8\x88\x60");
for my $b (0 .. 3) {
   for my $v (0, 2, 4) {
      put16(\$no_reset_island, $b * 4096 + 0x0FFA + $v, 0x0400);
   }
}
my $no_reset_path = File::Spec->catfile($tmp, 'speculative_without_reset.bin');
write_bin($no_reset_path, $no_reset_island);

# A promoted island may contain perfectly convincing hardware-access idioms,
# but those bytes are still only a presentation hypothesis.  Keep a trivial
# established RESET path and put NTSC-timer + keypad-looking traffic exclusively
# in the detached island.  Neither video nor controller inference may consume it.
my $spec_inference = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($spec_inference, 0x0200, 23,
   "\x02\x12\x22" .             # rejected-start barrier
   "\xA9\x2A\x8D\x96\x02" . # TIM64T := 42
   "\xA9\x22\x8D\x96\x02" . # TIM64T := 34
   "\x8D\x80\x02" .           # STA SWCHA
   "\x24\x38\x24\x39\x24\x3C" . # keypad-looking INPT reads
   "\x60");
write_bin(File::Spec->catfile($in, 'speculative_inference_quarantine.bin'),
   $spec_inference);

# Speculative SC-looking traffic must not change the hardware model even inside
# the speculative phase.  On a cartridge still established as plain F8, a store
# to the would-be SC write alias has no write sink and therefore kills the
# detached candidate instead of manufacturing Superchip semantics from itself.
my $spec_sc_freeze = make_rom(8192, 0xF000, 0x0100, "\x60");
substr($spec_sc_freeze, 0x1000 + 0x0100, 1, "\x60");
substr($spec_sc_freeze, 0x0080, 3, "\xA9\x11\x60");
substr($spec_sc_freeze, 0x0200, 15,
   "\x02\x12\x22" .             # rejected-start barrier
   "\xA9\x42" .                 # known write value
   "\x8D\x00\x10" .           # STA $1000: SC write alias
   "\xAD\x80\x10" .           # LDA $1080: SC read alias
   "\x20\x80\xF0" .           # JSR $F080: must remain ROM
   "\x60");
write_bin(File::Spec->catfile($in, 'speculative_sc_hardware_freeze.bin'),
   $spec_sc_freeze);

# Plain cartridge ROM is not a meaningful destination for a detached pure
# store, but an RMW still performs a real ROM read before its ignored write.
# The pure store remains weak; the RMW must not be rejected solely for lacking
# a state-changing write sink.
my $island_plain_rom_write = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_plain_rom_write, 0x0200, 14,
   "\x02\x12\x22" .
   "\xA9\x42\x8D\x34\xF2\xAA\xE8\xCA\xA8\xC8\x60");
write_bin(File::Spec->catfile($in, 'speculative_plain_rom_write.bin'),
   $island_plain_rom_write);

# The same store pattern is valid when it really targets writable memory.
my $island_riot_ram_write = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_riot_ram_write, 0x0200, 13,
   "\x02\x12\x22" .
   "\xA9\x42\x85\x80\xAA\xE8\xCA\xA8\xC8\x60");
write_bin(File::Spec->catfile($in, 'speculative_riot_ram_write.bin'),
   $island_riot_ram_write);

# Keep a separate image for an explicit F8SC hardware-model check.  Automatic
# analysis should not infer SC from this detached store, but --mapper f8sc makes
# $1000-$107F an established RAM write port and the island becomes viable.
my $island_sc_write = make_rom(8192, 0xF000, 0x0100, "\x60");
substr($island_sc_write, 0x1000 + 0x0100, 1, "\x60");
substr($island_sc_write, 0x0200, 14,
   "\x02\x12\x22" .
   "\xA9\x42\x8D\x00\x10\xAA\xE8\xCA\xA8\xC8\x60");
write_bin(File::Spec->catfile($in, 'speculative_sc_write.bin'),
   $island_sc_write);

# A speculative candidate must be rejected when a statically possible path
# reaches JAM/KIL.  CLC makes the BCC-to-KIL path definitely taken.
my $island_jam = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_jam, 0x0200, 16,
   "\x02\x12\x22" .             # barrier
   "\x18\x90\x03\xA9\x01\x60\x02" . # CLC/BCC -> KIL
   ("\x02" x 6));
write_bin(File::Spec->catfile($in, 'speculative_jam_reject.bin'), $island_jam);

# A detached candidate may survive one impossible branch edge when the other
# branch remains viable.  This candidate first JSRs through a cartridge mirror
# to a long routine, then has an unknown BMI whose taken edge wraps into TIA
# space while fallthrough reaches RTS.  The dead TIA edge must not poison the
# viable fallthrough.
my $island_tia_branch = make_rom(4096, 0xF000, 0x0800, "\x60");
substr($island_tia_branch, 0x0020, 511, ("\xEA" x 510) . "\x60");
substr($island_tia_branch, 0x0FD0, 12,
   "\x02\x12\x22" .             # barrier; candidate starts at $FFD3
   "\x20\x20\x30" .             # JSR $3020 -> cart mirror of $F020
   "\x30\x40" .                   # BMI $0018 if N is set
   "\xEA\xEA\x60\xEA");
write_bin(File::Spec->catfile($in, 'speculative_tia_branch_reject.bin'),
   $island_tia_branch);

# State-keyed fixed-point validation must converge through shared suffixes rather
# than recursively revisiting them until a byte-count budget expires.  Thirteen
# unknown BNE diamonds have 8192 concrete path combinations, but only a small
# finite set of physical/context states.  Each join widens Z and requeues that
# context; the final RTS must remain reachable and the island promotable.
my $island_fixed_point = make_rom(4096, 0xF000, 0x0100, "\x60");
my $fixed_point_body = ("\xA5\x80\xD0\x01\xEA" x 13) . "\x60";
substr($island_fixed_point, 0x0200, 3 + length($fixed_point_body),
   "\x02\x12\x22" . $fixed_point_body);
write_bin(File::Spec->catfile($in, 'speculative_fixed_point.bin'),
   $island_fixed_point);

# Conversely, abstract flag state may prove the JAM arm impossible.  SEC makes
# BCC not taken, so this otherwise identical candidate is a valid island.
my $island_dead_jam = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_dead_jam, 0x0200, 10,
   "\x02\x12\x22" .             # barrier
   "\x38\x90\x03\xA9\x01\x60\x02"); # SEC/BCC(dead KIL)
write_bin(File::Spec->catfile($in, 'speculative_dead_jam.bin'), $island_dead_jam);

# N/Z abstract state also prunes impossible halt arms.  LDA #0 makes BNE false.
my $island_dead_zero_jam = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_dead_zero_jam, 0x0200, 11,
   "\x02\x12\x22" .
   "\xA9\x00\xD0\x03\xA2\x07\x60\x02");
write_bin(File::Spec->catfile($in, 'speculative_dead_zero_jam.bin'), $island_dead_zero_jam);

# Unknown branch state is disjunctive: one JAM arm and one viable arm is still
# plausible code.  LDA from unknown RIOT RAM leaves Z unknown; BNE may select the
# good LDX/RTS arm or fall through to JAM.
my $island_one_jam_arm = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_one_jam_arm, 0x0200, 11,
   "\x02\x12\x22" .
   "\xA5\x80\xD0\x01\x02\xA2\x07\x60");
write_bin(File::Spec->catfile($in, 'speculative_one_jam_arm.bin'),
   $island_one_jam_arm);

# The converse must die: both feasible BNE successors are JAM.
my $island_all_jam_arms = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_all_jam_arms, 0x0200, 9,
   "\x02\x12\x22" .
   "\xA5\x80\xD0\x01\x02\x02");
write_bin(File::Spec->catfile($in, 'speculative_all_jam_arms.bin'),
   $island_all_jam_arms);

# A direct jump into non-executable TIA space is a dead continuation, while
# executable RIOT RAM remains possible (the image may have copied code there).
my $island_bad_jmp = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_bad_jmp, 0x0200, 14,
   "\x02\x12\x22" .
   "\xA9\x01\xAA\xE8\xCA\xA8\xC8\x88\x4C\x00\x20");
write_bin(File::Spec->catfile($in, 'speculative_bad_jmp.bin'), $island_bad_jmp);

# Negative-evidence discovery is not JAM-specific.  These overlapping starts
# are all absolute JMPs whose 13-bit bus targets are hardware space, so they
# must create rejected starts/a barrier even though there is no JAM byte.
my $dead_transfer_barrier = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($dead_transfer_barrier, 0x0200, 5, "\x4C\x4C\x4C\x20\x20");
write_bin(File::Spec->catfile($in, 'speculative_dead_transfer_barrier.bin'),
   $dead_transfer_barrier);

# A no-write-sink store is also structural negative evidence, not merely a
# reason to reject a candidate after some other JAM-created barrier found it.
# All three overlapping starts here are STA absolute and none has a hardware,
# RAM, peripheral, or mapper destination.
my $dead_write_barrier = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($dead_write_barrier, 0x0200, 5, "\x8D\x8D\x8D\xF2\xF2");
write_bin(File::Spec->catfile($in, 'speculative_dead_write_barrier.bin'),
   $dead_write_barrier);

# Invalid TIA bus direction/decode is hard negative evidence for detached code.
# $3E is not a readable TIA register under the read decoder.
my $island_bad_tia_read = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_bad_tia_read, 0x0200, 13,
   "\x02\x12\x22" .
   "\xA9\x01\xAA\xE8\xCA\xA5\x3E\xA8\xC8\x60");
write_bin(File::Spec->catfile($in, 'speculative_bad_tia_read.bin'),
   $island_bad_tia_read);

# RIOT read/write decoding is direction-dependent.  Reading the canonical
# TIM64T write address is legal and aliases INTIM; do not reject it as a
# write-only-register access.
my $island_riot_timer_read = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_riot_timer_read, 0x0200, 13,
   "\x02\x12\x22" . "\xAD\x96\x02\xAA\xE8\xCA\xA8\xC8\x88\x60");
write_bin(File::Spec->catfile($in, 'speculative_riot_timer_read.bin'),
   $island_riot_timer_read);

# Canonical TIA register spelling is stronger code evidence than an equivalent
# legal mirror.  This deliberately borderline pair differs only in $30 vs $40:
# six stable unofficial NOPs keep the score at the promotion boundary.
my $island_tia_canonical = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_tia_canonical, 0x0200, 14,
   "\x02\x12\x22" . ("\x1A" x 6) . "\xA5\x30\xD0\x00\x60");
write_bin(File::Spec->catfile($in, 'speculative_tia_canonical.bin'),
   $island_tia_canonical);
my $island_tia_mirror = $island_tia_canonical;
substr($island_tia_mirror, 0x0200 + 3 + 6 + 1, 1, "\x40");
write_bin(File::Spec->catfile($in, 'speculative_tia_mirror.bin'),
   $island_tia_mirror);

# Stable unofficial NMOS opcodes are possible code, not a rejection by
# themselves.  One stable unofficial NOP among otherwise coherent official code
# should still allow promotion.
my $island_stable_illegal = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_stable_illegal, 0x0200, 12,
   "\x02\x12\x22" . "\x1A\xA9\x01\xAA\xE8\xCA\xA8\xC8\x60");
write_bin(File::Spec->catfile($in, 'speculative_stable_illegal.bin'),
   $island_stable_illegal);

# Silicon/bus-sensitive unofficials are much weaker evidence.  A candidate
# dominated by unstable XAA/LXA/high-byte-mask forms must not be promoted merely
# because every byte has a syntactically decodable length.
my $island_unstable_illegal = make_rom(4096, 0xF000, 0x0100, "\x60");
substr($island_unstable_illegal, 0x0200, 16,
   "\x02\x12\x22" .
   "\x8B\x11\xAB\x22\x8B\x33\xAB\x44\xA9\x01\xAA\xE8\x60");
write_bin(File::Spec->catfile($in, 'speculative_unstable_illegal.bin'),
   $island_unstable_illegal);

# A real control-flow target on the far side of a rejected-start barrier remains
# authoritative; the barrier only blocks ordinary speculative fallthrough.
my $barrier_jump = make_rom(4096, 0xF000, 0x0100,
   "\x20\x05\xF2\x60");
substr($barrier_jump, 0x0200, 8, "\x02\x12\x22\x02\x02\xA9\x33\x60");
write_bin(File::Spec->catfile($in, 'barrier_explicit_entry.bin'), $barrier_jump);

# An established entry may begin inside a speculative interpretation that is
# rejected.  At F203 the bytes decode as LDA #$4C / KIL; a real JSR enters F204
# instead, where the same bytes decode as JMP $F002.  Negative evidence for the
# outer start must never erase the independently established overlapping entry.
my $barrier_overlap = make_rom(4096, 0xF000, 0x0100,
   "\x20\x04\xF2\x60");
substr($barrier_overlap, 0x0002, 1, "\x60");
substr($barrier_overlap, 0x0200, 7, "\x02\x12\x22\xA9\x4C\x02\xF0");
write_bin(File::Spec->catfile($in, 'barrier_overlap_entry.bin'), $barrier_overlap);

# A JAM/KIL reached through established vector/control flow is intentional code,
# not speculative negative evidence, and must remain decoded as an instruction.
my $reachable_jam = make_rom(4096, 0xF000, 0x0100, "\x02");
write_bin(File::Spec->catfile($in, 'reachable_jam.bin'), $reachable_jam);

# F8SC evidence: F8 selector plus SC write/read windows.
my $sc = make_rom(8192, 0xF000, 0x0100,
   "\x8D\x00\xF0" .       # write SC RAM
   "\xAD\x80\xF0" .       # read SC RAM
   "\xAD\xF8\x1F" .       # F8 hotspot
   "\x60");
write_bin(File::Spec->catfile($in, 'f8sc.bin'), $sc);
my $f6sc = make_rom(16384, 0xF000, 0x0100,
   "\x8D\x00\xF0\xAD\x80\xF0\xAD\xF6\x1F\x60");
write_bin(File::Spec->catfile($in, 'f6sc.bin'), $f6sc);
# Commercial SC dumps can provide decisive structural evidence even when the
# reachable CFG does not expose a direct SC store: each 4K bank duplicates the
# 128 physical bytes hidden behind the write/read aliases.
my $f6sc_layout = make_rom(16384, 0xF000, 0x0100,
   "\xA2\xFF" .             # X=$FF
   "\xA9\x00" .             # harmless value
   "\x9D\x00\xF0" .       # STA $F000,X -> $F0FF SC read alias; ignored write
   "\xAD\xF6\x1F\x60"); # ordinary F6 selector
for my $b (0 .. 3) {
   my $base = $b * 4096;
   substr($f6sc_layout, $base + 0x80, 0x80,
          substr($f6sc_layout, $base, 0x80));
}
write_bin(File::Spec->catfile($in, 'f6sc_layout.bin'), $f6sc_layout);
# VCSC-generated images carry an explicit four-byte mapper declaration at
# $xFF8-$xFFB in the final file bank.  It must remain authoritative even when
# the image has neither the legacy duplicate-prefix shape nor decoded SC RAM use.
my $f8sc_signature = make_rom(8192, 0xF000, 0x0100, "\xAD\xF8\x1F\x60");
substr($f8sc_signature, length($f8sc_signature) - 8, 4, "F8SC");
write_bin(File::Spec->catfile($in, 'f8sc_signature.bin'), $f8sc_signature);
my $f4sc = make_rom(32768, 0xF000, 0x0100,
   "\x8D\x00\xF0\xAD\x80\xF0\xAD\xF4\x1F\x60");
write_bin(File::Spec->catfile($in, 'f4sc.bin'), $f4sc);

# Maintained frame scheduler signatures used as static video evidence.
my $ntsc = make_rom(4096, 0xF000, 0x0100,
   "\xA9\x2A\x8D\x96\x02" .  # TIM64T := 42
   "\xA9\x22\x8D\x96\x02\x60"); # TIM64T := 34
write_bin(File::Spec->catfile($in, 'video_ntsc.bin'), $ntsc);
my $pal = make_rom(4096, 0xF000, 0x0100,
   "\xA9\x34\x8D\x96\x02" .  # TIM64T := 52
   "\xA9\x29\x8D\x96\x02\x60"); # TIM64T := 41
write_bin(File::Spec->catfile($in, 'video_pal_family.bin'), $pal);

# Conventional counted-WSYNC frames should identify the standard even without
# RIOT timer constants.  Each loop is LDX #count / STA WSYNC / DEX / BNE loop.
sub counted_wsync_phase {
   my ($count) = @_;
   return pack('C*', 0xA2, $count, 0x85, 0x02, 0xCA, 0xD0, 0xFB);
}
my $scan_ntsc = make_rom(4096, 0xF000, 0x0100,
   counted_wsync_phase(3) . counted_wsync_phase(37) .
   counted_wsync_phase(192) . counted_wsync_phase(30) . "\x60");
write_bin(File::Spec->catfile($in, 'video_scanline_ntsc.bin'), $scan_ntsc);
my $scan_pal = make_rom(4096, 0xF000, 0x0100,
   counted_wsync_phase(3) . counted_wsync_phase(45) .
   counted_wsync_phase(228) . counted_wsync_phase(36) . "\x60");
write_bin(File::Spec->catfile($in, 'video_scanline_pal.bin'), $scan_pal);

# Broader commercial-style timing evidence.  Bridge-like code uses timer values
# close to, but not identical to, VCSC's maintained 42/34 pair.
my $ntsc_general = make_rom(4096, 0xF000, 0x0100,
   "\xA9\x2A\x8D\x96\x02" .  # TIM64T := 42
   "\xA9\x23\x8D\x96\x02\x60"); # TIM64T := 35
write_bin(File::Spec->catfile($in, 'video_ntsc_general.bin'), $ntsc_general);

# Stellar-Track-style helper: callers pass distinct timer values in Y.  The
# helper entry itself has a joined/unknown Y state, so inference must retain
# call-site alternatives rather than requiring a single value at the store.
my $param_timer = make_rom(4096, 0xF000, 0x0100,
   "\xA0\xE4\x20\x00\xF2" .  # 228 TIM64T ticks == 192 scanlines
   "\xA0\x23\x20\x00\xF2" .  # 35
   "\xA0\x30\x20\x00\xF2\x60"); # 48
substr($param_timer, 0x0200, 11,
   "\xAD\x84\x02\xD0\xFB\x84\x02\x8C\x96\x02\x60");
write_bin(File::Spec->catfile($in, 'video_param_timer_ntsc.bin'), $param_timer);

# Counted kernels need not use exactly 192/228 lines.  Broad visible-plus-blank
# evidence should still distinguish conventional 60 Hz and 50 Hz layouts.
my $scan_ntsc_general = make_rom(4096, 0xF000, 0x0100,
   counted_wsync_phase(190) . counted_wsync_phase(35) . "\x60");
write_bin(File::Spec->catfile($in, 'video_scanline_ntsc_general.bin'),
   $scan_ntsc_general);
my $scan_pal_general = make_rom(4096, 0xF000, 0x0100,
   counted_wsync_phase(230) . counted_wsync_phase(48) . "\x60");
write_bin(File::Spec->catfile($in, 'video_scanline_pal_general.bin'),
   $scan_pal_general);

# Dynamic frame probe regressions.  These deliberately use a 2-WSYNC loop whose
# total (258 or 308 lines) is outside the static visible/blanking signatures.
# The only reliable classification comes from actually executing the frame and
# measuring consecutive VSYNC rises.
sub dynamic_frame_rom {
   my ($count) = @_;
   return make_rom(4096, 0xF000, 0x0100, pack('C*',
      0xA9,0x02,             # LDA #2
      0x85,0x00,             # STA VSYNC
      0x85,0x02,0x85,0x02,0x85,0x02, # 3 VSYNC scanlines
      0xA9,0x00,0x85,0x00,  # VSYNC := 0
      0xA2,$count,           # X := 129 (NTSC) or 154 (PAL)
      0x85,0x02,0x85,0x02,  # two WSYNCs per loop
      0xCA,0xD0,0xF9,       # DEX / BNE loop
      0x85,0x02,             # one final line
      0x4C,0x00,0xF1));     # JMP frame
}
write_bin(File::Spec->catfile($in, 'video_dynamic_60hz.bin'),
   dynamic_frame_rom(129));  # 3 + 129*2 + 1 = 262
write_bin(File::Spec->catfile($in, 'video_dynamic_50hz.bin'),
   dynamic_frame_rom(154));  # 3 + 154*2 + 1 = 312
write_bin(File::Spec->catfile($in, 'video_dynamic (SECAM).bin'),
   dynamic_frame_rom(154));

# Filename region tags are useful secondary evidence when timing analysis is
# inconclusive.  Token boundaries prevent titles containing "pal" from matching.
write_bin(File::Spec->catfile($in, 'mystery (PAL).bin'),
   make_rom(4096, 0xF000, 0x0100, "\x60"));

# Controller-pattern fixtures use the same hardware idioms as the VCSC
# libraries, but do not depend on high-level compiler output.
my $keypad = make_rom(4096, 0xF000, 0x0100,
   "\x8D\x80\x02" .   # STA SWCHA (drive rows)
   "\x24\x38" .         # BIT INPT0
   "\x24\x39" .         # BIT INPT1
   "\x24\x3C\x60");  # BIT INPT4
write_bin(File::Spec->catfile($in, 'controller_keypad_left.bin'), $keypad);

my $paddles = make_rom(4096, 0xF000, 0x0100,
   "\x85\x01" .         # STA VBLANK
   "\x24\x38" .         # BIT INPT0
   "\x24\x39\x60");  # BIT INPT1
write_bin(File::Spec->catfile($in, 'controller_paddles_left.bin'), $paddles);

my $driving = make_rom(4096, 0xF000, 0x0100,
   "\xAD\x80\x02" .                       # LDA SWCHA
   "\x4A\x4A\x4A\x4A\x29\x03" .     # left phase
   "\xA5\x3C\x60");                      # LDA INPT4
write_bin(File::Spec->catfile($in, 'controller_driving_left.bin'), $driving);

my $joystick = make_rom(4096, 0xF000, 0x0100,
   "\xAD\x80\x02\x29\xF0" .             # LDA SWCHA / AND left nibble
   "\xA5\x3C\x60");                      # fire via INPT4
write_bin(File::Spec->catfile($in, 'controller_joystick_left.bin'), $joystick);
my $joystick_dir_only = make_rom(4096, 0xF000, 0x0100,
   "\xAD\x80\x02\x29\x40\x60"); # SWCHA / AND left-direction bit
write_bin(File::Spec->catfile($in, 'controller_joystick_direction_only.bin'),
   $joystick_dir_only);

my $keypad_right = make_rom(4096, 0xF000, 0x0100,
   "\x8D\x80\x02" .   # STA SWCHA (drive rows)
   "\x24\x3A" .         # BIT INPT2
   "\x24\x3B" .         # BIT INPT3
   "\x24\x3D\x60");  # BIT INPT5
write_bin(File::Spec->catfile($in, 'controller_keypad_right.bin'), $keypad_right);

my $paddles_right = make_rom(4096, 0xF000, 0x0100,
   "\x85\x01" .         # STA VBLANK
   "\x24\x3A" .         # BIT INPT2
   "\x24\x3B\x60");  # BIT INPT3
write_bin(File::Spec->catfile($in, 'controller_paddles_right.bin'), $paddles_right);

my $driving_right = make_rom(4096, 0xF000, 0x0100,
   "\xAD\x80\x02" .       # LDA SWCHA
   "\x29\x03" .             # right phase
   "\xA5\x3D\x60");      # LDA INPT5
write_bin(File::Spec->catfile($in, 'controller_driving_right.bin'), $driving_right);

my $joystick_right = make_rom(4096, 0xF000, 0x0100,
   "\xAD\x80\x02\x29\x0F" . # LDA SWCHA / AND right nibble
   "\xA5\x3D\x60");          # fire via INPT5
write_bin(File::Spec->catfile($in, 'controller_joystick_right.bin'), $joystick_right);

my $mixed = make_rom(4096, 0xF000, 0x0100,
   "\x85\x01" .                         # STA VBLANK for paddles
   "\x24\x38\x24\x39" .             # left INPT0/1
   "\xAD\x80\x02\x29\x0F" .       # right joystick nibble
   "\xA5\x3D\x60");                    # right fire
write_bin(File::Spec->catfile($in, 'controller_mixed.bin'), $mixed);


# Item 12 analysis-presentation fixtures.  A referenced run of three exact
# little-endian cartridge addresses should be rendered as a pointer table, not
# an anonymous byte blob.
my $pointer_table = make_rom(4096, 0xF000, 0x0100,
   "\x20\x40\xF3" .           # establish F340 as code
   "\x20\x50\xF3" .           # establish F350 as code
   "\x20\x60\xF3" .           # establish F360 as code
   "\xA6\x80" .                 # LDX $80 (runtime word index)
   "\xBD\x00\xF3" .           # LDA F300,X (pointer low)
   "\x85\x80" .                 # STA $80
   "\xE8" .                         # INX to high byte
   "\xBD\x00\xF3" .           # LDA F300,X (pointer high)
   "\x85\x81" .                 # STA $81
   "\xA0\x00" .                 # LDY #0
   "\xB1\x80" .                 # LDA ($80),Y
   "\x60");
substr($pointer_table, 0x0300, 6, pack('v*', 0xF340, 0xF350, 0xF360));
substr($pointer_table, 0x0340, 1, "\x60");
substr($pointer_table, 0x0350, 1, "\x60");
substr($pointer_table, 0x0360, 1, "\x60");
write_bin(File::Spec->catfile($in, 'pointer_table.bin'), $pointer_table);

# A shifted pointer-table interpretation must never swallow a real label.
# The first indexed load makes F2F0..F3EF merely possible data, while the
# second establishes F300 as the real table boundary.  Bytes starting at F2FF
# happen to decode as three valid pointers to established code; Item 12 must not
# turn them into .word containers because that would consume L_F300.
my $shifted_pointer = make_rom(4096, 0xF000, 0x0100,
   "\x20\x00\xF4" .           # establish F400 as code
   "\x20\x10\xF4" .           # establish F410 as code
   "\x20\x20\xF4" .           # establish F420 as code
   "\xA4\x80" .                   # LDY $80 (unknown)
   "\xB9\xF0\xF2" .           # broad possible range from F2F0
   "\xB9\x00\xF3" .           # real indexed-table boundary F300
   "\x60");
substr($shifted_pointer, 0x02FF, 6, pack('v*', 0xF400, 0xF410, 0xF420));
substr($shifted_pointer, 0x0400, 1, "\x60");
substr($shifted_pointer, 0x0410, 1, "\x60");
substr($shifted_pointer, 0x0420, 1, "\x60");
write_bin(File::Spec->catfile($in, 'shifted_pointer_boundary.bin'), $shifted_pointer);

# A counted indexed load that flows directly into COLUBK is strong color-table
# evidence.  Palette-looking bytes without this data-flow proof remain raw.
my $color_table = make_rom(4096, 0xF000, 0x0100,
   "\xA0\x02" .                 # LDY #2
   "\xB9\x80\xF3" .           # loop: LDA F380,Y
   "\x85\x09" .                 # STA COLUBK
   "\x88" .                       # DEY
   "\x10\xF8" .                 # BPL loop
   "\x60");
substr($color_table, 0x0380, 3, pack('C*', 0x84, 0x46, 0xC8));
write_bin(File::Spec->catfile($in, 'color_table.bin'), $color_table);

# A common kernel keeps a per-scanline player color array parallel to its
# bitmap rows.  The two independently proven tables may be associated only
# because the same Y-controlled loop consumes equal row intervals and sends
# them to the corresponding GRP0/COLUP0 sinks.
my $parallel_sprite_color = make_rom(4096, 0xF000, 0x0100,
   "\xA0\x07" .                 # LDY #7
   "\xB9\x00\xF2" .           # loop: LDA F200,Y
   "\x85\x1B" .                 # STA GRP0
   "\xB9\x20\xF2" .           # LDA F220,Y
   "\x85\x06" .                 # STA COLUP0
   "\x88" .                       # DEY
   "\x10\xF3" .                 # BPL loop
   "\x60");
substr($parallel_sprite_color, 0x0200, 8,
   pack('C*', 0x3C,0x66,0xC3,0xDB,0xDB,0xC3,0x66,0x3C));
substr($parallel_sprite_color, 0x0220, 8,
   pack('C*', 0x22,0x24,0x26,0x28,0x2A,0x2C,0x2E,0x30));
write_bin(File::Spec->catfile($in, 'parallel_sprite_color.bin'),
          $parallel_sprite_color);

# Equal-length tables in one loop are not enough when the player sinks do not
# correspond.  GRP0 paired with COLUP1 must remain two independent inferences.
my $parallel_wrong_player = $parallel_sprite_color;
substr($parallel_wrong_player, 0x010B, 1, "\x07"); # STA COLUP1
write_bin(File::Spec->catfile($in, 'parallel_wrong_player.bin'),
          $parallel_wrong_player);

# Equal-length GRP0/COLUP0 tables consumed by separate loops are likewise not
# a parallel row pair: matching physical shape without common loop provenance
# must not create a relationship.
my $parallel_separate_loops = make_rom(4096, 0xF000, 0x0100,
   "\xA0\x07" .                 # LDY #7
   "\xB9\x00\xF2" .           # sprite loop
   "\x85\x1B" .                 # STA GRP0
   "\x88\x10\xF8" .           # DEY / BPL sprite loop
   "\xA0\x07" .                 # LDY #7
   "\xB9\x20\xF2" .           # color loop
   "\x85\x06" .                 # STA COLUP0
   "\x88\x10\xF8" .           # DEY / BPL color loop
   "\x60");
substr($parallel_separate_loops, 0x0200, 8,
   pack('C*', 0x18,0x3C,0x7E,0xDB,0xDB,0x7E,0x3C,0x18));
substr($parallel_separate_loops, 0x0220, 8,
   pack('C*', 0x42,0x44,0x46,0x48,0x4A,0x4C,0x4E,0x50));
write_bin(File::Spec->catfile($in, 'parallel_separate_loops.bin'),
          $parallel_separate_loops);

# Two same-player color tables in the very same row loop are genuinely
# ambiguous.  Retain both color-table facts but do not arbitrarily choose one
# as the sprite's parallel array.
my $parallel_ambiguous_colors = make_rom(4096, 0xF000, 0x0100,
   "\xA0\x07" .                 # LDY #7
   "\xB9\x00\xF2" .           # loop: sprite
   "\x85\x1B" .                 # STA GRP0
   "\xB9\x20\xF2" .           # color candidate 1
   "\x85\x06" .                 # STA COLUP0
   "\xB9\x40\xF2" .           # color candidate 2
   "\x85\x06" .                 # STA COLUP0
   "\x88" .                       # DEY
   "\x10\xEE" .                 # BPL loop
   "\x60");
substr($parallel_ambiguous_colors, 0x0200, 8,
   pack('C*', 0x3C,0x66,0xC3,0xDB,0xDB,0xC3,0x66,0x3C));
substr($parallel_ambiguous_colors, 0x0220, 8,
   pack('C*', 0x22,0x24,0x26,0x28,0x2A,0x2C,0x2E,0x30));
substr($parallel_ambiguous_colors, 0x0240, 8,
   pack('C*', 0x32,0x34,0x36,0x38,0x3A,0x3C,0x3E,0x40));
write_bin(File::Spec->catfile($in, 'parallel_ambiguous_colors.bin'),
          $parallel_ambiguous_colors);

# Starpath/Arcadia Supercharger fast-load images are structurally different
# from cartridges: each 8448-byte block is 8K page data + a 256-byte header.
# The header maps data pages into the Supercharger's three 2K RAM banks and
# supplies the initial start address/control byte.  Keep physical bytes raw for
# exact reconstruction while emitting a comment-only runtime payload view.
my $ar_page0 = "\xA9\x42\x85\x80\x60" . (chr(0xEA) x 251);
my $ar_single = make_ar_load(0xF000, 0x04, 0, 0x00, $ar_page0);
write_bin(File::Spec->catfile($in, 'ar_single.bin'), $ar_single);
my $ar_page1 = "\xA9\x99\x85\x81\x60" . (chr(0xEA) x 251);
my $ar_multi = $ar_single . make_ar_load(0xF000, 0x14, 1, 0x01, $ar_page1);
write_bin(File::Spec->catfile($in, 'ar_multi.bin'), $ar_multi);

# A7 turns an all-hypotheses-hard-contradiction result into the existing
# zero-instruction hard failure instead of retaining a size/default mapper.
# Keep those deliberately impossible fixtures out of the mechanical bulk
# round-trip pass; test their automatic failure explicitly below.
my %a7_hard_failure = map { $_ => 1 } qw(
   a5_all_jam_arms.bin
   a5_bad_jump.bin
   a5_jsr_ram_bad_return.bin
   reachable_jam.bin
);
my $roundtrip_in = File::Spec->catdir($tmp, 'disas-roundtrip-in');
remove_tree($roundtrip_in);
make_path($roundtrip_in);
opendir(my $roundtrip_dh, $in) or die "$in: $!\n";
for my $name (grep { /\.bin\z/i } readdir($roundtrip_dh)) {
   next if $a7_hard_failure{$name};
   copy(File::Spec->catfile($in, $name),
        File::Spec->catfile($roundtrip_in, $name))
      or die "copy $name into roundtrip set failed: $!\n";
}
closedir($roundtrip_dh);
run_ok($^X, $roundtrip, $roundtrip_in, $out);

for my $name (sort keys %a7_hard_failure) {
   (my $stem = $name) =~ s/\.bin\z//i;
   my $failed_out = File::Spec->catfile($tmp, "a7-hard-$stem.s26");
   unlink($failed_out);
   my ($rc, $sig, $stdout, $stderr) = capture_command(
      $disas, '-o', $failed_out, File::Spec->catfile($in, $name));
   $sig == 0 && $rc != 0
      or die "$name did not fail automatic A7 selection as expected\n";
   $stdout eq '' or die "$name failure unexpectedly wrote stdout\n";
   !-e $failed_out or die "$name hard failure left an output file\n";
   require_re($stderr, qr/no established instructions found/i,
      "$name all-hypothesis contradiction reaches zero-instruction hard failure");
   require_re($stderr, qr/Failure, disassembly not written\n\z/,
      "$name hard failure final diagnostic");
}

# Some negative fixtures also pin source-presentation diagnostics.  Re-run
# those with an explicit mapper so A7 cannot pretend the contradicted mapper
# was inferred automatically, while the lower-level formatter remains covered.
for my $case (
   [branch_wrap_ffff => '4k'],
   [jmp_origin_f8 => 'f8'],
   [speculative_tia_branch_reject => '4k'],
   [f8_sc_write_only => 'f8'],
   [f6_sc_write_only => 'f6'],
   [f4_sc_write_only => 'f4'],
   [a5_all_jam_arms => '4k'],
   [a5_bad_jump => '4k'],
   [a5_bad_read => '4k'],
   [a5_rom_write_ignored => '4k'],
   [a5_jsr_ram_bad_return => '4k'],
   [hardware => '4k'],
   [plain4k_sc_rmw_only => '4k'],
   [plain4k_sc_rmw_read_alias => '4k'],
   [plain4k_sc_rmw_write_alias => '4k'],
   [plain4k_sc_write_port_exec => '4k'],
   [reachable_jam => '4k'],
) {
   my ($stem, $mapper) = @$case;
   run_ok($disas, '--mapper', $mapper, '-o',
      File::Spec->catfile($out, "$stem.s26"),
      File::Spec->catfile($in, "$stem.bin"));
}

my $a2_24k_out = slurp(File::Spec->catfile($out, 'a2_structural_24k.s26'));
require_re($a2_24k_out,
   qr/^; mapper hypotheses enumerated before selection: 4 \[FA2, FC, 3F, 3E\]; analysis-bytes=24576 physical-bytes=24576$/m,
   'A2 retains structurally possible 24K mapper hypotheses before selection');
require_re($a2_24k_out, qr/^; mapper: FA2 \(/m,
   'A7 selects baseline FA2 after evidence-free special hardware alternatives are removed');
require_re($a2_24k_out,
   qr/^; mapper evidence: conventional structural topology selected after evidence-free special-hardware hypotheses were eliminated$/m,
   'A7 does not let self-confirming special hardware force a 24K RAW tie');
for my $mapper (qw(FA2 FC 3F 3E)) {
   require_re($a2_24k_out,
      qr/^; hypothesis state-space: \Q$mapper\E startups=\d+ live=\d+ contexts=\d+ unknown-branch-forks=\d+ instructions=\d+ halts=\d+/m,
      "A3 executes structurally retained 24K hypothesis $mapper before selection");
}

my $a3_unknown_out = slurp(File::Spec->catfile($out, 'a3_unknown_branch.s26'));
require_re($a3_unknown_out,
   qr/^; hypothesis state-space: unbanked 4K startups=1 live=1 contexts=\d+ unknown-branch-forks=[1-9]\d* instructions=\d+ halts=\d+$/m,
   'A3 forks an unknown conditional branch');
require_re($a3_unknown_out,
   qr/^L_F100:
\s*LDA\s+\$80
\s*BNE\.same\s+\$F107.*
\s*LDA\s+#\$11
\s*RTS
L_F107:
\s*LDA\s+#\$22
\s*RTS$/m,
   'A8 feeds both feasible unknown-input branch arms into established presentation');
require_re($a3_unknown_out,
   qr/^; usage bytes: established-code=10 speculative-code=0 /m,
   'A8 unknown-input execution is established before detached-island discovery');
my $a3_known_out = slurp(File::Spec->catfile($out, 'a3_known_branch.s26'));
require_re($a3_known_out,
   qr/^; hypothesis state-space: unbanked 4K startups=1 live=1 contexts=\d+ unknown-branch-forks=0 instructions=\d+ halts=0$/m,
   'A3 follows only the feasible edge when branch flags are known');

my $a5_one_jam_out = slurp(File::Spec->catfile($out, 'a5_one_jam_arm.s26'));
require_re($a5_one_jam_out,
   qr/^; hypothesis viability: unbanked 4K live=1 dead=0 weak=0 invalid-targets=0 invalid-bus=0 halt-paths=1$/m,
   'A5 keeps a branch viable when one unknown-state arm reaches JAM and the other survives');
my $a5_all_jam_out = slurp(File::Spec->catfile($out, 'a5_all_jam_arms.s26'));
require_re($a5_all_jam_out,
   qr/^; hypothesis viability: unbanked 4K live=0 dead=1 weak=0 invalid-targets=0 invalid-bus=0 halt-paths=1$/m,
   'A5 rejects RESET when all feasible branch arms reach JAM');
my $a5_known_out = slurp(File::Spec->catfile($out, 'a5_known_branch.s26'));
require_re($a5_known_out,
   qr/^; hypothesis viability: unbanked 4K live=1 dead=0 weak=0 invalid-targets=0 invalid-bus=0 halt-paths=0$/m,
   'A5 never explores a JAM arm made impossible by known branch flags');
my $a5_bad_jump_out = slurp(File::Spec->catfile($out, 'a5_bad_jump.s26'));
require_re($a5_bad_jump_out,
   qr/^; hypothesis viability: unbanked 4K live=0 dead=1 weak=0 invalid-targets=1 invalid-bus=0 halt-paths=0$/m,
   'A5 rejects transfer into non-cart non-RAM hardware space');
my $a5_bad_read_out = slurp(File::Spec->catfile($out, 'a5_bad_read.s26'));
require_re($a5_bad_read_out,
   qr/^; hypothesis viability: unbanked 4K live=1 dead=0 weak=0 invalid-targets=0 invalid-bus=0 halt-paths=0$/m,
   'A5 keeps RESET viable across an undefined TIA read whose bus value is unknown');
my $a5_rom_write_ignored_out = slurp(File::Spec->catfile($out, 'a5_rom_write_ignored.s26'));
require_re($a5_rom_write_ignored_out,
   qr/^; hypothesis viability: unbanked 4K live=1 dead=0 weak=0 invalid-targets=0 invalid-bus=0 halt-paths=0$/m,
   'A5 permits a write to ordinary cartridge ROM because the ROM ignores it');
my $a5_rom_rmw_ignored_out = slurp(File::Spec->catfile($out, 'a5_rom_rmw_ignored.s26'));
require_re($a5_rom_rmw_ignored_out,
   qr/^; hypothesis viability: unbanked 4K live=1 dead=0 weak=0 invalid-targets=0 invalid-bus=0 halt-paths=0$/m,
   'A5 permits ROM RMW: the read is real and the write phase is ignored');
my $a5_loop_out = slurp(File::Spec->catfile($out, 'a5_closed_loop.s26'));
require_re($a5_loop_out,
   qr/^; hypothesis viability: unbanked 4K live=1 dead=0 weak=0 invalid-targets=0 invalid-bus=0 halt-paths=0$/m,
   'A5 greatest fixed point keeps a coherent closed execution loop viable');
my $a5_jsr_bad_out = slurp(File::Spec->catfile($out, 'a5_jsr_ram_bad_return.s26'));
require_re($a5_jsr_bad_out,
   qr/^; hypothesis viability: unbanked 4K live=0 dead=1 weak=0 invalid-targets=0 invalid-bus=0 halt-paths=1$/m,
   'A5 JSR requires both executable-RAM callee and return continuation to survive');
my $a5_jsr_good_out = slurp(File::Spec->catfile($out, 'a5_jsr_ram_good_return.s26'));
require_re($a5_jsr_good_out,
   qr/^; hypothesis viability: unbanked 4K live=1 dead=0 weak=1 invalid-targets=0 invalid-bus=0 halt-paths=0$/m,
   'A5 retains executable-RAM JSR as weak only when the return continuation is viable');
my $a5_fa_rwp_out = slurp(File::Spec->catfile($out, 'a5_fa_write_port_read.s26'));
require_re($a5_fa_rwp_out,
   qr/^; hypothesis viability: FA live=1 dead=0 weak=0 invalid-targets=0 invalid-bus=0 halt-paths=0$/m,
   'A5 permits FA read from write alias; hardware randomizes the backing byte');
my $a5_fa_good_out = slurp(File::Spec->catfile($out, 'a5_fa_good_ports.s26'));
require_re($a5_fa_good_out,
   qr/^; hypothesis viability: FA live=1 dead=0 weak=0 invalid-targets=0 invalid-bus=0 halt-paths=0$/m,
   'A5 accepts FA read/write accesses through their correct split aliases');

my $a4_generated_out = slurp(File::Spec->catfile($out, 'a4_generated_f8.s26'));
require_re($a4_generated_out,
   qr/^; hypothesis provenance: F8 RAM-insns=2 RAM-ROM-sources=6 GRP-sources=[1-9]\d*$/m,
   'A4 records ROM provenance for generated RIOT-RAM F8 code');
require_re($a4_generated_out,
   qr/^; mapper: F8 \(high confidence; [1-9]\d* decoded hotspot access/m,
   'A4 generated RAM execution supplies real F8 hotspot evidence');
require_re($a4_generated_out,
   qr/^;   F8: survives; 1 mapper selector executed from generated RIOT RAM; complete bank\/constituent coverage$/m,
   'A7 treats proven generated-RAM selector execution as positive mapper evidence');
require_re($a4_generated_out,
   qr/^; \$00F0: AD F8 FF\s+LDA \$FFF8\s+; ROM sources \$[0-9A-F]{4} \$[0-9A-F]{4} \$[0-9A-F]{4}$/m,
   'A4 emits physical ROM sources for generated RAM selector bytes');
require_re($a4_generated_out,
   qr/^; \$00F3: 4C E0 F0\s+JMP \$F0E0\s+; ROM sources \$[0-9A-F]{4} \$[0-9A-F]{4} \$[0-9A-F]{4}$/m,
   'A4 executes generated RAM control transfer back into ROM');
for my $value (qw(AD F8 FF 4C E0 F0)) {
   require_re($a4_generated_out,
      qr/^\s*LDA\s+#\$$value\s*$/m,
      "A8 keeps generated-RAM source byte #\$$value as an ordinary immediate operand");
   die "A8 mislabeled immediate source byte #\$$value as a separate ROM data read\n"
      if $a4_generated_out =~ /^\s*LDA\s+#\$$value.*also read as data/m;
}
require_re($a4_generated_out,
   qr/^; usage bytes: established-code=32 speculative-code=0 data-read=0 exec\+data=0 /m,
   'A8 does not manufacture ROM data reads from immediate operands used as provenance sources');

require_re($a4_generated_out,
   qr/^; hypothesis bank coverage: F8 complete required=2 explained=2 unexplained=0 bank-size=4096$/m,
   'A6 requires every meaningful F8 bank to be accounted');
require_re($a4_generated_out,
   qr/^;   bank 0: .*display\/audio-source.*$/m,
   'A6 credits display provenance to its source bank');
require_re($a4_generated_out,
   qr/^;   bank 1: .*RAM-code-source.*$/m,
   'A6 credits generated-RAM instruction provenance to its source bank');

my $a4_riot_grp_out = slurp(File::Spec->catfile($out, 'a4_riot_grp.s26'));
require_re($a4_riot_grp_out,
   qr/^; hypothesis provenance: unbanked 4K RAM-insns=0 RAM-ROM-sources=0 GRP-sources=1$/m,
   'A4 preserves ROM provenance through RIOT RAM reload into GRP1');

my $g1_multi_origin_out = slurp(
   File::Spec->catfile($out, 'g1_multi_origin_grp.s26'));
require_re($g1_multi_origin_out,
   qr/^; hypothesis provenance: unbanked 4K RAM-insns=0 RAM-ROM-sources=0 GRP-sources=2$/m,
   'G1 retains both feasible ROM origins through a register join and RIOT RAM');
require_re($g1_multi_origin_out,
   qr/^L_F200:
\s*\.byte %00111100\s+;\s+\.\.XXXX\.\.\s+sprite data -> GRP0$/m,
   'G1 renders the first alternate GRP0 ROM origin as graphics');
require_re($g1_multi_origin_out,
   qr/^L_F201:
\s*\.byte %11000011\s+;\s+XX\.\.\.\.XX\s+sprite data -> GRP0$/m,
   'G1 renders the second alternate GRP0 ROM origin as graphics');


my $g2_pointer_block_out = slurp(
   File::Spec->catfile($out, 'g2_pointer_block.s26'));
require_re($g2_pointer_block_out,
   qr/^L_F308:\n(?:\s*\.byte %[01]{8}\s+;\s+[.X]{8}\s+sprite data -> GRP1\n){8}/m,
   'G2 recovers block-initialized pointer with indexed low-byte ADC update');
require_re($g2_pointer_block_out,
   qr/^L_F338:\n(?:\s*\.byte %[01]{8}\s+;\s+[.X]{8}\s+sprite data -> GRP0\n){8}/m,
   'G2 recovers inherited high byte with bounded low-byte SBC update');

my $g2_split_pointer_out = slurp(
   File::Spec->catfile($out, 'g2_split_pointer.s26'));
require_re($g2_split_pointer_out,
   qr/^L_F300:\n(?:\s*\.byte %[01]{8}\s+;\s+[.X]{8}\s+sprite data -> GRP0\n){8}/m,
   'G2 retains first feasible split-assignment pointer target');
require_re($g2_split_pointer_out,
   qr/^L_F310:\n(?:(?:\s*;[^\n]*\n)?(?:L_[0-9A-F]+:\n)?\s*\.byte %[01]{8}\s+;\s+[.X]{8}\s+sprite data -> GRP0\n){8}/m,
   'G2 retains second feasible split-assignment pointer target');

my $a8_audio_out = slurp(File::Spec->catfile($out, 'a8_riot_audio.s26'));
require_re($a8_audio_out,
   qr/^\s*; definite ROM-data target
L_F200:
\s*\.byte \$07(?:,|$)/m,
   'A8 treats ROM provenance consumed by AUDC0 as established non-graphics data');
die "A8 audio provenance was incorrectly rendered as sprite graphics\n"
   if $a8_audio_out =~ /^L_F200:
\s*\.byte %[01]{8}/m;

my $a4_fa_out = slurp(File::Spec->catfile($out, 'a4_fa_cartram.s26'));
require_re($a4_fa_out,
   qr/^; hypothesis provenance: FA RAM-insns=0 RAM-ROM-sources=0 GRP-sources=1$/m,
   'A4 preserves ROM provenance through FA cartridge RAM write/read aliases into GRP0');


my $g1_fa_multi_out = slurp(
   File::Spec->catfile($out, 'g1_fa_multi_origin.s26'));
require_re($g1_fa_multi_out,
   qr/^; hypothesis provenance: FA RAM-insns=0 RAM-ROM-sources=0 GRP-sources=2$/m,
   'G1 retains both feasible ROM origins through split FA cartridge RAM');


my $fa_rwp_destroy_out = slurp(
   File::Spec->catfile($out, 'fa_rwp_destroy_provenance.s26'));
require_re($fa_rwp_destroy_out,
   qr/^B2_F500:\n\s*\.byte \$52(?:,|$)/m,
   'FA read-from-write-port destroys prior cartridge-RAM source provenance');
die "FA RWP-destroyed source was still presented as GRP graphics\n"
   if $fa_rwp_destroy_out =~ /^B2_F500:\n\s*\.byte %[01]{8}.*sprite data/m;

my $fa_rwp_indexed_out = slurp(
   File::Spec->catfile($out, 'fa_rwp_indexed_destroy_provenance.s26'));
require_re($fa_rwp_indexed_out,
   qr/^B2_F500:\n\s*\.byte \$5A(?:,|$)/m,
   'unknown absolute index conservatively destroys possible FA RWP provenance');
die "indexed FA RWP-destroyed source was still presented as GRP graphics\n"
   if $fa_rwp_indexed_out =~ /^B2_F500:\n\s*\.byte %[01]{8}.*sprite data/m;

my $fa_read_alias_ignore_out = slurp(
   File::Spec->catfile($out, 'fa_read_alias_write_ignored_provenance.s26'));
require_re($fa_read_alias_ignore_out,
   qr/^; hypothesis provenance: FA RAM-insns=0 RAM-ROM-sources=0 GRP-sources=1$/m,
   'ignored write to FA read alias preserves prior cartridge-RAM provenance');
require_re($fa_read_alias_ignore_out,
   qr/^B2_F500:\n\s*\.byte %01101010\s+; \.XX\.X\.X\.\s+sprite data -> GRP0$/m,
   'ignored FA read-alias write leaves original ROM source feeding GRP0');

my $fa_unknown_index_store_out = slurp(
   File::Spec->catfile($out, 'fa_unknown_index_store_destroys_provenance.s26'));
require_re($fa_unknown_index_store_out,
   qr/^B2_F500:\n\s*\.byte \$72(?:,|$)/m,
   'unknown absolute-index FA store destroys possible backing-byte provenance');
die "unknown-index FA store left a possible overwritten source as GRP graphics\n"
   if $fa_unknown_index_store_out =~
      /^B2_F500:\n\s*\.byte %[01]{8}.*sprite data/m;

my $sc_rwp_hidden_out = slurp(
   File::Spec->catfile($out, 'sc_rwp_hidden_rom_not_graphics.s26'));
require_re($sc_rwp_hidden_out, qr/^; mapper: 4KSC\b/m,
   'paired established SC accesses activate the Superchip overlay');
die "Superchip RWP/read-alias loads falsely exposed hidden physical ROM as graphics\n"
   if $sc_rwp_hidden_out =~ /sprite data -> GRP[01]/;

my $multicart_out = slurp(File::Spec->catfile($out, 'multicart_4in1.s26'));
require_re($multicart_out,
   qr/^; mapper hypotheses enumerated before selection: .*\b4IN1\b.*$/m,
   '4IN1 participates in the preselection mapper hypothesis set');
require_re($multicart_out, qr/^; mapper: 4IN1 \(container;/m,
   'A7 selects four independently executable constituents over evidence-free bank hardware');
require_re($multicart_out,
   qr/^; hypothesis state-space: 4IN1 startups=4 live=4 contexts=\d+ unknown-branch-forks=\d+ instructions=\d+ halts=\d+$/m,
   'A3 explores every 4IN1 external-selector startup state');
require_re($multicart_out,
   qr/^; hypothesis bank coverage: 4IN1 complete required=4 explained=4 unexplained=0 bank-size=2048$/m,
   'A6 accounts for every unique 4IN1 constituent');
require_re($multicart_out,
   qr/^; mapper evidence: 4IN1 selected by strong independently executable constituent structure$/m,
   'A7 treats four strong independent constituents as positive container evidence');
for my $game (1 .. 4) {
   my $sidecar = File::Spec->catfile($out, sprintf('multicart_4in1.game%02d.s26', $game));
   -f $sidecar or die "selected 4IN1 missing component sidecar $sidecar\n";
}

my $multicart8_out = slurp(File::Spec->catfile($out, 'multicart_8in1.s26'));
require_re($multicart8_out,
   qr/^; mapper hypotheses enumerated before selection: 6 \[F0, 3E, 3F, FC, 8IN1, 4IN1\]; analysis-bytes=65536 physical-bytes=65536$/m,
   '8IN1 competes directly with the structurally possible 64K cart mappers');
require_re($multicart8_out, qr/^; mapper: 8IN1 \(container;/m,
   'A7 selects the finest strong independent constituent topology');
require_re($multicart8_out,
   qr/^; hypothesis state-space: 8IN1 startups=8 live=8 contexts=\d+ unknown-branch-forks=\d+ instructions=\d+ halts=\d+$/m,
   'A3 explores every 8IN1 external-selector startup state');
require_re($multicart8_out,
   qr/^; mapper evidence: 8IN1 selected by strong independently executable constituent structure$/m,
   'A7 prefers eight strong independent constituents over a coarser four-way partition');
-f File::Spec->catfile($out, 'multicart_8in1.game01.s26')
   or die "selected 8IN1 missing component sidecars\n";

my $f0_collision_out = slurp(File::Spec->catfile($out, 'f0_vs_8in1.s26'));
require_re($f0_collision_out,
   qr/^; mapper hypotheses enumerated before selection: 6 \[F0, 3E, 3F, FC, 8IN1, 4IN1\]; analysis-bytes=65536 physical-bytes=65536$/m,
   'F0 and N-in-1 are peers in the same 64K preselection set');
require_re($f0_collision_out, qr/^; mapper: F0 \(high confidence;/m,
   'repeated F0 selectors beat coincidentally viable N-in-1 splits');
require_re($f0_collision_out,
   qr/^;   F0: survives; .*mapper-specific selector access.*established mapper detector signature present$/m,
   'F0/N-in-1 collision records both execution and static detector evidence');
die "F0 collision fixture was incorrectly split as an N-in-1 container\n"
   if $f0_collision_out =~ /^; mapper: \d+IN1 \(container;/m;

my $multicart2_out = slurp(File::Spec->catfile($out, 'multicart_2in1_ambiguous.s26'));
require_re($multicart2_out,
   qr/^; mapper hypotheses enumerated before selection: 13 \[F8, E0, E7, 3E, 3F, FE, 0840, UA, UASW, 0FA0, WD, FC, 2IN1\]; analysis-bytes=8192 physical-bytes=8192$/m,
   '2IN1 is enumerated beside all structurally eligible 8K cart mappers');
require_re($multicart2_out,
   qr/^; mapper evidence: 2 hypotheses remain genuinely ambiguous; using exact unknown\/raw presentation \(no size\/default tie-break\)$/m,
   'ambiguous F8 versus 2IN1 uses exact raw presentation rather than the old F8 default');
require_re($multicart2_out, qr/^;   F8: survives;/m,
   'ambiguous 2IN1 keeps the viable F8 hypothesis visible');
require_re($multicart2_out, qr/^;   2IN1: survives;/m,
   'ambiguous 2IN1 keeps the viable container hypothesis visible');
! -e File::Spec->catfile($out, 'multicart_2in1_ambiguous.game01.s26')
   or die "ambiguous 2IN1 unexpectedly emitted component sidecars\n";

# An explicit container override is authoritative even for an image that would
# otherwise collapse as a duplicate 4K preservation dump.  This also locks the
# intended escape hatch for multicarts containing duplicate games.
my $forced2 = File::Spec->catfile($tmp, 'forced_2in1.s26');
my ($forced2_rc, $forced2_sig, $forced2_stdout, $forced2_stderr) =
   capture_command($disas, '--container', '2IN1', '-o', $forced2,
      File::Spec->catfile($in, 'doubled4k.bin'));
$forced2_rc == 0 && $forced2_sig == 0
   or die "forced 2IN1 disassembly failed:\n$forced2_stderr";
$forced2_stdout eq '' or die "forced 2IN1 unexpectedly wrote stdout\n";
$forced2_stderr eq "Success, output written to $forced2\n"
   or die "forced 2IN1 success message mismatch: $forced2_stderr";
my $forced2_text = slurp($forced2);
require_re($forced2_text, qr/^; mapper: 2IN1 \(container;/m,
   'explicit 2IN1 outer image recognized as a container');
require_re($forced2_text,
   qr/^; container selection: explicit --container 2IN1 override$/m,
   'explicit 2IN1 selection provenance');
for my $game (1 .. 2) {
   my $sidecar = File::Spec->catfile($tmp, sprintf('forced_2in1.game%02d.s26', $game));
   -f $sidecar or die "missing forced 2IN1 component sidecar $sidecar\n";
   require_re(slurp($sidecar), qr/^; mapper: unbanked 4K \(/m,
      "forced 2IN1 component $game independently disassembled");
}

my ($bad_combo_rc, $bad_combo_sig, undef, $bad_combo_stderr) =
   capture_command($disas, '--container', '2IN1', '--mapper', 'f8',
      File::Spec->catfile($in, 'multicart_2in1_ambiguous.bin'));
$bad_combo_rc != 0 && $bad_combo_sig == 0
   or die "--container/--mapper conflict unexpectedly succeeded\n";
$bad_combo_stderr =~ /--container cannot be combined with --mapper/
   or die "missing --container\/--mapper conflict diagnostic:\n$bad_combo_stderr";
$bad_combo_stderr =~ /Failure, disassembly not written\n\z/
   or die "--container\/--mapper conflict lacks final Failure line\n";

# A detached island is never enough to satisfy the tool's minimum executable
# evidence contract.  With no cartridge-backed RESET/manual/concrete entry,
# the disassembler must now refuse the image rather than letting speculation
# turn a foreign/same-sized blob into apparent code.
my $no_reset_out = File::Spec->catfile($tmp, 'speculative_without_reset.s26');
my $no_reset_rc = system($disas, '-o', $no_reset_out, $no_reset_path);
die "speculative-only image unexpectedly disassembled successfully\n"
   if $no_reset_rc == 0;
die "speculative-only rejection unexpectedly created output\n"
   if -e $no_reset_out;

my $ar_single_out = slurp(File::Spec->catfile($out, 'ar_single.s26'));
require_re($ar_single_out, qr/^; mapper: AR \(high confidence;/m,
   '8448-byte image recognized as Starpath AR');
require_re($ar_single_out,
   qr/^; Starpath\/Arcadia Supercharger fast-load image: 1 load x 8448 bytes/m,
   'AR single-load structural annotation');
require_re($ar_single_out,
   qr/^; AR load 0: .*load-id=\$00, start=\$F000, control=\$04, pages=1, header-checksum=ok, page-checksums=ok$/m,
   'AR header decoded');
require_re($ar_single_out,
   qr/^; \$F000: A9 42\s+LDA #\$42\s+; loaded from file \$0000$/m,
   'AR RAM payload decoded with physical provenance');
my $ar_multi_out = slurp(File::Spec->catfile($out, 'ar_multi.s26'));
require_re($ar_multi_out,
   qr/^; Starpath\/Arcadia Supercharger fast-load image: 2 loads x 8448 bytes/m,
   'AR concatenated multi-load structural annotation');
require_re($ar_multi_out,
   qr/^; AR load 1: .*load-id=\$01, start=\$F000, control=\$14, pages=1/m,
   'AR nonzero multi-load header decoded');

# A8 preservation regression: execution feedback must not disturb 4094/4098-byte exact forms.
my $odd4k_over_out = slurp(File::Spec->catfile($out, 'odd4k_over.s26'));
require_re($odd4k_over_out, qr/^; input bytes: 4098$/m,
   '4098-byte physical size retained');
require_re($odd4k_over_out, qr/^; mapper: unbanked 4K \(/m,
   '4098-byte dump analyzed as logical 4K');
require_re($odd4k_over_out,
   qr/^; preservation image: 4098-byte overlong 4K dump; Stella-compatible analysis ignores 2 trailing bytes, retained raw for exact round trip$/m,
   '4098-byte overlong preservation annotation');
require_re($odd4k_over_out,
   qr/^; ---- trailing bytes from overlong 4K preservation dump ----$/m,
   '4098-byte trailing preservation section');

my $odd4k_under_out = slurp(File::Spec->catfile($out, 'odd4k_under.s26'));
require_re($odd4k_under_out, qr/^; input bytes: 4094$/m,
   '4094-byte physical size retained');
require_re($odd4k_under_out, qr/^; mapper: unbanked 4K \(/m,
   '4094-byte dump analyzed as logical 4K');
require_re($odd4k_under_out,
   qr/^; preservation image: 4094-byte short 4K dump; Stella-compatible analysis zero-fills 2 missing tail bytes, but generated source preserves the original file length$/m,
   '4094-byte short preservation annotation');

my $plain1k_out = slurp(File::Spec->catfile($out, 'plain1k.s26'));
require_re($plain1k_out, qr/^; mapper: unbanked 1K \(/m,
   '1024-byte image recognized as unbanked 1K');
require_re($plain1k_out, qr/^; physical banks: 1 x 1024 bytes$/m,
   '1K physical topology');
require_re($plain1k_out, qr/^; bank 0: .*origin \$FC00/m,
   '1K canonical top-mirror origin');
require_re($plain1k_out, qr/^; usage bytes: .*vectors=6\b/m,
   'all three 1K vector words remain classified as vector data');
die "unreachable IRQ-only 1K routine was incorrectly promoted to code\n"
   if $plain1k_out =~ /^L_FC80:\s*\n\s*LDA\s+#\$99/m;
die "unreachable NMI-only 1K routine was incorrectly promoted to code\n"
   if $plain1k_out =~ /^L_FC90:\s*\n\s*LDA\s+#\$88/m;

my $reset_open_bus_brk_out = slurp(
   File::Spec->catfile($out, 'reset_open_bus_brk.s26'));
require_re($reset_open_bus_brk_out,
   qr/^; mapper: unbanked 4K \(/m,
   'RESET=$0000 open-bus BRK fixture survives automatic mapper selection');
require_re($reset_open_bus_brk_out,
   qr/^; reset bootstrap: RESET=\$0000 leaves \$00 on the data bus; opcode fetch from write-only TIA \$0000 returns open-bus \$00 \(BRK\), so startup continues through the IRQ\/BRK vector$/m,
   'RESET=$0000 open-bus BRK bootstrap is documented');
require_re($reset_open_bus_brk_out,
   qr/^L_F100:\n\s*SEI\n\s*CLD\n\s*JMP\s+L_F100/m,
   'IRQ/BRK vector target is established as startup code after RESET=$0000');

my $vcsc_bridge_out = slurp(File::Spec->catfile($out, 'vcsc_f8_vector_bridge.s26'));
require_re($vcsc_bridge_out,
   qr/^B1_FFE0:\n\s*BIT\s+\$1FF9\n\s*JMP\s+\$F120/m,
   'VCSC final-bank NMI bridge slot is structurally recognized as code without becoming a hardware root');
require_re($vcsc_bridge_out,
   qr/^B1_FFEC:\n\s*BIT\s+\$1FF9\n\s*JMP\s+\$F120/m,
   'VCSC final-bank IRQ bridge slot is structurally recognized without reachable BRK');

my $concrete_out = slurp(File::Spec->catfile($out, 'concrete_payload.s26'));
require_re($concrete_out,
   qr/^; concrete RESET discovery: .*RIOT-RAM-starts=3 .*reachability converged$/m,
   'bounded concrete RESET discovery executes generated RIOT-RAM payload');
require_re($concrete_out,
   qr/^; concrete RESET discovery: .*ROM-data-bytes=[1-9]\d* .*RIOT-RAM-starts=3/m,
   'concrete discovery retains observed ROM data reads');
require_re($concrete_out,
   qr/^; usage bytes: .*data-read=[1-9]\d*/m,
   'observed concrete ROM reads feed usage-role accounting');
require_re($concrete_out,
   qr/\bBRK\n\s*LDX\s+#\$07/m,
   'concrete execution seeds the statically opaque BRK continuation');
require_re($concrete_out,
   qr/^; ---- concrete RIOT RAM execution \(comment-only discovery\) ----$/m,
   'concrete RIOT-RAM execution section');
require_re($concrete_out,
   qr/^; \$0080: 85 19\s+STA AUDV0\s+; copied from ROM file \$0000$/m,
   'RAM payload instruction recovered with canonical TIA name and ROM provenance');
require_re($concrete_out,
   qr/^; \$0082: 95 1B\s+STA GRP0,X\s+; copied from ROM file \$0002$/m,
   'RAM payload indexed operand uses canonical TIA base register name');
require_re($concrete_out,
   qr/^; \$0084: 4C 80 00\s+JMP \$0080\s+; copied from ROM file \$0004$/m,
   'RAM payload control flow recovered with ROM provenance');


my $h1_input_out = slurp(File::Spec->catfile($out, 'h1_input_payload.s26'));
require_re($h1_input_out,
   qr/^; static interrupt analysis: 1 provable BRK\/IRQ\/RTI continuation$/m,
   'known-SP BRK/IRQ/RTI continuation is statically proven');
require_re($h1_input_out,
   qr/^L_FC40:\s*\n\s*DEC\s+\$FE\n\s*RTI/m,
   'reachable BRK promotes its IRQ/BRK vector target into executable code');
require_re($h1_input_out,
   qr/\bBRK\n(?:L_[0-9A-F]+:\n)?\s*LDX\s+#\$05/m,
   'static CFG reaches code immediately after the one-byte BRK call');
require_re($h1_input_out,
   qr/^; concrete RESET discovery: scenarios=16 productive=[1-9]\d* .*RIOT-RAM-starts=[1-9]\d* .*reachability converged$/m,
   'input-gated loader is reached by a demand-driven alternate SWCHA scenario');
require_re($h1_input_out,
   qr/^; \$0080: A9 42\s+LDA #\$42\s+; copied from ROM file \$0000$/m,
   'alternate-input execution recovers copied RIOT-RAM payload with provenance');


my $console_switches_out = slurp(File::Spec->catfile($out, 'console_switches.s26'));
require_re($console_switches_out,
   qr/^; concrete RESET discovery: scenarios=24 productive=[1-9]\d* .*RAM-bytes-written=3.*reachability converged$/m,
   'all 8 maintained configurations run and SELECT receives a full 10-frame released/pressed/released pulse');
require_re($console_switches_out, qr/10 VBLANK frames released, 10 pressed, then 10 released/m,
   'generated header documents frame-counted SELECT/RESET pulse timing');

my $baseline_vblank_out = slurp(File::Spec->catfile($out, 'baseline_vblank.s26'));
require_re($baseline_vblank_out,
   qr/^; concrete RESET discovery: .*reachability converged$/m,
   'baseline concrete discovery converges after VBLANK dwell');
my ($baseline_vblank_instructions) =
   $baseline_vblank_out =~ /^; concrete RESET discovery: .*instructions=(\d+)/m;
defined($baseline_vblank_instructions) or die "missing VBLANK baseline instruction count\n";
$baseline_vblank_instructions >= 40000
   or die "VBLANK baseline converged before ten assertion edges: $baseline_vblank_instructions instructions\n";
require_re($baseline_vblank_out,
   qr/requires 10 VBLANK assertions before convergence once VBLANK is used/m,
   'generated header documents ten-VBLANK baseline minimum');

my $h2_fixed_out = slurp(File::Spec->catfile($out, 'h2_fixed_point.s26'));
require_re($h2_fixed_out,
   qr/^; iterative static\/concrete discovery feedback: rounds=[1-9]\d* exact-static-seeds=[1-9]\d* new-reachability=[1-9]\d*$/m,
   'H2 feeds exact static states into concrete discovery');
require_re($h2_fixed_out,
   qr/^; \$0080: A9 42\s+LDA #\$42\s+; copied from ROM file \$0000$/m,
   'H2 concrete continuation executes the static-only copied RAM payload');

# A zero-instruction result is not a successful disassembly.  Keep this out of
# the bulk round-trip directory because failure is the expected outcome.
my $all_kil = File::Spec->catfile($tmp, 'all_kil.bin');
write_bin($all_kil, "\x02" x 4096);
my $all_kil_out = File::Spec->catfile($tmp, 'all_kil.s26');
unlink($all_kil_out);
my $kil_log = File::Spec->catfile($tmp, 'all_kil.log');
my $kil_cmd = qq{"$disas" -o "$all_kil_out" "$all_kil" >"$kil_log" 2>&1};
my $kil_rc = system($kil_cmd);
die "all-KIL cartridge unexpectedly disassembled successfully\n" if $kil_rc == 0;
die "zero-instruction failure left an output file\n" if -e $all_kil_out;
my $kil_text = slurp($kil_log);
require_re($kil_text, qr/no (?:established )?instructions found/i, 'zero-instruction hard error');

# Unsupported/raw layouts likewise cannot claim a successful disassembly when
# no instruction map exists.
my $odd_raw = File::Spec->catfile($tmp, 'odd-size.bin');
write_bin($odd_raw, join('', map { chr(($_ * 37 + 11) & 255) } 0 .. 2999));
my $odd_out = File::Spec->catfile($tmp, 'odd-size.s26');
unlink($odd_out);
my $odd_log = File::Spec->catfile($tmp, 'odd-size.log');
my $odd_cmd = qq{"$disas" -o "$odd_out" "$odd_raw" >"$odd_log" 2>&1};
my $odd_rc = system($odd_cmd);
die "unsupported raw cartridge unexpectedly succeeded\n" if $odd_rc == 0;
die "unsupported raw failure left an output file\n" if -e $odd_out;
require_re(slurp($odd_log), qr/no (?:established )?instructions found/i, 'raw-layout zero-instruction error');

my $doubled_2k_out = slurp(File::Spec->catfile($out, 'doubled2k.s26'));
require_re($doubled_2k_out, qr/^; mapper: unbanked 2K \(/m,
   'A7 selects plain 2K when CV has no independent family evidence');
require_re($doubled_2k_out,
   qr/^; duplicate analysis view: 2048 unique bytes x 2 exact physical copies$/m,
   'doubled 2K duplicate provenance remains visible under 2K presentation');
require_re($doubled_2k_out,
   qr/^; mapper evidence: conventional structural topology selected after evidence-free special-hardware hypotheses were eliminated$/m,
   'doubled 2K does not let evidence-free CV hardware force a RAW tie');

my $doubled_4k_out = slurp(File::Spec->catfile($out, 'doubled4k.s26'));
require_re($doubled_4k_out, qr/^; mapper: unbanked 4K \(/m,
   'byte-identical doubled 4K dump recognized as logical 4K before UA heuristics');
require_re($doubled_4k_out,
   qr/^; preservation image: 4K ROM duplicated byte-for-byte to 8K;/m,
   'doubled 4K preservation annotation');
require_re($doubled_4k_out,
   qr/^; ---- duplicated second 4K copy from preservation image ----$/m,
   'doubled 4K second-copy preservation section');

my $recursive_dup_out = slurp(File::Spec->catfile($out, 'recursive_duplicate_8k.s26'));
require_re($recursive_dup_out,
   qr/^; mapper hypotheses enumerated before selection: 2 \[unbanked 2K, CV\]; analysis-bytes=2048 physical-bytes=8192$/m,
   'A1 unique view feeds A2 while exact duplicate constituents do not invent N-in-1');
require_re($recursive_dup_out, qr/^; mapper: unbanked 2K \(/m,
   'recursive exact-half reduction selects plain 2K when CV has no family evidence');
require_re($recursive_dup_out,
   qr/^; mapper evidence: conventional structural topology selected after evidence-free special-hardware hypotheses were eliminated$/m,
   'recursive duplicate does not let evidence-free CV hardware force a RAW tie');
require_re($recursive_dup_out,
   qr/^; duplicate analysis view: 2048 unique bytes x 4 exact physical copies$/m,
   'recursive duplicate analysis-view size and copy count');
require_re($recursive_dup_out,
   qr/^; duplicate provenance: unique byte U maps to physical U \+ N\*\$800 for N=0\.\.3$/m,
   'recursive duplicate byte provenance rule');
require_re($recursive_dup_out,
   qr/^; physical bank accounting: 4 x 2048 bytes; 3 exact duplicate banks; 0 erased\/fill banks$/m,
   'recursive duplicate physical-bank accounting');
require_re($recursive_dup_out, qr/^\.org \$0000$/m,
   'recursive duplicate ambiguity emits one exact physical raw image');

# Explicit hardware layout wins over automatic duplicate collapsing while the
# provenance map is still retained for later hypothesis accounting.
# A8 duplicate/all-bank regression: selected execution feedback preserves physical accounting.
my $forced_f8_dup = File::Spec->catfile($tmp, 'forced_f8_duplicate.s26');
my ($forced_f8_rc, $forced_f8_sig, $forced_f8_stdout, $forced_f8_stderr) =
   capture_command($disas, '--mapper', 'f8', '-o', $forced_f8_dup,
      File::Spec->catfile($in, 'doubled4k.bin'));
$forced_f8_rc == 0 && $forced_f8_sig == 0
   or die "forced F8 duplicate analysis failed:\n$forced_f8_stderr";
my $forced_f8_dup_out = slurp($forced_f8_dup);
require_re($forced_f8_dup_out, qr/^; mapper: F8 \(override;/m,
   'explicit F8 layout retained over duplicate collapse');
require_re($forced_f8_dup_out,
   qr/^; duplicate analysis view: 4096 unique bytes x 2 exact physical copies; explicit layout keeps physical mapper analysis$/m,
   'explicit mapper retains duplicate provenance without collapsing banks');
require_re($forced_f8_dup_out, qr/^; physical banks: 2 x 4096 bytes$/m,
   'explicit F8 retains both physical banks');

require_re($forced_f8_dup_out,
   qr/^; hypothesis bank coverage: F8 complete required=1 explained=2 unexplained=0 bank-size=4096$/m,
   'A6 treats an exact duplicate bank as already accounted');
require_re($forced_f8_dup_out, qr/^;   bank 1: .*duplicate.*$/m,
   'A6 reports duplicate-bank evidence explicitly');

my $fill_f6_out_path = File::Spec->catfile($tmp, 'fill_bank_f6.s26');
my ($fill_f6_rc, $fill_f6_sig, $fill_f6_stdout, $fill_f6_stderr) =
   capture_command($disas, '--mapper', 'f6', '-o', $fill_f6_out_path,
      File::Spec->catfile($in, 'fill_bank_f6.bin'));
$fill_f6_rc == 0 && $fill_f6_sig == 0
   or die "forced F6 fill-bank analysis failed:\n$fill_f6_stderr";
my $fill_f6_out = slurp($fill_f6_out_path);
require_re($fill_f6_out,
   qr/^; physical bank accounting: 4 x 4096 bytes; 0 exact duplicate banks; 1 erased\/fill bank$/m,
   'erased physical bank recorded as explained content');

require_re($fill_f6_out,
   qr/^; hypothesis bank coverage: F6 complete required=3 explained=4 unexplained=0 bank-size=4096$/m,
   'A6 excludes erased fill from the meaningful-bank requirement');
require_re($fill_f6_out, qr/^;   bank 0: .*fill.*$/m,
   'A6 reports fill-bank evidence explicitly');

my $cm_out = slurp(File::Spec->catfile($out, 'cm.s26'));
require_re($cm_out, qr/^; mapper: CM \(high confidence;/m,
   'CM automatic mapper inference from SWCHA protocol and live switch');
require_re($cm_out,
   qr/^; reset\/power-on bank: 3 \(CM hardware bank 3; RAM disabled\)$/m,
   'CM power-on bank and RAM state annotation');
require_re($cm_out,
   qr/^;   CM: survives; 1 viable bank switch avoid HLT\/JAM\/KIL; 1 viable mapper-specific selector access; all 1 legal startup state strong; established mapper detector signature present$/m,
   'CM state-space records selector and switch-save evidence');
require_re($cm_out, qr/^B3_F100:\s*$/m,
   'CM startup code emitted from hardware bank 3');
require_re($cm_out, qr/^B0_F105:\s*$/m,
   'CM SWCHA bank switch follows execution into bank 0');

my $cm_masked_out = slurp(File::Spec->catfile($out, 'cm_masked.s26'));
require_re($cm_masked_out, qr/^; mapper: CM \(high confidence;/m,
   'CM inference survives a masked controller-preserving SWCHA write');
require_re($cm_masked_out, qr/^B0_F108:\s*$/m,
   'CM follows a bank switch when only the address-relevant SWCHA bits are known');

my $f8_out = slurp(File::Spec->catfile($out, 'f8.s26'));
require_re($f8_out,
   qr/^; hypothesis bank coverage: F8 complete required=2 explained=2 unexplained=0 bank-size=4096$/m,
   'A6 marks the coherent F8 hypothesis bank-complete');
require_re($f8_out,
   qr/^; hypothesis bank coverage: E0 incomplete .*unexplained=[1-9]\d* bank-size=1024$/m,
   'A6 exposes meaningful banks left unreachable by a competing mapper hypothesis');
require_re($f8_out,
   qr/^; mapper evidence: F8 selected by mapper-specific execution\/bank-completeness evidence$/m,
   'A7 selects F8 from positive mapper-specific evidence rather than the 8K size default');
require_re($f8_out,
   qr/^;   F8: survives; 1 viable mapper-specific selector access; complete bank\/constituent coverage; all 2 legal startup states strong$/m,
   'A7 counts an executed same-bank F8 hotspot as selector evidence even when it does not change the latch');
require_re($f8_out,
   qr/^;   2IN1: outcompeted; another viable hypothesis has stronger mapper-specific execution evidence$/m,
   'A7 positive F8 hotspot evidence resolves the structural F8-versus-2IN1 overlap');
require_re($f8_out, qr/^B0_F100:\s*$/m,
   'bank-qualified colliding label in bank 0');
require_re($f8_out, qr/^B1_F100:\s*$/m,
   'bank-qualified colliding label in bank 1');
die "positive F8 selector evidence was incorrectly treated as 2IN1 ambiguity\n"
   if $f8_out =~ /^; container evidence: 2IN1/m;

my $fa_out = slurp(File::Spec->catfile($out, 'fa.s26'));
require_re($fa_out, qr/^; mapper: FA \(high confidence;/m, 'FA 12K mapper inference');
require_re($fa_out, qr/^; reset\/power-on bank: 2 \(FA hardware default\)$/m,
   'FA startup bank');
require_re($fa_out, qr/^; bank 0: .*origin \$3000/m, 'FA bank 0 origin');
require_re($fa_out, qr/^; bank 1: .*origin \$5000/m, 'FA bank 1 origin');
require_re($fa_out, qr/^; bank 2: .*origin \$7000/m, 'FA bank 2 origin');
require_re($fa_out, qr/^; FA cartridge RAM: write \$1000-\$10FF, read \$1100-\$11FF; bank 2 powers up$/m,
   'FA RAM mapping annotation');
require_re($fa_out, qr/^; usage bytes: .*fa-hidden=1536\b/m,
   'FA hidden RAM-window bytes excluded from ROM analysis');
for my $case (
   ['fa_rmw_write.s26', 'FA write-port'],
   ['fa_rmw_read.s26',  'FA read-port'],
) {
   my ($name, $which) = @$case;
   my $text = slurp(File::Spec->catfile($out, $name));
   require_re($text, qr/^; mapper: FA \([^)]*1 native split-RAM RMW access\)/m,
      "$which legal RMW retained as a neutral split-RAM diagnostic");
}

my $sc_disjoint = slurp(File::Spec->catfile($out, 'f8sc_disjoint_offsets.s26'));
require_re($sc_disjoint, qr/^; mapper: F8SC\b/m,
   'F8SC semantic inference accepts disjoint established read/write offsets');
require_re($sc_disjoint,
   qr/1 SC write, 0 SC RMW accesses, 1 SC read, 0 SC paired offsets/,
   'disjoint SC aliases are diagnostic evidence without an artificial byte-pair requirement');
my $cv_doubled_out = slurp(File::Spec->catfile($out, 'cv_doubled_4k.s26'));
require_re($cv_doubled_out, qr/^; mapper: CV \(high confidence;/m,
   'doubled 2K CV storage form remains CV');
require_re($cv_doubled_out, qr/^; preservation image: CV 2K ROM duplicated byte-for-byte to 4K;/m,
   'doubled 2K CV preservation form is documented');
my $cv_saved_out = slurp(File::Spec->catfile($out, 'cv_saved_4k.s26'));
require_re($cv_saved_out, qr/^; mapper: CV \(high confidence;/m,
   '4K CV save-image storage form remains CV');
require_re($cv_saved_out, qr/^; preservation image: Stella 4K CV save form;/m,
   '4K CV saved-RAM preservation form is documented');

for my $case (
   ['cv_rmw_read.s26',  'CV read-port'],
   ['cv_rmw_write.s26', 'CV write-port'],
) {
   my ($name, $which) = @$case;
   my $text = slurp(File::Spec->catfile($out, $name));
   require_re($text, qr/^; mapper: CV \([^)]*1 native split-RAM RMW access\)/m,
      "$which legal RMW keeps CV viable and is reported diagnostically");
}

my $dpc_out = slurp(File::Spec->catfile($out, 'dpc.s26'));
require_re($dpc_out, qr/^; mapper: DPC \(high confidence;/m, 'DPC size mapper inference');
require_re($dpc_out, qr/^; DPC auxiliary data ROM: file \$2000\.\.\$27FF \(2048 bytes\)$/m,
   'DPC auxiliary data layout comment');
require_re($dpc_out, qr/^; DPC RNG table: file \$2800\.\.\$28FE \(255 bytes\)$/m,
   'DPC RNG table layout comment');
require_re($dpc_out, qr/^; ---- DPC auxiliary 2K display\/data ROM ----$/m,
   'DPC auxiliary source section');

my $wdsw_out = slurp(File::Spec->catfile($out, 'wdsw_bad_dump.s26'));
require_re($wdsw_out, qr/^; mapper: WDSW \(high confidence;/m,
   'WDSW 8195-byte mapper inference');
require_re($wdsw_out,
   qr/^; WDSW cartridge RAM: read \$1000-\$103F, write \$1040-\$107F \(64 bytes\)$/m,
   'WDSW RAM mapping annotation');
require_re($wdsw_out,
   qr/^; WDSW 8195-byte preservation form: logical 1K banks 2 and 3 are reversed in the file;/m,
   'WDSW malformed-dump correction annotation');
require_re($wdsw_out, qr/WDSW selector -> arrangement 1 \(hardware-delayed\)/,
   'WDSW TIA selector annotation');
require_re($wdsw_out,
   qr/^; ---- trailing bytes from 8195-byte WDSW preservation dump ----$/m,
   'WDSW trailing-byte preservation section');
require_re($wdsw_out, qr/^\s*\.byte \$12, \$34, \$56$/m,
   'WDSW trailing bytes preserved exactly');

my $wd_out = slurp(File::Spec->catfile($out, 'wd.s26'));
# A8 direction regression: presentation feedback must keep mapper read/write hotspot polarity.
my $wd_spec_hotspot_out = slurp(File::Spec->catfile($out, 'wd_speculative_hotspot.s26'));
require_re($wd_spec_hotspot_out,
   qr/^B0_F203:\n\s*LDA\s+\$3E/m,
   'WD nonstandard TIA read hotspot remains valid speculative mapper access');
my $wd_wrong_direction_s26 = File::Spec->catfile($tmp,
   'wd_speculative_wrong_direction.s26');
run_ok($disas, '--mapper', 'wd', '-o', $wd_wrong_direction_s26,
   $wd_wrong_direction_bin);
my $wd_spec_wrong_out = slurp($wd_wrong_direction_s26);
die "WD write to read-only mapper hotspot was incorrectly promoted\n"
   if $wd_spec_wrong_out =~ /^B0_F203:/m ||
      $wd_spec_wrong_out =~ /speculative instruction island.*\nB0_F203:/i;
require_re($wd_out, qr/^; mapper: WD \(high confidence;/m,
   'corrected 8192-byte WD mapper inference');
require_re($wd_out,
   qr/^; hypothesis viability: WD live=1 dead=0 weak=0 invalid-targets=0 invalid-bus=0 halt-paths=[1-9]\d*$/m,
   'A5 preserves both old/new WD delayed-latch continuations so one live arm keeps RESET viable');
require_re($wd_out, qr/WD selector -> arrangement 1 \(hardware-delayed\)/,
   'WD TIA selector annotation');
die "corrected WD mislabeled as WDSW preservation form\n"
   if $wd_out =~ /WDSW 8195-byte preservation form/;

for my $case (
   ['wdsw_rmw_read.s26',  'WDSW read-port'],
   ['wdsw_rmw_write.s26', 'WDSW write-port'],
) {
   my ($name, $which) = @$case;
   my $text = slurp(File::Spec->catfile($out, $name));
   require_re($text, qr/^; mapper: WDSW \([^)]*1 native split-RAM RMW access\)/m,
      "$which legal RMW retained as a neutral split-RAM diagnostic");
}

my $fc_out = slurp(File::Spec->catfile($out, 'fc.s26'));
require_re($fc_out, qr/^; mapper: FC \(high confidence;/m,
   'FC staged mapper inference');
require_re($fc_out,
   qr/^; FC switching: write low selector to \$1FF8, write high selector to \$1FF9, then access \$1FFC to commit;/m,
   'FC staged protocol annotation');
require_re($fc_out, qr/STA\s+\$1FF8\s+; FC stage low bank bits/m,
   'FC low selector instruction annotation');
require_re($fc_out, qr/STA\s+\$1FF9\s+; FC stage high bank bits/m,
   'FC high selector instruction annotation');
require_re($fc_out, qr/LDA\s+\$1FFC\s+; FC commit pending bank/m,
   'FC read commit instruction annotation');
require_re($fc_out, qr/STA\s+\$1FFC\s+; FC commit pending bank/m,
   'FC write commit instruction annotation');
require_re($fc_out, qr/^; reset\/power-on bank: 0 \(FC hardware bank 0; pending target 0\)$/m,
   'FC startup bank and pending selector');
require_re($fc_out, qr/^B6_F10E:/m,
   'FC read commit continues in staged bank 6 before old-bank JAM');
require_re($fc_out, qr/^B3_F116:/m,
   'FC write commit continues in staged bank 3 before old-bank JAM');

my $fc_commit_only_out = slurp(File::Spec->catfile($out, 'fc_commit_only_4k.s26'));
require_re($fc_commit_only_out, qr/^; mapper: unbanked 4K \(/m,
   'FC commit-only overlap does not manufacture an FC mapper');
require_re($fc_commit_only_out,
   qr/^; mapper evidence: conventional structural topology selected after evidence-free special-hardware hypotheses were eliminated$/m,
   'FC commit-only overlap keeps plain-4K presentation without treating FC as evidence');
die "FC commit-only overlap was promoted as mapper-specific evidence\n"
   if $fc_commit_only_out =~ /^;   FC: .*mapper-specific selector/m;

my $cv_uncorroborated_out = slurp(File::Spec->catfile($out, 'cv_uncorroborated_ram.s26'));
die "uncorroborated CV RAM interpretation selected CV\n"
   if $cv_uncorroborated_out =~ /^; mapper: CV\b/m;

my $e7_uncorroborated_out = slurp(File::Spec->catfile($out, 'e7_uncorroborated_ram.s26'));
die "uncorroborated E7 RAM interpretation selected E7\n"
   if $e7_uncorroborated_out =~ /^; mapper: E7\b/m;
my $gl_uncorroborated_out = slurp(File::Spec->catfile($out, 'gl_uncorroborated_ram.s26'));
die "uncorroborated GL RAM interpretation selected GL\n"
   if $gl_uncorroborated_out =~ /^; mapper: GL\b/m;
my $uasw_uncorroborated_out = slurp(File::Spec->catfile($out, 'uasw_uncorroborated_coverage.s26'));
die "uncorroborated broad UASW coverage selected UASW\n"
   if $uasw_uncorroborated_out =~ /^; mapper: UASW\b/m;
my $fe_uncorroborated_out = slurp(File::Spec->catfile($out, 'fe_uncorroborated_jsr.s26'));
die "ordinary JSR target-high byte self-proved FE\n"
   if $fe_uncorroborated_out =~ /^; mapper: FE\b/m;
my $zerofa0_detector_prior_out =
   slurp(File::Spec->catfile($out, 'zerofa0_detector_prior.s26'));
require_re($zerofa0_detector_prior_out, qr/^; mapper: 0FA0 \(high confidence;/m,
   'established 0FA0 raw signature corroborates broad-decoder execution');
require_re($zerofa0_detector_prior_out,
   qr/^; mapper evidence: 0FA0 selected by established static detector prior after execution tied$/m,
   '0FA0 detector prior breaks the F8 complete-coverage tie');
require_re($zerofa0_detector_prior_out,
   qr/^;   F8: outcompeted; lost only after execution evidence tied and a stronger static\/signature prior remained$/m,
   'generic F8 coverage cannot outvote an established 0FA0 signature');
my $m0840_detector_prior_out =
   slurp(File::Spec->catfile($out, 'm0840_detector_prior.s26'));
require_re($m0840_detector_prior_out, qr/^; mapper: 0840 \(high confidence;/m,
   'established 0840 raw signature corroborates broad-decoder execution');
require_re($m0840_detector_prior_out,
   qr/^; mapper evidence: 0840 selected by established static detector prior after execution tied$/m,
   '0840 detector prior breaks the F8 complete-coverage tie');
require_re($cv_uncorroborated_out,
   qr/^;   CV: outcompeted; .*direction-correct cartridge-RAM access.*not independently family-establishing/m,
   'CV hypothetical RAM traffic remains visible diagnostically');
die "uncorroborated CV RAM traffic was promoted as decisive A7 evidence\n"
   if $cv_uncorroborated_out =~ /^; mapper evidence: CV selected/m;

my $unsupported_cdf_out = slurp(File::Spec->catfile($out, 'unsupported_cdf.s26'));
require_re($unsupported_cdf_out, qr/^; mapper: unknown\/raw \(unknown confidence;/m,
   'recognized unsupported CDF-family image uses exact raw presentation');
require_re($unsupported_cdf_out,
   qr/^; mapper evidence: recognized unsupported CDF\/CDFJ-family fingerprint; preserving exact bytes as unknown\/raw pending CDF-family support$/m,
   'CDF-family quarantine is explicit rather than a fake F4 inference');
die "unsupported CDF-family fixture was mislabeled as F4\n"
   if $unsupported_cdf_out =~ /^; mapper: F4/m;

my $unsupported_dpcp_out = slurp(File::Spec->catfile($out, 'unsupported_dpcp.s26'));
require_re($unsupported_dpcp_out, qr/^; mapper: unknown\/raw \(unknown confidence;/m,
   'recognized unsupported DPC+ image uses exact raw presentation');
require_re($unsupported_dpcp_out,
   qr/^; mapper evidence: recognized unsupported DPC\+ fingerprint; preserving exact bytes as unknown\/raw pending DPC\+ support$/m,
   'DPC+ quarantine is explicit rather than a fake F4 inference');
die "unsupported DPC+ fixture was mislabeled as F4\n"
   if $unsupported_dpcp_out =~ /^; mapper: F4/m;

my $detector_conflict_out = slurp(File::Spec->catfile($out, 'detector_conflict_raw.s26'));
my $threee_vs_f4_coverage_out =
   slurp(File::Spec->catfile($out, 'threee_vs_f4_coverage.s26'));
require_re($threee_vs_f4_coverage_out, qr/^; mapper: 3E \(high confidence;/m,
   'established 3E protocol fingerprint outranks generic F4 union coverage');
require_re($threee_vs_f4_coverage_out,
   qr/^; mapper evidence: 3E selected by established static detector prior after execution tied|^; mapper evidence: 3E selected by mapper-specific execution\/bank-completeness evidence|^; mapper evidence: 3E selected by established protocol signature/m,
   '3E protocol fingerprint supplies independent family evidence');
require_re($detector_conflict_out, qr/^; mapper: unknown\/raw \(unknown confidence;/m,
   'contradictory detector evidence blocks unsupported F4 last-survivor promotion');
require_re($detector_conflict_out,
   qr/^; mapper evidence: sole execution-viable hypothesis has no independent mapper evidence while a contradicted alternative has an established family signature; using exact unknown\/raw presentation$/m,
   'A7 reports the execution-vs-detector conflict explicitly');
require_re($detector_conflict_out,
   qr/^;   3E: contradicted; .*established mapper detector signature is present but does not override the contradiction$/m,
   '3E static signature remains diagnostic evidence without overruling A5');
die "detector conflict incorrectly promoted the weak F4 survivor\n"
   if $detector_conflict_out =~ /^; mapper: F4/m;

my $vector_interior_out = slurp(File::Spec->catfile($out, 'vector_interior.s26'));
require_re($vector_interior_out,
   qr/^L_FFFE:\n\s*\.word\s+L_FFFE\s*\+\s*1\s*; IRQ\/BRK vector$/m,
   'vector target into emitted vector word uses container-relative label');
die "vector interior emitted an unresolved standalone L_FFFF reference\n"
   if $vector_interior_out =~ /\.word\s+L_FFFF\b/;

my $vector_exec_out = slurp(File::Spec->catfile($out, 'vector_exec.s26'));
require_re($vector_exec_out,
   qr/^\s*; NMI vector = \$604A; vector bytes also participate in executable code$/m,
   'executable vector bytes force split vector spelling');
require_re($vector_exec_out,
   qr/^L_FFFA:\n\s*; NMI vector = \$604A; vector bytes also participate in executable code\n\s*LSR\s+A$/m,
   'vector low byte remains executable LSR');
require_re($vector_exec_out, qr/^L_FFFB:\n\s*RTS$/m,
   'vector high byte remains executable RTS entry');
require_re($vector_exec_out, qr/JSR\s+L_FFFB\b/,
   'call to executable vector high byte resolves to emitted label');

my $branches = slurp(File::Spec->catfile($out, 'branches.s26'));
my @same = ($branches =~ /\b(?:BPL|BMI|BVC|BVS|BCC|BCS|BNE|BEQ)\.same\b/g);
my @cross = ($branches =~ /\b(?:BPL|BMI|BVC|BVS|BCC|BCS|BNE|BEQ)\.cross\b/g);
die "expected 8 same-page branches, got " . scalar(@same) . "\n" if @same != 8;
die "expected 8 cross-page branches, got " . scalar(@cross) . "\n" if @cross != 8;
for my $mn (qw(BPL BMI BVC BVS BCC BCS BNE BEQ)) {
   require_re($branches, qr/\b\Q$mn\E\.same\b/, "$mn same-page annotation");
   require_re($branches, qr/\b\Q$mn\E\.cross\b/, "$mn cross-page annotation");
}

my $branch_wrap_out = slurp(File::Spec->catfile($out, 'branch_wrap_ffff.s26'));
require_re($branch_wrap_out, qr/\bBPL\.cross\s+\$0012\b/,
   '16-bit wrapped relative branch retained as short cross-page branch');

my $bits = slurp(File::Spec->catfile($out, 'bit_skip.s26'));
require_re($bits, qr/\.byte\s+\$2C/i, 'BIT-skip raw prefix');
require_re($bits, qr/LDX\s+#\$02/i, 'BIT-skip alternate instruction');
require_re($bits, qr/overlap/i, 'overlap annotation');

my $generic_overlap = slurp(File::Spec->catfile($out, 'generic_overlap.s26'));
require_re($generic_overlap, qr/\.byte\s+\$AD/i, 'generic overlap raw outer opcode');
require_re($generic_overlap, qr/LDA\s+#\$42/i, 'generic overlap inner instruction');
require_re($generic_overlap, qr/overlap/i, 'generic overlap annotation');

my $foreign_origin = slurp(File::Spec->catfile($out, 'origin_d000.s26'));
require_re($foreign_origin, qr/^; bank 0: .* origin \$D000\b/m, 'foreign unbanked origin inference');
my $jmp_origin_out = slurp(File::Spec->catfile($out, 'jmp_origin_f8.s26'));
require_re($jmp_origin_out, qr/^; bank 0: .* origin \$D000\b/m,
   'bank 0 JMP-only origin inference');
require_re($jmp_origin_out, qr/^; bank 1: .* origin \$F000\b/m,
   'bank 1 origin inference with RESET path');

my $code_data = slurp(File::Spec->catfile($out, 'code_as_data.s26'));
require_re($code_data, qr/operand byte also read as data/i, 'code-as-data operand annotation');
require_re($code_data, qr/LDA\s+L_F100\s*\+\s*1\b/, 'code-as-data interior alias');

# Code/data overlap comments identify the exact instruction byte(s) carrying
# the data role. Exercise every possible overlap mask: 2^2 masks for the
# two-byte LDA and 2^3 masks for the three-byte JSR, including the zero masks
# which must emit no code/data annotation. Repeated one-byte --data hints make
# noncontiguous masks deterministic without changing the primary code form.
my @code_data_masks = (
   {
      name => '2-byte',
      addr => 0xF100,
      width => 2,
      inst => qr/LDA\s+#\$42/,
      comments => [
         undef,
         'opcode byte also read as data',
         'operand byte also read as data',
         'opcode + operand byte also read as data',
      ],
   },
   {
      name => '3-byte',
      addr => 0xF102,
      width => 3,
      inst => qr/JSR\s+L_F108/,
      comments => [
         undef,
         'opcode byte also read as data',
         'low operand byte also read as data',
         'opcode + low operand byte also read as data',
         'high operand byte also read as data',
         'opcode + high operand byte also read as data',
         'operand bytes also read as data',
         'opcode + operand bytes also read as data',
      ],
   },
);
for my $spec (@code_data_masks) {
   my $limit = 1 << $spec->{width};
   for my $mask (0 .. $limit - 1) {
      my @args = ($disas, '--mapper', '4k');
      for my $bit (0 .. $spec->{width} - 1) {
         next unless $mask & (1 << $bit);
         my $addr = $spec->{addr} + $bit;
         my $range = sprintf('0:0x%04X-0x%04X', $addr, $addr);
         push @args, '--data', $range;
      }
      my $path = File::Spec->catfile($tmp,
         sprintf('code-data-%s-mask-%u.s26', $spec->{name}, $mask));
      push @args, '-o', $path, File::Spec->catfile($in, 'code_data_masks.bin');
      run_ok(@args);

      my $text = slurp($path);
      my $inst = $spec->{inst};
      my ($line) = grep { /$inst/ } split /\n/, $text;
      die sprintf("missing %s instruction for code/data mask %u\n",
         $spec->{name}, $mask) unless defined $line;
      my $want = $spec->{comments}->[$mask];
      if (defined $want) {
         die sprintf("wrong %s code/data annotation for mask %u: %s\n",
            $spec->{name}, $mask, $line)
            unless index(lc($line), lc("; $want")) >= 0;
      }
      else {
         die sprintf("unexpected %s code/data annotation for zero mask: %s\n",
            $spec->{name}, $line)
            if $line =~ /also read as data/i;
      }
   }
}

my $known_indirect = slurp(File::Spec->catfile($out, 'known_indirect_data.s26'));
require_re($known_indirect,
   qr/^; usage bytes: .*data-read=[1-9]\d* .*possible=0 .*unclassified=[1-9]\d*$/m,
   'resolved indirect-read usage accounting');
require_re($known_indirect, qr/ROM bytes not classified by discovered code\/data references/i,
   'unclassified ROM annotation');


my $pointer_table_out = slurp(File::Spec->catfile($out, 'pointer_table.s26'));
require_re($pointer_table_out, qr/probable little-endian ROM pointer table/i,
   'pointer-table annotation');
require_re($pointer_table_out,
   qr/\.word\s+L_F340\s*\n\s*\.word\s+L_F350\s*\n\s*\.word\s+L_F360/m,
   'symbolic pointer-table words');
require_re($pointer_table_out, qr/(?:definite|possible) ROM-data target/i,
   'ROM-data target annotation');

my $shifted_pointer_out = slurp(File::Spec->catfile($out, 'shifted_pointer_boundary.s26'));
require_re($shifted_pointer_out, qr/^L_F300:\s*$/m,
   'interior indexed-data label survives table presentation');
die "shifted possible-data bytes falsely rendered as pointer table\n"
   if $shifted_pointer_out =~ /probable little-endian ROM pointer table/i;

my $color_table_out = slurp(File::Spec->catfile($out, 'color_table.s26'));
require_re($color_table_out, qr/probable TIA color table .*COLU\*/i,
   'color-table annotation');
require_re($color_table_out, qr/\.byte\s+\$84,\s*\$46.*?\.byte\s+\$C8/is,
   'color-table byte preservation across interior label');
require_re($color_table_out, qr/^L_F382:\s*$/m,
   'color-table interior label preserved');

my $parallel_sprite_color_out = slurp(
   File::Spec->catfile($out, 'parallel_sprite_color.s26'));
require_re($parallel_sprite_color_out,
   qr/; probable 8x8 sprite\n\s*; parallel 8-row COLUP0 color table at L_F220/m,
   'parallel sprite annotation names corresponding COLUP0 row table');
require_re($parallel_sprite_color_out,
   qr/; probable TIA color table \(proven COLU\* data flow\)\n\s*; parallel 8-row COLUP0 colors for sprite L_F200/m,
   'parallel color annotation names corresponding sprite');

for my $unpaired (qw(parallel_wrong_player.s26 parallel_separate_loops.s26
                     parallel_ambiguous_colors.s26)) {
   my $text = slurp(File::Spec->catfile($out, $unpaired));
   require_re($text, qr/probable 8x8 sprite/i,
      "$unpaired retains independent sprite inference");
   require_re($text, qr/probable TIA color table/i,
      "$unpaired retains independent color-table inference");
   die "$unpaired falsely associated independent sprite/color tables\n"
      if $text =~ /parallel 8-row COLUP[01]/i;
}

my $sprite_out = slurp(File::Spec->catfile($out, 'sprite_rows.s26'));
my @sprite_rows = ($sprite_out =~ /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected 8 visual sprite rows, got " . scalar(@sprite_rows) . "\n"
   if @sprite_rows != 8;
require_re($sprite_out, qr/\.byte\s+%00111100\s+;\s+\.\.XXXX\.\./,
   'sprite binary plus visual row');
require_re($sprite_out, qr/^\s*; probable 8x8 sprite\s*$/m,
   'G5 exact 8x8 sprite annotation');

require_re($sprite_out,
   qr/\.byte\s+%00111100\s+;\s+\.\.XXXX\.\.\s+sprite data -> GRP0/,
   'sprite sink classification on ordinary GRP0 rows');


my $sprite16_out = slurp(File::Spec->catfile($out, 'sprite16_rows.s26'));
my @sprite16_rows = ($sprite16_out =~ /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected exactly 16 loop-proven sprite rows, got " . scalar(@sprite16_rows) . "\n"
   if @sprite16_rows != 16;
require_re($sprite16_out, qr/^\s*; probable 8x16 sprite\s*$/m,
   'G5 exact 8x16 sprite annotation');

my $sprite_limit_out = slurp(File::Spec->catfile($out, 'sprite_limit_rows.s26'));
my @sprite_limit_rows = ($sprite_limit_out =~ /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected exactly 12 compare-limited sprite rows, got " . scalar(@sprite_limit_rows) . "\n"
   if @sprite_limit_rows != 12;
require_re($sprite_limit_out, qr/^\s*; probable 8x12 sprite\s*$/m,
   'G5 compare-limited sprite annotation');

my $sprite_buffer_copy_out = slurp(File::Spec->catfile($out, 'sprite_buffer_copy.s26'));
my @sprite_buffer_copy_rows = ($sprite_buffer_copy_out =~ /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected exactly 16 direct+buffer-copy sprite rows, got " . scalar(@sprite_buffer_copy_rows) . "\n"
   if @sprite_buffer_copy_rows != 16;
my @sprite_buffer_notes = ($sprite_buffer_copy_out =~
   /^\s*; probable 8x8 sprite\s*$/mg);
die "expected two separately proven 8-row staged-buffer sprite spans, got " .
    scalar(@sprite_buffer_notes) . "\n"
   if @sprite_buffer_notes != 2;

my $g5_overlap_out = slurp(File::Spec->catfile($out, 'g5_code_sprite_overlap.s26'));
require_re($g5_overlap_out,
   qr/; probable 8x8 sprite\n(?:\s*;[^\n]*\n)*L_F200:\n\s*LDA\s+#\$42/m,
   'G5 sprite annotation preserves overlapping code representation');
require_re($g5_overlap_out, qr/(?:opcode|operand).*also read as data/i,
   'G5 sprite/code overlap keeps code-as-data annotation');
die "G5 overlap sprite was rewritten as bitmap rows instead of code\n"
   if $g5_overlap_out =~ /^L_F200:\s*\n(?:\s*;[^\n]*\n)*\s*\.byte\s+%[01]{8}/m;

my $not_sprite_out = slurp(File::Spec->catfile($out, 'not_sprite.s26'));
die "non-graphics table was rendered as sprite rows\n"
   if $not_sprite_out =~ /^\s*\.byte\s+%[01]{8}\s+;/m;
my $graphics_mask_out = slurp(File::Spec->catfile($out, 'graphics_mask.s26'));
my @mask_rows = ($graphics_mask_out =~ /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected 8 transformed playfield rows, got " . scalar(@mask_rows) . "\n"
   if @mask_rows != 8;
require_re($graphics_mask_out, qr/\.byte\s+%11110000\s+;\s+XXXX\.\.\.\./,
   'ALU-transformed PF graphics provenance');
die "playfield graphics were mislabeled as a sprite\n"
   if $graphics_mask_out =~ /probable 8x\d+ sprite/i;

require_re($graphics_mask_out,
   qr/\.byte\s+%11110000\s+;\s+XXXX\.\.\.\.\s+playfield data -> PF0\/PF1\/PF2/,
   'playfield sink classification on graphics bytes');

my $composite_sprite_out = slurp(
   File::Spec->catfile($out, 'composite_sprite.s26'));
require_re($composite_sprite_out,
   qr/probable 48x16 composite sprite assembled from 6 adjacent 8x16 GRP strips/i,
   'six-strip composite sprite annotation');
require_re($composite_sprite_out,
   qr/strip bases:\s+L_F350\s+L_F360\s+L_F370\s+L_F380\s+L_F390\s+L_F3A0/i,
   'composite strip-base list');
require_re($composite_sprite_out,
   qr/source rows inverted because the renderer counts Y down/i,
   'composite display-order inversion annotation');
require_re($composite_sprite_out,
   qr/^\s*; \|X\.\.\.\.\.\.\.\.X\.\.\.\.\.\.\.\.X\.\.\.\.\.\.\.\.X\.\.\.\.\.\.\.\.X\.\.\.\.\.\.\.\.X\.\.\|$/m,
   'composite full-width first preview row');
require_re($composite_sprite_out,
   qr/\.byte\s+%10000000\s+;\s+X\.\.\.\.\.\.\.\s+sprite data -> GRP0/,
   'sprite sink classification on composite strip bytes');

my $graphics_stx_out = slurp(File::Spec->catfile($out, 'graphics_stx.s26'));
my @stx_rows = ($graphics_stx_out =~ /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected 8 STX-fed graphics rows, got " . scalar(@stx_rows) . "\n"
   if @stx_rows != 8;
require_re($graphics_stx_out, qr/\.byte\s+%11111111\s+;\s+XXXXXXXX/,
   'X-register graphics provenance');

my $graphics_transfer_out = slurp(File::Spec->catfile($out, 'graphics_transfer.s26'));
my @transfer_rows = ($graphics_transfer_out =~ /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected 8 transferred graphics rows, got " . scalar(@transfer_rows) . "\n"
   if @transfer_rows != 8;
require_re($graphics_transfer_out, qr/\.byte\s+%10000001\s+;\s+X\.\.\.\.\.\.X/,
   'register-transfer graphics provenance');

my $graphics_sty_out = slurp(File::Spec->catfile($out, 'graphics_sty.s26'));
my @sty_rows = ($graphics_sty_out =~ /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected 8 STY-fed graphics rows, got " . scalar(@sty_rows) . "\n"
   if @sty_rows != 8;
require_re($graphics_sty_out, qr/\.byte\s+%01111110\s+;\s+\.XXXXXX\./,
   'Y-register graphics provenance');

my $font_out = slurp(File::Spec->catfile($out, 'font_rows.s26'));
my @font_visual = ($font_out =~ /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected 16 visual font rows, got " . scalar(@font_visual) . "\n"
   if @font_visual != 16;
require_re($font_out, qr/\.byte\s+%00111100\s+;\s+\.\.XXXX\.\./,
   'runtime-indexed font-table rendering');

my $pointer_frames_out = slurp(File::Spec->catfile($out, 'pointer_frames.s26'));
my @pointer_frame_rows = ($pointer_frames_out =~ /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected 24 visual rows from dynamic low-byte pointer table, got " . scalar(@pointer_frame_rows) . "\n"
   if @pointer_frame_rows != 24;
require_re($pointer_frames_out, qr/^L_F280:\s*$/m, 'first inferred animation-frame label');
require_re($pointer_frames_out, qr/^L_F288:\s*$/m, 'second inferred animation-frame label');
require_re($pointer_frames_out, qr/^L_F290:\s*$/m, 'third inferred animation-frame label');


my $g4_selector_family_out = slurp(
   File::Spec->catfile($out, 'g4_selector_family.s26'));
my @g4_family_rows = ($g4_selector_family_out =~ /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected exactly 64 selector-expanded 16-row sprite rows, got " .
    scalar(@g4_family_rows) . "\n"
   if @g4_family_rows != 64;
my @g4_sprite_notes = ($g4_selector_family_out =~
   /^\s*; probable 8x16 sprite\s*$/mg);
die "expected four G4 family sprite annotations, got " .
    scalar(@g4_sprite_notes) . "\n"
   if @g4_sprite_notes != 4;
for my $addr (qw(F280 F2A0 F2C0 F2E0)) {
   require_re($g4_selector_family_out, qr/^L_${addr}:\s*$/m,
      "G4 selector family labels proven target $addr");
}
for my $addr (qw(F290 F2B0 F2D0 F2F0)) {
   die "G4 overread selector table and promoted unselected target $addr\n"
      if $g4_selector_family_out =~ /^L_${addr}:\n(?:\s*;[^\n]*\n)*\s*\.byte\s+%[01]{8}/m;
}

my $g5_joined_pointer_family_out = slurp(
   File::Spec->catfile($out, 'g5_joined_pointer_family.s26'));
my @g5_joined_notes = ($g5_joined_pointer_family_out =~
   /^\s*; probable 8x8 sprite\s*$/mg);
die "expected ten joined-pointer sprite annotations, got " .
    scalar(@g5_joined_notes) . "\n"
   if @g5_joined_notes != 10;
for my $addr (map { sprintf('F4%02X', 0x10 * $_) } 0 .. 9) {
   require_re($g5_joined_pointer_family_out, qr/^L_${addr}:\s*$/m,
      "G5 joined-pointer family target $addr");
}
for my $addr (qw(F4A0 F4B0)) {
   die "G5 finite pointer family escaped into unselected target $addr\n"
      if $g5_joined_pointer_family_out =~
         /probable 8x8 sprite\n(?:\s*;[^\n]*\n)*L_${addr}:/m;
}

my $structural_font_out = slurp(File::Spec->catfile($out, 'structural_font.s26'));
my @structural_font_rows = ($structural_font_out =~ /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected 64 structural-font visual rows, got " . scalar(@structural_font_rows) . "\n"
   if @structural_font_rows != 64;
require_re($structural_font_out, qr/probable 8x8 font\/graphics table/i,
   'structural font annotation');
die "appearance-only structural font was mislabeled as a sprite\n"
   if $structural_font_out =~ /probable 8x\d+ sprite/i;
require_re($structural_font_out, qr/\.byte\s+%00111100\s+;\s+\.\.XXXX\.\./,
   'structural font first glyph row not swallowed by raw run');
my @structural_font_gaps = ($structural_font_out =~
   /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}\s*\n\n(?=\s*\.byte\s+%)/mg);
die "expected seven blank separators between eight structural-font glyphs, got " .
    scalar(@structural_font_gaps) . "\n"
   if @structural_font_gaps != 7;

my $structural_font_overlap_out = slurp(
   File::Spec->catfile($out, 'structural_font_overlap.s26'));
my @structural_font_overlap_rows = ($structural_font_overlap_out =~
   /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*$/mg);
die "expected 80 overlap-extended structural-font visual rows, got " .
    scalar(@structural_font_overlap_rows) . "\n"
   if @structural_font_overlap_rows != 80;
require_re($structural_font_overlap_out, qr/probable 8x8 font\/graphics table/i,
   'overlap-extended structural font annotation');
my @structural_font_overlap_gaps = ($structural_font_overlap_out =~
   /^\s*\.byte\s+%[01]{8}\s+;\s+[.X]{8}(?:\s+(?:sprite|playfield|display) data -> [^\n]+)?\s*\n\n(?=\s*\.byte\s+%)/mg);
die "expected nine blank separators between ten overlap-extended font glyphs, got " .
    scalar(@structural_font_overlap_gaps) . "\n"
   if @structural_font_overlap_gaps != 9;

for my $non_graphics_name ('random_table.s26', 'compressed_table.s26') {
   my $text = slurp(File::Spec->catfile($out, $non_graphics_name));
   die "$non_graphics_name was overclassified as graphics\n"
      if $text =~ /^\s*\.byte\s+%[01]{8}\s+;/m;
}
my $dynamic_exit_out = slurp(File::Spec->catfile($out, 'dynamic_exit.s26'));
require_re($dynamic_exit_out, qr/JMP\.a\s+\$0080.*control transfer leaves statically decoded cartridge ROM/i,
   'dynamic control exit annotation');

my $hardware = slurp(File::Spec->catfile($out, 'hardware.s26'));
require_re($hardware, qr/STA\s+COLUBK\b/, 'canonical TIA symbol without redundant zero-page suffix');
die "canonical zero-page TIA access retained redundant .z suffix\n"
   if $hardware =~ /STA\.z\s+COLUBK\b/;
die "$40-page TIA mirror unexpectedly emitted MIRROR_* aliases\n"
   if $hardware =~ /^MIRROR_/m;
require_re($hardware, qr/STA\s+COLUBK\s*\+\s*\$40\b/, '$40-page direct TIA mirror expression');
require_re($hardware, qr/STA\s+NUSIZ0\s*\+\s*\$40,X\b/, '$40-page indexed TIA mirror expression');
require_re($hardware, qr/STA\.ax\s+NUSIZ0\s*\+\s*\$40,X\b/, '$40-page indexed wide TIA mirror preserves addressing mode');
require_re($hardware, qr/COLUBK\s*\+\s*\$0100.*mirror of COLUBK/i, 'other TIA mirror comment');
require_re($hardware, qr/INPT4\s*\+\s*\$0300.*mirror of INPT4/i, 'TIA read mirror comment');
require_re($hardware, qr/SWCHA\s*\+\s*\$0100.*mirror of SWCHA/i, 'RIOT read mirror comment');
require_re($hardware, qr/TIM64T\s*\+\s*\$0100.*mirror of TIM64T/i, 'RIOT write mirror comment');
require_re($hardware, qr/TIA read-modify-write: reads CXM0P .*mirrored operand \$0130/i,
   'TIA RMW mirror annotation');
require_re($hardware, qr/RIOT read-modify-write: reads SWCHA .*writes SWCHA .*mirrored operand \$0380/i,
   'RIOT RMW mirror annotation');

my $mode_relax_out = slurp(File::Spec->catfile($out, 'mode_relaxation.s26'));
require_re($mode_relax_out, qr/STA\s+\$80,X\b/,
   'redundant zero-page-X suffix omitted');
die "zero-page-X instruction retained redundant .zx suffix\n"
   if $mode_relax_out =~ /STA\.zx\s+\$80,X\b/;
require_re($mode_relax_out, qr/STA\.ax\s+\$0080,X\b/,
   'low absolute-X operand keeps .ax to prevent relaxation');
require_re($mode_relax_out, qr/LDA\s+\$80\b/,
   'redundant zero-page suffix omitted');
die "zero-page instruction retained redundant .z suffix\n"
   if $mode_relax_out =~ /LDA\.z\s+\$80\b/;
require_re($mode_relax_out, qr/LDA\.a\s+\$0080\b/,
   'low absolute operand keeps .a to prevent relaxation');

# A8 gap-filler regression: genuinely detached code remains speculative after selected execution feedback.
my $spec_island = slurp(File::Spec->catfile($out, 'speculative_island.s26'));
require_re($spec_island,
   qr/speculative instruction island validated by negative-evidence barrier/i,
   'speculative island annotation');
require_re($spec_island, qr/^L_F203:\n\s*LDA\s+#\$42\n\s*TAX\n\s*TAY\n\s*INX\n\s*DEX\n\s*INY\n\s*DEY\n\s*RTS$/m,
   'credible safe routine after three-start barrier promoted');
require_re($spec_island,
   qr/^; speculative analysis: rejected-starts=[1-9]\d* barriers=[1-9]\d* islands=[1-9]\d* fixed-point-states=[1-9]\d* state-merges=\d+ inconclusive=0$/m,
   'speculative analysis usage summary');


my $spec_banked = slurp(File::Spec->catfile($out, 'speculative_banked_island.s26'));
require_re($spec_banked, qr/^; mapper: unknown\/raw \(/m,
   'banked speculative-island inference remains raw when execution cannot distinguish F8 from 2IN1');
require_re($spec_banked,
   qr/^; mapper hypothesis comparison: 13 tested, 2 remain after execution\/signature comparison$/m,
   'speculative selector traffic does not rank otherwise equivalent F8 and 2IN1 hypotheses');
require_re($spec_banked,
   qr/^; mapper evidence: 2 hypotheses remain genuinely ambiguous; using exact unknown\/raw presentation \(no size\/default tie-break\)$/m,
   'ambiguous mapper header refuses the former F8 size/default tie-break');
require_re($spec_banked,
   qr/^;   F8: survives; complete bank\/constituent coverage; all 2 legal startup states strong$/m,
   'ambiguous mapper header records surviving F8 execution without inventing selector evidence');
require_re($spec_banked,
   qr/^;   2IN1: survives; complete bank\/constituent coverage; all 2 legal startup states strong$/m,
   'ambiguous mapper header records the equally viable 2IN1 interpretation');
require_re($spec_banked,
   qr/^; mapper: unknown\/raw \(unknown confidence; 0 decoded hotspot accesses,/m,
   'speculative F8 hotspot does not become mapper evidence');

my $spec_banked_forced_path = File::Spec->catfile($tmp, 'speculative_banked_island_f8.s26');
run_ok($disas, '--mapper', 'f8', '-o', $spec_banked_forced_path,
   File::Spec->catfile($in, 'speculative_banked_island.bin'));
my $spec_banked_forced = slurp($spec_banked_forced_path);
require_re($spec_banked_forced,
   qr/speculative instruction island validated by negative-evidence barrier\nB0_F203:\n\s*LDA\s+\$1FF9/m,
   'forced-F8 presentation allows the speculative island to end its physical-bank line at a selector');
require_re($spec_banked_forced, qr/^B1_F206:\n\s*LDA\s+#\$42/m,
   'forced-F8 speculative execution resumes in the bank selected by the hotspot');

my $spec_inference_out = slurp(File::Spec->catfile($out,
   'speculative_inference_quarantine.s26'));
require_re($spec_inference_out,
   qr/^; video: unknown \(unknown confidence\)$/m,
   'speculative timer traffic excluded from video inference');
require_re($spec_inference_out,
   qr/^; controller port 0: unused or unknown \(low confidence\)$/m,
   'speculative keypad traffic excluded from controller inference');
require_re($spec_inference_out,
   qr/^; usage bytes: established-code=1 speculative-code=[1-9]\d* /m,
   'usage report separates established and speculative code');
require_re($spec_inference_out,
   qr/speculative instruction island validated by negative-evidence barrier\nL_F203:/m,
   'quarantined speculative code remains available for presentation');

my $spec_sc_freeze_out = slurp(File::Spec->catfile($out,
   'speculative_sc_hardware_freeze.s26'));
require_re($spec_sc_freeze_out, qr/^; mapper: unknown\/raw \(/m,
   'speculative SC-looking traffic cannot resolve the otherwise ambiguous F8\/2IN1 mapper choice');
require_re($spec_sc_freeze_out,
   qr/^; mapper: unknown\/raw \(unknown confidence; 0 decoded hotspot accesses, 0 SC writes, 0 SC RMW accesses, 0 SC reads,/m,
   'speculative SC accesses do not become automatic hardware evidence');

my $spec_sc_freeze_forced_path = File::Spec->catfile($tmp,
   'speculative_sc_hardware_freeze_f8.s26');
run_ok($disas, '--mapper', 'f8', '-o', $spec_sc_freeze_forced_path,
   File::Spec->catfile($in, 'speculative_sc_hardware_freeze.bin'));
my $spec_sc_freeze_forced = slurp($spec_sc_freeze_forced_path);
require_re($spec_sc_freeze_forced,
   qr/^; mapper: F8 \(override; 0 decoded hotspot accesses, 0 SC writes, 0 SC RMW accesses, 0 SC reads,/m,
   'forced-F8 run keeps speculative SC accesses out of hardware evidence');
die "plain-F8 speculative SC store was promoted without a write sink\n"
   if $spec_sc_freeze_forced =~ /^B0_F203:/m ||
      $spec_sc_freeze_forced =~ /speculative instruction island.*\nB0_F203:/i;

my $spec_plain_rom_write = slurp(File::Spec->catfile($out,
   'speculative_plain_rom_write.s26'));
die "plain-ROM speculative store was promoted\n"
   if $spec_plain_rom_write =~ /^L_F203:/m ||
      $spec_plain_rom_write =~ /speculative instruction island.*\nL_F203:/i;

my $spec_riot_ram_write = slurp(File::Spec->catfile($out,
   'speculative_riot_ram_write.s26'));
require_re($spec_riot_ram_write, qr/^L_F203:\n\s*LDA\s+#\$42\n\s*STA\s+\$80/m,
   'RIOT RAM store remains a valid speculative write sink');

my $forced_sc_write_s26 = File::Spec->catfile($tmp, 'speculative_sc_write_forced.s26');
run_ok($disas, '--mapper', 'f8sc', '-o', $forced_sc_write_s26,
   File::Spec->catfile($in, 'speculative_sc_write.bin'));
my $forced_sc_write = slurp($forced_sc_write_s26);
require_re($forced_sc_write,
   qr/^B0_F203:\n\s*LDA\s+#\$42\n\s*STA\s+\$1000/m,
   'forced F8SC RAM write port remains a valid speculative write sink');

my $spec_jam = slurp(File::Spec->catfile($out, 'speculative_jam_reject.s26'));
die "JAM-reaching speculative candidate was promoted\n"
   if $spec_jam =~ /^L_F203:/m ||
      $spec_jam =~ /speculative instruction island.*\nL_F203:/i;

my $spec_tia_branch = slurp(File::Spec->catfile($out, 'speculative_tia_branch_reject.s26'));
require_re($spec_tia_branch, qr/^L_FFD3:\n\s*JSR\s+\$3020\n\s*BMI\.cross\s+\$0018/m,
   'one impossible TIA branch edge does not kill viable fallthrough');

my $spec_fixed_point = slurp(File::Spec->catfile($out, 'speculative_fixed_point.s26'));
require_re($spec_fixed_point, qr/^L_F203:\n\s*LDA\s+\$80\n\s*BNE\.same/m,
   'state-keyed speculative fixed point promotes many-diamond candidate');
require_re($spec_fixed_point,
   qr/^; speculative analysis: .*fixed-point-states=[1-9]\d* state-merges=[1-9]\d* inconclusive=0$/m,
   'speculative fixed point records widening/requeue convergence');
die "obsolete speculative cap diagnostics survived item 35\n"
   if $spec_fixed_point =~ /capped-walks|promotion-capped/;

my $spec_dead_jam = slurp(File::Spec->catfile($out, 'speculative_dead_jam.s26'));
require_re($spec_dead_jam, qr/^L_F203:\n\s*SEC\n\s*BCC\.same\s+/m,
   'abstract carry fact keeps impossible JAM arm from rejecting island');

my $spec_dead_zero = slurp(File::Spec->catfile($out, 'speculative_dead_zero_jam.s26'));
require_re($spec_dead_zero, qr/^L_F203:\n\s*LDA\s+#\$00\n\s*BNE\.same\s+/m,
   'known zero flag keeps impossible BNE-to-JAM arm from rejecting island');

my $spec_one_jam = slurp(File::Spec->catfile($out, 'speculative_one_jam_arm.s26'));
require_re($spec_one_jam, qr/^L_F203:\n\s*LDA\s+\$80\n\s*BNE\.same/m,
   'unknown branch survives when one JAM arm has a viable alternative');

my $spec_all_jam = slurp(File::Spec->catfile($out, 'speculative_all_jam_arms.s26'));
die "all-JAM speculative branch was promoted\n"
   if $spec_all_jam =~ /^L_F203:/m ||
      $spec_all_jam =~ /speculative instruction island.*\nL_F203:/i;

my $spec_bad_jmp = slurp(File::Spec->catfile($out, 'speculative_bad_jmp.s26'));
die "JMP to non-executable hardware space was promoted\n"
   if $spec_bad_jmp =~ /^L_F203:/m ||
      $spec_bad_jmp =~ /speculative instruction island.*\nL_F203:/i;

my $spec_dead_transfer = slurp(File::Spec->catfile($out,
   'speculative_dead_transfer_barrier.s26'));
require_re($spec_dead_transfer,
   qr/^; speculative analysis: rejected-starts=(?:[3-9]|[1-9]\d+) barriers=[1-9]\d* /m,
   'impossible direct transfers seed negative-evidence barriers without JAM');

my $spec_dead_write = slurp(File::Spec->catfile($out,
   'speculative_dead_write_barrier.s26'));
require_re($spec_dead_write,
   qr/^; speculative analysis: rejected-starts=(?:[3-9]|[1-9]\d+) barriers=[1-9]\d* /m,
   'stores with no write sink seed negative-evidence barriers without JAM');

my $spec_bad_tia = slurp(File::Spec->catfile($out, 'speculative_bad_tia_read.s26'));
die "invalid TIA read candidate was promoted\n"
   if $spec_bad_tia =~ /^L_F203:/m ||
      $spec_bad_tia =~ /speculative instruction island.*\nL_F203:/i;

my $spec_riot_timer = slurp(File::Spec->catfile($out, 'speculative_riot_timer_read.s26'));
require_re($spec_riot_timer, qr/^L_F203:\n\s*LDA\s+INTIM\s*\+\s*\$12/m,
   'read of TIM64T write address is legal RIOT INTIM mirror');

my $spec_tia_canonical = slurp(File::Spec->catfile($out, 'speculative_tia_canonical.s26'));
require_re($spec_tia_canonical, qr/^L_F203:\n\s*op1A\b/m,
   'canonical TIA access supplies stronger speculative code evidence');
my $spec_tia_mirror = slurp(File::Spec->catfile($out, 'speculative_tia_mirror.s26'));
die "legal TIA mirror was scored as strongly as canonical spelling\n"
   if $spec_tia_mirror =~ /^L_F203:/m ||
      $spec_tia_mirror =~ /speculative instruction island.*\nL_F203:/i;

my $spec_stable_illegal = slurp(File::Spec->catfile($out, 'speculative_stable_illegal.s26'));
require_re($spec_stable_illegal, qr/^L_F203:\n\s*op1A\b/m,
   'stable unofficial opcode remains possible speculative code');

my $spec_unstable_illegal = slurp(File::Spec->catfile($out, 'speculative_unstable_illegal.s26'));
die "unstable-illegal-dominated speculative candidate was promoted\n"
   if $spec_unstable_illegal =~ /^L_F203:/m ||
      $spec_unstable_illegal =~ /speculative instruction island.*\nL_F203:/i;

my $barrier_jump_out = slurp(File::Spec->catfile($out, 'barrier_explicit_entry.s26'));
require_re($barrier_jump_out, qr/JSR\s+L_F205\b/,
   'explicit control transfer crosses speculative barrier');
require_re($barrier_jump_out, qr/^L_F205:\n\s*LDA\s+#\$33\n\s*RTS$/m,
   'established entry beyond barrier remains code');

my $barrier_overlap_out = slurp(File::Spec->catfile($out, 'barrier_overlap_entry.s26'));
require_re($barrier_overlap_out, qr/JSR\s+L_F204\b/,
   'explicit inner entry into rejected speculative interpretation');
require_re($barrier_overlap_out, qr/^L_F204:\n\s*JMP\s+L_F002\b/m,
   'established overlapping inner JMP survives negative evidence');
die "rejected outer speculative entry F203 was incorrectly promoted\n"
   if $barrier_overlap_out =~ /^L_F203:/m;

my $reachable_jam_out = slurp(File::Spec->catfile($out, 'reachable_jam.s26'));
require_re($reachable_jam_out, qr/^L_F100:\n\s*op02\b/im,
   'established reachable JAM remains executable code');

my $f8_read_only = slurp(File::Spec->catfile($out, 'f8_sc_read_only.s26'));
require_re($f8_read_only, qr/^; mapper: F8 \(/m,
   'plain F8 read in Superchip read window stays F8');
require_re($f8_read_only, qr/0 SC writes, 0 SC RMW accesses, 1 SC read, 0 SC paired offsets/,
   'read-only Superchip-looking access remains unpaired evidence');
die "read-only Superchip-window access hid ordinary F8 ROM bytes\n"
   if $f8_read_only =~ /sc-hidden=[1-9]/ ||
      $f8_read_only =~ /hidden by Superchip RAM window/i;

for my $case (
   ['f8_sc_write_only.s26', 'F8'],
   ['f6_sc_write_only.s26', 'F6'],
   ['f4_sc_write_only.s26', 'F4'],
) {
   my ($name, $mapper) = @$case;
   my $text = slurp(File::Spec->catfile($out, $name));
   require_re($text, qr/^; mapper: \Q$mapper\E \(/m,
      "$mapper write-only Superchip-looking access stays plain");
   require_re($text,
      qr/1 SC write, 0 SC RMW accesses, 0 SC reads, 0 SC paired offsets/,
      "$mapper write-only evidence is recorded but not paired");
   die "$mapper write-only access incorrectly promoted Superchip\n"
      if $text =~ /^; mapper: \Q${mapper}SC\E\b/m ||
         $text =~ /sc-hidden=[1-9]/ ||
         $text =~ /hidden by Superchip RAM window/i;
}

my $sc_rmw_only = slurp(File::Spec->catfile($out, 'plain4k_sc_rmw_only.s26'));
require_re($sc_rmw_only, qr/^; mapper: unbanked 4K \(/m,
   'plain 4K RMW access in Superchip write window stays 4K');
require_re($sc_rmw_only, qr/1 SC RMW access/,
   'write-port RMW recorded as neutral Superchip diagnostic evidence');
die "RMW-only Superchip candidate hid ordinary 4K ROM bytes\n"
   if $sc_rmw_only =~ /sc-hidden=[1-9]/ ||
      $sc_rmw_only =~ /hidden by Superchip RAM window/i;

for my $case (
   ['plain4k_sc_rmw_write_alias.s26', 'write-port'],
   ['plain4k_sc_rmw_read_alias.s26',  'read-port'],
) {
   my ($name, $which) = @$case;
   my $text = slurp(File::Spec->catfile($out, $name));
   require_re($text, qr/^; mapper: unbanked 4K \(/m,
      "$which RMW does not by itself complete Superchip read/write evidence");
   require_re($text, qr/1 SC write, 1 SC RMW access/,
      "$which legal RMW reported alongside SC-looking write evidence");
   die "$which RMW plus unpaired write evidence incorrectly promoted Superchip\n"
      if $text =~ /sc-hidden=[1-9]/ ||
         $text =~ /hidden by Superchip RAM window/i;
}

my $stella_4ksc_marker_out = slurp(File::Spec->catfile($out, 'stella_4ksc_marker.s26'));
require_re($stella_4ksc_marker_out, qr/^; mapper: 4KSC \(high confidence;/m,
   'historical Stella SC marker at $FFFA-$FFFB identifies 4KSC');
require_re($stella_4ksc_marker_out,
   qr/0 SC writes, 0 SC RMW accesses, 0 SC reads, 0 SC paired offsets/,
   'historical Stella 4KSC marker does not require semantic SC evidence');

my $sc_write_exec = slurp(File::Spec->catfile($out, 'plain4k_sc_write_port_exec.s26'));
require_re($sc_write_exec, qr/^; mapper: unbanked 4K \(/m,
   'RESET execution in Superchip write port vetoes paired automatic 4KSC promotion');
require_re($sc_write_exec, qr/1 SC write, 0 SC RMW accesses, 1 SC read, 1 SC paired offset/,
   'write-port execution fixture contains otherwise-positive paired SC evidence');
require_re($sc_write_exec, qr/^L_F000:
\s*STA\s+\$F020/m,
   'plain 4K write-port code remains executable ROM');
die "write-port execution conflict still hid ordinary 4K ROM bytes\n"
   if $sc_write_exec =~ /sc-hidden=[1-9]/ ||
      $sc_write_exec =~ /hidden by Superchip RAM window/i;


my $threef_out = slurp(File::Spec->catfile($out, 'threef.s26'));
require_re($threef_out, qr/^; mapper: 3F \(high confidence;/m,
   '3F mapper inferred from executable selector flow');
require_re($threef_out,
   qr/^; mapper hypothesis comparison: 12 tested, 1 remain after execution\/signature comparison$/m,
   '3F mapper hypotheses converge under A7 evidence');
require_re($threef_out, qr/^B1_F100:\n\s*LDA\s+#\$02\n\s*STA\s+\$3F/m,
   '3F lower-bank selector decoded');
require_re($threef_out, qr/^B2_F104:\n\s*LDA\s+#\$42\n\s*RTS$/m,
   '3F execution resumes in value-selected 2K bank after old-bank JAM');
require_re($threef_out, qr/^B3_F900:\n\s*LDA\s+#\$01\n\s*STA\s+\$3F/m,
   '3F RESET executes from fixed final 2K bank');


my $threef_alias_out = slurp(File::Spec->catfile($out, 'threef_alias_branch.s26'));
require_re($threef_alias_out, qr/^; mapper: 3F \(/m,
   '3F alias-branch fixture keeps 3F mapping');
die "3F lower-window alias branch was mis-presented as a zero-page target\n"
   if $threef_alias_out =~ /\bBPL\.cross\s+\$0021\b/;
require_re($threef_alias_out, qr/\.byte[^\n]*\$10, \$38/i,
   '3F lower-to-fixed alias branch preserved as exact raw bytes');

my $threef_context_out = slurp(File::Spec->catfile($out, 'threef_context_state.s26'));
require_re($threef_context_out, qr/^; mapper: 3F \(high confidence;/m,
   '3F mapper-context fixture keeps 3F mapping');
require_re($threef_context_out,
   qr/^B3_F920:\n\s*STX\s+\$3F\n\s*JMP\s+\$F180/m,
   'shared fixed-bank selector routine decoded');
require_re($threef_context_out,
   qr/^B1_F180:\n\s*LDA\s+#\$11\n\s*STA\s+\$90\n\s*RTS$/m,
   'bank-1 continuation survives distinct fixed-bank mapper context');
require_re($threef_context_out,
   qr/^B3_F980:\n\s*LDA\s+#\$33\n\s*STA\s+\$93\n\s*RTS$/m,
   'final physical bank may be selected into 3F lower window');
die "3F context-state precision invented JAM-bank continuations\n"
   if $threef_context_out =~ /^B[02]_F180:/m;

my $threef32_out = slurp(File::Spec->catfile($out, 'threef32.s26'));
require_re($threef32_out, qr/^; mapper: 3F \(high confidence;/m,
   '32K 3F mapper inference');
require_re($threef32_out, qr/^; physical banks: 16 x 2048 bytes$/m,
   '32K 3F physical bank count');
require_re($threef32_out, qr/^B14_F100:\n\s*LDA\s+#\$03\n\s*STA\s+\$3F/m,
   '32K 3F high-numbered selectable bank decoded');
require_re($threef32_out, qr/^B3_F104:\n\s*LDA\s+#\$55\n\s*RTS$/m,
   '32K 3F value-selected continuation decoded');

my $threee_out = slurp(File::Spec->catfile($out, 'threee.s26'));
require_re($threee_out, qr/^; mapper: 3E \(high confidence;/m,
   '3E mapper inferred from RAM+ROM selector signature and flow');
require_re($threee_out, qr/^; mapper hypothesis comparison: 12 tested, 1 remain after execution\/signature comparison$/m,
   '3E participates in 8K mapper hypothesis convergence');
require_re($threee_out,
   qr/^;   3E: survives; .*3 viable mapper-specific selector accesses; 2 direction-correct cartridge-RAM accesses/m,
   '3E header records positive selector and cartridge-RAM evidence');
require_re($threee_out, qr/^B3_F900:
\s*LDA\s+#\$02
\s*STA\s+\$3E/m,
   '3E RESET path selects external RAM bank');
require_re($threee_out, qr/STA\s+\$3F/m,
   '3E RESET path restores selectable ROM bank');
require_re($threee_out, qr/^B1_F100:
\s*LDA\s+#\$42
\s*RTS$/m,
   '3E execution enters restored lower ROM bank');
require_re($threee_out, qr/^; 3E cartridge RAM: /m,
   '3E split-RAM alias description emitted');

my $forced_threee_rmw_s26 = File::Spec->catfile($tmp, 'forced_threee_rmw.s26');
run_ok($disas, '--mapper', '3e', '-o', $forced_threee_rmw_s26,
   File::Spec->catfile($in, 'threee_rmw.bin'));
my $forced_threee_rmw = slurp($forced_threee_rmw_s26);
require_re($forced_threee_rmw,
   qr/^; mapper: 3E \(override;.*1 native split-RAM RMW access\)/m,
   '3E legal RMW against selected RAM read alias recorded diagnostically');

my $fe_out = slurp(File::Spec->catfile($out, 'fe_flow.s26'));
require_re($fe_out, qr/^; mapper: FE \(high confidence;/m,
   'FE mapper inferred from canonical SCABS call signature and executable flow');
require_re($fe_out,
   qr/^; mapper hypothesis comparison: 12 tested, 1 remain after execution\/signature comparison$/m,
   'FE mapper hypotheses converge under A7 evidence');
require_re($fe_out, qr/^B0_F100:\n\s*LDX\s+#\$FF\n\s*TXS\n\s*JSR\s+\$D000/m,
   'FE RESET path contains canonical JSR switching idiom');
require_re($fe_out, qr/^B1_D000:\n\s*LDA\s+#\$55\n\s*RTS$/m,
   'FE JSR target executes from selected physical bank');
require_re($fe_out, qr/DEC\s+\$C5\n\s*LDA\s+#\$42\n\s*RTS/m,
   'FE RTS returns to caller continuation in original bank');
require_re($fe_out, qr/^; FE\/SCABS switching:/m,
   'FE hardware semantics documented in generated source');

my $e7_8k_out = slurp(File::Spec->catfile($out, 'e7_8k.s26'));
require_re($e7_8k_out, qr/^; mapper: E7 \(high confidence;/m,
   '8K E7 mapper inferred');
require_re($e7_8k_out,
   qr/^; physical banks: 4 x 2048 bytes$/m,
   '8K E7 physical layout');
require_re($e7_8k_out,
   qr/^B3_FA00:\n\s*LDA\s+B3_FFE5\n\s*JMP\s+\$F100/m,
   '8K E7 fixed-ROM selector routine decoded');
require_re($e7_8k_out, qr/^B1_F100:\n\s*LDA\s+#\$42\n\s*RTS$/m,
   '8K E7 selected lower ROM bank decoded');

my $e7_12k_out = slurp(File::Spec->catfile($out, 'e7_12k.s26'));
require_re($e7_12k_out, qr/^; mapper: E7 \(high confidence;/m,
   '12K E7 mapper inferred');
require_re($e7_12k_out, qr/^; physical banks: 6 x 2048 bytes$/m,
   '12K E7 physical layout');
require_re($e7_12k_out,
   qr/^B5_FA00:\n\s*LDA\s+B5_FFE2\n\s*LDA\s+B5_FFE6\n\s*JMP\s+\$F100/m,
   '12K E7 selector alias table decoded');
require_re($e7_12k_out, qr/^B4_F100:\n\s*LDA\s+#\$43\n\s*RTS$/m,
   '12K E7 selected lower ROM bank decoded');

my $e7_16k_out = slurp(File::Spec->catfile($out, 'e7_16k.s26'));
require_re($e7_16k_out, qr/^; mapper: E7 \(high confidence;/m,
   '16K E7 mapper inferred');
require_re($e7_16k_out, qr/^; physical banks: 8 x 2048 bytes$/m,
   '16K E7 physical layout');
require_re($e7_16k_out, qr/^; E7 RAM aliases:/m,
   'E7 split-RAM aliases documented');
require_re($e7_16k_out, qr/^B5_F100:\n\s*LDA\s+#\$44\n\s*RTS$/m,
   '16K E7 execution reaches selected lower ROM bank after RAM use');

my $forced_e7_rmw_s26 = File::Spec->catfile($tmp, 'forced_e7_rmw.s26');
run_ok($disas, '--mapper', 'e7', '-o', $forced_e7_rmw_s26,
   File::Spec->catfile($in, 'e7_rmw.bin'));
my $forced_e7_rmw = slurp($forced_e7_rmw_s26);
require_re($forced_e7_rmw,
   qr/^; mapper: E7 \(override;.*2 native split-RAM RMW accesses\)/m,
   'E7 lower and fixed RAM RMW aliases recorded diagnostically');

my $f8_false_ua_out = slurp(File::Spec->catfile($out, 'f8_false_ua_flow.s26'));
require_re($f8_false_ua_out, qr/^; mapper: F8 \(/m,
   'control-flow inference rejects accidental UA byte signature');
require_re($f8_false_ua_out,
   qr/^; mapper hypothesis comparison: 12 tested, 1 remain after execution\/signature comparison$/m,
   'false-UA mapper hypotheses converge under A7 evidence');
require_re($f8_false_ua_out,
   qr/^; mapper evidence: F8 selected after hard contradictions eliminated every alternative$/m,
   'F8 header records contradiction-based A7 selection');
require_re($f8_false_ua_out,
   qr/^;   F8: survives; 1 viable bank switch avoid HLT\/JAM\/KIL; viable bank-changing \$1FF8\/\$1FF9 selector observed/m,
   'F8 header exposes positive bank-switch evidence and the avoided halt');
require_re($f8_false_ua_out,
   qr/^;   0840: contradicted; no viable mapper-aware RESET\/startup state /m,
   'F8 header exposes a hard mapper-hypothesis contradiction');
require_re($f8_false_ua_out, qr/CPX\s+#\$2C\n\s*BCS\.same\s+/m,
   'accidental 2C B0 0F sequence remains ordinary decoded F8 code');
require_re($f8_false_ua_out, qr/BCS\.same\s+\$F115.*\n\s*LDA\s+\$1FF9/m,
   'F8 selector remains on established RESET execution path');
require_re($f8_false_ua_out, qr/B1_F109:\n\s*LDA\s+#\$42/m,
   'F8 execution continues in successor bank after selector');

my $f8_raw_ua_data_out = slurp(File::Spec->catfile($out, 'f8_raw_ua_data.s26'));
require_re($f8_raw_ua_data_out, qr/^; mapper: F8 \(/m,
   'raw UA signature in data cannot override established narrow F8 switching');
require_re($f8_raw_ua_data_out,
   qr/^; mapper hypothesis comparison: 12 tested, 1 remain after execution\/signature comparison$/m,
   'raw-UA-data F8 mapper hypotheses converge under A7 evidence');
require_re($f8_raw_ua_data_out, qr/B0_F100:\n\s*LDA\s+\$1FF9/m,
   'raw-UA-data fixture retains established F8 selector');
require_re($f8_raw_ua_data_out, qr/B1_F103:\n\s*LDA\s+#\$42/m,
   'raw-UA-data fixture continues in selected F8 bank');

my $f8_branch_edge_out = slurp(File::Spec->catfile($out, 'f8_branch_edge_flags.s26'));
require_re($f8_branch_edge_out, qr/^; mapper: F8 \(/m,
   'branch-edge flag refinement preserves valid F8 mapper hypothesis');
require_re($f8_branch_edge_out, qr/LDA\s+INTIM\n\s*BMI\.same\s+\$F103.*\n\s*BPL\.same\s+\$F10B/m,
   'mutually exhaustive BMI/BPL path remains executable');
die "impossible BMI/BPL fallthrough JAM was decoded as reachable code\n"
   if $f8_branch_edge_out =~ /B0_F10A:\n\s*op02/m;

my $f8_cross_jam_out = slurp(File::Spec->catfile($out, 'f8_cross_switch_possible_jam.s26'));
require_re($f8_cross_jam_out, qr/^; mapper: F8 \(/m,
   'real F8 cross-bank selector outranks possible abstract-state JAM path');
require_re($f8_cross_jam_out,
   qr/^; mapper hypothesis comparison: 12 tested, 1 remain after execution\/signature comparison$/m,
   'cross-bank F8 evidence eliminates weaker zero-switch hypotheses');
require_re($f8_cross_jam_out,
   qr/^;   E0: outcompeted; another viable hypothesis has stronger mapper-specific execution evidence$/m,
   'cross-bank F8 header records why the superficially coherent E0 model lost');
require_re($f8_cross_jam_out, qr/B1_F100:\n\s*LDA\s+\$1FF8/m,
   'F8 cross-bank evidence begins on RESET path');

my $static_branch_jam_out = slurp(File::Spec->catfile($out, 'static_branch_unobserved_jam.s26'));
require_re($static_branch_jam_out,
   qr/^; static branch confidence: checked=\d+ concrete-edges=\d+ rejected=[1-9]\d* rejected-halt=[1-9]\d* inconclusive=\d+$/m,
   'never-observed static JAM arm is rejected by confidence gate');
require_re($static_branch_jam_out, qr/LDA\s+\$80\n\s*BEQ\.same\s+\$F105/m,
   'concrete branch arm remains established');
die "never-observed direct JAM branch arm became established code\n"
   if $static_branch_jam_out =~ /F104:\n\s*op02/m;

my $static_branch_jmp_jam_out = slurp(File::Spec->catfile($out, 'static_branch_unobserved_jmp_jam.s26'));
require_re($static_branch_jmp_jam_out,
   qr/^; static branch confidence: .*rejected=[1-9]\d* rejected-halt=[1-9]\d*/m,
   'unobserved static arm follows JMP through to JAM before rejection');
die "JMP-to-JAM branch arm became established code\n"
   if $static_branch_jmp_jam_out =~ /JMP\s+\$F110/;

my $static_branch_hotspot_out = slurp(File::Spec->catfile($out, 'static_branch_hotspot_avoids_jam.s26'));
require_re($static_branch_hotspot_out, qr/^; mapper: F8 \(/m,
   'hotspot branch confidence fixture remains F8');
require_re($static_branch_hotspot_out, qr/BEQ\.same\s+\$F109.*\n\s*LDA\s+\$1FF8/ms,
   'unobserved static arm containing F8 selector remains established');
require_re($static_branch_hotspot_out, qr/B0_F107:\n\s*RTS$/m,
   'static branch validator follows selector into successor F8 bank');
die "old-bank JAM after hotspot was incorrectly established\n"
   if $static_branch_hotspot_out =~ /B1_F107:\n\s*op02/m;

my $uasw_flow_out = slurp(File::Spec->catfile($out, 'uasw_flow_only.s26'));
require_re($uasw_flow_out, qr/^; mapper: UASW \(/m,
   'control-flow inference distinguishes UASW from UA and F8');
require_re($uasw_flow_out,
   qr/^; mapper hypothesis comparison: 12 tested, 1 remain after execution\/signature comparison$/m,
   'UASW mapper hypotheses converge under A7 evidence');
require_re($uasw_flow_out, qr/B0_F100:\n\s*LDA\s+\$0220/m,
   'UASW selector decoded on RESET path');
require_re($uasw_flow_out, qr/B1_F103:\n\s*RTS$/m,
   'UASW successor-bank continuation decoded');


my $ua_raw_variant_out = slurp(File::Spec->catfile($out, 'ua_raw_variant.s26'));
require_re($ua_raw_variant_out, qr/^; mapper: UA \(/m,
   'raw UA-family signature plus mapper flow selects ordinary UA polarity');
require_re($ua_raw_variant_out,
   qr/^; mapper hypothesis comparison: 12 tested, 1 remain after execution\/signature comparison$/m,
   'ordinary UA variant evidence removes competing 8K hypotheses');
require_re($ua_raw_variant_out, qr/B1_F103:\n\s*RTS$/m,
   'ordinary UA selector continues in bank 1');

my $uasw_raw_variant_out = slurp(File::Spec->catfile($out, 'uasw_raw_variant.s26'));
require_re($uasw_raw_variant_out, qr/^; mapper: UASW \(/m,
   'raw UA-family signature plus mapper flow selects swapped UASW polarity');
require_re($uasw_raw_variant_out,
   qr/^; mapper hypothesis comparison: 12 tested, 1 remain after execution\/signature comparison$/m,
   'UASW variant evidence removes competing 8K hypotheses');
require_re($uasw_raw_variant_out, qr/B1_F105:\n\s*RTS$/m,
   'UASW indexed selector continues in bank 1');

my $e0_flow_out = slurp(File::Spec->catfile($out, 'e0_flow_only.s26'));
require_re($e0_flow_out, qr/^; mapper: E0 \(/m,
   'E0 segmented mapper inferred from executable flow');
require_re($e0_flow_out,
   qr/^; mapper hypothesis comparison: 12 tested, 1 remain after execution\/signature comparison$/m,
   'E0 RESET-path mapper hypotheses converge under A7 evidence');
require_re($e0_flow_out, qr/B4_F100:\n\s*LDA\s+\$FFE0/m,
   'E0 selector decoded in default physical bank 4');
require_re($e0_flow_out, qr/B0_F103:\n\s*LDA\s+\$FFE9\n\s*LDA\s+#\$42/m,
   'E0 execution resumes from newly selected physical bank');

my $f8_indexed_e0_alias_out = slurp(File::Spec->catfile($out, 'f8_indexed_e0_alias.s26'));
require_re($f8_indexed_e0_alias_out, qr/^; mapper: F8 \(/m,
   'indexed ROM read in E0 selector range cannot manufacture E0 family selection');
require_re($f8_indexed_e0_alias_out,
   qr/^;   E0: outcompeted; /m,
   'indexed E0-range traffic does not keep an evidence-free special mapper tied with F8');
die "indexed E0-range traffic incorrectly became E0-specific A7 evidence\n"
   if $f8_indexed_e0_alias_out =~ /^;   E0: .*mapper-specific selector/m;
my $f8_indexed_forced_path = File::Spec->catfile($tmp, 'f8_indexed_e0_alias_f8.s26');
run_ok($disas, '--mapper', 'f8', '-o', $f8_indexed_forced_path,
   File::Spec->catfile($in, 'f8_indexed_e0_alias.bin'));
my $f8_indexed_forced = slurp($f8_indexed_forced_path);
require_re($f8_indexed_forced, qr/B1_F100:\n\s*LDY\s+#\$00\n\s*LDA\s+B1_FFE6,Y/m,
   'forced-F8 presentation keeps the indexed table read as ordinary ROM access');

my $e0_e7_precedence_out = slurp(File::Spec->catfile($out, 'e0_e7_signature_precedence.s26'));
require_re($e0_e7_precedence_out, qr/^; mapper: E0 \(/m,
   'canonical E0 signature retains E0 against model-dependent 8K E7 interpretation');
require_re($e0_e7_precedence_out,
   qr/^;   E0: survives; .*established mapper detector signature present$/m,
   'E0 detector signature keeps mapper viable across possible JAM arm');
require_re($e0_e7_precedence_out,
   qr/^;   E7: outcompeted; lost only after execution evidence tied and a stronger static\/signature prior remained$/m,
   'E0 static-signature prior resolves the remaining tied E7 model');

my $e0_spec_out = slurp(File::Spec->catfile($out, 'e0_speculative_banked_island.s26'));
require_re($e0_spec_out, qr/^; mapper: E0 \(/m,
   'E0 speculative-island mapper inferred');
require_re($e0_spec_out,
   qr/^; mapper hypothesis comparison: 12 tested, 1 remain after execution\/signature comparison$/m,
   'E0 speculative selector traffic stays excluded while the established static signature resolves the tie');
require_re($e0_spec_out,
   qr/^; mapper evidence: E0 selected by established static detector prior after execution tied$/m,
   'E0 speculative fixture documents static-prior tie resolution');
require_re($e0_spec_out,
   qr/^; mapper: E0 \(high confidence; 0 decoded hotspot accesses,/m,
   'E0 raw signature may identify mapper without speculative semantic votes');
require_re($e0_spec_out,
   qr/speculative instruction island validated by negative-evidence barrier\nB4_F203:\n\s*LDA\s+\$FFE0/m,
   'E0 speculative island may switch away from old-bank JAM');
require_re($e0_spec_out, qr/B0_F206:\n\s*LDA\s+\$FFE9\n\s*LDA\s+#\$42/m,
   'E0 speculative execution resumes in selected physical bank');

my $f8sc = slurp(File::Spec->catfile($out, 'f8sc.s26'));
require_re($f8sc, qr/^; mapper: F8SC\b/m, 'F8SC mapper inference');
require_re($f8sc, qr/1 SC write, 0 SC RMW accesses, 1 SC read, 1 SC paired offset/,
   'F8SC semantic inference requires paired write/read alias evidence');
require_re($f8sc, qr/physical ROM bytes hidden by Superchip RAM window/i,
   'Superchip-hidden physical ROM annotation');
require_re($f8sc, qr/^; usage bytes: .*sc-hidden=512\b/m,
   'F8SC hidden-byte accounting');
my $f6_jane_tie_out = slurp(File::Spec->catfile($out, 'f6_jane_exit_tie.s26'));
require_re($f6_jane_tie_out, qr/^; mapper: F6 \(medium confidence;/m,
   'F6/JANE ambiguity does not reward truncated control flow');
require_re($f6_jane_tie_out,
   qr/^; mapper hypothesis comparison: 7 tested, 1 remain after execution\/signature comparison$/m,
   'JANE requires positive family evidence instead of mere coherent startup flow');


my $f6_jane_no_evidence_out =
   slurp(File::Spec->catfile($out, 'f6_jane_no_evidence_rescue.s26'));
require_re($f6_jane_no_evidence_out, qr/^; mapper: F6 \(medium confidence;/m,
   'evidence-free special 16K hardware does not force a RAW tie against baseline F6');
require_re($f6_jane_no_evidence_out,
   qr/^; mapper hypothesis comparison: 7 tested, 1 remain after execution\/signature comparison$/m,
   'evidence-free special 16K hypotheses are removed from the baseline F6 comparison');
require_re($f6_jane_no_evidence_out,
   qr/^; mapper evidence: conventional structural topology selected after evidence-free special-hardware hypotheses were eliminated$/m,
   'A7 reports baseline-topology selection instead of an evidence-free RAW tie');
require_re($f6_jane_no_evidence_out,
   qr/^;   F6: survives; mapper-aware RESET\/startup execution remains viable$/m,
   'A7 preserves the surviving F6 hypothesis without inventing selector evidence');


my $f6sc_out = slurp(File::Spec->catfile($out, 'f6sc.s26'));
require_re($f6sc_out, qr/^; mapper: F6SC\b/m, 'F6SC mapper inference');
require_re($f6sc_out, qr/1 SC write, 0 SC RMW accesses, 1 SC read, 1 SC paired offset/,
   'F6SC semantic inference requires paired write/read alias evidence');
my $f6sc_layout_out = slurp(File::Spec->catfile($out, 'f6sc_layout.s26'));
require_re($f6sc_layout_out, qr/^; mapper: F6SC\b/m,
   'F6SC duplicated-window structural inference');
require_re($f6sc_layout_out, qr/^; Superchip structural evidence: /m,
   'F6SC structural evidence annotation');
require_re($f6sc_layout_out, qr/\b0 SC writes\b/,
   'F6SC structural inference does not invent store evidence');
my $f8sc_signature_out = slurp(File::Spec->catfile($out, 'f8sc_signature.s26'));
require_re($f8sc_signature_out, qr/^; mapper: F8SC\b/m,
   'explicit VCSC F8SC tail signature is authoritative');
require_re($f8sc_signature_out,
   qr/0 SC writes, 0 SC RMW accesses, 0 SC reads, 0 SC paired offsets/,
   'explicit F8SC signature does not require invented semantic evidence');
my $f4sc_out = slurp(File::Spec->catfile($out, 'f4sc.s26'));
require_re($f4sc_out, qr/^; mapper: F4SC\b/m, 'F4SC mapper inference');
require_re($f4sc_out, qr/1 SC write, 0 SC RMW accesses, 1 SC read, 1 SC paired offset/,
   'F4SC semantic inference requires paired write/read alias evidence');


# A3 removes mapper trust from the hypothesis executor: automatic and explicit
# F4 must use the same fixed-point state-space engine.  The older sampled H0/H2
# helper remains presentation-safety gated for weak size-default F4 bytes, and
# that gate is deliberately independent of --mapper so an override cannot
# secretly unlock a stronger analysis path.
my $f4_out = slurp(File::Spec->catfile($out, 'f4.s26'));
die "weak automatic F4 unexpectedly ran sampled concrete discovery\n"
   if $f4_out =~ /^; concrete RESET discovery:/m;
my ($auto_f4_state_space) =
   $f4_out =~ /^(; hypothesis state-space: F4 .*?)$/m;
defined $auto_f4_state_space
   or die "automatic F4 missing A3 hypothesis state-space summary\n";
my $forced_f4_concrete_s26 = File::Spec->catfile($tmp, 'forced_f4_concrete.s26');
run_ok($disas, '--mapper', 'f4', '-o', $forced_f4_concrete_s26,
   File::Spec->catfile($in, 'f4.bin'));
my $forced_f4_concrete = slurp($forced_f4_concrete_s26);
die "--mapper f4 unexpectedly unlocked sampled concrete discovery\n"
   if $forced_f4_concrete =~ /^; concrete RESET discovery:/m;
my ($forced_f4_state_space) =
   $forced_f4_concrete =~ /^(; hypothesis state-space: F4 .*?)$/m;
defined $forced_f4_state_space && $forced_f4_state_space eq $auto_f4_state_space
   or die "--mapper f4 changed A3 state-space execution:\nauto: " .
      ($auto_f4_state_space // '<missing>') . "\nforced: " .
      ($forced_f4_state_space // '<missing>') . "\n";


my $video_ntsc = slurp(File::Spec->catfile($out, 'video_ntsc.s26'));
require_re($video_ntsc, qr/^; video: NTSC .*\(high confidence\)$/m, 'NTSC inference');
my $video_pal = slurp(File::Spec->catfile($out, 'video_pal_family.s26'));
require_re($video_pal, qr/^; video: PAL-family \(PAL\/SECAM ambiguous; .*\) \(high confidence\)$/m,
   'PAL-family inference');
my $video_scan_ntsc = slurp(File::Spec->catfile($out, 'video_scanline_ntsc.s26'));
require_re($video_scan_ntsc, qr/^; video: NTSC \(counted WSYNC frame signature\) \(high confidence\)$/m,
   'counted-WSYNC NTSC inference');
my $video_scan_pal = slurp(File::Spec->catfile($out, 'video_scanline_pal.s26'));
require_re($video_scan_pal, qr/^; video: PAL-family \(PAL\/SECAM ambiguous; counted WSYNC frame signature\) \(high confidence\)$/m,
   'counted-WSYNC PAL-family inference');
my $video_ntsc_general = slurp(File::Spec->catfile($out, 'video_ntsc_general.s26'));
require_re($video_ntsc_general, qr/^; video: NTSC .*\(medium confidence\)$/m,
   'general TIM64T NTSC inference');
my $video_param_ntsc = slurp(File::Spec->catfile($out, 'video_param_timer_ntsc.s26'));
require_re($video_param_ntsc,
   qr/^; video: NTSC \(general frame-timing evidence\) \(high confidence\)$/m,
   'parameterized timer-helper NTSC inference');
my $video_scan_ntsc_general = slurp(File::Spec->catfile($out, 'video_scanline_ntsc_general.s26'));
require_re($video_scan_ntsc_general,
   qr/^; video: NTSC \(general frame-timing evidence\) \(high confidence\)$/m,
   'broad counted-WSYNC NTSC inference');
my $video_scan_pal_general = slurp(File::Spec->catfile($out, 'video_scanline_pal_general.s26'));
require_re($video_scan_pal_general,
   qr/^; video: PAL-family \(PAL\/SECAM ambiguous; general frame-timing evidence\) \(high confidence\)$/m,
   'broad counted-WSYNC PAL-family inference');
my $video_dynamic_ntsc = slurp(File::Spec->catfile($out, 'video_dynamic_60hz.s26'));
require_re($video_dynamic_ntsc,
   qr/^; video: NTSC \(dynamic stable frame measurement: 262 raw line intervals\) \(high confidence\)$/m,
   'dynamic NTSC frame measurement');
my $video_dynamic_pal = slurp(File::Spec->catfile($out, 'video_dynamic_50hz.s26'));
require_re($video_dynamic_pal,
   qr/^; video: PAL-family \(PAL\/SECAM ambiguous; dynamic stable frame measurement: 312 raw line intervals\) \(high confidence\)$/m,
   'dynamic PAL-family frame measurement');
my $video_dynamic_secam = slurp(File::Spec->catfile($out, 'video_dynamic (SECAM).s26'));
require_re($video_dynamic_secam,
   qr/^; video: SECAM \(filename hint; dynamic 312-interval 50 Hz confirmation\) \(medium confidence\)$/m,
   'dynamic 50 Hz measurement preserves SECAM filename distinction');
my $video_filename_pal = slurp(File::Spec->catfile($out, 'mystery (PAL).s26'));
require_re($video_filename_pal,
   qr/^; video: PAL \(filename hint\) \(medium confidence\)$/m,
   'PAL filename hint');

my $keypad_out = slurp(File::Spec->catfile($out, 'controller_keypad_left.s26'));
require_re($keypad_out, qr/^; controller port 0: keypad \(high confidence\)$/m,
   'left keypad inference');
my $paddles_out = slurp(File::Spec->catfile($out, 'controller_paddles_left.s26'));
require_re($paddles_out, qr/^; controller port 0: paddles \(high confidence\)$/m,
   'left paddle inference');
my $driving_out = slurp(File::Spec->catfile($out, 'controller_driving_left.s26'));
require_re($driving_out, qr/^; controller port 0: driving controller \(high confidence\)$/m,
   'left driving inference');
my $joystick_dir_only_out = slurp(File::Spec->catfile($out, 'controller_joystick_direction_only.s26'));
require_re($joystick_dir_only_out, qr/^; controller port 0: joystick \(medium confidence\)$/m,
   'single-direction SWCHA mask infers joystick without fire-button access');

my $joystick_out = slurp(File::Spec->catfile($out, 'controller_joystick_left.s26'));
require_re($joystick_out, qr/^; controller port 0: joystick \(medium confidence\)$/m,
   'left joystick inference');
require_re($joystick_out, qr/^; controller port 1: unused or unknown \(low confidence\)$/m,
   'left joystick does not contaminate right port');

my $keypad_right_out = slurp(File::Spec->catfile($out, 'controller_keypad_right.s26'));
require_re($keypad_right_out, qr/^; controller port 1: keypad \(high confidence\)$/m,
   'right keypad inference');
my $paddles_right_out = slurp(File::Spec->catfile($out, 'controller_paddles_right.s26'));
require_re($paddles_right_out, qr/^; controller port 1: paddles \(high confidence\)$/m,
   'right paddle inference');
my $driving_right_out = slurp(File::Spec->catfile($out, 'controller_driving_right.s26'));
require_re($driving_right_out, qr/^; controller port 1: driving controller \(high confidence\)$/m,
   'right driving inference');
my $joystick_right_out = slurp(File::Spec->catfile($out, 'controller_joystick_right.s26'));
require_re($joystick_right_out, qr/^; controller port 1: joystick \(medium confidence\)$/m,
   'right joystick inference');
require_re($joystick_right_out, qr/^; controller port 0: unused or unknown \(low confidence\)$/m,
   'right joystick does not contaminate left port');
my $mixed_out = slurp(File::Spec->catfile($out, 'controller_mixed.s26'));
require_re($mixed_out, qr/^; controller port 0: paddles \(high confidence\)$/m,
   'mixed left paddles inference');
require_re($mixed_out, qr/^; controller port 1: joystick \(medium confidence\)$/m,
   'mixed right joystick inference');

# Determinism: disassembling the same ROM twice must produce identical source.
my $det1 = File::Spec->catfile($tmp, 'det1.s26');
my $det2 = File::Spec->catfile($tmp, 'det2.s26');
run_ok($disas, '--mapper', '4k', '-o', $det1, File::Spec->catfile($in, 'hardware.bin'));
run_ok($disas, '--mapper', '4k', '-o', $det2, File::Spec->catfile($in, 'hardware.bin'));
die "nondeterministic output\n" if slurp($det1) ne slurp($det2);

# CLI contract and empty-input rejection.
my $help = `$disas --help 2>&1`;
die "--help failed\n" if $? != 0;
require_re($help, qr/^usage:/m, 'help usage');
require_re($help, qr/--version/, 'help version option');
require_re($help, qr/--mapper/, 'help mapper override');
require_re($help, qr/--origin/, 'help origin override');
require_re($help, qr/--entry/, 'help entry hint');
require_re($help, qr/--code/, 'help code hint');
require_re($help, qr/--data/, 'help data hint');
require_re($help, qr/--table/, 'help generic table hint');
require_re($help, qr/--pointer/, 'help pointer table hint');
require_re($help, qr/--controller0/, 'help controller override');
require_re($help, qr/--verbose/, 'help verbose evidence mode');
my $version = `$disas --version 2>&1`;
die "--version failed\n" if $? != 0;
require_re($version, qr/\d{4}-\d{2}-\d{2}/, 'generated version string');

my $success_input = File::Spec->catfile($in, 'plain4k.bin');
my $success_out = File::Spec->catfile($tmp, 'success-explicit.s26');
my ($src, $ssig, $sstdout, $sstderr) =
   capture_command($disas, '-o', $success_out, $success_input);
$src == 0 && $ssig == 0 or die "explicit-output success probe failed\n$sstderr";
$sstdout eq '' or die "explicit-output success probe wrote stdout\n";
$sstderr eq "Success, output written to $success_out\n"
   or die "wrong explicit-output success message:\n$sstderr";
-f $success_out or die "explicit-output success probe created no output\n";

my $derived_input = File::Spec->catfile($tmp, 'success-derived.bin');
write_bin($derived_input, slurp($success_input));
(my $derived_out = $derived_input) =~ s/\.bin\z/.s26/i;
unlink($derived_out);
my ($drc, $dsig, $dstdout, $dstderr) = capture_command($disas, $derived_input);
$drc == 0 && $dsig == 0 or die "derived-output success probe failed\n$dstderr";
$dstdout eq '' or die "derived-output success probe wrote stdout\n";
$dstderr eq "Success, output written to $derived_out\n"
   or die "wrong derived-output success message:\n$dstderr";
-f $derived_out or die "derived-output success probe created no output\n";

my ($orc, $osig, $ostdout, $ostderr) =
   capture_command($disas, '-o', '-', $success_input);
$orc == 0 && $osig == 0 or die "stdout success probe failed\n$ostderr";
$ostdout =~ /^; generated by vcsc-disas /
   or die "stdout success probe emitted no disassembly\n";
$ostderr eq "Success, output written to stdout\n"
   or die "wrong stdout success message:\n$ostderr";
my $bad = `$disas --definitely-not-an-option 2>&1`;
die "bad option unexpectedly succeeded\n" if $? == 0;
require_re($bad, qr/Try '.*--help' for a list of supported options\./, 'bad-option help guidance');
$bad =~ /Failure, disassembly not written\n\z/
   or die "bad option missing final failure status:\n$bad";
# Manual inference hints/overrides are independent of byte representation.
# Force a deliberately different logical origin, mark an instruction operand as
# data as well as code, and override advisory metadata.  The generated source
# must still assemble successfully.
my $hint_s26 = File::Spec->catfile($tmp, 'hint.s26');
my $hint_hex = File::Spec->catfile($tmp, 'hint.hex');
run_ok($disas,
   '--mapper', '4k',
   '--origin', '0:0xD000',
   '--reset-bank', '0',
   '--entry', '0:0xD100',
   '--code', '0:0xD100-0xD102',
   '--data', '0:0xD101-0xD101',
   '--video', 'secam',
   '--controller0', 'joystick',
   '--controller1', 'unused',
   '--verbose',
   '-o', $hint_s26, File::Spec->catfile($in, 'plain4k.bin'));
my $hint_text = slurp($hint_s26);
require_re($hint_text, qr/^; mapper: unbanked 4K \(override;/m,
   'mapper override annotation');
require_re($hint_text, qr/^; bank 0: .* origin \$D000, override$/m,
   'origin override annotation');
require_re($hint_text, qr/^; reset\/power-on bank: 0 \(override\)$/m,
   'reset bank override annotation');
require_re($hint_text, qr/^; video: SECAM \(override\)$/m,
   'video override annotation');
require_re($hint_text, qr/^; controller port 0: joystick \(override\)$/m,
   'controller override annotation');
require_re($hint_text, qr/^; evidence: SWCHA /m,
   'verbose evidence output');
require_re($hint_text, qr/^L_D100:$/m, 'forced entry/code label');
require_re($hint_text, qr/LDA\s+#\$42.*operand byte also read as data/i,
   'non-exclusive forced code/data roles');
run_ok($as, "--hex=$hint_hex", $hint_s26);

# Manual table/pointer presentation fills the last Item-13 hint gap.  The
# pointer table has no automatic builder, so only --pointer may promote it to
# .word form.  A second pointer hint deliberately overlaps executable bytes;
# code remains primary while the non-exclusive data role is retained.
my $manual_s26 = File::Spec->catfile($tmp, 'manual_hints.s26');
my $manual_hex = File::Spec->catfile($tmp, 'manual_hints.hex');
run_ok($disas,
   '--pointer', '0:0xF200-0xF205',
   '--table', '0:0xF300-0xF30F',
   '--pointer', '0:0xF100-0xF101',
   '-o', $manual_s26, File::Spec->catfile($in, 'manual_hints.bin'));
my $manual_text = slurp($manual_s26);
require_re($manual_text, qr/manual little-endian pointer table hint/i,
   'forced pointer-table presentation');
require_re($manual_text, qr/^L_F200:\n\s*; manual little-endian pointer table hint\n\s*\.word L_F100\n\s*\.word L_F100\n\s*\.word L_F100/m,
   'forced pointer-table words');
require_re($manual_text, qr/manual generic data-table hint/i,
   'forced generic-table presentation');
require_re($manual_text, qr/^L_F300:\n\s*\.byte \$00, \$01, \$02, \$03/m,
   'forced generic table bytes');
require_re($manual_text,
   qr/manual pointer-table data role; primary code\/vector\/raw representation preserved.*\n.*L_F100:.*\n\s*LDA\s+#\$42/is,
   'pointer role overlapping executable code');
run_ok($as, "--hex=$manual_hex", $manual_s26);

my $odd_pointer = `$disas --pointer 0:0xF200-0xF204 "@{[File::Spec->catfile($in, 'manual_hints.bin')]}" 2>&1`;
die "odd-length pointer hint unexpectedly succeeded\n" if $? == 0;
require_re($odd_pointer, qr/even number of bytes/, 'odd pointer-range diagnostic');
my $overlap_hints = `$disas --table 0:0xF200-0xF203 --pointer 0:0xF202-0xF205 "@{[File::Spec->catfile($in, 'manual_hints.bin')]}" 2>&1`;
die "overlapping table/pointer hints unexpectedly succeeded\n" if $? == 0;
require_re($overlap_hints, qr/overlapping manual table\/pointer hint/, 'overlapping hint diagnostic');

# Explicit mapper overrides must control Superchip semantics, not merely the
# mapper name printed in the header.  Forcing F8SC on an ordinary 8K image
# hides the physical low $100 bytes of both banks; forcing plain F8 on a ROM
# that contains SC-style accesses must suppress that interpretation.
my $forced_sc_s26 = File::Spec->catfile($tmp, 'forced_f8sc.s26');
run_ok($disas, '--mapper', 'f8sc', '-o', $forced_sc_s26,
   File::Spec->catfile($in, 'f8.bin'));
my $forced_sc = slurp($forced_sc_s26);
require_re($forced_sc, qr/^; mapper: F8SC \(override;/m,
   'forced F8SC mapper annotation');
require_re($forced_sc, qr/^; usage bytes: .*sc-hidden=512\b/m,
   'forced F8SC applies hidden-window semantics');

my $forced_plain_s26 = File::Spec->catfile($tmp, 'forced_f8.s26');
run_ok($disas, '--mapper', 'f8', '-o', $forced_plain_s26,
   File::Spec->catfile($in, 'f8sc.bin'));
my $forced_plain = slurp($forced_plain_s26);
require_re($forced_plain, qr/^; mapper: F8 \(override;/m,
   'forced plain F8 mapper annotation');
die "forced plain F8 still applied Superchip hidden-window semantics\n"
   if $forced_plain =~ /sc-hidden=[1-9]/ ||
      $forced_plain =~ /hidden by Superchip RAM window/i;

my $bad_mapper = `$disas --mapper f8 "@{[File::Spec->catfile($in, 'plain4k.bin')]}" 2>&1`;
die "incompatible mapper override unexpectedly succeeded\n" if $? == 0;
require_re($bad_mapper, qr/incompatible with 4096-byte input/, 'mapper-size contradiction');
my $bad_1k_layout = `$disas --mapper 1k "@{[File::Spec->catfile($in, 'plain2k.bin')]}" 2>&1`;
die "2K image unexpectedly accepted as forced 1K\n" if $? == 0;
require_re($bad_1k_layout, qr/incompatible with 2048-byte input/,
   'forced 1K rejects non-1K layout');
my $bad_fc_layout = `$disas --mapper fc "@{[File::Spec->catfile($in, 'dpc.bin')]}" 2>&1`;
die "10495-byte image unexpectedly accepted as forced FC\n" if $? == 0;
require_re($bad_fc_layout, qr/incompatible with 10495-byte input/,
   'forced FC rejects non-4K-multiple layout');
my $bad_wd_layout = `$disas --mapper wd "@{[File::Spec->catfile($in, 'wdsw_bad_dump.bin')]}" 2>&1`;
die "8195-byte WDSW layout unexpectedly accepted as forced WD\n" if $? == 0;
require_re($bad_wd_layout, qr/incompatible with 8195-byte input/, 'forced WD rejects WDSW layout');
my $bad_wdsw_layout = `$disas --mapper wdsw "@{[File::Spec->catfile($in, 'wd.bin')]}" 2>&1`;
die "8192-byte WD layout unexpectedly accepted as forced WDSW\n" if $? == 0;
require_re($bad_wdsw_layout, qr/incompatible with 8192-byte input/, 'forced WDSW rejects WD layout');
my $bad_ar_layout = `$disas --mapper ar "@{[File::Spec->catfile($in, 'plain4k.bin')]}" 2>&1`;
die "4K image unexpectedly accepted as forced AR\n" if $? == 0;
require_re($bad_ar_layout, qr/incompatible with 4096-byte input/,
   'forced AR rejects non-8448-multiple layout');
my $bad_origin = `$disas --origin 0:0xD001 "@{[File::Spec->catfile($in, 'plain4k.bin')]}" 2>&1`;
die "misaligned origin override unexpectedly succeeded\n" if $? == 0;
require_re($bad_origin, qr/not a valid page-aligned cartridge origin/, 'origin alignment diagnostic');

# Generated disassembly must be self-describing.  Development-roadmap labels
# such as A5/A7/H2 are intentionally forbidden in emitted commentary because
# those labels are not a stable public vocabulary.  The 0840 description's A6
# is the real address-line bit and is therefore explicitly exempt.
opendir(my $roadmap_dh, $out) or die "could not open $out: $!\n";
for my $roadmap_name (readdir($roadmap_dh)) {
   next if $roadmap_name !~ /\.s26\z/;
   my $roadmap_text = slurp(File::Spec->catfile($out, $roadmap_name));
   my $line_no = 0;
   for my $line (split(/\n/, $roadmap_text, -1)) {
      ++$line_no;
      next if $line !~ /^;/;
      my $check = $line;
      $check =~ s/\bA6\b//g if $line =~ /^; 0840 selectors:.*\bA6\b/;
      if ($check =~ /(?<!\$)\b(?:A[1-8]|H[1-9]|G[1-9])\b/) {
         die "roadmap label leaked into generated output $roadmap_name:$line_no: $line\n";
      }
   }
}
closedir($roadmap_dh);

opendir(my $sprite_wording_dh, $out) or die "could not open $out: $!\n";
for my $sprite_wording_name (readdir($sprite_wording_dh)) {
   next if $sprite_wording_name !~ /\.s26\z/;
   my $sprite_wording_text = slurp(File::Spec->catfile($out, $sprite_wording_name));
   die "redundant player-sprite wording leaked into $sprite_wording_name\n"
      if $sprite_wording_text =~ /player sprite/i;
}
closedir($sprite_wording_dh);

my $empty = File::Spec->catfile($tmp, 'empty.bin');
write_bin($empty, '');
my $empty_out = File::Spec->catfile($tmp, 'empty.s26');
my ($erc, $esig, $estdout, $estderr) =
   capture_command($disas, '-o', $empty_out, $empty);
$erc != 0 && $esig == 0 or die "empty input unexpectedly succeeded\n";
$estdout eq '' or die "empty-input failure wrote stdout\n";
$estderr eq "$empty: empty cartridge image\nFailure, disassembly not written\n"
   or die "wrong empty-input failure diagnostic:\n$estderr";
!-e $empty_out or die "empty-input failure created output\n";

print "vcsc-disas regression suite ok\n";
