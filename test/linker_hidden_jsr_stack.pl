#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: hidden JSR contributes to the call-stack reserve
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

my $driver=File::Spec->catfile($repo,'driver','vcsc');
my $vcs=File::Spec->catdir($repo,'libraries','vcs');
my $c_src=File::Spec->catfile($tmp,'chain.c26');
my $asm_src=File::Spec->catfile($tmp,'helper.s26');
my $map=File::Spec->catfile($tmp,'chain.map');
my $bin=File::Spec->catfile($tmp,'chain.bin');

write_file($c_src, <<'C26');
include "4K/mapper.c26"
uint8_t y;
extern void helper(void);
void a(void) { b(); }
void b(void) { c(); }
void c(void) { y := 1; helper(); }
void main(void) { a(); }
C26

write_file($asm_src, <<'ASM');
.segment "CODE"
.export helper
.proc helper
   jsr leaf
   rts
.endproc
.proc leaf
   rts
.endproc
ASM

my($rc,$sig,$out,$err)=run_capture($driver,'-I',$vcs,'-Map',$map,$c_src,$asm_src,'-o',$bin);
$rc==0 && !$sig or die "build failed rc=$rc sig=$sig\nstdout:\n$out\nstderr:\n$err";

my $text=slurp($map);
$text =~ /CALL STACK\n\s+region=ram depth=5 bytes=\$000A\b/
   or die "hidden JSR was not included in the stack reserve\n$text";
$text =~ /^\s+EDGE helper -> leaf\b/m
   or die "helper -> leaf edge missing\n$text";

print "hidden JSR contributes to the call-stack reserve\n";
