#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@ --stella
# phase: e2e
# timeout: 1200
# expectstdout: bank switching diagnostic matrix passed
# expectexit: 0
# The native matrix launches a fresh capture for each mapper/start-bank case.
# Allow for the full serial matrix under parallel-suite CPU contention.

use strict;
use warnings;
use Cwd qw(abs_path);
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
sub read_file {
   my($p)=@_; open(my $fh,'<:raw',$p) or die "read $p: $!\n"; local $/;
   my $d=<$fh>; close($fh); return $d // '';
}
sub write_file {
   my($p,$data)=@_; open(my $fh,'>:raw',$p) or die "write $p: $!\n";
   print {$fh} $data or die "write $p: $!\n"; close($fh) or die "close $p: $!\n";
}
sub map_symbol {
   my($map,$name)=@_; $map =~ /^\s*\$([0-9A-Fa-f]{4})\s+\Q$name\E\b/m
      or die "map is missing $name\n"; return hex($1);
}
sub parse_dump {
   my($text)=@_; my @mem=(0) x 65536;
   for my $line (split /\n/,$text) {
      next unless $line =~ /^:([0-9A-Fa-f]{2})([0-9A-Fa-f]{4})00([0-9A-Fa-f]*)([0-9A-Fa-f]{2})$/;
      my($n,$a,$data)=(hex($1),hex($2),$3);
      length($data)==$n*2 or die "bad Intel HEX dump record\n";
      for my $i (0..$n-1) { $mem[$a+$i]=hex(substr($data,$i*2,2)); }
   }
   return \@mem;
}
sub find_executable {
   my($name)=@_;
   return abs_path($name) if $name =~ m{/} && -x $name;
   for my $dir (split(/:/,$ENV{PATH} // '')) {
      my $candidate=File::Spec->catfile($dir,$name);
      return abs_path($candidate) if -x $candidate;
   }
   return undef;
}
sub terminate_child {
   my($pid)=@_; return if !defined($pid) || $pid <= 0;
   kill 'TERM',$pid;
   for (1..20) {
      my $done=waitpid($pid,WNOHANG);
      return if $done==$pid || $done==-1;
      select(undef,undef,undef,0.05);
   }
   kill 'KILL',$pid; waitpid($pid,0);
}

sub profiles {
   return (
      [F8=>2=>'F8/mapper.c26'=>0],
      [F6=>4=>'F6/mapper.c26'=>0],
      [F4=>8=>'F4/mapper.c26'=>0],
      [F8SC=>2=>'F8SC/mapper.c26'=>1],
      [F6SC=>4=>'F6SC/mapper.c26'=>1],
      [F4SC=>8=>'F4SC/mapper.c26'=>1],
   );
}

sub build_matrix_rom {
   my($driver,$vcs,$source,$tmp,$profile,$simulator,$poisoned)=@_;
   my($mapper,$banks,$profile_name,$sc)=@$profile;
   my $stem=$poisoned ? 'poisoned' : lc($mapper).'_matrix';
   my $bin=File::Spec->catfile($tmp,"$stem.bin");
   my $map_path=File::Spec->catfile($tmp,"$stem.map");
   my @defs=("-DMAPPER_BANKS=$banks");
   push @defs,'-DSUPERCHIP_TEST' if $sc;
   push @defs,'-DSIMULATOR_TEST' if $simulator;
   push @defs,'-DPOISONED_RESULT' if $poisoned;
   require_ok("build $mapper complete matrix",
      $driver,'-I',$vcs,@defs,'-Map',$map_path,$source,'-o',$bin);
   -s $bin == $banks*4096
      or die "$mapper did not emit an exact ".($banks*4096)."-byte image\n";
   return ($bin,$map_path);
}

sub check_matrix_dump {
   my($mapper,$banks,$sym,$mem,$sc)=@_;
   $mem->[$sym->{failure}]==0
      or die sprintf("%s failure byte is %02X\n",$mapper,$mem->[$sym->{failure}]);
   $mem->[$sym->{source_seen}]==$banks-1
      or die "$mapper did not execute the final logical source bank\n";
   $mem->[$sym->{current_source}]==$banks && $mem->[$sym->{current_destination}]==0
      or die "$mapper matrix indices did not reach the terminal state\n";
   $mem->[$sym->{call_count}]==$banks*$banks
      or die "$mapper complete ordered call-matrix count is wrong\n";
   $mem->[$sym->{nested_count}]==1
      or die "$mapper nested cross-bank call count is wrong\n";
   $mem->[$sym->{signature}]==0x40+$banks-1
      or die "$mapper final destination signature is wrong\n";
   $mem->[$sym->{stack_before}]==$mem->[$sym->{stack_after}]
      or die "$mapper cross-bank call path did not restore the hardware stack\n";
   if ($sc) {
      $mem->[$sym->{sc_bss_head}]==0xC3 &&
      $mem->[$sym->{sc_data_head}]==0x3C &&
      $mem->[$sym->{sc_count}]==0x96 &&
      $mem->[$sym->{sc_bss}]==0x69 &&
      $mem->[$sym->{sc_bss}+123]==0xA6 &&
      $mem->[$sym->{sc_data_tail}]==0x69
         or die "$mapper Superchip reset lifecycle did not finish in the expected poisoned state\n";
      for my $read ($sym->{sc_bss_head},$sym->{sc_count},$sym->{sc_bss},
                    $sym->{sc_bss}+123,$sym->{sc_data_head},$sym->{sc_data_tail}) {
         $mem->[$read-0x80]==$mem->[$read]
            or die sprintf("%s Superchip read/write aliases disagree at %04X/%04X\n",
                           $mapper,$read,$read-0x80);
      }
   }
}

sub run_simulator_matrix {
   my($repo,$tmp,$source)=@_;
   my $driver=File::Spec->catfile($repo,'driver','vcsc');
   my $sim=File::Spec->catfile($repo,'simulator','vcsc-sim');
   my $vcs=File::Spec->catdir($repo,'libraries','vcs');

   for my $profile (profiles()) {
      my($mapper,$banks,$profile_name,$sc)=@$profile;
      my $profile_text=read_file(File::Spec->catfile($vcs,$profile_name));
      $profile_text =~ /\$select_access:/
         or die "$profile_name does not declare selector-controlled topology\n";
      for my $logical_bank (0..$banks-1) {
         my $link_start=sprintf('%04x',($sc ? 0xF100 : 0xF000)-$logical_bank*0x2000);
         my $alloc_size=$sc ? '0x0e00' : '0x0f00';
         $profile_text =~ /mem\s+bank\Q$logical_bank\E\s*\{[^}]*\$start:0x$link_start[^}]*\$size:\Q$alloc_size\E[^}]*\$ro/s
            or die "$profile_name does not declare the expected bank$logical_bank allocator\n";
      }
      if ($sc) {
         $profile_text =~ /\$image_offset:0x0100/ &&
         $profile_text =~ /\$cpu_start:0xf100/ &&
         $profile_text =~ /include\s+"4KSC\/ram\.c26"/
            or die "$profile_name does not describe the Superchip ROM/RAM split\n";
      }

      my($bin,$map_path)=build_matrix_rom($driver,$vcs,$source,$tmp,$profile,1);
      if ($sc) {
         my $rom=read_file($bin);
         for my $file_bank (0..$banks-1) {
            substr($rom,$file_bank*4096,256) eq ("\xFF" x 256)
               or die "$mapper physical/file bank $file_bank does not reserve the Superchip prefix\n";
         }
      }
      my $map=read_file($map_path);
      $map =~ /^\s*common-offset=\$F00\s+reserved=\$0E0\s+used=\$[0-9A-F]+\b.*\btarget-passing=inline\s+generic-jsr=\$048\b.*\bjsr=0\b/m
         or die "$mapper diagnostic did not use the fixed 72-byte descriptor-ABI generic inline-target JSR block\n$map";
      $map !~ /^\s+JSR entry=/m
         or die "$mapper diagnostic still contains a per-target legacy JSR trampoline\n$map";
      if ($sc) {
         $map =~ /^\s*cartram\s+used=128 bytes\b.*\bobjects=128 bytes\b/m
            or die "$mapper diagnostic does not own the complete Superchip region\n$map";
         $map =~ /^STARTUP INITIALIZATION\n\s+policy=every-reset bss=zero data=copy-through-write-alias$/m
            or die "$mapper map does not define the reset-time Superchip initialization policy\n$map";
         for my $required (
            qr/^\s+COPY DATA\.cartram\.__vcsc_object\$diagnostic_superchip_data_head\s+load=\$[0-9A-F]{4} read=\$F0FE write=\$F07E size=\$0001 split=yes$/m,
            qr/^\s+COPY DATA\.cartram\.__vcsc_object\$diagnostic_superchip_data_tail\s+load=\$[0-9A-F]{4} read=\$F0FF write=\$F07F size=\$0001 split=yes$/m,
            qr/^\s+ZERO BSS\.cartram\.__vcsc_object\$diagnostic_superchip_bss_head\s+read=\$F080 write=\$F000 size=\$0001 split=yes$/m,
            qr/^\s+ZERO BSS\.cartram\.__vcsc_object\$diagnostic_superchip_count\s+read=\$F081 write=\$F001 size=\$0001 split=yes$/m,
            qr/^\s+ZERO BSS\.cartram\.__vcsc_object\$diagnostic_superchip_bss\s+read=\$F082 write=\$F002 size=\$007C split=yes$/m,
         ) {
            $map =~ $required
               or die "$mapper map does not report complete Superchip DATA/BSS startup initialization\n$map";
         }
      }
      my %sym=map { $_ => map_symbol($map,$_) }
         qw(simulator_done failure signature source_seen current_source current_destination
            call_count nested_count stack_before stack_after);
      if ($sc) {
         $sym{sc_bss_head}=map_symbol($map,'diagnostic_superchip_bss_head');
         $sym{sc_data_head}=map_symbol($map,'diagnostic_superchip_data_head');
         $sym{sc_count}=map_symbol($map,'diagnostic_superchip_count');
         $sym{sc_bss}=map_symbol($map,'diagnostic_superchip_bss');
         $sym{sc_data_tail}=map_symbol($map,'diagnostic_superchip_data_tail');
      }
      for my $physical_start (0..$banks-1) {
         my @lifecycle=$sc ? ('--split-fill=0xA7',
                                    sprintf('--reset-on-pc=0x%04X',$sym{simulator_done})) : ();
         my($out,$err)=require_ok("simulate $mapper from physical bank $physical_start",
            $sim,'--map',$map_path,"--start-bank=$physical_start",@lifecycle,
            sprintf('--stop-pc=0x%04X',$sym{simulator_done}),'--dump-on-stop',$bin);
         $err eq '' or die "$mapper simulator wrote stderr:\n$err";
         check_matrix_dump($mapper,$banks,\%sym,parse_dump($out),$sc);
      }
   }
}

