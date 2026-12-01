#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 180
# expectexit: 0
# expectstdout: visible tail phase checks passed: 196608

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);

my ($repo,$tmp)=@ARGV;
$repo=abs_path($repo);
$tmp=abs_path($tmp);
sub run {
   my $err=gensym;
   my $pid=open3(my $in,my $out,$err,@_);
   close $in;
   local $/;
   my $stdout=<$out>//'';
   my $stderr=<$err>//'';
   waitpid($pid,0);
   $?==0 or die "@_ failed\n$stdout$stderr";
   $stderr eq '' or die $stderr;
   return $stdout;
}
my $rom=File::Spec->catfile($tmp,'tail-phase.bin');
my $map=File::Spec->catfile($tmp,'tail-phase.map');
run("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",'-Map',$map,
   "$repo/test/fixtures/frame_ntsc_scheduler/tail_phase.c26",'-o',$rom);
open my $fh,'<',$map or die $!;
my $text=do { local $/; <$fh> };
close $fh;
$text =~ /^\s*\$([0-9a-fA-F]{4})\s+tail_count\b/m or die 'missing tail_count';
my @args=(sprintf('0x%s',$1));
for my $standard (qw(ntsc pal secam)) {
   $text =~ /^\s+CODE\.__vcsc_function\$${standard}_tail_probe\s+load=\$([0-9a-fA-F]+)\s+size=\$([0-9a-fA-F]+)/m
      or die "missing $standard probe extent";
   push @args,"0x$1","0x$2";
}
my $mos="$repo/simulator/mos6502";
my $exe="$tmp/visible-tail-phase";
run($ENV{CXX}//'c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pedantic',
   '-DILLEGAL_OPCODES',"-I$mos","$repo/test/vcs_visible_tail_phase.cpp",
   (-f "$mos/mos6502.o" ? "$mos/mos6502.o" : "$mos/mos6502.cpp"),'-o',$exe);
print run($exe,$rom,@args);
