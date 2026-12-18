#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# timeout: 2400
# expectstdout: vcs_chess_ui ok
# expectexit: 0
use strict;use warnings;
my($repo,$tmp)=@ARGV;
my@cases=(['normal',0,0,0,0,0],['bw',1,0,0,0,0],['move',0,1,0,0,0],['flip',0,0,1,0,0],['accents',0,0,0,1,0],['accents-bw',1,0,0,1,0]);
for my$view(0,1){for my$mode(1..4){push@cases,["special-$view-$mode",$view,0,0,0,$mode];}}
push@cases,['reset',0,0,0,0,0,1],['reset-bw',1,0,0,0,0,1];
push@cases,['reset-round-trip',0,0,0,0,0,2],['reset-round-trip-bw',1,0,0,0,0,2];
for my$view(0,1){for my$choice(1..4){push@cases,["promotion-$view-$choice",$view,0,0,0,0,0,$choice];}}
for my$view(0,1){for my$file(1,2){push@cases,["hover-$view-$file",$view,0,0,0,0,0,0,$file];}}
my @jobs;
for my$case(@cases){push @jobs, [$case->[0], sub {
  local@ENV{qw(FLIPPED TEST_UI TEST_FLIP TEST_ACCENTS TEST_SPECIAL TEST_RESET TEST_PROMOTION TEST_HOVER)}=@$case[1..8];
 open my$f,'-|',$^X,"$repo/test/chess/build_ui.pl",$repo,"$tmp/$case->[0]"or die$!;
 local$/;my$result=<$f>//'';close$f or die"independent UI $case->[0] failed\n$result";
 $result=~/independent UI: 86400 exact pixels, full nine-row artwork, \d+ stable 262-line frames: ok/ or die"missing native evidence\n$result";
 $result=~/Native splash progress: \d+ frames, all 16 cells in order: ok/ or die"missing native splash progress evidence\n$result";
 if($case->[2]||$case->[5]||$case->[7]){$result=~/Fixture controls: .*65536 state combinations, exact inputs and preserved scratch: ok/ or die"missing fixture input truth table\n$result";}
 if($case->[0]eq'normal'){$result=~/independent UI CPU: .*: ok/&&$result=~/Rules ROM: 40960 candidate moves/&&$result=~/Promotion: .*: ok/&&$result=~/Special moves: .*: ok/&&$result=~/RESET: .*: ok/ or die"missing CPU evidence\n$result";}
}];}
for my$view(0,1){for my$level(0..6){
 push @jobs, ["level-$view-$level", sub {
  local$ENV{TEST_LEVEL}=$level;local$ENV{FLIPPED}=$view;
 open my$f,'-|',$^X,"$repo/test/chess/build_ui.pl",$repo,"$tmp/level-$view-$level"or die$!;
 local$/;my$result=<$f>//'';close$f or die"native level corner failed\n$result";
  $result=~/independent UI: 86400 exact pixels, full nine-row artwork, \d+ stable 262-line frames: ok/ or die$result;
 }];}}

# Each fixture owns its output directory and reserves its own X display. Run
# two at a time so serial builds don't exhaust the existing matrix deadline.
my %active;
my @failed;
while (@jobs || %active) {
   while (@jobs && keys(%active) < 2 && !@failed) {
      my ($name, $run) = @{shift @jobs};
      my $pid = fork();
      defined $pid or die "fork UI fixture $name: $!\n";
      if (!$pid) {
         $run->();
         exit 0;
      }
      $active{$pid} = $name;
   }
   last unless %active;
   my $pid = wait();
   $pid >= 0 && exists $active{$pid} or die "wait for UI fixture: $!\n";
   my $status = $?;
   my $name = delete $active{$pid};
   push @failed, "$name (status $status)" if $status;
}
die 'UI fixtures failed: ' . join(', ', @failed) . "\n" if @failed;

