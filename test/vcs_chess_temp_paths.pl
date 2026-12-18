#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: vcs_chess_temp_paths ok
# expectexit: 0
use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);
use File::Copy qw(copy);
use File::Find;
use File::Basename qw(dirname);

my($repo,$out)=@ARGV;
$repo=abs_path($repo);make_path($out);$out=abs_path($out);
my$root=File::Spec->catdir($out,'caller temp directory');make_path($root);
my$compiler=File::Spec->catfile($out,'compiler probe');
open my$f,'>',$compiler or die "$compiler: $!";
print$f '#!'.$^X."\n";
print$f <<'PROBE';
use strict;use warnings;use File::Basename qw(dirname);use File::Spec;
my($source)=grep{/chess-source\.c26\z/}@ARGV;
defined$source&&dirname(dirname($source)) eq $ENV{TMPDIR}
    or die "builder ignored caller TMPDIR\n";
 -f$source or die "temporary source is missing\n";
if($ENV{CHESS_TEMP_INPLACE}){
 open my$s,'<',$source or die$!;local$/;my$text=<$s>;
 for my$name(qw(frame kernel opening opening_config navigation_tables wait)){
  $text=~/include "([^"]*\/\Q$name\E\.c26)"/ or die"missing generated $name include\n";
  -f$1&&dirname(dirname($1))eq$ENV{TMPDIR} or die"in-place generated $name escaped caller TMPDIR\n";
 }
}
open my$trace,'>>',$ENV{CHESS_TEMP_TRACE} or die$!;
print$trace "$source\n";close$trace or die$!;
die "intentional compiler failure\n" if $ENV{CHESS_TEMP_FAIL};
my($map,$rom);
for my$i(0..$#ARGV-1){$map=$ARGV[$i+1] if $ARGV[$i] eq '-Map';$rom=$ARGV[$i+1] if $ARGV[$i] eq '-o';}
open my$m,'>',$map or die$!;
print$m "  \$0080 ui_colors /\n  \$0080 ui_rules_buffers /\n  \$0086 ui_pixels /\n  \$0090 ui_cursor /\n  \$0090 ui_rules_squares /\n  \$0091 ui_selected /\n  \$00A0 startup_scratch /\n";
close$m or die$!;
open my$r,'>:raw',$rom or die$!;print$r "\0"x16384;close$r or die$!;
PROBE
close$f or die$!;chmod 0755,$compiler or die$!;
local$ENV{TMPDIR}=$root;
local$ENV{VCSC}=$compiler;
local$ENV{VCS_DIR}=File::Spec->catdir($repo,qw(libraries vcs));
local$ENV{CHESS_TEMP_TRACE}=File::Spec->catfile($out,'source paths.txt');
my$example=File::Spec->catdir($repo,qw(examples 06_games chess));
my$clone=File::Spec->catdir($out,'in-place source tree');make_path($clone);
my%original;
find({no_chdir=>1,wanted=>sub{
 return unless -f $_&&/\.(?:c26|pl|dot)\z/;
 my$rel=File::Spec->abs2rel($File::Find::name,$example);my$dest=File::Spec->catfile($clone,$rel);
 make_path(dirname($dest));copy($File::Find::name,$dest)or die$!;
 open my$c,'<:raw',$dest or die$!;local$/;$original{$dest}=<$c>;
}},$example);
for my$inplace(0,1){for my$fail(0,1){
    local$ENV{CHESS_TEMP_INPLACE}=$inplace;
    local$ENV{CHESS_TEMP_FAIL}=$fail;
    my$err=gensym;
    my$pid=open3(my$in,my$stdout,$err,$^X,
        File::Spec->catfile($inplace?$clone:$example,'build.pl'),
        $inplace?$clone:File::Spec->catdir($out,$fail?'failed build':'successful build'));
    close$in;
    my$text=do{local$/;<$stdout>//''};my$error=do{local$/;<$err>//''};
    waitpid($pid,0);my$status=$?;
    if($fail){$status!=0&&$error=~/intentional compiler failure/ or die "failure probe: $text$error";}
    else{$status==0 or die "success probe: $text$error";}
    opendir my$d,$root or die$!;
    my@left=grep{$_ ne'.'&&$_ ne'..'}readdir$d;closedir$d;
    @left==0 or die "temporary files remain after build: @left\n";
}}
for my$path(keys%original){open my$c,'<:raw',$path or die$!;local$/;<$c>eq$original{$path}or die"in-place build rewrote $path\n";}
open my$trace,'<',$ENV{CHESS_TEMP_TRACE} or die$!;my@paths=<$trace>;
@paths==4 or die "expected two successful single-pass builds plus two failing passes\n";
for(@paths){chomp;-e$_ and die "temporary source was not cleaned: $_\n";}
print "vcs_chess_temp_paths ok\n";
