#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 240
# expectstdout: BEF ordered matrices passed
# expectexit: 0
use strict;
use warnings;
use Cwd qw(abs_path);
use File::Copy qw(copy);
use File::Path qw(make_path);
use File::Spec;

sub read_file {
   my ($path)=@_;
   open(my $fh,'<:raw',$path) or die "read $path: $!\n";
   local $/;
   return <$fh>;
}

sub symbol {
   my ($map,$name)=@_;
   $map =~ /^\s*\$([0-9A-F]{4})\s+\Q$name\E\b/m or die "missing $name\n";
   return hex($1);
}

sub dump_at {
   my ($label,$sim,$bin,$map,$start,$bank,$pc,@extra)=@_;
   my @cmd=($sim,"--map=$map","--start-bank=$start","--pc-bank=$bank",
      sprintf('--stop-pc=0x%04X',$pc),'--dump-on-stop',@extra,$bin);
   open(my $fh,'-|',@cmd) or die "launch $label: $!\n";
   my %mem;
   while (my $line=<$fh>) {
      next unless $line =~ /^:([0-9A-F]{2})([0-9A-F]{4})00([0-9A-F]+)[0-9A-F]{2}$/;
      my ($len,$addr,$data)=(hex($1),hex($2),$3);
      for my $i (0..$len-1) { $mem{$addr+$i}=hex(substr($data,2*$i,2)); }
   }
   close($fh) && %mem or die "$label didn't reach its bank-qualified checkpoint\n";
   return \%mem;
}

sub check_bytes {
   my ($label,$mem,$addr,@bytes)=@_;
   for my $byte (@bytes) {
      my $got=$mem->{$addr};
      defined($got) && $got==$byte or die sprintf('%s: at $%04X expected %02X, got %s',
         $label,$addr,$byte,defined($got) ? sprintf('%02X',$got) : 'no byte')."\n";
      ++$addr;
   }
}

my ($repo,$tmp)=@ARGV;
$repo=abs_path($repo) // die "resolve repository\n";
make_path($tmp);
$tmp=abs_path($tmp) // die "resolve temporary directory\n";
require File::Spec->catfile($repo,qw(test bef_matrix_test_lib.pl));
my $sim=File::Spec->catfile($repo,qw(simulator vcsc-sim));
my $source=bef_example_dir($repo);
my $example=File::Spec->catdir($tmp,'bef');
make_path($example);
for my $name (qw(Makefile bef_diagnostic.c26 display.c26 matrix.c26
                 status_font.c26 cart_type_font.c26 guard_kernel.s26 make_guard.pl make_matrix.pl)) {
   copy(File::Spec->catfile($source,$name),File::Spec->catfile($example,$name))
      or die "copy $name: $!\n";
}
for my $name (qw(splash.c26 poison_font.c26)) {
   copy(File::Spec->catfile($source,'..',$name),File::Spec->catfile($tmp,$name))
      or die "copy $name: $!\n";
}
# Keep BUILD_DIR at its default, but leave the generated files in the fixture.
my @make=('make','--no-print-directory','-C',$example,"ROOT=$repo");
system(@make)==0 or die "default BEF build failed\n";

# Record the actual play commands without needing a display or human input.
my $stella=File::Spec->catfile($tmp,'record-stella');
open(my $launcher,'>',$stella) or die "write $stella: $!\n";
print {$launcher} <<'SH';
#!/bin/sh
printf '%s\n' "$*" >> "$BEF_PLAY_LOG"
SH
close($launcher) && chmod(0755,$stella) or die "prepare $stella: $!\n";
my $play_log=File::Spec->catfile($tmp,'play.log');
unlink($play_log) or die "remove $play_log: $!\n" if -e $play_log;
{
   local $ENV{BEF_PLAY_LOG}=$play_log;
   system(@make,"STELLA=$stella",'STELLA_SPEED=1234','play')==0
      or die "BEF play failed\n";
}
my $play=join('',map {
   my $bin=File::Spec->catfile($example,lc($_).'_diagnostic.bin');
   "-dev.tv.jitter 0 -basedir $example -speed 1234 -userdir $example -bs $_ $bin\n";
} sort map { $_->[0] } bef_profiles());
read_file($play_log) eq $play or die "BEF play did not launch each variant in order\n";

