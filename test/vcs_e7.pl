#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 180
# expectstdout: E7 mapper diagnostic passed
# expectexit: 0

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

sub run_expect {
   my ($status, $log, @cmd) = @_;
   my $pid = fork();
   defined($pid) or die "fork: $!\n";
   if (!$pid) {
      open STDOUT, '>', $log or die "write $log: $!\n";
      open STDERR, '>&', \*STDOUT or die "redirect: $!\n";
      exec @cmd or die "exec @cmd: $!\n";
   }
   waitpid($pid, 0) == $pid && $? == ($status << 8)
      or die "@cmd failed (see $log)\n" . substr(slurp($log), 0, 4096);
}

sub run { run_expect(0, @_); }

sub symbol {
   my ($map, $name) = @_;
   $map =~ /^\s*\$([0-9A-F]{4})\s+\Q$name\E\b/m or die "missing symbol $name\n";
   return hex($1);
}

sub dump_byte {
   my ($log, $address) = @_;
   while ($log =~ /^:([0-9A-F]{2})([0-9A-F]{4})00([0-9A-F]+)$/mg) {
      my ($len, $base, $data) = (hex($1), hex($2), $3);
      return hex(substr($data, 2 * ($address - $base), 2)) if $address >= $base && $address < $base + $len;
   }
   die sprintf "missing stop dump for \$%04X\n", $address;
}

my $example = "$repo/examples/07_diagnostics/bankswitching/e7";
my $driver = "$repo/driver/vcsc";
my $sim = "$repo/simulator/vcsc-sim";
my $roundtrip = "$repo/disassembler/roundtrip.pl";
make_path("$tmp/signed", "$tmp/unsigned");
my $rom = "$tmp/signed/e7.bin";
my $map = "$tmp/e7.map";
run("$tmp/build.log", $driver, '-I', "$repo/libraries/vcs", '-Map', $map,
   "$example/e7_diagnostic.c26", '-o', $rom);
my $bytes = slurp($rom);
my $layout = slurp($map);
length($bytes) == 16384 && substr($bytes, -8, 4) eq "E7\0\0" &&
substr($bytes, 0x3800, 512) eq "\xff" x 512 &&
$layout =~ /^\s+bank7\s+file-index=7.*image-offset=\$0200 link=\$1A00 cpu=\$1A00 map-size=\$0600.*startup=yes/m
   or die "invalid E7 ROM geometry, signature, or hidden fixed-bank prefix\n";
for my $bank (0 .. 6) {
   $layout =~ /^\s+bank$bank\s+file-index=$bank.*link=\$1000 cpu=\$1000 map-size=\$0800/m &&
   substr($bytes, $bank * 0x800 + 0x750, 0x80) eq "\xff" x 0x80
      or die "E7 lower bank $bank unexpectedly holds a copy of the fixed trampoline or bridge\n";
}

my $stop = sprintf('--stop-pc=0x%04x', symbol($layout, 'draw_result'));
my $trap = sprintf('--trap-stack-push=0x0100-0x%04x', 0xff + symbol($layout, '__call_stack_start'));
for my $start (0 .. 7) {
   my $log = "$tmp/start-$start.log";
   run($log, $sim, '--map', $map, '--vcs-riot', "--start-bank=$start", '--split-fill=0xa5',
      $stop, '--pc-bank=0', '--max-cycles=100000', '--trace=3', '--dump-on-stop', $trap, $rom);
   my $trace = slurp($log);
   dump_byte($trace, symbol($layout, 'failure')) == 0 &&
   dump_byte($trace, symbol($layout, '_vcsc_e7_lower')) == 0
      or die "E7 restoration or RAM test failed starting in lower mapping $start\n";
   for my $bank (1 .. 6) {
      $trace =~ /^read \$10[0-9a-f]{2} \[file-bank=$bank bank$bank\]/m
         or die "E7 didn't execute in lower bank $bank\n";
   }
   $trace =~ /read \$1400 .* -> \$91/ && $trace =~ /read \$17ff .* -> \$29/ &&
   $trace =~ /read \$1900 .* -> \$44/ && $trace =~ /read \$19ff .* -> \$88/
      or die "E7 lower RAM and upper page 3 did not survive the bank calls\n";
}

