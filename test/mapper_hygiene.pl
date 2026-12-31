#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 900
# expectexit: 0
# expectstdout: mapper hygiene ok
# CC0-1.0.

use strict;
use warnings;
use FindBin;
use File::Find qw(find);
use File::Spec;
use File::Basename qw(basename dirname);
use File::Copy qw(copy);
use File::Temp qw(tempdir);
use File::Path qw(make_path);
use Cwd qw(abs_path);

sub slurp {
   my ($path) = @_;
   open my $fh, '<:raw', $path or die "read $path: $!\n";
   local $/;
   return <$fh> // '';
}

sub signature {
   my ($text, $path, $errors) = @_;
    # Comments must not satisfy the declaration check. Mapper names such as
    # 3E+ need a quoted signature; the grammar also accepts bare tokens.
    $text =~ s{//[^\n]*|/\*.*?\*/}{ }gs;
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
    my ($root, $profiles) = @_;
    $profiles //= {};
    my (@errors, %signatures, @docs, %checked_catalogs);
    my @mappers = sort glob(File::Spec->catfile($root, 'libraries', 'vcs', '*', 'mapper*.c26'));
    push @errors, 'no libraries/vcs/*/mapper*.c26 files found' unless @mappers;
   for my $path (@mappers) {
      my $rel = File::Spec->abs2rel($path, $root);
      my $sig = signature(slurp($path), $rel, \@errors);
      next unless defined $sig;
       my $mapper = basename(dirname($path));
       if (exists $signatures{$sig} && $signatures{$sig} ne $mapper) {
          push @errors, "$rel: duplicate signature $sig (also used by $signatures{$sig})";
       }
       if (exists $profiles->{$mapper} && $profiles->{$mapper} ne $sig) {
          push @errors, "$rel: inconsistent signature for $mapper variants";
       }
       if ($sig ne $mapper . ('\\0' x (4 - length($mapper)))) {
          push @errors, "$rel: signature $sig does not identify the $mapper profile";
       }
       $signatures{$sig} = $mapper;
       $profiles->{$mapper} = $sig;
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
       $checked_catalogs{File::Spec->abs2rel($path, $root)} = 1;
      my %listed = catalog_tokens($body);
      my @missing = grep { !$listed{$_} } sort keys %signatures;
      push @errors, File::Spec->abs2rel($path, $root) . ': signature catalog missing ' .
         join(', ', @missing) if @missing;
   }
    push @errors, 'no Markdown mapper-signature catalogs found' unless $catalogs;
    if (-d "$root/examples/07_diagnostics/bankswitching") {
       for my $doc (qw(README.md libraries/vcs/README.md disassembler/README.md test/README.md)) {
          push @errors, "$doc: missing mapper signature catalog" unless $checked_catalogs{$doc};
       }
    }
    return @errors;
}

sub diagnostic_catalog {
    my ($manifest, $docs, $profiles, $errors) = @_;
    my (%target, %claimed);
    for my $row (split /\n/, $manifest) {
       next if $row =~ /^(?:#|\s*$)/;
       my ($mapper, $dir, $rom, @extra) = split /\t/, $row;
       if (@extra || !defined($rom) || $mapper !~ /\A[A-Z0-9+]+\z/ ||
           $dir !~ /\A[0-9a-z_+]+\z/ || $rom !~ /\A[0-9a-z_+]+\.bin\z/) {
          push @$errors, "invalid mapper diagnostic row: $row";
          next;
       }
       if (exists $target{$mapper} || $claimed{"$dir/$rom"}++) {
          push @$errors, "$mapper: duplicate diagnostic mapping ($dir/$rom)";
          next;
       }
       $target{$mapper} = [$dir, $rom];
       push @$errors, "$mapper: diagnostic has no public mapper profile" unless exists $profiles->{$mapper};
       push @$errors, "$mapper: missing diagnostic link to $dir/ in the bankswitching README"
          unless $docs =~ /^\|[^|]*`\Q$mapper\E`[^|]*\|\s*\[[^\]]+\]\(\Q$dir\E\/\)\s*\|/m;
    }
    push @$errors, "$_: no public diagnostic mapped" for grep { !exists $target{$_} } sort keys %$profiles;
    return %target;
}

sub run_logged {
    my ($path, @cmd) = @_;
    my $pid = fork();
    defined($pid) or die "fork @cmd: $!\n";
    if (!$pid) {
       open STDOUT, '>', $path or die "write $path: $!\n";
       open STDERR, '>&', \*STDOUT or die "redirect stderr: $!\n";
       exec @cmd or die "exec @cmd: $!\n";
    }
    waitpid($pid, 0) == $pid or die "wait for @cmd: $!\n";
    return $?;
}

sub detected_mapper {
    my ($text) = @_;
    my ($actual) = $text =~ /^; mapper: ([^\r\n]+?) \(/m;
    return unless defined $actual;
    $actual =~ s/^unbanked //;
    return $actual;
}

sub check_diagnostics {
    my ($root, $tmp, $profiles, $strict) = @_;
    my @errors;
    my $base = "$root/examples/07_diagnostics/bankswitching";
    my %target = diagnostic_catalog(slurp("$root/test/fixtures/mapper_diagnostics.tsv"),
       slurp("$base/README.md"), $profiles, \@errors);
    my %known;
    for my $row (split /\n/, slurp("$root/test/fixtures/mapper_detection_gaps.tsv")) {
       next if $row =~ /^(?:#|\s*$)/;
       my ($mapper, $actual, $reason) = split /\t/, $row, 3;
       die "invalid mapper detection gap: $row\n"
          unless defined($reason) && length($reason) && length($actual) &&
                 exists($profiles->{$mapper}) && !exists($known{$mapper}) && $mapper ne $actual;
       $known{$mapper} = [$actual, $reason];
    }
    for my $mapper (sort keys %target) {
       my ($dir) = @{$target{$mapper}};
       push @errors, "$mapper: no public Makefile in $dir/" unless -f "$base/$dir/Makefile";
    }
    return @errors if @errors;

    # Build the real examples in a clean tree, not from a developer's old
    # ROMs or generated objects. ROOT still points to the live toolchain.
    my $stage = tempdir('mapper_sources_XXXX', DIR => $tmp, CLEANUP => 0);
    my %dirs = map { $_->[0] => 1 } values %target;
    find({no_chdir => 1, wanted => sub {
       my $path = $File::Find::name;
       my $rel = File::Spec->abs2rel($path, $base);
       if (-d $path && $rel ne '.' && ($rel =~ m{(?:^|/)\.} ||
           ($rel !~ m{/} && !$dirs{$rel}))) {
          $File::Find::prune = 1;
          return;
       }
       return unless -f $path && $path =~ m{(?:/Makefile|\.(?:c26|s26|inc|pl))\z};
       make_path(dirname("$stage/$rel"));
       copy($path, "$stage/$rel") or die "copy $path: $!\n";
    }}, $base);

    my $gap_count = 0;
    for my $mapper (sort keys %target) {
       my ($dir, $rom) = @{$target{$mapper}};
       my $path = "$stage/$dir/$rom";
       if (run_logged("$tmp/$mapper.build.log", 'make', '--no-print-directory',
                      '-C', "$stage/$dir", "ROOT=$root", $rom) || !-s $path) {
          push @errors, "$mapper: diagnostic $dir/$rom did not build (see $tmp/$mapper.build.log)";
          next;
       }
       my $data = slurp($path);
       my $sig = $profiles->{$mapper};
       $sig =~ s/\\0/\0/g;
       # DPC appends graphics after its 8 KiB of program ROM; 3EX places
       # the Stella marker immediately after its bridge, before the vectors.
       my $has_signature = $mapper eq '3EX'
          ? length($data) >= 0x20 && index(substr($data, -0x20, 0x1a), "${sig}3EX") >= 0
          : length($data) >= ($mapper eq 'DPC' ? 8192 : 8) &&
            substr($data, $mapper eq 'DPC' ? 0x1ff8 : -8, 4) eq $sig;
       if (!$has_signature) {
          push @errors, "$mapper: $dir/$rom does not contain its own linked signature";
          next;
       }
       my $listing = "$tmp/$mapper.s26";
       my $log = "$tmp/$mapper.disas.log";
       my $status = run_logged($log, "$root/disassembler/vcsc-disas",
                               '--ignore-signature', '-o', $listing, $path);
       my $actual = !$status && -s $listing ? detected_mapper(slurp($listing)) : undef;
       if (!defined($actual)) {
          push @errors, "$mapper: no usable signature-blind disassembly (see $log)";
       } elsif ($actual eq $mapper) {
          push @errors, "$mapper: detection is fixed; remove its stale known gap" if exists $known{$mapper};
       } elsif (exists $known{$mapper} && $actual eq $known{$mapper}[0]) {
          ++$gap_count;
          my $message = "$mapper: signature-blind detection reports $actual ($known{$mapper}[1])";
          if ($strict) { push @errors, $message; }
          else { print "known gap: $message\n"; }
       } else {
          push @errors, "$mapper: signature-blind detection reports $actual, expected $mapper (see $listing)";
       }
    }
    print scalar(keys %target) . " mapper diagnostics audited; $gap_count known detection gaps\n";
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
    my %profiles = ('F8' => 'F8\\0\\0', 'F6' => 'F6\\0\\0');
    my $manifest = "F8\tf864\tf8.bin\nF6\tf864\tf6.bin\n";
    my $docs = "| `F8`, `F6` | [Diagnostics](f864/) |\n";
    @errors = ();
    diagnostic_catalog($manifest, $docs, \%profiles, \@errors);
    die "complete diagnostic catalog rejected\n" if @errors;
    diagnostic_catalog("F8\tf864\tf8.bin\n", $docs, \%profiles, \@errors);
    die "omitted diagnostic accepted\n" unless grep { /F6: no public diagnostic/ } @errors;
    @errors = ();
    diagnostic_catalog($manifest, "| `F8`, `F6` | [Wrong link](unbanked/) |\n", \%profiles, \@errors);
    die "wrong diagnostic links accepted\n" unless @errors == 2;
    die "mapper header normalization failed\n"
       unless (detected_mapper('; mapper: unbanked 2K (high confidence)') // '') eq '2K' &&
              (detected_mapper('; mapper: F8SC (high confidence)') // '') eq 'F8SC' &&
              (detected_mapper('; mapper: 3E+ (high confidence)') // '') eq '3E+';
    print "mapper hygiene self-test ok\n";
}

if (@ARGV && $ARGV[0] eq '--self-test') {
   self_test();
   exit 0;
}
my $strict = @ARGV && $ARGV[0] eq '--strict' ? shift @ARGV : 0;
my $root = abs_path(shift @ARGV // dirname($FindBin::Bin));
my $tmp = shift @ARGV // tempdir('mapper_hygiene_XXXX', TMPDIR => 1, CLEANUP => 1);
die "usage: $0 [--strict] [REPO [TMP]]\n" if @ARGV;
make_path($tmp);
$tmp = abs_path($tmp);
self_test();
my %profiles;
my @errors = check_tree($root, \%profiles);
push @errors, check_diagnostics($root, $tmp, \%profiles, $strict) unless @errors;
die "mapper hygiene failed:\n" . join('', map { "  $_\n" } @errors) if @errors;
print "mapper hygiene ok\n";
