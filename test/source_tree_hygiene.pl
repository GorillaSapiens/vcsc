#!/usr/bin/perl
# runner: perl @FILE@ @REPO@
# phase: e2e
# timeout: 180
# expectstdout: source tree hygiene ok
# expectexit: 0
# The complete tree scan takes about 34 seconds even without parallel contention.

use strict;
use FindBin;
use lib $FindBin::Bin;
use ExampleAssembly qw(assembly_legacy_view);
use warnings;
use Cwd qw(abs_path);
use Digest::SHA qw(sha256_hex);
use File::Basename qw(basename dirname);
use File::Find ();
use File::Spec;
use File::Temp qw(tempdir);

my $repo=abs_path($ARGV[0] // File::Spec->catdir(File::Spec->curdir(),'..'));
my $test=File::Spec->catdir($repo,'test');

# Ask Git once, using literal NUL-delimited paths. With ignored=matching, Git
# names the ignored directory itself, or just the ignored children of a visible
# directory. Tracked files and files re-included by nested rules remain visible.
my @git=('git','--no-optional-locks','-C',$repo);
unless (-e "$repo/.git") {
   # Source archives ship .gitignore files but no index. Use an empty repository
   # outside the source tree, as for the Makefile's archive inventory.
   my $metadata=tempdir('vcsc-hygiene-git-XXXXXX',TMPDIR=>1,CLEANUP=>1);
   system('git','init','--bare','-q',$metadata)==0 or die "initialize hygiene index: $?\n";
   push @git,"--git-dir=$metadata","--work-tree=$repo";
}
my %ignored=("$repo/.git"=>1);
open(my $status,'-|',@git,'status','--porcelain=v1','-z','--no-renames',
     '--untracked-files=normal','--ignored=matching') or die "run git status: $!\n";
{
   local $/="\0";
   while (my $record=<$status>) {
      chomp $record;
      next unless $record =~ s/\A!! //;
      $record =~ s{/\z}{};
      $ignored{"$repo/$record"}=1;
   }
}
close($status) or die "git status failed: $?\n";

sub source_path {
   my ($path)=@_;
   while ($path ne $repo) {
      return 0 if $ignored{$path};
      my $parent=dirname($path);
      last if $parent eq $path;
      $path=$parent;
   }
   return 1;
}

# Explicit absence checks must also tolerate ignored build products, including
# children of an ignored directory. Required source/fixture checks stay strict.
sub source_exists { return -e $_[0] && source_path($_[0]); }

sub find_source {
   my ($wanted,@roots)=@_;
   File::Find::find({no_chdir=>1,wanted=>sub {
      if ($ignored{$File::Find::name}) {
         $File::Find::prune=1 if -d $_;
         return;
      }
      $wanted->();
   }},grep { source_path($_) } @roots);
}

my @vcs_cfg_files;
find_source(sub {
   return unless -f $_ && /\.cfg\z/;
   push @vcs_cfg_files,$File::Find::name;
}, File::Spec->catdir($repo,'libraries','vcs'));
@vcs_cfg_files and die "checked-in VCS .cfg files are forbidden: @vcs_cfg_files\n";
my $fixtures=File::Spec->catdir($repo,'assembler','tests');
my @python_test_helpers=grep { source_path($_) } glob(File::Spec->catfile($test,'*.py'));
@python_test_helpers and die "Python test helpers are not permitted: @python_test_helpers\n";

my $test_runner=slurp(File::Spec->catfile($test,'test.pl'));
source_exists(File::Spec->catfile($test,'0')) and
   die "stray test/0 timing report remains; TEST_TIMINGS=0 must disable timings\n";
$test_runner =~ /timeout\s*=>\s*45\s*,/
   or die "test runner default timeout is not 45 seconds\n";
my @short_timeout_headers;
find_source(sub {
   return unless -f $File::Find::name;
   my $rel=File::Spec->abs2rel($File::Find::name,$repo); $rel =~ s{\\}{/}g;
   my $body=slurp($File::Find::name);
   while ($body =~ /^\s*#\s*timeout:\s*(\d+)\s*$/mg) {
      push @short_timeout_headers,"$rel:$1" if $1 < 45;
   }
},$test);
@short_timeout_headers and
   die "per-test timeout below 45 seconds remains: @short_timeout_headers\n";

my $retired_game_name='po'.'ng';
my @retired_game_name_hits;
find_source(sub {
   my $path=$File::Find::name;
   my $rel=File::Spec->abs2rel($path,$repo); $rel =~ s{\\}{/}g;
   if (index(lc($rel),$retired_game_name)>=0) {
      push @retired_game_name_hits,"path:$rel";
      return;
   }
   return unless -f $path;
   open(my $fh,'<:raw',$path) or die "read $path: $!\n";
   local $/; my $body=<$fh> // ''; close($fh);
   return if index($body,"\0")>=0;
   push @retired_game_name_hits,"text:$rel"
      if index(lc($body),$retired_game_name)>=0;
},$repo);
@retired_game_name_hits and die "retired paddle-game name remains: @retired_game_name_hits\n";


# Everything under libraries/ and examples/ is cartridge-facing material.
# Libraries and ordinary examples use one root CC0 text and explicit per-file
# notices. The animated-sprite example is the one deliberate exception: its
# complete directory uses a local CC BY-NC-SA 4.0 license because its restored
# artwork is derived from Quick's PICO-8 Free 8x8 Sprites cartridge.
my $animated_rel=File::Spec->catdir(qw(examples 04_renderers player_color animated_sprites));
my $animated_root=File::Spec->catdir($repo,split('/', $animated_rel));
my $animated_license=File::Spec->catfile($animated_root,'LICENSE.txt');
my %animated_exception_docs=map { $_=>1 } (
   'examples/README.md',
);

for my $tree (qw(libraries examples)) {
   my $tree_root=File::Spec->catdir($repo,$tree);
   my $license=File::Spec->catfile($tree_root,'LICENSE.txt');
   -f $license or die "$tree/LICENSE.txt is missing\n";
   my $license_body=slurp($license);
   $license_body =~ /CC0 1\.0 Universal License\s*\n/ &&
   $license_body =~ /4\. Limitations and Disclaimers\./ &&
   $license_body =~ /use of the Work\.\s*\z/
      or die "$tree/LICENSE.txt is not the complete CC0-1.0 text\n";
   if ($tree eq 'examples') {
      $license_body =~ /04_renderers\/player_color\/animated_sprites/ &&
      $license_body =~ /covered by its own `LICENSE\.txt` under CC BY-NC-SA 4\.0/
         or die "examples/LICENSE.txt does not scope the animated-sprite exception\n";
   }

   my @files;
   find_source(sub { push @files,$File::Find::name if -f $_ },$tree_root);
   for my $path (sort @files) {
      next if $path eq $license;
      next if $tree eq 'examples' &&
         ($path eq $animated_license || index($path,$animated_root . '/')==0);
      my $rel=File::Spec->abs2rel($path,$repo);
      next if $rel =~ /(?:^|\/)(?:wrk)(?:\/|$)/;
      # Editor swap/recovery files are transient workspace state, not editable
      # cartridge sources.  Do not demand a source-license notice from them.
      next if basename($path) =~ /^\..*\.sw[pon]\z/;
      # Linker/Stella sidecars produced beside public example ROMs are build
      # products, not editable example sources.  In particular, ordinary example
      # builds leave a same-stem .cfg behind until `make clean`; hygiene must be
      # valid before or after that cleanup just as it is for .map/.sym/.lst.
      next if $rel =~ /\.(?:bin|hex|map|sym|lst|o26|l26)\z/;
       next if $tree eq 'examples' && $rel =~ /\.cfg\z/;
       # Stella's ignored runtime database and SQLite sidecars are not sources.
       next if $tree eq 'examples' && basename($path) =~ /^stella\.sqlite3(?:-(?:journal|wal|shm))?\z/;
      basename($path) !~ /(?:license|copying|copyright)/i
         or die "subordinate license file remains under $tree: $rel\n";
      my $body=slurp($path);
      if ($body =~ /(?:BSD(?:-|\s)|GNU GENERAL PUBLIC LICENSE|\bGPL\b|CC BY(?:-|\b)|Attribution-NonCommercial|ShareAlike)/) {
         $tree eq 'examples' && $animated_exception_docs{$rel} &&
         $body =~ /04_renderers\/player_color\/animated_sprites/ &&
         $body =~ /CC BY-NC-SA 4\.0/
            or die "contradictory license reference remains in $rel\n";
      }
      my $notice="This file is covered under CC0-1.0. See $tree/LICENSE.txt.";
      if ($rel =~ m{^libraries/vcs/fonts/[^/]+\.c26\z}) {
         $notice="This font is covered under CC0-1.0. See libraries/LICENSE.txt.";
      }
      index(substr($body,0,600),$notice)>=0
         or die "$rel lacks its explicit CC0 notice\n";
   }
}

-f $animated_license
   or die "$animated_rel/LICENSE.txt is missing\n";
my $animated_license_body=slurp($animated_license);
$animated_license_body =~ /explicit exception to `examples\/LICENSE\.txt`/ &&
$animated_license_body =~ /Creative Commons\s+Attribution-NonCommercial-ShareAlike 4\.0 International/ &&
$animated_license_body =~ /Free 8x8 Sprites/ &&
$animated_license_body =~ /Creator: Quick/ &&
$animated_license_body =~ m{https://www\.lexaloffle\.com/bbs/\?pid=42374}
   or die "animated-sprite local license or attribution is incomplete\n";
my @animated_files;
find_source(sub { push @animated_files,$File::Find::name if -f $_ },$animated_root);
for my $path (sort @animated_files) {
   next if $path eq $animated_license;
   my $rel=File::Spec->abs2rel($path,$repo);
   next if basename($path) =~ /^\..*\.sw[pon]\z/;
   next if $rel =~ /\.(?:bin|hex|map|sym|lst|o26|l26|cfg)\z/;
   basename($path) !~ /(?:license|copying|copyright)/i
      or die "unexpected second license file remains in animated example: $rel\n";
   my $body=slurp($path);
   my $notice='This example is covered under CC BY-NC-SA 4.0. See LICENSE.txt.';
   index(substr($body,0,600),$notice)>=0
      or die "$rel lacks its explicit local-license notice\n";
   $body !~ /(?:BSD(?:-|\s)|GNU GENERAL PUBLIC LICENSE|\bGPL\b)/
      or die "unrelated software license reference remains in $rel\n";
}

# Core README placement and relative-link sanity.  These checks catch accidental
# file swaps such as copying test/README.md over the repository front page.
my %readme_heading=(
   'README.md' => '# VCSC Toolchain',
   'test/README.md' => '# Test harness notes',
   'developer-notes/README.md' => '# For Developer Eyes Only',
);
for my $rel (sort keys %readme_heading) {
   my $path=File::Spec->catfile($repo,split('/', $rel));
   my $body=slurp($path);
   index($body,$readme_heading{$rel})>=0
      or die "$rel has the wrong primary heading; expected $readme_heading{$rel}\n";
}
index(slurp(File::Spec->catfile($repo,'developer-notes','README.md')),'### `instruction.txt`')>=0
   or die "developer-notes/README.md does not document instruction.txt\n";
my $gitignore=slurp(File::Spec->catfile($repo,'.gitignore'));
index($gitignore,'!developer-notes/instruction.txt')>=0
   or die ".gitignore must preserve developer-notes/instruction.txt in make tar handoffs\n";
my $runtime_gitignore=slurp(File::Spec->catfile($repo,'libraries','runtime','.gitignore'));
index($runtime_gitignore,'libvcsc.l26')>=0
   or die "libraries/runtime/.gitignore must ignore generated libvcsc.l26\n";
index(slurp(File::Spec->catfile($repo,'developer-notes','README.md')),'### `bankswitching.txt`')>=0
   or die "developer-notes/README.md does not document bankswitching.txt\n";
index(slurp(File::Spec->catfile($repo,'developer-notes','README.md')),'### `roadmap.txt`')>=0 &&
index(slurp(File::Spec->catfile($repo,'developer-notes','README.md')),'### `context-history/`')>=0
   or die "developer-notes/README.md does not document the compact-context split\n";

# Every installed/user-facing host tool must use compiler-generated dependency
# files.  Keep dependency generation independent of caller-supplied CFLAGS,
# include the generated .d files, and ignore both object and dependency files.
for my $tool (qw(driver compiler assembler linker archiver simulator disassembler)) {
   my $make=slurp(File::Spec->catfile($repo,$tool,'Makefile'));
   $make =~ /^DEPFLAGS\s*=\s*-MMD\s+-MP\s*$/m
      or die "$tool/Makefile does not define standard .d dependency flags\n";
   index($make,'$(DEPFLAGS)')>=0 &&
   $make =~ /^-include\s+\$\(DEP(?:S)?\)\s*$/m &&
   $make =~ /\.o=\.d/
      or die "$tool/Makefile does not create and include .d dependency files\n";
   my $ignore=slurp(File::Spec->catfile($repo,$tool,'.gitignore'));
   $ignore =~ /^\*\.o\s*$/m && $ignore =~ /^\*\.d\s*$/m
      or die "$tool/.gitignore must ignore *.o and *.d\n";
}
my $sim_core_ignore=slurp(File::Spec->catfile($repo,'simulator','mos6502','.gitignore'));
$sim_core_ignore =~ /^\*\.o\s*$/m && $sim_core_ignore =~ /^\*\.d\s*$/m
   or die "simulator/mos6502/.gitignore must ignore *.o and *.d\n";
my $bankswitching=slurp(File::Spec->catfile($repo,'developer-notes','bankswitching.txt'));
length($bankswitching) <= 16 * 1024 &&
index($bankswitching,'Never use bare "bank 0" without saying which identity is meant.')>=0 &&
index($bankswitching,'file_index(BANKn) = bank_count - 1 - n')>=0 &&
index($bankswitching,'Public VCSC cartridge profiles reserve four bytes')>=0 &&
$bankswitching !~ /^\[ \]/m &&
index($bankswitching,'FA2 extends the FA split-RAM model to six or seven directly selected 4K ROM')>=0 &&
index($bankswitching,'3F lower banks use selector-value descriptors `$00-$FE`; fixed uses `$FF`')>=0 &&
-f File::Spec->catfile($test,'linker_bank_set_256.pl') &&
-f File::Spec->catfile($repo,qw(libraries vcs 3F mapper.c26)) &&
-f File::Spec->catfile($test,'vcs_3e_simulator_oracle.pl') &&
-f File::Spec->catfile($test,'vcs_3f_max_diagnostic.pl') &&
-f File::Spec->catfile($repo,qw(examples 07_diagnostics/bankswitching 3f_max 3f_max_diagnostic.c26)) &&
-f File::Spec->catfile($repo,qw(examples 07_diagnostics/bankswitching 3f_max make_torture.pl)) &&
index(slurp(File::Spec->catfile($repo,qw(examples 07_diagnostics bankswitching 3f_max .gitignore))),'!3f_max_torture_*.s26')>=0 &&
-f File::Spec->catfile($test,'vcs_3e_max_diagnostic.pl') &&
-f File::Spec->catfile($repo,qw(examples 07_diagnostics/bankswitching 3e_max 3e_max_diagnostic.c26)) &&
-f File::Spec->catfile($repo,qw(examples 07_diagnostics/bankswitching 3e_max make_torture.pl)) &&
index(slurp(File::Spec->catfile($repo,qw(examples 07_diagnostics bankswitching 3e_max .gitignore))),'!3e_max_torture_*.s26')>=0 &&
-f File::Spec->catfile($test,'vcs_3ex_max_diagnostic.pl') &&
-f File::Spec->catfile($repo,qw(examples 07_diagnostics/bankswitching 3ex_max 3ex_max_diagnostic.c26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs 3EX mapper.c26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs 3EX bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs 3EX README.md)) &&
-f File::Spec->catfile($repo,qw(examples 07_diagnostics/bankswitching 3ex_max make_torture.pl)) &&
-f File::Spec->catfile($test,'vcs_fc.pl') &&
-f File::Spec->catfile($repo,qw(libraries vcs FC mapper.c26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs FC bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs FC entry.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs FC README.md)) &&
-f File::Spec->catfile($repo,qw(examples 07_diagnostics/bankswitching fc fc_diagnostic.c26)) &&
-f File::Spec->catfile($test,'vcs_f0.pl') &&
-f File::Spec->catfile($repo,qw(libraries vcs F0 mapper.c26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs F0 bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs F0 entry.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs F0 README.md)) &&
-f File::Spec->catfile($repo,qw(examples 07_diagnostics/bankswitching f0 f0_diagnostic.c26)) &&
index($bankswitching,'FC descriptors are')>=0 &&
index($bankswitching,'reserves 112 bytes (`$070`)')>=0 &&
index($bankswitching,'F0 uses physical bank IDs `$00-$0F`')>=0 &&
index($bankswitching,'F0 reserves 96 bytes (`$060`)')>=0 &&
index($bankswitching,'Automatic-call mapper migration is complete.')>=0 &&
-f File::Spec->catfile($repo,qw(libraries vcs E0 mapper.c26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs E0 bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs E0 entry.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs E0 README.md)) &&
-f File::Spec->catfile($test,'vcs_e0.pl') &&
$bankswitching !~ /\[ \] 38e\. Implement\/migrate F0\./ &&
index($bankswitching,'Generic inline-target cross-bank JSR contract')>=0 &&
index($bankswitching,'68 active bytes with 72 reserved')>=0 &&
index($bankswitching,'mapper-specific replicated entry/return')>=0 &&
index($bankswitching,'unchanged original 16-bit logical return PC')>=0 &&
index($bankswitching,'Only the descriptor ABI')>=0 &&
index($bankswitching,'descriptors `$F5-$FA/$FB`')>=0 &&
index($bankswitching,'direct `JMP` is a hard same-bank constraint')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),
      'ordinary cross-bank JMPs are unsupported')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),
      'encode_bank_jump_entry')<0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),
      'BANK_JMP_ENTRY_SIZE')<0 &&
