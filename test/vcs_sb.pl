#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 240
# expectstdout: SB diagnostics passed
# expectexit: 0
use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);

my ($repo,$tmp)=@ARGV;
defined($tmp) or die "usage: $0 REPO TMP\n";
$repo=abs_path($repo);
make_path($tmp);
$tmp=abs_path($tmp);
my $example="$repo/examples/07_diagnostics/bankswitching/sb";
my $sim="$repo/simulator/vcsc-sim";
my $roms="$tmp/roms";
make_path($roms);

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
sub run_ok {
   system(@_)==0 or die "command failed: @_ ($?)\n";
}
sub symbol {
   my ($map,$name)=@_;
   $map =~ /^\s*\$([0-9A-F]{4})\s+\Q$name\E\b/m or die "map is missing $name\n";
   return hex($1);
}
sub dump_at {
   my ($bin,$map,$start,$bank,$pc)=@_;
   open(my $fh,'-|',$sim,"--map=$map","--start-bank=$start","--pc-bank=$bank",
        sprintf('--stop-pc=0x%04X',$pc),'--dump-on-stop',$bin) or die "launch simulator: $!\n";
   my %mem;
   while (my $line=<$fh>) {
      next unless $line =~ /^:([0-9A-F]{2})([0-9A-F]{4})00([0-9A-F]+)[0-9A-F]{2}$/;
      my ($len,$addr,$data)=(hex($1),hex($2),$3);
      for my $i (0..$len-1) { $mem{$addr+$i}=hex(substr($data,2*$i,2)); }
   }
   close($fh) && %mem or die "$bin: physical bank $start did not reach checkpoint\n";
   return \%mem;
}

run_ok('make','--no-print-directory','-C',$example,"BUILD_DIR=$roms");
for my $banks (32,64) {
   my $home=$banks-1;
   my $stem='sb'.($banks*4).'_diagnostic';
   my $bin="$roms/$stem.bin";
   my $map_path="$roms/$stem.map";
   my $map=read_file($map_path);
   my $rom=read_file($bin);
   length($rom)==4096*$banks && substr($rom,-8,4) eq "SB\0\0" or die "bad $stem size or tag\n";
   $map =~ /target-passing=inline generic-jsr=\$048 entries=0 jmp=0 jsr=0\b/ &&
   $map !~ /^\s+JSR entry=/m or die "$stem does not use the generic descriptor ABI\n";
   my %edge;
   while ($map =~ /^\s+EDGE source_entry(\d+) -> call_target(\d+)\b(.*)$/mg) {
      my ($src,$dest,$detail)=($1,$2,$3);
      $src<$banks && $dest<$banks && !$edge{"$src,$dest"}++ &&
         ($detail =~ /\bbank-bridge=yes\b/ ? 1 : 0)==($src!=$dest ? 1 : 0)
         or die "$stem incorrect ordered edge $src -> $dest\n";
   }
   keys(%edge)==$banks*$banks or die "$stem did not link the full ordered matrix\n";
   my %sym=map { $_=>symbol($map,$_) }
      qw(draw_result failure call_count nested_count source_seen stack_before stack_after);
   for my $bank (0..$home) {
      my $bridge=substr($rom,4096*$bank+0xFE0,18);
      $bridge eq substr($rom,0xFE0,18) && substr($bridge,6,4) eq pack('C*',0x0C,$home,0x08,0x4C)
         or die "$stem wrong reset bridge in physical bank $bank\n";
      my $trampoline=substr($rom,4096*$bank+0xF00,0x48);
      (()=$trampoline =~ /\x1C\x00\x08/g)==2 or die "$stem wrong trampoline selector base\n";
      my $mem=dump_at($bin,$map_path,$bank,$home,$sym{draw_result});
      $mem->{$sym{failure}}==0 && $mem->{$sym{call_count}}==0 &&
      $mem->{$sym{call_count}+1}==($banks*$banks)/256 &&
      $mem->{$sym{nested_count}}==1 && $mem->{$sym{source_seen}}==$home &&
      $mem->{$sym{stack_before}}==$mem->{$sym{stack_after}}
         or die "$stem matrix did not pass from physical bank $bank\n";
   }

   # An actually untagged ROM, with opcodes only in each correct successor.
   # Read the canonical selector, read a mirror that wraps at 32 banks, then
   # write to a different mirrored selector. Wrong continuations JAM.
   my $aliases="\x02" x length($rom);
   my $mid=0x33 & ($banks-1);
   substr($aliases,4096*$home+0xFFC,2)="\x00\xF0";
   substr($aliases,4096*$home,3)="\x0C\x00\x08";
   substr($aliases,3,3)="\x0C\xB3\x0F";
   substr($aliases,4096*$mid+6,5)="\xA9\x55\x8D\xC5\x0D";
   substr($aliases,4096*5+11,5)="\x85\x80\x4C\x0D\xF0";
   my $path="$roms/sb".($banks*4)."_untagged.bin";
   write_file($path,$aliases);
   my $mem=dump_at($path,$map_path,$home,5,0xF00D);
   $mem->{0x80}==0x55 or die "$stem mirrored reads/writes did not select the expected banks\n";
}

for my $mode ('tagged','trace') {
   my $out="$tmp/$mode";
   my @args=$mode eq 'trace' ? ('--ignore-signature') : ();
   run_ok($^X,"$repo/disassembler/roundtrip.pl",@args,$roms,$out);
   for my $size (128,256) {
      for my $kind ('diagnostic','untagged') {
         my $source=read_file("$out/sb${size}_${kind}.s26");
         $source =~ /^; mapper: SB \([^\n]*\b[1-9]\d* decoded hotspot access/m
            or die "$mode: sb${size}_${kind} was not decoded as SB\n";
         if ($mode eq 'trace') {
            $source =~ /ROM signature priors disabled; tracing from RESET/ &&
            $source =~ /^; mapper hypotheses enumerated before selection: (?:[2-9]|[1-9]\d+) \[/m
               or die "SB trace did not compare the RESET paths\n";
         }
         if ($kind eq 'untagged') {
            $source =~ /^\s+lda\s+#\$55\b/im && $source =~ /^B5_F00B:/m
               or die "$mode: sb${size} trace did not follow both mirrored selectors\n";
         }
      }
   }
}
print "SB diagnostics passed\n";
