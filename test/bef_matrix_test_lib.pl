use strict;
use warnings;
use File::Path qw(make_path);
use File::Spec;

sub bef_profiles {
   return ([EF=>16], [EFSC=>16], [DF=>32], [DFSC=>32], [BF=>64], [BFSC=>64]);
}

sub build_bef_matrix_rom {
   my ($repo,$out,$profile,$poisoned)=@_;
   my ($mapper,$banks)=@$profile;
   my $dir=lc($mapper);
   my $src=File::Spec->catdir($repo,qw(examples 07_diagnostics bankswitching),$dir);
   my $build=File::Spec->catdir($out,$poisoned ? "$dir-poisoned" : $dir);
   make_path($build);
   my $bin=File::Spec->catfile($build,"${dir}_diagnostic.bin");
   my $map=File::Spec->catfile($build,"${dir}_diagnostic.map");
   system('make','--no-print-directory','-C',$src,"BUILD_DIR=$build",
      'VCSC_FLAGS='.($poisoned ? '-DPOISONED_RESULT' : ''),'all')==0
      or die "build $mapper complete matrix failed\n";
   -s $bin == $banks*4096 or die "$mapper matrix has incorrect ROM size\n";
   return ($bin,$map);
}

1;
