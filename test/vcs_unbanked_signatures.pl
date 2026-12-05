#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 45
# expectstdout: unbanked mapper signatures and vectors ok
# expectexit: 0
# CC0-1.0. Independent linked-byte checks for the public unbanked profiles.
use strict;
use warnings;
use File::Path qw(make_path);
my ($repo,$out)=@ARGV;
make_path($out);
sub load {
   open my $f,'<:raw',$_[0] or die "$!: $_[0]";
   return do {local $/; <$f>};
}
for my $profile (qw(2K 4K)) {
   my $size=$profile eq '2K' ? 2048 : 4096;
   my $base=65536-$size;
   my $source="$out/$profile.c26";
   open my $f,'>',$source or die $!;
   print {$f} "include \"$profile/mapper.c26\"\nvoid main(void) {\n   while (1) {\n   }\n}\n";
   close $f or die $!;
   system("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",'-Map',"$out/$profile.map",
      $source,'-o',"$out/$profile.bin")==0 or die "$profile build failed";
   my $rom=load("$out/$profile.bin");
   my $map=load("$out/$profile.map");
   length($rom)==$size or die "$profile image size changed";
   substr($rom,$size-8,4) eq "$profile\0\0" or die "$profile tail signature missing";
   for my $vector (['__reset',4],['__weak___irqbrk',2]) {
      my ($name,$offset)=@$vector;
      $map =~ /^\s+\$([0-9A-Fa-f]{4})\s+\Q$name\E\s/m or die "missing $name";
      my $address=hex($1);
      $address>=$base && $address<65528 or die "$profile vector target outside ordinary ROM";
      unpack('v',substr($rom,$size-$offset,2))==$address
         or die "$profile signature overwrote $name vector";
   }
   $map =~ /rom\s+start=\$[0-9A-Fa-f]+ size=\$([0-9A-Fa-f]+)/
      or die "$profile ROM region missing";
   hex($1)==$size-8 or die "$profile signature storage is still allocatable";
}
print "unbanked mapper signatures and vectors ok\n";
