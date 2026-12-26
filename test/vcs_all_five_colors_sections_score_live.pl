#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 300
# expectstdout: combined live score RGB ok
# expectexit: 0
# Frozen application driver, independently rendered by the ordinary gameplay
# component. The complementary frozen moving/straddle gates also check score
# pointer preparation against the independent ordinary score implementation.
use strict;
use warnings;
use Cwd qw(abs_path);
use File::Path qw(make_path);
use IPC::Open3;
use Symbol qw(gensym);
my($repo,$tmp,$mutation)=@ARGV;
my%allowed=map{$_=>1}qw(late_tail independent independent_bad_handoff prefix prefix_bad_palette later later_bad_feed later_bad_handoff boundary boundary_bad_mask boundary_bad_palette row1 row1_bad_palette row1_bad_feed row1_bad_handoff row24 row24_bad_palette row24_bad_feed row24_bad_ball row24_bad_font row24_bad_handoff row26 row26_bad_palette row26_bad_prime row26_bad_fold row26_bad_animation row26_bad_font row26_bad_handoff);
defined($mutation)&&!$allowed{$mutation} and die 'unknown live mode';
my$prefix=defined($mutation)&&$mutation=~/^prefix/;
my$row26=defined($mutation)&&$mutation=~/^row26/;
my$row24=$row26||(defined($mutation)&&$mutation=~/^row24/);
my$row1=$row24||(defined($mutation)&&$mutation=~/^row1/);
my$boundary=$row1||(defined($mutation)&&$mutation=~/^boundary/);
my$later=$boundary||(defined($mutation)&&$mutation=~/^later/);
my@prefix_heights=$row26?(4,12,2,2,2,2,2,150):$row24?(4,10,2,2,2,2,2,152):$row1?(4,8,2,2,2,2,2,154):$boundary?(2,2,2,2,2,6,2,158):$later?(2,2,2,2,2,2,6,158):(4,0,2,0,4,0,0,166);
my$independent=$prefix||$later||(defined($mutation)&&$mutation=~/^independent/);
my$driver_file=$row26?'row1_26':$row24?'row1_24':$row1?'row1_interactive':$boundary?'boundary':$later?'later':$independent?'independent':'interactive';
sub slurp {open(my$f,'<',$_[0])or die$!;local$/;return<$f>;}
sub save {open(my$f,'>',$_[0])or die$!;print{$f}$_[1];close$f or die$!;}
sub run {my$e=gensym;my$p=open3(my$i,my$o,$e,@_);close$i;local$/;my$o2=<$o>//'';my$e2=<$e>//'';waitpid($p,0);$?==0 or die "@_ failed\n$o2$e2";}
require "$repo/test/stella_test_lib.pl";
sub findexe {my$n=shift;return abs_path($n)if-x$n;for(split/:/,$ENV{PATH}//''){return abs_path("$_/$n")if-x"$_/$n";}die"required executable $n";}
my$stella=findexe($ENV{VCSC_STELLA}||$ENV{STELLA}||'stella');
my$xvfb=findexe($ENV{VCSC_XVFB}||$ENV{XVFB}||'Xvfb');
my$helpers=slurp("$repo/test/stella_png_sequence.pl");$helpers=~s/\n\@ARGV>=2.*\z//s or die 'PNG boundary';eval$helpers;die$@if$@;
my%children;
sub terminate {my$p=shift;kill'TERM',$p;waitpid($p,0);delete$children{$p};}
END {local$?;terminate($_)for keys%children;}
my(undef,$display)=vcsc_reserve_x_display(250,40);
my$xp=fork();defined$xp or die$!;
if(!$xp){open(STDOUT,'>',"$tmp/xvfb.log");open(STDERR,'>&STDOUT');exec($xvfb,$display,'-ac','-screen','0','1024x768x24');die$!;}
$children{$xp}=1;vcsc_xvfb_assert_ready($display,$xp);
local$ENV{DISPLAY}=$display;local$ENV{XAUTHORITY}='/dev/null';local$ENV{SDL_AUDIODRIVER}='dummy';
sub capture {
   my($name,$source)=@_;save("$tmp/$name.c26",$source);
   run("$repo/driver/vcsc",'-I',"$repo/libraries/vcs","$tmp/$name.c26",'-o',"$tmp/$name.bin");
   my$snap="$tmp/snap_$name";my$user="$tmp/user_$name";make_path($snap,$user);
   my$p=fork();defined$p or die$!;
   if(!$p){open(STDOUT,'>',"$tmp/$name.log");open(STDERR,'>&STDOUT');
       exec(vcsc_stella_capture_launcher($repo,$stella),vcsc_stella_palette_args($repo,$user),
         '-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0',
         '-dev.bankrandom','0','-dev.ramrandom','0','-dev.cpurandom','0','-dev.tiarandom','0',
         '-dev.hsrandom','0','-dev.tiadriven','0','-video','software','-turbo','1','-audio.enabled','0',
          '-bs','F8','--capture-frames','200-201','--capture-dir',$snap,
         '-exitlauncher','0','-confirmexit','0','-userdir',$user,"$tmp/$name.bin");die$!;
   }
   $children{$p}=1;my@png=vcsc_stella_wait_snapshots("$snap/*.png",2);
   select undef,undef,undef,.025;terminate($p);@png==2 or die 'missing live snapshots';
   my%frames;for(@png){/_([0-9]{8,10})\.png$/ or die 'RawStream PNG name';$frames{0+$1}=[decode_stella_rgb($_)];}return\%frames;
}
for my$order(qw(above below)){
   next if defined($mutation)&&$mutation ne 'independent'&&!$prefix&&!$later&&$order eq 'above';
   next if defined($mutation)&&$mutation eq 'later_bad_handoff'&&$order eq 'above';
   my$s=slurp("$repo/test/fixtures/all_five_colors_sections_score/$driver_file.c26");
    $s=~s!"component.c26"!"$repo/test/fixtures/all_five_colors_sections_score/component.c26"!g;
    $s=~s!"row1_interactive_component.c26"!"$repo/test/fixtures/all_five_colors_sections_score/row1_interactive_component.c26"!g if$row1;
    $s=~s!"row1_24_component.c26"!"$repo/test/fixtures/all_five_colors_sections_score/row1_24_component.c26"!g if$row24;
    $s=~s!"row1_26_component.c26"!"$repo/test/fixtures/all_five_colors_sections_score/row1_26_component.c26"!g if$row26;
   if($later){
      $s=~s!"later_component.c26"!"$repo/test/fixtures/all_five_colors_sections_score/later_component.c26"!g;
      $s=~s!"boundary_component.c26"!"$repo/test/fixtures/all_five_colors_sections_score/boundary_component.c26"!g if$boundary;
      # Put M0 across row1's seam and M1 on row2: the staged row2 refill
      # must not pass a wrong-Ball-mask mutation as a blank-to-blank match.
       my($m0,$m1)=$row24?(13,18):$row1?(11,18):$boundary?(18,10):(8,18);
      $s=~s/game_missile0_y := 34;/game_missile0_y := $m0;/ or die 'late M0 pose';
       $s=~s/game_missile1_y := 62;/game_missile1_y := $m1;/ or die 'late M1 pose';
       $s=~s/game_ball_y := 48;/game_ball_y := 18;/ or die 'row24 boundary Ball pose' if$row24;
   }
   if($prefix){
      $s=~s!/component.c26"!/prefix_component.c26"!g;
      my$args=join(',',map{'section'.($_+1).'_lines:='.$prefix_heights[$_]}0..7);
      $s=~s/score_below:=0/$args/g;
   }
   # All eight sections have independent palettes, not four repeated aliases.
   $s=~s/(as game \([^)]*)\)/$1,section5_colupf:=0x6e,section5_colubk:=0x12,section6_colupf:=0xce,section6_colubk:=0x72,section7_colupf:=0xde,section7_colubk:=0x92,section8_colupf:=0xfe,section8_colubk:=0xb2)/g;
   $s='alias SCORE_BELOW '.($order eq 'below'?1:0)."\n".$s;
   my$gold_source=$s;
    if($row26&&$mutation ne 'row26'){
       if($mutation eq 'row26_bad_handoff'){
          $s=~s/([ \t]*asm jmp \@score_entry;)/        asm bit.z \$00;\n$1/ or die 'row26 handoff mutation';
       }elsif($mutation eq 'row26_bad_font'){
          $s=~s/   asm lda #<score_font;\n   asm sta.z score_pointers \+ 7;\n\}/}/ or die 'row26 font-cache mutation';
       }elsif($mutation eq 'row26_bad_animation'){
          $s=~s/(   \/\/ Both components have returned;.*?)asm lda #<animations;/${1}asm lda #<{animations + 8};/s or die 'row26 animation-cache mutation';
       }else{
          my$c=slurp("$repo/test/fixtures/all_five_colors_sections_score/row1_26_component.c26");
          if($mutation eq 'row26_bad_palette'){
             $c=~s/TEMPLATE_PF_AT\(26\)/TEMPLATE_PF_AT(24)/ or die 'row26 palette mutation';
          }elsif($mutation eq 'row26_bad_prime'){
             $c=~s/asm lda.a TEMPLATE_prepare_playfield \+ 8;/asm lda.a TEMPLATE_prepare_playfield + 12;/ or die 'row26 next-row prime mutation';
          }else{
             $c=~s/TEMPLATE_pf1_absolute := TEMPLATE_playfield\[0\];/TEMPLATE_pf1_absolute := TEMPLATE_playfield[0] ^ 0xff;/ or die 'row26 folded row0 mutation';
          }
          save("$tmp/wrong_row26.c26",$c);
          $s=~s!"$repo/test/fixtures/all_five_colors_sections_score/row1_26_component.c26"!"$tmp/wrong_row26.c26"!g;
       }
    }
    if($row24&&!$row26&&$mutation ne 'row24'){
       if($mutation eq 'row24_bad_handoff'){
          $s=~s/([ \t]*asm jmp \@score_entry;)/        asm bit.z \$00;\n$1/ or die 'row24 handoff mutation';
       }elsif($mutation eq 'row24_bad_font'){
          $s=~s/   asm lda #<score_font;\n   asm sta.z score_pointers \+ 7;\n\}/}/ or die 'row24 font-cache mutation';
       }else{
          my$c=slurp("$repo/test/fixtures/all_five_colors_sections_score/row1_24_component.c26");
          if($mutation eq 'row24_bad_palette'){
             $c=~s/TEMPLATE_PF_AT\(24\)/TEMPLATE_PF_AT(22)/ or die 'row24 live palette mutation';
          }elsif($mutation eq 'row24_bad_ball'){
             $c=~s/(\@TEMPLATE_A_c_boundary:;.*?)asm lda.zx TEMPLATE_object_masks \+ 4,x;/${1}asm lda.zx TEMPLATE_object_masks + 5,x;/s or die 'row24 live Ball mutation';
          }else{
             $c=~s/(\@TEMPLATE_A_c_u5:;.*?)asm lda.ax TEMPLATE_playfield \+ 4,x;/${1}asm lda.ax TEMPLATE_playfield + 5,x;/s or die 'row24 live PF prefetch mutation';
          }
          save("$tmp/wrong_row24.c26",$c);
          $s=~s!"$repo/test/fixtures/all_five_colors_sections_score/row1_24_component.c26"!"$tmp/wrong_row24.c26"!g;
       }
    }
    if($row1&&!$row24&&$mutation ne 'row1'){
       if($mutation eq 'row1_bad_handoff'){
          $s=~s/([ \t]*asm jmp \@score_entry;)/        asm bit.z \$00;\n$1/ or die 'row1 handoff mutation';
       }else{
          my$c=slurp("$repo/test/fixtures/all_five_colors_sections_score/row1_interactive_component.c26");
          if($mutation eq 'row1_bad_palette'){
             $c=~s/TEMPLATE_PF_AT\(20\)/TEMPLATE_PF_AT(18)/ or die 'row1 live palette mutation';
          }else{
             $c=~s/asm lda.z TEMPLATE_object_masks \+ 9;/asm lda.z TEMPLATE_object_masks + 8;/ or die 'row1 live refill mutation';
          }
          save("$tmp/wrong_row1.c26",$c);
          $s=~s!"$repo/test/fixtures/all_five_colors_sections_score/row1_interactive_component.c26"!"$tmp/wrong_row1.c26"!g;
       }
    }
    if($boundary&&!$row1&&$mutation ne 'boundary'){
      my$c=slurp("$repo/test/fixtures/all_five_colors_sections_score/boundary_component.c26");
      if($mutation eq 'boundary_bad_mask'){
         $c=~s/asm ldx.z TEMPLATE_row_cache \+ 5;/asm ldx.z TEMPLATE_row_cache + 4;/ or die 'boundary M1 mutation';
      }else{
         $c=~s/COLUPF := TEMPLATE_PF_AT\(16\);/COLUPF := TEMPLATE_PF_AT(14);/ or die 'boundary palette mutation';
      }
      save("$tmp/wrong_boundary.c26",$c);
      $s=~s!"$repo/test/fixtures/all_five_colors_sections_score/boundary_component.c26"!"$tmp/wrong_boundary.c26"!g;
   }
   if(defined($mutation)&&$mutation eq 'later_bad_feed'){
      my$c=slurp("$repo/test/fixtures/all_five_colors_sections_score/later_component.c26");
      $c=~s/asm lda.z TEMPLATE_object_masks \+ 9;/asm lda.z TEMPLATE_object_masks + 8;/ or die 'later refill mutation';
      save("$tmp/wrong_refill.c26",$c);
      $s=~s!"$repo/test/fixtures/all_five_colors_sections_score/later_component.c26"!"$tmp/wrong_refill.c26"!g;
   }
   if(defined($mutation)&&$mutation eq 'later_bad_handoff'){
      $s=~s/(       asm jmp \@score_entry;)/       asm bit.z \$00;\n$1/ or die 'late jump handoff mutation';
   }
   if(defined($mutation)&&$mutation eq 'prefix_bad_palette'){
      my$c=slurp("$repo/test/fixtures/all_five_colors_sections_score/prefix_component.c26");
      $c=~s/COLUPF := TEMPLATE_PF_AT\(10\);/COLUPF := TEMPLATE_PF_AT(8);/ or die 'prefix palette mutation';
      save("$tmp/wrong_palette.c26",$c);
      $s=~s!"$repo/test/fixtures/all_five_colors_sections_score/prefix_component.c26"!"$tmp/wrong_palette.c26"!g;
   }
   if(defined($mutation)&&$mutation eq 'independent_bad_handoff'){
      $s=~s/(#if SCORE_BELOW\n)       vcs_ntsc_component_handoff\(\);/$1/ or die 'missing handoff mutation';
   }
   if(defined($mutation)&&$mutation eq 'late_tail'){
      my$component=slurp("$repo/test/fixtures/all_five_colors_sections_score/component.c26");
      $component=~s/   draw_combined_score_tail\(\);/   asm sta WSYNC;\n   draw_combined_score_tail();/ or die 'late terminal mutation';
      save("$tmp/late.c26",$component);
      $s=~s!"$repo/test/fixtures/all_five_colors_sections_score/component.c26"!"$tmp/late.c26"!g;
      $s=~s/(bank0 void draw_combined_score_tail\(void\) \{)\n   asm sta WSYNC;/$1/ or die 'late tail mutation';
   }
   my$actual=capture("${order}_actual",$s);
   my$gold=$gold_source;
   if($later){
      $gold=~s/instantiate "[^"]+" as game \([^)]*\)/instantiate "renderers\/all_five_player_color_181\/all_five_player_color_181.c26" as game/s or die 'ordinary later renderer';
   }else{
      $gold=~s/#if SCORE_BELOW\ninstantiate .*?#endif/instantiate "renderers\/all_five_player_color_181\/all_five_player_color_181.c26" as game/s or die 'ordinary renderer';
   }
   $gold=~s/   game_vblank\(\);\n// or die 'unbank golden preparation';
    if($row1){
       $gold=~s/(bank1 void run_game\(void\) \{)/bank0 void prepare_ordinary_gameplay(void) { game_vblank(); }\n$1/ or die 'ordinary row1 preparation';
       $gold=~s/([ \t]*prepare_game\(\);)/$1\n         prepare_ordinary_gameplay();/ or die 'ordinary row1 preparation call';
       if($row24){
          $gold=~s/   game_save_stack\(\);/   asm tsx;\n   asm stx.z game_row_cache + 20;/ or die 'ordinary row24 stack save';
          # Independently prepare score pointers with the ordinary component;
          # do not let the candidate's phase-dead cache hide a font-base bug.
          $gold=~s/external_pointers:=1/external_pointers:=0/ or die 'ordinary row24 score';
          $gold=~s/bcd24_t score_score := 0;\n// or die 'ordinary row24 score storage';
          $gold=~s/inline void prepare_probe_score\(void\) \{.*?\n\}/inline void prepare_probe_score(void) {}/s or die 'remove row24 golden pointer math';
          $gold=~s/   score_init\(\);\n// or die 'remove row24 bank1 score init';
          $gold=~s/(bank0 void initialize_tables\(void\) \{)/$1\n   score_init();/ or die 'ordinary row24 bank0 score init';
          $gold=~s/prepare_ordinary_gameplay\(void\) \{ game_vblank\(\); \}/prepare_ordinary_gameplay(void) { game_vblank(); score_vblank(); }/ or die 'ordinary row24 score preparation';
          $gold=~s/       score_vblank\(\);\n// or die 'remove row24 bank1 score preparation';
       }
    }else{
       $gold=~s/(       prepare_game\(\);)/$1\n       game_vblank();/ or die 'golden preparation call';
    }
   $gold=~s/([ \t]*)game_set_initial_palette\(\);/${1}COLUPF := 0x2e;\n${1}COLUBK := 0x84;/ or die 'golden palette';
   if($order eq 'below'&&!$independent){
      $gold=~s/(       game_draw\(\);)/$1\n       vcs_ntsc_component_handoff();\n       score_draw();\n       vcs_ntsc_begin_overscan();/ or die 'golden below handoff';
   }
   my@pal=([46,132],[70,194],[142,38],[174,100],[110,18],[206,114],[222,146],[254,178]);my@gold;
   for my$n(0..7){my$g=$gold;
      $g=~s/COLUPF := 0x2e;/COLUPF := $pal[$n][0];/g;$g=~s/COLUBK := 0x84;/COLUBK := $pal[$n][1];/g;
      $gold[$n]=capture("${order}_gold$n",$g);
   }
   for my$f(200..201){my($w,$h,$expected)=@{$gold[0]{$f}};my%count;
      $count{substr($expected,($_*$w+20)*3,3)}++ for 0..$h-1;
      my($bg)=sort{$count{$b}<=>$count{$a}}keys%count;
      my@visible=grep{substr($expected,($_*$w+20)*3,3)eq$bg}0..$h-1;
      @visible>=176 or die 'live visible extent';my$first=$visible[0]+($order eq 'above'?15:4);
      for my$line(2..$h-$first-1){my$n=$line<14?int($line/2):7;
         if($prefix||$later){my$end=0;$n=7;for my$i(0..7){$end+=$prefix_heights[$i];if($line<$end){$n=$i;last;}}}
         substr($expected,($first+$line)*$w*3,$w*3)=substr($gold[$n]{$f}[2],($first+$line)*$w*3,$w*3);
      }
      my($aw,$ah,$rgb)=@{$actual->{$f}};$aw==$w&&$ah==$h or die 'live geometry';
      if($rgb ne$expected){for my$i(0..$w*$h-1){substr($rgb,$i*3,3)eq substr($expected,$i*3,3)or die "$order live RGB mismatch at ".($i%$w).','.int($i/$w)."\n";}}
   }
}
print "combined live score RGB ok\n";
