#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 180
# expectstdout: chess RAM symbols preserve exact ROM bytes
# expectexit: 0
use strict;use warnings;use Cwd qw(abs_path);use File::Find;use File::Basename qw(dirname);use File::Path qw(make_path);
my($repo,$out)=@ARGV;$repo=abs_path($repo);make_path($out);$out=abs_path($out);
my$example="$repo/examples/06_games/chess";
sub load{open my$f,'<:raw',$_[0]or die"$_[0]: $!";local$/;return<$f>}
sub save{make_path(dirname($_[0]));open my$f,'>:raw',$_[0]or die$!;print$f $_[1];close$f or die$!}
sub run{open my$f,'-|',@_ or die$!;local$/;my$s=<$f>//'';close$f or die"@_ failed\n$s";}
my%value;my$layout=load("$example/ram_layout.c26");
while($layout=~/asm (CHESS_\w+) = ([^;]+);/g){
 my($name,$expr)=($1,$2);
 $expr=~s/\$([0-9a-f]+)/hex($1)/gei;
 $expr=~s/\b(CHESS_\w+)\b/exists$value{$1}?$value{$1}:die"unknown $1"/ge;
 $expr=~/\A\s*\d+(?:\s*[+-]\s*\d+)*\s*\z/ or die"unsupported layout expression: $expr";
 my$total=0;while($expr=~/([+-]?)\s*(\d+)/g){$total+=($1 eq'-'?-1:1)*$2;}$value{$name}=$total;
}
keys(%value)==25 or die'RAM allocation definitions missing';
$value{CHESS_CACHE_BANK}==11&&$value{CHESS_NODE_READ}==0x1280&&$value{CHESS_CONTEXT_PHASE_WRITE}==0x1712 or die'packed allocation changed';
my$copy="$out/literal-source";
find({no_chdir=>1,wanted=>sub{
 return unless -f$_&&/\.(?:c26|pl|dot)\z/;
 my$relative=substr($_,length($example)+1);my$text=load($_);
 if($relative=~/\.c26\z/&&$relative ne'ram_layout.c26'){
  $text!~/\basm\s+(?:lda|sta|ldx|stx|ldy|sty)\s+\$(?:1[0-7][0-9a-f]{2}|3[ef])\b/i or die"literal RAM/mapper operand in $relative";
 }
 # Keep the canonical definitions and the generator that reads their bases.
 # Expand consumers independently to literal operands for a reference build.
 if($relative ne'ram_layout.c26'&&$relative ne'make_kernel.pl'){
  $text=~s/\b(CHESS_\w+)\b/exists$value{$1}?$value{$1}:$1/ge;
 }
 save("$copy/$relative",$text);
}},$example);
local$ENV{VCSC}="$repo/driver/vcsc";local$ENV{VCS_DIR}="$repo/libraries/vcs";
run($^X,"$example/build.pl","$out/symbolic");
run($^X,"$copy/build.pl","$out/literal");
load("$out/symbolic/vcs_chess.3e.bin")eq load("$out/literal/vcs_chess.3e.bin") or die'symbolic operands changed ROM bytes';
print"chess RAM symbols preserve exact ROM bytes\n";
