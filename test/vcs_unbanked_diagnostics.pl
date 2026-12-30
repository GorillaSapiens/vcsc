#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 180
# expectstdout: 2K and 4K diagnostic mapper inference and Stella raster passed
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

my $example = "$repo/examples/07_diagnostics/bankswitching/unbanked";
my $stella = find_executable($ENV{VCSC_STELLA} || $ENV{STELLA} || 'stella')
   or die "set VCSC_STELLA or STELLA to a Stella executable\n";
my $xvfb = find_executable($ENV{VCSC_XVFB} || $ENV{XVFB} || 'Xvfb')
   or die "set VCSC_XVFB or XVFB to an Xvfb executable\n";

sub find_executable {
   my ($name) = @_;
   for my $path ($name =~ m{/} ? ($name) : map { File::Spec->catfile($_, $name) } File::Spec->path()) {
      return abs_path($path) if -f $path && -x $path;
   }
   return;
}

sub slurp {
   my ($path) = @_;
   open my $fh, '<:raw', $path or die "read $path: $!\n";
   return do { local $/; <$fh> };
}

sub write_rom {
   my ($path, $bytes) = @_;
   open my $fh, '>:raw', $path or die "write $path: $!\n";
   print {$fh} $bytes;
   close $fh or die "close $path: $!\n";
}

sub run_logged {
   my ($log, @cmd) = @_;
   my $pid = fork();
   defined $pid or die "fork: $!\n";
   if (!$pid) {
      open STDOUT, '>', $log or die "write $log: $!\n";
      open STDERR, '>&', \*STDOUT or die "redirect stderr: $!\n";
      exec @cmd or die "exec @cmd: $!\n";
   }
   waitpid($pid, 0) == $pid && $? == 0 or die "@cmd failed:\n" . slurp($log);
}

my @carts = (['2k', '2K', 2048], ['4k', '4K', 4096]);
make_path("$tmp/roms", "$tmp/unsigned");
for my $cart (@carts) {
   my ($name, $mapper, $size) = @$cart;
   $cart->[3] = "$tmp/roms/$name.bin";
   my $map = "$tmp/$name.map";
   run_logged("$tmp/$name.build.log", "$repo/driver/vcsc", '-I', "$repo/libraries/vcs",
      '-Map', $map, "$example/${name}_diagnostic.c26", '-o', $cart->[3]);
   my $rom = slurp($cart->[3]);
   length($rom) == $size && substr($rom, -8, 4) eq "$mapper\0\0"
      or die "$mapper: wrong size or mapper signature\n";

   # Remove only the signature (including the unused NMI vector), leaving
   # RESET/IRQ and all the executable bytes intact.
   substr($rom, -8, 4, "\xff" x 4);
   write_rom("$tmp/unsigned/$name.bin", $rom);

   # Exercise the real FAIL branch by corrupting the DATA startup byte in a
   # copy. The normal build and its source need no test-only override.
   my ($load) = slurp($map) =~ /DATA\.__vcsc_object\$boot_data load=\$([A-Fa-f0-9]+)\b/;
   defined $load or die "$mapper: no load address for boot_data\n";
   my $offset = hex($load) - (65536 - $size);
   $offset >= 0 && $offset < $size - 8 && substr($rom, $offset, 1) eq "\x5a"
      or die "$mapper: boot_data is not the expected ROM byte\n";
   $rom = slurp($cart->[3]);
   substr($rom, $offset, 1, "\0");
   $cart->[4] = "$tmp/$name-fail.bin";
   write_rom($cart->[4], $rom);
}

for my $case (['signed', 'roms'], ['blind', 'roms', '--ignore-signature'],
              ['unsigned', 'unsigned', '--ignore-signature']) {
   my ($name, $input, @options) = @$case;
   my $output = "$tmp/disas-$name";
   run_logged("$tmp/$name.roundtrip.log", $^X, "$repo/disassembler/roundtrip.pl",
      @options, "$tmp/$input", $output);
   for my $cart (@carts) {
      my ($stem, $mapper) = @$cart;
      my ($actual) = slurp("$output/$stem.s26") =~ /^; mapper: ([^\r\n]+)/m;
      defined($actual) && $actual =~ /^unbanked \Q$mapper\E \(/
         or die "$name: expected unbanked $mapper, got " . ($actual // 'no mapper') . "\n";
   }
}

my (undef, $display) = vcsc_reserve_x_display(350, 30);
my $xpid = fork();
defined $xpid or die "fork Xvfb: $!\n";
if (!$xpid) {
   open STDOUT, '>', "$tmp/xvfb.log" or die "write Xvfb log: $!\n";
   open STDERR, '>&', \*STDOUT or die "redirect Xvfb stderr: $!\n";
   exec $xvfb, $display, '-ac', '-screen', '0', '1024x768x24' or die "exec Xvfb: $!\n";
}
my $owner = $$;
END {
   if (defined($owner) && $$ == $owner) {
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

for my $cart (@carts) {
   my ($stem, $mapper, undef, $pass_rom, $fail_rom) = @$cart;
   for my $case (['pass', $pass_rom], ['fail', $fail_rom]) {
      my ($result, $rom) = @$case;
      my $name = "$stem-$result";
      my $snap = "$tmp/snap-$name";
      run_logged("$tmp/$name.stella.log", vcsc_stella_capture_launcher($repo, $stella),
         vcsc_stella_palette_args($repo, "$tmp/user-$name"), '-video', 'software',
         '-audio.enabled', '0', '-format', 'NTSC', '-bs', $mapper,
         '--capture-frames', '20-24', '--capture-dir', $snap, $rom);
      for my $frame (20..24) {
         my $png = sprintf '%s/frame_%08d.png', $snap, $frame;
         run_logged("$tmp/$name-$frame.grade.log", $^X,
            "$repo/test/stella_grade_bank_snapshot.pl", $png, $result, $mapper);
      }
      vcsc_stella_check_frame_period($snap, 20, 24, 262);
   }
}

print "2K and 4K diagnostic mapper inference and Stella raster passed\n";
