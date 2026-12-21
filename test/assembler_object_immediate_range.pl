#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: object immediate and zero-page operand ranges are rejected
# expectexit: 0

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);

sub write_file {
   my($path,$text)=@_;
   open(my $fh,'>:raw',$path) or die "write $path: $!\n";
   print {$fh} $text or die "write $path: $!\n";
   close($fh) or die "close $path: $!\n";
}

sub run_capture {
   my(@cmd)=@_;
   my $err=gensym;
   my $pid=open3(my $in,my $out,$err,@cmd);
   close($in);
   local $/;
   my $stdout=<$out> // '';
   my $stderr=<$err> // '';
   waitpid($pid,0);
   return ($? >> 8,$? & 127,$stdout,$stderr);
}

my $repo=abs_path(shift @ARGV // die "usage: $0 REPO TMP\n");
my $tmp=shift @ARGV // die "usage: $0 REPO TMP\n";
@ARGV and die "usage: $0 REPO TMP\n";
make_path($tmp);
$tmp=abs_path($tmp) // die "resolve temp directory\n";

my $as=File::Spec->catfile($repo,'assembler','vcsc-as');
my $src=File::Spec->catfile($tmp,'range.s26');
my $obj=File::Spec->catfile($tmp,'range.o26');

write_file($src, ".segment \"CODE\"\n.proc main\n   lda #\$102\n.endproc\n");

my($rc,$sig,$out,$err)=run_capture($as,'-o',$obj,$src);
$rc != 0 && !$sig or die "expected range failure, got rc=$rc sig=$sig\nstdout:\n$out\nstderr:\n$err";
index($err, 'LDA immediate operand out of range: 258') >= 0
   or die "stderr did not report the immediate range:\n$err";

$src=File::Spec->catfile($tmp,'zp_range.s26');
$obj=File::Spec->catfile($tmp,'zp_range.o26');
write_file($src, ".segment \"CODE\"\n.proc main\n   stx \$9900,y\n.endproc\n");

($rc,$sig,$out,$err)=run_capture($as,'-o',$obj,$src);
$rc != 0 && !$sig or die "expected zero-page range failure, got rc=$rc sig=$sig\nstdout:\n$out\nstderr:\n$err";
index($err, 'STX requires a zero-page operand') >= 0
   or die "stderr did not report the zero-page range:\n$err";

print "object immediate and zero-page operand ranges are rejected\n";