-f File::Spec->catfile($test,'vcs_bankswitching_inline_call_pages.pl') &&
index(slurp(File::Spec->catfile($repo,'compiler','compile_call.c')),'.banktarget %s')>=0 &&
-f File::Spec->catfile($repo,qw(libraries vcs F8 bankcall.s26)) &&
index(slurp(File::Spec->catfile($repo,qw(libraries vcs F8 bankcall.s26))),'__vcsc_generic_bankcall_reserved_end = $6048')>=0 &&
-f File::Spec->catfile($repo,qw(libraries vcs FA bankcall.s26)) &&
slurp(File::Spec->catfile($repo,qw(libraries vcs FA bankcall.s26))) eq slurp(File::Spec->catfile($repo,qw(libraries vcs F8 bankcall.s26))) &&
-f File::Spec->catfile($repo,qw(libraries vcs DPC bankcall.s26)) &&
slurp(File::Spec->catfile($repo,qw(libraries vcs DPC bankcall.s26))) eq slurp(File::Spec->catfile($repo,qw(libraries vcs F8 bankcall.s26))) &&
-f File::Spec->catfile($repo,qw(libraries vcs FA2 bankcall.s26)) &&
index(slurp(File::Spec->catfile($repo,qw(libraries vcs FA2 bankcall.s26))),'__vcsc_generic_bankcall_reserved_end = $6048')>=0 &&
-f File::Spec->catfile($repo,qw(libraries vcs JANE bankcall.s26)) &&
index(slurp(File::Spec->catfile($repo,qw(libraries vcs JANE bankcall.s26))),'__vcsc_generic_bankcall_reserved_end = $6048')>=0 &&
-f File::Spec->catfile($repo,qw(libraries vcs 0840 bankcall.s26)) &&
index(slurp(File::Spec->catfile($repo,qw(libraries vcs 0840 bankcall.s26))),'__vcsc_generic_bankcall_reserved_end = $6048')>=0 &&
-f File::Spec->catfile($repo,qw(libraries vcs UA bankcall.s26)) &&
index(slurp(File::Spec->catfile($repo,qw(libraries vcs UA bankcall.s26))),'__vcsc_generic_bankcall_reserved_end = $6048')>=0 &&
-f File::Spec->catfile($repo,qw(libraries vcs UASW bankcall.s26)) &&
index(slurp(File::Spec->catfile($repo,qw(libraries vcs UASW bankcall.s26))),'__vcsc_generic_bankcall_reserved_end = $6048')>=0 &&
-f File::Spec->catfile($repo,qw(libraries vcs 0FA0 bankcall.s26)) &&
index(slurp(File::Spec->catfile($repo,qw(libraries vcs 0FA0 bankcall.s26))),'__vcsc_generic_bankcall_reserved_end = $6048')>=0 &&
-f File::Spec->catfile($repo,qw(libraries vcs WD bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs 3F bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs 3F entry.s26)) &&
index(slurp(File::Spec->catfile($repo,qw(libraries vcs WD bankcall.s26))),'VCSC_BANKCALL_SELECTOR_BASE = $0038')>=0 &&
index(slurp(File::Spec->catfile($repo,qw(libraries vcs WD bankcall.s26))),'__vcsc_generic_bankcall_reserved_end = $6048')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),'generic_bankcall_reserved_size')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),'vcsc_generic_bankcall_template')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),'vcsc_fa2_bankcall_template')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),'vcsc_jane_bankcall_template')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),'vcsc_m0840_bankcall_template')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),'vcsc_ua_bankcall_template')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),'vcsc_uasw_bankcall_template')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),'vcsc_m0fa0_bankcall_template')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),'vcsc_wd_bankcall_template')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),'vcsc_m3f_bankcall_template')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),'vcsc_fc_bankcall_template')>=0 &&
index(slurp(File::Spec->catfile($repo,'linker','vcsc_ld.c')),'vcsc_f0_bankcall_template')>=0 &&
index($bankswitching,'F8/F8SC/F6/F6SC/F4/F4SC, FA, DPC,')>=0 &&
index($bankswitching,'FA2-24/28, JANE, 0840, UA, UASW, 0FA0, WD, 3F, 3E, FC, F0, and E0 consume it end to end')>=0 &&
index($bankswitching,'Automatic-call mapper migration is complete.')>=0 &&
$bankswitching !~ /^\[ \] 37\./m &&
$bankswitching !~ /^\[ \] 42\./m &&
$bankswitching !~ /^\[ \] 43\./m &&
index($bankswitching,'FE/SCABS is also not an F8-style hotspot mapper.')>=0 &&
index($bankswitching,'WD/Wickstead Design physically uses eight 1K chunks')>=0 &&
index($bankswitching,'logical bank0 is state 1')>=0 &&
index($bankswitching,'logical bank1 is state 2')>=0 &&
$bankswitching !~ /Backfill a 3F public diagnostic cartridge/ &&
$bankswitching !~ /Backfill a 3E public diagnostic cartridge/ &&
$bankswitching !~ /^\[ \] 44\./m &&
index($bankswitching,'DPC is F8 program banking plus two non-CPU-addressable image regions.')>=0 &&
-f File::Spec->catfile($repo,qw(libraries vcs FA2/mapper_24k.c26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs FA2/mapper_28k.c26)) &&
-f File::Spec->catfile($test,'vcs_fa2.pl') &&
index($bankswitching,'`$data_only` banks have file identity and size but no CPU/link address')>=0 &&
$bankswitching !~ /^\[x\]/m
   or die "bankswitching hot record lost durable identities/open work or exceeded 16 KiB\n";
