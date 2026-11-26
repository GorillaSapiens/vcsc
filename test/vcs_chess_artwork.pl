#!/usr/bin/perl
# runner: perl @FILE@ @REPO@
# phase: e2e
# expectstdout: vcs_chess_artwork ok
# expectexit: 0
use strict;
use warnings;
use Cwd qw(abs_path);

my $repo=abs_path(shift @ARGV // die "usage: $0 REPO\n");
sub load {
    open my $file,'<',$_[0] or die "$_[0]: $!";
    local $/;
    return <$file>;
}
sub bitmap {
    my($file,$name,$count)=@_;
    my $text=load("$repo/examples/06_games/chess/$file");
    $text =~ /\b\Q$name\E\[\Q$count\E\]\s*:=\s*\{(.*?)\};/s
        or die "missing $name bitmap\n";
    my $body=$1;
    $body =~ m{//[^\n]+} or die "$name needs an explanatory comment\n";
    $body =~ s{//[^\n]*}{}g;
    my @rows;
    for my $line (split /\n/,$body) {
        next if $line !~ /\S/;
        $line =~ /^\s*0b([.X]{8}),\s*$/
            or die "$name: expected one visual eight-pixel row per line: $line\n";
        push @rows,$1;
    }
    @rows==$count or die "$name has the wrong row count\n";
    return join("\n",@rows);
}

bitmap('chess.c26','ui_art',72);
load("$repo/examples/06_games/chess/chess.c26") =~ /\bbank0\s+bank5\s+const\s+uint8_t\s+ui_art\[72\]/
    or die "artwork must have a single definition replicated into the two reader banks\n";
bitmap('chess.c26','ui_flip_labels',64);
bitmap('chess.c26','ui_flip_files',64);
bitmap('chess.c26',"splash_progress_$_",19) for 1..2;
my @status=split /\n/,bitmap('kings.c26','ui_status_art',27);
my @markers=(['......X.','...X.X..','....X...'],
             ['....X.X.','.....X..','....X.X.'],
             ['....XXX.','....X.X.','....XXX.']);
my @body=('...XX...','.XXXXXX.','...XX...','...XX...','...XX...','.XXXXXX.');
for my $glyph (0..2) {
    join('\n',@status[$glyph*9..$glyph*9+8]) eq join('\n',@{$markers[$glyph]},@body)
        or die "king status glyph $glyph differs from supplied artwork\n";
}
my @caption=('')x5;
for my $strip (0..5) {
    my @rows=split /\n/,bitmap('splash.c26',"splash_bitmap_$strip",101);
    $caption[$_].=$rows[96+$_] for 0..4;
    bitmap('wait.c26',"wait_bitmap_$strip",32);
}
# Independent caption oracle: retain the widened letters, a single blank
# column between glyphs, and seven blank pixels on either side (48 total).
my @letters=(
    ['X...','X...','X...','X...','XXXX'],
    ['.XX.','X..X','X..X','X..X','.XX.'],
    ['.XX.','X..X','XXXX','X..X','X..X'],
    ['XXX.','X..X','X..X','X..X','XXX.'],
    ['XXX','.X.','.X.','.X.','XXX'],
    ['X...X','XX..X','X.X.X','X..XX','X...X'],
    ['.XXX','X...','X.XX','X..X','.XX.'],
);
for my $row (0..4) {
    my $expected=('.'x7).join('.',map{$_->[$row]}@letters).('.'x7);
    $caption[$row] eq $expected or die "LOADING row $row: widened caption must be intact and centered\n";
}
print "vcs_chess_artwork ok\n";
