#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 180
# expectstdout: fixed-window symbolic relocations ok
# expectexit: 0
use strict;use warnings;use File::Path qw(make_path);use IPC::Open3;use Symbol qw(gensym);
my($repo,$out)=@ARGV;make_path($out);
sub load{open my$f,'<:raw',$_[0]or die$!;local$/;return<$f>}
sub save{open my$f,'>',$_[0]or die$!;print $f $_[1];close$f or die$!}
sub capture{my$err=gensym;my$pid=open3(my$in,my$stdout,$err,@_);close$in;local$/;my$a=<$stdout>//'';my$b=<$err>//'';waitpid($pid,0);return($?,$a,$b)}
sub symbol{my($map,$name)=@_;$map=~/^\s+\$([0-9a-fA-F]+)\s+\Q$name\E\s+\//m or die"missing $name";return hex$1}
my$body=<<'C26';
uint8_t visits;
uint8_t failure;
uint8_t saved_stack;
uint8_t ram_jump[3];
bank3 const uint8_t resident_data[2] := {90,165};
bank3 void resident(void) { asm inc.z visits; }
bank3 void resident_tail(void) { asm inc.z visits; }
bank3 void resident_restore(void) {
    asm inc.z visits;
    asm lda #1;asm sta $3f;
    asm lda #0;asm sta $3f;
}
bank3 void resident_switch(void) {
    asm lda #1;asm sta $3f;
}
void automatic_probe(void) {
    asm lda resident_data + 1;asm cmp #165;asm beq @ok;asm inc.z failure;asm @ok:;
}
bank0 void lower(void) {
    asm lda resident_data;asm cmp #90;asm beq @data_ok;asm inc.z failure;asm @data_ok:;
    resident();
    asm jsr resident;asm .banktarget resident;
    resident_restore();
    resident_switch();
    asm jmp resident_tail;
}
bank1 void copied_template(void) {
    asm lda template + 1;asm cmp #<resident;asm beq @low_ok;asm inc.z failure;asm @low_ok:;
    asm lda template + 2;asm cmp #>resident;asm beq @high_ok;asm inc.z failure;asm @high_ok:;
    asm ldx #2;asm @copy:;asm lda template,x;asm sta.zx ram_jump,x;asm dex;asm bpl @copy;
    asm jsr ram_jump;
    asm rts;
    asm template:;asm .export template;asm .byte $4c,<resident,>resident;
    asm resident_word:;asm .export resident_word;asm .word resident;
}
bank3 void main(void) {
    failure := 0;visits := 0;
    asm tsx;asm stx.z saved_stack;
    lower();copied_template();automatic_probe();
    asm tsx;asm cpx.z saved_stack;asm beq @stack_ok;asm inc.z failure;asm @stack_ok:;
    asm lda.z visits;asm cmp #5;asm beq @done;asm inc.z failure;asm @done:;
    asm simulator_done:;asm .export simulator_done;asm jmp simulator_done;
}
C26
for my$mapper(qw(3F 3E 3EX)){
 my$base="$out/".lc$mapper;my$source="instantiate \"$mapper/mapper.c26\" as mapper (VCS_${mapper}_BANKS:=4)\n$body";
 save("$base.c26",$source);
 my($rc,$stdout,$err)=capture("$repo/driver/vcsc",'-I',"$repo/libraries/vcs",'-Map',"$base.map","$base.c26",'-o',"$base.bin");
 !$rc or die"$mapper fixed references failed: $stdout$err";
 my$map=load("$base.map");my$rom=load("$base.bin");
 $map=~/CODE\.__vcsc_function\$automatic_probe\s+load=.*?component=(\d+)/ or die'auto source component';my$auto_component=$1;
 $map=~/RODATA\.bank3\.__vcsc_object\$resident_data\s+load=.*?component=(\d+)/ or die'fixed data component';
 $auto_component!=$1 or die"$mapper automatic source was unnecessarily pinned to fixed data";
 length($rom)==8192 or die'cartridge size';
 my$callee=symbol($map,'resident');my$template=symbol($map,'template');
 my$bytes=substr($rom,2048+$template-0x1000,3);
 $bytes eq pack('Cv',0x4c,$callee)or die"$mapper symbolic low/high bytes were not resolved to fixed ROM";
 substr($rom,2048+symbol($map,'resident_word')-0x1000,2)eq pack('v',$callee)or die"$mapper symbolic word did not resolve";
 my$lower=symbol($map,'lower');
   $map=~/CODE\.bank0\.__vcsc_function\$lower\s+load=\$[0-9a-fA-F]+\s+size=\$001C\b/
     or die"$mapper resident payload was not removed from the source layout";
   my$code=substr($rom,$lower-0x1000,28);
  # A mapper-neutral resident leaf now permits genuine payload removal. Require
   # both adjacent direct JSRs and the restoring C26 call: merely
  # redirecting the inline call while leaving its payload would fail this check
  # and the independent execution witness below.
   my$direct=index($code,pack('CvCvCv',0x20,$callee,0x20,$callee,0x20,symbol($map,'resident_restore')));
   $direct>=0 or die"$mapper C26/explicit resident calls or restoring C26 call were not direct";
   my$bundle=substr($code,$direct+9,6);
   ord(substr($bundle,0,1))==0x20 &&
      substr($bundle,3,3)eq pack('vC',symbol($map,'resident_switch'),0xff) &&
      substr($bundle,0,3)ne pack('Cv',0x20,symbol($map,'resident_switch'))
      or die"$mapper mapping-changing C26 call lost its required bridge";
   substr($code,$direct+15,3)eq pack('Cv',0x4c,symbol($map,'resident_tail'))
      or die"$mapper fixed tail JMP was not direct";
 ($rc,$stdout,$err)=capture("$repo/simulator/vcsc-sim",'--map',"$base.map",sprintf('--stop-pc=0x%04x',symbol($map,'simulator_done')),'--dump-on-stop',"$base.bin");
 !$rc&&!length($err)or die"$mapper execution failed: $stdout$err";
 my%memory;for(split/\n/,$stdout){next unless/^:([0-9a-fA-F]{2})([0-9a-fA-F]{4})00([0-9a-fA-F]+)/;my($n,$a,$b)=(hex$1,hex$2,$3);$memory{$a+$_}=hex substr($b,2*$_,2)for 0..$n-1;}
  defined($memory{symbol($map,'failure')})&&$memory{symbol($map,'failure')}==0&&$memory{symbol($map,'visits')}==5 or die"$mapper fixed/RAM execution witness failed";
 # Direction matters: a fixed-bank source cannot assume a lower bank is mapped.
 for my$bad('jmp lower','lda switched_data'){
  my$negative=$source;$negative=~s/asm inc\.z visits;/asm $bad;/;
  $negative.="\nbank2 const uint8_t switched_data[1] := {17};\n";
  save("$base-bad.c26",$negative);
  ($rc,$stdout,$err)=capture("$repo/driver/vcsc",'-I',"$repo/libraries/vcs","$base-bad.c26",'-o',"$base-bad.bin");
  $rc&&$err=~/(cross-bank|contradictory pins)/ or die"$mapper unsafe reverse reference accepted: $stdout$err";
 }
  my$range=$source;$range=~s/    resident\(\);/    asm bne resident;/ or die'branch range fixture';
 save("$base-range.c26",$range);
 ($rc,$stdout,$err)=capture("$repo/driver/vcsc",'-I',"$repo/libraries/vcs","$base-range.c26",'-o',"$base-range.bin");
 $rc&&$err=~/(branch|range|displacement)/i or die"$mapper out-of-range visible branch accepted: $stdout$err";
}
print"fixed-window symbolic relocations ok\n";
