#!/usr/bin/env perl
# This file is covered under CC0-1.0. See examples/LICENSE.txt.
use strict;
use warnings;
use Compress::Zlib qw(uncompress crc32);

my ($input, $output) = @ARGV;
die "usage: $0 splash.png splash.c26\n" unless @ARGV == 2;
open my $in, '<:raw', $input or die "read $input: $!\n";
my $png = do { local $/; <$in> };
close $in or die $!;
substr($png, 0, 8) eq "\x89PNG\r\n\x1a\n" or die "not a PNG\n";
my ($idat, $header, $ended) = ('', 0, 0);
for (my $offset = 8; $offset < length($png);) {
   $offset + 12 <= length($png) or die "truncated PNG chunk\n";
   my $length = unpack('N', substr($png, $offset, 4));
   my $type = substr($png, $offset + 4, 4);
   $offset + $length + 12 <= length($png) or die "truncated $type\n";
   my $data = substr($png, $offset + 8, $length);
   crc32($type . $data) == unpack('N', substr($png, $offset + 8 + $length, 4))
      or die "bad $type CRC\n";
   $offset += $length + 12;
   if ($type eq 'IHDR') {
      !$header++ && $data eq pack('NNCCCCC', 48, 11, 1, 0, 0, 0, 0)
         or die "expected a non-interlaced 48x11 one-bit grayscale PNG\n";
   }
   elsif ($type eq 'IDAT') { $idat .= $data; }
   elsif ($type eq 'IEND') { $ended = 1; last; }
}
$header && $ended or die "incomplete PNG\n";
my $raw = uncompress($idat);
defined($raw) && length($raw) == 77 or die "invalid raster data\n";
my (@rows, @previous);
@previous = (0) x 6;
sub paeth {
   my ($a, $b, $c) = @_;
   my $p = $a + $b - $c;
   my ($pa, $pb, $pc) = (abs($p - $a), abs($p - $b), abs($p - $c));
   return $pa <= $pb && $pa <= $pc ? $a : $pb <= $pc ? $b : $c;
}
for my $y (0 .. 10) {
   my ($filter, @row) = unpack('C7', substr($raw, $y * 7, 7));
   $filter <= 4 or die "unsupported filter $filter\n";
   for my $x (0 .. 5) {
      my $left = $x ? $row[$x - 1] : 0;
      my $up = $previous[$x];
      my $upper_left = $x ? $previous[$x - 1] : 0;
      my $predict = $filter == 0 ? 0 : $filter == 1 ? $left : $filter == 2 ? $up :
         $filter == 3 ? int(($left + $up) / 2) : paeth($left, $up, $upper_left);
      $row[$x] = ($row[$x] + $predict) & 255;
   }
   push @rows, [@row];
   @previous = @row;
}
my $text = <<'HEADER';
// This file is covered under CC0-1.0. See examples/LICENSE.txt.
// Generated from splash.png by make_splash.pl; do not edit the raster by hand.
// White 48x11 diagnostic logo at x=0, visible rows 3..13. No RAM or font pointers.
// Call begin_visible DURING VBLANK, then finish_prefix before status_result_draw.
// The visible-prefix timer absorbs ordinary mapper call/return latency; the
// final WSYNC establishes the original cycle-3 component entry at row 81
// (row 80 with DIAGNOSTIC_SPLASH_PREFIX_80). Neither result label moves.
// The helper may live in another ROM bank. Fixed-bank callers using glyphs
// in a selectable lower bank must reselect that bank before finish_prefix.

#ifdef DIAGNOSTIC_SPLASH_BANK
DIAGNOSTIC_SPLASH_BANK
#endif
void diagnostic_splash_begin_visible(void) {
   vcs_ntsc_end_vblank();
#ifdef DIAGNOSTIC_SPLASH_PREFIX_80
   TIM64T := 94;
#else
   TIM64T := 95;
#endif
   WSYNC := 0;
   asm {
      bit.z $00
      ; The existing left six-glyph geometry: P0 at x=0, P1 at x=8.
      lda #$03
      sta NUSIZ0
      sta NUSIZ1
      nop
      nop
      sta RESP0
      sta RESP1
      lda #$0e
      sta COLUP0
      sta COLUP1
      sta HMCLR
      lda #$30
      sta HMP0
      lda #$b0
      sta HMP1
      sta WSYNC
      sta HMOVE
      lda #0
      sta GRP0
      sta GRP1
      sta GRP0
      sta REFP0
      sta REFP1
      nop
      lda #1
      sta VDELP0
      sta VDELP1
HEADER
my %register = (a => 1, x => -1, y => -1);
for my $y (0 .. 10) {
   my @byte = @{$rows[$y]};
   $text .= "      ; PNG row $y: preload the first three player bytes and A/X/Y.\n";
   for my $lane (0 .. 2) {
      my ($r) = grep { $register{$_} == $byte[$lane] } qw(a x y);
      if (!defined $r) {
         $text .= sprintf("      lda #\$%02x\n", $byte[$lane]);
         $register{a} = $byte[$lane];
         $r = 'a';
      }
      $text .= "      st$r GRP" . ($lane == 1 ? 1 : 0) . "\n";
   }
   for my $pair (['x',4], ['y',5], ['a',3]) {
      my ($r,$lane) = @$pair;
      if ($register{$r} != $byte[$lane]) {
         $text .= sprintf("      ld$r #\$%02x\n", $byte[$lane]);
         $register{$r} = $byte[$lane];
      }
   }
   $text .= "      jsr \@plot_row\n";
}
$text .= <<'FOOTER';
      lda #0
      sta GRP0
      sta GRP1
      sta GRP0
      sta VDELP0
      sta VDELP1
      sta WSYNC
      jmp @splash_done
      ; Local JSR/RTS saves ROM without RAM or bank crossings. Its two-byte
      ; hardware return address is in addition to the ordinary function call.
      @plot_row:
      sta WSYNC
      bit.z $00
      nop
      nop
      nop
      nop
      nop
      nop
      nop
      nop
      nop
      nop
      ; Late updates complete at cycles 26/29/32/35, RTS at cycle 41.
      sta GRP1
      stx GRP0
      sty GRP1
      sta GRP0
      rts
      @splash_done:
   }
}

inline void diagnostic_splash_finish_prefix(void) {
   asm {
      @prefix_wait:
      lda INTIM
      bne @prefix_wait
      sta WSYNC
      bit.z $00
   }
}
FOOTER
open my $out, '>:raw', $output or die "write $output: $!\n";
print {$out} $text or die $!;
close $out or die $!;
