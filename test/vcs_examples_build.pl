#!/usr/bin/perl
use strict;
use warnings;
use Cwd qw(abs_path);
use File::Find qw(find);
use File::Basename qw(dirname);
use File::Path qw(make_path);
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);

sub usage { die "usage: $0 REPO TMP [--manifest FILE] [--shard INDEX/COUNT|--repeated-colour-sections]\n"; }
sub slurp_fh { my($fh)=@_; local $/; my $d=<$fh>; return defined($d)?$d:''; }
sub capture {
   my(@cmd)=@_; my $err=gensym; my $pid=open3(my $in,my $out,$err,@cmd); close($in);
   my $so=slurp_fh($out); my $se=slurp_fh($err); waitpid($pid,0);
   return ($? >> 8,$? & 127,$so,$se);
}
sub read_file {
   my($path)=@_; open(my $fh,'<:raw',$path) or die "read $path: $!\n";
   local $/; my $d=<$fh>; close($fh); return defined($d)?$d:'';
}
sub without_cartridge_usage {
   my($out)=@_; $out =~ s/\AMEMORY USAGE\n(?:  [^\n]+\n)+//; return $out;
}
sub tigervision_bank_count_from_source {
   my($text)=@_;
   return $1 + 0 if $text =~ /^\s*instantiate\s+"3F\/mapper\.c26"\s+as\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^\n]*\bVCS_3F_BANKS\s*:=\s*([0-9]+)[^\n]*\)\s*$/m;
   return $1 + 0 if $text =~ /^\s*instantiate\s+"3E\/mapper\.c26"\s+as\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^\n]*\bVCS_3E_BANKS\s*:=\s*([0-9]+)[^\n]*\)\s*$/m;
   return $1 + 0 if $text =~ /^\s*instantiate\s+"3EX\/mapper\.c26"\s+as\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^\n]*\bVCS_3EX_BANKS\s*:=\s*([0-9]+)[^\n]*\)\s*$/m;
   return -($1 + 0) if $text =~ /^\s*instantiate\s+"FC\/mapper\.c26"\s+as\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^\n]*\bVCS_FC_BANKS\s*:=\s*([0-9]+)[^\n]*\)\s*$/m;
   return undef;
}

my $repo=shift @ARGV // usage();
my $tmp=shift @ARGV // usage();
my $repeated_sections=@ARGV && $ARGV[0] eq '--repeated-colour-sections';
shift @ARGV if $repeated_sections;
my $manifest;
if (@ARGV && $ARGV[0] eq '--manifest') {
   shift @ARGV;
   $manifest=shift @ARGV // usage();
}
my($shard_index,$shard_count);
if (@ARGV) {
   shift @ARGV eq '--shard' or usage();
   my $spec=shift @ARGV // usage();
   $spec =~ /\A([1-9][0-9]*)\/([1-9][0-9]*)\z/ or usage();
   ($shard_index,$shard_count)=($1,$2);
   $shard_index <= $shard_count or usage();
}
usage() if @ARGV;
$repo=abs_path($repo) // die "resolve repository\n";
make_path($tmp);
$tmp=abs_path($tmp) // die "resolve temporary directory\n";

