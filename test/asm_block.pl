#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: asm blocks ok
# expectexit: 0

use strict;
use warnings;
my ($repo, $tmp) = @ARGV;
sub write_file {
    my ($path, $text) = @_;
    open my $f, '>', $path or die "$path: $!";
    print $f $text;
    close $f or die "$path: $!";
}
sub read_file {
    open my $f, '<', $_[0] or die "$_[0]: $!";
    binmode $f;
    local $/;
    return <$f>;
}
my $deep = ('{' x 64) . '7' . ('}' x 64);
my @lines = (split(/\n/, <<'ASM'),
jmp @start
.echo "};{escaped\"};{"
.byte '{', '}', ';', '\\', '\''
.byte '{, '}, ';
ASM
    ".byte $deep",
    '@start:',
    'lda #{2 * {3 + 4}}',
    'tax',
    'tax',
);
my $header = "include \"vcs.c26\"\nuint8_t flag;\nvoid main(void) {\n";
my $footer = "while (true) {}\n}\n";
my @legacy_lines = @lines;
# Legacy asm ends at the first semicolon, even in a quoted literal.
$legacy_lines[1] = '.echo "quoted string witness"';
$legacy_lines[2] = '.byte 123,125,59,92,39';
$legacy_lines[3] = '.byte 123,125,59';
my $legacy = $header . "{\n" . join('', map { "asm $_;\n" } @legacy_lines) . "}\n";
my $block = $header . "asm  \t\n{\n; comment braces }{{ and quotes \"'\n" .
    join('', map { "    $_\n" } @lines) . "} asm {}\nasm\t{ ; ignored closing brace }\n}\n";
$legacy .= "if (flag) { asm lda #1; asm tax; } else { asm lda #2; }\n";
$block .= "if (flag) { asm { lda #1\n tax } } else { asm { lda #2 } }\n";
$legacy .= "while (flag) { asm dec flag; asm nop; }\n";
$block .= "while (flag) { asm { dec flag\n nop } }\n";
$block .= "#if 0\nasm { this block is deliberately unclosed\n#endif\n";
$legacy .= "asm lda #3; asm tax;\n" . $footer;
$block .= "asm { lda #3; tax is a comment, not an instruction }\n}\nasm tax;\n" . $footer;
for my $mode ('legacy', 'block', 'crlf') {
    my $source = $mode eq 'legacy' ? $legacy : $block;
    $source =~ s/\n/\r\n/g if $mode eq 'crlf';
    write_file("$tmp/$mode.c26", $source);
    system("$repo/driver/vcsc", '-I', "$repo/libraries/vcs", "$tmp/$mode.c26", '-o', "$tmp/$mode.bin") == 0
        or die "$mode build failed";
}
my $expected = read_file("$tmp/legacy.bin");
for my $mode ('block', 'crlf') {
    read_file("$tmp/$mode.bin") eq $expected or die "$mode differs from legacy ROM";
}

sub diagnostic {
    my ($name, $source, $pattern) = @_;
    write_file("$tmp/$name.c26", $source);
    my $pid = fork(); defined $pid or die "fork: $!";
    if (!$pid) {
        open STDERR, '>', "$tmp/$name.err" or die $!;
        open STDOUT, '>', "$tmp/$name.out" or die $!;
        exec "$repo/compiler/vcsc-cc1", '-quiet', '-I', "$repo/test", "$tmp/$name.c26", '-o', "$tmp/$name.s26";
        die "exec: $!";
    }
    waitpid($pid, 0);
    $? != 0 or die "$name unexpectedly accepted";
    my $error = read_file("$tmp/$name.err");
    $error =~ $pattern or die "$name wrong diagnostic: $error";
}
diagnostic('unterminated', "include \"machine_6502.c26\"\nvoid main(void) {\n  asm {\n lda #1; }\n", qr/unterminated\.c26:3[.:]3.*unterminated asm block/s);
diagnostic('after', "include \"machine_6502.c26\"\nvoid main(void) {\nasm\n{\n lda #1\n}\nreturn +;\n}\n", qr/after\.c26:7[.:]/);
for my $case (
    ['if_body', 'if (true) asm { lda #0 }'],
    ['else_body', 'if (true) {} else asm { lda #0 }'],
    ['while_body', 'while (true) asm { lda #0 }'],
    ['for_body', 'for (;;) asm { lda #0 }'],
    ['do_body', 'do asm { lda #0 } while (true);'],
) {
    my ($name, $body) = @$case;
    diagnostic($name, "include \"machine_6502.c26\"\nvoid main(void) {\n$body\n}\n",
        qr/\Q$name\E\.c26:3[.:].*syntax error/s);
}
write_file("$tmp/broken.c26", "void broken(void) {\n asm {\n lda #1\n");
diagnostic('include_boundary', "include \"machine_6502.c26\"\ninclude \"$tmp/broken.c26\"\n}\n}\n", qr/broken\.c26:2[.:]2.*unterminated asm block/s);
print "asm blocks ok\n";