sub rom{open my$f,'<:raw',$_[0]or die$!;local$/;return<$f>}
my$normal=rom("$tmp/normal/vcs_chess.3e.bin");length($normal)==16384 or die'production ROM size';
my$map=rom("$tmp/normal/chess.map");
# Off-beam sweep: preserve exact verified footprints, not loose ceilings.
# Private sampled-byte guards and the C26 scan tail shrink hover 117 -> 114.
# Fixed-tail proof metadata retains explicit return guards in random choice
# (68 -> 69); the fully C26 rules fetch shrinks 229 -> 221. Navigation
# uses a 278-byte C26 worker; animate retains its shared return.
for my$pin ([5,'ai_make',369],[5,'ai_source_filter',54],[4,'ui_search_begin',101],[4,'ui_search_step',966],[2,'ai_control',667],[7,'ai_time_read',13],[7,'ai_time_write',16],
   [7,'ai_map_context',24],[7,'ai_history_restore',16],[7,'ai_root_save',29],[7,'ai_child_begin',31],[7,'ai_history_save',25],[7,'ai_context_save',33],[7,'ai_context_load',26],[7,'ai_read_piece',48],[7,'ai_read_byte',34],[7,'ai_write_byte',43],[7,'ai_reversal_clear',19],[7,'ai_reversal_remember',25],[7,'ai_reversal_score',56],[7,'ui_opening_write',26],
   [4,'select_rom',5],[7,'ir_setup_write',78],[7,'ui_store',107],[4,'ui_random',10],[1,'ai_random_choice',69],[2,'ai_random_exhausted',32],[5,'ai_put',44],[6,'ui_rules_hover',114],[6,'ui_rules_fetch',221],[6,'ui_rules_shape',346],[0,'ui_end_music',66],[3,'ui_animate',78],[3,'ui_navigate',277],[3,'ui_thinking_prepare',58],[5,'ir_start_setup',45],[4,'ir_start_copy',39],[7,'startup_work',139]) {
   my($bank,$name,$bytes)=@$pin;
   $map=~/CODE\.bank$bank\.__vcsc_function\$\Q$name\E\s+load=\$[0-9A-Fa-f]+\s+size=\$([0-9A-Fa-f]+)\b/ && hex($1)==$bytes
      or die"off-beam C26 sweep must retain $name at $bytes bytes";
}
$map=~/CODE\.bank2\.__vcsc_function\$ui_rules_cached_hover\s+load=\$[0-9A-Fa-f]+\s+size=\$0028\b/
   or die'C26 cached hover must match the same-toolchain 40-byte assembly baseline';
$map=~/CODE\.bank2\.__vcsc_function\$ui_empty_cursor_color\s+load=\$[0-9A-Fa-f]+\s+size=\$0021\b/
   or die'C26 empty cursor tint must match the same-toolchain 33-byte assembly baseline';
$map=~/CODE\.bank0\.__vcsc_function\$ui_terminal_ready\s+load=\$[0-9A-Fa-f]+\s+size=\$0011\b/
   or die'C26 terminal ready must match the same-toolchain 17-byte assembly baseline';
$map=~/CODE\.bank5\.__vcsc_function\$ui_terminal_finish\s+load=\$[0-9A-Fa-f]+\s+size=\$0017\b/
   or die'C26 terminal finish must match the same-toolchain 23-byte assembly baseline';
# The frame loop calls the selected worker directly; the gate lives in bank 3.
$map=~/CODE\.bank0\.__vcsc_function\$ui_computer\s+load=\$([0-9A-Fa-f]+)\s+size=\$00[Bb]4\b/
   or die'computer worker must retain its verified 180-byte footprint';
my$worker=substr($normal,hex($1)-0x1000,180);
# Check the linked transfer, not just the total size or the compiler listing.
my$handoff=pack('CvCv',0x20,mapped_symbol('ui_terminal_state'),0x4c,mapped_symbol('ui_terminal_ready'));
index($worker,$handoff)>=0 or die'terminal handoff must JMP using the existing return address';
$map=~/CODE\.bank3\.__vcsc_function\$ui_turn_action\s+load=\$[0-9A-Fa-f]+\s+size=\$004[Bb]\b/
   or die'turn task selector must retain its verified 75-byte footprint';
# Repeated cursor copies now share one load (543 -> 541 bytes).
$map=~/CODE\.bank3\.__vcsc_function\$ui_tick\s+load=\$[0-9A-Fa-f]+\s+size=\$021[Dd]\b/
   or die'C26 UI tick must retain its verified 541-byte size (594-byte assembly baseline)';
