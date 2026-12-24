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
// White 48x11 diagnostic logo at x=56, visible rows 3..13. One RAM row byte.
// Call begin_visible DURING VBLANK, then finish_prefix before status_result_draw.
// The visible-prefix timer absorbs ordinary mapper call/return latency; the
// final WSYNC establishes the original cycle-3 component entry at row 81
// (row 80 with DIAGNOSTIC_SPLASH_PREFIX_80). Neither result label moves.
// The helper may live in another ROM bank. Fixed-bank callers using glyphs
// in a selectable lower bank must reselect that bank before finish_prefix.

uint8_t diagnostic_splash_row;

#ifdef DIAGNOSTIC_SPLASH_BANK
DIAGNOSTIC_SPLASH_BANK
#endif
page const uint8_t diagnostic_splash_pixels[66] := {
HEADER
for my $lane (0 .. 5) {
   $text .= '   ' . join(', ', map { sprintf('0x%02x', $rows[$_][$lane]) } reverse 0 .. 10);
   $text .= $lane == 5 ? "\n" : ",\n";
}
$text .= <<'KERNEL';
};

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
   $A := 0;
   WSYNC := $A;
   asm {
      bit.z $00
      ; The existing centered six-glyph geometry: P0 at x=56, P1 at x=64.
      lda #$03
      sta NUSIZ0
      sta NUSIZ1
      lda #$0e
      sta COLUP0
      sta COLUP1
      sta HMCLR
      lda #$80
      sta HMP0
      lda #$90
      sta HMP1
      nop
      sta RESP0
      sta RESP1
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
      ldy #10
      sty.z diagnostic_splash_row
      @preload_row:
      lda.ay diagnostic_splash_pixels,y
      sta GRP0
      sta WSYNC
      lda.ay diagnostic_splash_pixels+11,y
      sta GRP1
      lda.ay diagnostic_splash_pixels+22,y
      sta GRP0
      ; Hold byte four on the hardware stack while loading X/Y. This needs
      ; one stack byte, rather than the former two-byte local JSR address.
      lda.ay diagnostic_splash_pixels+33,y
      pha
      lda.ay diagnostic_splash_pixels+44,y
      tax
      lda.ay diagnostic_splash_pixels+55,y
      tay
      pla
      bit.z $00
      nop
      ; Centered late updates complete at cycles 45/48/51/54.
      sta GRP1
      stx GRP0
      sty GRP1
      sta GRP0
      dec.z diagnostic_splash_row
      ldy.z diagnostic_splash_row
      ; Taken iterations reach the next WSYNC at cycle 75. The page-contained
      ; table and same-page branch are required, not optional optimizations.
      bpl.same @preload_row
      lda #0
      sta GRP0
      sta GRP1
      sta GRP0
      sta VDELP0
      sta VDELP1
      sta WSYNC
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

// After the phase-controlled 81-line visible tail, finish its last full pixel
// row with a 43-cycle delay before blanking. The later entry needs one fewer TIM64T quantum
// than the ordinary early-line entry to retain the same 262-line frame period.
// Used by the E0 and F8-family diagnostics; no mapper handoff belongs here.
inline void diagnostic_splash_begin_overscan(void) {
   asm {
      ldy #8
      @visible_tail_delay:
      dey
      bne.same @visible_tail_delay
      nop
   }
   VBLANK := 2;
   TIM64T := 33;
}

// The splash/result schedule is one line shorter than the standard frame.
// Add that line with VBLANK still asserted, after the overscan deadline, so
// neither the visible raster nor the phase of its boundary writes changes.
inline void diagnostic_splash_end_overscan(void) {
   vcs_ntsc_end_overscan();
   asm sta WSYNC;
}
KERNEL
open my $out, '>:raw', $output or die "write $output: $!\n";
print {$out} $text or die $!;
close $out or die $!;