my $driver=File::Spec->catfile($repo,'driver','vcsc');
my $roundtrip=File::Spec->catfile($repo,'disassembler','roundtrip.pl');
my $vcs=File::Spec->catdir($repo,'libraries','vcs');
if ($repeated_sections) {
   # Editable-example smoke/budget gate, deliberately separate from frozen
   # exact-pixel/control certifications. Do not add a golden oracle here.
   my $leaf="$repo/examples/04_renderers/all_five_colors_sections/no_score/all_five_colors_sections_192.c26";
   my $aligned=read_file($leaf);
   my @heights=(16,16,16,16,32,32,32,32);
   for my $n (1..8) {
      $aligned=~s/(section${n}_lines\s*:=\s*)\d+/$1$heights[$n-1]/
         or die "missing row-aligned example height$n\n";
   }
   open(my $fh,'>:raw',"$tmp/repeated_aligned.c26") or die "write aligned example: $!\n";
   print {$fh} $aligned; close($fh) or die "close aligned example: $!\n";
   for my $case (['repeated',$leaf],['repeated_aligned',"$tmp/repeated_aligned.c26"]) {
      my($name,$source)=@$case;
      my($rc,$sig,$out,$err)=capture($driver,'-DALL_FIVE_REPEATED_PREVIEW=1',
         '-I',$vcs,'-I',dirname($leaf),'-Map',"$tmp/$name.map",$source,
         '-o',"$tmp/$name.bin");
      !$rc && !$sig or die "$name example build failed: $out$err";
      -s "$tmp/$name.bin" == 8192 or die "$name preview must remain stock F8\n";
      my $map=read_file("$tmp/$name.map");
      for my $bank (qw(bank0 bank1)) {
         my($used)=$map=~/^\s+\Q$bank\E\s+used=(\d+) bytes/m;
         defined($used) && $used<=3840 or die "invalid $name $bank budget\n";
      }
      my($ram)=$map=~/^\s+ram\s+used=(\d+) bytes/m;
      defined($ram) && $ram<=128 or die "$name preview exceeds stock RAM\n";
   }
   print "repeated colour-section example build ok\n";
   exit 0;
}
-f $roundtrip or die "missing disassembler round-trip verifier $roundtrip\n";
my $examples_root=File::Spec->catdir($repo,'examples');
my @examples;
sub source_closure_text {
   my($source,$seen)=@_;
   $seen //= {};
   my $absolute=abs_path($source) // $source;
   return '' if $seen->{$absolute}++;
   my $text=read_file($source);
   my $combined=$text;
   while ($text =~ /^\s*include\s+"([^"]+\.c26)"\s*$/mg) {
      my $inc=$1;
      my @candidate=(File::Spec->rel2abs($inc,dirname($source)),File::Spec->catfile($vcs,split(m{/},$inc)));
      for my $candidate (@candidate) {
         next unless -f $candidate;
         $combined .= "\n" . source_closure_text($candidate,$seen);
         last;
      }
   }
   return $combined;
}
sub source_startup {
   my($source,$seen)=@_;
   $seen //= {};
   my $absolute=abs_path($source) // $source;
   return undef if $seen->{$absolute}++;
   my $stem=$source;
   $stem =~ s/\.c26\z//;
   my $startup=$stem.'_startup.s26';
   return $startup if -f $startup;
   my $text=read_file($source);
   while ($text =~ /^\s*include\s+"([^"]+\.c26)"\s*$/mg) {
      my $inc=$1;
      my @candidate=(File::Spec->rel2abs($inc,dirname($source)),File::Spec->catfile($vcs,split(m{/},$inc)));
      for my $candidate (@candidate) {
         next unless -f $candidate;
         my $found=source_startup($candidate,$seen);
         return $found if defined($found);
         last;
      }
   }
   return undef;
}
sub profile_from_source {
   my($source)=@_;
   my $text=source_closure_text($source);
   return '2k' if $text =~ /^\s*include\s+"2K\/mapper\.c26"\s*$/m;
   return 'cv' if $text =~ /^\s*include\s+"CV\/mapper\.c26"\s*$/m;
   return '4ksc' if $text =~ /^\s*include\s+"4KSC\/mapper\.c26"\s*$/m;
   return 'f8' if $text =~ /^\s*include\s+"F8\/mapper\.c26"\s*$/m;
   return 'wf8' if $text =~ /^\s*include\s+"WF8\/mapper\.c26"\s*$/m;
   return '0840' if $text =~ /^\s*include\s+"0840\/mapper\.c26"\s*$/m;
   return 'ua' if $text =~ /^\s*include\s+"UA\/mapper\.c26"\s*$/m;
   return 'uasw' if $text =~ /^\s*include\s+"UASW\/mapper\.c26"\s*$/m;
   return '0fa0' if $text =~ /^\s*include\s+"0FA0\/mapper\.c26"\s*$/m;
   return 'e0' if $text =~ /^\s*include\s+"E0\/mapper\.c26"\s*$/m;
   return 'e7' if $text =~ /^\s*include\s+"E7\/mapper\.c26"\s*$/m;
   return 'fe' if $text =~ /^\s*include\s+"FE\/mapper\.c26"\s*$/m;
   return 'wd' if $text =~ /^\s*include\s+"WD\/mapper\.c26"\s*$/m;
   return '3f' if $text =~ /^\s*instantiate\s+"3F\/mapper\.c26"\s+as\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^\n]*\bVCS_3F_BANKS\s*:=\s*[0-9]+[^\n]*\)\s*$/m;
   return '3e' if $text =~ /^\s*instantiate\s+"3E\/mapper\.c26"\s+as\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^\n]*\bVCS_3E_BANKS\s*:=\s*[0-9]+[^\n]*\)\s*$/m;
   return '3ex' if $text =~ /^\s*instantiate\s+"3EX\/mapper\.c26"\s+as\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^\n]*\bVCS_3EX_BANKS\s*:=\s*[0-9]+[^\n]*\)\s*$/m;
   return '3eplus' if $text =~ /^\s*instantiate\s+"3E\+\/mapper\.c26"\s+as\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^\n]*\bVCS_3EPLUS_BANKS\s*:=\s*[0-9]+[^\n]*\)\s*$/m;
   return 'fc' if $text =~ /^\s*instantiate\s+"FC\/mapper\.c26"\s+as\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^\n]*\bVCS_FC_BANKS\s*:=\s*[0-9]+[^\n]*\)\s*$/m;
   return 'f0' if $text =~ /^\s*include\s+"F0\/mapper\.c26"\s*$/m;
   return 'eff' if $text =~ /^\s*include\s+"EFF\/mapper\.c26"\s*$/m;
   return 'dpc' if $text =~ /^\s*include\s+"DPC\/mapper\.c26"\s*$/m;
   return 'f8sc' if $text =~ /^\s*include\s+"F8SC\/mapper\.c26"\s*$/m;
   return 'f6' if $text =~ /^\s*include\s+"F6\/mapper\.c26"\s*$/m;
   return 'f6sc' if $text =~ /^\s*include\s+"F6SC\/mapper\.c26"\s*$/m;
   return 'f4' if $text =~ /^\s*include\s+"F4\/mapper\.c26"\s*$/m;
   return 'f4sc' if $text =~ /^\s*include\s+"F4SC\/mapper\.c26"\s*$/m;
   return 'fa' if $text =~ /^\s*include\s+"FA\/mapper\.c26"\s*$/m;
   return 'fa2' if $text =~ /^\s*include\s+"FA2\/mapper_28k\.c26"\s*$/m;
   return 'omni' if $text =~ /^\s*include\s+"OMNI\/mapper\.c26"\s*$/m;
   return 'jane' if $text =~ /^\s*include\s+"JANE\/mapper\.c26"\s*$/m;
   return '4k';
}
my @example_sources;
find({
   no_chdir=>1,
   wanted=>sub {
      return unless -f $_ && /\.c26\z/;
      my $source=$File::Find::name;
      return if $source =~ m{[\/]examples[\/]_common[\/]};
      push @example_sources,$source;
   },
},$examples_root);

