#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: non-zero-page indirect import is rejected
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
my $ld=File::Spec->catfile($repo,'linker','vcsc-ld');
my $runtime=File::Spec->catfile($repo,'libraries','runtime','libvcsc.l26');
my $cfg=File::Spec->catfile($repo,'test','generic_6502.cfg');
my $def=File::Spec->catfile($tmp,'def.s26');
my $use=File::Spec->catfile($tmp,'use.s26');
my $defobj=File::Spec->catfile($tmp,'def.o26');
my $useobj=File::Spec->catfile($tmp,'use.o26');
my $bin=File::Spec->catfile($tmp,'out.bin');

write_file($def, <<'ASM');
.segment "CODE"
.export ptr
ptr:
   .res 2
ASM

write_file($use, <<'ASM');
.import ptr
.segment "CODE"
.export main
.proc main
   lda (ptr),y
   rts
.endproc
ASM

for my $case ([ 'definition', $def, $defobj ], [ 'use', $use, $useobj ]) {
   my($rc,$sig,$out,$err)=run_capture($as,'-o',$case->[2],$case->[1]);
   $rc==0 && !$sig or die "$case->[0] assembly failed\nstdout:\n$out\nstderr:\n$err";
}

my($rc,$sig,$out,$err)=run_capture($ld,'-T',$cfg,'-o',$bin,$useobj,$defobj,$runtime);
$rc!=0 && !$sig or die "link unexpectedly succeeded\nstdout:\n$out\nstderr:\n$err";
index($err, 'zero-page operand') >= 0
   or die "link error did not name the zero-page operand:\n$err";

print "non-zero-page indirect import is rejected\n";
