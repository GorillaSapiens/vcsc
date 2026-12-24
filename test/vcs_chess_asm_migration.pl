#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 45
# expectexit: 0
# expectstdout: chess off-beam assembly migration markers complete
# CC0-1.0. Keep the conservative off-beam inventory explicit and honest.
use strict;
use warnings;
use FindBin;
use lib $FindBin::Bin;
use ExampleAssembly qw(assembly_statements);
my ($repo) = @ARGV;
my %excluded = map { $_ => 1 } qw(chess.c26 frame.c26 kernel.c26 ram_layout.c26);
for my $name (sort keys %excluded) {
   my $path = "$repo/examples/06_games/chess/$name";
   open my $f, '<', $path or die "missing excluded chess source: $name\n";
   my $source = do { local $/; <$f> };
   my @blocks;
   assembly_statements($source, \@blocks);
   @blocks or die "excluded chess source lost expected asm blocks: $name\n";
}
my %ids;
for my $path (sort glob("$repo/examples/06_games/chess/*.c26")) {
   my ($file) = $path =~ m{([^/]+)$};
   next if $excluded{$file};
   open my $f, '<', $path or die $!;
   my $source = do { local $/; <$f> };
   while ($source =~ /\/\/ C26-MIGRATION: ([^;\n]+); ([^\n]+)/g) {
      my ($id, $evidence) = ($1, $2);
      $id =~ /^\Q$file\E:\w+:\d+$/ or die "invalid converted block ID: $id\n";
      !$ids{$id}++ or die "duplicate block ID: $id\n";
      $evidence =~ /sweep-\d+/ or die "converted block lacks trial evidence: $id\n";
   }
   my @functions;
   while ($source =~ /^\s*(?:(?:bank\d+|inline|static)\s+)*(?:void|bool|u?int\d+_t)\s+(\w+)\s*\([^;\n]*\)\s*\{/mg) {
      push @functions, [$-[0], $1];
   }
   my @blocks;
   assembly_statements($source, \@blocks);
   for my $block (@blocks) {
      my $name = '<file>';
      for my $function (@functions) {
         last if $function->[0] > $block->{start};
         $name = $function->[1];
      }
      next if $file eq 'renderer.c26' && $name =~ /\A(?:main|draw_board|prepare_board|ir_bank_table)\z/;
      next if $file eq 'ui.c26' && $name eq 'ui_flip_blank';
      my $prefix = substr($source, 0, $block->{start});
      $prefix =~ /\/\/ ASM-MIGRATION: (unvisited|problematic) \(([^)]+)\)\.[^\n]*\s*\z/
         or die "unmarked off-beam block: $file:$name\n";
      my ($state, $id) = ($1, $2);
      $id =~ /^\Q$file:$name:\E\d+$/ or die "misplaced block ID: $id\n";
      !$ids{$id}++ or die "duplicate block ID: $id\n";
      if ($state eq 'problematic') {
         $prefix =~ /ASM-MIGRATION: problematic \(\Q$id\E\)\.\s+\S[^\n]*\s*\z/
            or die "problematic block lacks a reason: $id\n";
      }
   }
}
scalar(keys %ids) == 176 or die "migration inventory must retain all 176 original IDs\n";
print "chess off-beam assembly migration markers complete\n";