-f File::Spec->catfile($test,'assembler_relocatable_zp_relaxation.pl') &&
-f File::Spec->catfile($test,'linker_banked_archive_reporting.pl') &&
-f File::Spec->catfile($test,'vcs_bankswitching_diagnostic.pl') &&
-f File::Spec->catfile($test,'vcs_fe.pl') &&
-f File::Spec->catfile($repo,qw(libraries vcs FE/mapper.c26)) &&
!source_exists(File::Spec->catfile($repo,qw(libraries vcs FE/mapper.cfg))) &&
-f File::Spec->catfile($repo,qw(examples 07_diagnostics/bankswitching fe fe_diagnostic.c26)) &&
-f File::Spec->catfile($test,'vcs_dpc.pl') &&
-f File::Spec->catfile($repo,qw(libraries vcs DPC/mapper.c26)) &&
!source_exists(File::Spec->catfile($repo,qw(libraries vcs DPC/mapper.cfg))) &&
-f File::Spec->catfile($repo,qw(libraries vcs DPC/registers.c26)) &&
-f File::Spec->catfile($repo,qw(examples 07_diagnostics/bankswitching dpc dpc_diagnostic.c26)) &&
-f File::Spec->catfile($test,'phase_overlay.pl') &&
-f File::Spec->catfile($test,'align_language_placement.pl') &&
-f File::Spec->catfile($test,'vcs_ascii_font_alignment.pl') &&
-f File::Spec->catfile($test,'vcs_big_ascii_font.pl') &&
-f File::Spec->catfile($repo,'libraries','vcs','fonts','big_ascii.c26') &&
-f File::Spec->catfile($test,'vcs_c26_cartridge_profiles.pl') &&
-f File::Spec->catfile($test,'assembler_component_constraints.pl') &&
-f File::Spec->catfile($test,'vcs_interactive_sprite_orientation.pl') &&
-f File::Spec->catfile($test,'vcs_bankswitching_example_make.pl') &&
-f File::Spec->catfile($test,'vcs_standard_renderer_banked.pl') &&
-f File::Spec->catfile($test,'vcs_standard_renderer_banked.cpp') &&
-f File::Spec->catfile($test,'vcs_standard_renderer_banked_stella.pl') &&
-f File::Spec->catfile($test,'page_named_mem_object_codegen_test.c26') &&
-f File::Spec->catfile($test,'stella_snapshot_keys.pl') &&
-f File::Spec->catfile($test,'stella_grade_bank_snapshot.pl') &&
-f File::Spec->catfile($test,'stella_png_rgb_digest.pl') &&
-f File::Spec->catfile($test,'vcs_three_plus_three_score_stella.pl') &&
-f File::Spec->catfile($test,'vcs_player_color_192_stella.pl') &&
-f File::Spec->catfile($test,'vcs_all_five_player_color_192_stella.pl') &&
-f File::Spec->catfile($test,'vcs_all_five_player_color_181_stella.pl') &&
-f File::Spec->catfile($test,'fixtures','player_color_192','reference_interactive_stella_pinned.png') &&
-f File::Spec->catfile($test,'vcs_multisprite_profiles.pl') &&
-f File::Spec->catfile($test,'vcs_multisprite_profiles.cpp') &&
-f File::Spec->catfile($test,'vcs_multisprite_stella.pl') &&
-f File::Spec->catfile($repo,'libraries','vcs','renderers','multisprite','README.md') &&
-f File::Spec->catfile($repo,'libraries','vcs','renderers','multisprite','multisprite.c26') &&
-f File::Spec->catfile($repo,'examples','04_renderers','multisprite','no_score','multisprite_192_interactive.c26') &&
-f File::Spec->catfile($repo,'examples','04_renderers','multisprite','score_above','multisprite_181_score_above_interactive.c26') &&
-f File::Spec->catfile($repo,'examples','04_renderers','multisprite','score_below','multisprite_181_score_below_interactive.c26') &&
-f File::Spec->catfile($repo,'examples','04_renderers','all_five_player_color','no_score','all_five_player_color_192_interactive.c26') &&
!source_exists(File::Spec->catfile($test,'stella_snapshot_keys.py')) &&
!source_exists(File::Spec->catfile($test,'stella_grade_bank_snapshot.py')) &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','bankswitching_diagnostic_suite.c26')) &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','f864','bankswitching_diagnostic.c26') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','standard_renderer','banked_standard_renderer.c26') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','standard_renderer','README.md')
   or die "bank-aware archive/simulator/Stella diagnostics are incomplete\n";
# Maintained Stella tests may receive a command name such as `stella` or
# `Xvfb` through the Makefiles.  Resolve those values through PATH rather than
# treating every nonempty environment override as an already-absolute path.
opendir(my $stella_test_dh,$test) or die "open test directory: $!\n";
my @stella_test_scripts=grep { source_path($_) } map { File::Spec->catfile($test,$_) }
   grep { /\.pl\z/ && -f File::Spec->catfile($test,$_) } readdir($stella_test_dh);
closedir($stella_test_dh);
for my $path (@stella_test_scripts) {
   next if $path eq File::Spec->catfile($test,'source_tree_hygiene.pl');
   my $text=slurp($path);
   if (index($text,'$ENV{VCSC_STELLA}') >= 0) {
      $text =~ /(?:findexe|find_executable)\(\$ENV\{VCSC_STELLA\}\s*\|\|\s*\$ENV\{STELLA\}\s*\|\|\s*'stella'\)/
         or die "$path does not resolve VCSC_STELLA/STELLA through PATH\n";
      index($text,'stella_test_lib.pl') >= 0 && index($text,'vcsc_stella_palette_args') >= 0
         or die "$path does not use the private Stella launch helper\n";
   }
   if (index($text,'$ENV{VCSC_XVFB}') >= 0) {
      $text =~ /(?:findexe|find_executable)\(\$ENV\{VCSC_XVFB\}\s*\|\|\s*\$ENV\{XVFB\}\s*\|\|\s*'Xvfb'\)/
         or die "$path does not resolve VCSC_XVFB/XVFB through PATH\n";
   }
}
my $stella_lib=File::Spec->catfile($test,'stella_test_lib.pl');
my $stella_palette=File::Spec->catfile($test,'fixtures','stella','stella.pal');
my $stella_palette_contract=File::Spec->catfile($test,'stella_palette_contract.pl');
-f $stella_lib && -f $stella_palette && -s $stella_palette == 792 && -f $stella_palette_contract
   or die "pinned Stella palette contract is incomplete\n";
