#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@
# phase: e2e
# expectexit: 0
# expectstdout: mapper hygiene ok
# CC0-1.0.

use strict;
use warnings;
use FindBin;
use File::Find qw(find);
use File::Spec;
use File::Basename qw(dirname);
use File::Temp qw(tempdir);
use File::Path qw(make_path);

sub slurp {
   my ($path) = @_;
   open my $fh, '<:raw', $path or die "read $path: $!\n";
   local $/;
   return <$fh> // '';
}

sub signature {
   my ($text, $path, $errors) = @_;
   # Comments must not satisfy the declaration check. No quoted string is
   # accepted as a signature token: the cartridge grammar uses bare TEXT.
   $text =~ s{//[^\n]*|/\*.*?\*/}{ }gs;
   my @all = $text =~ /\$signature\s*:\s*("([^"]*)"|([^\s;}]+))/g;
   # @all captures (full, quoted-inner, bare) triples; keep full tokens
   my @alltok = $text =~ /\$signature\s*:\s*("([^"]*)"|([^\s;}]+))/g;
   my @tokens;
   for (my $i = 0; $i < @alltok; $i += 3) {
      if (defined($alltok[$i+1]) && $alltok[$i] =~ /^"/) { push @tokens, $alltok[$i+1]; }
      else { push @tokens, $alltok[$i+2]; }
   }
   my @cartridges = $text =~ /\bcartridge\s*\{([^{}]*)\}/g;
   if (@tokens != 1 || @cartridges != 1) {
      push @$errors, "$path: expected exactly one cartridge and one \$signature (found " .
         scalar(@cartridges) . ' and ' . scalar(@tokens) . ')';
      return;
   }
   my @inside_tok = $cartridges[0] =~ /\$signature\s*:\s*("([^"]*)"|([^\s;}]+))/g;
   my @inside;
   for (my $i = 0; $i < @inside_tok; $i += 3) {
      if (defined($inside_tok[$i+1]) && $inside_tok[$i] =~ /^"/) { push @inside, $inside_tok[$i+1]; }
      else { push @inside, $inside_tok[$i+2]; }
   }
   if (@inside != 1 || $tokens[0] !~ /\A[A-Za-z0-9+]{1,4}\z/) {
      push @$errors, "$path: \$signature must be 1-4 ASCII alphanumeric/+ bytes inside cartridge";
      return;
   }
   return $tokens[0] . ('\\0' x (4 - length($tokens[0])));
}

sub catalog_tokens {
   my ($text) = @_;
   my %tokens;
   while ($text =~ /`([A-Za-z0-9+]+(?:\\0)*)`/g) {
      my $token = $1;
      (my $bytes = $token) =~ s/\\0/\x00/g;
      $tokens{$token . ('\\0' x (4 - length($bytes)))} = 1
         if length($bytes) >= 1 && length($bytes) <= 4;
   }
   # Signature columns in fenced plaintext/Markdown tables are catalogs too.
   if ($text =~ /\bsignatures?\b/i) {
      while ($text =~ /^.*?\s+([A-Za-z0-9+]+(?:\\0)*)\s*\|?\s*$/mg) {
         my $token = $1;
         (my $bytes = $token) =~ s/\\0/\x00/g;
         $tokens{$token . ('\\0' x (4 - length($bytes)))} = 1
            if length($bytes) >= 1 && length($bytes) <= 4;
      }
   }
   return %tokens;
}

sub check_tree {
   my ($root) = @_;
   my (@errors, %signatures, @docs);
   my @mappers = sort glob(File::Spec->catfile($root, 'libraries', 'vcs', '*', 'mapper.c26'));
   push @errors, 'no libraries/vcs/*/mapper.c26 files found' unless @mappers;
   for my $path (@mappers) {
      my $rel = File::Spec->abs2rel($path, $root);
      my $sig = signature(slurp($path), $rel, \@errors);
      next unless defined $sig;
      if (exists $signatures{$sig}) {
         push @errors, "$rel: duplicate signature $sig (also $signatures{$sig})";
      }
      $signatures{$sig} = $rel;
   }
   find({no_chdir => 1, wanted => sub {
      my $path = $File::Find::name;
      if (-d $path && $path =~ m{(?:^|/)\.git\z}) {
         $File::Find::prune = 1;
         return;
      }
      push @docs, $path if -f $path && $path =~ /\.md\z/;
   }}, $root);
   my $catalogs = 0;
   for my $path (sort @docs) {
      my $body = slurp($path);
      my $is_catalog = 0;
      # A single-mapper description or a generic $signature:TEXT example is
      # not a catalog. Multiple recognized signatures listed together are.
      for my $paragraph (split /\n[ \t]*\n/, $body) {
         next unless $paragraph =~ /\bsignatures?\b/i;
         my %tokens = catalog_tokens($paragraph);
         my @known = grep { exists $signatures{$_} } keys %tokens;
         $is_catalog = 1 if @known >= 2;
      }
      next unless $is_catalog;
      ++$catalogs;
      my %listed = catalog_tokens($body);
      my @missing = grep { !$listed{$_} } sort keys %signatures;
      push @errors, File::Spec->abs2rel($path, $root) . ': signature catalog missing ' .
         join(', ', @missing) if @missing;
   }
   push @errors, 'no Markdown mapper-signature catalogs found' unless $catalogs;
   return @errors;
}

