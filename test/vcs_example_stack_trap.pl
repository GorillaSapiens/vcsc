#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 3600
# expectstdout: vcs example stack trap ok
# expectexit: 0

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
use File::Spec;
use File::Basename qw(dirname basename);
use IPC::Open3;
use Symbol qw(gensym);
$| = 1;

sub slurp_fh { my($fh)=@_; local $/; return <$fh> // ''; }
my $cap_tmp;
sub run_capture {
   my(@cmd)=@_;
   my $dir = $cap_tmp || $ENV{TMPDIR} || '/tmp';
   my $outf = File::Spec->catfile($dir, "vcsc_stacktrap_out.$$");
   my $errf = File::Spec->catfile($dir, "vcsc_stacktrap_err.$$");
   my $pid = fork();
   die "fork: $!\n" if !defined $pid;
   if ($pid == 0) {
      open(STDOUT,'>',$outf) or die $!;
      open(STDERR,'>',$errf) or die $!;
      exec(@cmd) or exit(127);
   }
   waitpid($pid,0);
   my $so = -f $outf ? read_file($outf) : '';
   my $se = -f $errf ? read_file($errf) : '';
   unlink($outf,$errf);
   return ($? >> 8,$? & 127,$so,$se);
}
sub read_file {
   my($p)=@_; open(my $fh,'<',$p) or die "read $p: $!\n"; local $/;
   my $d=<$fh>; close($fh); return $d // '';
}

my $repo=abs_path(shift @ARGV // die "usage: $0 REPO TMP\n");
my $tmp=shift @ARGV // die "usage: $0 REPO TMP\n";
@ARGV and die "usage: $0 REPO TMP\n";
make_path($tmp); $tmp=abs_path($tmp) // die "resolve temp\n";
$cap_tmp = $tmp;

my $sim=File::Spec->catfile($repo,qw(simulator vcsc-sim));
-x $sim or die "missing simulator: $sim\n";

# Default: 1 second of 1.193182 MHz CPU time (override with VCSC_STACK_TRAP_CYCLES).
my $cycles = $ENV{VCSC_STACK_TRAP_CYCLES} ? int($ENV{VCSC_STACK_TRAP_CYCLES}) : 1193182;

my @makefiles;
{
   my @cmd=('find', File::Spec->catfile($repo,'examples'), '-name', 'Makefile', '-print');
   my($rc,$sig,$out,$err)=run_capture(@cmd);
   $rc==0 && !$sig or die "find makefiles failed rc=$rc sig=$sig\n$out\n$err";
   @makefiles = sort grep { length $_ } split(/\n/, $out);
}
@makefiles or die "no example Makefiles found\n";

my $tested=0;
for my $mf (@makefiles) {
   my $dir = dirname($mf);
   my @bins = sort glob(File::Spec->catfile($dir,'*.bin'));
   my $build = '';
   if (!@bins) {
      if ($ENV{VCSC_STACK_TRAP_SKIP_BUILD}) { print "stack-trap: skip (no bin) $dir\n"; next; }
      print "stack-trap: build $dir\n"; print STDERR "stack-trap: build $dir\n";
      my($rc,$sig,$out,$err)=run_capture('make', '-C', $dir, '-j4');
      $rc==0 && !$sig or die "build failed for $dir rc=$rc sig=$sig\n$out\n$err";
      $build = $out.$err;
      @bins = sort glob(File::Spec->catfile($dir,'*.bin'));
   } else {
      print "stack-trap: use $dir\n";
   }
   next if !@bins;
   # prefer main.bin, else first
   my $bin;
   for my $b (@bins) { if (basename($b) eq 'main.bin') { $bin=$b; last; } }
   $bin //= $bins[0];

   # determine hardware stack reservation from build output or map
   my $stack;
   for my $line (split(/\n/, $build)) {
      if ($line =~ /^\s*ram\s+used=.*?hardware-stack=(\d+)\s+bytes/i) { $stack = $1 + 0; last; }
   }
   if (!defined $stack) {
      for my $line (split(/\n/, $build)) {
         if ($line =~ /hardware-stack=(\d+)\s+bytes/) { $stack = $1 + 0; last; }
      }
   }
   if (!defined $stack) {
      my @maps = sort glob(File::Spec->catfile($dir,'*.map'));
      for my $m (@maps) {
         my $mt = read_file($m);
         for my $line (split(/\n/, $mt)) {
            if ($line =~ /^\s*ram\s+used=.*?hardware-stack=(\d+)\s+bytes/i) { $stack = $1 + 0; last; }
         }
         if (!defined $stack) {
            for my $line (split(/\n/, $mt)) {
               if ($line =~ /hardware-stack=(\d+)\s+bytes/) { $stack = $1 + 0; last; }
            }
         }
         last if defined $stack;
      }
   }
   defined $stack or die "could not determine hardware-stack for $dir\n$build";

   # trap writes below reserved stack top: stack page is $0100-$01FF, grows down.
   # reserve N bytes => allowed $0200-N .. $01FF. forbidden $0100 .. $01FF-N.
   my $forbid_end = 0x01FF - $stack;
   if ($forbid_end >= 0x0100) {
      my @maps = sort glob(File::Spec->catfile($dir,'*.map'));
      # prefer map matching bin basename
      my $binbase = basename($bin, '.bin');
      my $map;
      for my $m (@maps) { if (basename($m, '.map') eq $binbase) { $map=$m; last; } }
      $map //= $maps[0] if @maps;

      my @allow;
      if (defined $map && -f $map) {
         my $mt = read_file($map);
         while ($mt =~ /^\s+RAMACCESS\s+\$([0-9A-Fa-f]+)-\$([0-9A-Fa-f]+)/mg) {
            push @allow, [hex($1), hex($2)];
         }
      }
      my @ranges;
      my $start = 0x0100;
      for my $r (sort { $a->[0] <=> $b->[0] } @allow) {
         my ($a0,$a1)=@$r;
         next if $a1 < $start || $a0 > $forbid_end;
         $a0 = $start if $a0 < $start;
         $a1 = $forbid_end if $a1 > $forbid_end;
         if ($a0 > $start) { push @ranges, [$start, $a0-1]; }
         $start = $a1 + 1 if $a1 + 1 > $start;
         last if $start > $forbid_end;
      }
      push @ranges, [$start, $forbid_end] if $start <= $forbid_end;
      next if !@ranges;

      my @sim_args = ($sim, '--vcs-riot', '--max-cycles='.$cycles, '--random-inputs=1');
      for my $r (@ranges) { push @sim_args, sprintf('--trap-stack-push=0x%04X-0x%04X', $r->[0], $r->[1]); }
      push @sim_args, '--map='.$map if defined $map;
      push @sim_args, $bin;
      my($src,$ssig,$sout,$serr)=run_capture(@sim_args);
      if ($ssig != 0 || $src != 0) {
         my $range = join(',', map { sprintf('0x%04X-0x%04X', $_->[0], $_->[1]) } @ranges);
         die "stack trap/failure for $dir (bin=".basename($bin)." stack=$stack range=$range)\n".
             "cmd: ".join(' ',@sim_args)."\nrc=$src sig=$ssig\nstdout:\n$sout\nstderr:\n$serr\n";
      }
   }
   $tested++;
}

print "vcs example stack trap ok ($tested examples)\n";