for my $path (@stella_test_scripts) {
   next if $path eq File::Spec->catfile($test,'source_tree_hygiene.pl');
   my $text=slurp($path);
   index($text,'-frame'.'snap')<0 or die "$path still depends on retired selected screenshots\n";
   if($text =~ /^# runner:/m && index($text,'--capture-frames')>=0) {
      index($text,'vcsc_stella_capture_launcher')>=0
         or die "$path bypasses the shared RawStream capture launcher\n";
   }
}
for my $path (@stella_test_scripts) {
   my $text=slurp($path);
   next unless $text =~ /^# runner:/m; # certification drivers, not launch adapters
   next unless $text =~ /(?:exec\(\$stella|my ?\@cmd=\(\$stella|vcsc_stella_capture_launcher\(\$repo,\$stella\))/;
   index($text,'stella_test_lib.pl') >= 0 && index($text,'vcsc_stella_palette_args') >= 0
      or die "$path does not use the pinned Stella palette helper\n";
}
my $diagnostic_stella=slurp(File::Spec->catfile($test,'vcs_diagnostic_cartridge_stella.pl'));
index($diagnostic_stella,q{my@digest_mask=('--mask-rows','125-133','--mask-rows','138-146');}) >= 0
   or die "diagnostic Stella certification no longer uses exact RGB with only live rows masked\n";
index($diagnostic_stella,'stella_pinned.png') >= 0
   or die "diagnostic Stella certification is not using pinned-palette references\n";
my $stella_digest=slurp(File::Spec->catfile($test,'stella_png_rgb_digest.pl'));
index($stella_digest,'normalize-mono') < 0 && index($stella_digest,'normalize-dark') < 0
   or die "Stella RGB digest helper still permits palette-normalizing comparisons\n";

my $top_make=slurp(File::Spec->catfile($repo,'Makefile'));
my @stella_tmp_vars=($top_make =~ /^(STELLA_[A-Z0-9_]+_TEST_TMP)\s*\?=/mg);
my($clean_recipe)=$top_make =~ /^clean:\n((?:\t.*\n)+)/m;
defined($clean_recipe) or die "top-level Makefile has no parseable clean recipe\n";
my @uncleaned_stella_tmp=grep { index($clean_recipe,'$(' . $_ . ')') < 0 } @stella_tmp_vars;
@uncleaned_stella_tmp and die "clean target omits Stella temp variables: @uncleaned_stella_tmp\n";
my $install_manifest=slurp(File::Spec->catfile($repo,'packaging','install.manifest'));
index($top_make,'stella-bank-test: tools')>=0 &&
index($top_make,'--stella')>=0 &&
index($top_make,'perl test/vcs_dpc.pl')>=0 &&
index($top_make,'bankswitching_diagnostic_suite.c26')<0 &&
index($top_make,'stella-renderer-bank-test: tools')>=0 &&
index($top_make,'stella-wide-score-test: tools')>=0 &&
index($top_make,'stella-player-color-192-test: tools')>=0 &&
index($top_make,'stella-all-five-player-color-192-test: tools')>=0 &&
index($top_make,'stella-multisprite-test: tools')>=0 &&
index($top_make,'packaging/install_manifest.pl install')>=0 &&
index($top_make,'stage-release-payload:')>=0 &&
index($top_make,'--scope package-common --scope package-$(RELEASE_PLATFORM)')>=0 &&
index($top_make,'RELEASE_PLATFORM=windows')>=0 &&
index($top_make,'RELEASE_PLATFORM=linux')>=0 &&
index($install_manifest,"package-windows\tfile\t0644\tpackaging/vcsc.cmd\tvcsc.cmd")>=0 &&
index($install_manifest,"package-linux\tfile\t0644\tLINUX.md\tLINUX.md")>=0 &&
index($install_manifest,"libraries\tfile\t0644\tlibraries/runtime/libvcsc.l26\tlibraries/runtime/libvcsc.l26")>=0 &&
index($install_manifest,"libraries\tfile\t0644\tlibraries/runtime/vcsc-runtime.inc\tlibraries/runtime/vcsc-runtime.inc")>=0 &&
index($top_make,'sieve: tools')<0 &&
-f File::Spec->catfile($test,'sieve.pl') &&
-f File::Spec->catfile($test,'install_manifest.pl') &&
index($install_manifest,"libraries\tfile\t0644\tlibraries/vcs/renderers/all_five_player_color_192/all_five_player_color_192.c26\tlibraries/vcs/renderers/all_five_player_color_192/all_five_player_color_192.c26")>=0 &&
index($install_manifest,"libraries\tfile\t0644\tlibraries/vcs/renderers/multisprite/multisprite.c26\tlibraries/vcs/renderers/multisprite/multisprite.c26")>=0 &&
index($install_manifest,"libraries\tfile\t0644\tlibraries/vcs/6507.c26\tlibraries/vcs/6507.c26")>=0 &&
index($install_manifest,"libraries\tfile\t0644\tlibraries/vcs/six_glyph_wide_component.c26\tlibraries/vcs/six_glyph_wide_component.c26")>=0 &&
index($install_manifest,"libraries\tfile\t0644\tlibraries/vcs/six_glyph_big_wide_component.c26\tlibraries/vcs/six_glyph_big_wide_component.c26")>=0 &&
-f File::Spec->catfile($repo,'examples','04_renderers','multisprite','no_score','multisprite_192_interactive.c26') &&
-f File::Spec->catfile($repo,'examples','04_renderers','all_five_player_color','no_score','all_five_player_color_192_interactive.c26') &&
!source_exists(File::Spec->catdir($repo,qw(examples 04_renderers faithful_legacy_player_color))) &&
!source_exists(File::Spec->catdir($repo,qw(examples 04_renderers faithful_legacy_multisprite))) &&
!source_exists(File::Spec->catdir($repo,qw(libraries vcs renderers faithful_legacy_playercolors))) &&
!source_exists(File::Spec->catdir($repo,qw(libraries vcs renderers faithful_legacy_multisprite))) &&
index($install_manifest,'faithful_legacy_')<0
   or die "top-level installed simulator/Stella and manifest coverage is incomplete\n";
my $sim_readme=slurp(File::Spec->catfile($repo,'simulator','README.md'));
index($sim_readme,'--start-bank=N')>=0 &&
index($sim_readme,'mapper=F8')>=0 &&
index($sim_readme,'Stella remains the independent authority')>=0 &&
index($sim_readme,'The region name, window order,')>=0 &&
index($sim_readme,'--reset-on-pc=ADDR')>=0 &&
index($sim_readme,'--split-fill=BYTE')>=0
   or die "simulator documentation lost banked cfg/file-index/reset semantics\n";
-f File::Spec->catfile($test,'superchip_allocation.pl') &&
-f File::Spec->catfile($test,'superchip_direct_access.pl') &&
-f File::Spec->catfile($test,'superchip_locals.pl') &&
-f File::Spec->catfile($test,'superchip_static_locals.pl') &&
-f File::Spec->catfile($test,'split_memory_generic_regions.pl') &&
-f File::Spec->catfile($test,'superchip_parameters.pl') &&
-f File::Spec->catfile($test,'split_memory_value_parameters.pl') &&
-f File::Spec->catfile($test,'superchip_function_returns.pl') &&
-f File::Spec->catfile($test,'split_memory_function_returns.pl') &&
-f File::Spec->catfile($test,'absolute_binding_global_compile_test.c26') &&
-f File::Spec->catfile($test,'absolute_binding_local_compile_test.c26') &&
-f File::Spec->catfile($test,'absolute_binding_array_codegen_test.c26') &&
-f File::Spec->catfile($test,'e2e_absolute_binding_abi_mismatch_fail.c26') &&
-f File::Spec->catfile($test,'ref_object_absolute_binding_error_test.c26') &&
-f File::Spec->catfile($test,'split_memory_return_codegen_test.c26') &&
-f File::Spec->catfile($test,'split_memory_return_void_error_test.c26') &&
-f File::Spec->catfile($test,'split_memory_return_region_conflict_error_test.c26') &&
-f File::Spec->catfile($test,'split_memory_parameter_region_conflict_error_test.c26') &&
-f File::Spec->catfile($test,'linker_startup_main_generic.pl') &&
-f File::Spec->catfile($test,'split_memory_allocation_codegen_test.c26') &&
-f File::Spec->catfile($test,'split_memory_local_codegen_test.c26') &&
-f File::Spec->catfile($test,'split_memory_bitfield_write_codegen_test.c26') &&
-f File::Spec->catfile($test,'split_memory_static_local_codegen_test.c26') &&
-f File::Spec->catfile($test,'function_multiple_code_regions_codegen_test.c26') &&
-f File::Spec->catfile($test,'object_multiple_ro_regions_codegen_test.c26') &&
-f File::Spec->catfile($test,'replicated_rom_placement.pl') &&
-f File::Spec->catfile($test,'replicated_rom_missing_copy.pl') &&
-f File::Spec->catfile($test,'replicated_rom_separate_objects.pl') &&
-f File::Spec->catfile($test,'return_local_coalesce_codegen_test.c26') &&
-f File::Spec->catfile($test,'return_local_coalesce_split_codegen_test.c26') &&
-f File::Spec->catfile($test,'return_local_coalesce_fallback_codegen_test.c26') &&
-f File::Spec->catfile($test,'return_local_coalescing.pl') &&
!source_exists(File::Spec->catfile($test,'function_multiple_code_regions_item21_error_test.c26')) &&
	!source_exists(File::Spec->catfile($test,'split_memory_static_local_error_test.c26')) &&
!source_exists(File::Spec->catfile($test,'split_memory_local_error_test.c26')) &&
!source_exists(File::Spec->catfile($test,'split_memory_bitfield_write_error_test.c26')) &&
index(slurp(File::Spec->catfile($repo,'libraries','vcs','4KSC/ram.c26')),
      'mem cartram { $read_start:0xF080 $write_start:0xF000 $size:0x0080 $rw $read_hazard };')>=0
   or die "automatic Superchip allocation implementation or regression coverage is missing\n";
my $compiler_readme=slurp(File::Spec->catfile($repo,'compiler','README.md'));
my $abi_text=slurp(File::Spec->catfile($repo,'compiler','ABI.txt'));
my $linker_readme=slurp(File::Spec->catfile($repo,'linker','README.md'));
my $test_readme=slurp(File::Spec->catfile($repo,'test','README.md'));
index($compiler_readme,'bind that local directly to `$$`')>=0 &&
index($abi_text,'Returned-local coalescing')>=0 &&
index($linker_readme,'`RETURN COALESCING` is descriptive')>=0 &&
index($test_readme,'return_local_coalescing.pl')>=0
   or die "return-local coalescing documentation is incomplete\n";

my $banked_renderer_make=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','standard_renderer','Makefile'));
$banked_renderer_make =~ /^all:\s+f8\.bin\s*$/m &&
$banked_renderer_make =~ /^play:\s+f8\.bin\s*\n\s*echo WARNING: ignoring user specific settings\s*\n\s*stella\s+-dev\.settings\s+1\s+-dev\.stats\s+1\s+-dev\.tv\.jitter\s+0\s+-basedir\s+"\$\(CURDIR\)"\s+-userdir\s+"\$\(CURDIR\)"\s+-bs\s+F8\s+"\$\(CURDIR\)\/f8\.bin"\s*$/m &&
$banked_renderer_make !~ /f6\.bin|f4\.bin|f8sc\.bin/ &&
index($banked_renderer_make,'vcs_standard_4k_ntsc.cfg')<0
   or die "banked standard renderer must remain one consolidated F8 public diagnostic\n";

my $standard_renderer_source=slurp(File::Spec->catfile($repo,'libraries','vcs','renderers','standard_4k_ntsc','standard_4k_ntsc_renderer.s26'));
index($standard_renderer_source,'.segmentregion "RENDERER_CODE", startup')>=0 &&
index($standard_renderer_source,'.segmentalign "RENDERER_CODE", 256')>=0 &&
index($standard_renderer_source,'.segmentprivate "RENDERER_CODE"')>=0 &&
index($standard_renderer_source,'.callstackextra 4')>=0
   or die "standard renderer lost object-owned placement or hidden-stack constraints
";
for my $component (
   'all_five/all_five.c26',
   'all_five_unofficial/all_five_unofficial.c26',
) {
   my $source=assembly_legacy_view(slurp(File::Spec->catfile($repo,'libraries','vcs','renderers',split('/',$component))));
   index($source,'asm .callstackextra 4;')>=0
      or die "$component lost its object-owned inline-assembly stack allowance\n";
}
{
   my $component='multisprite/multisprite.c26';
   my $source=assembly_legacy_view(slurp(File::Spec->catfile($repo,'libraries','vcs','renderers',split('/',$component))));
   index($source,'asm .callstackextra 2;')>=0
      or die "$component lost its reduced object-owned inline-assembly stack allowance\n";
}
for my $component (
   'player_color/player_color.c26',
   'player_color_181_unofficial/player_color_181_unofficial.c26',
) {
   my $source=assembly_legacy_view(slurp(File::Spec->catfile($repo,'libraries','vcs','renderers',split('/',$component))));
   index($source,'asm .callstackextra 0;')>=0 &&
   index($source,'TEMPLATE_object_masks')<0 &&
   index($source,'asm dec.z TEMPLATE_ball_y;')>=0
      or die "$component lost its mask-free direct-countdown zero-extra-stack contract\n";
}
my $player_color_source=assembly_legacy_view(slurp(File::Spec->catfile($repo,'libraries','vcs','renderers','player_color','player_color.c26')));
index($player_color_source,'parameter lines;')>=0 &&
index($player_color_source,'#if TEMPLATE_lines == 192')>=0 &&
index($player_color_source,'#elif TEMPLATE_lines == 181')>=0 &&
index($player_color_source,'#elif TEMPLATE_lines == 170')>=0 &&
index($player_color_source,'asm .callstackextra 0;')>=0 &&
index($player_color_source,'TEMPLATE_object_masks')<0 &&
index($player_color_source,'asm jsr @TEMPLATE_prepare_object_masks;')<0 &&
index($player_color_source,'asm jsr @prepare_one;')<0 &&
index($player_color_source,'asm jsr @set_range;')<0 &&
index($player_color_source,'asm dec.z TEMPLATE_ball_y;')>=0 &&
index($player_color_source,'asm cmp.z TEMPLATE_ball_y;')>=0
   or die "parameterized player_color lost its official direct-countdown zero-extra-stack contract\n";
my $vcs_machine=slurp(File::Spec->catfile($repo,'libraries','vcs','vcs.c26'));
index($vcs_machine,'mem rom')<0
   or die "vcs.c26 must describe the machine only; cartridge ROM belongs to a profile\n";
my $vcs_2k_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','2K/mapper.c26'));
index($vcs_2k_profile,'mem rom { $start:0xf800 $size:0x07f8 $ro $priority:1 };')>=0 &&
(index($vcs_2k_profile,'$signature:2K')>=0 || index($vcs_2k_profile,'$signature:"2K"')>=0) &&
index($vcs_2k_profile,'$image_size:0x0800')>=0 &&
index($vcs_2k_profile,'$vectors_offset:0x07fa')>=0
   or die "2K/mapper.c26 lost its canonical 2K mapping or vector reservation\n";
my $vcs_4k_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','4K/mapper.c26'));
index($vcs_4k_profile,'mem rom { $start:0xf000 $size:0x0ff8 $ro $priority:1 };')>=0 &&
(index($vcs_4k_profile,'$signature:4K')>=0 || index($vcs_4k_profile,'$signature:"4K"')>=0) &&
index($vcs_4k_profile,'$vectors_offset:0x0ffa')>=0
   or die "4K/mapper.c26 lost its allocatable-bytes-only ROM declaration\n";
my $score_source=slurp(File::Spec->catfile($repo,'examples','02_components','six_digit_score','score.c26'));
my $score_make=slurp(File::Spec->catfile($repo,'examples','02_components','six_digit_score','Makefile'));
my $examples_build=slurp(File::Spec->catfile($test,'vcs_examples_build.pl'));
index($score_source,'include "2K/mapper.c26"')>=0 &&
index($score_make,'-T $(VCS_DIR)/vcs.cfg')<0 &&
index($score_make,'-eq 2048')>=0 &&
index($examples_build,'sub profile_from_source')>=0 &&
index($examples_build,q{include\s+"2K\/mapper\.c26"})>=0 &&
index($examples_build,q{include\s+"F8\/mapper\.c26"})>=0 &&
index($examples_build,q{include\s+"0840\/mapper\.c26"})>=0 &&
index($examples_build,q{include\s+"UA\/mapper\.c26"})>=0 &&
index($examples_build,q{include\s+"UASW\/mapper\.c26"})>=0 &&
index($examples_build,q{include\s+"0FA0\/mapper\.c26"})>=0 &&
index($examples_build,q{include\s+"E0\/mapper\.c26"})>=0 &&
index($examples_build,q{instantiate\s+"3F\/mapper\.c26"})>=0 &&
index($examples_build,q{instantiate\s+"3E\/mapper\.c26"})>=0 &&
index($examples_build,q{$profile eq '2k'})>=0 &&
index($examples_build,q{$profile eq 'f8'})>=0 &&
index($examples_build,q{$profile eq '0840'})>=0 &&
index($examples_build,q{$profile eq 'ua'})>=0 &&
index($examples_build,q{$profile eq 'uasw'})>=0 &&
index($examples_build,q{$profile eq '0fa0'})>=0 &&
index($examples_build,q{$profile eq 'e0'})>=0 &&
index($examples_build,q{$profile eq '3f'})>=0 &&
index($examples_build,q{$profile eq '3e'})>=0 &&
index($examples_build,q{'disassembler','roundtrip.pl'})>=0 &&
index($examples_build,'disassembler-roundtrip')>=0 &&
index($examples_build,'example disassembler round trip failed')>=0
   or die "editable example cartridge-profile/disassembler coverage is incomplete
";
-f File::Spec->catfile($test,'vcsc_disassembler_hardening.pl')
   or die "missing vcsc_disassembler_hardening.pl
";

# vcsc-disas is a first-class shipped tool on every package/install path.  Keep
# these source-level assertions even on hosts that cannot execute a MinGW build.
index($top_make,'./disassembler install')>=0 &&
index($top_make,'bin/vcsc-disas.exe')>=0 &&
index($top_make,'bin/vcsc-disas')>=0 &&
index($top_make,'vcsc-disas.exe; do')>=0 &&
index($top_make,'vcsc-sim vcsc-disas; do')>=0 &&
index($top_make,'for exe in vcsc vcsc-cc1 vcsc-as vcsc-ld vcsc-ar vcsc-sim vcsc-disas; do test -x "$$stage/bin/$$exe"; done')>=0 &&
index($top_make,'"$$stage/bin/vcsc-disas" -V')>=0
   or die "vcsc-disas install/Linux/Windows package integration is incomplete
";

# The two historically monolithic E2E drivers are implementation helpers now;
# their public test cases are fixed-size shards so the outer --jobs pool can
# schedule the work without nested worker pools.
for my $i (1..8) {
   my $path=File::Spec->catfile($test,"vcs_examples_build_${i}of8.test");
   -f $path or die "missing examples-build shard descriptor $path\n";
   my $body=slurp($path);
   index($body,"--shard $i/8")>=0
      or die "examples-build shard $i/8 has the wrong runner\n";
   index($body,'# timeout: 900')>=0
      or die "examples-build shard $i/8 lost the uniform 900-second ceiling\n";
}
my @score_shards=(
   ['player_color_181',1],
   ['all_five_181',0],
   ['player_color_181_unofficial',0],
   ['all_five_181_unofficial',0],
);
for my $entry (@score_shards) {
   my($family,$mixed)=@$entry;
   my $path=File::Spec->catfile($test,"vcs_score_composition_raster_${family}.test");
   -f $path or die "missing score-composition shard descriptor $path\n";
   my $body=slurp($path);
   index($body,"--family $family")>=0
      or die "score-composition shard $family has the wrong runner\n";
   my $has_mixed=index($body,'--mixed')>=0 ? 1 : 0;
   $has_mixed==$mixed
      or die "score-composition mixed-instance coverage is assigned incorrectly for $family\n";
}
my $wide_source=slurp(File::Spec->catfile($repo,'examples','02_components','wide_score','wide_score.c26'));
my $wide_make=slurp(File::Spec->catfile($repo,'examples','02_components','wide_score','Makefile'));
index($wide_source,'include "2K/mapper.c26"')>=0 &&
index($wide_source,'instantiate "six_glyph_wide_component.c26" as score')>=0 &&
index($wide_make,'-T $(VCS_DIR)/vcs.cfg')<0 &&
index($wide_make,'-eq 2048')>=0 &&
-f File::Spec->catfile($test,'vcs_six_glyph_wide.pl') &&
-f File::Spec->catfile($test,'vcs_six_glyph_wide_181.pl') &&
-f File::Spec->catfile($test,'vcs_six_glyph_wide_raster.cpp') &&
-f File::Spec->catfile($test,'vcs_six_glyph_wide_stella.pl') &&
-f File::Spec->catfile($repo,'examples','04_renderers','player_color','score_above','wide','player_color_181_wide_score_above_interactive.c26') &&
-f File::Spec->catfile($repo,'examples','04_renderers','player_color','score_below','wide','player_color_181_wide_score_below_interactive.c26') &&
-f File::Spec->catfile($repo,'test','fixtures','vcs_examples','05_wide_score','reference_stella_pinned.png')
   or die "widely spaced score example, tests, or oracle are incomplete
";
my $big_wide_source=slurp(File::Spec->catfile($repo,'examples','02_components','big_wide_score','big_wide_score.c26'));
my $big_wide_make=slurp(File::Spec->catfile($repo,'examples','02_components','big_wide_score','Makefile'));
index($big_wide_source,'include "fonts/big_decimal.c26"')>=0 &&
index($big_wide_source,'instantiate "six_glyph_big_wide_component.c26" as score')>=0 &&
index($big_wide_source,'vcs_ntsc_wait_component_scanlines(87)')>=0 &&
index($big_wide_source,'vcs_ntsc_wait_scanlines(86)')>=0 &&
index($big_wide_make,'-eq 2048')>=0 &&
-f File::Spec->catfile($repo,'libraries','vcs','fonts','big_decimal.c26') &&
-f File::Spec->catfile($repo,'libraries','vcs','fonts','big_hex.c26') &&
-f File::Spec->catfile($repo,'libraries','vcs','six_glyph_big_wide_component.c26') &&
-f File::Spec->catfile($test,'vcs_big_font_family.pl') &&
-f File::Spec->catfile($test,'vcs_six_glyph_big_wide.pl') &&
-f File::Spec->catfile($test,'vcs_six_glyph_big_wide_raster.cpp')
   or die "big 8x16 wide score family, example, or tests are incomplete
";
my $bank_example_make=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','f864','Makefile'));
index($bank_example_make,'-DVCS_NO_DEFAULT_ROM')<0 &&
index($bank_example_make,'$(VCS_DIR)/vcs.cfg')<0 &&
index($bank_example_make,'$(VCS_DIR)/F8/mapper.cfg')<0
   or die "public bank diagnostics must build from C26 topology without linker cfg input\n";
my $fa_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','FA/mapper.c26'));
my $fa_example_make=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','fa_ram_plus','Makefile'));
index($fa_profile,'$bankcall')>=0 &&
index($fa_profile,'#ifdef VCSC_INLINE_BANKCALL')<0 &&
index($fa_example_make,'-DVCSC_INLINE_BANKCALL=1')<0
   or die "FA RAM Plus profile must use the descriptor bank-call ABI unconditionally\n";
my $jane_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','JANE/mapper.c26'));
my $jane_example_make=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','jane','Makefile'));
my $m0840_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','0840/mapper.c26'));
my $m0840_example_make=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','0840','Makefile'));
my $ua_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','UA/mapper.c26'));
my $uasw_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','UASW/mapper.c26'));
my $ua_example_make=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','ua','Makefile'));
my $m0fa0_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','0FA0/mapper.c26'));
my $m0fa0_example_make=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','0fa0','Makefile'));
my $wd_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','WD/mapper.c26'));
my $wd_example_make=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','wd','Makefile'));
my $m3f_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','3F/mapper.c26'));
my $m3e_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','3E/mapper.c26'));
my $dpc_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','DPC/mapper.c26'));
my $dpc_example_make=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','dpc','Makefile'));
my $fa2_24_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','FA2/mapper_24k.c26'));
my $fa2_28_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','FA2/mapper_28k.c26'));
my $fa2_example_make=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','fa2','Makefile'));
index($dpc_profile,'$bankcall')>=0 &&
index($dpc_profile,'#ifdef VCSC_INLINE_BANKCALL')<0 &&
index($dpc_example_make,'-DVCSC_INLINE_BANKCALL=1')<0 &&
index($jane_profile,'$bankcall')>=0 &&
index($jane_profile,'#ifdef VCSC_INLINE_BANKCALL')<0 &&
index($jane_profile,'$bankcall_descriptor:0xf0')>=0 &&
index($jane_profile,'$bankcall_descriptor:0xf1')>=0 &&
index($jane_profile,'$bankcall_descriptor:0xf8')>=0 &&
index($jane_profile,'$bankcall_descriptor:0xf9')>=0 &&
index($jane_example_make,'-DVCSC_INLINE_BANKCALL=1')<0 &&
index($fa2_24_profile,'$bankcall')>=0 &&
index($fa2_24_profile,'#ifdef VCSC_INLINE_BANKCALL')<0 &&
index($fa2_28_profile,'$bankcall')>=0 &&
index($fa2_28_profile,'#ifdef VCSC_INLINE_BANKCALL')<0 &&
index($fa2_example_make,'-DVCSC_INLINE_BANKCALL=1')<0 &&
!source_exists(File::Spec->catfile($repo,'linker','legacy_bankcall.s26')) &&
index($top_make,'legacy_inline_bankcall')<0 &&
index($install_manifest,'libraries/vcs/FA2/bankcall.s26')>=0 &&
index($install_manifest,'libraries/vcs/DPC/bankcall.s26')>=0 &&
index($install_manifest,'libraries/vcs/JANE/bankcall.s26')>=0 &&
index($m0840_profile,'$bankcall')>=0 &&
index($m0840_profile,'#ifdef VCSC_INLINE_BANKCALL')<0 &&
index($m0840_profile,'$bankcall_descriptor:0x00')>=0 &&
index($m0840_profile,'$bankcall_descriptor:0x40')>=0 &&
index($m0840_example_make,'-DVCSC_INLINE_BANKCALL=1')<0 &&
index($install_manifest,'libraries/vcs/0840/bankcall.s26')>=0 &&
index($ua_profile,'$bankcall')>=0 &&
index($ua_profile,'#ifdef VCSC_INLINE_BANKCALL')<0 &&
index($ua_profile,'$bankcall_descriptor:0x20')>=0 &&
index($ua_profile,'$bankcall_descriptor:0x40')>=0 &&
index($uasw_profile,'$bankcall')>=0 &&
index($uasw_profile,'#ifdef VCSC_INLINE_BANKCALL')<0 &&
index($uasw_profile,'$bankcall_descriptor:0x40')>=0 &&
index($uasw_profile,'$bankcall_descriptor:0x20')>=0 &&
index($ua_example_make,'-DVCSC_INLINE_BANKCALL=1')<0 &&
index($install_manifest,'libraries/vcs/UA/bankcall.s26')>=0 &&
index($install_manifest,'libraries/vcs/UASW/bankcall.s26')>=0 &&
index($m0fa0_profile,'$bankcall')>=0 &&
index($m0fa0_profile,'#ifdef VCSC_INLINE_BANKCALL')<0 &&
index($m0fa0_profile,'$bankcall_descriptor:0xc0')>=0 &&
index($m0fa0_profile,'$bankcall_descriptor:0xa0')>=0 &&
index($m0fa0_example_make,'-DVCSC_INLINE_BANKCALL=1')<0 &&
index($install_manifest,'libraries/vcs/0FA0/bankcall.s26')>=0 &&
index($wd_profile,'$bankcall')>=0 &&
index($wd_profile,'$bankcall_descriptor:0x01')>=0 &&
index($wd_profile,'$bankcall_descriptor:0x02')>=0 &&
index($wd_profile,'$select_access:0x0039')>=0 &&
index($wd_profile,'$select_access:0x003a')>=0 &&
index($wd_example_make,'-DVCSC_INLINE_BANKCALL=1')<0 &&
index($install_manifest,'libraries/vcs/WD/bankcall.s26')>=0 &&
index($m3f_profile,'$bankcall')>=0 &&
index($m3f_profile,'$bankcall_descriptor:0x00')>=0 &&
index($m3f_profile,'$bankcall_descriptor:0xff')>=0 &&
index($install_manifest,'libraries/vcs/3F/bankcall.s26')>=0 &&
index($install_manifest,'libraries/vcs/3F/entry.s26')>=0 &&
index($m3e_profile,'$bankcall')>=0 &&
index($m3e_profile,'$bankcall_descriptor:0x00')>=0 &&
index($m3e_profile,'$bankcall_descriptor:0xff')>=0 &&
index($m3e_profile,'$size:0x40000')>=0 &&
index($m3e_profile,'$bank_size:0x0400')>=0 &&
index($install_manifest,'libraries/vcs/3E/bankcall.s26')>=0 &&
index($install_manifest,'libraries/vcs/3E/entry.s26')>=0
   or die "migrated descriptor profiles or pending inline mapper packaging/opt-ins are inconsistent\n";
my @mapper_dirs = qw(0840 0FA0 2K 3E 3EX 3F 4K 4KSC CV DPC E0 F0 F4 F4SC F6 F6SC F8 F8SC FA FA2 FC FE JANE OMNI UA UASW WD);
for my $mapper (@mapper_dirs) {
   $mapper =~ /^[A-Z0-9]+$/
      or die "mapper directory '$mapper' must use an uppercase Stella-style alphanumeric name\n";
   -d File::Spec->catdir($repo,'libraries','vcs',$mapper)
      or die "missing mapper support directory libraries/vcs/$mapper\n";
}
for my $legacy (qw(
   bankcall.s26 superchip.c26 fa_ram_plus.c26 commavid.c26 dpc.c26
   vcs_2k.c26 vcs_2k_cv.c26 vcs_4k.c26 vcs_4k_sc.c26
   vcs_8k_f8.c26 vcs_8k_f8sc.c26 vcs_16k_f6.c26 vcs_16k_f6sc.c26
   vcs_32k_f4.c26 vcs_32k_f4sc.c26
)) {
   !source_exists(File::Spec->catfile($repo,'libraries','vcs',$legacy))
      or die "legacy flat mapper support file remains: libraries/vcs/$legacy\n";
}
my $lowercase_fa2=File::Spec->catdir($repo,'libraries','vcs','fa2');
!(-d $lowercase_fa2 && source_path($lowercase_fa2))
   or die "lowercase libraries/vcs/fa2 mapper directory remains\n";
-f File::Spec->catfile($repo,qw(libraries vcs F8 bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs F8SC bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs F6 bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs F6SC bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs F4 bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs F4SC bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs FA bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs DPC bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs FA2 bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs JANE bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs 0840 bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs UA bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs UASW bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs 0FA0 bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs WD bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs 3F bankcall.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs 3F entry.s26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs 4KSC ram.c26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs FA ram.c26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs CV ram.c26)) &&
-f File::Spec->catfile($repo,qw(libraries vcs DPC registers.c26))
   or die "mapper-specific support files are not contained by mapper directories\n";
for my $profile (qw(2K/mapper.c26 CV/mapper.c26 4K/mapper.c26 4KSC/mapper.c26 F8/mapper.c26 0840/mapper.c26 UA/mapper.c26 UASW/mapper.c26 0FA0/mapper.c26 E0/mapper.c26 WD/mapper.c26 3F/mapper.c26 3E/mapper.c26 FA/mapper.c26 F6/mapper.c26 JANE/mapper.c26 F4/mapper.c26 F8SC/mapper.c26 F6SC/mapper.c26 F4SC/mapper.c26 OMNI/mapper.c26)) {
   -f File::Spec->catfile($repo,'libraries','vcs',$profile)
      or die "missing migrated C26 cartridge profile $profile\n";
   index($install_manifest,"libraries/vcs/$profile")>=0
      or die "$profile is not owned by packaging/install.manifest\n";
}
-f File::Spec->catfile($repo,'libraries','vcs','CV/ram.c26') &&
-f File::Spec->catfile($repo,'libraries','vcs','CV/mapper.c26') &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','CV/mapper.cfg')) &&
index($install_manifest,'libraries/vcs/CV/ram.c26')>=0 &&
index($install_manifest,'libraries/vcs/CV/mapper.c26')>=0 &&
index($install_manifest,'libraries/vcs/CV/mapper.cfg')<0 &&
-f File::Spec->catfile($test,'vcs_cv.pl') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','cv','cv_diagnostic.c26') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','cv','README.md')
   or die "CV profile/diagnostic support is missing installation or test coverage\n";
-f File::Spec->catfile($repo,'libraries','vcs','0840/mapper.c26') &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','0840/mapper.cfg')) &&
-f File::Spec->catfile($repo,'libraries','vcs','0840/bankcall.s26') &&
index($install_manifest,'libraries/vcs/0840/mapper.c26')>=0 &&
index($install_manifest,'libraries/vcs/0840/bankcall.s26')>=0 &&
index($install_manifest,'libraries/vcs/0840/mapper.cfg')<0 &&
-f File::Spec->catfile($test,'vcs_0840.pl') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','0840','econobanking_diagnostic.c26') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','0840','README.md')
   or die "0840 profile/diagnostic support is missing installation or test coverage\n";
