#!/usr/bin/perl
# This file is covered under CC0-1.0. See examples/LICENSE.txt.
# CC0-1.0. Standalone example build; no test or experimental dependencies.
use strict;use warnings;use Cwd qw(abs_path);use FindBin;use File::Path qw(make_path);use File::Temp qw(tempdir);
my($out,$source)=@ARGV;$out//='.';make_path($out);$out=abs_path($out);
my$here=$FindBin::Bin;my$vcsc=$ENV{VCSC}//"$here/../../../driver/vcsc";
# In-place builds must not rewrite the reviewed, tracked generated fragments.
# The ROM/map still go to the requested output directory.
my$generated=$out eq abs_path($here)?tempdir('vcsc-chess-generated-XXXXXX',TMPDIR=>1,CLEANUP=>1):$out;
my$lib=abs_path($ENV{VCS_DIR}//"$here/../../../libraries/vcs");defined$lib or die'VCS library directory';
sub load{open my$f,'<',$_[0]or die"$_[0]: $!";local$/;return<$f>}
sub save{open my$f,'>',$_[0]or die"$_[0]: $!";print$f $_[1];close$f or die$!}
sub run{system(@_)==0 or die"@_ failed\n"}
my$frame=load("$lib/frame_ntsc.c26");
$frame=~s/static void vcs_ntsc_finish_deadline/bank7 void vcs_ntsc_finish_deadline/g or die'fixed frame deadline helper';
# Preserve the scheduler's explicit loads/cycle phases while spelling strobe
# stores as direct-register assignments, as required of public examples.
$frame=~s/WSYNC := ([02]);/asm lda #$1;WSYNC := \$A;/g;
save("$generated/frame.c26","// This file is covered under CC0-1.0. See examples/LICENSE.txt.\n".$frame);
run($^X,"$here/make_wait.pl","$lib/fonts/big_ascii.c26","$generated/wait.c26");
run($^X,"$here/make_navigation.pl","$generated/navigation_tables.c26");
my$s=load($source//"$here/chess.c26");
run($^X,"$here/make_opening.pl",$source//"$here/chess.c26","$generated/opening.c26");
$s=~s{include "(\w+\.c26)"}{my$n=$1;my$dir=$n=~/^(?:kernel|frame|wait|navigation_tables|opening|opening_config)\.c26$/?$generated:-f"$here/$n"?$here:undef;'include "'.(defined$dir?"$dir/":'').$n.'"'}ge;
# Use the caller's TMPDIR (or the platform default), never another user's tree.
my$temp=tempdir('vcsc-chess-XXXXXX',TMPDIR=>1,CLEANUP=>1);
save("$temp/chess-source.c26",$s);
sub compile{
 run($vcsc,'-I',$lib,'-Map',"$out/chess.map","$temp/chess-source.c26",'-o',"$out/vcs_chess.3e.bin");
 my$map=load("$out/chess.map");
 # C aliases have no linker symbols. Preserve their debugger/test map names.
 $map=~/^\s+\$([0-9a-fA-F]+)\s+startup_scratch\s+\//m or die'startup scratch address';my$scratch=hex$1;
 my@names=qw(kind source next_rank cell value slot startup_phase);
 $map.=join('',map{sprintf("  \$%04X %s / startup scratch alias\n",$scratch+$_,$names[$_])}0..$#names);
 save("$out/chess.map",$map);
 my@buffers=map{$map=~/^\s+\$([0-9a-fA-F]+)\s+\Q$_\E\s+\//m or die"rules buffer $_";hex$1}qw(ui_colors ui_pixels);
 $buffers[1]==$buffers[0]+6 or die'noncontiguous mobility rules buffers';
 my@controls=map{$map=~/^\s+\$([0-9a-fA-F]+)\s+\Q$_\E\s+\//m or die"mobility control $_";hex$1}qw(ui_cursor ui_selected);
 $controls[1]==$controls[0]+1 or die'noncontiguous mobility source/cursor';
}
sub address{my$map=load("$out/chess.map");$map=~/^\s+\$([0-9a-fA-F]+)\s+ir_next\s+\//m or die'kernel return address';return hex$1}
# Numeric return bytes avoid a false near-reference affinity between the RAM
# template's ROM bank and fixed ROM. Assert that the checked fixup is stable.
run($^X,"$here/make_kernel.pl","$generated/kernel.c26",0x1800);compile();my$return=address();
my$map=load("$out/chess.map");$map=~/^\s+\$([0-9a-fA-F]+)\s+ui_opening_write\s+\//m or die'opening writer address';my$writer=hex$1;
run($^X,"$here/make_opening.pl",$source//"$here/chess.c26","$generated/opening.c26",$writer);
run($^X,"$here/make_kernel.pl","$generated/kernel.c26",$return);compile();
address()==$return or die'kernel return address moved';
load("$out/chess.map")=~/^\s+\$([0-9a-fA-F]+)\s+ui_opening_write\s+\//m && hex($1)==$writer or die'opening writer address moved';
(-s "$out/vcs_chess.3e.bin")==16384 or die'16K ROM size';
print"$out/vcs_chess.3e.bin\n";