# A .c26 beneath examples is not necessarily a cartridge entry point.  A public
# example may keep generated tables or other include-only C26 fragments beside
# its main source.  Compile the entry points, not files that another example
# source includes by a path which resolves inside the examples tree.
my %included_fragment;
for my $source (@example_sources) {
   my $text=read_file($source);
   while ($text =~ /^\s*include\s+"([^"]+\.c26)"\s*$/mg) {
      my $candidate=File::Spec->rel2abs($1,dirname($source));
      next unless -f $candidate;
      $candidate=abs_path($candidate);
      next unless defined($candidate);
      my $rel=File::Spec->abs2rel($candidate,$examples_root);
      next if $rel =~ /^\.\.(?:[\/]|\z)/;
      $included_fragment{$candidate}=1;
   }
}
for my $source (@example_sources) {
   my $absolute=abs_path($source);
   next if defined($absolute) && $included_fragment{$absolute};
   my $source_text=read_file($source);
   # Generated font subsets are data fragments even when a generator consumes
   # them instead of a C26 include. Never treat them as cartridge entry points.
   next if $source_text =~ m{^// Generated by libraries/vcs/fonts/(?:make_font_subset|make_message_glyphs)\.pl; do not edit\.}m;
   # The 512K 3F torture cartridge requires nine generated assembly objects
   # and executes a dedicated 65,535-call regression; it is not a standalone
   # one-source editable-example smoke input.
   next if $source =~ m{[\/]07_diagnostics/bankswitching[\/]3f_max[\/]3f_max_diagnostic\.c26\z};
   # The maximum 3E cartridge likewise links nine generated torture objects
   # plus one compiler-managed swapram translation unit and its backing storage.
   # Its dedicated regression owns the complete multi-input build.
   next if $source =~ m{[\/]07_diagnostics/bankswitching[\/]3e_max[\/](?:3e_max_diagnostic|3e_max_swapram)\.c26\z};
   # The maximum 3EX cartridge is also a generated multi-input image: nine ROM
   # torture objects plus eight swapram C26 translation units and eight backing
   # storage objects. Its dedicated regression owns that complete build.
    next if $source =~ m{[\/]07_diagnostics/bankswitching[\/]3ex_max[\/](?:3ex_max_diagnostic|3ex_max_swapram_[0-9][0-9])\.c26\z};
   # BEF matrices use generated translation units. vcs_bef_bankcall.pl builds
   # all six through the public Makefile and exercises the linked ROMs.
    next if $source =~ m{/07_diagnostics/bankswitching/bef/(?:bef_diagnostic\.c26\z|\.bef-build/)};
    # The X07 matrix is generated by the public Makefile; vcs_x07.pl owns
    # its build and runs all bank pairs from every physical startup bank.
    next if $source =~ m{/07_diagnostics/bankswitching/x07/x07_diagnostic\.c26\z};
     # vcs_sb.pl builds both SB sizes and their separately generated row objects.
     # An in-tree public build leaves those non-entry-point rows in .sb-build.
     next if $source =~ m{/07_diagnostics/bankswitching/sb/(?:sb_diagnostic\.c26\z|\.sb-build/)};
   my($vol,$dir,$file)=File::Spec->splitpath($source);
   my $rel=File::Spec->abs2rel($dir,$examples_root);
   push @examples,[$rel,$file];
}
@examples=sort { $a->[0] cmp $b->[0] || $a->[1] cmp $b->[1] } @examples;
@examples or die "no editable examples found under $examples_root\n";
my $all_example_count=scalar(@examples);
my $manifest_fh;
if (defined($manifest)) {
   open($manifest_fh,'>:raw',$manifest) or die "write $manifest: $!";
}
my $boundary_oracle;
sub check_visible_boundary {
   my($profile,$bin,$source)=@_;
   # Unsupported profiles remain outside this CPU guard; see the native-pixel
   # example audit in test/README.md, including the OMNI emulator limitation.
   return unless $profile =~ /\A(?:2k|4k|f8|f8sc|wf8|f4|f4sc|e0|e7|f0|fc|3f|3e|3ex)\z/;
   if (!defined($boundary_oracle)) {
      $boundary_oracle=File::Spec->catfile($tmp,'visible-boundary-oracle');
      my $mos=File::Spec->catdir($repo,qw(simulator mos6502));
      my $obj=File::Spec->catfile($mos,'mos6502.o');
      my($rc,$sig,$out,$err)=capture($ENV{CXX}||'c++','-std=c++17','-O2','-DILLEGAL_OPCODES',
         '-I',$mos,File::Spec->catfile($repo,qw(test vcs_frame_timing.cpp)),
         (-f$obj?$obj:File::Spec->catfile($mos,'mos6502.cpp')),'-o',$boundary_oracle);
      !$rc && !$sig or die "boundary oracle build failed\n$out$err";
   }
   my $input=$bin;
   if ($profile eq '2k') {
      # Mirror the physical 2K image, as the 6507 cartridge bus does.
      $input=File::Spec->catfile($tmp,'visible-boundary-2k.rom');
      open(my $fh,'>:raw',$input) or die "write $input: $!";
      my $rom=read_file($bin);
      print {$fh} $rom,$rom;
      close($fh) or die "close $input: $!";
   }
   my($rc,$sig,$out,$err)=capture($boundary_oracle,$input,'10','--released-inputs','--report-visible-boundaries','--require-safe-visible-boundaries');
   !$rc && !$sig or die "$source visible boundary failed\n$out$err";
}
if (defined($shard_index)) {
   my @selected;
   for my $i (0..$#examples) {
      push @selected,$examples[$i] if ($i % $shard_count) == ($shard_index - 1);
   }
   @examples=@selected;
   @examples or die "example shard $shard_index/$shard_count is empty\n";
}

for my $entry (@examples) {
   my($dir,$file)=@$entry;
   my $source=File::Spec->catfile($examples_root,$dir,$file);
   # A leaf may contain both automatic and interactive cartridge entry points.
   # Include the source stem so unsharded builds never overwrite another ROM.
   my $tag="$dir/$file"; $tag =~ s/\.c26\z//; $tag =~ s{[^A-Za-z0-9_.-]+}{__}g;
   my $bin=File::Spec->catfile($tmp,"$tag.bin");
   my $map=File::Spec->catfile($tmp,"$tag.map");
   my $profile=profile_from_source($source);
   my $source_text=source_closure_text($source);
   my @extra;
   push @extra,'-Wa,--illegals' if $file eq 'vcsc_diagnostic.c26' || $file eq 'chess.c26';
   # Pending mapper diagnostics still use an explicit fixed-inline opt-in until
   # their mapper profiles are migrated to the descriptor ABI.
   if ($source_text =~ m{renderers/enhanced_multisprite_asymmetric/enhanced_multisprite\.c26}) {
      # The asymmetric renderer owns its playfield rows; common retained-PF-row
      # data is never part of these cartridges.  NTSC's 192-line diagnostic also
      # moves blanking budget toward VBLANK for top-edge prepositioning.
      push @extra,'-DMULTISPRITE_NO_RETAINED_PF_ROWS';
      push @extra,'-DVCS_NTSC_EXTENDED_VBLANK' if $source_text =~ /include\s+"frame_ntsc\.c26"/;
   }
   if ($file eq 'bankswitching_diagnostic.c26' ||
       $file eq 'banked_standard_renderer.c26') {
      push @extra,'-DMAPPER_BANKS=2';
   } elsif ($profile eq '2k' || $profile eq 'f8' || $profile eq 'wf8' || $profile eq 'e7') {
      # The source-selected C26 mapper owns cartridge topology.
   } elsif ($profile eq 'cv' || $profile eq '4ksc' || $profile eq 'f8sc' || $profile eq 'f6' || $profile eq 'f6sc' || $profile eq 'f4' || $profile eq 'f4sc' || $profile eq 'fa' || $profile eq 'fa2' || $profile eq 'omni' || $profile eq 'jane' || $profile eq '0840' || $profile eq 'ua' || $profile eq 'uasw' || $profile eq '0fa0' || $profile eq 'e0' || $profile eq 'fe' || $profile eq 'wd' || $profile eq '3f' || $profile eq '3e' || $profile eq '3ex' || $profile eq 'fc' || $profile eq 'f0' || $profile eq 'dpc') {
      # C26 owns cartridge and cartridge-RAM topology.
   } elsif ($file eq 'fingerprint.c26') {
      push @extra,'-Wa,--illegals';
   } elsif ($file =~ /\Amultisprite_.*\.c26\z/ ||
            $source_text =~ /instantiate\s+"renderers\/multisprite\/multisprite\.c26"/) {
      push @extra,'-Wa,--illegals';
   } elsif ($file =~ /_unofficial_.*\.c26\z/ ||
            $source_text =~ /instantiate\s+"renderers\/all_five_unofficial\/all_five_unofficial\.c26"/) {
      push @extra,'-Wa,--illegals';
   }
   -f $source or die "missing editable example $source\n";
   my $source_dir=File::Spec->catdir($examples_root,$dir);
   my $local_startup=source_startup($source);
   if (defined($local_startup)) {
      # Public wrappers may reuse a scene whose source-adjacent startup lives
      # beside the canonical source rather than beside the wrapper. Follow the
      # include closure so the direct-driver smoke matches the public Makefile.
      push @extra,'-nostdlib';
   }
   my @cmd=($driver,'-I',$vcs,'-I',$source_dir,'-Map',$map,@extra);
   # Renderer/source assembly operands must follow the C source. Move any trailing .s26
   # operand after the example while leaving compiler/linker options in place.
   my @renderer=grep { /\.s26\z/ } @cmd;
   @cmd=grep { !/\.s26\z/ } @cmd;
   if ($file eq 'banked_standard_renderer.c26') {
      push @renderer,File::Spec->catfile(
         $vcs,qw(renderers standard_4k_ntsc standard_4k_ntsc_renderer.s26));
   }
   if ($file eq 'vcsc_diagnostic.c26') {
      push @renderer,File::Spec->catfile($source_dir,'diagnostic_boot.s26');
   } elsif (defined($local_startup)) {
      push @renderer,$local_startup;
   }
   push @cmd,$source,@renderer,'-o',$bin;
   my($rc,$sig,$out,$err)=capture(@cmd);
   $rc==0 && !$sig or die "$dir build failed\nstdout:\n$out\nstderr:\n$err";
   without_cartridge_usage($out) eq '' or die "$dir wrote unexpected stdout:\n$out";
   $err eq '' or die "$dir wrote stderr:\n$err";
   my $rom=read_file($bin);
   check_visible_boundary($profile,$bin,$source);
   print {$manifest_fh} join("\t",File::Spec->abs2rel($source,$repo),$profile,$bin),"\n" if defined($manifest);
   my $tigervision_banks=tigervision_bank_count_from_source($source_text);
    # The 3E+ diagnostic instantiates seven standard banks and declares its
    # segment-0 font bank separately. The example's complete image is 8 KiB.
   my $expected_size = ($file eq 'bankswitching_diagnostic.c26' ||
                        $file eq 'banked_standard_renderer.c26') ? 8192
       : $profile eq '3eplus' ? 8192
      : defined($tigervision_banks) ? ($tigervision_banks < 0 ? 4096 * -$tigervision_banks : 2048 * $tigervision_banks)
      : ($profile eq '2k' || $profile eq 'cv') ? 2048
      : ($profile eq 'f8' || $profile eq 'f8sc' || $profile eq 'wf8' || $profile eq '0840' || $profile eq 'ua' || $profile eq 'uasw' || $profile eq '0fa0' || $profile eq 'e0' || $profile eq 'fe' || $profile eq 'wd') ? 8192
      : $profile eq 'dpc' ? 10495
      : $profile eq 'fa' ? 12288
      : $profile eq 'fa2' ? 28672
      : ($profile eq 'f6' || $profile eq 'f6sc' || $profile eq 'jane' || $profile eq 'e7') ? 16384
      : ($profile eq 'f4' || $profile eq 'f4sc' || $profile eq 'omni') ? 32768
      : ($profile eq 'f0' || $profile eq 'eff') ? 65536
      : 4096;
   length($rom)==$expected_size
      or die "$dir produced ".length($rom)." bytes, expected $expected_size\n";
   my %known_signature=map { $_=>1 } (
      "2K\0\0", "4K\0\0", "4KSC", "F8\0\0", "F8SC", "WF8\0", "F6\0\0", "F6SC",
       "F4\0\0", "F4SC", "FA\0\0", "FA2\0", "CV\0\0", "OMNI", "JANE", "0840", "UA\0\0", "UASW", "0FA0", "E0\0\0", "E7\0\0", "EFF\0", "FE\0\0", "WD\0\0", "3F\0\0", "3E\0\0", "3E+\0", "FC\0\0", "F0\0\0", "DPC\0",
   );
   # Most profiles keep signature/vectors at the physical image tail. DPC
   # appends non-CPU-addressable display/poly data after its two F8 program
    # banks, so its signature and vectors remain at the end of program bank 1.
    # 3E+ keeps its signature at the image tail and boots from bank 0's vectors.
    my $signature_offset = $profile eq 'dpc' ? 0x1ff8 : $expected_size - 8;
   my $vector_offset = $profile eq 'dpc' ? 0x1ffa : $profile eq '3eplus' ? 0x03fa : $expected_size - 6;
   my $tail_signature=substr($rom,$signature_offset,4);
    if ($profile eq '2k' || $profile eq '4k') {
       $tail_signature eq uc($profile) . "\0\0"
          or die "$dir missing $profile cartridge signature\n";
    }
    if ($profile eq '3eplus') {
       $tail_signature eq "3E+\0" or die "$dir missing 3E+ cartridge signature\n";
    }
   my($nmi,$reset,$irq)=unpack('v3',substr($rom,$vector_offset,6));
   if ($known_signature{$tail_signature}) {
      for my $v ($reset,$irq) {
         my $in_rom = $profile eq 'jane'
            ? ($v>=0xd000 && $v<=0xdfff)
            : ($profile eq '3f' || $profile eq '3e')
            ? ($v>=0x1800 && $v<=0x1fff)
             : $profile eq '3eplus'
             ? ($v>=0x1c00 && $v<=0x1fff)
            : $profile eq 'e0'
            ? ($v>=0x1c00 && $v<=0x1fff)
            : $profile eq 'e7'
            ? ($v>=0x1a00 && $v<0x1fe0)
            : $profile eq 'fe'
            ? ($v>=0xd000 && $v<=0xdfff)
            : ($v>=0xf000 && $v<=0xffff);
         $in_rom or die sprintf("%s vector %04X is outside ROM\n",$dir,$v);
      }
   } else {
      for my $v ($nmi,$reset,$irq) {
          ($v>=0xf000 && $v<=0xffff) or die sprintf("%s vector %04X is outside ROM\n",$dir,$v);
      }
   }
}

# Every editable example ROM is also part of the disassembler integration
# corpus.  Reuse the same shard-local binaries we just compiled so this adds
# byte-exact disassemble/reassemble coverage without rebuilding the examples a
# second time.  Keep the verifier's verbose per-ROM MD5 output buffered unless
# it fails; the public shard output remains compact and deterministic.
my $roundtrip_out=File::Spec->catdir($tmp,'disassembler-roundtrip');
my($rt_rc,$rt_sig,$rt_out,$rt_err)=capture($^X,$roundtrip,$tmp,$roundtrip_out);
$rt_rc==0 && !$rt_sig or die "example disassembler round trip failed\nstdout:\n$rt_out\nstderr:\n$rt_err";
$rt_err eq '' or die "example disassembler round trip wrote stderr:\n$rt_err";
my $expected_roundtrips=scalar(@examples);
$rt_out =~ /Summary:\s+\Q$expected_roundtrips\E passed, 0 failed, \Q$expected_roundtrips\E total\n\z/
   or die "unexpected example disassembler round-trip summary:\n$rt_out";

if (defined($shard_index)) {
   print "vcs_examples_build shard $shard_index/$shard_count ok: ".scalar(@examples).
      " of $all_example_count recursively discovered editable examples compile, link, and round-trip\n";
}
else {
   print "vcs_examples_build ok: all recursively discovered editable examples compile, link, and round-trip\n";
}