-f File::Spec->catfile($repo,'libraries','vcs','UA/mapper.c26') &&
-f File::Spec->catfile($repo,'libraries','vcs','UASW/mapper.c26') &&
-f File::Spec->catfile($repo,'libraries','vcs','UA/bankcall.s26') &&
-f File::Spec->catfile($repo,'libraries','vcs','UASW/bankcall.s26') &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','UA/mapper.cfg')) &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','UASW/mapper.cfg')) &&
index($install_manifest,'libraries/vcs/UA/mapper.c26')>=0 &&
index($install_manifest,'libraries/vcs/UASW/mapper.c26')>=0 &&
index($install_manifest,'libraries/vcs/UA/bankcall.s26')>=0 &&
index($install_manifest,'libraries/vcs/UASW/bankcall.s26')>=0 &&
index($install_manifest,'libraries/vcs/UA/mapper.cfg')<0 &&
index($install_manifest,'libraries/vcs/UASW/mapper.cfg')<0 &&
-f File::Spec->catfile($test,'vcs_ua.pl') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','ua','ua_diagnostic.c26') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','ua','uasw_diagnostic.c26') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','ua','ua_diagnostic_common.c26') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','ua','README.md')
   or die "UA/UASW profile/diagnostic support is missing installation or test coverage\n";
