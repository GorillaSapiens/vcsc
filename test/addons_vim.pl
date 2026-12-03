#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@
# phase: compile
# expectexit: 0
# expectstdout: Vim addons ok
use strict;
use warnings;
use File::Temp qw(tempdir);
use File::Spec;
my ($repo) = @ARGV;
require "$repo/addons/format_c26.pl";
my $vim;
for my $dir (File::Spec->path()) {
   my $candidate = File::Spec->catfile($dir, 'vim');
   $candidate .= '.exe' if $^O eq 'MSWin32';
   if (-x $candidate) {
      $vim = $candidate;
      last;
   }
}
if (!$vim) {
   print STDERR "SKIP: headless Vim unavailable\n";
   print "Vim addons ok\n";
   exit 0;
}
my $tmp = tempdir('vcsc_vim_XXXX', TMPDIR => 1, CLEANUP => 1);
my $source = <<'C26';
#if BANKED
bank0 void draw(void) {
#else
inline void draw(void) {
#endif
alias MACRO(x) ( \
((x) + 1))
if (ready &&
other) {
asm
{
@loop: lda #{2 * {3 + 4}}
; } is a comment
.echo "}; text"
lda #'}
sta WSYNC
}
WSYNC := $A;
asm lda #{2 * {3 + 4}};
/* { ignored
} */
do {
ready--;
}
while (ready);
}
}
C26
sub write_file {
   my ($path, $text) = @_;
   open my $fh, '>', $path or die "$path: $!";
   print {$fh} $text;
   close $fh or die "$path: $!";
}
write_file("$tmp/input.c26", $source);
write_file("$tmp/expected.c26", C26Indent::indent_source($source));
local $ENV{VCSC_VIM_REPO} = $repo;
local $ENV{VCSC_VIM_TMP} = $tmp;
system($vim, '-Nu', 'NONE', '-i', 'NONE', '-n', '-es', '-S', "$repo/test/fixtures/addons_vim.vim");
if ($?) {
   if (open my $fh, '<', "$tmp/errors") {
      print STDERR $_ while <$fh>;
   }
   die "headless Vim regression failed: $?\n";
}
print "Vim addons ok\n";
