#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 180
# expectstdout: 3E+ diagnostic PASS/FAIL raster and frame timing passed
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

my $example = "$repo/examples/07_diagnostics/bankswitching/3e+";
my $source = "$example/3eplus_diagnostic.c26";
my $stella = find_executable($ENV{VCSC_STELLA} || $ENV{STELLA} || 'stella')
   or die "set VCSC_STELLA or STELLA to a Stella executable\n";
my $xvfb = find_executable($ENV{VCSC_XVFB} || $ENV{XVFB} || 'Xvfb')
   or die "set VCSC_XVFB or XVFB to an Xvfb executable\n";

sub find_executable {
   my ($name) = @_;
   my @paths = $name =~ m{/} ? ($name) : map { File::Spec->catfile($_, $name) } File::Spec->path();
   for my $path (@paths) {
      return abs_path($path) if -f $path && -x $path;
   }
   return;
}

sub slurp {
   my ($path) = @_;
   open my $fh, '<', $path or die "read $path: $!\n";
   return do { local $/; <$fh> };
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

# Exercise the same renderer on an actual probe mismatch, without adding a
# force-fail branch to the example ROM. Only the expected probe value changes.
my $bad_source = "$tmp/3eplus_fail.c26";
my $bad = slurp($source);
$bad =~ s/if \(probe1\(\) != 0x01\)/if (probe1() != 0x00)/
   or die "cannot inject probe mismatch\n";
$bad =~ s@"\.\./splash\.c26"@"$example/../splash.c26"@
   or die "cannot resolve splash from the temporary source\n";
open my $out, '>', $bad_source or die "write $bad_source: $!\n";
print {$out} $bad;
close $out or die "close $bad_source: $!\n";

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

for my $case (['pass', $source], ['fail', $bad_source]) {
   my ($name, $input) = @$case;
   my $rom = "$tmp/$name.bin";
   my $map = "$tmp/$name.map";
   run_logged("$tmp/$name.build.log", "$repo/driver/vcsc", '-I', "$repo/libraries/vcs",
      '-I', $example, '-Map', $map, $input, '-o', $rom);
   -s $rom == 8192 or die "$name: expected an 8 KiB 3E+ ROM\n";
   slurp($map) =~ /RODATA\.bank7\.__vcsc_object\$status_glyphs load=\$1000 size=\$0080\b/
      or die "$name: big glyph table moved from the segment-0 font window\n";
   my $snap = "$tmp/snap-$name";
   run_logged("$tmp/$name.stella.log", vcsc_stella_capture_launcher($repo, $stella),
      vcsc_stella_palette_args($repo, "$tmp/user-$name"), '-video', 'software',
      '-audio.enabled', '0', '-format', 'NTSC', '-bs', '3E+',
      '--capture-frames', '20-24', '--capture-dir', $snap, $rom);
   vcsc_stella_check_frame_period($snap, 20, 24, 262);
   for my $frame (20..24) {
      my $png = sprintf '%s/frame_%08d.png', $snap, $frame;
      run_logged("$tmp/$name-$frame.grade.log", $^X,
         "$repo/test/stella_grade_bank_snapshot.pl", $png, $name, '3E+');
   }
}

print "3E+ diagnostic PASS/FAIL raster and frame timing passed\n";