for my $moved (
   [qw(07_diagnostics/bankswitching ua ua_diagnostic_common.c26)],
) {
   my $name=$moved->[-1];
   -f File::Spec->catfile($repo,'examples',@$moved)
      or die "example-local helper is missing: $name\n";
   my $old_helper=File::Spec->catfile($repo,'examples','_common',$name);
   !(-f $old_helper && source_path($old_helper))
      or die "narrow helper leaked into examples/_common: $name\n";
}
-f File::Spec->catfile($repo,'examples','_common','all_five_player_color_181_interactive_common.c26')
   or die "shared all-five/player-color interactive helper is missing from examples/_common\n";
-f File::Spec->catfile($repo,'examples','_common','three_plus_three_controls.c26')
   or die "shared three-plus-three score controls are missing from examples/_common\n";
-f File::Spec->catfile($repo,'examples','_common','multisprite_228_interactive_common.c26')
   or die "cross-family 228-line multisprite helper is missing from examples/_common\n";
-f File::Spec->catfile($repo,'libraries','vcs','0FA0/mapper.c26') &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','0FA0/mapper.cfg')) &&
-f File::Spec->catfile($repo,'libraries','vcs','0FA0/bankcall.s26') &&
index($install_manifest,'libraries/vcs/0FA0/mapper.c26')>=0 &&
index($install_manifest,'libraries/vcs/0FA0/mapper.cfg')<0 &&
index($install_manifest,'libraries/vcs/0FA0/bankcall.s26')>=0 &&
-f File::Spec->catfile($test,'vcs_0fa0.pl') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','0fa0','fotomania_diagnostic.c26') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','0fa0','README.md')
   or die "0FA0 profile/diagnostic support is missing installation or test coverage\n";
-f File::Spec->catfile($repo,'libraries','vcs','E0/mapper.c26') &&
-f File::Spec->catfile($repo,'libraries','vcs','E0/bankcall.s26') &&
-f File::Spec->catfile($repo,'libraries','vcs','E0/entry.s26') &&
-f File::Spec->catfile($repo,'libraries','vcs','E0/README.md') &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','E0/mapper.cfg')) &&
index($install_manifest,'libraries/vcs/E0/mapper.c26')>=0 &&
index($install_manifest,'libraries/vcs/E0/bankcall.s26')>=0 &&
index($install_manifest,'libraries/vcs/E0/entry.s26')>=0 &&
index($install_manifest,'libraries/vcs/E0/README.md')>=0 &&
index($install_manifest,'libraries/vcs/E0/mapper.cfg')<0 &&
-f File::Spec->catfile($test,'vcs_e0.pl') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','e0','e0_diagnostic.c26') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','e0','README.md') &&
index($top_make,'test/vcs_e0.pl')>=0
   or die "E0 profile/diagnostic support is missing installation or Stella/test coverage\n";
