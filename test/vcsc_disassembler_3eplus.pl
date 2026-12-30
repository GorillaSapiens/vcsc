#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 90
# expectstdout: vcsc-disassembler 3E+ ok
# expectexit: 0

use strict;
use warnings;
use File::Path qw(make_path);
use Cwd qw(abs_path);

my ($repo, $tmp) = @ARGV;
$repo = abs_path($repo);
make_path($tmp);
$tmp = abs_path($tmp);
my $example = "$repo/examples/07_diagnostics/bankswitching/3e+";
my $roundtrip = "$repo/disassembler/roundtrip.pl";

sub slurp {
   my ($path) = @_;
   open my $fh, '<:raw', $path or die "read $path: $!\n";
   return do { local $/; <$fh> };
}

sub run {
   my ($log, @command) = @_;
   my $pid = fork();
   defined $pid or die "fork: $!\n";
   if (!$pid) {
      open STDOUT, '>', $log or die "write $log: $!\n";
      open STDERR, '>&', \*STDOUT or die "redirect stderr: $!\n";
      exec @command or die "exec @command: $!\n";
   }
   waitpid($pid, 0) == $pid && $? == 0 or die "@command failed:\n" . slurp($log);
}

make_path("$tmp/signed", "$tmp/unsigned");
run("$tmp/build.log", "$repo/driver/vcsc", '-I', "$repo/libraries/vcs",
   "$example/3eplus_diagnostic.c26", '-o', "$tmp/signed/diagnostic.bin");
-s "$tmp/signed/diagnostic.bin" == 8192 or die "expected the 8 KiB diagnostic\n";
run("$tmp/signed.log", $^X, $roundtrip, "$tmp/signed", "$tmp/signed-output");
my $diagnostic = slurp("$tmp/signed-output/diagnostic.s26");
$diagnostic =~ /^; mapper: 3E\+ \(/m &&
   $diagnostic =~ /^; physical banks: 8 x 1024 bytes$/m &&
   $diagnostic =~ /^; reset\/power-on bank: 0 /m &&
   $diagnostic =~ /^; bank 5: .*origin \$1400/m &&
   $diagnostic =~ /^; bank 6: .*origin \$1800/m
   or die "3E+ diagnostic mapper, geometry, or decoded bank windows are wrong\n";

# Unsigned 64-bank image: exercise the entire selector byte, including $FF
# selecting ROM bank 63 in the currently executing window. The terminal JMP
# is reached only if two different windows alias the same 512-byte RAM bank
# with the correct upper-write/lower-read direction.
my $rom = chr(0x02) x (64 * 1024);
my $startup = pack('C*',
   0xa9, 0x01, 0x85, 0x3f,       # map ROM bank 1 into $1000
   0xa9, 0x7f, 0x85, 0x3e,       # map RAM bank 63 into $1400
   0xa9, 0xbf, 0x85, 0x3e,       # map the same RAM bank into $1800
   0xa9, 0x5a, 0x8d, 0x00, 0x16, # write $5a through $1600
   0xad, 0x00, 0x18, 0xc9, 0x5a, # read it back through $1800
   0xd0, 0x04,                   # otherwise halt in bank 0
   0xa9, 0xff, 0x85, 0x3f);      # replace the executing $1c00 window
substr($rom, 0, length($startup), $startup);
substr($rom, 0x3fa, 6, pack('v3', (0x1c00) x 3));
substr($rom, 1024, 3, pack('C*', 0x4c, 0x00, 0x10)); # JMP $1000
substr($rom, 63 * 1024 + length($startup), 3, pack('C*', 0x4c, 0x00, 0x10));
open my $fh, '>:raw', "$tmp/unsigned/selector.bin" or die "write ROM: $!\n";
print {$fh} $rom;
close $fh or die "close ROM: $!\n";
run("$tmp/unsigned.log", $^X, $roundtrip, '--mapper', '3e+',
   "$tmp/unsigned", "$tmp/unsigned-output");
my $selector = slurp("$tmp/unsigned-output/selector.s26");
$selector =~ /^; mapper: 3E\+ \(/m &&
   $selector =~ /^; physical banks: 64 x 1024 bytes$/m &&
   $selector =~ /^; bank 1: .*origin \$1000, score 100\b/m &&
   $selector =~ /^; bank 63: .*origin \$1C00, score 100\b/m
   or die "3E+ full-width selector or split RAM aliases did not trace correctly\n";

print "vcsc-disassembler 3E+ ok\n";