# The C26 two-square rights loop adds 25 bytes to the former 508-byte handoff.
# Keep an exact footprint assertion; frame/stack/native oracles remain independent.
$map=~/CODE\.bank3\.__vcsc_function\$ui_apply_move\s+load=\$[0-9A-Fa-f]+\s+size=\$0213\b/
    or die'C26 move handoff with rights loop must retain its verified 531-byte footprint';
$map=~/CODE\.bank0\.__vcsc_function\$ui_mobility\s+load=\$[0-9A-Fa-f]+\s+size=\$0146\b/
   or die'mobility scan using the parked cursor must retain its verified 326-byte footprint';
$map=~/CODE\.bank2\.__vcsc_function\$ui_label_color\s+load=\$[0-9A-Fa-f]+\s+size=\$0013\b/
 or die'C26 label selection must match the original 19-byte assembly';
$map=~/CODE\.bank0\.__vcsc_function\$ui_level_patch\s+load=\$[0-9A-Fa-f]+\s+size=\$002D\b/
 or die'C26 corner patch must match the original 45-byte assembly';
$map=~/CODE\.bank0\.__vcsc_function\$ui_level_corner\s+load=\$[0-9A-Fa-f]+\s+size=\$0017\b/
 or die'C26 corner copy must match the original 23-byte assembly';
# Shared-return lowering removes only the ui_notice guard's duplicate RTS.
# Keep an exact size AND a separate instruction oracle, not a relaxed ceiling.
$map=~/CODE\.bank4\.__vcsc_function\$poll_level\s+load=\$([0-9A-Fa-f]+)\s+size=\$00C1\b/
  or die'C26 level controls must retain the verified 194-byte shared-return size';
my$poll_level=hex$1;
sub mapped_symbol {
   my($name)=@_;
   $map=~/^\s+\$([0-9A-Fa-f]+)\s+\Q$name\E\s+\//m or die"missing $name";
   return hex$1;
}
my$history_tail=7*2048+mapped_symbol('ai_history_restore')-0x1800+12;
substr($normal,$history_tail,3)eq pack('Cv',0x4c,mapped_symbol('ai_history_read'))
   or die'root history restore must tail-jump without an extra return address';
my$root_save=mapped_symbol('ai_root_save');
my$root_loop=substr($normal,7*2048+$root_save-0x1800+6,8);
my$root_store=unpack('v',substr($root_loop,3,2));
$root_loop eq pack('CCCvCCC',0xb5,mapped_symbol('board'),0x9d,$root_store,0xca,0x10,0xf8)
   && (($root_store&255)+31)<256 && (($root_save+6)>>8)==(($root_save+14)>>8)
   or die'root board copy must retain the page-safe descending X loop';
my$child=mapped_symbol('ai_child_begin');
my$scratch=mapped_symbol('startup_scratch');
my$child_code=substr($normal,7*2048+$child-0x1800,31);
substr($child_code,18,13)eq pack('C10vC',0xa0,33,0xb1,$scratch+1,0x91,$scratch+3,0x88,0x10,0xf9,
   0x4c,mapped_symbol('ai_rom4'),0x60)
   && (($child+20)>>8)==(($child+27)>>8)
   && $map=~/^\s+EDGE ai_child_begin -> ai_rom4 slots=0\b/m
   or die'child copy must retain the descending same-page Y loop and frame-free ROM 4 tail';
my$history_save=7*2048+mapped_symbol('ai_history_save')-0x1800;
substr($normal,$history_save+10,15)eq pack('C12vC',0xa0,32,0xa5,mapped_symbol('ui_joy'),0x91,$scratch+1,
   0xc8,0xa5,mapped_symbol('ui_ep'),0x91,$scratch+1,0x4c,mapped_symbol('ai_history_restore'),0x60)
   && $map=~/^\s+EDGE ai_history_save -> ai_history_restore slots=0\b/m
   or die'history save must keep ordered stores and a frame-free root restore';
my$context=mapped_symbol('ai_context_save');
my$fields=mapped_symbol('ai_context_fields');
substr($normal,7*2048+$context-0x1800+17,16)eq pack('C3vC8vC',0xa0,11,0xbe,$fields,0xb5,0,0x91,$scratch+1,
   0x88,0x10,0xf6,0x4c,mapped_symbol('ai_rom4'),0x60)
   && (($fields&255)+11)<256 && (($context+19)>>8)==(($context+29)>>8)
   && $map=~/^\s+EDGE ai_context_save -> ai_rom4 slots=0\b/m
   or die'context save must keep the same-page gather and frame-free ROM 4 tail';
