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
# MSYS2 and Cygwin Perl use /c/... paths. The shell converts command arguments,
# but a path written into the source must be one a Windows compiler can open.
sub native{my($path)=@_;return$path unless$^O=~/^(?:msys|cygwin)$/;
 open my$f,'-|','cygpath','-m',$path or die"cygpath: $!";chomp(my$n=<$f>);close$f or die'cygpath failed';return$n}
my$frame=load("$lib/frame_ntsc.c26");
$frame=~s/static void vcs_ntsc_finish_deadline/bank7 void vcs_ntsc_finish_deadline/g or die'fixed frame deadline helper';
# Preserve the scheduler's explicit loads/cycle phases while spelling strobe
# stores as direct-register assignments, as required of public examples.
$frame=~s/^([ \t]*)WSYNC := ([02]);/$1asm lda #$2;\n$1WSYNC := \$A;/gm;
# Group complete assembly-only lines, leaving C26 strobe assignments separate.
# Semicolons and // comments become assembler block syntax.
my$asm_line=qr/^[ \t]*asm [^;\n]*;?[ \t]*\n/m;
my$comment_line=qr/^[ \t]*(?:\/\/[^\n]*)?\n/m;
$frame=~s{($asm_line(?:(?:$comment_line)*$asm_line)+)}{
 my$group=$1;$group=~/^([ \t]*)asm/ or die'frame assembly indentation';my$indent=$1;
 my$body='';
 for my$line(split /\n/,$group){
   if($line=~s/^[ \t]*asm //){$line=~s/;?[ \t]*$//;$body.="$indent   $line\n";}
   elsif($line=~s/^[ \t]*\/\//;/){$body.="$indent   $line\n";}
  else{$body.="\n";}
 }
 "${indent}asm {\n$body$indent}\n";
}gme;
save("$generated/frame.c26","// This file is covered under CC0-1.0. See examples/LICENSE.txt.\n".$frame);
run($^X,"$here/make_wait.pl","$lib/fonts/big_ascii.c26","$generated/wait.c26");
run($^X,"$here/make_navigation.pl","$generated/navigation_tables.c26");
my$s=load($source//"$here/chess.c26");
run($^X,"$here/make_opening.pl",$source//"$here/chess.c26","$generated/opening.c26");
$s=~s{include "(\w+\.c26)"}{my$n=$1;my$dir=$n=~/^(?:kernel|frame|wait|navigation_tables|opening|opening_config)\.c26$/?$generated:-f"$here/$n"?$here:undef;'include "'.(defined$dir?native($dir).'/':'').$n.'"'}ge;
# Use the caller's TMPDIR (or the platform default), never another user's tree.
my$temp=tempdir('vcsc-chess-XXXXXX',TMPDIR=>1,CLEANUP=>1);
save("$temp/chess-source.c26",$s);
# A map line ends with the object's path: /tmp/x.o26, or C:\...\x.o26 on Windows.
my$object=qr/(?:\/|[A-Za-z]:)/;
sub compile{
  # The RAM kernel explicitly uses the unofficial NMOS SAX mnemonic.
  run($vcsc,'-I',$lib,'-Wa,--illegals','-Map',"$out/chess.map","$temp/chess-source.c26",'-o',"$out/vcs_chess.3e.bin");
 my$map=load("$out/chess.map");
 # C aliases have no linker symbols. Preserve their debugger/test map names.
 $map=~/^\s+\$([0-9a-fA-F]+)\s+startup_scratch\s+$object/m or die'startup scratch address';my$scratch=hex$1;
 my@names=qw(kind source next_rank cell value slot startup_phase);
 $map.=join('',map{sprintf("  \$%04X %s / startup scratch alias\n",$scratch+$_,$names[$_])}0..$#names);
 save("$out/chess.map",$map);
 my@buffers=map{$map=~/^\s+\$([0-9a-fA-F]+)\s+\Q$_\E\s+$object/m or die"rules buffer $_";hex$1}qw(ui_colors ui_pixels);
 $buffers[1]==$buffers[0]+6 or die'noncontiguous mobility rules buffers';
  my@controls=map{$map=~/^\s+\$([0-9a-fA-F]+)\s+\Q$_\E\s+$object/m or die"mobility control $_";hex$1}qw(ui_cursor ui_selected);
  $controls[1]==$controls[0]+1 or die'noncontiguous mobility source/cursor';
  for my$view ([ui_rules_buffers=>$buffers[0]],[ui_rules_squares=>$controls[0]]){
   my($name,$address)=@$view;
   $map=~/^\s+\$([0-9a-fA-F]+)\s+\Q$name\E\s+$object/m && hex($1)==$address or die"bad mobility view $name";
  }
}
run($^X,"$here/make_kernel.pl","$generated/kernel.c26");compile();
(-s "$out/vcs_chess.3e.bin")==16384 or die'16K ROM size';
print"$out/vcs_chess.3e.bin\n";
