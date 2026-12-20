#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: BEF bankcall uses the generic inline target
# expectexit: 0
use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);

sub slurp_fh { my($fh)=@_; local $/; return <$fh> // ''; }
sub capture {
   my(@cmd)=@_; my $err=gensym; my $pid=open3(my $in,my $out,$err,@cmd); close($in);
   my $so=slurp_fh($out); my $se=slurp_fh($err); waitpid($pid,0);
   return ($? >> 8,$? & 127,$so,$se);
}
sub read_file {
   my($path)=@_; open(my $fh,'<:raw',$path) or die "read $path: $!\n";
   local $/; my $data=<$fh>; close($fh); return $data // '';
}

my($repo,$tmp)=@ARGV;
$repo=abs_path($repo) // die "resolve repository\n";
make_path($tmp); $tmp=abs_path($tmp) // die "resolve temporary directory\n";
my $driver=File::Spec->catfile($repo,'driver','vcsc');
my $vcs=File::Spec->catdir($repo,'libraries','vcs');
my $source=File::Spec->catfile($repo,qw(examples 07_diagnostics bankswitching ef ef_diagnostic.c26));
my $bin=File::Spec->catfile($tmp,'ef_bankcall.bin');
my $map=File::Spec->catfile($tmp,'ef_bankcall.map');
my($rc,$sig,$out,$err)=capture($driver,'-I',$vcs,'-Map',$map,$source,'-o',$bin);
$rc==0 && !$sig or die "EF bankcall build failed rc=$rc sig=$sig\n$out$err";
$err eq '' or die "EF bankcall build wrote stderr:\n$err";
my $text=read_file($map);
$text =~ /common-offset=\$F00\b.*\btarget-passing=inline\s+generic-jsr=\$048\b.*\bjsr=0\b/m
   or die "BEF bankcall did not use only the generic inline-target block\n$text";
$text !~ /^\s+JSR entry=/m
   or die "BEF bankcall still emitted a legacy per-target JSR entry\n$text";
print "BEF bankcall uses the generic inline target\n";