-f File::Spec->catfile($repo,'libraries','vcs','tia_mirror_40.c26') &&
-f File::Spec->catfile($repo,'libraries','vcs','3F/mapper.c26') &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','3F/mapper_8k.c26')) &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','3F/mapper_16k.c26')) &&
-f File::Spec->catfile($repo,'libraries','vcs','3E/mapper.c26') &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','3E/mapper_8k.c26')) &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','3E/mapper_16k.c26')) &&
-f File::Spec->catfile($repo,'libraries','vcs','3E/bankcall.s26') &&
-f File::Spec->catfile($repo,'libraries','vcs','3E/entry.s26') &&
-f File::Spec->catfile($repo,'libraries','vcs','3E/swapram.s26') &&
-f File::Spec->catfile($repo,'libraries','vcs','3E/README.md') &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','3F/mapper_8k.cfg')) &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','3E/mapper_8k.cfg')) &&
-f File::Spec->catfile($test,'vcs_3f_3e.pl') &&
-f File::Spec->catfile($test,'vcs_3e_swapram_helpers.pl') &&
-f File::Spec->catfile($test,'vcs_3e_swapram_acceptance.pl') &&
-f File::Spec->catfile($test,'vcs_3e_swapram_restore.pl') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','3f','3f_diagnostic.c26') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','3e','3e_diagnostic.c26') &&
index($install_manifest,'libraries/vcs/tia_mirror_40.c26')>=0 &&
index($install_manifest,'libraries/vcs/3F/mapper.c26')>=0 &&
index($install_manifest,'libraries/vcs/3F/bankcall.s26')>=0 &&
index($install_manifest,'libraries/vcs/3F/entry.s26')>=0 &&
index($install_manifest,'libraries/vcs/3F/mapper_8k.c26')<0 &&
index($install_manifest,'libraries/vcs/3F/mapper_16k.c26')<0 &&
index($install_manifest,'libraries/vcs/3E/mapper.c26')>=0 &&
index($install_manifest,'libraries/vcs/3E/mapper_8k.c26')<0 &&
index($install_manifest,'libraries/vcs/3E/mapper_16k.c26')<0 &&
index($install_manifest,'libraries/vcs/3E/bankcall.s26')>=0 &&
index($install_manifest,'libraries/vcs/3E/entry.s26')>=0 &&
index($install_manifest,'libraries/vcs/3E/swapram.s26')>=0 &&
index($install_manifest,'libraries/vcs/3E/README.md')>=0 &&
index($top_make,'test/vcs_3f_3e.pl')>=0
   or die "3F/3E profile/diagnostic support is missing installation or Stella/test coverage\n";
-f File::Spec->catfile($repo,'libraries','vcs','JANE/mapper.c26') &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','JANE/mapper.cfg')) &&
-f File::Spec->catfile($repo,'libraries','vcs','JANE/bankcall.s26') &&
index($install_manifest,'libraries/vcs/JANE/mapper.c26')>=0 &&
index($install_manifest,'libraries/vcs/JANE/bankcall.s26')>=0 &&
index($install_manifest,'libraries/vcs/JANE/mapper.cfg')<0 &&
-f File::Spec->catfile($test,'vcs_jane.pl') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','jane','jane_diagnostic.c26') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','jane','README.md')
   or die "JANE profile/diagnostic support is missing installation or test coverage\n";
-f File::Spec->catfile($repo,'libraries','vcs','FA/ram.c26') &&
index($install_manifest,'libraries/vcs/FA/ram.c26')>=0 &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','FA/mapper.cfg')) &&
index($install_manifest,'libraries/vcs/FA/mapper.cfg')<0
   or die "FA/RAM Plus profile support is missing installation coverage\n";
!source_exists(File::Spec->catfile($repo,'libraries','vcs','4KSC/mapper.cfg')) &&
index($install_manifest,'libraries/vcs/4KSC/mapper.cfg')<0 &&
-f File::Spec->catfile($test,'vcs_4ksc.pl') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','4ksc','4ksc_diagnostic.c26')
   or die "4KSC profile/diagnostic support is missing installation or test coverage\n";
my $direct_profile=slurp(File::Spec->catfile($repo,'test','vcs_direct_8k.c26'));
!source_exists(File::Spec->catfile($repo,'libraries','vcs','vcs_direct_8k.c26')) &&
index($install_manifest,'libraries/vcs/vcs_direct_8k.c26')<0
   or die "synthetic direct-8K profile escaped test-only scope\n";
my $omni_profile=slurp(File::Spec->catfile($repo,'libraries','vcs','OMNI/mapper.c26'));
index($direct_profile,'No real hardware currently supports this exact configuration')>=0 &&
index($omni_profile,'No real hardware currently supports this configuration')>=0 &&
(index($omni_profile,'$signature:OMNI')>=0 || index($omni_profile,'$signature:"OMNI"')>=0) &&
index($omni_profile,'mem cartram { $start:0x1000 $size:0x1000 $rw }')>=0 &&
-f File::Spec->catfile($test,'vcs_omni_32k.pl') &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','OMNI/mapper.cfg')) &&
index($install_manifest,'libraries/vcs/OMNI/mapper.cfg')<0 &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','omni','omni_diagnostic.c26') &&
-f File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','omni','README.md')
   or die "test-only direct/OMNI certification profiles, simulator-map diagnostic or hardware-status comments are incomplete\n";
!source_exists(File::Spec->catfile($repo,'libraries','vcs','vcs.cfg')) &&
index($install_manifest,'libraries/vcs/vcs.cfg')<0
   or die "obsolete vcs.cfg unexpectedly remains in installation coverage\n";
for my $name (qw(missing size start type)) {
   my $body=slurp(File::Spec->catfile($test,"e2e_mem_region_cfg_${name}_mismatch.c26"));
   index($body,'expectlinkfail')<0
      or die "stale cfg $name regression still expects C26 allocator metadata to lose\n";
}
-f File::Spec->catfile($test,'linker_banked_auto_placement.pl')
   or die "automatic bank-placement regression test is missing\n";
-f File::Spec->catfile($test,'linker_banked_placement_modes.pl')
   or die "placement-mode optimization regression test is missing\n";
!source_exists(File::Spec->catfile($repo,'libraries','vcs','F8/mapper.cfg')) &&
-f File::Spec->catfile($test,'vcs_f8_profile.pl') &&
-f File::Spec->catfile($test,'fixtures','bankswitching','f8_profile_diagnostic.c26')
   or die "certified F8 profile or its diagnostics are missing\n";
!source_exists(File::Spec->catfile($repo,'libraries','vcs','F6/mapper.cfg')) &&
!source_exists(File::Spec->catfile($repo,'libraries','vcs','F4/mapper.cfg')) &&
-f File::Spec->catfile($test,'vcs_f6_f4_profiles.pl')
   or die "certified F6/F4 profiles or their regression test are missing\n";

# The two complete drawscreen profiles remain installed intentionally.  They are
# legacy compatibility/regression targets, not preferred component APIs and not
# a deletion milestone in the active roadmap.
for my $rel (
   'libraries/vcs/renderers/standard_4k_ntsc/README.md',
   'libraries/vcs/renderers/standard_4k_ntsc_playercolors/README.md',
) {
   index(slurp(File::Spec->catfile($repo,split('/', $rel))),
         '> **Legacy monolithic profile.**')>=0
      or die "$rel does not identify the retained legacy monolithic profile\n";
}
my $vcs_catalog=slurp(File::Spec->catfile($repo,'libraries','vcs','README.md'));
$vcs_catalog =~ /standard_4k_ntsc\/.*legacy monolithic/s &&
$vcs_catalog =~ /standard_4k_ntsc_playercolors\/.*legacy monolithic/s
   or die "VCS catalog does not identify both retained legacy monolithic profiles\n";
my $component_guide=slurp(File::Spec->catfile(
   $repo,'libraries','vcs','renderers','COMPONENT_CONVERSION.md'));
index($component_guide,'Retirement of these working profiles is not a completion')>=0
   or die "component guide restored retirement as a roadmap gate\n";
my $context=slurp(File::Spec->catfile($repo,'developer-notes','context.txt'));
my $roadmap=slurp(File::Spec->catfile($repo,'developer-notes','roadmap.txt'));
my %hot_limits=(
   'README.md' => 8*1024,
   'context.txt' => 16*1024,
   'roadmap.txt' => 12*1024,
   'bankswitching.txt' => 16*1024,
   'disassembler.txt' => 16*1024,
   'enhanced_asymmetric.txt' => 20*1024,
   'instruction.txt' => 8*1024,
);
my $hot_total=0;
for my $name (sort keys %hot_limits) {
   my $body=slurp(File::Spec->catfile($repo,'developer-notes',$name));
   my $bytes=length($body);
   $bytes <= $hot_limits{$name}
      or die "developer-notes/$name exceeds compact hot-record limit: $bytes > $hot_limits{$name}\n";
   $hot_total += $bytes;
}
$hot_total <= 64*1024
   or die "developer hot records exceed 64 KiB total: $hot_total\n";

index($context,'Active workstream: `developer-notes/roadmap.txt`.')>=0 &&
index($context,'hard 16 KiB ceiling')>=0 &&
index($context,'Completed narratives belong in `developer-notes/context-history/YYYY-MM-DD.txt`.')>=0 &&
index($context,'Immediate TODO')>=0
   or die "compact context lost hot-state discipline or active-workstream pointer\n";
$context !~ /^\s*\[x\]/m
   or die "compact context contains completed checklist history\n";

my ($next_roadmap_item)=$roadmap =~ /^Current next action: Item (\d+)\b/m;
my @open_roadmap_items=$roadmap =~ /^\[ \] (\d+)\./mg;
defined($next_roadmap_item) &&
@open_roadmap_items &&
$next_roadmap_item == $open_roadmap_items[0] &&
$roadmap !~ /^\s*\[x\]/mi
   or die "main roadmap must contain only unfinished current work\n";

$context !~ /^Change log$/m
   or die "compact context regained an embedded chronological changelog\n";
my @context_history=sort grep { source_path($_) } glob(File::Spec->catfile($repo,'developer-notes','context-history','*.txt'));
@context_history
   or die "context-history contains no daily files\n";
for my $history_path (@context_history) {
   my $name=basename($history_path);
   my $body=slurp($history_path);
   $body !~ /^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2} [A-Z]{3,4}\s*$/m
      or die "$name contains a timestamp-only history header; add a short standalone description on the same line\n";
   my @timestamps=($body =~ /^(\d{4}-\d{2}-\d{2}) \d{2}:\d{2}:\d{2} [A-Z]{3,4}, /mg);
   @timestamps
      or die "$name contains no timestamped history entries\n";
   if ($name =~ /\A(\d{4}-\d{2}-\d{2})\.txt\z/) {
      my $date=$1;
      for my $entry_date (@timestamps) {
         $entry_date eq $date
            or die "$name contains an entry dated $entry_date\n";
      }
   } else {
      $name =~ /\A[a-z0-9][a-z0-9_]*\.txt\z/
         or die "invalid archived focused-record filename $name\n";
   }
}

my @markdown;
find_source(sub {
   my $path=$File::Find::name;
   return unless -f $path && $path =~ /\.md\z/;
   push @markdown,$path;
},$repo);
my @broken_links;
for my $path (sort @markdown) {
   my $body=slurp($path);
   while ($body =~ /!?\[[^\]]*\]\(([^)]+)\)/g) {
      my $target=$1;
      $target =~ s/^<|>$//g;
      $target =~ s/\s+["'][^"']*["']\s*\z//;
      next if $target =~ m{^[A-Za-z][A-Za-z0-9+.-]*:};
      next if $target =~ /^#/;
      $target =~ s/#.*\z//;
      next if $target eq '';
      my $resolved=File::Spec->rel2abs($target,dirname($path));
      push @broken_links,File::Spec->abs2rel($path,$repo)." -> $target"
         unless -e $resolved;
   }
}
@broken_links and die "broken relative Markdown links:\n".join("\n",@broken_links)."\n";

sub slurp {
   my($path)=@_;
   open(my $fh,'<:raw',$path) or die "read $path: $!\n";
   local $/; my $data=<$fh>; close($fh);
   return defined($data)?$data:'';
}

opendir(my $tdh,$test) or die "open $test: $!\n";
my @test_files=sort grep { source_path($_) } map { File::Spec->catfile($test,$_) }
   grep { $_ ne '.' && $_ ne '..' && -f File::Spec->catfile($test,$_) }
   readdir($tdh);
closedir($tdh);
my %text=map { $_ => slurp($_) } @test_files;

