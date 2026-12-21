#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: listing origin names the source on parse errors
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
my $src=File::Spec->catfile($tmp,'origin.s26');
my $obj=File::Spec->catfile($tmp,'origin.o26');

write_file($src, ";".'@@SOURCE 7 original.c26'."\nnot_an_opcode\n");

my($rc,$sig,$out,$err)=run_capture($as,'-o',$obj,$src);
$rc != 0 && !$sig or die "expected parse failure, got rc=$rc sig=$sig\nstdout:\n$out\nstderr:\n$err";
index($err, 'original.c26:7: parse error') >= 0
   or die "stderr did not name the listing origin:\n$err";

print "listing origin names the source on parse errors\n";
