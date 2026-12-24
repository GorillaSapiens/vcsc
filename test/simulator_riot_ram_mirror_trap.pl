#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 60
# expectexit: 0
# expectstdout: simulator_riot_ram_mirror_trap ok
use strict;
use warnings;
use Cwd qw(abs_path);
use File::Spec;
use IPC::Open3;
use Symbol qw(gensym);

my($repo,$tmp)=@ARGV; die "usage\n" unless defined $repo && defined $tmp;
$repo=abs_path($repo); $tmp=abs_path($tmp);
my$sim=File::Spec->catfile($repo,qw(simulator vcsc-sim));

sub slurp_fh { my($f)=@_; local $/; return <$f> // ''; }
sub capture { my(@c)=@_; my$e=gensym; my$p=open3(my$i,my$o,$e,@c); close$i; my$so=slurp_fh($o); my$se=slurp_fh($e); waitpid($p,0); return($?>>8,$?&127,$so,$se); }
sub save { my($p,$d)=@_; open my$f,'>:raw',$p or die $!; print $f $d; close $f or die $!; }
sub hexrec {
   my($addr,$type,$data)=@_;
   my @b=(scalar(@$data), ($addr>>8)&0xFF, $addr&0xFF, $type, @$data);
   my $sum=0; $sum=($sum+$_)&0xFF for @b;
   my $ck=(-$sum)&0xFF;
   return sprintf(":%s%02X\n", join('', map{sprintf('%02X',$_)} @b), $ck);
}

# Program at $2000:
#   LDA #$55; STA $0180; LDA $0080; TAX; LDA #$FF; LDY #$00; JSR $FFFF
my @prog = (
   0xA9,0x55,          # LDA #$55
   0x8D,0x80,0x01,     # STA $0180
   0xAD,0x80,0x00,     # LDA $0080
   0xAA,               # TAX
   0xA9,0xFF,          # LDA #$FF
   0xA0,0x00,          # LDY #$00
   0x20,0xFF,0xFF,     # JSR $FFFF (dispatch)
   0x00,               # BRK
);
my $hex = '';
$hex .= hexrec(0x2000,0x00,\@prog);
$hex .= hexrec(0xFFFC,0x00,[0x00,0x20]); # reset vector
$hex .= hexrec(0x0000,0x01,[]);
my $hexpath = File::Spec->catfile($tmp,'mirror.hex');
save($hexpath,$hex);

# Without mirror: $80 and $180 are separate, so LDA $0080 keeps its original value.
my($rc,$sig,$out,$err)=capture($sim,'--trace=0x20',$hexpath);
$rc==255 && !$sig or die "non-mirror run failed rc=$rc sig=$sig\n$out$err";
$out =~ /dispatch ff 00FF/ or die "expected separate $80/$180 without mirror\n$out$err";

# With mirror: $80 and $180 overlap, so LDA $0080 reads $55.
($rc,$sig,$out,$err)=capture($sim,'--trace=0x20','--mirror-riot-ram',$hexpath);
$rc==0x55 && !$sig or die "mirror run failed rc=$rc sig=$sig\n$out$err";
$out =~ /dispatch ff 0055/ or die "expected mirrored $80/$180 with --mirror-riot-ram\n$out$err";

# Trap on write to stack/RAM mirror range catches the STA $0180.
($rc,$sig,$out,$err)=capture($sim,'--mirror-riot-ram','--trap-write=0x0180-0x01FF',$hexpath);
$rc==1 && !$sig or die "trap-write should fail\n$out$err";
$err =~ /trapped write at \$0180 \(range \$0180-\$01FF\)/ or die "missing trap-write diagnostic\n$out$err";

# Trap on read also works.
($rc,$sig,$out,$err)=capture($sim,'--mirror-riot-ram','--trap-read=0x0080',$hexpath);
$rc==1 && !$sig or die "trap-read should fail\n$out$err";
$err =~ /trapped read at \$0080 \(range \$0080-\$0080\)/ or die "missing trap-read diagnostic\n$out$err";

print "simulator_riot_ram_mirror_trap ok\n";
