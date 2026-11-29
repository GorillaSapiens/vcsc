package ExampleAssembly;
use strict;
use warnings;
use Exporter 'import';
our @EXPORT_OK = qw(assembly_statements assembly_legacy_view assembly_contract_source);

# Inventory instructions rather than physical source lines: the legacy form
# ends at ';' or newline, while blocks use ';' for assembler comments. Never
# count asm-looking prose inside compiler comments or quoted strings.
sub assembly_statements {
    my ($source, $blocks) = @_;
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
            my $start = $-[0];
            my $body_start = pos($source);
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
            push @$blocks, { start => $start, end => pos($source),
                body => substr($source, $body_start, pos($source) - $body_start - 1) } if $blocks;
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

# A source-contract/mutation-test view, not compiler input preprocessing.
# Existing contracts can examine instruction sequences independently of the
# chosen inline-asm spelling. Real ROM builds still compile the actual source.
sub assembly_legacy_view {
    my ($source) = @_;
    my @blocks;
    assembly_statements($source, \@blocks);
    for my $block (reverse @blocks) {
        my $before = substr($source, 0, $block->{start});
        my ($indent) = $before =~ /(?:^|\n)([ \t]*)[^\n]*\z/;
        $indent //= '';
        my @lines;
        for my $line (split /\n/, $block->{body}) {
            my $comment = '';
            pos($line) = 0;
            while (pos($line) < length($line)) {
                if ($line =~ /\G(?:"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])'?)/gc) { next; }
                if ($line =~ /\G;/gc) {
                    my $cut = pos($line) - 1;
                    $comment = '//'.substr($line, $cut + 1);
                    $line = substr($line, 0, $cut);
                    last;
                }
                $line =~ /\G./gc or die 'assembly comment scanner stalled';
            }
            $line =~ s/^\s+|\s+$//g;
            push @lines, length($line) ? "${indent}asm $line;".(length($comment) ? " $comment" : '')
                : length($comment) ? "$indent$comment" : '';
        }
        shift @lines while @lines && $lines[0] eq '';
        pop @lines while @lines && $lines[-1] eq '';
        my $replacement = join("\n", @lines);
        $replacement =~ s/^\Q$indent\E//;
        # End comments before any C26 following a same-line closing brace.
        $replacement .= "\n$indent" if @lines && $lines[-1] =~ m{//};
        substr($source, $block->{start}, $block->{end} - $block->{start}) = $replacement;
    }
    return $source;
}

# Only library C26 source contracts need this view. ROMs, maps, generated
# assembler, fixtures, and example sources must remain untouched by test I/O.
sub assembly_contract_source {
    my ($path, $source) = @_;
    $path =~ s{\\}{/}g;
    return $path =~ m{(?:^|/)libraries/vcs/.*\.c26\z}
        ? assembly_legacy_view($source) : $source;
}
1;
