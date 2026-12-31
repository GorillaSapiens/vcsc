#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@ --stella
# phase: e2e
# timeout: 600
# expectstdout: FE/SCABS diagnostic passed
# expectexit: 0

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Copy qw(copy);
use File::Path qw(make_path);
use File::Spec;
use IPC::Open3;
use POSIX qw(:sys_wait_h);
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
sub require_fail {
   my($label,@cmd)=@_; my($rc,$sig,$out,$err)=run_capture(@cmd);
   ($rc!=0 || $sig) or die "$label unexpectedly succeeded\n@cmd\nstdout:\n$out\nstderr:\n$err";
   return ($out,$err);
}
sub read_file {
   my($p)=@_; open(my $fh,'<:raw',$p) or die "read $p: $!\n"; local $/;
   my $d=<$fh>; close($fh); return $d // '';
}
sub write_file {
   my($p,$d)=@_; open(my $fh,'>:raw',$p) or die "write $p: $!\n";
   print {$fh} $d; close($fh) or die "close $p: $!\n";
}
sub map_symbol {
   my($map,$name)=@_; $map =~ /^\s*\$([0-9A-Fa-f]{4})\s+\Q$name\E\s/m
      or die "map missing $name\n"; return hex($1);
}
sub find_executable {
   my($name)=@_; return abs_path($name) if $name =~ m{/} && -x $name;
   for my $dir (split(/:/,$ENV{PATH} // '')) {
      my $p=File::Spec->catfile($dir,$name); return abs_path($p) if -x $p;
   }
   return undef;
}
sub terminate_child {
   my($pid)=@_; return if !$pid;
   kill 'TERM',$pid;
   for (1..20) { my $d=waitpid($pid,WNOHANG); return if $d==$pid || $d==-1; select undef,undef,undef,0.05; }
   kill 'KILL',$pid; waitpid($pid,0);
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

my $repo=abs_path(shift @ARGV // die "usage: $0 REPO TMP [--stella]\n");
my $tmp=shift @ARGV // die "usage: $0 REPO TMP [--stella]\n";
my $stella_mode=@ARGV && $ARGV[0] eq '--stella' ? shift(@ARGV) : '';
@ARGV and die "usage: $0 REPO TMP [--stella]\n";
make_path($tmp); $tmp=abs_path($tmp) // die "resolve temp\n";
my $driver=File::Spec->catfile($repo,'driver','vcsc');
my $sim=File::Spec->catfile($repo,'simulator','vcsc-sim');
my $disas=File::Spec->catfile($repo,'disassembler','vcsc-disas');
my $roundtrip=File::Spec->catfile($repo,'disassembler','roundtrip.pl');
my $vcs=File::Spec->catdir($repo,'libraries','vcs');
my $profile=File::Spec->catfile($vcs,'FE/mapper.c26');
my $example_dir=File::Spec->catdir($repo,'examples','07_diagnostics/bankswitching','fe');
my $source=File::Spec->catfile($example_dir,'fe_diagnostic.c26');
my $example_make=File::Spec->catfile($example_dir,'Makefile');

my $mk=read_file($example_make);
(my $mk_flat=$mk) =~ s/\\[ \t]*\r?\n[ \t]*//g;
$mk_flat =~ s/ -dev\.(?:settings|stats|detectedinfo|ramrandom|bankrandom) 1//g;
$mk =~ /^play:\s*\$\(TARGET\)\s*$/m &&
$mk_flat =~ /^\s*stella\s+-dev\.tv\.jitter\s+0\s+-basedir\s+"\$\(CURDIR\)"\s+-userdir\s+"\$\(CURDIR\)"\s+-bs\s+FE\s+"\$\(CURDIR\)\/\$\(TARGET\)"\s*$/m
   or die "FE play target must force Stella -bs FE\n";
my $pt=read_file($profile);
$pt =~ /\$signature:"?FE"?\b/ && $pt !~ /\$select_access:/ &&
$pt =~ /bank\s+bank0\s*\{.*?\$file_index:0.*?\$link_start:0xf000.*?\$cpu_start:0xf000.*?\$startup/s &&
$pt =~ /bank\s+bank1\s*\{.*?\$file_index:1.*?\$link_start:0xd000.*?\$cpu_start:0xd000/s
   or die "FE C26 profile does not describe the two delayed-latch banks\n";

my $bin=File::Spec->catfile($tmp,'fe.bin');
my $map_path=File::Spec->catfile($tmp,'fe.map');
require_ok('build FE simulator diagnostic',$driver,'-I',$vcs,'-DSIMULATOR_TEST','-Map',$map_path,$source,'-o',$bin);
-s $bin==8192 or die "FE output size is not 8K\n";
my $rom=read_file($bin);
substr($rom,4096+0x0ff8,4) eq "FE\0\0" or die "FE signature is missing from physical bank 1\n";
substr($rom,0x0ff8,4) ne "FE\0\0" or die "FE signature was duplicated into startup bank 0\n";
my $map=read_file($map_path);
$map =~ /^\s+bank0\s+file-index=0\b.*link=\$F000.*cpu=\$F000.*mode=fe-delayed.*startup=yes/m &&
$map =~ /^\s+bank1\s+file-index=1\b.*link=\$D000.*cpu=\$D000.*mode=fe-delayed/m &&
$map !~ /^TRAMPOLINES$/m
   or die "FE map lost its direct delayed-latch topology\n$map";
my %sym=map { $_=>map_symbol($map,$_) } qw(main bank1_probe simulator_done failure trace stack_after);
($sym{main} & 0xF000)==0xF000 && ($sym{bank1_probe} & 0xF000)==0xD000
   or die "FE diagnostic functions were not placed in F/D banks\n";
my $jsr=pack('C*',0x20,$sym{bank1_probe}&0xff,($sym{bank1_probe}>>8)&0xff);
my $main_off=$sym{main}-0xF000;
index(substr($rom,$main_off,0x100),$jsr)>=0
   or die "FE linker did not emit a direct JSR from main into bank 1\n";
my($out,$err)=require_ok('simulate released FE JSR/RTS idiom',$sim,'--map',$map_path,
   sprintf('--stop-pc=0x%04X',$sym{simulator_done}),'--dump-on-stop',$bin);
$err eq '' or die "FE simulator wrote stderr:\n$err";
my $mem=parse_hex_dump($out);
$mem->[$sym{failure}]==0 or die sprintf("FE self-test failed: failure=\$%02X\n",$mem->[$sym{failure}]);
$mem->[$sym{trace}]==0x5A or die "FE bank-1 function did not execute\n";
$mem->[$sym{stack_after}]==0xFF or die "FE RTS did not restore the caller bank/stack\n";

# VCSC images are robust to Stella/real-hardware startup in physical bank 1.
# Bank 1's reset bridge arms the delayed latch with BIT $01FE; the following
# $EA opcode selects bank 0, whose same physical offset continues with JMP.
substr($rom,4096+0x0fe0,4) eq pack('C*',0x2c,0xfe,0x01,0xea)
   or die "FE bank1 randomized-start RESET bridge is missing\n";
my $bank1_reset=ord(substr($rom,4096+0x0ffc,1)) |
                (ord(substr($rom,4096+0x0ffd,1))<<8);
$bank1_reset==0xdfe0 or die sprintf("FE bank1 RESET vector is \$%04X, expected \$DFE0\n",$bank1_reset);
my($bout2,$berr2)=require_ok('simulate FE starting in physical bank 1',$sim,'--map',$map_path,
   '--start-bank=1',sprintf('--stop-pc=0x%04X',$sym{simulator_done}),'--dump-on-stop',$bin);
$berr2 eq '' or die "FE bank1 startup wrote stderr:\n$berr2";
my $bmem2=parse_hex_dump($bout2);
$bmem2->[$sym{failure}]==0 && $bmem2->[$sym{trace}]==0x5A && $bmem2->[$sym{stack_after}]==0xFF
   or die "FE randomized bank1 startup did not normalize to bank0 and complete the diagnostic\n";

# Poison the bank-1 copy of the JSR target-high fetch address. Correct FE
# hardware does not switch on the $01FE write itself: that write only arms the
# latch, so the following high-byte fetch must still come from startup bank 0.
my $raw=File::Spec->catfile($tmp,'fe-delayed.bin');
my $r=("\xFF" x 8192);
my @caller=(0xA2,0xFF,0x9A,0x20,0x00,0xD0,0xA9,0xAA,0x85,0x80,0x4C,0x0D,0xF1,0xEA);
substr($r,0x100,scalar(@caller))=pack('C*',@caller);
substr($r,4096+0x000,5)=pack('C*',0xA9,0x55,0x85,0x81,0x60);
substr($r,4096+0x105,1)=pack('C',0xF0); # poison if switching happens one bus cycle too early
substr($r,0x0ffc,2)=pack('C*',0x00,0xF1);
write_file($raw,$r);
my($rout,$rerr)=require_ok('simulate FE one-cycle delayed latch',$sim,'--map',$map_path,
   '--stop-pc=0xF10D','--dump-on-stop',$raw);
$rerr eq '' or die "FE delayed-latch fixture wrote stderr:\n$rerr";
my $rmem=parse_hex_dump($rout);
$rmem->[0x0081]==0x55 && $rmem->[0x0080]==0xAA
   or die "FE latch switched too early or RTS failed to restore startup bank\n";

# A live mirrored JSR alone does not establish FE, even with SP=$FF. Nor
# does a different callee if the stack sequence is wrong or no RTS is observed.
for my $case (qw(mirrored-callee wrong-stack no-return)) {
   my $decoy="\xEA" x 8192;
   for my $base (0,4096) {
      substr($decoy,$base+0x100,scalar(@caller))=pack('C*',@caller);
      substr($decoy,$base,5)="\xA9\x55\x85\x81\x60";
      substr($decoy,$base+0x0ffa,6)=pack('v*',(0xf100) x 3);
   }
   substr($decoy,0x1700,1)="\xFF"; # Do not normalize two identical halves.
   if ($case eq 'wrong-stack') {
      substr($decoy,0x0101,1)="\xFE";
      substr($decoy,0x1001,1)="\x56";
   } elsif ($case eq 'no-return') {
      substr($decoy,0x1000,3)="\x4C\x00\xD0";
   }
   my $path=File::Spec->catfile($tmp,"$case.bin");
   my $listing=File::Spec->catfile($tmp,"$case.s26");
   write_file($path,$decoy);
   require_ok("disassemble FE decoy ($case)",$disas,'--ignore-signature','-o',$listing,$path);
   my $text=read_file($listing);
   $text !~ /^; mapper: FE\b/m && $text !~ /FE \$01FE latch switches on JSR/
      or die "$case incorrectly established FE\n";
}

# A nested cross-bank JSR is unsafe because its low return-byte push is not
# guaranteed to address $01FE. Reject it instead of generating accidental FE.
my $bad=File::Spec->catfile($tmp,'nested_fe.c26');
write_file($bad,<<'SRC');
include "FE/mapper.c26"
bank1 uint8_t target(void) { return 0x5a; }
bank0 uint8_t helper(void) { return target(); }
void main(void) { uint8_t x; x := helper(); while (1) { } }
SRC
my $badbin=File::Spec->catfile($tmp,'nested_fe.bin');
my($bout,$berr)=require_fail('reject nested FE cross-bank JSR',$driver,'-I',$vcs,$bad,'-o',$badbin);
($bout.$berr) =~ /FE cross-bank JSR.*main/is
   or die "nested FE rejection did not explain the top-level-main restriction\nstdout:\n$bout\nstderr:\n$berr";

my $visible=File::Spec->catfile($tmp,'fe-visible.bin');
my $visible_map=File::Spec->catfile($tmp,'fe-visible.map');
require_ok('build visible FE PASS/FAIL cartridge',$driver,'-I',$vcs,
   '-Map',$visible_map,$source,'-o',$visible);
my $vrom=read_file($visible);
length($vrom)==8192 && substr($vrom,4096+0x0ff8,4) eq "FE\0\0"
   or die "visible FE diagnostic lost its 8K/signature layout\n";
my $vmap=read_file($visible_map);
$vmap =~ /^\s*\$[0-9A-Fa-f]{4}\s+__vcsc_startup_simple\s/m &&
$vmap !~ /^\s*\$[0-9A-Fa-f]{4}\s+__vcsc_startup_full\s/m
   or die "visible FE diagnostic must use stack-safe simple startup\n";
my $s26=File::Spec->catfile($tmp,'fe-visible.s26');
require_ok('disassemble FE cartridge',$disas,'-o',$s26,$visible);
my $dis=read_file($s26);
$dis =~ /^; mapper: FE \(high confidence;/m &&
$dis =~ /^; reset\/power-on bank: 0 \(FE deterministic bank 0\)$/m &&
$dis =~ /^; FE\/SCABS switching: stack access to \$01FE arms a one-cycle delayed bank latch;/m
   or die "vcsc-disas did not recognize FE/SCABS semantics\n$dis";
my $stripped_rom=$vrom;
substr($stripped_rom,-8,4)="\xFF" x 4;
my $stripped=File::Spec->catfile($tmp,'fe-stripped.bin');
write_file($stripped,$stripped_rom);
for my $mode (qw(blind stripped)) {
   my @opts=$mode eq 'blind' ? ('--ignore-signature') : ();
   require_ok("disassemble FE diagnostic ($mode)",$disas,@opts,'-o',$s26,
      $mode eq 'blind' ? $visible : $stripped);
   my $listing=read_file($s26);
   $listing =~ /^; mapper: FE \(high confidence;/m &&
   $listing =~ /^;   FE: survives;.*FE \$01FE latch switches on JSR \$Dxxx from \$Fxxx and restores caller bank on RTS/m
      or die "FE diagnostic did not report stack-latch evidence ($mode; see $s26)\n";
}
my $rt_in=File::Spec->catdir($tmp,'roundtrip-in');
my $rt_out=File::Spec->catdir($tmp,'roundtrip-out');
make_path($rt_in,$rt_out);
copy($visible,File::Spec->catfile($rt_in,'fe-visible.bin')) or die "copy FE roundtrip input: $!\n";
require_ok('signature-blind round-trip FE cartridge',$^X,$roundtrip,'--ignore-signature',$rt_in,$rt_out);
read_file(File::Spec->catfile($rt_out,'fe-visible.bin')) eq $vrom
   or die "FE disassembler round trip is not byte-exact\n";

if ($stella_mode) {
   my $stella=find_executable($ENV{VCSC_STELLA} || $ENV{STELLA} || 'stella');
   require File::Spec->catfile($repo,qw(test stella_test_lib.pl));
   defined($stella) && -x $stella or die "FE Stella certification requires Stella\n";
   my $xvfb=find_executable($ENV{VCSC_XVFB} || $ENV{XVFB} || 'Xvfb') or die "FE Stella certification requires Xvfb\n";
   my $keys=File::Spec->catfile($repo,'test','stella_snapshot_keys.pl');

# The frame every capture is taken at.  200 is well past Stella's ~60 frame
# PAL/NTSC detection pre-roll, and past this ROM's settling point.
my $snap_frame=200;
   my $grade=File::Spec->catfile($repo,'test','stella_grade_bank_snapshot.pl');
   my $snap=File::Spec->catdir($tmp,'stella-snap');
   my $user=File::Spec->catdir($tmp,'stella-user');
   make_path($snap,$user); unlink glob(File::Spec->catfile($snap,'*.png'));
   my($display_num)=vcsc_reserve_x_display(180,40);
   my $display=':'.$display_num;
   my $xpid=fork(); defined($xpid) or die "fork Xvfb: $!\n";
   if ($xpid==0) {
      open(STDOUT,'>',File::Spec->catfile($tmp,'xvfb.log')) or die $!;
      open(STDERR,'>&STDOUT') or die $!;
      exec($xvfb,$display,'-ac','-screen','0','1600x1200x24'); die "exec Xvfb: $!\n";
   }
   select undef,undef,undef,0.20;
   my $xdg=File::Spec->catdir($tmp,'xdg'); make_path($xdg);
   # Fail here, not later inside Stella, if the X server did not come up.
   vcsc_xvfb_assert_ready($display,$xpid);
   local $ENV{DISPLAY}=$display; local $ENV{XAUTHORITY}='/dev/null'; local $ENV{HOME}=$tmp;
   local $ENV{XDG_CONFIG_HOME}=$xdg; local $ENV{SDL_AUDIODRIVER}='dummy';
   my $pid=fork(); defined($pid) or die "fork Stella: $!\n";
   if ($pid==0) {
      open(STDOUT,'>',File::Spec->catfile($tmp,'stella.log')) or die $!;
      open(STDERR,'>&STDOUT') or die $!;
       exec(vcsc_stella_capture_launcher($repo,$stella),vcsc_stella_palette_args($repo,$user),'-video','software','-turbo','1','-audio.enabled','0','-startbank','1','-dev.tiarandom','1','-bs','FE',
            '--capture-frames',$snap_frame,'--capture-dir',$snap,
           '-exitlauncher','0','-confirmexit','0','-userdir',$user,$visible);
      die "exec Stella: $!\n";
   }
   # RawStream selects the completed emulated frame without key presses.
   my @png;
   @png=vcsc_stella_wait_snapshots(File::Spec->catfile($snap,'*.png'),1);
   terminate_child($pid); terminate_child($xpid);
   @png==1 or die "Stella FE produced ".scalar(@png)." snapshots\n";
   require_ok('grade FE Stella frame',$^X,$grade,$png[0],'pass','FE');
}

print "FE/SCABS diagnostic passed\n";
