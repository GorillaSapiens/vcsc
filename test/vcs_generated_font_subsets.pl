#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: vcs_generated_font_subsets ok
# expectexit: 0

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Copy qw(copy);
use File::Path qw(make_path);
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);

sub usage { die "usage: $0 REPO_ROOT TMP_DIR\n"; }
sub slurp {
   my ($path)=@_;
   open(my $fh,'<:raw',$path) or die "read $path: $!\n";
   local $/; my $d=<$fh>; close($fh) or die "close $path: $!\n";
   return defined($d)?$d:'';
}
sub generated_subset_runtime_bytes {
   my ($path)=@_;
   my $text=slurp($path);
   my @rows=($text =~ /0b([.X01]{8})/g);
   @rows % 8 == 0 or die "$path contains incomplete 8-row glyphs\n";
   my @bytes;
   while (@rows) {
      my @glyph=splice @rows,0,8;
      for my $row (reverse @glyph) {
         $row =~ tr/.X/01/;
         push @bytes,oct("0b$row");
      }
   }
   return @bytes;
}
sub torture_cart_type_bytes {
   my ($path)=@_;
   my $text=slurp($path);
   $text =~ /cart_type_glyphs:\n((?:\s*\.byte[^\n]*\n)+)load_mapper_type:/s
      or die "$path has no generated cart_type_glyphs block\n";
   my @bytes=($1 =~ /\$([0-9A-Fa-f]{2})/g);
   return map { hex($_) } @bytes;
}

sub run_capture {
   my (@cmd)=@_;
   my $err=gensym;
   my $pid=open3(my $in,my $out,$err,@cmd);
   close($in);
   local $/;
   my $stdout=<$out> // '';
   my $stderr=<$err> // '';
   waitpid($pid,0);
   return ($? >> 8, $? & 127, $stdout, $stderr);
}

my $repo=shift @ARGV // usage();
my $tmp=shift @ARGV // usage();
usage() if @ARGV;
$repo=abs_path($repo) // die "could not resolve repo root\n";
$tmp=abs_path($tmp) // die "could not resolve temp dir\n";

# The repository-level contract is deliberately simple: every *_ascii.c26 is
# canonical, `make fonts` regenerates its standard decimal/hex/lhex derivatives,
# and then delegates custom example subsets to the examples' own `fonts` targets.
my $top_make=slurp(File::Spec->catfile($repo,'Makefile'));
$top_make =~ /^FONT_ASCII_SOURCES\s*:=.*wildcard libraries\/vcs\/fonts\/\*_ascii\.c26/m
   or die "top-level Makefile does not discover canonical *_ascii.c26 fonts\n";
$top_make =~ /^fonts:\n((?:\t[^\n]*\n)+)/m
   or die "top-level Makefile has no fonts target\n";
my $top_fonts_rule=$1;
index($top_fonts_rule,'make_font_subsets.pl') >= 0
   or die "top-level fonts target does not regenerate library subsets\n";
index($top_fonts_rule,'find examples') >= 0 && index($top_fonts_rule,' fonts ') >= 0
   or die "top-level fonts target does not regenerate example subsets\n";

my $fonts=File::Spec->catdir($repo,'libraries','vcs','fonts');
my $library_tmp=File::Spec->catdir($tmp,'library-fonts');
make_path($library_tmp);
my @ascii=sort glob(File::Spec->catfile($fonts,'*_ascii.c26'));
@ascii or die "no canonical *_ascii.c26 fonts found\n";
for my $source (@ascii) {
   $source =~ m{([^/]+)_ascii\.c26\z}
      or die "unexpected ASCII font path $source\n";
   my $stem=$1;
   my $copy=File::Spec->catfile($library_tmp,"${stem}_ascii.c26");
   copy($source,$copy) or die "copy $source -> $copy: $!\n";
   my ($exit,$sig,$out,$err)=run_capture(
      $^X,File::Spec->catfile($fonts,'make_font_subsets.pl'),$copy);
   die "$stem standard subset regeneration exited $exit signal $sig\nstdout:\n$out\nstderr:\n$err"
      if $exit || $sig;
   for my $kind (qw(decimal hex lhex)) {
      my $got=File::Spec->catfile($library_tmp,"${stem}_${kind}.c26");
      my $want=File::Spec->catfile($fonts,"${stem}_${kind}.c26");
      -f $want or die "$stem ASCII source has no checked-in $kind subset\n";
      slurp($got) eq slurp($want)
         or die "$want is stale; run top-level make fonts\n";
   }
}