my$context_load=mapped_symbol('ai_context_load');
substr($normal,7*2048+$context_load-0x1800+10,16)eq pack('C3vC8vC',0xa0,11,0xbe,$fields,0xb1,$scratch+1,
   0x95,0,0x88,0x10,0xf6,0x4c,mapped_symbol('ai_rom4'),0x60)
   && (($fields&255)+11)<256 && (($context_load+12)>>8)==(($context_load+22)>>8)
   && $map=~/^\s+EDGE ai_context_load -> ai_rom4 slots=0\b/m
   or die'context load must keep the same-page scatter and frame-free ROM 4 tail';
my$read_piece=mapped_symbol('ai_read_piece');
my$read_piece_map=substr($normal,7*2048+$read_piece-0x1800+4,19);
my$read_page=ord substr($read_piece_map,7,1);
$read_piece_map eq pack('C*',0xa5,mapped_symbol('ai_ply'),0x29,4,0x4a,0x4a,0x69,$read_page,
   0x85,$scratch+2,0xa5,mapped_symbol('ai_ply'),0x4a,0x6a,0x6a,0x29,0xc0,0x85,$scratch+1)
   or die'piece reader must keep its address in the bounded mapped range';
substr($normal,7*2048+$read_piece-0x1800+23,25)eq pack('C*',0x84,$scratch+5,0xa5,mapped_symbol('ui_square'),
   0x4a,0xa8,0xb1,$scratch+1,0xa4,$scratch+5,0x90,4,(0x4a)x4,0x29,15,
   0x85,mapped_symbol('ui_piece'),0x85,mapped_symbol('ui_pixels')+3,0x84,0x3f,0x60)
   && (($read_piece+35)>>8)==(($read_piece+39)>>8)
   or die'piece reader must preserve shift carry across its mapped read and same-page branch';
my$rules_search_read=mapped_symbol('ui_rules_search_read');
substr($normal,7*2048+$rules_search_read-0x1800,10)eq pack('C7vC',0xa5,mapped_symbol('ui_pixels')+2,
   0x85,mapped_symbol('ui_square'),0xa0,6,0x4c,$read_piece,0x60)
   && $map=~/^\s+EDGE ui_rules_search_read -> ai_read_piece slots=0\b/m
   && $map=~/^\s+EDGE ui_rules_fetch -> ui_rules_physical slots=0\b/m
   or die'rules reader must retain both frame-free transfers';
my$read_byte=mapped_symbol('ai_read_byte');
substr($normal,7*2048+$read_byte-0x1800+23,11)eq pack('C*',0xa5,mapped_symbol('ui_square'),
   0x4a,0xa8,0xb1,$scratch+1,0xa0,5,0x84,0x3f,0x60)
   or die'packed byte reader must leave the mapped byte in A and restore ROM 5 through Y';
my$write_byte=mapped_symbol('ai_write_byte');
substr($normal,7*2048+$write_byte-0x1800+30,13)eq pack('C*',0xa5,mapped_symbol('ui_square'),
   0x4a,0xa8,0xa5,$scratch+4,0x91,$scratch+1,0xa9,5,0x85,0x3f,0x60)
   or die'packed byte writer must store through the slot pointer and restore ROM 5';
my$reversal_clear=mapped_symbol('ai_reversal_clear');
my$clear_fill=substr($normal,7*2048+$reversal_clear-0x1800+4,10);
my$reversal_port=unpack('v',substr($clear_fill,5,2));
$clear_fill eq pack('C5vC3',0xa9,255,0xa2,3,0x9d,$reversal_port,0xca,0x10,0xfa)
   && (($reversal_port&255)+3)<256 && (($reversal_clear+8)>>8)==(($reversal_clear+14)>>8)
   or die'reversal clear must load the fill byte once and keep the indexed stores and backedge on-page';
my$remember=mapped_symbol('ai_reversal_remember');
substr($normal,7*2048+$remember-0x1800+4,21)eq pack('C9vC3vC5',0xa5,mapped_symbol('ui_game'),0x29,1,0x0a,0xaa,
   0xa5,mapped_symbol('ui_selected'),0x9d,$reversal_port,0xa5,mapped_symbol('ui_cursor'),0x9d,$reversal_port+1,
   0xa9,3,0x85,0x3f,0x60)
    or die'reversal remember must reuse one page-safe color index and restore ROM 3';
