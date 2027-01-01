#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 45
# expectstdout: mapper entry sources passed
# expectexit: 0

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Spec;

sub read_file {
   my ($path) = @_;
   open my $fh, '<:raw', $path or die "read $path: $!\n";
   local $/;
   my $text = <$fh> // '';
   close $fh;
   return $text;
}

my $repo = abs_path(shift @ARGV // die "usage: $0 REPO TMP\n");
my $tmp = shift @ARGV // die "usage: $0 REPO TMP\n";
@ARGV and die "usage: $0 REPO TMP\n";

my %selector = (
   F8=>0x1ff9, F8SC=>0x1ff9, F6=>0x1ff9, F6SC=>0x1ff9,
   F4=>0x1ffb, F4SC=>0x1ffb, FA=>0x1ffa, DPC=>0x1ff9,
   FA2=>0x1ff5, JANE=>0x1ff1, '0840'=>0x0800, UA=>0x0220,
   UASW=>0x0240, '0FA0'=>0x0fc0, WD=>0x0039,
);
my @mapper = qw(F8 F8SC F6 F6SC F4 F4SC FA DPC FA2 JANE 0840 UA UASW 0FA0 WD 3F 3E 3EX FC F0 WF8 E0 E7);
my $install_manifest = read_file(File::Spec->catfile($repo, qw(packaging install.manifest)));
my @spec;
for my $mapper (@mapper) {
   my $src = File::Spec->catfile($repo, 'libraries', 'vcs', $mapper, 'entry.s26');
   -f $src or die "missing $mapper mapper entry source\n";
   my $text = read_file($src);
   if ($mapper eq '3F' || $mapper eq '3E' || $mapper eq '3EX' || $mapper eq 'FC') {
      $text =~ /__vcsc_mapper_entry_begin:\s*__vcsc_mapper_entry_end:/s &&
      $text !~ /^\s*(?:nop|op[0-9a-f]{2})\b/gmi &&
      index($text, 'empty fragment') >= 0
         or die "$mapper entry must be an empty fixed-bank hook\n";
   }
   elsif ($mapper eq 'F0') {
      my @step = ($text =~ /^\s*op0C\s+\$1FF0\b/gmi);
      @step == 15
         or die "F0 entry must contain the 15-step randomized-start bank-advance ladder\n";
   }
   elsif ($mapper eq 'WF8') {
      $text =~ /__vcsc_mapper_entry_begin:\s*lda\s+#\$00\s+sta\s+\$1FF8\s+__vcsc_mapper_entry_end:/i
         or die "WF8 entry must write \$00 to \$1FF8 to select bank 0\n";
   }
   elsif ($mapper eq 'E0') {
      $text =~ /__vcsc_mapper_entry_begin:\s*op0C\s+\$1FE4\b.*?op0C\s+\$1FED\b.*?op0C\s+\$1FF6\b.*?__vcsc_mapper_entry_end:/si
         or die "E0 entry must normalize switchable segments to banks 4, 5, and 6\n";
   }
   elsif ($mapper eq 'E7') {
      $text =~ /__vcsc_mapper_entry_begin:\s*op0C\s+\$1FE0\s+op0C\s+\$1FE8\s+__vcsc_mapper_entry_end:/i
         or die "E7 entry must normalize both windows to bank 0\n";
   }
   else {
      my $hex = sprintf('%04X', $selector{$mapper});
      $text =~ /\bop0C\s+\$$hex\b/i
         or die "$mapper entry does not use raw op0C on startup selector \$$hex\n";
      index($text, '--illegal') >= 0
         or die "$mapper entry does not explain why raw op0C avoids --illegal dependency\n";
   }
   my $install_source = "libraries/vcs/$mapper/entry.s26";
   $install_manifest =~ /^libraries\tfile\t[^\t]+\t\Q$install_source\E\t/m
      or die "$mapper entry source is not installed by the data manifest\n";
   push @spec, (($mapper eq '0840' ? 'M0840' : $mapper eq '0FA0' ? 'M0FA0' : $mapper eq '3F' ? 'M3F' : $mapper eq '3E' ? 'M3E' : $mapper eq '3EX' ? 'M3EX' : $mapper) . "=$src");
}

my @old = glob(File::Spec->catfile($repo, 'libraries', 'vcs', '*', 'inline_bankcall.s26'));
@old == 0 or die "obsolete inline_bankcall.s26 source remains: @old\n";
for my $mapper (@mapper) {
   -f File::Spec->catfile($repo, 'libraries', 'vcs', $mapper, 'bankcall.s26')
      or die "missing renamed $mapper bankcall.s26\n";
   my @profiles = $mapper eq 'FA2'
      ? qw(mapper_24k.c26 mapper_28k.c26)
      : ('mapper.c26');
   for my $profile (@profiles) {
      my $profile_path = File::Spec->catfile($repo, 'libraries', 'vcs', $mapper, $profile);
      my $profile_text = read_file($profile_path);
      index($profile_text, '$bankcall') >= 0
         or die "$mapper/$profile does not opt into \$bankcall\n";
      index($profile_text, '$inline_bankcall') < 0
         or die "$mapper/$profile still uses obsolete \$inline_bankcall\n";
   }
}

my $as = File::Spec->catfile($repo, qw(assembler vcsc-as));
my $gen = File::Spec->catfile($repo, qw(linker gen_entry_templates.pl));
my $built = File::Spec->catfile($repo, qw(linker mapper_entry_templates.h));
my $fresh = File::Spec->catfile($tmp, 'mapper_entry_templates.h');
system($^X, $gen, $as, $fresh, @spec) == 0
   or die "could not regenerate mapper entry template header\n";
-f $built or die "missing generated linker mapper entry template header\n";
read_file($fresh) eq read_file($built)
   or die "built mapper entry template header is stale\n";
my $generated = read_file($fresh);
$generated =~ /vcsc_m3f_entry_size = 0u;/ &&
$generated =~ /vcsc_m3e_entry_size = 0u;/ &&
$generated =~ /vcsc_m3ex_entry_size = 0u;/ &&
$generated =~ /vcsc_fc_entry_size = 0u;/ &&
$generated =~ /vcsc_f0_entry_size = 45u;/ &&
$generated =~ /vcsc_wf8_entry_size = 5u;/ &&
$generated =~ /vcsc_e0_entry_size = 9u;/ &&
$generated =~ /vcsc_e7_entry_size = 6u;/ &&
$generated =~ /vcsc_f8_entry_size = 3u;/ &&
index($generated, 'VCSC_MAPPER_ENTRY_SIZE') < 0
   or die "generated mapper entry header is not variable-length\n";

my $ld = read_file(File::Spec->catfile($repo, qw(linker vcsc_ld.c)));
index($ld, 'mapper_entry_size_for_config(cfg)') >= 0 &&
index($ld, 'encode_vector_bridge_entry(bridge, nmi_offset,') >= 0 &&
index($ld, 'if (entry_size)') >= 0 &&
index($ld, 'return 3u;') >= 0
   or die "linker does not consume mapper entry templates before vector handlers\n";

print "mapper entry sources passed\n";
