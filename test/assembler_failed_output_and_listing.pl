#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: failed output is removed and object listing is written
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
my $bad=File::Spec->catfile($tmp,'bad.s26');
my $bad_obj=File::Spec->catfile($tmp,'bad.o26');
my $good=File::Spec->catfile($tmp,'good.s26');
my $good_obj=File::Spec->catfile($tmp,'good.o26');
my $good_lst=File::Spec->catfile($tmp,'good.lst');

write_file($bad, "lda #[2+1]*2\n");
my($rc,$sig,$out,$err)=run_capture($as,'-o',$bad_obj,$bad);
$rc!=0 && !$sig or die "expected lexer failure\nstdout:\n$out\nstderr:\n$err";
! -e $bad_obj or die "failed assembly left $bad_obj behind\n";

write_file($good, "lda #1\nsta \$80\n");
($rc,$sig,$out,$err)=run_capture($as,"--lst=$good_lst",'-o',$good_obj,$good);
$rc==0 && !$sig or die "object assembly failed\nstdout:\n$out\nstderr:\n$err";
-s $good_obj or die "object output is empty\n";
-s $good_lst or die "listing output is empty\n";

print "failed output is removed and object listing is written\n";
