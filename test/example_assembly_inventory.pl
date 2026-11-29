#!/usr/bin/env perl
# runner: perl @FILE@
# phase: compile
# expectexit: 0
# expectstdout: example assembly inventory ok
use strict;
use warnings;
use FindBin;
use lib $FindBin::Bin;
use ExampleAssembly qw(assembly_statements assembly_legacy_view assembly_contract_source);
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
    my $view = assembly_legacy_view($source);
    join("\n", assembly_statements($view)) eq join("\n", @expected)
        or die 'source-contract view changed assembly instructions';
}
assembly_legacy_view("if (true) { asm { lda #1\n tax } }\n") =~ /if \(true\) \{ asm lda #1;\nasm tax; \}/
    or die 'source-contract view lost surrounding C26 braces';
for my $path ('cartridge.bin', 'fixture.c26', 'examples/game.c26', 'libraries/vcs/table.s26') {
    assembly_contract_source($path, $blocks) eq $blocks or die 'source-contract view touched non-library input';
}
assembly_contract_source('libraries/vcs/component.c26', $blocks) eq assembly_legacy_view($blocks)
    or die 'library source-contract view was not applied';
assembly_legacy_view("asm { lda #1 ; retained comment\n} next();\n") =~ /asm lda #1; \/\/ retained comment\n.*next\(\);/
    or die 'source-contract view lost an instruction comment or following C26';
assembly_legacy_view("asm { ; comment-only line\n lda #1\n}\n") =~ m{// comment-only line\nasm lda #1;}
    or die 'source-contract view lost a comment-only line';
assembly_legacy_view('asm { .echo "a;b}" }') eq 'asm .echo "a;b}";'
    or die 'source-contract view treated quoted punctuation as a comment';
assembly_legacy_view($legacy) eq $legacy
    or die 'source-contract view changed legacy source';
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
