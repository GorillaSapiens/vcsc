use strict;
use warnings;
use File::Path qw(make_path);
use File::Spec;

sub bef_profiles {
   return ([EF=>16], [EFSC=>16], [DF=>32], [DFSC=>32], [BF=>64], [BFSC=>64]);
}

sub bef_example_dir {
   return File::Spec->catdir($_[0],qw(examples 07_diagnostics bankswitching bef));
}

sub bef_matrix_paths {
   my ($build,$profile)=@_;
   my ($mapper,$banks)=@$profile;
   my $stem=lc($mapper).'_diagnostic';
   my $bin=File::Spec->catfile($build,"$stem.bin");
   my $map=File::Spec->catfile($build,"$stem.map");
   -s $bin == $banks*4096 or die "$mapper matrix has incorrect ROM size\n";
   return ($bin,$map);
}

sub build_bef_matrix_rom {
   my ($repo,$out,$profile,$poisoned)=@_;
   my ($mapper)=@$profile;
   my $dir=lc($mapper);
   my $build=File::Spec->catdir($out,$poisoned ? "$dir-poisoned" : $dir);
   make_path($build);
   my $bin=File::Spec->catfile($build,"${dir}_diagnostic.bin");
   system('make','--no-print-directory','-C',bef_example_dir($repo),"BUILD_DIR=$build",
      'VCSC_FLAGS='.($poisoned ? '-DPOISONED_RESULT' : ''),$bin)==0
      or die "build $mapper complete matrix failed\n";
   return bef_matrix_paths($build,$profile);
}

1;
