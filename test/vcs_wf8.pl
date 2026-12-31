#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 180
# expectstdout: WF8 mapper diagnostic passed
# expectexit: 0
# This file is covered under CC0-1.0. See examples/LICENSE.txt.

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
use File::Spec;

my ($repo, $tmp) = @ARGV;
$repo = abs_path($repo);
make_path($tmp);
$tmp = abs_path($tmp);
require "$repo/test/stella_test_lib.pl";

sub slurp {
   open my $fh, '<:raw', $_[0] or die "read $_[0]: $!\n";
   local $/;
   return <$fh> // '';
}

sub write_file {
   open my $fh, '>:raw', $_[0] or die "write $_[0]: $!\n";
   print {$fh} $_[1];
   close $fh or die "close $_[0]: $!\n";
}

sub run {
   run_expect(0, @_);
}

sub run_expect {
   my $status = shift;
   my ($log, @cmd) = @_;
   my $pid = fork();
   defined($pid) or die "fork: $!\n";
   if (!$pid) {
      open STDOUT, '>', $log or die "write $log: $!\n";
      open STDERR, '>&', \*STDOUT or die "redirect: $!\n";
      exec @cmd or die "exec @cmd: $!\n";
   }
   waitpid($pid, 0) == $pid && $? == ($status << 8) or die "@cmd failed (see $log)\n" . slurp($log);
}

sub symbol {
   my ($map, $name) = @_;
   $map =~ /^\s*\$([0-9A-F]{4})\s+\Q$name\E\b/m or die "missing symbol $name\n";
   return hex($1);
}

sub dump_byte {
   my ($text, $address) = @_;
   while ($text =~ /^:([0-9A-F]{2})([0-9A-F]{4})00([0-9A-F]+)$/mg) {
      my ($len, $base, $data) = (hex($1), hex($2), $3);
      return hex(substr($data, 2 * ($address - $base), 2)) if $address >= $base && $address < $base + $len;
   }
   die sprintf "missing stop dump for \$%04X\n", $address;
}

my $example = "$repo/examples/07_diagnostics/bankswitching/wf8";
my $driver = "$repo/driver/vcsc";
my $disas = "$repo/disassembler/vcsc-disas";
my $sim = "$repo/simulator/vcsc-sim";
my $roundtrip = "$repo/disassembler/roundtrip.pl";
make_path("$tmp/signed", "$tmp/unsigned");
my $rom = "$tmp/signed/wf8.bin";
my $map = "$tmp/wf8.map";
run("$tmp/build.log", $driver, '-I', "$repo/libraries/vcs", '-Map', $map,
   "$example/wf8_diagnostic.c26", '-o', $rom);
my $bytes = slurp($rom);
my $layout = slurp($map);
length($bytes) == 8192 && substr($bytes, -8, 4) eq "WF8\0" &&
$layout =~ /^\s+bank0\s+file-index=0\b.*cpu=\$F000.*mode=wf8-write.*startup=yes/m &&
$layout =~ /^\s+bank1\s+file-index=1\b.*cpu=\$F000.*mode=wf8-write/m
   or die "WF8 file order, signature or bank topology is wrong\n";

my $stop = sprintf('--stop-pc=0x%04X', symbol($layout, 'draw_result'));
my $trap = sprintf('--trap-stack-push=0x0100-0x%04X', 0xff + symbol($layout, '__call_stack_start'));
for my $start (0, 1) {
   my $log = "$tmp/start-$start.log";
   run($log, $sim, '--map', $map, '--vcs-riot', "--start-bank=$start", $stop,
      '--pc-bank=0', '--max-cycles=100000', '--dump-on-stop', '--trace=2', $trap, $rom);
   my $trace = slurp($log);
   my @values = $trace =~ /^write \$([0-9a-f]{2}) -> \$1ff8$/mg;
   join(',', @values) eq '00,04,00,04,00' &&
   dump_byte($trace, symbol($layout, 'failure')) == 0 &&
   dump_byte($trace, symbol($layout, 'calls')) == 4
      or die "WF8 reset or nested source bank restoration failed (see $log)\n";
}

