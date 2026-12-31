#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 120
# expectstdout: OMNI 32K direct profile passed
# expectexit: 0

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);

sub slurp_fh { my($fh)=@_; local $/; return <$fh> // ''; }
sub run_capture {
   my(@cmd)=@_; my $err=gensym; my $pid=open3(my $in,my $out,$err,@cmd); close($in);
   my $so=slurp_fh($out); my $se=slurp_fh($err); waitpid($pid,0);
   return ($? >> 8,$? & 127,$so,$se);
}
sub require_ok {
   my($label,@cmd)=@_; my($rc,$sig,$out,$err)=run_capture(@cmd);
   $rc==0 && !$sig or die "$label failed rc=$rc sig=$sig\n@cmd\nstdout:\n$out\nstderr:\n$err";
   return ($out,$err);
}
sub read_file {
   my($path)=@_; open(my $fh,'<:raw',$path) or die "read $path: $!\n";
   local $/; my $data=<$fh>; close($fh); return $data // '';
}
sub write_file {
   my($path,$data)=@_; open(my $fh,'>:raw',$path) or die "write $path: $!\n";
   print {$fh} $data or die "write $path: $!\n"; close($fh) or die "close $path: $!\n";
}
sub map_symbol {
   my($map,$name)=@_; $map =~ /^\s*\$([0-9A-Fa-f]{4})\s+\Q$name\E\b/m
      or die "map missing $name\n"; return hex($1);
}
sub parse_hex_dump {
   my($text)=@_; my @mem=(0)x65536;
   for my $line (split /\n/,$text) {
      next unless $line =~ /^:([0-9A-Fa-f]{2})([0-9A-Fa-f]{4})00([0-9A-Fa-f]*)([0-9A-Fa-f]{2})$/;
      my($n,$a,$data)=(hex($1),hex($2),$3);
      length($data)==$n*2 or die "bad HEX dump record\n";
      for my $i (0..$n-1) { $mem[$a+$i]=hex(substr($data,$i*2,2)); }
   }
   return \@mem;
}

my $repo=abs_path(shift @ARGV // die "usage: $0 REPO TMP\n");
my $tmp=shift @ARGV // die "usage: $0 REPO TMP\n";
make_path($tmp); $tmp=abs_path($tmp) // die "resolve temp\n";
my $driver=File::Spec->catfile($repo,'driver','vcsc');
my $sim=File::Spec->catfile($repo,'simulator','vcsc-sim');
my $disas=File::Spec->catfile($repo,'disassembler','vcsc-disas');
my $roundtrip=File::Spec->catfile($repo,'disassembler','roundtrip.pl');
my $vcs=File::Spec->catdir($repo,'libraries','vcs');
my $profile=File::Spec->catfile($vcs,'OMNI/mapper.c26');
my $diagnostic=File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','omni','omni_diagnostic.c26');

my $profile_text=read_file($profile);
# The optional diagnostic prefix reservation must not change the default map.
$profile_text =~ s/#ifdef OMNI_ROM_IDENTITIES\n.*?#else\n(.*?)#endif/$1/s
   or die "OMNI diagnostic ROM identity reservation is missing\n";
$profile_text =~ /No real hardware currently supports this configuration/ &&
$profile_text =~ /\$signature:"?OMNI"?/ &&
(()=$profile_text =~ /\$image_size:0x1000/g)==8 &&
(()=$profile_text =~ /\$select_access:/g)==0 &&
(()=$profile_text =~ /\$ro\b/g)==7 &&
(()=$profile_text =~ /\$rw\b/g)==1 &&
$profile_text =~ /mem\s+cartram\s*\{\s*\$start:0x1000\s+\$size:0x1000\s+\$rw\s*\}/s
   or die "OMNI profile topology/capability contract is wrong\n";

my $src=File::Spec->catfile($tmp,'omni.c26');
write_file($src,<<'SRC');
include "OMNI/mapper.c26"
bank6 const uint8_t marker := 0x42;
bank6 uint8_t helper(void) { return marker; }
cartram uint8_t ram_value := 0x5a;
cartram uint8_t scratch;
void main(void) {
   scratch := helper();
   ram_value := scratch;
   COLUBK := ram_value;
   asm @forever:;
   asm jmp @forever;
}
SRC

my $bin=File::Spec->catfile($tmp,'omni.bin');
my $map=File::Spec->catfile($tmp,'omni.map');
require_ok('build OMNI direct profile',$driver,'-I',$vcs,'-Map',$map,$src,'-o',$bin);
-s $bin==32768 or die "OMNI profile did not emit exactly 32K\n";
my $rom=read_file($bin);
my $m=read_file($map);

my @addr=(0xf000,0xd000,0xb000,0x9000,0x7000,0x5000,0x3000,0x1000);
for my $bank (0..7) {
   my $file=7-$bank;
   my $addr=sprintf('%04X',$addr[$bank]);
   $m =~ /^\s+bank\Q$bank\E\s+file-index=\Q$file\E\b.*link=\$\Q$addr\E\s+cpu=\$\Q$addr\E\b.*mode=direct/m
      or die "OMNI bank$bank topology/file order is wrong\n";
}
$m =~ /^\s+cartram\s+start=\$1000\s+size=\$1000\s+type=rw\b.*mode=direct/m &&
$m =~ /^\s+bank0\s+start=\$F000\s+size=\$0FF8\s+type=ro\s+priority=2\b.*mode=direct/m
   or die "OMNI RO/RW memory layout is wrong\n";
$m =~ /^\s+\$F[0-9A-Fa-f]{3}\s+main\b/m &&
$m =~ /^\s+\$3001\s+helper\b/m &&
$m =~ /^\s+\$3000\s+marker\b/m &&
$m =~ /^\s+\$1000\s+scratch\b/m &&
$m =~ /^\s+\$1001\s+ram_value\b/m
   or die "OMNI explicit code/data placement is wrong\n";
$m =~ /^\s+COPY\s+DATA\.cartram\.__vcsc_object\$ram_value\s+load=\$[0-9A-F]{4}\s+read=\$1001\s+write=\$1001\s+size=\$0001/m &&
$m =~ /^\s+ZERO\s+BSS\.cartram\.__vcsc_object\$scratch\s+read=\$1000\s+write=\$1000\s+size=\$0001/m
   or die "OMNI did not reuse normal initialized-DATA/BSS startup semantics\n";
$m =~ /^BANK PLACEMENT$/m && $m !~ /^TRAMPOLINES$/m && $m !~ /^VECTOR BRIDGES$/m &&
$m =~ /pinned\s+CODE\.__vcsc_function\$main\s+region=bank0/m
   or die "OMNI direct profile placement or switched-bank machinery is wrong\n";

substr($rom,0,4096) eq ("\xFF" x 4096)
   or die "OMNI writable file chunk should remain cartridge fill; DATA initializes at startup\n";
substr($rom,0x7ff8,4) eq 'OMNI'
   or die "OMNI final-bank signature is missing\n";
for my $file_bank (0..6) {
   substr($rom,$file_bank*4096+0x0ff8,4) ne 'OMNI'
      or die "OMNI signature was duplicated into file chunk $file_bank\n";
}
index(substr($rom,7*4096),"\x20\x01\x30")>=0
   or die "OMNI cross-island helper call is not an ordinary JSR \$3001\n";
index($rom,"\xAD\x00\x30")>=0
   or die "OMNI helper did not emit an ordinary direct read from cross-island RODATA at \$3000\n";


# The public diagnostic certifies the complete OMNI contract under the simulator's
# direct logical-address model. No selector or bank state is involved.
my $diag_text=read_file($diagnostic);
$diag_text =~ /include "OMNI\/mapper\.c26"/ &&
$diag_text =~ /cartram uint8_t omni_bss\[4095\]/ &&
$diag_text =~ /load_omni_type\(\)/ &&
$diag_text =~ /blank \/ O \/ M \/ N \/ I \/ blank/
   or die "OMNI public diagnostic lost its RAM or visible mapper contract\n";

my $diag_bin=File::Spec->catfile($tmp,'omni-diagnostic.bin');
my $diag_map=File::Spec->catfile($tmp,'omni-diagnostic.map');
require_ok('build OMNI simulator diagnostic',$driver,'-I',$vcs,'-DSIMULATOR_TEST',
   '-Map',$diag_map,$diagnostic,'-o',$diag_bin);
-s $diag_bin==32768 or die "OMNI diagnostic output size is not 32K\n";
my $dm=read_file($diag_map);
my $diag_rom=read_file($diag_bin);
for my $file (0..6) {
   substr($diag_rom,$file*4096+0xfe0,3) eq "\xad\xfb\x1f" &&
   substr($diag_rom,$file*4096+0xffa,6) eq "\xe0\xff\xe0\xff\xe0\xff"
      or die "OMNI unsupported-F4 reset trailer missing in file bank $file\n";
}
map_symbol($dm,'omni_f4_reset')==0xffe0 &&
substr($diag_rom,0x7fe0,6) eq "\xad\xfb\x1f\x4c".pack('v',map_symbol($dm,'__reset'))
   or die "OMNI F4 fallback cannot resume in the home file bank\n";
for my $bank (0..6) {
   my $address=0xf000-$bank*0x2000;
   map_symbol($dm,"address_identity$bank")==$address &&
   ord(substr($diag_rom,(7-$bank)*4096,1))==($address>>12)
      or die sprintf("OMNI island identity missing at %04X\n",$address);
}
unpack('v',substr($diag_rom,0x7ffc,2))==map_symbol($dm,'__reset') &&
map_symbol($dm,'__reset')!=map_symbol($dm,'__vcsc_startup_full')
   or die "OMNI address preflight is not the hardware reset entry\n";
$dm =~ /cartram\s+used=4096 bytes \(100\.00%\).*free=0 bytes/m &&
$dm !~ /^TRAMPOLINES$/m && $dm !~ /^VECTOR BRIDGES$/m
   or die "OMNI diagnostic does not consume all cartram or generated switched-bank machinery\n$dm";
for my $name (qw(probe6 probe5 probe4 probe3 probe2 probe1 home_probe)) {
   $dm =~ /^\s*\$[0-9A-F]{4}\s+\Q$name\E\b/m
      or die "OMNI diagnostic map is missing $name\n";
}
my %sym=map { $_=>map_symbol($dm,$_) } qw(simulator_done failure trace probe_count omni_bss omni_data);
my($simout,$simerr)=require_ok('simulate OMNI direct diagnostic',$sim,'--map',$diag_map,
   sprintf('--stop-pc=0x%04X',$sym{simulator_done}),'--dump-on-stop',$diag_bin);
$simerr eq '' or die "OMNI simulator wrote stderr:\n$simerr";
my $mem=parse_hex_dump($simout);
$mem->[$sym{failure}]==0 or die sprintf("OMNI self-test failed: failure=\$%02X\n",$mem->[$sym{failure}]);
$mem->[$sym{trace}]==7 && $mem->[$sym{probe_count}]==7
   or die "OMNI direct-island call trace did not visit all seven RO islands\n";
$mem->[$sym{omni_data}]==0xA5 &&
$mem->[$sym{omni_bss}+0]==0x11 &&
$mem->[$sym{omni_bss}+2047]==0x22 &&
$mem->[$sym{omni_bss}+4094]==0x33
    or die "OMNI full cartram initialization/persistence test failed\n";

# Every identity is required. Corrupt each independently and prove that neither
# stock cartridge-RAM initialization nor the cross-island call chain ran.
for my $bank (0..6) {
   my $bad=$diag_rom;
   substr($bad,(7-$bank)*4096,1)=chr(0);
   my $bad_bin=File::Spec->catfile($tmp,"omni-bad-identity-$bank.bin");
   write_file($bad_bin,$bad);
   my($out)=require_ok("reject OMNI identity $bank",$sim,'--map',$diag_map,
      sprintf('--stop-pc=0x%04X',$sym{simulator_done}),'--dump-on-stop',$bad_bin);
   my $bad_mem=parse_hex_dump($out);
   $bad_mem->[$sym{failure}]==4 && $bad_mem->[$sym{trace}]==0 &&
   $bad_mem->[$sym{probe_count}]==0 && $bad_mem->[$sym{omni_data}]!=0x5A &&
   $bad_mem->[$sym{omni_data}]!=0xA5
      or die "OMNI bad identity did not bypass startup/self-test\n";
}

# Run the unmodified OMNI image under F4 address decoding, not a patched ROM.
my $f4_src=File::Spec->catfile($tmp,'f4-layout.c26');
my $f4_map=File::Spec->catfile($tmp,'f4-layout.map');
write_file($f4_src,"include \"F4/mapper.c26\"\nvoid main(void) { while (1) {} }\n");
require_ok('build F4 fallback execution map',$driver,'-I',$vcs,'-Map',$f4_map,
   $f4_src,'-o',File::Spec->catfile($tmp,'f4-layout.bin'));
for my $start (0..7) {
   my($f4_out)=require_ok("reject mirrored OMNI islands under F4 bank $start",$sim,
      '--map',$f4_map,"--start-bank=$start",
      sprintf('--stop-pc=0x%04X',$sym{simulator_done}),'--dump-on-stop',$diag_bin);
   my $f4_mem=parse_hex_dump($f4_out);
   $f4_mem->[$sym{failure}]==4 && $f4_mem->[$sym{trace}]==0 &&
   $f4_mem->[$sym{probe_count}]==0
      or die "F4 aliasing did not reach the early OMNI failure path\n";
}

my $visible=File::Spec->catfile($tmp,'omni-visible.bin');
my $visible_map=File::Spec->catfile($tmp,'omni-visible.map');
require_ok('build visible OMNI PASS/FAIL cartridge',$driver,'-I',$vcs,
   '-Map',$visible_map,$diagnostic,'-o',$visible);
my $vrom=read_file($visible);
length($vrom)==32768 && substr($vrom,0x7ff8,4) eq 'OMNI'
    or die "visible OMNI diagnostic lost its 32K layout/signature\n";
my $vm=read_file($visible_map);
my($visible_out)=require_ok('reach visible OMNI FAIL display under F4',$sim,
   '--map',$f4_map,'--start-bank=7',
   sprintf('--stop-pc=0x%04X',map_symbol($vm,'draw_result')),
   '--dump-on-stop',$visible);
my $visible_mem=parse_hex_dump($visible_out);
$visible_mem->[map_symbol($vm,'failure')]==4 &&
$visible_mem->[map_symbol($vm,'probe_count')]==0
   or die "visible OMNI image did not reach FAIL before self-test under F4\n";

my $signed_in=File::Spec->catdir($tmp,'signed-in');
my $signed_out=File::Spec->catdir($tmp,'signed-out');
make_path($signed_in);
write_file(File::Spec->catfile($signed_in,'omni.bin'),$vrom);
require_ok('round-trip signed OMNI diagnostic',$^X,$roundtrip,$signed_in,$signed_out);
my $listing=read_file(File::Spec->catfile($signed_out,'omni.s26'));
$listing =~ /^; mapper: OMNI \(high confidence; 0 decoded hotspot accesses/m &&
$listing =~ /^; OMNI: fixed vectors in file chunk 7 /m &&
$listing =~ /^; ---- OMNI cartridge RAM file chunk \(not executable ROM\) ----$/m &&
read_file(File::Spec->catfile($signed_out,'omni.bin')) eq $vrom
   or die "signed OMNI model did not preserve the diagnostic\n";
for my $bank (1..7) {
   my $island=sprintf('%X000',1+2*$bank);
   $listing =~ /^; bank $bank: .*origin \$$island\b/m &&
   $listing =~ /^B${bank}_${island}:\n[ \t]+\.byte /m
      or die "OMNI island $island did not keep its logical origin and ROM identity\n";
   $listing !~ /^B${bank}_[0-9A-F]FE0:$/m
      or die "OMNI promoted an unexecuted F4 fallback trailer\n";
}
my @vectors=$listing =~ /^\s+\.word .+; (NMI|RESET|IRQ\/BRK) vector$/mg;
join(',',@vectors) eq 'NMI,RESET,IRQ/BRK' &&
$listing =~ /^\s+JSR B2_5002\s*$/m && $listing =~ /^\s+LDA B6_D000\s*$/m
   or die "OMNI vector ownership or cross-island labels were lost\n";

my $blind_in=File::Spec->catdir($tmp,'blind-in');
my $blind_out=File::Spec->catdir($tmp,'blind-out');
make_path($blind_in);
my $unsigned=$vrom;
substr($unsigned,0x7ff8,4)="\xFF" x 4;
write_file(File::Spec->catfile($blind_in,'signed.bin'),$vrom);
write_file(File::Spec->catfile($blind_in,'stripped.bin'),$unsigned);
require_ok('round-trip both OMNI diagnostics without signature evidence',$^X,$roundtrip,
   '--ignore-signature',$blind_in,$blind_out);
for my $case (['signed',$vrom],['stripped',$unsigned]) {
   my ($name,$bytes)=@$case;
   my $text=read_file(File::Spec->catfile($blind_out,"$name.s26"));
   $text =~ /^; mapper: OMNI \(high confidence;/m &&
   $text =~ /^;   OMNI: survives; OMNI direct-island trace \(JMP=\$00, JSR=\$FE, reads=\$FF, writes=\$01; RAM readback=yes,/m &&
   read_file(File::Spec->catfile($blind_out,"$name.bin")) eq $bytes
      or die "$name diagnostic was not identified from OMNI execution\n";
}

# Unsigned fixture: RESET in $3000, JSR/RTS across islands, then a pointer
# written to mutable cartridge RAM. A write to the ROM at the same 4K
# offset must do nothing. The second JMP uses the NMOS page-wrap behavior.
my $forced_in=File::Spec->catdir($tmp,'forced-in');
my $forced_out=File::Spec->catdir($tmp,'forced-out');
make_path($forced_in);
my $direct="\x02" x 32768;
substr($direct,0x7ffc,2)=pack('v',0x3000);
my @regions=(
   [0x1000,'A2FF9A2000708D0010A9908D0110A9008D0090EE02106C0010'],
   [0x3000,'A92060'],
   [0x4000,'39'], [0x4020,'AD0090C939D0036CFFB002'],
   [0x5000,'D0'], [0x50ff,'40F0'],
   [0x6040,'A9028500A2038502CAD0FBA9008500A2FF8502CAD0FBA2048502CAD0FB4C40D0'],
);
for my $region (@regions) {
   my $bytes=pack('H*',$region->[1]);
   substr($direct,$region->[0],length($bytes))=$bytes;
}
write_file(File::Spec->catfile($forced_in,'direct.bin'),$direct);
require_ok('round-trip unsigned OMNI with explicit model',$^X,$roundtrip,
   '--ignore-signature','--mapper','omni',$forced_in,$forced_out);
my $direct_listing=read_file(File::Spec->catfile($forced_out,'direct.s26'));
$direct_listing =~ /^; mapper: OMNI \(override;/m &&
$direct_listing =~ /^\s+\.word B1_3000\s+; RESET vector$/m &&
$direct_listing =~ /^\s+JSR B3_7000\s*$/m &&
$direct_listing =~ /^\s+LDA B4_9000\s*$/m && $direct_listing =~ /^B6_D040:$/m &&
$direct_listing =~ /^; video: NTSC \(dynamic stable frame measurement: 262 raw line intervals\)/m &&
read_file(File::Spec->catfile($forced_out,'direct.bin')) eq $direct
   or die "forced OMNI lost cross-island execution, writable RAM, or exact bytes\n";

my $auto_output=File::Spec->catfile($tmp,'auto-direct.s26');
require_ok('detect unsigned OMNI with indirect JMP and cartridge-RAM RMW',$disas,
   '-o',$auto_output,File::Spec->catfile($forced_in,'direct.bin'));
my $auto_listing=read_file($auto_output);
$auto_listing =~ /^; mapper: OMNI \(high confidence;/m &&
$auto_listing =~ /OMNI direct-island trace \(JMP=\$50, JSR=\$08, reads=\$21, writes=\$11; RAM readback=yes, RAM RMW=yes;/
   or die "unsigned OMNI did not identify the jump, call, read, write, and RMW evidence (see $auto_output)\n";

# A real F4 selector plus harmless 13-bit mirrors is not OMNI. A write or
# RMW against ROM, or reading a different byte from one written, is not RAM readback.
my $f4_decoy="\xEA" x 32768;
for my $bank (0..7) {
   my $base=$bank*4096;
   substr($f4_decoy,$base,1)=chr($bank);
   my $code=pack('H*','A2FF9A2050D1AD60B18D0090EE80F1A9018D0110AD02102CF41F4C17F1');
   substr($f4_decoy,$base+0x100,length($code))=$code;
   substr($f4_decoy,$base+0x150,1)="\x60";
   substr($f4_decoy,$base+0xffc,2)=pack('v',0xf100);
}
my $f4_decoy_path=File::Spec->catfile($tmp,'f4-decoy.bin');
my $f4_decoy_listing=File::Spec->catfile($tmp,'f4-decoy.s26');
write_file($f4_decoy_path,$f4_decoy);
require_ok('reject OMNI-like aliases in F4 cartridge',$disas,'--ignore-signature',
   '-o',$f4_decoy_listing,$f4_decoy_path);
my $f4_text=read_file($f4_decoy_listing);
$f4_text =~ /^; mapper: F4 \(/m &&
$f4_text =~ /OMNI direct-island trace \(JMP=\$00, JSR=\$00, reads=\$00, writes=\$11; RAM readback=no, RAM RMW=no; rank=0\)/
   or die "F4 mirror/ROM decoy produced false OMNI evidence (see $f4_decoy_listing)\n";

print "OMNI 32K direct profile passed\n";