my$reversal_score=mapped_symbol('ai_reversal_score');
my$reversal_match=substr($normal,7*2048+$reversal_score-0x1800+24,32);
my$reversal_read=unpack('v',substr($reversal_match,1,2));
my$colors=mapped_symbol('ui_colors');
$reversal_match eq pack('CvC5vC22',0xbd,$reversal_read,0xc5,mapped_symbol('ui_cursor'),0xd0,0x14,0xbd,$reversal_read+1,
   0xc5,mapped_symbol('ui_selected'),0xd0,0x0d,0x38,0xa5,$colors,0xe9,16,0x85,$colors,
   0xa5,$colors+1,0xe9,0,0x85,$colors+1,0xa9,2,0x85,0x3f,0x60)
   && ($reversal_read&255)==($reversal_port&255) && (($reversal_read&255)+3)<256
    or die'reversal score must compare the history pair on-page and preserve borrow through the ROM 2 return';
my$opening_write=mapped_symbol('ui_opening_write');
my$opening_fill=substr($normal,7*2048+$opening_write-0x1800+5,21);
my$cache_port=$reversal_port-46+6*64;
$opening_fill eq pack('C6vC4vC7',0x98,0xe0,63,0xd0,6,0x9d,$cache_port,0xca,0xd0,0xfa,0x9d,$cache_port,
   0x09,0,0xa4,mapped_symbol('ui_glyph'),0x84,0x3f,0x60)
   && (($cache_port&255)+63)<256 && (($opening_write+10)>>8)==(($opening_write+16)>>8)
    or die'opening writer must preserve the page-safe descending fill, final entry and caller ROM restoration';
my$opening_seed=mapped_symbol('ui_opening_seed');
$map=~/CODE\.bank1\.__vcsc_function\$ui_opening_seed\s+load=\$[0-9A-Fa-f]+\s+size=\$0001\b/
   && substr($normal,2048+$opening_seed-0x1000,1) eq chr(0x60)
   && $map!~/^  EDGE ui_opening_seed -> ui_opening_write\b/m
   or die'manual-analysis image must not emit the disabled opening-cache call';
# The mapper must see a zero Y index so the dummy read cannot hit another page.
my$setup_write=substr($normal,7*2048+mapped_symbol('ir_setup_write')-0x1800,78);
my$port_write=pack('C*',0xa0,0,0xa5,mapped_symbol('value'),0x91,mapped_symbol('write_port'));
my$port_writes=()=$setup_write=~/\Q$port_write\E/g;
$port_writes==2 or die'expected two page-safe zero-index setup port stores';
my$shared_return=pack('C*',0xa5,mapped_symbol('ui_notice'),0xd0,9,
   0xa5,mapped_symbol('ui_game'),0x29,4,0xd0,3,0x20,
   mapped_symbol('ui_random')&255,mapped_symbol('ui_random')>>8,0x60);
substr($normal,4*2048+$poll_level-0x1000+179,14)eq$shared_return
  or die'level notice guard must share the final RTS without changing random-step gating';
$map=~/CODE\.bank0\.__vcsc_function\$ui_terminal_state\s+load=\$[0-9A-Fa-f]+\s+size=\$0015\b/
 or die'C26 terminal state must match the original 21-byte assembly';
$map=~/CODE\.bank5\.__vcsc_function\$ui_pause_tick\s+load=\$[0-9A-Fa-f]+\s+size=\$0021\b/
 or die'C26 pause tick must match the original 33-byte assembly';
$map=~/CODE\.bank3\.__vcsc_function\$ui_sample_joy\s+load=\$[0-9A-Fa-f]+\s+size=\$001[Cc]\b/
 or die'C26 joystick sampling must match the original 28-byte assembly';
$map=~/CODE\.bank3\.__vcsc_function\$ui_leave_origin\s+load=\$[0-9A-Fa-f]+\s+size=\$001[Bb]\b/
 or die'C26 origin departure must match the original 27-byte assembly';
$normal eq rom("$tmp/bw/vcs_chess.3e.bin")or die'viewpoint must not be baked into separate ROMs';
print"vcs_chess_ui ok\n";
