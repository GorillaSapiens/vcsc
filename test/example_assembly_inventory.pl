#!/usr/bin/env perl
# runner: perl @FILE@
# phase: compile
# expectexit: 0
# expectstdout: example assembly inventory ok
use strict;
use warnings;
use FindBin;
use lib $FindBin::Bin;
use ExampleAssembly qw(assembly_statements);
my $legacy = <<'C26';
// asm not_an_instruction;
/* asm also_not_an_instruction; */
asm lda #1;asm tax;
alias strobe asm sta WSYNC;
asm lda #{2 * {3 + 4}};
C26
my $blocks = <<'C26';
asm {
    lda #1; } asm not_an_instruction
    tax
}
alias strobe asm sta WSYNC;
asm
{ lda #{2 * {3 + 4}} }
C26
$blocks =~ s/asm\n/asm  \n/;
my @expected = ('lda #1', 'tax', 'sta WSYNC', 'lda #{2 * {3 + 4}}');
for my $source ($legacy, $blocks) {
    join("\n", assembly_statements($source)) eq join("\n", @expected)
        or die 'legacy/block assembly inventory mismatch';
}
my @quoted = assembly_statements(<<'C26');
asm {
    .echo "};{"
    .byte '{', '}', ';', '\\', '\''
    lda #';
}
C26
@quoted == 3 && $quoted[0] eq '.echo "};{"' && $quoted[2] eq "lda #';"
    or die 'quoted punctuation lost in assembly inventory';
print "example assembly inventory ok\n";
