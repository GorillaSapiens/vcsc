#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: exported label aliases keep their zero-page placement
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

sub map_symbol {
   my($map,$name)=@_;
   $map =~ /^\s*\$([0-9A-Fa-f]{4})\s+\Q$name\E\b/m or die "map is missing $name\n";
   return hex($1);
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
my $src=File::Spec->catfile($tmp,'alias.s26');
my $obj=File::Spec->catfile($tmp,'alias.o26');
my $bin=File::Spec->catfile($tmp,'alias.bin');
my $mapfile=File::Spec->catfile($tmp,'alias.map');

write_file($src, <<'ASM');
.segment "ZEROPAGE"
.res 8
.export colors
colors:
   .res 4

alias = colors
.export alias

alias_p = colors + 2
.zpexport alias_p

.segment "CODE"
.export main
.proc main
   lda alias
   lda alias_p
   rts
.endproc
ASM

my($rc,$sig,$out,$err)=run_capture($as,'-o',$obj,$src);
$rc==0 && !$sig or die "assembly failed\nstdout:\n$out\nstderr:\n$err";
($rc,$sig,$out,$err)=run_capture($ld,'-T',$cfg,'-Map',$mapfile,'-o',$bin,$obj,$runtime);
$rc==0 && !$sig or die "link failed\nstdout:\n$out\nstderr:\n$err";

my $map=slurp($mapfile);
my $colors=map_symbol($map,'colors');
my $alias=map_symbol($map,'alias');
my $alias_p=map_symbol($map,'alias_p');
$alias==$colors or die sprintf("alias is %04X, colors is %04X\n",$alias,$colors);
$alias_p==$colors+2 or die sprintf("alias_p is %04X, expected %04X\n",$alias_p,$colors+2);

print "exported label aliases keep their zero-page placement\n";
