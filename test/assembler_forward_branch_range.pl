#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: forward branches through +127 stay short
# expectexit: 0

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);

sub write_file {
   my($path,$text)=@_;
   open(my $fh,'>:raw',$path) or die "write $path: $!\n";
   print {$fh} $text or die "write $path: $!\n";
   close($fh) or die "close $path: $!\n";
}

sub slurp {
   my($path)=@_;
   open(my $fh,'<:raw',$path) or return '';
   local $/; my $data=<$fh>; close($fh);
   return defined($data) ? $data : '';
}

sub run_capture {
   my(@cmd)=@_;
   my $err=gensym;
   my $pid=open3(my $in,my $out,$err,@cmd);
   close($in);
   local $/;
   my $stdout=<$out> // '';
   my $stderr=<$err> // '';
   waitpid($pid,0);
   return ($? >> 8,$? & 127,$stdout,$stderr);
}

my $repo=abs_path(shift @ARGV // die "usage: $0 REPO TMP\n");
my $tmp=shift @ARGV // die "usage: $0 REPO TMP\n";
@ARGV and die "usage: $0 REPO TMP\n";
make_path($tmp);
$tmp=abs_path($tmp) // die "resolve temp directory\n";

my $as=File::Spec->catfile($repo,'assembler','vcsc-as');

for my $distance (125,126,127) {
   for my $policy ('', '.same') {
      my $src=File::Spec->catfile($tmp,"forward$distance$policy.s26");
      my $hex=File::Spec->catfile($tmp,"forward$distance$policy.hex");
      write_file($src, "bne$policy target\n.repeat $distance\n   nop\n.endrepeat\ntarget:\n");
      my($rc,$sig,$out,$err)=run_capture($as,"--hex=$hex",$src);
      $rc==0 && !$sig or die "assembly failed for +$distance $policy\nstdout:\n$out\nstderr:\n$err";
      my $bytes='';
      for my $line (split /\n/, slurp($hex)) {
         next unless $line =~ /^:/;
         my $raw=pack('H*',substr($line,1));
         next unless ord(substr($raw,3,1))==0;
         $bytes.=substr($raw,4,ord(substr($raw,0,1)));
      }
      my($opcode,$operand)=unpack('C2',$bytes);
      $opcode==0xD0 or die sprintf("+%d %s: got opcode %02X, expected D0\n",$distance,$policy,$opcode);
      $operand==$distance or die sprintf("+%d %s: got displacement %02X\n",$distance,$policy,$operand);
   }
}

print "forward branches through +127 stay short\n";
