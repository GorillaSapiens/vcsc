#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 180
# expectstdout: chess named instructions preserve all 16384 ROM bytes
# expectexit: 0
# CC0-1.0. Independent reference for the formerly hand-encoded RAM kernel.
use strict;use warnings;use Cwd qw(abs_path);use File::Find;
use File::Basename qw(dirname);use File::Path qw(make_path);
use FindBin;use lib $FindBin::Bin;use ExampleAssembly qw(assembly_statements);
my($repo,$out)=@ARGV;$repo=abs_path($repo);make_path($out);$out=abs_path($out);
my$example="$repo/examples/06_games/chess";
sub load{open my$f,'<:raw',$_[0]or die"$_[0]: $!";local$/;return<$f>}
sub save{make_path(dirname($_[0]));open my$f,'>:raw',$_[0]or die$!;print$f $_[1];close$f or die$!}
sub run{open my$f,'-|',@_ or die$!;local$/;my$s=<$f>//'';close$f or die"@_ failed\n$s";return$s}
sub replace{my($text,$old,$new)=@_;my$n=$$text=~s/\Q$old\E/$new/g;$n==1 or die"expected one reference substitution, got $n: $old"}

# Frozen pre-cleanup row, not obtained by decoding today's generated source.
# Raw instruction bytes belong in this test oracle, never in the example.
my@row=(
 234,160,0,162,0,135,77,169,0,133,91,169,0,133,70,169,
 0,133,92,132,71,133,80,169,0,133,91,169,0,141,81,0,
 133,70,169,0,160,0,132,92,133,71,169,6,133,68,169,0,
 133,77,133,80,169,0,133,91,160,0,169,4,133,77,132,71,
 160,0,132,70,160,0,134,92,162,0,238,81,0,142,70,0,
 132,91,162,0,133,80,133,68,169,0,160,0,133,81,134,91,
 133,70,169,0,162,0,132,92,133,80,133,77,134,71,230,81,
 36,64);
@row==114 or die'legacy row size';
my$kernel=load("$example/kernel.c26");
my@instructions=assembly_statements($kernel);
!grep(/^\.(?:byte|word)\b/,@instructions) or die'instructions hidden in data directives';
my%instructions=map{$_=>1}@instructions;
for('SAX.z PF0','inc.a IR_RESP1_STROBE','inc.z IR_RESP1_STROBE','jmp ir_next'){
 $instructions{$_} or die'named kernel instructions missing';
}
load("$example/build.pl")=~/'-Wa,--illegals'/ or die'unofficial mnemonic opt-in missing';

my$copy="$out/reference-source";
find({no_chdir=>1,wanted=>sub{
 return unless-f$_&&/\.(?:c26|pl|dot)\z/;
 save("$copy/".substr($_,length($example)+1),load($_));
}},$example);
my$generator=load("$copy/make_kernel.pl");
replace(\$generator,q{join('',@code)},'"    .byte '.join(',',@row).'\n"');
replace(\$generator,'    jmp ir_next',q{    .byte \$4c,<ir_next,>ir_next});
save("$copy/make_kernel.pl",$generator);
local$ENV{VCSC}="$repo/driver/vcsc";local$ENV{VCS_DIR}="$repo/libraries/vcs";
run($^X,"$example/build.pl","$out/named");
run($^X,"$copy/build.pl","$out/reference");
load("$out/named/kernel.c26")eq$kernel or die'stale generated kernel';
my$named=load("$out/named/vcs_chess.3e.bin");
length($named)==16384&&$named eq load("$out/reference/vcs_chess.3e.bin") or die'named instructions changed ROM bytes';
print"chess named instructions preserve all 16384 ROM bytes\n";