sub self_test {
   my @errors;
   signature('// $signature:F8' . "\ncartridge { \$fill:0xff };", 'comment', \@errors);
   die "comment accepted\n" unless @errors;
   for my $bad ('', 'ABCDE', 'F-8', '"F+8!"', "F\x808") {
      @errors = ();
      signature("cartridge { \$signature:$bad };", 'invalid', \@errors);
      die "invalid signature accepted\n" unless @errors;
   }
   @errors = ();
   my $value = signature('cartridge { $signature:F8 };', 'valid', \@errors);
   die "padding failed\n" unless !@errors && $value eq 'F8\\0\\0';
   @errors = ();
   my $q = signature('cartridge { $signature:"3E+" };', 'quoted', \@errors);
   die "quoted signature failed\n" unless !@errors && $q eq '3E+\\0';
   @errors = ();
   signature('cartridge { $signature:F8 $signature:F6 };', 'duplicate', \@errors);
   die "duplicate accepted\n" unless @errors;
   @errors = ();
   signature('cartridge { $fill:0xff }; $signature:F8', 'outside', \@errors);
   die "outside signature accepted\n" unless @errors;
   my $tmp = tempdir('mapper_hygiene_XXXX', TMPDIR => 1, CLEANUP => 1);
   for my $name (qw(F8 F6 F4)) {
      my $dir = File::Spec->catdir($tmp, 'libraries', 'vcs', $name);
      make_path($dir);
      open my $fh, '>', "$dir/mapper.c26" or die $!;
      print {$fh} "cartridge { \$signature:$name };\n";
      close $fh or die $!;
   }
   open my $fh, '>', "$tmp/README.md" or die $!;
   print {$fh} 'Mapper signatures are `F8\0\0`, `F6\0\0`.';
   close $fh or die $!;
   my @missing = check_tree($tmp);
   die "incomplete catalog accepted\n" unless grep { /catalog missing F4/ } @missing;
   open $fh, '>>', "$tmp/README.md" or die $!;
   print {$fh} ' Also `F4\0\0`.';
   close $fh or die $!;
   die "complete catalog rejected\n" if check_tree($tmp);
   make_path("$tmp/nested");
   open $fh, '>', "$tmp/nested/notes.md" or die $!;
   print {$fh} 'Mapper signatures: `F8`, `F6`.';
   close $fh or die $!;
   @missing = check_tree($tmp);
   die "nested short-name catalog omission accepted\n"
      unless grep { /nested.*catalog missing F4/ } @missing;
   open $fh, '>>', "$tmp/nested/notes.md" or die $!;
   print {$fh} ' Also `F4`.';
   close $fh or die $!;
   die "complete nested catalog rejected\n" if check_tree($tmp);
   open $fh, '>', "$tmp/libraries/vcs/F4/mapper.c26" or die $!;
   print {$fh} 'cartridge { $signature:F8 };';
   close $fh or die $!;
   @missing = check_tree($tmp);
   die "duplicate profile signatures accepted\n"
      unless grep { /duplicate signature F8/ } @missing;
   print "mapper hygiene self-test ok\n";
}

if (@ARGV && $ARGV[0] eq '--self-test') {
   self_test();
   exit 0;
}
my $root = File::Spec->rel2abs($ARGV[0] // dirname($FindBin::Bin));
self_test();
my @errors = check_tree($root);
die "mapper hygiene failed:\n" . join('', map { "  $_\n" } @errors) if @errors;
print "mapper hygiene ok\n";