sub run_stella_certification {
   my($repo,$tmp,$source)=@_;
   my $stella=find_executable($ENV{VCSC_STELLA} || $ENV{STELLA} || 'stella');
   require File::Spec->catfile($repo,qw(test stella_test_lib.pl));
   defined($stella) && -x $stella
      or die "Stella certification requires STELLA=/path/to/stella or Stella in PATH\n";
   my $xvfb=find_executable($ENV{VCSC_XVFB} || $ENV{XVFB} || 'Xvfb') or die "Stella certification requires Xvfb\n";
   my $perl=find_executable('perl') or die "Stella certification requires Perl\n";
   my $keys=File::Spec->catfile($repo,'test','stella_snapshot_keys.pl');
   my $grade=File::Spec->catfile($repo,'test','stella_grade_bank_snapshot.pl');
   -f $keys && -f $grade or die "Stella snapshot helpers are missing\n";

   my $driver=File::Spec->catfile($repo,'driver','vcsc');
   my $vcs=File::Spec->catdir($repo,'libraries','vcs');
   my $stella_tmp=File::Spec->catdir($tmp,'stella');
   my $snap_root=File::Spec->catdir($stella_tmp,'snapshots');
   my $user_root=File::Spec->catdir($stella_tmp,'user');
   make_path($snap_root,$user_root);
   my $selected=sub {
      my($label)=@_; return !$ENV{VCSC_STELLA_FILTER} || $label =~ /$ENV{VCSC_STELLA_FILTER}/;
   };

   # The frame every bank-switching capture is taken at.  The matrix ROM settles
   # well before it; measured at 20 and 40 both grade PASS, including from a
   # randomized start bank.
   my $snap_frame=200;

   my $run_one=sub {
      my(%arg)=@_; my $label=$arg{label}; return unless $selected->($label);
      my(undef,$display)=vcsc_reserve_x_display(250,20);
      # Fail here, not later inside Stella, if the X server did not come up.
      my $xpid=fork(); defined($xpid) or die "fork Xvfb: $!\n";
      if ($xpid==0) {
         open(STDOUT,'>:raw',File::Spec->catfile($stella_tmp,"$label.xvfb.log")) or die $!;
         open(STDERR,'>&STDOUT') or die $!;
         exec($xvfb,$display,'-ac','-screen','0','1024x768x24'); die "exec Xvfb: $!\n";
      }
      vcsc_xvfb_assert_ready($display,$xpid);
      select(undef,undef,undef,0.20);
      local $ENV{DISPLAY}=$display; local $ENV{XAUTHORITY}='/dev/null';
      local $ENV{HOME}=$stella_tmp; local $ENV{SDL_AUDIODRIVER}='dummy';
      local $ENV{VCSC_KEEP_RAWSTREAM}=1 if $arg{check_period};
      my $snapdir=File::Spec->catdir($snap_root,$label); make_path($snapdir);
      unlink glob(File::Spec->catfile($snapdir,'*.png'));
       my $run_user=File::Spec->catdir($user_root,$label); make_path($run_user);
       my $frames=$arg{frames} // {$snap_frame => $arg{result} // 'pass'};
       my @frames=sort {$a<=>$b} keys %$frames;
        my @cmd=(vcsc_stella_capture_launcher($repo,$stella),vcsc_stella_palette_args($repo,$run_user),'-plr.bankrandom','0','-plr.ramrandom','0','-plr.tiarandom','0','-dev.bankrandom','0','-dev.ramrandom','0','-dev.cpurandom','0','-dev.tiarandom','0','-dev.hsrandom','0','-dev.tiadriven','0','-video','software','-turbo','1','-audio.enabled','0',
                  '-bs',$arg{mapper},'--capture-frames',join(',',@frames),'--capture-dir',$snapdir,
                '-exitlauncher','0','-confirmexit','0',
               '-userdir',$run_user);
      push @cmd,'-startbank',$arg{start} if defined $arg{start};
      push @cmd,'-dev.settings','1','-dev.bankrandom','1' if $arg{random};
      push @cmd,$arg{rom};
      my $pid=fork(); defined($pid) or die "fork Stella: $!\n";
      if ($pid==0) {
         open(STDOUT,'>:raw',File::Spec->catfile($stella_tmp,"$label.log")) or die $!;
         open(STDERR,'>&STDOUT') or die $!; exec(@cmd); die "exec Stella: $!\n";
      }
      print STDERR "Stella $label\n" if $ENV{VCSC_STELLA_VERBOSE};
      my($graded,$last_grade_error)=(0,'');
       # Capture at known frame indices, so there is no F12 to
      # race and no settled-tail check to make.  The retry loop is kept: the
      # random_start trials boot from a bank Stella picks with -dev.bankrandom,
      # and the ROM has to reach the same correct state from any of them.  A
      # fixed capture frame does not remove that, it only makes the capture
      # itself deterministic -- measured at six consecutive random starts, the
      # frame-40 capture graded PASS every time.
       ATTEMPT: for my $attempt (1..($arg{attempts} // 3)) {
         unlink glob(File::Spec->catfile($snapdir,'*.png'));
         my @key_args=$arg{reset} ? ('--reset') : ();
         require_ok("snapshot $label attempt $attempt",$perl,$keys,@key_args) if !$arg{reset};
         my @png;
          @png=vcsc_stella_wait_snapshots(File::Spec->catfile($snapdir,'*.png'),scalar @frames);
          if (@png!=@frames) {
             $last_grade_error="Stella $label produced ".scalar(@png).
                               " of ".scalar(@frames)." snapshots on attempt $attempt\n";
             next;
          }
          for my $frame (@frames) {
             my $png=File::Spec->catfile($snapdir,sprintf('frame_%08d.png',$frame));
             my($rc,$sig,$out,$err)=run_capture($perl,$grade,$png,$frames->{$frame},$arg{cart} // $arg{mapper});
             if ($rc || $sig || $err ne '') {
                $last_grade_error="grade Stella $label frame $frame attempt $attempt failed " .
                                  "rc=$rc sig=$sig\nstdout:\n$out\nstderr:\n$err";
                next ATTEMPT;
             }
          }
          $graded=1;
          last;
      }
      terminate_child($pid);
      terminate_child($xpid);
      # This run's server is gone, so hand the display back.  Without this the
      # reservation outlives the server and a later iteration skips a number it could
      # have used, which exhausts the span part-way through a profile list.
      vcsc_release_x_displays();
      $graded or die $last_grade_error;
      if ($arg{check_period}) {
         vcsc_stella_check_frame_period($snapdir,$frames[-1]-60,$frames[-1],262);
      }
   };

   for my $profile (profiles()) {
      my($mapper,$banks,undef,undef,$sc)=@$profile;
      my @runs;
      for my $physical_start (0..$banks-1) {
         push @runs,{label=>lc($mapper)."_forced_start_$physical_start",
                     mapper=>$mapper,cart=>$mapper,start=>$physical_start,reset=>$sc};
      }
      for my $trial (0..$banks-1) {
         push @runs,{label=>lc($mapper)."_random_start_$trial",
                     mapper=>$mapper,cart=>$mapper,random=>1,reset=>$sc};
      }
      @runs=grep { $selected->($_->{label}) } @runs;
      next unless @runs; # A focused filter must not build unrelated cartridges.
      my($rom)=build_matrix_rom($driver,$vcs,$source,$stella_tmp,$profile,0);
      for my $run (@runs) {
         $run->{rom}=$rom;
         $run_one->(%$run,check_period=>1);
      }
   }
   require File::Spec->catfile($repo,qw(test bef_matrix_test_lib.pl));
   # The simulator test covers every physical reset bank; here certify the
   # production raster and full-matrix result from a non-home startup bank.
   for my $profile (bef_profiles()) {
      my ($mapper)=@$profile;
      my $label=lc($mapper).'_ordered_pass';
      my $wrong_label=lc($mapper).'_wrong_mapper';
      my $wrong=$mapper =~ /SC$/ ? substr($mapper,0,2) : $mapper eq 'EF' ? 'F0' : 'SB';
      next unless $selected->($label) || $selected->($wrong_label);
      my ($rom)=build_bef_matrix_rom($repo,$stella_tmp,$profile);
      # Stella 7 does not know the NUL-padded signatures accepted by Stella
      # 8.0_pre. The disassembler tests own signature detection; select the
      # mapper explicitly here so the raster certification still runs.
      my $stella_mapper=$mapper =~ /^(?:BF|DF|EF|EFF)$/ ? $mapper : 'AUTO';
      $run_one->(label=>$label,mapper=>$stella_mapper,cart=>$mapper,start=>0,rom=>$rom);
      $run_one->(label=>$wrong_label,mapper=>$wrong,start=>0,rom=>$rom,
                  result=>'fail',cart=>$mapper,attempts=>1);
   }
    if ($selected->('efsc_ordered_fail')) {
       # Change only the result of the ordered matrix, in an isolated copy.
       # No failure-build option or alternate label belongs to the BEF example.
       my $work=copy_bef_example($repo,File::Spec->catdir($stella_tmp,'efsc-failure-fixture'));
       my $matrix_path=File::Spec->catfile($work,'matrix.c26');
       my $matrix=read_file($matrix_path);
       ($matrix =~ s/^   draw_result\(\);$/   failure := 1;\n   draw_result();/mg)==1
          or die "expected one BEF result handoff in matrix.c26\n";
       open(my $fh,'>',$matrix_path) or die "write $matrix_path: $!\n";
       print {$fh} $matrix;
       close($fh) or die "close $matrix_path: $!\n";
       require_ok('build EFSC matrix failure fixture','make','--no-print-directory','-C',$work,
          "ROOT=$repo",'efsc_diagnostic.bin');
       my ($rom)=bef_matrix_paths($work,[EFSC=>16]);
       $run_one->(label=>'efsc_ordered_fail',mapper=>'EFSC',start=>0,rom=>$rom,result=>'fail',cart=>'EFSC');
    }
    my $x07_example=File::Spec->catdir($repo,qw(examples 07_diagnostics bankswitching x07));
    my @x07_runs=grep { $selected->($_->{label}) }
       ({label=>'x07_ordered_pass',mapper=>'AUTO'},
        map { {label=>"x07_forced_start_$_",mapper=>'X07',start=>$_} } (14,15));
    if (@x07_runs) {
       my $build=File::Spec->catdir($stella_tmp,'x07');
       my $rom=File::Spec->catfile($build,'x07_diagnostic.bin');
       require_ok('build public X07 diagnostic','make','--no-print-directory','-C',$x07_example,"BUILD_DIR=$build");
       for my $run (@x07_runs) {
          $run_one->(%$run,cart=>'X07',rom=>$rom);
       }
    }
    if ($selected->('x07_ordered_fail')) {
       # Break a bank-call result in a private generated matrix. The public
       # source and its result renderer are identical to the normal build.
       my $build=File::Spec->catdir($stella_tmp,'x07-failure-fixture');
       my $matrix_path=File::Spec->catfile($build,'.x07-build','matrix.inc');
       require_ok('generate X07 failure fixture','make','--no-print-directory','-C',$x07_example,
          "BUILD_DIR=$build",'-B',$matrix_path);
       my $matrix=read_file($matrix_path);
       ($matrix =~ s/\breturn 0x5A0F;/return 0x5B0F;/g)==1
          or die "missing unique X07 bank-15 return in matrix.inc\n";
       open(my $fh,'>',$matrix_path) or die "write $matrix_path: $!\n";
       print {$fh} $matrix;
       close($fh) or die "close $matrix_path: $!\n";
       my $rom=File::Spec->catfile($build,'x07_diagnostic.bin');
       unlink($rom) or die "remove old $rom: $!\n" if -e $rom;
       require_ok('build X07 failure fixture','make','--no-print-directory','-C',$x07_example,"BUILD_DIR=$build");
       $run_one->(label=>'x07_ordered_fail',mapper=>'X07',start=>15,rom=>$rom,result=>'fail',cart=>'X07');
    }
     my $sb_example=File::Spec->catdir($repo,qw(examples 07_diagnostics bankswitching sb));
     for my $size (128,256) {
        my $label="sb${size}_ordered_pass";
        next unless $selected->($label);
        my $build=File::Spec->catdir($stella_tmp,$label);
        my $rom=File::Spec->catfile($build,"sb${size}_diagnostic.bin");
        require_ok("build public SB $size KiB diagnostic",'make','--no-print-directory','-C',$sb_example,"BUILD_DIR=$build",$rom);
        $run_one->(label=>$label,mapper=>'AUTO',cart=>'SB',rom=>$rom, attempts=>1);
     }
     if ($selected->('sb128_ordered_fail')) {
        my $build=File::Spec->catdir($stella_tmp,'sb-failure-fixture');
        make_path($build);
        my $source=read_file(File::Spec->catfile($sb_example,'sb_diagnostic.c26'));
        ($source =~ s/^   draw_result\(\);$/   failure := 1;\n   draw_result();/m)==1
           or die "missing SB result handoff\n";
        my $path=File::Spec->catfile($build,'sb_failure.c26');
        open(my $fh,'>',$path) or die "write $path: $!\n";
        print {$fh} $source;
        close($fh) or die "close $path: $!\n";
        my $rom=File::Spec->catfile($build,'sb128_diagnostic.bin');
        require_ok('build SB failure fixture','make','--no-print-directory','-C',$sb_example,
                   "BUILD_DIR=$build","SOURCE=$path",$rom);
        $run_one->(label=>'sb128_ordered_fail',mapper=>'AUTO',cart=>'SB',rom=>$rom,result=>'fail',attempts=>1);
     }
     my $eff_example=File::Spec->catdir($repo,qw(examples 07_diagnostics bankswitching eff));
    for my $failed (0,1) {
       my $label=$failed ? 'eff_eeprom_fail' : 'eff_eeprom_pass';
       next unless $selected->($label);
       my $build=File::Spec->catdir($stella_tmp,$label);
       make_path($build);
       my @args;
       if ($failed) {
          # A mismatched last byte must show FAIL even after the other 2047
          # readbacks succeed. Keep the public ROM and its label untouched.
          my $path=File::Spec->catfile($build,'eff_failure_fixture.c26');
          my $fixture=read_file(File::Spec->catfile($eff_example,'eff_diagnostic.c26'));
          ($fixture =~ s/!= \(uint8_t\)test_lfsr/!= ((uint8_t)test_lfsr ^ (uint8_t)(test_address == 2047))/g)==1
             or die "EFF readback comparison not found\n";
          open(my $fh,'>',$path) or die "write $path: $!\n";
          print {$fh} $fixture;
          close($fh) or die "close $path: $!\n";
          # Resolve ../splash.c26 through the original example include path.
          push @args,"SOURCE=$path";
       }
       my $rom=File::Spec->catfile($build,'eff_diagnostic.bin');
       require_ok('build EFF diagnostic','make','--no-print-directory','-C',$eff_example,"BUILD_DIR=$build",@args);
       my $bytes=read_file($rom);
       length($bytes)==65536 && substr($bytes,-8,4) eq "EFF\0"
          or die "EFF image layout or detection signature is wrong\n";
       for my $bank (0..15) {
          substr($bytes,4096*$bank+0xFF4,2) eq "\x00\x01"
             or die "EFF SDA samples missing in physical bank $bank\n";
       }
       my $nvram=File::Spec->catfile($user_root,$label,'nvram','eff_diagnostic_eeprom.dat');
       unlink($nvram) or die "remove stale $nvram: $!\n" if -e $nvram;
        # Each of the 4096 transactions occupies one frame, on real hardware too.
        # Sample all spinner shapes during writes and keep checking through the
        # read sweep and the result handoff, without starting a second run.
        my $frames=$failed ? {4098=>'fail', 4200=>'fail'} : {
           10=>'wait:/', 25=>'wait:-', 40=>'wait:\\', 55=>'wait:|', 70=>'wait:/',
           2049=>'wait:/', 2065=>'wait:-', 4097=>'wait:-', 4098=>'pass', 4200=>'pass',
        };
        $run_one->(label=>$label,mapper=>'EFF',cart=>'EFF',rom=>$rom,
           frames=>$frames,attempts=>1);
       my $state=0xACE1;
       my $expected='';
       for (1..2048) {
          $expected.=chr($state & 255);
          $state=($state >> 1) ^ (($state & 1) ? 0xB400 : 0);
       }
       read_file($nvram) eq $expected or die "EFF saved EEPROM differs from the 2048-byte LFSR pattern\n";
    }
   if ($selected->('poisoned_failure')) {
      my $profile=[F8SC=>2=>'F8SC/mapper.c26'=>1];
      my($rom)=build_matrix_rom($driver,$vcs,$source,$stella_tmp,$profile,0,1);
      $run_one->(label=>'poisoned_failure',mapper=>'F8SC',start=>0,reset=>1,
                  rom=>$rom,result=>'fail',cart=>'poison',check_period=>1);
   }
   my @omni_runs=grep { $selected->($_->{label}) }
      ({label=>'omni_f4_failure_default'},
       map { {label=>"omni_f4_failure_start_$_",start=>$_} } 0..7);
   if (@omni_runs) {
      my $rom=File::Spec->catfile($stella_tmp,'omni-f4-failure.bin');
      my $omni=File::Spec->catfile($repo,'examples','07_diagnostics',
         'bankswitching','omni','omni_diagnostic.c26');
      require_ok('build unsupported OMNI diagnostic',$driver,'-I',$vcs,$omni,'-o',$rom);
      for my $run (@omni_runs) {
         $run_one->(%$run,mapper=>'F4',rom=>$rom,
            result=>'fail',cart=>'OMNI',attempts=>1);
      }
   }
   print "Stella bank switching certification passed\n";
}

my $repo=abs_path(shift @ARGV // die "usage: $0 REPO TMP [--stella]\n");
my $tmp=shift @ARGV // die "usage: $0 REPO TMP [--stella]\n";
my $stella_mode=@ARGV && $ARGV[0] eq '--stella' ? shift(@ARGV) : '';
@ARGV and die "usage: $0 REPO TMP [--stella]\n";
make_path($tmp); $tmp=abs_path($tmp) // die "resolve temp\n";
my $source=File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','f864','bankswitching_diagnostic.c26');
my $source_text=read_file($source);
my $status_font=read_file(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','f864','status_font.c26'));
my $cart_type_font=read_file(File::Spec->catfile($repo,'examples','07_diagnostics/bankswitching','f864','cart_type_font.c26'));
$source_text =~ /cartram\s+uint8_t\s+diagnostic_superchip_bss_head\s*;/ &&
$source_text =~ /cartram\s+uint8_t\s+diagnostic_superchip_data_head\s*:=\s*0x5A\s*;/ &&
$source_text =~ /cartram\s+uint8_t\s+diagnostic_superchip_count\s*;/ &&
$source_text =~ /cartram\s+uint8_t\s+diagnostic_superchip_bss\s*\[124\]\s*;/ &&
$source_text =~ /cartram\s+uint8_t\s+diagnostic_superchip_data_tail\s*:=\s*0xA5\s*;/
   or die "diagnostic Superchip probe does not own the mixed 128-byte BSS/DATA region\n";
$source_text !~ /diagnostic_superchip_ram/
   or die "diagnostic still uses the obsolete raw Superchip probe\n";
$source_text =~ /void\s+validate_superchip_startup\s*\(void\)/ &&
$source_text =~ /void\s+poison_superchip_before_result\s*\(void\)/
   or die "diagnostic Superchip startup validation/reset poisoning helpers are missing\n";
$source_text =~ /instantiate\s+"six_glyph_big_wide_component\.c26"\s+as\s+status_result/
   or die "diagnostic does not use the Big wide result component\n";
$source_text =~ /instantiate\s+"six_glyph_component\.c26"\s+as\s+cart_type/
   or die "diagnostic does not use the centered six-glyph cart-type component\n";
$source_text =~ /include\s+"status_font\.c26"/ &&
$source_text =~ /include\s+"cart_type_font\.c26"/ &&
$status_font =~ /bank0\s+page\s+const\s+uint8_t\s+status_big_glyphs\s*\[128\]/ &&
$cart_type_font =~ /bank0\s+page\s+const\s+uint8_t\s+status_small_glyphs\s*\[64\]/
   or die "diagnostic generated ASCII subset tables are not page-contained\n";
$source_text =~ /load_status_pass.*status_big_glyphs\s*\[\s*16\s*\].*status_big_glyphs\s*\[\s*32\s*\].*status_big_glyphs\s*\[\s*48\s*\].*status_big_glyphs\s*\[\s*48\s*\]/s
   or die "diagnostic pass pointer order is not blank\/p\/a\/s\/s\/blank\n";
$source_text =~ /load_status_fail.*status_big_glyphs\s*\[\s*64\s*\].*status_big_glyphs\s*\[\s*80\s*\].*status_big_glyphs\s*\[\s*96\s*\].*status_big_glyphs\s*\[\s*112\s*\]/s
   or die "diagnostic FAIL pointer order is not blank\/F\/A\/I\/L\/blank\n";
$source_text =~ /inline void load_cart_type\(void\) \{\s*#ifdef POISONED_RESULT\s+[^#]+&poison_glyphs\[32\]/s
   or die "diagnostic does not load the poison label\n";
$source_text !~ /asm\s+lda\s+#(?:<|>)\{?(?:status_(?:big|small)_glyphs|cart_type_glyphs)/
   or die "diagnostic glyph-pointer setup still uses inline asm\n";
$source_text =~ /diagnostic_splash_begin_visible\s*\(\s*\).*diagnostic_splash_finish_prefix\s*\(\s*\).*status_result_draw\s*\(\s*\).*vcs_ntsc_component_handoff\s*\(\s*\).*cart_type_draw\s*\(\s*\).*vcs_ntsc_wait_visible_tail_scanlines\s*\(\s*81\s*\).*diagnostic_splash_begin_overscan\s*\(\s*\)/s
   or die "diagnostic two-line display is not centered in the 192-line visible field\n";
$source_text =~ /status_result_color\s*:=\s*0x0e/ &&
$source_text =~ /COLUP0\s*:=\s*0x0e/ &&
$source_text =~ /COLUP1\s*:=\s*0x0e/
   or die "diagnostic text is not white\n";
$source_text =~ /#ifdef\s+POISONED_RESULT\s+failure\s*:=\s*1/s
   or die "diagnostic poisoned-result build hook is missing\n";

# Build one visible F8 image even in simulator-only mode and lock both full
# pointer workspaces plus the two page-contained ASCII subset tables.
{
   my $driver=File::Spec->catfile($repo,'driver','vcsc');
   my $vcs=File::Spec->catdir($repo,'libraries','vcs');
   my $bin=File::Spec->catfile($tmp,'visual_contract.bin');
   my $map_path=File::Spec->catfile($tmp,'visual_contract.map');
   require_ok('build visible diagnostic storage contract',
      $driver,'-I',$vcs,'-DMAPPER_BANKS=2','-Map',$map_path,$source,'-o',$bin);
   my $map=read_file($map_path);
   $map =~ /BSS\.__vcsc_object\x24status_result_pointers\s+run=\$[0-9A-Fa-f]{4}\s+size=\$000C\b/
      or die "diagnostic Big result does not own six full glyph pointers\n";
   $map =~ /BSS\.__vcsc_object\x24cart_type_pointers\s+run=\$[0-9A-Fa-f]{4}\s+size=\$000C\b/
      or die "diagnostic cart type does not own six full glyph pointers\n";
   $map =~ /RODATA\.bank0\.__vcsc_object\x24status_big_glyphs\s+load=\$[0-9A-Fa-f]{4}\s+size=\$0080\b/
      or die "diagnostic Big ASCII subset table is missing\n";
   $map =~ /RODATA\.bank0\.__vcsc_object\x24status_small_glyphs\s+load=\$[0-9A-Fa-f]{4}\s+size=\$0040\b/
      or die "diagnostic default ASCII subset table is missing\n";
}

if ($stella_mode) { run_stella_certification($repo,$tmp,$source); }
else { run_simulator_matrix($repo,$tmp,$source); }
print "bank switching diagnostic matrix passed\n";
