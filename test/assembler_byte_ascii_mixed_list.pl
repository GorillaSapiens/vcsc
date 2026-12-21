#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: mixed string and expression lists emit every byte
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
my $src=File::Spec->catfile($tmp,'mixed.s26');
my $hex=File::Spec->catfile($tmp,'mixed.hex');
my $obj=File::Spec->catfile($tmp,'mixed.o26');
my $long='B' x 300;
write_file($src, ".byte \"HELLO\",0\n.ascii \"AB\",13,10\n.ascii \"$long\"\n");

my($rc,$sig,$out,$err)=run_capture($as,"--hex=$hex",$src);
$rc==0 && !$sig or die "assembly failed rc=$rc sig=$sig\nstdout:\n$out\nstderr:\n$err";
$err eq '' or die "assembly wrote stderr:\n$err";

($rc,$sig,$out,$err)=run_capture($as,'-o',$obj,$src);
$rc==0 && !$sig or die "object assembly failed rc=$rc sig=$sig\nstdout:\n$out\nstderr:\n$err";
$err eq '' or die "object assembly wrote stderr:\n$err";

my $bytes='';
for my $line (split /\n/, slurp($hex)) {
   next unless $line =~ /^:/;
   my $raw=pack('H*',substr($line,1));
   my $len=ord(substr($raw,0,1));
   my $type=ord(substr($raw,3,1));
   next unless $type == 0;
   $bytes .= substr($raw,4,$len);
}

my $want="HELLO\0AB\r\n".$long;
$bytes eq $want or die sprintf("got %s, expected %s\n",
   join(' ',map { sprintf '%02X',ord } split //,$bytes),
   join(' ',map { sprintf '%02X',ord } split //,$want));

print "mixed string and expression lists emit every byte\n";
