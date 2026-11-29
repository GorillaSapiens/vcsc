#!/usr/bin/env perl
# SPDX-License-Identifier: CC0-1.0
# See LICENSE.txt in this directory.
package C26Indent;
use strict;
use warnings;

# Only leading horizontal whitespace is changed. Assembly expression braces do
# not introduce C26 scopes, and neither do braces inside comments or literals.
sub format_source {
   my ($source, $label) = @_;
   $label //= 'source';
   my ($depth, $parens, $brackets, $asm_depth, $comment) = (0, 0, 0, 0, 0);
   my @branches;
   my $pending_asm = 0;
   my $macro_continuation = 0;
   my @out;
   for my $line (split /(?<=\n)/, $source) {
      my $body = $line;
      $body =~ s/^[ \t]*//;
      my $closing = $body =~ /^\}/ ? 1 : 0;
      my $indent = $depth - $closing;
      $indent++ if !$asm_depth && ($parens || $brackets) && !$closing && $body !~ /^[)\]]/;
      $indent++ if $macro_continuation;
      $indent >= 0 or die "$label: unmatched closing brace\n";
      push @out, $body =~ /\S/ && $body !~ /^#/
         ? (' ' x (3 * $indent)).$body : $body;
      if ($macro_continuation) {
         $macro_continuation = $body =~ /\\\r?\n?\z/ ? 1 : 0;
         next;
      }

      # Conditional branches can contain alternative function openers sharing
      # one body after #endif. Each branch starts from the same lexical state.
      if (!$comment && !$asm_depth && $body =~ /^#\s*(\w+)/) {
         my $directive = $1;
         if ($directive =~ /^(?:if|ifdef|ifndef)$/) {
            push @branches, [$depth, $parens, $brackets];
         } elsif ($directive =~ /^(?:else|elif)$/) {
            @branches or die "$label: unmatched #$directive\n";
            ($depth, $parens, $brackets) = @{$branches[-1]};
         } elsif ($directive eq 'endif') {
            pop @branches // die "$label: unmatched #endif\n";
         }
         next;
      }
      # Alias definitions are line-oriented, including their macro bodies.
      if (!$comment && !$asm_depth && $body =~ /^alias\b/) {
         $macro_continuation = $body =~ /\\\r?\n?\z/ ? 1 : 0;
         next;
      }
      pos($body) = 0;
      while (pos($body) < length($body)) {
         if ($comment) {
            if ($body =~ /\G.*?\*\//gcs) { $comment = 0; next; }
            last;
         }
         if ($asm_depth) {
            last if $body =~ /\G;/gc;
            if ($body =~ /\G(?:"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\\n])'?)/gc) { next; }
            if ($body =~ /\G\{/gc) { $asm_depth++; next; }
            if ($body =~ /\G\}/gc) {
               $depth-- if --$asm_depth == 0;
               next;
            }
         } else {
            last if $body =~ /\G\/\//gc;
            if ($body =~ /\G\/\*/gc) { $comment = 1; next; }
            if ($body =~ /\G(?:"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')/gc) { next; }
            if ($pending_asm && $body =~ /\G\{/gc) {
               $pending_asm = 0; $asm_depth = 1; $depth++; next;
            }
            if ($body =~ /\G\basm[ \t]*\{/gc) { $asm_depth = 1; $depth++; next; }
            if ($body =~ /\G\basm[ \t]*(?=\r?\n|\z)/gc) { $pending_asm = 1; next; }
            # Legacy assembly ends at a semicolon, not at expression braces.
            if ($body =~ /\G\basm[ \t]+[^;\n]*;?/gc) { next; }
            if ($body =~ /\G\{/gc) { $depth++; next; }
            if ($body =~ /\G\}/gc) { $depth--; next; }
            if ($body =~ /\G\(/gc) { $parens++; next; }
            if ($body =~ /\G\)/gc) { $parens--; next; }
            if ($body =~ /\G\[/gc) { $brackets++; next; }
            if ($body =~ /\G\]/gc) { $brackets--; next; }
         }
         $body =~ /\G(?:[A-Za-z_][A-Za-z_0-9]*|.)/gcs
            or die "$label: indentation scanner stalled\n";
      }
   }
   !$depth && !$asm_depth && !$comment && !$parens && !$brackets && !@branches && !$pending_asm
      or die "$label: unterminated scope, comment, or expression ($depth/$asm_depth/$comment/$parens/$brackets)\n";
   return join('', @out);
}

sub main {
   my $write = @ARGV && $ARGV[0] eq '--write' ? shift @ARGV : '';
   @ARGV or die "usage: $0 [--write] FILE.c26 ...\n";
   my $changed = 0;
   for my $path (@ARGV) {
      open(my $in, '<:raw', $path) or die "read $path: $!\n";
      my $source = do { local $/; <$in> // '' };
      close($in) or die "close $path: $!\n";
      my $formatted = format_source($source, $path);
      next if $formatted eq $source;
      $changed++;
      print "$path\n";
      if ($write) {
         open(my $out, '>:raw', $path) or die "write $path: $!\n";
         print {$out} $formatted or die "write $path: $!\n";
         close($out) or die "close $path: $!\n";
      }
   }
   return !$write && $changed ? 1 : 0;
}

exit main() unless caller;
1;
