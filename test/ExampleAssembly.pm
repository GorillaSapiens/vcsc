package ExampleAssembly;
use strict;
use warnings;
use Exporter 'import';
our @EXPORT_OK = qw(assembly_statements);

# Inventory instructions rather than physical source lines: the legacy form
# ends at ';' or newline, while blocks use ';' for assembler comments. Never
# count asm-looking prose inside compiler comments or quoted strings.
sub assembly_statements {
    my ($source) = @_;
    my @out;
    pos($source) = 0;
    while (pos($source) < length($source)) {
        if ($source =~ /\G(?:\/\/[^\n]*|\/\*.*?\*\/|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')/gcs) { next; }
        if ($source =~ /\G\basm[ \t]+(?![ \t\r\n]*\{)([^;\n]*);?/gc) {
            my $text = $1;
            $text =~ s/^\s+|\s+$//g;
            push @out, $text if length $text;
            next;
        }
        if ($source =~ /\G\basm[ \t\r\n]*\{/gc) {
            my $depth = 1;
            my $text = '';
            while (pos($source) < length($source)) {
                if ($source =~ /\G;[^\n]*/gc) { next; }
                if ($source =~ /\G("(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])'?)/gc) { $text .= $1; next; }
                if ($source =~ /\G\{/gc) { $depth++; $text .= '{'; next; }
                if ($source =~ /\G\}/gc) {
                    last if --$depth == 0;
                    $text .= '}'; next;
                }
                $source =~ /\G(.)/gcs or die 'assembly inventory scanner stalled';
                $text .= $1;
            }
            $depth == 0 or die 'unterminated asm block in example assembly inventory';
            for my $line (split /\n/, $text) {
                $line =~ s/^\s+|\s+$//g;
                push @out, $line if length $line;
            }
            next;
        }
        $source =~ /\G(?:[A-Za-z_][A-Za-z_0-9]*|.)/gcs or die 'assembly inventory scanner stalled';
    }
    return @out;
}
1;
