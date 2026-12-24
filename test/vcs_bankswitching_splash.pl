#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 45
# expectstdout: bankswitching splash passed
# expectexit: 0
# This file is covered under CC0-1.0. See examples/LICENSE.txt.
use strict;
use warnings;
use Compress::Zlib qw(compress crc32);
use File::Path qw(make_path);
my ($repo,$tmp)=@ARGV;
make_path($tmp);
sub slurp {
   open my $f,'<:raw',$_[0] or die "$! $_[0]";
   return do { local $/; <$f> };
}
my $base="$repo/examples/07_diagnostics/bankswitching";
slurp("$base/3f_max/cart_type_font.c26") =~ /bank255 page const uint8_t cart_type_glyphs\[48\]/
   or die "3F max small-font indexed loads are not page-contained\n";
system('perl',"$base/make_splash.pl","$base/splash.png","$tmp/splash.c26")==0
   or die "regenerate splash failed\n";
slurp("$tmp/splash.c26") eq slurp("$base/splash.c26") or die "stale splash raster\n";
my $raster_source=slurp("$base/splash.c26");
$raster_source =~ /page const uint8_t diagnostic_splash_pixels\[66\]/ &&
   $raster_source =~ /bpl\.same \@preload_row/ &&
   $raster_source =~ /sty\.z diagnostic_splash_row/ &&
   $raster_source =~ /dec\.z diagnostic_splash_row/ &&
   $raster_source =~ /ldy\.z diagnostic_splash_row/
    or die "splash lost its bounded row/cycle/page constraints\n";
$raster_source =~ /\$A := 0;\s*WSYNC := \$A;\s*asm \{\s*bit\.z \$00/s
   or die "splash strobe lost its explicit zero-register phase\n";
$raster_source =~ /inline void diagnostic_splash_begin_overscan\(void\) \{\s*asm \{\s*ldy #8\s*\@visible_tail_delay:\s*dey\s*bne\.same \@visible_tail_delay\s*nop\s*\}\s*VBLANK := 2;\s*TIM64T := 33;/s
   or die "splash overscan lost its calibrated complete-row phase\n";
for my $source ("$base/e0/e0_diagnostic.c26", "$base/f864/bankswitching_diagnostic.c26") {
   slurp($source) =~ /vcs_ntsc_wait_visible_tail_scanlines\(81\);\s*diagnostic_splash_begin_overscan\(\);/
      or die "diagnostic must pair the phase-controlled tail and overscan: $source\n";
}
for my $dir (sort glob "$base/*") {
   next unless -f "$dir/Makefile";
   my $source=join '',map {slurp($_)} glob "$dir/*.c26";
   if ($dir =~ /standard_renderer$/) {
      $source !~ /diagnostic_splash|splash\.c26/ or die "standard_renderer changed\n";
      next;
   }
   $source =~ /include "\.\.\/splash\.c26"/ &&
      $source =~ /diagnostic_splash_begin_visible\(\)/ &&
      $source =~ /diagnostic_splash_finish_prefix\(\)/ &&
      $source =~ /diagnostic_splash_end_overscan\(\)/
      or die "missing splash integration: $dir\n";
   slurp("$dir/Makefile") =~ /:.*\.\.\/splash\.c26/
      or die "missing splash build dependency: $dir\n";
}
# The independent screenshot PNG decoder also reads the one-bit source image.
my $helper=slurp("$repo/test/stella_grade_bank_snapshot.pl");
$helper =~ s/\n\@ARGV>=2.*\z//s or die "grader helper boundary\n";
eval $helper;
die $@ if $@;
my ($w,$h,$at)=decode_png_rgb("$base/splash.png");
$w==48 && $h==11 or die "wrong source dimensions\n";
sub chunk {
   my ($type,$data)=@_;
   return pack('N',length $data).$type.$data.pack('N',crc32($type.$data));
}
sub font {
   my ($name,$rows)=@_;
   my @bits=slurp("$base/f864/$name") =~ /0b([.X]{8})/g;
   my @glyphs;
   while (@bits) { push @glyphs,[splice @bits,0,$rows]; }
   return \@glyphs;
}
my $big=font('status_font.c26',16);
my $small=font('cart_type_font.c26',8);
for my $mutation (qw(valid missing shifted left_aligned corrupted extra)) {
   my @raster=map { [map { [31,110,30] } 1..160] } 1..228;
   if ($mutation ne 'missing') {
      for my $y (0..10) {
         for my $x (0..47) {
            my ($v)=$at->($x,$y);
            next unless $v;
            my $origin=$mutation eq 'left_aligned' ? 0 : 56;
            $raster[16+$y][$origin+$x+($mutation eq 'shifted' ? 1 : 0)]=[230,230,230];
         }
      }
   }
   $raster[16][68]=[31,110,30] if $mutation eq 'corrupted';
   $raster[20][111]=[230,230,230] if $mutation eq 'extra';
   for my $line ([52,95,$big,[1,2,3,3],16], [72,114,$small,[1,4],8]) {
      my ($ox,$oy,$font,$ids,$pitch)=@$line;
      for my $g (0..$#$ids) {
         my $rows=$font->[$ids->[$g]];
         for my $y (0..$#$rows) {
            for my $x (0..7) {
               $raster[$oy+$y][$ox+$g*$pitch+$x]=[230,230,230]
                  if substr($rows->[$y],$x,1) eq 'X';
            }
         }
      }
   }
   my $raw=join '',map { "\0".pack('C*',map { @$_ } @$_) } @raster;
   my $png="\x89PNG\r\n\x1a\n".chunk('IHDR',pack('NNCCCCC',160,228,8,2,0,0,0)).
      chunk('IDAT',compress($raw)).chunk('IEND','');
   my $path="$tmp/$mutation.png";
   open my $out,'>:raw',$path or die $!;
   print {$out} $png;
   close $out;
   my $pid=fork();
   defined $pid or die $!;
   if (!$pid) {
      open STDOUT,'>',"$tmp/$mutation.log" or die $!;
      open STDERR,'>&STDOUT' or die $!;
      exec 'perl',"$repo/test/stella_grade_bank_snapshot.pl",$path,'pass','F8';
      die $!;
   }
   waitpid($pid,0);
   ($mutation eq 'valid' ? $?==0 : $?!=0)
      or die "unexpected grade for $mutation: ".slurp("$tmp/$mutation.log");
}
print "bankswitching splash passed\n";
