#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: hidden branch refuses the Y-restore shortcut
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

my $driver=File::Spec->catfile($repo,'driver','vcsc');
my $vcs=File::Spec->catdir($repo,'libraries','vcs');
my $src=File::Spec->catfile($tmp,'hidden_branch.c26');
my $mapfile=File::Spec->catfile($tmp,'hidden_branch.map');
my $bin=File::Spec->catfile($tmp,'hidden_branch.bin');

write_file($src, <<'C26');
instantiate "3E/mapper.c26" as mapper (VCS_3E_BANKS:=4)
bank3 void ysel(void) {
   asm {
      sty $3f
   }
}
bank0 void hidden_y_probe(void) {
   asm {
      ldy #1
      lda #0
      beq @hid
      .byte $2c
      @hid:
      .byte $f0,$02
      ldy #0
      jsr ysel
      .banktarget ysel
      beq @done
      @done:
   }
}
bank3 void popper(void) {
   asm {
      pla
      pla
      lda #1
      sta $3f
   }
}
bank0 void stack_probe(void) {
   asm {
      jsr popper
      .banktarget popper
      rts
   }
}
bank3 void main(void) {}
C26

my($rc,$sig,$out,$err)=run_capture($driver,'-I',$vcs,'-Map',$mapfile,$src,'-o',$bin);
$rc==0 && !$sig or die "build failed\nstdout:\n$out\nstderr:\n$err";
my $map=slurp($mapfile);
$map =~ /CODE\.bank0\.__vcsc_function\$hidden_y_probe\s+load=\$[0-9A-Fa-f]+\s+size=\$0014\b/
   or die "hidden-branch Y restore was relaxed\n";
$map =~ /CODE\.bank0\.__vcsc_function\$stack_probe\s+load=\$[0-9A-Fa-f]+\s+size=\$0008\b/
   or die "stack-manipulating callee was relaxed\n";

print "hidden branch refuses the Y-restore shortcut\n";