my @cases=(
   [qw(f864 bankswitching_diagnostic.c26)],
   [qw(fa_ram_plus fa_ram_plus_diagnostic.c26)],
   [qw(4ksc 4ksc_diagnostic.c26)],
   [qw(unbanked unbanked_diagnostic.c26)],
   [qw(omni omni_diagnostic.c26)],
   [qw(cv cv_diagnostic.c26)],
   [qw(jane jane_diagnostic.c26)],
   [qw(0840 econobanking_diagnostic.c26)],
   [qw(0fa0 fotomania_diagnostic.c26)],
   [qw(e0 e0_diagnostic.c26)],
   [qw(3f 3f_diagnostic.c26)],
   [qw(3e 3e_diagnostic.c26)],
   [qw(3e+ 3eplus_diagnostic.c26)],
   [qw(dpc dpc_diagnostic.c26)],
   [qw(x07 x07_diagnostic.c26)],
   [qw(sb sb_diagnostic.c26)],
   [qw(eff eff_diagnostic.c26)],
);

for my $case (@cases) {
   my ($dir,$source)=@$case;
   my $srcdir=File::Spec->catdir($repo,'examples','07_diagnostics/bankswitching',$dir);
   my $outdir=File::Spec->catdir($tmp,$dir);
   make_path($outdir);
   my ($exit,$sig,$out,$err)=run_capture('make','-s','-C',$srcdir,'fonts',"FONT_SUBSET_DIR=$outdir");
   die "$dir make fonts exited $exit signal $sig\nstdout:\n$out\nstderr:\n$err"
      if $exit || $sig;
   for my $file (qw(status_font.c26 cart_type_font.c26)) {
      my $got=File::Spec->catfile($outdir,$file);
      my $want=File::Spec->catfile($srcdir,$file);
      -f $want or die "$dir does not check in $file\n";
      slurp($got) eq slurp($want)
         or die "$dir/$file is stale; run make fonts in that example\n";
   }
   my ($dry_exit,$dry_sig,$dry_out,$dry_err)=run_capture(
      'make','-n','-C',$srcdir,'all','PERL=/definitely/missing/perl');
   die "$dir ordinary make dry-run failed: $dry_err" if $dry_exit || $dry_sig;
   # X07 generates its C call matrix, not its font data, in an ordinary build.
   my @perl_commands=grep { m{/definitely/missing/perl} } split /\n/,$dry_out;
   @perl_commands=grep { !m{/definitely/missing/perl\s+make_matrix\.pl\s+>} } @perl_commands
       if $dir eq 'x07';
    @perl_commands=grep { !m{/definitely/missing/perl\s+\.\./bef/make_matrix\.pl\s+} } @perl_commands
       if $dir eq 'sb';
   !@perl_commands or die "$dir ordinary build unexpectedly requires Perl\n";

   my $text=slurp(File::Spec->catfile($srcdir,$source));
   $text !~ /Exact glyph subsets copied from the canonical ASCII fonts/
      or die "$dir/$source still contains hand-copied canonical glyphs\n";
   index($text,'include "status_font.c26"') >= 0 &&
   index($text,'include "cart_type_font.c26"') >= 0
      or die "$dir/$source does not consume its generated font subsets\n";
}

# UA/UASW wrappers include their local generated tables directly; the shared
# common body deliberately stays independent of wrapper-relative include paths.
{
   my $dir=File::Spec->catdir($repo,'examples','07_diagnostics/bankswitching','ua');
   my $outdir=File::Spec->catdir($tmp,'ua');
   make_path($outdir);
   my ($exit,$sig,$out,$err)=run_capture('make','-s','-C',$dir,'fonts',"FONT_SUBSET_DIR=$outdir");
   die "ua make fonts exited $exit signal $sig\nstdout:\n$out\nstderr:\n$err"
      if $exit || $sig;
   for my $file (qw(ua_status_font.c26 ua_cart_type_font.c26)) {
      my $got=File::Spec->catfile($outdir,$file);
      my $want=File::Spec->catfile($dir,$file);
      -f $want or die "ua does not check in $file\n";
      slurp($got) eq slurp($want)
         or die "ua/$file is stale; run make fonts in ua\n";
   }
   my ($dry_exit,$dry_sig,$dry_out,$dry_err)=run_capture(
      'make','-n','-C',$dir,'all','PERL=/definitely/missing/perl');
   die "ua ordinary make dry-run failed: $dry_err" if $dry_exit || $dry_sig;
   index($dry_out,'/definitely/missing/perl') < 0
      or die "ua ordinary build unexpectedly requires Perl\n";

   my $common=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','ua','ua_diagnostic_common.c26'));
   $common !~ /Exact glyph subsets copied from the canonical ASCII fonts/
      or die "UA common body still contains hand-copied canonical glyphs\n";
   for my $wrapper (qw(ua_diagnostic.c26 uasw_diagnostic.c26)) {
      my $text=slurp(File::Spec->catfile($dir,$wrapper));
      index($text,'include "ua_status_font.c26"') >= 0 &&
      index($text,'include "ua_cart_type_font.c26"') >= 0
         or die "ua/$wrapper does not consume its generated font subsets\n";
   }
}