my $stripped = $bytes;
substr($stripped, -8, 4, "\xFF" x 4);
write_file("$tmp/unsigned/wf8.bin", $stripped);
for my $case (['signed', 'signed'], ['signed-blind', 'signed', '--ignore-signature'],
              ['unsigned-auto', 'unsigned'], ['unsigned-blind', 'unsigned', '--ignore-signature'],
              ['forced', 'unsigned', '--mapper', 'wf8']) {
   my ($name, $input, @options) = @$case;
   run("$tmp/$name.roundtrip.log", $^X, $roundtrip, @options, "$tmp/$input", "$tmp/$name-out");
   my $text = slurp("$tmp/$name-out/wf8.s26");
   $text =~ /^; mapper: WF8 \(/m &&
   slurp("$tmp/$name-out/wf8.bin") eq ($input eq 'signed' ? $bytes : $stripped)
      or die "WF8 was not identified or reassembled exactly ($name)\n";
   next if $name eq 'signed' || $name eq 'forced';
   $text =~ /WF8 bit-2 writes to \$1FF8 changed instruction fetches in both directions/
      or die "WF8 signature-blind detection lacked its switched-fetch evidence ($name)\n";
}

# Test bus semantics with distinct ROM bytes and executable continuations.
# $05 sets bit 2 via a mirrored write. Reads of both addresses must leave
# bank 1 in place; $08 clears bit 2 despite setting bit 3.
my $bus = "\x02" x 8192;
substr($bus, 0x100, 5, pack('H*', 'a9058df8ff'));
my $away = pack('H*', 'adf8ffadf91fa2088ef8ff');
substr($bus, 0x1105, length($away), $away);
substr($bus, 0x105 + length($away), 7, pack('H*', 'a95a85804c50f1'));
substr($bus, 0x150, 3, pack('H*', '4c50f1'));
substr($bus, 0xffc, 2, pack('v', 0xf100));
write_file("$tmp/bus.bin", $bus);
run("$tmp/bus.log", $sim, '--map', $map, '--stop-pc=0xF150', '--pc-bank=0',
   '--max-cycles=2000', '--dump-on-stop', "$tmp/bus.bin");
dump_byte(slurp("$tmp/bus.log"), 0x80) == 0x5a or die "WF8 write/read port semantics failed\n";
run("$tmp/bus-disas.log", $disas, '--ignore-signature', '-o', "$tmp/bus.s26", "$tmp/bus.bin");
slurp("$tmp/bus.s26") =~ /^; mapper: WF8 \(/m or die "WF8 mirrored writes were not inferred\n";
substr($bus, 0x1108, 1, "\x8d"); # Turn LDA $1FF9 into STA $1FF9.
write_file("$tmp/rom-write.bin", $bus);
run_expect(1, "$tmp/rom-write.log", $sim, '--map', $map, '--max-cycles=2000', "$tmp/rom-write.bin");
slurp("$tmp/rom-write.log") =~ /write to read-only cartridge memory at \$1FF9/
   or die "WF8 incorrectly accepted \$1FF9 as a write port\n";

# A real F8 selector pair must still win, even with a WF8-looking $04 store.
my $f8 = "\x02" x 8192;
substr($f8, 0x080, 1, "\xff"); # Not a Superchip image with duplicate RAM windows.
substr($f8, 0x1080, 1, "\xff");
substr($f8, 0x100, 8, pack('H*', 'a9048df81fadf91f'));
substr($f8, 0x1108, 3, pack('H*', 'adf81f'));
substr($f8, 0x10b, 3, pack('H*', '4c00f1'));
substr($f8, 0xffc, 2, pack('v', 0xf100));
substr($f8, 0x1ffc, 2, pack('v', 0xf108));
write_file("$tmp/f8.bin", $f8);
run("$tmp/f8.log", $disas, '--ignore-signature', '-o', "$tmp/f8.s26", "$tmp/f8.bin");
slurp("$tmp/f8.s26") =~ /^; mapper: F8 \(/m or die "F8 hotspot decoy was misidentified\n";

sub find_executable {
   my ($name) = @_;
   my @paths = $name =~ m{/} ? ($name) : map { File::Spec->catfile($_, $name) } File::Spec->path();
   for my $path (@paths) {
      return abs_path($path) if -f $path && -x $path;
   }
   die "cannot find $name\n";
}
my $stella = find_executable($ENV{VCSC_STELLA} || $ENV{STELLA} || 'stella');
my $xvfb = find_executable($ENV{VCSC_XVFB} || $ENV{XVFB} || 'Xvfb');
my ($display_num, $display) = vcsc_reserve_x_display(350, 30);
my $owner = $$;
my $xpid = fork();
defined($xpid) or die "fork Xvfb: $!\n";
if (!$xpid) {
   open STDOUT, '>', "$tmp/xvfb.log" or die $!;
   open STDERR, '>&', \*STDOUT or die $!;
   exec $xvfb, $display, '-ac', '-screen', '0', '1024x768x24' or die "exec Xvfb: $!\n";
}
END {
   if ($xpid && $$ == $owner) {
      local $?;
      kill 'TERM', $xpid;
      waitpid($xpid, 0);
      vcsc_release_x_displays();
   }
}
vcsc_xvfb_assert_ready($display, $xpid);
local $ENV{DISPLAY} = $display;
local $ENV{XAUTHORITY} = '/dev/null';
local $ENV{SDL_AUDIODRIVER} = 'dummy';
local $ENV{VCSC_KEEP_RAWSTREAM} = 1;
my $bad = slurp("$example/wf8_diagnostic.c26");
$bad =~ s/away_probe\(\) != 0xbeef/away_probe() != 0xbe00/ or die "cannot inject WF8 probe mismatch\n";
$bad =~ s@"\.\./(splash\.c26|unbanked/status_font\.c26)"@"$example/../$1"@g;
write_file("$tmp/fail.c26", $bad);
run("$tmp/fail.build.log", $driver, '-I', "$repo/libraries/vcs", "$tmp/fail.c26", '-o', "$tmp/fail.bin");
for my $case (['pass', $rom], ['fail', "$tmp/fail.bin"]) {
   my ($result, $input) = @$case;
   my $snap = "$tmp/snap-$result";
   run("$tmp/$result.stella.log", vcsc_stella_capture_launcher($repo, $stella),
      vcsc_stella_palette_args($repo, "$tmp/user-$result"), '-video', 'software',
      '-audio.enabled', '0', '-format', 'NTSC', '-bs', 'WF8',
      '--capture-frames', '20-24', '--capture-dir', $snap, $input);
   vcsc_stella_check_frame_period($snap, 20, 24, 262);
   for my $frame (20 .. 24) {
      run("$tmp/$result-$frame.grade.log", $^X, "$repo/test/stella_grade_bank_snapshot.pl",
         sprintf('%s/frame_%08d.png', $snap, $frame), $result, 'WF8');
   }
}

print "WF8 mapper diagnostic passed\n";
