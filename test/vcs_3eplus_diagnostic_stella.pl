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

sub map_symbol {
   my ($map, $name) = @_;
   $map =~ /^\s*\$([0-9A-F]{4})\s+\Q$name\E\b/m or die "missing map symbol $name\n";
   return hex($1);
}

sub dump_byte {
   my ($trace, $addr) = @_;
   while ($trace =~ /^:([0-9A-F]{2})([0-9A-F]{4})00([0-9A-F]+)$/mg) {
      my ($len, $base, $data) = (hex($1), hex($2), $3);
      return hex(substr($data, 2 * ($addr - $base), 2)) if $addr >= $base && $addr < $base + $len;
   }
   die sprintf "no stop dump for address \$%04X\n", $addr;
}

# Change the expected result of each real probe, not the displayed result.
my @cases = (['pass', $source, 'pass', 0]);
for my $fault (['bankcall', 'if (probe1() != 0x01)', 'if (probe1() != 0x00)', 0x01],
               ['swapram', 'swapram_probe[511] == 0xa5', 'swapram_probe[511] == 0x00', 0x30]) {
   my ($name, $from, $to, $code) = @$fault;
   my $bad_source = "$tmp/3eplus_fail_$name.c26";
   my $bad = slurp($source);
   $bad =~ s/\Q$from\E/$to/ or die "cannot inject $name probe mismatch\n";
   $bad =~ s@"\.\./splash\.c26"@"$example/../splash.c26"@
      or die "cannot resolve splash from the temporary source\n";
   open my $out, '>', $bad_source or die "write $bad_source: $!\n";
   print {$out} $bad;
   close $out or die "close $bad_source: $!\n";
   push @cases, ["fail-$name", $bad_source, 'fail', $code];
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

for my $case (@cases) {
   my ($name, $input, $result, $code) = @$case;
   my $rom = "$tmp/$name.bin";
   my $map = "$tmp/$name.map";
   run_logged("$tmp/$name.build.log", "$repo/driver/vcsc", '-I', "$repo/libraries/vcs",
      '-I', $example, '-Map', $map, $input, '-o', $rom);
   -s $rom == 8192 or die "$name: expected an 8 KiB 3E+ ROM\n";
   my $layout = slurp($map);
   $layout =~ /RODATA\.bank7\.__vcsc_object\$status_glyphs load=\$1000 size=\$0080\b/
      or die "$name: big glyph table moved from the segment-0 font window\n";
   $layout =~ /\$swapram_probe logical=\$1FE00 swapram-bank=255 swapram-offset=\$0000 size=\$0200\b/ &&
   $layout =~ /CODE\.bank0\.__vcsc_function\$probe_swapram load=\$1[C-F][0-9A-F]{2}\b/
      or die "$name: swapram probe lost selector \$FF or startup ROM placement\n";

   # Trace the exact visible ROM. Being able to read back the data would not
   # by itself distinguish an erroneous segment-1 select from segment 3.
   my $sim_log = "$tmp/$name.sim.log";
   my $stop = sprintf('--stop-pc=0x%04X', map_symbol($layout, 'draw_result'));
   my $trap = sprintf('--trap-stack-push=0x0100-0x%04X', 0xff + map_symbol($layout, '__call_stack_start'));
   run_logged($sim_log, "$repo/simulator/vcsc-sim", '--map', $map, '--vcs-riot', '--max-cycles=100000',
      $stop, '--pc-bank=4', '--dump-on-stop', '--trace=2', $trap, $rom);
   my $trace = slurp($sim_log);
   my @selectors = $trace =~ /^write \$([0-9a-f]{2}) -> \$003e$/mg;
   join(',', @selectors) eq 'ff,ff,ff,ff' &&
   $trace =~ /^write \$5a -> \$1e00$/m && $trace =~ /^write \$a5 -> \$1fff$/m &&
   dump_byte($trace, map_symbol($layout, 'failure')) == $code &&
   dump_byte($trace, map_symbol($layout, 'call_count')) == 21
      or die "$name: RAM/ROM probes did not reach the expected result (see $sim_log)\n";

   my $snap = "$tmp/snap-$name";
   run_logged("$tmp/$name.stella.log", vcsc_stella_capture_launcher($repo, $stella),
      vcsc_stella_palette_args($repo, "$tmp/user-$name"), '-video', 'software',
      '-audio.enabled', '0', '-format', 'NTSC', '-bs', '3E+',
      '--capture-frames', '20-24', '--capture-dir', $snap, $rom);
   vcsc_stella_check_frame_period($snap, 20, 24, 262);
   for my $frame (20..24) {
      my $png = sprintf '%s/frame_%08d.png', $snap, $frame;
      run_logged("$tmp/$name-$frame.grade.log", $^X,
         "$repo/test/stella_grade_bank_snapshot.pl", $png, $result, '3E+');
   }
}

print "3E+ diagnostic PASS/FAIL raster and frame timing passed\n";
