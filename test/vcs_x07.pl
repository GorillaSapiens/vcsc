#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 90
# expectstdout: X07 diagnostic passed
# expectexit: 0

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);

sub read_file {
   open(my $fh,'<:raw',$_[0]) or die "read $_[0]: $!\n";
   local $/;
   return <$fh>;
}

sub write_file {
   my ($path,$bytes)=@_;
   open(my $fh,'>:raw',$path) or die "write $path: $!\n";
   print {$fh} $bytes;
   close($fh) or die "close $path: $!\n";
}

sub dump_at {
   my ($sim,$bin,$map,$start,$bank,$pc)=@_;
   open(my $fh,'-|',$sim,"--map=$map","--start-bank=$start","--pc-bank=$bank",
        sprintf('--stop-pc=0x%04X',$pc),'--dump-on-stop',$bin) or die "launch simulator: $!\n";
   my %mem;
   while (my $line=<$fh>) {
      next unless $line =~ /^:([0-9A-F]{2})([0-9A-F]{4})00([0-9A-F]+)[0-9A-F]{2}$/;
      my ($len,$addr,$data)=(hex($1),hex($2),$3);
      for my $i (0..$len-1) { $mem{$addr+$i}=hex(substr($data,2*$i,2)); }
   }
   close($fh) && %mem or die "start bank $start did not reach X07 checkpoint\n";
   return \%mem;
}

sub symbol {
   my ($map,$name)=@_;
   $map =~ /^\s*\$([0-9A-F]{4})\s+\Q$name\E\b/m or die "map is missing $name\n";
   return hex($1);
}

my ($repo,$tmp)=@ARGV;
$repo=abs_path($repo) // die "resolve repository\n";
make_path($tmp);
$tmp=abs_path($tmp) // die "resolve temporary directory\n";
my $driver="$repo/driver/vcsc";
my $sim="$repo/simulator/vcsc-sim";
my ($source,$bin,$map_path)=map { "$tmp/x07.$_" } qw(c26 bin map);

# Exercise every ordered pair through ordinary C, including calls out of banks
# 14 and 15. Probe named TIA accesses in both banks; the display stays in bank 0.
my $code=<<'C26';
include "X07/mapper.c26"
include "frame_ntsc.c26"
uint8_t failed;
uint8_t signature;
uint16_t count;
uint8_t stack_before;
uint8_t stack_after;
uint8_t tia_probes;
bank15 void leaf(void) { signature := 0xA5; }
bank14 bank15 void tia_probe(void) {
   WSYNC := 0;
   asm {
      lda INPT4
      lda #0
      sta PF0
   }
   tia_probes++;
}
C26
for my $n (0..15) {
   $code.="bank$n uint16_t target$n(void) {\n";
   $code.="   leaf();\n   if (signature != 0xA5) { failed := 1; }\n" if $n==14;
   $code.="   signature := $n;\n   count := count + 1;\n   return ".(0x5A00+$n)."`uint16_t;\n}\n";
}
for my $src (0..15) {
   $code.="bank$src void source$src(void) {\n";
   $code.="   tia_probe();\n" if $src>=14;
   $code.="   \$X := \$S;\n   stack_before := \$X;\n";
   for my $dst (0..15) {
      $code.="   signature := 255;\n   if (target$dst() != ".(0x5A00+$dst)."`uint16_t || signature != $dst) { failed := 2; }\n";
   }
   $code.="   \$X := \$S;\n   stack_after := \$X;\n   if (stack_before != stack_after) { failed := 3; }\n}\n";
}
$code.=<<'C26';
bank0 void draw_result(void) {
   while (1) {
      vcs_ntsc_vsync();
      vcs_ntsc_begin_vblank();
      COLUBK := failed ? 0x20 : 0xC4;
      vcs_ntsc_end_vblank();
      vcs_ntsc_wait_scanlines(192);
      vcs_ntsc_begin_overscan();
      vcs_ntsc_end_overscan();
   }
}
bank0 void main(void) {
C26
$code.=join('',map { "   source$_();\n" } 0..15);
$code.="   if (count != 256) { failed := 4; }\n   draw_result();\n}\n";
write_file($source,$code);
system($driver,'-I',"$repo/libraries/vcs",'-Map',$map_path,$source,'-o',$bin)==0
   or die "build X07 ordered matrix failed\n";
my $map=read_file($map_path);
my $rom=read_file($bin);
length($rom)==65536 && substr($rom,-8,4) eq "X07\0" or die "wrong X07 size or signature\n";
$map =~ /target-passing=inline generic-jsr=\$048 entries=0 jmp=0 jsr=0\b/ &&
$map !~ /^\s+JSR entry=/m or die "X07 calls bypassed the fixed descriptor trampoline\n";
for my $bank (0..15) {
   my $bridge=substr($rom,4096*$bank+0xFE0,18);
   $bridge eq substr($rom,0xFE0,18) && substr($bridge,6,4) eq "\x0C\x0D\x08\x4C"
      or die "wrong reset bridge in X07 physical bank $bank\n";
   my $trampoline=substr($rom,4096*$bank+0xF00,0x48);
   (()=$trampoline =~ /\x1C\x00\x08/g)==2
      or die "X07 trampoline did not use read-only selectors from \$0800\n";
}
for my $bank (14,15) {
   my $mirror=$bank==15 ? 0x40 : 0;
   my $named_tia=pack('C*',0xA9,0,0x85,0x02+$mirror,0xA5,0x3C+$mirror,
      0xA9,0,0x85,0x0D+$mirror);
   index(substr($rom,4096*$bank,4096),$named_tia)>=0
      or die "X07 bank $bank did not use the expected zero-page TIA mirror\n";
}
my %sym=map { $_=>symbol($map,$_) } qw(draw_result failed count tia_probes);
for my $start (0..15) {
   my $mem=dump_at($sim,$bin,$map_path,$start,0,$sym{draw_result});
   $mem->{$sym{failed}}==0 && $mem->{$sym{count}}==0 && $mem->{$sym{count}+1}==1 &&
   $mem->{$sym{tia_probes}}==2
      or die "X07 matrix did not pass from physical bank $start\n";
}

# A small alternate image makes the byte after each selector access present
# only in its intended destination. It isolates both address-mask decoders
# from the ordinary C matrix, which must avoid implicit TIA switches.
my $aliases=("\xFF" x 65536);
my @blocks=(
   [0,  0x00, "\x0C\x40\x00\xA9\x55\x8D\xED\x0C"], # STA $0CED -> 14; earlier TIA read in 0 stays
   [14, 0x08, "\x0C\x80\x00\x0C\x40\x00"],         # RIOT read stays, NOP $0040 -> 15
   [15, 0x0E, "\x8D\x00\x02"],                     # STA $0200 -> 14
   [14, 0x11, "\x0C\x2D\x0F"],                     # NOP $0F2D -> 2
   [2,  0x14, "\x85\x80\x4C\x16\xF0"],             # publish and stop
);
for my $b (@blocks) { substr($aliases,4096*$b->[0]+$b->[1],length($b->[2]))=$b->[2]; }
substr($aliases,0xFFC,2)="\x00\xF0";
my $alias_bin="$tmp/x07-alias.bin";
write_file($alias_bin,$aliases);
my $mem=dump_at($sim,$alias_bin,$map_path,0,2,0xF016);
$mem->{0x80}==0x55 or die "X07 low-memory selectors did not select their physical banks\n";

print "X07 diagnostic passed\n";
