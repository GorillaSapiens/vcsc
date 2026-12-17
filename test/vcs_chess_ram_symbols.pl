#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 180
# expectstdout: chess RAM symbols preserve exact ROM bytes
# expectexit: 0
use strict;use warnings;use Cwd qw(abs_path);use File::Find;use File::Basename qw(dirname);use File::Path qw(make_path);
use FindBin;use lib $FindBin::Bin;use ExampleAssembly qw(assembly_statements);
my($repo,$out)=@ARGV;$repo=abs_path($repo);make_path($out);$out=abs_path($out);
my$example="$repo/examples/06_games/chess";
sub load{open my$f,'<:raw',$_[0]or die"$_[0]: $!";local$/;return<$f>}
sub save{make_path(dirname($_[0]));open my$f,'>:raw',$_[0]or die$!;print$f $_[1];close$f or die$!}
sub run{open my$f,'-|',@_ or die$!;local$/;my$s=<$f>//'';close$f or die"@_ failed\n$s";}
my%value;my$layout=load("$example/ram_layout.c26");
for my$port ([RAM=>0x3e],[ROM=>0x3f]){
 my($kind,$address)=@$port;my$name="CHESS_${kind}_SELECT";
 $layout=~/uint8_t \Q$name\E\s*\@\[none\/0x([0-9a-f]+)\];/i
  or die"missing shared C26/assembly $kind selector";
 $value{$name}=hex($1);
 $value{$name}==$address or die"$kind selector hardware address changed";
}
$layout=~/enum ChessSearchLayout\s*\{\s*CHESS_SEARCH_LAST_PLY_VALUE\s*:=\s*(\d+)\s*,\s*CHESS_REVERSAL_OFFSET\s*:=\s*(\d+)\s*\};/
 or die'missing shared search-slot or reversal-history constant';
my($last_ply,$reversal_offset)=(0+$1,0+$2);
$last_ply==6 or die'search cache must remain in the seventh search slot';
$reversal_offset==46 or die'reversal history must follow the root frame';
for my$statement(assembly_statements($layout)){
 next unless $statement=~/\A(CHESS_\w+) = (.+)\z/;
 my($name,$expr)=($1,$2);
  $expr=~s/\$([0-9a-f]+)/hex($1)/gei;
   $expr=~s/\bCHESS_SEARCH_LAST_PLY_VALUE\b/$last_ply/g;
   $expr=~s/\bCHESS_REVERSAL_OFFSET\b/$reversal_offset/g;
 $expr=~s/\b(CHESS_\w+)\b/exists$value{$1}?$value{$1}:die"unknown $1"/ge;
  $expr=~/\A\s*\d+(?:\s*[+*-]\s*\d+)*\s*\z/ or die"unsupported layout expression: $expr";
  $value{$name}=eval $expr;die$@ if$@;
}
keys(%value)==26 or die'RAM allocation definitions missing';
$value{CHESS_NODE_READ}==0x1000&&$value{CHESS_CACHE_READ}==0x1180&&$value{CHESS_CONTEXT_PHASE_WRITE}==0x15d2 or die'packed allocation changed';
$value{CHESS_REVERSAL_READ}==0x102e&&$value{CHESS_REVERSAL_WRITE}==0x142e or die'reversal history overlaps the root frame';
my$copy="$out/literal-source";
find({no_chdir=>1,wanted=>sub{
 return unless -f$_&&/\.(?:c26|pl|dot)\z/;
  my$relative=substr($_,length($example)+1);my$text=load($_);
  if($relative eq'ram_layout.c26'){
    # The reference C26 hardware objects have independent, literal addresses.
    $text.="\nuint8_t chess_literal_ram_select \@[none/0x3e];\n";
    $text.="uint8_t chess_literal_rom_select \@[none/0x3f];\n";
  }
 if($relative=~/\.c26\z/&&$relative ne'ram_layout.c26'){
  for my$statement(assembly_statements($text)){
   $statement!~/\A(?:lda|sta|ldx|stx|ldy|sty)\s+\$(?:1[0-7][0-9a-f]{2}|3[ef])\b/i or die"literal RAM/mapper operand in $relative";
  }
 }
 # Keep the canonical definitions and the generator that reads their bases.
 # Expand consumers independently to literal operands for a reference build.
   if($relative ne'ram_layout.c26'&&$relative ne'make_kernel.pl'){
     # C26 stores require an lvalue; assembly consumers still become literals.
     $text=~s/\bCHESS_RAM_SELECT(?=\s*:=)/chess_literal_ram_select/g;
     $text=~s/\bCHESS_ROM_SELECT(?=\s*:=)/chess_literal_rom_select/g;
    $text=~s/\bCHESS_SEARCH_LAST_PLY_VALUE\b/$last_ply/g;
    $text=~s/\bCHESS_REVERSAL_OFFSET\b/$reversal_offset/g;
  $text=~s/\b(CHESS_\w+)\b/exists$value{$1}?$value{$1}:$1/ge;
 }
 save("$copy/$relative",$text);
}},$example);
local$ENV{VCSC}="$repo/driver/vcsc";local$ENV{VCS_DIR}="$repo/libraries/vcs";
run($^X,"$example/build.pl","$out/symbolic");
run($^X,"$copy/build.pl","$out/literal");
load("$out/symbolic/vcs_chess.3e.bin")eq load("$out/literal/vcs_chess.3e.bin") or die'symbolic operands changed ROM bytes';
my$map=load("$out/symbolic/chess.map");my(@high,%bank);
for my$i(0..8){
 $map=~/BSS\.swapram\.__vcsc_noinit\$\.__vcsc_object\$chess_rank_$i\s+logical=\$([0-9a-f]+) swapram-bank=(\d+) swapram-offset=\$0000 size=\$0400/i or die"linker-owned rank $i";
 push@high,hex($1)>>8;$bank{$2}++ and die'duplicate rank bank';
}
$map=~/BSS\.swapram\.__vcsc_noinit\$\.__vcsc_object\$chess_work\s+logical=\$[0-9a-f]+ swapram-bank=(\d+) swapram-offset=\$0000 size=\$01D8/i or die'linker-owned work object';
!$bank{$1}&&keys(%bank)==9 or die'work/raster overlap';
$map=~/^\s+\$([0-9a-f]+)\s+ir_draw_banks\s+\//mi or die'bank relocation table';my$address=hex$1;
my$rom=load("$out/symbolic/vcs_chess.3e.bin");
my%opening_symbols;
for my$name(qw(ui_opening_seed ui_opening_green ui_opening_write ui_glyph ui_check)){
 $map=~/^\s+\$([0-9a-f]+)\s+\Q$name\E\s+\//mi or die"missing $name";
 $opening_symbols{$name}=hex($1);
}
$map=~/CODE\.bank1\.__vcsc_function\$ui_opening_seed\s+load=\$[0-9A-Fa-f]+\s+size=\$0010\b/
 && substr($rom,2048+($opening_symbols{ui_opening_seed}&2047),16) eq pack('C9vC5',
    0xa9,1,0x85,$opening_symbols{ui_glyph},0xa2,63,0xa9,70,0x20,$opening_symbols{ui_opening_write},
    0xa9,124,0x85,$opening_symbols{ui_check},0x60)
 && $map=~/^  EDGE ui_opening_seed -> ui_opening_write slots=1 [^\n]*$/m && $& !~ /bank-bridge=yes/
  or die'opening seed must fill through one direct frame before writing ui_check';
$map=~/CODE\.bank5\.__vcsc_function\$ui_opening_green\s+load=\$[0-9A-Fa-f]+\s+size=\$001B\b/
  && substr($rom,5*2048+($opening_symbols{ui_opening_green}&2047),27) eq pack('C9vC8vC3vC',
     0xa9,5,0x85,$opening_symbols{ui_glyph},0xa2,55,0xa9,198,0x20,$opening_symbols{ui_opening_write},
     0xca,0xe0,47,0xd0,0xf8,0xa2,57,0x20,$opening_symbols{ui_opening_write},
     0xa2,62,0x20,$opening_symbols{ui_opening_write},0x60)
  && $map=~/^  EDGE ui_opening_green -> ui_opening_write slots=1 [^\n]*$/m && $& !~ /bank-bridge=yes/
  or die'opening green must preserve its countdown and all three direct JSR sites';
my%candidate_symbols;
for my$name(qw(ai_control ai_read_piece ui_cursor ui_square)){
 $map=~/^\s+\$([0-9a-f]+)\s+\Q$name\E\s+\//mi or die"missing $name";
 $candidate_symbols{$name}=hex($1);
}
my$control=substr($rom,2*2048+($candidate_symbols{ai_control}&2047),672);
my$filter_call=pack('C7vC',0xa5,$candidate_symbols{ui_cursor},0x85,$candidate_symbols{ui_square},
     0xa0,2,0x20,$candidate_symbols{ai_read_piece},0xf0);
$map=~/CODE\.bank2\.__vcsc_function\$ai_control\s+load=\$[0-9A-Fa-f]+\s+size=\$02A0\b/
  && index($control,$filter_call)>=0
  && $map=~/^  EDGE ai_control -> ai_read_piece slots=1 [^\n]*$/m && $& !~ /bank-bridge=yes/
  or die'speculative candidate must branch on the mapped reader flags through one direct frame';
substr($rom,7*2048+($address&2047),9)eq pack('C*',@high) or die'bank table lost linker relocations';
($address&255)<=247 or die'indexed bank table crosses a page';
$map=~/^\s+ram\s+used=126 bytes .*objects=104 bytes hardware-stack=22 bytes/m or die'RIOT budget changed';
print"chess RAM symbols preserve exact ROM bytes\n";
