use strict;
use warnings;
use File::Copy qw(copy);
use File::Path qw(make_path);
use File::Spec;

sub bef_profiles {
   return ([EF=>16], [EFSC=>16], [DF=>32], [DFSC=>32], [BF=>64], [BFSC=>64]);
}

sub bef_example_dir {
   return File::Spec->catdir($_[0],qw(examples 07_diagnostics bankswitching bef));
}

sub copy_bef_example {
   my ($repo,$parent)=@_;
   my $source=bef_example_dir($repo);
   my $example=File::Spec->catdir($parent,'bef');
   make_path($example);
   for my $name (qw(Makefile bef_diagnostic.c26 display.c26 matrix.c26
                    status_font.c26 cart_type_font.c26 guard_kernel.s26 make_guard.pl make_matrix.pl)) {
      copy(File::Spec->catfile($source,$name),File::Spec->catfile($example,$name))
         or die "copy $name: $!\n";
   }
   copy(File::Spec->catfile($source,'..','splash.c26'),File::Spec->catfile($parent,'splash.c26'))
      or die "copy splash.c26: $!\n";
   return $example;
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
   my ($repo,$out,$profile)=@_;
   my ($mapper)=@$profile;
   my $dir=lc($mapper);
   my $build=File::Spec->catdir($out,$dir);
   make_path($build);
   my $bin=File::Spec->catfile($build,"${dir}_diagnostic.bin");
   system('make','--no-print-directory','-C',bef_example_dir($repo),"BUILD_DIR=$build",$bin)==0
      or die "build $mapper complete matrix failed\n";
   return bef_matrix_paths($build,$profile);
}

1;
