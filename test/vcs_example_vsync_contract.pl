#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: vcs_example_vsync_contract ok
# expectexit: 0

use strict;
use FindBin;use lib $FindBin::Bin;use ExampleAssembly qw(assembly_legacy_view);
use warnings;
use Cwd qw(abs_path);
use File::Find qw(find);
use File::Path qw(make_path);
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);

sub usage { die "usage: $0 REPO TMP\n"; }
sub slurp_fh { my($fh)=@_; local $/; my $d=<$fh>; return defined($d)?$d:''; }
sub capture {
   my(@cmd)=@_; my $err=gensym; my $pid=open3(my $in,my $out,$err,@cmd); close($in);
   my $so=slurp_fh($out); my $se=slurp_fh($err); waitpid($pid,0);
   return ($? >> 8,$? & 127,$so,$se);
}
sub read_file {
   my($p)=@_; open(my $f,'<:raw',$p) or die "read $p: $!\n";
   local $/; my $d=<$f>; close($f); return defined($d)?$d:'';
}
sub without_usage { my($s)=@_; $s =~ s/\AMEMORY USAGE\n(?:  [^\n]+\n)+//; return $s; }
sub scheduler_tokens {
   my($source)=@_;
   $source=assembly_legacy_view($source);
   my$out='';
   while($source =~ m{//[^\n]*|/\*.*?\*/|("(?:\\.|[^"\\])*")|(\S)}gs){
      $out.=defined($1)?$1:defined($2)?$2:'';
   }
   return$out;
}

my $repo=shift @ARGV // usage(); my $tmp=shift @ARGV // usage(); usage() if @ARGV;
$repo=abs_path($repo) // die "resolve repo\n"; make_path($tmp); $tmp=abs_path($tmp) // die "resolve tmp\n";
my $examples=File::Spec->catdir($repo,'examples');
my @direct;
find({no_chdir=>1,wanted=>sub {
   return unless -f $_ && /\.(?:c26|s26)\z/;
   my $p=$File::Find::name;
    # Audit the BEF guard's source below, not its generated bank replicas.
   return if $p =~ m{/bankswitching/bef/\.bef-build/};
   my $t=read_file($p);
   # Catch source assignments and hand-written assembly stores to VSYNC ($00).
   # Deliberately ignore indexed $00,x/$00,y clear loops: those are bulk TIA
   # initialization, not frame generators.
   if ($t =~ /\bVSYNC\s*:=/ ||
       $t =~ /\bst[axy](?:\.[A-Za-z]+)?\s+(?:VSYNC|\$00)\b(?!\s*,)/i) {
      push @direct,File::Spec->abs2rel($p,$repo);
   }
}},$examples);
@direct=sort @direct;
my $blank_screen='examples/01_basics/blank_screen/blank_screen.c26';
my @c26_frame_owners=(
   'examples/01_basics/blank_noasm/blank_noasm.c26',
   'examples/01_basics/ode_to_joy/ode_to_joy.c26',
);
my $joystick='examples/03_controllers/joystick/joystick.c26';
my $diagnostic='examples/07_diagnostics/field_diagnostic/vcsc_diagnostic.c26';
my $chess_frame='examples/06_games/chess/frame.c26';
my $bef_guard='examples/07_diagnostics/bankswitching/bef/guard_kernel.s26';
my $threeeplus_frame='examples/07_diagnostics/bankswitching/3e+/3eplus_diagnostic.c26';
my @expected=($blank_screen,@c26_frame_owners,$diagnostic,$chess_frame,$bef_guard,$threeeplus_frame);
join("\n",@direct) eq join("\n",sort @expected)
     or die "direct example VSYNC writers changed:\n".join("\n",@direct)."\n";

# The mapper-mismatch renderer cannot call the normal frame helpers: it runs
# before a cartridge bank has been trusted. Stella checks the fallback raster
# separately; here pin its two direct writes and three-WSYNC wait.
{
   my $guard=read_file("$repo/$bef_guard");
   my @writes=($guard =~ /^\s*sta\s+VSYNC\s*$/mg);
   @writes==2 &&
      $guard =~ /^guard_frame:\s*lda #2\s+sta VBLANK\s+sta VSYNC\s+ldx #3\s+jsr guard_wait\s+lda #0\s+sta VSYNC\b/m &&
      $guard =~ /^guard_wait:\s*sta WSYNC\s+dex\s+bne\.same guard_wait\s+rts\b/m
      or die "$bef_guard lost its reset-only three-scanline VSYNC sequence\n";
}

# Chess needs the shared deadline helper pinned to fixed ROM. Its generated
# scheduler must otherwise remain the library scheduler, including load timing.
{
   my $shared=assembly_legacy_view(read_file("$repo/libraries/vcs/frame_ntsc.c26"));
   # Chess pins this helper directly rather than defining the library opt-in.
   $shared=~s/^#ifdef VCS_NTSC_DEADLINE_BANK\nVCS_NTSC_DEADLINE_BANK\n#endif\n//mg;
   $shared=~s/static void vcs_ntsc_finish_deadline/bank7 void vcs_ntsc_finish_deadline/g or die 'chess deadline pin';
   $shared=~s/WSYNC := ([02]);/asm lda #$1;WSYNC := \$A;/g;
   my $expected="// This file is covered under CC0-1.0. See examples/LICENSE.txt.\n".$shared;
   scheduler_tokens(read_file("$repo/$chess_frame")) eq scheduler_tokens($expected)
      or die 'chess scheduler differs from checked library derivation';
}

{
   my $rel=$blank_screen;
   my $asm=assembly_legacy_view(read_file(File::Spec->catfile($repo,split('/', $rel))));
   $asm =~ /asm lda #2;\s*asm sta WSYNC;\s*asm sta VSYNC;\s*asm lda #0;\s*asm sta WSYNC;\s*asm sta WSYNC;\s*asm sta WSYNC;\s*asm sta VSYNC;/s
      or die "$rel lost exact same-phase VSYNC stores\n";
}
for my $rel (@c26_frame_owners) {
   my $t=read_file(File::Spec->catfile($repo,split('/', $rel)));
   $t =~ /WSYNC\s*:=\s*\$A\s*;\s*VSYNC\s*:=\s*2\s*;\s*WSYNC\s*:=\s*\$A\s*;\s*WSYNC\s*:=\s*\$A\s*;\s*WSYNC\s*:=\s*\$A\s*;\s*VSYNC\s*:=\s*0\s*;/s
      or die "$rel lost exact same-phase VSYNC sequence\n";
}
{
   my $t=read_file(File::Spec->catfile($repo,split('/', $joystick)));
   $t =~ /\bvcs_ntsc_vsync\s*\(\s*\)/ && $t !~ /\bVSYNC\s*:=/
      or die "$joystick must delegate frame sync to vcs_ntsc_vsync()\n";
}
my $diag=read_file(File::Spec->catfile($repo,split('/', $diagnostic)));
my @diag_direct=($diag =~ /\bVSYNC\s*:=/g);
@diag_direct==1 && $diag =~ /\bVSYNC\s*:=\s*0\s*;/ &&
$diag =~ /vcs_ntsc_vsync\s*\(\s*\)/ &&
$diag =~ /vcs_pal_vsync\s*\(\s*\)/ &&
$diag =~ /vcs_secam_vsync\s*\(\s*\)/
   or die "$diagnostic must use shared per-standard VSYNC helpers; only its startup clear may write VSYNC directly\n";
for my $standard (qw(pal secam)) {
   my $root=File::Spec->catdir($examples,'05_video_standards');
   find({no_chdir=>1,wanted=>sub {
      return unless -f $_ && /\.c26\z/;
      my $path=$File::Find::name;
      return unless $path =~ m{[\\/]\Q$standard\E[\\/][^\\/]+\z};
      my $t=read_file($path);
      $t =~ /\bvcs_${standard}_vsync\s*\(\s*\)/
         or die "$path does not use vcs_${standard}_vsync()\n";
      my @helpers=($t =~ /\bvcs_(ntsc|pal|secam)_vsync\s*\(\s*\)/g);
      for my $helper (@helpers) {
         $helper eq $standard or die "$path mixes video-standard VSYNC helpers\n";
      }
   }},$root);
}

# Execute the lowest-level assembly example through the common timing harness,
# so its source-level exception is protected by a measured 228-cycle pulse
# and an actual 262-scanline assertion-to-assertion frame period.
my $driver=File::Spec->catfile($repo,qw(driver vcsc));
my $vcs=File::Spec->catdir($repo,qw(libraries vcs));
my $source=File::Spec->catfile($repo,split('/', $blank_screen));
my $bin=File::Spec->catfile($tmp,'blank_screen.bin');
my($rc,$sig,$out,$err)=capture($driver,'-I',$vcs,$source,'-o',$bin);
$rc==0 && !$sig or die "blank_screen build failed\n$out$err";
without_usage($out) eq '' && $err eq '' or die "blank_screen build wrote output\n$out$err";
my $mos=File::Spec->catdir($repo,qw(simulator mos6502));
my $mos_obj=File::Spec->catfile($mos,'mos6502.o');
my @mos_input=-f $mos_obj ? ($mos_obj) : (File::Spec->catfile($mos,'mos6502.cpp'));
my $hsrc=File::Spec->catfile($repo,qw(test vcs_frame_timing.cpp));
my $harness=File::Spec->catfile($tmp,'vcs_frame_timing_vsync_contract');
($rc,$sig,$out,$err)=capture('c++','-std=c++17','-O2','-DILLEGAL_OPCODES','-I',$mos,$hsrc,@mos_input,'-o',$harness);
$rc==0 && !$sig or die "timing harness build failed\n$out$err";
$out eq '' && $err eq '' or die "timing harness build wrote output\n$out$err";
($rc,$sig,$out,$err)=capture($harness,$bin,'45','--no-audio','--raw-lines','262');
$rc==0 && !$sig or die "blank_screen timing failed\n$out$err";
$out eq "vcs_frame_timing ok: 42 frames at 262 lines, 1 AUDV0 writes\n"
   or die "unexpected blank_screen timing output: $out";
$err eq '' or die "blank_screen timing stderr: $err";

print "vcs_example_vsync_contract ok\n";
