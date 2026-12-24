#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 900
# expectexit: 0
# Authoritative pinned-palette Stella raster certification for the 0..11 heart-score component.
# This is part of the normal e2e suite; Stella and Xvfb are required.

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
use File::Spec;
use IPC::Open3;
use POSIX qw(:sys_wait_h setpgid);
use Symbol qw(gensym);

sub slurp_fh { my($f)=@_; local $/; return <$f> // ''; }
sub capture { my(@c)=@_; my$e=gensym; my$p=open3(my$i,my$o,$e,@c); close$i; my$so=slurp_fh($o); my$se=slurp_fh($e); waitpid($p,0); return($?>>8,$?&127,$so,$se); }
sub ok { my($label,@c)=@_; my($r,$s,$o,$e)=capture(@c); $r==0&&!$s or die "$label failed rc=$r sig=$s\n@c\n$o$e"; return($o,$e); }
sub findexe { my($n)=@_; return abs_path($n) if $n=~m{/}&&-x$n; for(split(/:/,$ENV{PATH}//'')){my$p="$_/$n";return abs_path($p)if-x$p} return undef; }
my%children;
sub terminate { my($p)=@_; return unless$p && delete$children{$p}; kill 'TERM',-$p; for(1..20){my$d=waitpid($p,WNOHANG);return if$d==$p||$d==-1;select undef,undef,undef,.05} kill 'KILL',-$p;waitpid($p,0); }
END { local$?; terminate($_) for keys%children; }
sub spawn {
   my($log,@cmd)=@_; my$p=fork(); defined$p or die "fork: $!\n";
   if(!$p) { setpgid(0,0); open STDOUT,'>:raw',$log or die$!; open STDERR,'>&STDOUT' or die$!; exec@cmd; die$!; }
   eval { setpgid($p,$p) }; $children{$p}=1; return$p;
}

# The screenshot height is a viewport size, not the NTSC frame length.
# Check consecutive native FRAM records after Stella's startup transition.
sub check_frame_timing {
   my($dir,$last_frame)=@_;
   my@raw=glob("$dir/rawstream-*/capture.raw");
   @raw==1 or die "$dir: expected one RawStream capture\n";
   open(my$f,'<:raw',$raw[0]) or die "read $raw[0]: $!\n";
   my($last,$next)=(undef,4);
   while ($next<=$last_frame) {
      read($f,my$header,8)==8 or die "$dir: missing native frame $next\n";
      my($tag,$size)=unpack('a4V',$header);
      if($tag eq 'FRAM') {
         $size>=14 && read($f,my$data,14)==14 or die "$dir: short FRAM header\n";
         $size-=14;
         my($cycle,$frame,$lines)=unpack('Q<Vv',$data);
         if($frame>=4) {
            $frame==$next++ or die "$dir: nonconsecutive frame $frame\n";
            $lines==262 && (!defined($last) || $cycle-$last==262*76)
               or die "$dir: frame $frame has $lines lines; expected a 262-line NTSC period\n";
            $last=$cycle;
         }
      }
      seek($f,$size,1) or die "seek $raw[0]: $!\n";
   }
   close($f) or die "close $raw[0]: $!\n";
   unlink($raw[0]) or die "remove $raw[0]: $!\n";
}

@ARGV==2 or die "usage: $0 REPO TMP\n";
my $repo=abs_path($ARGV[0]) or die "resolve repo\n";
my $tmp=$ARGV[1]; make_path($tmp); $tmp=abs_path($tmp);
my $stella=findexe($ENV{VCSC_STELLA}||$ENV{STELLA}||'stella') or die "set STELLA or VCSC_STELLA\n";
require File::Spec->catfile($repo,qw(test stella_test_lib.pl));
my $xvfb=findexe($ENV{VCSC_XVFB}||$ENV{XVFB}||'Xvfb') or die "Xvfb required\n";
my $perl=findexe('perl') or die "perl required\n";
my $driver=File::Spec->catfile($repo,qw(driver vcsc));
my $vcs=File::Spec->catdir($repo,qw(libraries vcs));
my $source=File::Spec->catfile($repo,qw(test fixtures heart_score golden.c26));
my $line_source=File::Spec->catfile($repo,qw(test fixtures heart_score lines.c26));
my $keys=File::Spec->catfile($repo,qw(test stella_snapshot_keys.pl));
my $digest=File::Spec->catfile($repo,qw(test stella_png_rgb_digest.pl));
my @wanted_full=(
'320 x 228 21599a076ccc515c2df4ef77c98784b7b8e2b4043a2ab92041a42de96c35e6bb',
'320 x 228 ee5537469ccb0e4149dd05d0359f08cc8da61888a0d303f1c313ce27241adcfe',
'320 x 228 15782f2de260eb17711d49da75120d9629410ee40afee1188a04cf4357c07f10',
'320 x 228 e9d14567f703b5b1dc2f33a2d5997f5695ab28f87a16ed738082899f9fe49f96',
'320 x 228 07469e83ba9c661594ba63d3a7f2242003903cbe8354480e3c91f638b6455444',
'320 x 228 2a4e0e27e9b3bc730ff45c8cd56b6b0a3ab4b1a94a1bd1f50f1d39c7b2f7c5a4',
'320 x 228 0a13e77dbc47f5750c8b9c111bf044363681bbcc63092b8a65ad8de791cd182c',
'320 x 228 e3dd49b716d03070af2b7acbf96efa16957f30743d583fe3d8ff354cd148bfab',
'320 x 228 bec3dff2678675382f29882f697ddc04538dccf717e105440c503e9b575e12dd',
'320 x 228 978d02d6a58aa623192284bec8b2f3f2f813bcf96a4e571139c2fb03bcbc8a86',
'320 x 228 91c26aa0fefe89d09278ee0d539270f773a6dc376ce21b7e48021f34782dfa0a',
'320 x 228 08da3faaaf75ffab6081417a6da512eef933f6c7c232b8a49d63fbc7b329a5bf',
);
my @wanted_half=(
'320 x 228 389b6ae4a2a761720a0a0bfbc4ab8928852a23147e14bc7680bda133baa4ad99',
'320 x 228 ff8330ea94b743aaab20a6ab8294ccf862d99e642d630f1022a470f0aa0e2b75',
'320 x 228 b80d9b7b6a830b657fe7acc390165464eb721775bd900adc92e7b4a9bd6cd8ba',
'320 x 228 1076c6482e0d8e6e26f91efaafdbe49c1dd463cbf825c8da15266818b8fc3b84',
'320 x 228 2ee8777dcf9916505de4e5e1f606390f103810ea2e5db624afe9b1966c88189b',
'320 x 228 6132b7f8e5503d1e2ebf1062cb02fa6d6356e39e9b7f758fe24578c9947238a3',
'320 x 228 716e155c1209c9f22a6ddb6731569b04b714643ef3acd378e3b484ef1862362f',
'320 x 228 9663dd0307e513a7c74bd9a82b983a0b73e064797dad6e55cc0132d9b89a3770',
'320 x 228 d5fd479e8e60c7975b3356b3b2bb5b73f2df5a5ecc43d96835abf50b09e2ce0e',
'320 x 228 d77d4a99ef9a7bab79e2688678aa1407316b4f006df07adbd87d2c10ab7f612a',
'320 x 228 9746f89cec65029e457c9c26fd6794cbb93b790a1afd063d6899131aab165429',
'320 x 228 08da3faaaf75ffab6081417a6da512eef933f6c7c232b8a49d63fbc7b329a5bf',
);

my @wanted_lines=(
'320 x 228 6132b7f8e5503d1e2ebf1062cb02fa6d6356e39e9b7f758fe24578c9947238a3',
'320 x 228 337b1428afe70dcec4bf45ba45092a5c606281af58aaa7d5c7afa47b093b9977',
'320 x 228 0511db7046d21a956e8c7e3ee535615bdd76fc8f9eccb1d55c53277aa537ffcd',
'320 x 228 9703df34ecbe02463347a26ee01d10e5a2b3c5eb7f587c15dc1dae47095e3207',
'320 x 228 c4ea692ace2831c7dc02e0bcc44ec468d267135e419d7b47201b2f82b730e9d2',
'320 x 228 b02f73a358c06e2ece043c91db84d7061806f8edbec79e01733697ad279f58ef',
'320 x 228 b002d07d8c461973f1ed8e420f4c9b89886a248e5e6666d84f89c0c1ff76ac32',
'320 x 228 b7862b1502096dbd552a7c2dbf7c9f384195b7b5118f146cc2f0867d5dbe0737',
'320 x 228 bbfef98fd43dec2aa5da97c5655344c5f0356d0c0309a9ae3a71f9a9ab927c92',
'320 x 228 346f886f0ea84b70bad07db1730d0e84bb61db63026fdfad7d020db74f6d97ef',
'320 x 228 05fe8f15ac2b09a320168b831f166d130a00a1af48c36b3d7a1d2da02b2e6ad0',
'320 x 228 5edfd5208f8dba19421ce29592650ef18bfbf9546098118b0157a07effccffd5',
);

my($display)=vcsc_reserve_x_display(180,50);
my $d=":$display";
my $xpid=spawn("$tmp/xvfb.log",$xvfb,$d,'-ac','-screen','0','1024x768x24');
select undef,undef,undef,.2;
# Fail here, not later inside Stella, if the X server did not come up.
vcsc_xvfb_assert_ready($d,$xpid);
local $ENV{DISPLAY}=$d; local $ENV{XAUTHORITY}='/dev/null'; local $ENV{HOME}=$tmp; local $ENV{SDL_AUDIODRIVER}='dummy'; local $ENV{SDL_VIDEODRIVER}='x11';
my $snap=File::Spec->catdir($tmp,'snap'); my$user=File::Spec->catdir($tmp,'user'); make_path($snap,$user);

for my $half (0,1) {
   my $wanted=$half ? \@wanted_half : \@wanted_full;
   for my $score (0..11) {
      my $label=$half ? ($score == 11 ? "11+half(max)" : "$score.5") : "$score";
      my $rom=File::Spec->catfile($tmp,"heart_score_${score}_${half}.bin");
      ok("build heart score $label",$driver,'-I',$vcs,"-DHEART_SCORE=$score","-DHEART_HALF=$half",$source,'-o',$rom);
      unlink glob("$snap/*.png");
      my @cmd=($stella,vcsc_stella_palette_args($repo,$user),'-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0','-dev.bankrandom','0','-dev.ramrandom','0','-dev.cpurandom','0','-dev.tiarandom','0','-dev.hsrandom','0','-dev.tiadriven','0','-video','software','-turbo','1','-audio.enabled','0','-bs','4K',
         '-snapsavedir',$snap,'-snapname','rom','-sssingle','1','-ss1x','1',
         '-exitlauncher','0','-confirmexit','0','-userdir',$user,$rom);
       my $pid=spawn("$tmp/stella_${score}_${half}.log",@cmd);
      ok("snapshot heart score $label",$perl,$keys,'--fast');
      my @png=vcsc_stella_wait_snapshots("$snap/*.png",1);
      terminate($pid); @png==1 or die "Stella produced ".scalar(@png)." snapshots for score $label\n";
      my($actual,$ae)=ok("digest heart score $label",$perl,$digest,$png[0]);
      $ae eq '' or die $ae; chomp $actual;
      $actual eq $wanted->[$score] or die "heart score $label raster differs: actual=$actual wanted=$wanted->[$score]\n";
   }
}

# Compile-time-enabled marker certification. The heart state stays fixed at 5.5
# while the independent runtime marker count walks all twelve 0..11 prefixes.
# The hashes lock both marker lines, the six heart rows, and exact 8-pixel /
# 12-pixel-pitch alignment.
for my $lines (0..11) {
   my $rom=File::Spec->catfile($tmp,"heart_score_lines_${lines}.bin");
   ok("build heart line markers $lines",$driver,'-I',$vcs,"-DHEART_LINES=$lines",$line_source,'-o',$rom);
   unlink glob("$snap/*.png");
   my $line_user=File::Spec->catdir($tmp,"user_lines_${lines}"); make_path($line_user);
   my @cmd=($stella,vcsc_stella_palette_args($repo,$user),'-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0','-dev.bankrandom','0','-dev.ramrandom','0','-dev.cpurandom','0','-dev.tiarandom','0','-dev.hsrandom','0','-dev.tiadriven','0','-video','software','-turbo','1','-audio.enabled','0','-bs','4K',
      '-snapsavedir',$snap,'-snapname','rom','-sssingle','1','-ss1x','1',
      '-exitlauncher','0','-confirmexit','0','-userdir',$line_user,$rom);
    my $pid=spawn("$tmp/stella_lines_${lines}.log",@cmd);
   ok("snapshot heart line markers $lines",$perl,$keys,'--fast');
   my @png=vcsc_stella_wait_snapshots("$snap/*.png",1);
   terminate($pid); @png==1 or die "Stella produced ".scalar(@png)." snapshots for line markers $lines\n";
   my($actual,$ae)=ok("digest heart line markers $lines",$perl,$digest,$png[0]);
   $ae eq '' or die $ae; chomp $actual;
   $actual eq $wanted_lines[$lines]
      or die "heart line markers $lines raster differs: actual=$actual wanted=$wanted_lines[$lines]\n";
}

# Composition certification: a private ROM displays all six reviewed states in
# emulated-frame order, without joystick input or host-time startup holds. The
# public interactive controls are executed separately by vcs_heart_score_controls.pl.
# Above-order digests include the corrected cycle-3 gameplay handoff. Separate
# spatial and CPU phase oracles prevent blessing misplaced sprites as goldens.
my %demo_wanted=(
   above=>{
      neutral=>'320 x 228 1b25bf80650ac536e06df6950117e3fa304c3796491d0d39e6621d304fda6924',
      score_up=>'320 x 228 52b704e522293e81b30b2a8ddd649835315cbc019b37a2cfff72c387a071a146',
      score_down=>'320 x 228 fc2b53adaa395d13d0c177f442fdf534c7c3f7cb06822cc4f3f2e7a09fe30aa2',
      lines_down=>'320 x 228 e9a715099741be125d419b183607d7204876db853521672dd6c016770794fd76',
      lines_up=>'320 x 228 fd8584dcff41d0f6b3836b67517b1f30d9e870258a17f20dfae3b0c05f00f4e4',
      move_right=>'320 x 228 6d8c367d57424ad379ff6d5a5ea4de998f76f81f3907b3b09a0a6924b47c37f6',
   },
   below=>{
      neutral=>'320 x 228 073feb0f8d9b49257d9eea865245ad98f37b8778f56642247c14929de970fdf8',
      score_up=>'320 x 228 33e72da7c9c205d5177f7ae8ba58881f615c2337a09a5f1f0d9a8571f51b02cc',
      score_down=>'320 x 228 4c251f2c0905aadc5c794fc1ce3ae06e54c07d39ef92d6d41578214cce55916c',
      lines_down=>'320 x 228 b4f51cbd9a0d08ad43f9935c08ad367a21dd45baf9315176d82b7cec7c4729b0',
      lines_up=>'320 x 228 fdba9b6af921ffacc299f415810b877f8060f9842e047fd58e6702f85102e148',
      move_right=>'320 x 228 ed712785731ea2c8d06f5af59a1b586d2962d22ca563639afae874bd474342b9',
   },
);
my @demo_states=qw(neutral score_up score_down lines_down lines_up move_right);
# Six sixteen-frame slots repeat every96 frames. Sample the middle of each
# slot in two complete cycles, after display autodetection. Selection always
# refers to the recorded FRAM identity, never stream position or host time.
my @demo_frames=map { my$cycle=$_; map {200+$cycle*96+$_*16} 0..5 } 0..1;
my $sequence_source=File::Spec->catfile($repo,qw(test fixtures heart_score composition_sequence.c26));
for my $kind (qw(above below)) {
   local $ENV{VCSC_KEEP_RAWSTREAM}=1;
   my $rom=File::Spec->catfile($tmp,"heart_score_${kind}_sequence.bin");
   ok("build heart score $kind sequence",$driver,'-I',$vcs,
      '-DHEART_COMPOSITION_BELOW='.($kind eq 'below'?1:0),$sequence_source,'-o',$rom);
   -s $rom==4096 or die "heart score $kind composition is not a 4K ROM\n";
   my $demo_user=File::Spec->catdir($tmp,"user_${kind}_sequence");
   my $demo_snap=File::Spec->catdir($tmp,"snap_${kind}_sequence"); make_path($demo_user,$demo_snap);
   my @cmd=(vcsc_stella_capture_launcher($repo,$stella),vcsc_stella_palette_args($repo,$demo_user),'-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0','-dev.bankrandom','0','-dev.ramrandom','0','-dev.cpurandom','0','-dev.tiarandom','0','-dev.hsrandom','0','-dev.tiadriven','0','-video','software','-turbo','1','-audio.enabled','0','-bs','4K',
      '--capture-frames',join(',',@demo_frames),'--capture-dir',$demo_snap,
      '-exitlauncher','0','-confirmexit','0','-userdir',$demo_user,$rom);
   my $pid=spawn("$tmp/stella_${kind}_sequence.log",@cmd);
   my @png=vcsc_stella_wait_snapshots("$demo_snap/*.png",scalar@demo_frames);
   terminate($pid); @png==@demo_frames or die "missing heart score $kind sequence frames\n";
   check_frame_timing($demo_snap,$demo_frames[-1]);
   for my$i(0..$#demo_frames) {
      my$frame=$demo_frames[$i]; my$label=$demo_states[$i%6];
      my$path=File::Spec->catfile($demo_snap,sprintf('frame_%08d.png',$frame));
      -f$path or die "missing selected frame$frame\n";
      my($actual,$ae)=ok("digest heart score $kind $label frame$frame",$perl,$digest,'--stella-raster',$path);
      $ae eq '' or die $ae; chomp$actual;
      $actual eq $demo_wanted{$kind}{$label}
         or die "heart score $kind $label frame$frame raster differs: actual=$actual wanted=$demo_wanted{$kind}{$label}\n";
   }
}

# The bottom composition specifically certifies the low-count states that depend
# on singleton P0/P1 geometry.  A preceding player renderer is allowed to leave
# arbitrary horizontal player state; score_draw() must re-establish its own
# footprint.  Mask everything except the six score rows so unrelated scene
# pixels cannot make a bad heart placement look valid.
my @below_low=(
   [0,1,'0.5','320 x 228 0a2f524431c634ccb4af0aa6b27cd1d97913f8d98c979291fe96dee0fcedd9c4'],
   [1,0,'1.0','320 x 228 ee0fc63e9b99fe4f3f5b514c0900585047f04354bb17ea7805b2d6d69c6a8252'],
   [1,1,'1.5','320 x 228 ab706c767ba8c11d2e92b26a4f4e592afe9b36ef53812089df1795bdf4c67904'],
   [2,0,'2.0','320 x 228 85e29f6f44708c4ea87e1de3716cfd180b7d1828dd9a43695a3746590fe49435'],
   [2,1,'2.5','320 x 228 1632b26a264bc83ccb06a3f2e19f1bb40fbddc0edb76dd6bb6a6d854b21f6a7d'],
   [3,0,'3.0','320 x 228 3c5f3543cafcd697abe6ad591c8232a078e32ae9ac49b82f2cb23160752ab014'],
);
my $below_source=File::Spec->catfile($repo,qw(examples 04_renderers player_color score_below heart),'heart_score_below_interactive.c26');
for my $case (@below_low) {
   my($score,$half,$label,$wanted)=@$case;
   my $rom=File::Spec->catfile($tmp,"heart_score_below_low_${score}_${half}.bin");
   ok("build bottom composition $label",$driver,'-I',$vcs,
      "-DHEART_SCORE_INITIAL_SCORE=$score","-DHEART_SCORE_INITIAL_HALF=$half",
      $below_source,'-o',$rom);
   unlink glob("$snap/*.png");
   my $low_user=File::Spec->catdir($tmp,"user_below_low_${score}_${half}"); make_path($low_user);
   my @cmd=($stella,vcsc_stella_palette_args($repo,$user),'-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0','-dev.bankrandom','0','-dev.ramrandom','0','-dev.cpurandom','0','-dev.tiarandom','0','-dev.hsrandom','0','-dev.tiadriven','0','-video','software','-turbo','1','-audio.enabled','0','-bs','4K',
      '-snapsavedir',$snap,'-snapname','rom','-sssingle','1','-ss1x','1',
      '-exitlauncher','0','-confirmexit','0','-userdir',$low_user,$rom);
    my $pid=spawn("$tmp/stella_below_low_${score}_${half}.log",@cmd);
   ok("snapshot bottom composition $label",$perl,$keys,'--fast');
   my @png=vcsc_stella_wait_snapshots("$snap/*.png",1);
   terminate($pid); @png==1 or die "Stella produced ".scalar(@png)." snapshots for bottom composition $label\n";
   my($actual,$ae)=ok("digest bottom composition $label",$perl,$digest,
      '--mask-rows','0-197','--mask-rows','204-227',$png[0]);
   $ae eq '' or die $ae; chomp $actual;
   $actual eq $wanted
      or die "bottom composition $label heart rows differ: actual=$actual wanted=$wanted\n";
}

# Certify the shipped ROMs too. The automatic example gets a complete sweep
# through its 23 states; the two interactive ROMs run at their default inputs.
for my$demo (
   ['meter',720,'02_components/heart_score/heart_score.c26'],
   ['above',60,'04_renderers/player_color/score_above/heart/heart_score_above_interactive.c26'],
   ['below',60,'04_renderers/player_color/score_below/heart/heart_score_below_interactive.c26'],
) {
   my($label,$frame,$source)=@$demo;
   my$dir=File::Spec->catdir($tmp,"public_$label"); make_path($dir);
   my$rom=File::Spec->catfile($dir,'heart.bin');
   ok("build public heart score $label",$driver,'-I',$vcs,File::Spec->catfile($repo,'examples',$source),'-o',$rom);
   local $ENV{VCSC_KEEP_RAWSTREAM}=1;
   ok("capture public heart score $label",vcsc_stella_capture_launcher($repo,$stella),vcsc_stella_palette_args($repo,"$dir/user"),
      '-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0',
      '-dev.bankrandom','0','-dev.ramrandom','0','-dev.cpurandom','0','-dev.tiarandom','0','-dev.hsrandom','0','-dev.tiadriven','0',
      '-video','software','-turbo','1','-audio.enabled','0','-bs','4K',
      '--capture-frames',$frame,'--capture-dir',$dir,'-exitlauncher','0','-confirmexit','0','-userdir',"$dir/user",$rom);
   check_frame_timing($dir,$frame);
}

terminate($xpid);
print "vcs_heart_score_stella ok\n";