my $stripped = $bytes;
substr($stripped, -8, 4, "\xff" x 4);
write_file("$tmp/unsigned/e7.bin", $stripped);
for my $case (['declared', 'signed'], ['blind', 'signed', '--ignore-signature'],
              ['stripped', 'unsigned'], ['stripped-blind', 'unsigned', '--ignore-signature']) {
   my ($name, $input, @opts) = @$case;
   run("$tmp/$name.log", $^X, $roundtrip, @opts, "$tmp/$input", "$tmp/$name-out");
   my $text = slurp("$tmp/$name-out/e7.s26");
   $text =~ /^; mapper: E7 \(/m &&
   ($name eq 'declared' || $text =~ /E7 switched lower ROM fetch and split-alias readback in both RAM windows/) &&
   $text =~ /^; hypothesis bank coverage: E7 complete required=8 explained=8 /m &&
   slurp("$tmp/$name-out/e7.bin") eq ($input eq 'signed' ? $bytes : $stripped)
      or die "E7 mapper evidence or byte-exact reassembly failed ($name)\n";
}

# Reset into a small fixed-ROM bus test. Mirrored read selectors enable RAM;
# mirrored writes and reads hit matching cells without touching the console.
my $payload = pack('H*', 'ad e7 ff ad eb 3f a9 5a 8d ff f3 8d ff 38 ad ff f7 85 80 ad ff 39 85 81 4c 50 1a' =~ s/ //gr);
my $bus = $bytes;
substr($bus, 0x3a00, length($payload), $payload);
substr($bus, 0x3ffc, 2, pack('v', 0x1a00));
write_file("$tmp/bus.bin", $bus);
run("$tmp/bus.log", $sim, '--map', $map, '--stop-pc=0x1a50', '--pc-bank=7',
   '--max-cycles=2000', '--dump-on-stop', "$tmp/bus.bin");
dump_byte(slurp("$tmp/bus.log"), 0x80) == 0x5a && dump_byte(slurp("$tmp/bus.log"), 0x81) == 0x5a
   or die "E7 mirrored selector or RAM alias failed\n";
for my $case ([0x3a08, 0xad, 'read from', 'write', 'F3FF'], [0x3a0e, 0x8d, 'write to', 'read', 'F7FF'],
              [0x3a0b, 0xad, 'read from', 'write', '38FF'], [0x3a13, 0x8d, 'write to', 'read', '39FF']) {
   my ($off, $opcode, $direction, $port, $address) = @$case;
   my $bad = $bus;
   substr($bad, $off, 1, chr($opcode));
   write_file("$tmp/bad-bus.bin", $bad);
   run_expect(1, "$tmp/bad-bus.log", $sim, '--map', $map, '--max-cycles=2000', "$tmp/bad-bus.bin");
   index(slurp("$tmp/bad-bus.log"), "$direction E7 RAM $port alias at \$$address") >= 0
      or die "E7 wrong-direction RAM access at \$$address did not trap\n";
}

sub find_executable {
   my ($name) = @_;
   for my $path ($name =~ m{/} ? ($name) : map { File::Spec->catfile($_, $name) } File::Spec->path()) {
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
for my $case (['pass', $rom], ['fail-ram', 'upper_write_last := 0x88', 'upper_write_last := 0x89'],
              ['fail-rom', 'return 0x76', 'return 0x77']) {
   my ($name, $input, $replacement) = @$case;
   if (defined $replacement) {
      my $bad = slurp("$example/e7_diagnostic.c26");
      $bad =~ s/\Q$input\E/$replacement/ or die "cannot inject E7 $name mismatch\n";
      $bad =~ s@"((?:\.\./)?(?:splash\.c26|unbanked/status_font\.c26|cart_type_font\.c26))"@"$example/$1"@g;
      write_file("$tmp/$name.c26", $bad);
      $input = "$tmp/$name.bin";
      run("$tmp/$name-build.log", $driver, '-I', "$repo/libraries/vcs", "$tmp/$name.c26", '-o', $input);
   }
   my $snap = "$tmp/snap-$name";
   run("$tmp/$name-stella.log", vcsc_stella_capture_launcher($repo, $stella),
      vcsc_stella_palette_args($repo, "$tmp/user-$name"), '-video', 'software',
      '-audio.enabled', '0', '-format', 'NTSC', '-bs', 'E7',
      '--capture-frames', '20-24', '--capture-dir', $snap, $input);
   vcsc_stella_check_frame_period($snap, 20, 24, 262);
   for my $frame (20 .. 24) {
      run("$tmp/$name-$frame-grade.log", $^X, "$repo/test/stella_grade_bank_snapshot.pl",
         sprintf('%s/frame_%08d.png', $snap, $frame), $name eq 'pass' ? 'pass' : 'fail', 'E7');
   }
}

print "E7 mapper diagnostic passed\n";
