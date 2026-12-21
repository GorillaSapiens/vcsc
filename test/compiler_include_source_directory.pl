#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: compile
# expectexit: 0
# expectstdout: include source directory search passed
# expectstderrexact:

use strict;
use warnings;
use Cwd qw(abs_path getcwd);
use File::Path qw(make_path);
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);

my $repo = shift @ARGV // die "usage: $0 REPO TMP\n";
my $tmp  = shift @ARGV // die "usage: $0 REPO TMP\n";
$repo = abs_path($repo) // die "could not resolve repo root\n";
make_path($tmp);
$tmp = abs_path($tmp) // die "could not resolve temp dir\n";

my $cc1 = File::Spec->catfile($repo, 'compiler', 'vcsc-cc1');
my $inc = File::Spec->catdir($repo, 'test');
-x $cc1 or die "missing compiler: $cc1\n";

sub write_text {
   my ($path, $text) = @_;
   my ($dir) = $path =~ m{\A(.*)/[^/]+\z};
   make_path($dir) if defined $dir && !-d $dir;
   open(my $fh, '>', $path) or die "write $path: $!\n";
   print {$fh} $text;
   close($fh);
}

sub run_capture {
   my (@cmd) = @_;
   my $err = gensym;
   my $pid = open3(my $in, my $out, $err, @cmd);
   close($in);
   local $/;
   my $stdout = <$out> // '';
   my $stderr = <$err> // '';
   waitpid($pid, 0);
   return ($? >> 8, $? & 127, $stdout, $stderr, join(' ', @cmd));
}

write_text("$tmp/helper.c26", "alias TOP_SELECTED 1\nalias INNER_SELECTED 1\n");
write_text("$tmp/inner/child.c26", "include \"helper.c26\"\n");
write_text("$tmp/cwd_only.c26", "alias CWD_ONLY 9\n");
write_text("$tmp/sub/helper.c26", "alias TOP_SELECTED 2\n");
write_text("$tmp/sub/inner/helper.c26", "alias INNER_SELECTED 3\n");
write_text("$tmp/sub/inner/child.c26", "include \"helper.c26\"\n");
write_text("$tmp/sub/main.c26", <<'SRC');
include "machine_6502.c26"
include "helper.c26"
include "inner/child.c26"
include "cwd_only.c26"

uint8_t value;

void main(void) {
#if TOP_SELECTED == 2 && INNER_SELECTED == 3 && CWD_ONLY == 9
   value := 14;
#else
   value := 1;
#endif
}
SRC

my $old = getcwd();
chdir($tmp) or die "chdir $tmp: $!\n";
my ($exit, $sig, $stdout, $stderr, $cmd) =
   run_capture($cc1, '-quiet', '-I', $inc, 'sub/main.c26', '-o', "$tmp/out.s26");
chdir($old) or die "chdir $old: $!\n";
die "compiler failed exit=$exit signal=$sig\n$cmd\n$stdout$stderr" if $exit || $sig;
die "compiler wrote stderr:\n$stderr" if $stderr ne '';

open(my $out, '<', "$tmp/out.s26") or die "open out.s26: $!\n";
local $/;
my $asm = <$out>;
close($out);
die "include search did not select source-relative helpers\n$asm"
   if $asm !~ /lda\s+#\$0e/;

print "include source directory search passed\n";