for my $profile (bef_profiles()) {
   my ($mapper,$banks)=@$profile;
   my $sc=$mapper =~ /SC$/;
   my ($bin,$map_path)=bef_matrix_paths($example,$profile);
   my $map=read_file($map_path);
   my $rom=read_file($bin);
   my $common=substr($rom,0xD00,0x1F0);
   for my $physical (0..$banks-1) {
      my $offset=$physical*4096;
      substr($rom,$offset+0xD00,0x1F0) eq $common &&
      ord(substr($rom,$offset+0xEF0,1))==($physical ^ 0xA5)
         or die "$mapper reset guard or identity differs in file bank $physical\n";
   }
   $map =~ /^\s*common-offset=\$F00\b.*\bused=\$048\b.*\btarget-passing=inline\s+generic-jsr=\$048\s+entries=0\s+jmp=0\s+jsr=0\b/m &&
   $map !~ /^\s+JSR entry=/m or die "$mapper did not use only the fixed generic inline-target block\n";
   my %pairs;
   while ($map =~ /^\s+EDGE source_entry(\d+) -> call_target(\d+)\b([^\n]*)/mg) {
      my ($from,$to,$meta)=($1,$2,$3);
      $from<$banks && $to<$banks && !$pairs{"$from,$to"}++ &&
         (($meta =~ /\bbank-bridge=yes\b/ ? 1 : 0) == ($from != $to ? 1 : 0))
         or die "$mapper wrong call edge $from -> $to\n";
   }
   keys(%pairs)==$banks*$banks or die "$mapper missing ordered call edges\n";
   my %sym=map { $_=>symbol($map,$_) } qw(main draw_result failure current_source
      current_destination source_seen call_count call_return nested_count stack_before stack_after);
   for my $physical (0..$banks-1) {
      my $label="$mapper startup $physical";
      my $mem=dump_at($label,$sim,$bin,$map_path,$physical,$banks-1,$sym{main});
      check_bytes($label,$mem,$sym{call_count},0,0);
   }

   my @lifecycle;
   if ($sc) {
      $map =~ /^\s*cartram\s+used=128 bytes\b.*\bobjects=128 bytes\b/m
         or die "$mapper does not test all cartridge RAM\n";
      @lifecycle=('--split-fill=0xA7',sprintf('--reset-on-pc=0x%04X',$sym{draw_result}));
   }
   my $mem=dump_at($mapper,$sim,$bin,$map_path,0,$banks-16,$sym{draw_result},@lifecycle);
   check_bytes($mapper,$mem,$sym{failure},0);
   check_bytes($mapper,$mem,$sym{call_count},($banks*$banks)&255,($banks*$banks)>>8);
   check_bytes($mapper,$mem,$sym{call_return},0x40+$banks-1,0x5A);
   check_bytes($mapper,$mem,$sym{current_source},$banks);
   check_bytes($mapper,$mem,$sym{current_destination},$banks);
   check_bytes($mapper,$mem,$sym{source_seen},$banks-1);
   check_bytes($mapper,$mem,$sym{nested_count},1);
   check_bytes($mapper,$mem,$sym{stack_after},$mem->{$sym{stack_before}});
   if ($sc) {
      for my $probe ([bss_head=>0,0xC3], [data_head=>0,0x3C], [count=>0,0x69,0x96],
                     [bss=>0,0x69], [bss=>122,0xA6], [data_tail=>0,0x69]) {
         my ($name,$offset,@expected)=@$probe;
         my $read=symbol($map,"diagnostic_superchip_$name")+$offset;
         check_bytes($mapper,$mem,$read,@expected);
         check_bytes($mapper,$mem,$read-0x80,@expected);
      }
   }
}

print "BEF ordered matrices passed\n";
