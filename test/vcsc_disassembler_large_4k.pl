#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 180
# expectexit: 0
use strict;
use warnings;
use File::Copy qw(copy);
use File::Path qw(make_path);

my ($repo,$tmp)=@ARGV;
defined($tmp) or die "usage: $0 REPO TMP\n";
require "$repo/test/bef_matrix_test_lib.pl";
my $disas="$repo/disassembler/vcsc-disas";
my $examples="$repo/examples/07_diagnostics/bankswitching";
my ($in,$out)=("$tmp/roms","$tmp/roundtrip");
make_path($in);

sub slurp {
   my ($path)=@_;
   open(my $fh,'<:raw',$path) or die "read $path: $!\n";
   local $/;
   return <$fh>;
}
sub write_rom {
   my ($path,$rom)=@_;
   open(my $fh,'>:raw',$path) or die "write $path: $!\n";
   print {$fh} $rom;
   close($fh) or die "close $path: $!\n";
}
sub run_ok {
   system(@_)==0 or die "command failed: @_ ($?)\n";
}

for my $profile (bef_profiles()) {
   my ($rom)=build_bef_matrix_rom($repo,$tmp,$profile);
   copy($rom,$in) or die "copy $rom: $!\n";
}
for my $mapper (qw(x07 eff)) {
   run_ok('make','--no-print-directory','-C',"$examples/$mapper","BUILD_DIR=$in");
}

# X07's first switch uses a below-window read, then a zero-page write and
# a read of the opposite mirror switch between banks 14 and 15. Every wrong
# continuation jams, so finding the final instruction requires both decoders.
my $x07="\xff" x (16*4096);
substr($x07,0xffc,2,pack('v',0xf100));
substr($x07,-8,4,"X07\0");
substr($x07,0x100,9,pack('C*',0xad,0xed,0x08,0x02,0x02,0x02,0x02,0x02,0x02));
substr($x07,14*4096+0x103,6,pack('C*',0x85,0x42,0x02,0x02,0xa9,0x35));
substr($x07,14*4096+0x109,3,pack('C*',0x4c,0x09,0xf1));
substr($x07,15*4096+0x105,4,pack('C*',0xa5,0x08,0x02,0x02));
write_rom("$in/x07_selectors.bin",$x07);

# Reading an EF selector returns the byte from the selected bank. Then the
# EFF SDA read must leave both branch outcomes feasible even though the two
# adjacent physical sample bytes are $00 and $01.
my $eff="\xff" x (16*4096);
substr($eff,4096+0xffc,2,pack('v',0xf100));
substr($eff,-8,4,'EFFB');
substr($eff,4096+0x100,4,pack('C*',0xad,0xe2,0xff,0x02));
substr($eff,2*4096+0xfe2,1,"\x00");
# BEQ skips a JAM only when the selected ROM byte is known to be zero.
substr($eff,2*4096+0x103,18,pack('C*',0xf0,0x01,0x02,0xad,0xf4,0x1f,
   0xf0,0x05,0xa9,0x26,0x4c,0x0d,0xf1,0xa9,0x53,0x4c,0x12,0xf1));
substr($eff,2*4096+0xff4,2,"\x00\x01");
write_rom("$in/eff_sda.bin",$eff);

run_ok($^X,"$repo/disassembler/roundtrip.pl",$in,$out);
my %reset=(BF=>1,BFSC=>1,DF=>15,DFSC=>15,EF=>1,EFSC=>1,EFF=>1,X07=>0);
for my $name (sort keys %reset) {
   my $source=slurp("$out/".lc($name)."_diagnostic.s26");
   $source =~ /^; mapper: \Q$name\E \([^\n]*\b[1-9]\d* decoded hotspot access/m
      or die "$name diagnostic lacks mapper identification or decoded selectors\n";
   $source =~ /^; reset\/power-on bank: $reset{$name} \(mapper default\)/m
      or die "$name diagnostic has the wrong power-on bank\n";
}
my $x07_source=slurp("$out/x07_selectors.s26");
$x07_source =~ /^; mapper: X07 \(/m && $x07_source =~ /^\s+lda\s+#\$35\b/im
   or die "X07 did not decode through both lower-window selector paths\n";
my $eff_source=slurp("$out/eff_sda.s26");
$eff_source =~ /^; mapper: EFF \(/m && $eff_source =~ /^\s+lda\s+#\$26\b/im &&
   $eff_source =~ /^\s+lda\s+#\$53\b/im
   or die "EFF did not decode both SDA branch outcomes\n";

# Remove the identifying tag: the CLI must still select the same hardware.
substr($x07,-8,4,"\xff" x 4);
write_rom("$tmp/untagged.bin",$x07);
run_ok($disas,'--mapper','x07','-o',"$tmp/override.s26","$tmp/untagged.bin");
slurp("$tmp/override.s26") =~ /^; mapper: X07 \(override;/m
   or die "untagged X07 override was ignored\n";
