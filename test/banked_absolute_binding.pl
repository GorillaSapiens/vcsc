#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: bank-dependent absolute bindings use the source copy's bank
# expectexit: 0

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
use File::Spec;

my ($repo,$out)=@ARGV;
$repo=abs_path($repo) // die 'resolve repository';
make_path($out);
$out=abs_path($out) // die 'resolve test output';

sub write_file {
   my ($path,$text)=@_;
   open(my $fh,'>:raw',$path) or die "write $path: $!";
   print {$fh} $text;
   close($fh) or die "close $path: $!";
}

sub read_file {
   open(my $fh,'<:raw',$_[0]) or die "read $_[0]: $!";
   local $/;
   return <$fh>;
}

sub build {
   my ($stem,$text,$expected_error,@extra)=@_;
   my $src=File::Spec->catfile($out,"$stem.c26");
   my $rom=File::Spec->catfile($out,"$stem.bin");
   my $log=File::Spec->catfile($out,"$stem.log");
   write_file($src,$text);
   my $pid=fork(); defined($pid) or die "fork: $!";
   if (!$pid) {
      open(STDOUT,'>',$log) or die "write $log: $!";
      open(STDERR,'>&STDOUT') or die "dup stdout: $!";
      exec("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",$src,@extra,'-o',$rom);
      die "exec vcsc: $!";
   }
   waitpid($pid,0);
   my $status=$?;
   my $output=read_file($log);
   if (defined($expected_error)) {
      ($status >> 8)!=0 && !($status & 127) && $output =~ $expected_error
         or die "$stem did not report $expected_error:\n$output";
      return;
   }
   $status==0 or die "$stem failed to build:\n$output";
   return read_file($rom);
}

my $profile="include \"X07/mapper.c26\"\n";
my $rom=build('replicas',$profile . <<'C26',undef);
uint8_t port @[none/default:0x02,bank15:0x42];
uint8_t feed @[default:0x38,bank15:0x78/none];
uint8_t wide @[none/default:0x0802,bank15:0x0842];
uint8_t old_write @[none/0x04];
uint8_t old_same @0x05;
uint8_t sink @[none/0x06];

bank14 bank15 void foo(void) { asm sta port; }
bank14 bank15 void both(void) {
   port := 0x37;
   asm {
      lda feed
      sta wide
      sta old_write
      sta old_same
   }
   sink := feed;
}
bank0 void main(void) { foo(); both(); }
C26
length($rom)==65536 or die 'incorrect X07 image size';
for my $bank (14,15) {
   my $mirror=$bank==14 ? 0 : 0x40;
   my $window=substr($rom,$bank*4096,4096);
   index($window,pack('C*',0x85,0x02+$mirror,0x60))>=0
      or die "bank $bank foo did not use its zero-page write address";
   index($window,pack('C*',0xA9,0x37,0x85,0x02+$mirror,0xA5,0x38+$mirror,
       0x8D,0x02+$mirror,0x08,0x85,0x04,0x85,0x05,0xA5,0x38+$mirror,0x85,0x06,0x60))>=0
      or die "bank $bank did not preserve access direction and instruction widths";
}

build('unknown_bank',$profile . <<'C26',qr/bank-dependent binding names unknown bank 'missing'/);
uint8_t port @[none/default:0x02,missing:0x42];
bank0 void main(void) { port := 0; }
C26
build('overlap',$profile . <<'C26',qr/overlaps allocator-managed MEMORY region 'ram' write window/);
uint8_t port @[none/default:0x02,bank15:0x80];
bank0 void main(void) { port := 0; }
C26
build('mixed_width',$profile . <<'C26',qr/cannot mix zero-page and absolute addresses/);
uint8_t port @[none/default:0x02,bank15:0x0802];
bank0 void main(void) { port := 0; }
C26
build('pointer',$profile . <<'C26',qr/bank-dependent binding 'port'.*(?:pointer|direct access)/);
uint8_t port @[none/default:0x02,bank15:0x42];
writeonly uint8_t *p := &>port;
bank0 void main(void) { *p := 0; }
C26

my $other=File::Spec->catfile($out,'other.c26');
write_file($other,$profile . <<'C26');
uint8_t port @[none/default:2,bank15:66,bank14:2];
bank15 void in15(void) { asm sta port; }
C26
my $both=$profile . <<'C26';
uint8_t port @[none/default:0x02,bank14:0x02,bank15:0x42];
bank15 extern void in15(void);
bank0 void main(void) { in15(); }
C26
my $separate=build('separate',$both,undef,$other);
index(substr($separate,15*4096,4096),pack('C*',0x85,0x42,0x60))>=0
   or die 'separately compiled bank 15 did not use its declared override';
$both =~ s/bank15:0x42/bank15:0x43/;
build('abi_mismatch',$both,qr/ABI\/type fingerprint mismatch for global symbol 'port'/,$other);

print "bank-dependent absolute bindings use the source copy's bank\n";
