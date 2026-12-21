#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: cross-layout long branch expands when needed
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

sub slurp {
   my($path)=@_;
   open(my $fh,'<:raw',$path) or return '';
   local $/; my $data=<$fh>; close($fh);
   return defined($data) ? $data : '';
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
my $src=File::Spec->catfile($tmp,'cross_layout_branch.s26');
my $obj=File::Spec->catfile($tmp,'cross_layout_branch.o26');

write_file($src,<<'ASM');
.segment "CODE.first"
.export far
.proc first
   bne far
   .repeat 100
   nop
   .endrepeat
.endproc

.segment "CODE.second"
.proc far
   rts
.endproc
ASM

my($rc,$sig,$out,$err)=run_capture($as,'-o',$obj,$src);
$rc==0 && !$sig or die "assembly failed rc=$rc sig=$sig\nstdout:\n$out\nstderr:\n$err";
$err eq '' or die "assembly wrote stderr:\n$err";
-s $obj or die "assembly did not produce $obj\n";

print "cross-layout long branch expands when needed\n";