# A WSYNC followed by the cycle-3 handoff is an alignment boundary, not a
# place for register restoration. Work after that WSYNC shifts the successor.
# Audit callers in examples, private fixtures and libraries, not just goldens.
find_source(sub {
   return unless -f $_ && /\.c26\z/;
   my$body=assembly_legacy_view(slurp($_)); $body=~s{//[^\n]*|/\*.*?\*/}{}gs;
   if($body=~/asm \@TEMPLATE_player_position_zero_gap:;/) {
      $body=~/asm \@TEMPLATE_player_position_zero_gap:;\s*asm cpx #1;\s*asm beq.same \@TEMPLATE_player_position_left_edge;/ &&
      $body=~/asm \@TEMPLATE_player_position_left_edge:;\s*asm ldx #11;\s*asm lda #\$a0;\s*asm clc;\s*asm rts;/
         or die "uncertified X0 clamp in copied player-position helper: $_\n";
   }
   while($body=~/((?:WSYNC\s*:=\s*[^;]+|asm\s+sta\s+WSYNC);)((?:(?!WSYNC|\w+_(?:draw|finish)\(|\{|\}).){0,350}?)vcs_ntsc_component_handoff\(\);/sg) {
      $2!~/\S/ or die "work after WSYNC before component handoff: $_\n";
   }
   while($body=~/([^;{}\n]+;)\s*vcs_ntsc_component_handoff\(\);/g) {
      $1=~/^\s*(?:WSYNC\s*:=\s*[^;]+|asm\s+sta\s+WSYNC|\w+_(?:draw|finish)\(\));$/
         or die "component handoff does not immediately follow aligned draw/finish/WSYNC: $_\n";
   }
},map{File::Spec->catdir($repo,$_)}qw(examples test libraries));

# User-facing examples have separate smoke/behavioral checks. Exact golden drivers
# must consume private fixtures so changing a color, sprite, score, tune, or
# motion constant in examples/ cannot invalidate a golden harness.
my @example_coupling;
for my $path (@test_files) {
   next unless basename($path) =~ /\.(?:pl|cpp)\z/;
   next if basename($path) eq 'vcs_examples_build.pl';
   # The chess artwork audit deliberately checks the public source's visual-row
   # format, bank replication and generated-caption layout, not a compiler golden.
    next if basename($path) eq 'vcs_chess_artwork.pl';
    # Migration metadata audit: checks stable IDs, marker coverage and reasons
    # in public sources; it has no compiler, ROM, artwork or RGB golden.
    next if basename($path) eq 'vcs_chess_asm_migration.pl';
   # Graph-navigation behavioral audit: regenerate editable DOT inputs and
   # compare execution to their semantics, without a pinned compiler ROM golden.
   next if basename($path) eq 'vcs_chess_navigation.pl';
   # Public-ROM random-play behavior and PRNG arithmetic, not a compiler golden.
   next if basename($path) eq 'vcs_chess_random.pl';
   # This public-ROM behavioral witness derives editable initial scene inputs,
   # has no pinned artwork/RGB golden, and independently checks input transitions.
   # The separate static banked-renderer gates retain their exact assertions.
   next if basename($path) eq 'vcs_standard_renderer_banked_controls.pl';
   # Public-game behavioral smoke checks: no ROM, artwork, or RGB golden.
   # The Stella witness derives colors from the editable source and compares
   # relative jump/landing and life-lamp changes across recorded frames.
   next if basename($path) =~ /^vcs_cinder_run(?:_stella|_timing)?\.pl$/;
   push @example_coupling,basename($path) if $text{$path} =~ /(?:^|[\\\/])examples[\\\/][^\n'"]+\.c26\b/;
}
@example_coupling and die "exact regression code references editable examples: @example_coupling\n";

sub referenced_elsewhere {
   my($path)=@_;
   my $name=basename($path);
   for my $other (@test_files) {
      next if $other eq $path;
      return 1 if index($text{$other},$name)>=0;
   }
   # Optional emulator-backed helpers are intentionally outside test.pl's
   # default runner discovery. A direct top-level Makefile reference is a
   # real registration point and should keep such a helper out of the dead-file
   # check without giving it a fake runner header.
   return 1 if index($top_make,$name)>=0;
   return 0;
}

sub leading_header {
   my($body)=@_;
   my @header;
   for my $line (split(/\n/,$body)) {
      if ($line =~ /^\s*\z/ || $line =~ /^\s*(?:(?:\/\/)|#|;)/) {
         push @header,$line;
         next;
      }
      last;
   }
   return join("\n",@header);
}

sub has_runner_header {
   my($body)=@_;
   my $header=leading_header($body);
   return $header =~ /^\s*(?:(?:\/\/)|#|;)\s*(?:runner:|vcsc-cc1\b|vcsc\b|vcsc-as\b|vcsc-ld\b|vcsc-ar\b|vcsc-sim\b|perl\b|make\b|stdbuf\b)/m;
}

my @redundant_perl_wrappers;
for my $path (@test_files) {
   my $name=basename($path);
   next if $name !~ /^(.*)\.test\z/;
   my $stem=$1;
   push @redundant_perl_wrappers,$name
      if $text{$path} =~ /^\s*#\s*runner:\s*perl\s+\S*\Q$stem\E\.pl\b/m;
}
@redundant_perl_wrappers and die "redundant .test wrappers around same-named Perl tests: @redundant_perl_wrappers\n";

my @dead;
for my $path (@test_files) {
   my $name=basename($path);
   if ($name =~ /\.c26\z/) {
      push @dead,$name if !has_runner_header($text{$path}) && !referenced_elsewhere($path);
   }
   elsif ($name =~ /\.pl\z/ && $name ne 'test.pl') {
      push @dead,$name if !has_runner_header($text{$path}) && !referenced_elsewhere($path);
   }
   elsif ($name =~ /\.(?:s26|cfg|hex|cpp)\z/) {
      push @dead,$name if !referenced_elsewhere($path);
   }
}
@dead and die "unreferenced test/support files: @dead\n";

my $fixture_driver=slurp(File::Spec->catfile($test,'assembler_fixture_suite.pl'));
opendir(my $fdh,$fixtures) or die "open $fixtures: $!\n";
my @fixture_files=sort grep { source_path($_) } map { File::Spec->catfile($fixtures,$_) }
   grep { /\.s26\z/ && -f File::Spec->catfile($fixtures,$_) }
   readdir($fdh);
closedir($fdh);
my @unused_fixtures=grep { index($fixture_driver,basename($_))<0 } @fixture_files;
@unused_fixtures and die "assembler fixtures absent from suite: ".join(' ',map {basename($_)} @unused_fixtures)."\n";

my %hashes;
for my $path (@test_files,@fixture_files) {
   next unless basename($path) =~ /\.(?:c26|test|pl|s26|cfg|hex|cpp)\z/;
   push @{$hashes{sha256_hex(slurp($path))}},$path;
}
my @duplicates;
for my $paths (values %hashes) {
   next if @$paths<2;
   push @duplicates,join(' == ',map {File::Spec->abs2rel($_,$repo)} @$paths);
}
@duplicates and die "byte-identical source/test files remain:\n".join("\n",sort @duplicates)."\n";

for my $required (qw(
   libraries/vcs/4KSC/ram.c26
   libraries/vcs/4KSC/mapper.c26
   libraries/vcs/F8SC/mapper.c26
   libraries/vcs/F6SC/mapper.c26
   libraries/vcs/UA/mapper.c26
   libraries/vcs/UASW/mapper.c26
   libraries/vcs/0FA0/mapper.c26
   libraries/vcs/0FA0/bankcall.s26
   libraries/vcs/WD/mapper.c26
   libraries/vcs/WD/bankcall.s26
   libraries/vcs/E0/mapper.c26
   libraries/vcs/tia_mirror_40.c26
   libraries/vcs/3F/mapper.c26
   libraries/vcs/3E/mapper.c26
   libraries/vcs/3E/bankcall.s26
   libraries/vcs/3E/entry.s26
   libraries/vcs/3E/swapram.s26
   libraries/vcs/3E/README.md
   libraries/vcs/JANE/mapper.c26
   libraries/vcs/F4SC/mapper.c26
)) {
   -f File::Spec->catfile($repo,split('/', $required))
      or die "missing required Superchip file $required\n";
}
my $superchip_header=slurp(File::Spec->catfile($repo,'libraries','vcs','4KSC/ram.c26'));
index($superchip_header,'mem cartram')>=0 &&
index($superchip_header,'$read_start:0xF080')>=0 &&
index($superchip_header,'$write_start:0xF000')>=0 &&
index($superchip_header,'$size:0x0080')>=0
   or die "4KSC/ram.c26 lost the allocatable split-memory region\n";
index($superchip_header,'superchip_ram')<0
   or die "4KSC/ram.c26 must not publish a whole-window alias\n";
my $superchip_diagnostic=slurp(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','f864','bankswitching_diagnostic.c26'));
index($superchip_diagnostic,'cartram uint8_t diagnostic_superchip_bss_head;')>=0 &&
index($superchip_diagnostic,'cartram uint8_t diagnostic_superchip_data_head := 0x5A;')>=0 &&
index($superchip_diagnostic,'cartram uint8_t diagnostic_superchip_bss[124];')>=0 &&
index($superchip_diagnostic,'cartram uint8_t diagnostic_superchip_data_tail := 0xA5;')>=0 &&
index($superchip_diagnostic,'validate_superchip_startup')>=0 &&
index($superchip_diagnostic,'poison_superchip_before_result')>=0 &&
index($superchip_diagnostic,'diagnostic_superchip_ram')<0
   or die "bankswitching diagnostic lost its mixed allocator-owned Superchip lifecycle probe\n";
my $pc192_test=slurp(File::Spec->catfile($test,'vcs_player_color_192.pl'));
my $pf_phase=slurp(File::Spec->catfile($test,'vcs_playfield_phase.cpp'));
index($pc192_test,'04_renderers player_color no_score player_color_192_interactive.c26')>=0 &&
index($pc192_test,q{'diagonal-192'})>=0 &&
index(slurp(File::Spec->catfile($test,'vcs_player_color_192_animation.pl')),q{'gallery-192'})>=0 &&
index($pf_phase,'kDiagonalPlayfield192')>=0 &&
index($pf_phase,'kGalleryPlayfield192')>=0 &&
index($pf_phase,'15/22/51/54')<0
   or die "player-color-192 asymmetric playfield regression coverage is incomplete
";
my $pc192_reference=File::Spec->catfile($test,'fixtures','player_color_192','reference_interactive_stella_pinned.png');
sha256_hex(slurp($pc192_reference)) eq '6dc1909d9e945e287dd549903d5df223db86a81ee9f36754f13b354205f16feb'
   or die "reviewed player-color-192 Stella reference PNG changed without updating its contract
";

index($top_make,'stella-three-plus-three-score-test: tools')>=0 &&
index($top_make,'test/vcs_three_plus_three_score_stella.pl')>=0
   or die "three-plus-three score lost its live Stella regression target\n";

my $snapshot_keys=slurp(File::Spec->catfile($test,'stella_snapshot_keys.pl'));
index($snapshot_keys,"'--reset'")>=0 &&
index($snapshot_keys,"function_keycode('F2')")>=0
   or die "Stella bank diagnostics lost console-reset lifecycle coverage\n";
index($install_manifest,'libraries/vcs/4KSC/mapper.c26')>=0 &&
index($install_manifest,'libraries/vcs/4KSC/mapper.cfg')<0 &&
index($install_manifest,'libraries/vcs/F8SC/mapper.c26')>=0 &&
index($install_manifest,'libraries/vcs/F8SC/mapper.cfg')<0 &&
index($install_manifest,'libraries/vcs/4KSC/ram.c26')>=0
   or die "4KSC/banked Superchip profiles/header installation coverage is incomplete\n";

print "source tree hygiene ok\n";
