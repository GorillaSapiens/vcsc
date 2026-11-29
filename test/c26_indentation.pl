#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@
# phase: compile
# expectexit: 0
# expectstdout: C26 three-space indentation ok
use strict;
use warnings;
use File::Find;
my ($repo) = @ARGV;
require "$repo/addons/format_c26.pl";

my $input = <<'C26';
void draw(void) {
    if (ready) {
        asm {
            lda #{2 * {3 + 4}}
            ; } is a comment, not a C26 scope.
            .echo "{quoted}"
        }
    }
}
C26
my $expected = <<'C26';
void draw(void) {
   if (ready) {
      asm {
         lda #{2 * {3 + 4}}
         ; } is a comment, not a C26 scope.
         .echo "{quoted}"
      }
   }
}
C26
C26Indent::format_source($input) eq $expected or die 'nested C26/asm indentation';
my $branches = <<'C26';
#if BANKED
bank0 void draw(void) {
#else
inline void draw(void) {
#endif
    asm
    {
        lda #'{
    }
    asm lda #{2 * {3 + 4}};
    /* { comments must not open scopes
    } */
}
alias MACRO(x) ( \
    ((x) + 1))
C26
my $formatted = C26Indent::format_source($branches);
$formatted =~ /\n   asm\n   \{\n      lda #/ or die 'multiline asm opener';
$formatted =~ /\n   asm lda #\{2 \* \{3 \+ 4\}\};/ or die 'legacy expression braces';
$formatted =~ /\n   \(\(x\) \+ 1\)\)/ or die 'continued alias';
for my $source ($input, $branches) {
   my $result = C26Indent::format_source($source);
   C26Indent::format_source($result) eq $result or die 'formatter is not idempotent';
   for ($source, $result) { s/^[ \t]*//mg; }
   $source eq $result or die 'formatter changed more than indentation';
}

find({no_chdir => 1, wanted => sub {
   return unless -f $_ && /\.c26\z/;
   open(my $file, '<:raw', $_) or die "read $_: $!";
   my $source = do { local $/; <$file> // '' };
   C26Indent::format_source($source, $_) eq $source
      or die "$_ needs three-space indentation\n";
}}, "$repo/examples", "$repo/libraries");
print "C26 three-space indentation ok\n";
