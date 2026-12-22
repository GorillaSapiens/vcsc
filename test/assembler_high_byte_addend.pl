#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: high-byte addend projects after relocation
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
my $src=File::Spec->catfile($tmp,'high_addend.s26');
my $map=File::Spec->catfile($tmp,'high_addend.map');
my $bin=File::Spec->catfile($tmp,'high_addend.bin');

write_file($src, <<'ASM');
.segment "CODE"
.export main
.proc main
lab2:
   nop
   lda #>lab2+1
   sta $80
   rts
.endproc
ASM

my($rc,$sig,$out,$err)=run_capture($driver,'-I',$vcs,'-Map',$map,$src,'-o',$bin);
$rc==0 && !$sig or die "link failed rc=$rc sig=$sig\nstdout:\n$out\nstderr:\n$err";

my $map_text=slurp($map);
$map_text =~ /^\s*\$([0-9A-Fa-f]+)\s+main\b/m or die "map has no main symbol\n";
my $main=hex($1);
$map_text =~ /^\s*rom\s+start=\$([0-9A-Fa-f]+)/m or die "map has no ROM start\n";
my $rom=hex($1);
my $image=slurp($bin);
my $offset=$main-$rom;
$offset >= 0 && $offset+3 <= length($image) or die "main lies outside binary image\n";
my $opcode=ord(substr($image,$offset+1,1));
my $operand=ord(substr($image,$offset+2,1));
$opcode==0xA9 or die sprintf("expected LDA opcode, got %02X\n",$opcode);
$operand==0xF0 or die sprintf("expected high byte F0, got %02X\n",$operand);

print "high-byte addend projects after relocation\n";
