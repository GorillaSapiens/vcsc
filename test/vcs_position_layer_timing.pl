#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectexit: 0
use strict;
use warnings;
use Cwd qw(abs_path);

my($repo,$tmp)=@ARGV;
$repo=abs_path($repo);
$tmp=abs_path($tmp);
require "$repo/test/stella_test_lib.pl";

sub find_executable {
   my($name)=@_;
   return abs_path($name) if -x $name;
   for my$dir (split /:/,$ENV{PATH}//'') {
      return abs_path("$dir/$name") if -x "$dir/$name";
   }
   die "missing $name\n";
}

my$rom="$tmp/position.bin";
system("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",'-o',$rom,"$repo/test/fixtures/position_layer_timing.c26")==0
   or die "build position probe\n";
my$stella=find_executable($ENV{VCSC_STELLA}||$ENV{STELLA}||'stella');
my$xvfb=find_executable($ENV{VCSC_XVFB}||$ENV{XVFB}||'Xvfb');
my(undef,$display)=vcsc_reserve_x_display(730,30);
my$pid=fork(); defined($pid) or die "fork Xvfb: $!\n";
if (!$pid) {
   open(STDOUT,'>:raw',"$tmp/xvfb.log") or die "open Xvfb log: $!\n";
   open(STDERR,'>&STDOUT') or die "redirect Xvfb errors: $!\n";
   exec($xvfb,$display,'-ac','-screen','0','1024x768x24');
   die "exec Xvfb: $!\n";
}
vcsc_xvfb_assert_ready($display,$pid);
local$ENV{DISPLAY}=$display;
local$ENV{SDL_VIDEODRIVER}='x11';
local$ENV{SDL_AUDIODRIVER}='dummy';
local$ENV{VCSC_KEEP_RAWSTREAM}=1;

# Advance all five positions through 0..127 once per frame. Check more than
# one full sweep after startup so the rightmost positions cannot be skipped.
system(vcsc_stella_capture_launcher($repo,$stella),vcsc_stella_palette_args($repo,"$tmp/user"),
   '-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0','-dev.bankrandom','0','-dev.ramrandom','0',
   '-dev.cpurandom','0','-dev.tiarandom','0','-dev.hsrandom','0','-dev.tiadriven','0','-video','software',
   '-turbo','1','-audio.enabled','0','-bs','4K','--capture-frames',140,'--capture-dir',"$tmp/capture",$rom)==0
   or die "capture position probe\n";
vcsc_stella_check_frame_period("$tmp/capture",4,140,262);
print "position layer: all legal X positions maintain 262 scanlines\n";