# The field diagnostic's collision bitmap is also checked-in generated data.
# It derives readable A..O labels from the canonical Half ASCII font; ordinary
# example builds must consume the checked-in file without requiring Perl.
{
   my $dir=File::Spec->catdir($repo,'examples','07_diagnostics','field_diagnostic');
   my $outdir=File::Spec->catdir($tmp,'field_diagnostic');
   make_path($outdir);
   my ($exit,$sig,$out,$err)=run_capture('make','-s','-C',$dir,'fonts',"FONT_SUBSET_DIR=$outdir");
   die "field_diagnostic make fonts exited $exit signal $sig\nstdout:\n$out\nstderr:\n$err"
      if $exit || $sig;
   my $file='diagnostic_collision_font.c26';
   my $got=File::Spec->catfile($outdir,$file);
   my $want=File::Spec->catfile($dir,$file);
   -f $want or die "field_diagnostic does not check in $file\n";
   slurp($got) eq slurp($want)
      or die "field_diagnostic/$file is stale; run top-level make fonts\n";
   my ($dry_exit,$dry_sig,$dry_out,$dry_err)=run_capture(
      'make','-n','-C',$dir,'all','PERL=/definitely/missing/perl');
   die "field_diagnostic ordinary make dry-run failed: $dry_err" if $dry_exit || $dry_sig;
   index($dry_out,'/definitely/missing/perl') < 0
      or die "field_diagnostic ordinary build unexpectedly requires Perl\n";
}

# The maximum 3E/3EX diagnostics embed the generated small-font mapper label
# into generated torture assembly.  `make fonts` regenerates the font subset
# first and then make_torture.pl copies those runtime-order bytes into bank251.
# Keep that second generated layer synchronized too; otherwise a font change
# leaves a dirty tree after the first top-level `make fonts`.
for my $case (
   ['3e_max','cart_type_font.c26','3e_max_torture_07.s26'],
   ['3ex_max','cart_type_font.c26','3ex_max_torture_07.s26'],
) {
   my ($dir,$font_file,$torture_file)=@$case;
   my $base=File::Spec->catdir($repo,'examples','07_diagnostics/bankswitching',$dir);
   my @font=generated_subset_runtime_bytes(File::Spec->catfile($base,$font_file));
   my @embedded=torture_cart_type_bytes(File::Spec->catfile($base,$torture_file));
   @font == 48 or die "$dir/$font_file has " . scalar(@font) . " runtime bytes; expected 48\n";
   @embedded == 48 or die "$dir/$torture_file embeds " . scalar(@embedded) . " cart-type bytes; expected 48\n";
   join(',',@font) eq join(',',@embedded)
      or die "$dir/$torture_file has stale embedded cart-type glyphs; run top-level make fonts\n";

   my $mk=slurp(File::Spec->catfile($base,'Makefile'));
   $mk =~ /^fonts:\n((?:\t[^\n]*\n)+)/m
      or die "$dir has no fonts target\n";
   my $rule=$1;
   index($rule,$font_file) >= 0 && index($rule,'make_torture.pl') >= 0
      or die "$dir fonts target must regenerate $font_file before its torture payload\n";
}

# Directly lock the canonical slashed zero into one mapper subset. All other
# copies are protected by the deterministic regeneration comparisons above.
my $eco=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','0840','cart_type_font.c26'));
$eco =~ m{// 0x30 0\s+\w+\(\s*0b\.\.XXXXX\.}s
   or die "EconoBanking generated subset does not contain the canonical slashed zero\n";

print "vcs_generated_font_subsets ok\n";
