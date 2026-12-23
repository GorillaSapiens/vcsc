#!/usr/bin/env perl
# runner: perl @FILE@ @REPO@
# expectstdout: stack-effect probe ok
# expectexit: 0

# Prototype instruction-level hardware-stack summary for VCSC assembly output.
#
# This is a conservative *upper bound* on the hidden stack depth contributed by
# one object: PHA/PHP, pulls, and JSR/RTS nesting inside a single .proc. Calls to
# other functions are left to the linker call graph. Anything the prototype
# cannot prove is reported as unknown rather than guessed.
#
# Usage:
#   perl stack_effect_probe.pl REPO                 # self test only
#   perl stack_effect_probe.pl REPO FILE.s26 ...    # self test plus inventory
# The inventory line classifies each file as redundant, adequate, insufficient,
# unproven, or no-declaration relative to its .callstackextra value.
use strict;
use warnings;

my $repo = shift @ARGV;
die "usage: $0 REPO\n" unless defined $repo && -d $repo;

my @failures;
sub check {
    my ($ok, $what) = @_;
    push @failures, $what unless $ok;
}

# --- analyzer ---------------------------------------------------------------

my %branch = map { $_ => 1 } qw(bcc bcs beq bmi bne bpl bvc bvs);
my %stack_unknown = map { $_ => 1 } qw(brk rti txs);
my %data_directive = map { $_ => 1 } qw(.byte .word .dword .align .fill .res .repeat);
my %known_mnemonic = map { $_ => 1 } qw(
    adc and asl bcc bcs beq bit bmi bne bpl brk bvc bvs clc cld cli clv
    cmp cpx cpy dec dex dey eor inc inx iny jmp jsr lda ldx ldy lsr nop
    ora pha php pla plp rol ror rti rts sbc sec sed sei sta stx sty tax
    tay tsx txa txs tya);

sub blank { my ($s) = @_; return '' unless defined $s; $s =~ s/^\s+|\s+$//g; return $s; }

sub parse_source {
    my ($path) = @_;
    open(my $fh, '<', $path) or die "cannot read $path: $!\n";
    my @procs;
    my %procs_by_name;
    my $declared;
    my $proc;
    my @pending;
    my $line_no = 0;
    while (my $line = <$fh>) {
        ++$line_no;
        $line =~ s/;.*//;
        $line = blank($line);
        next if $line eq '';
        if ($line =~ /^\.proc\s+(\S+)/) {
            $proc = { name => $1, nodes => [], labels => {}, cont => [], line => $line_no };
            push @procs, $proc;
            $procs_by_name{$proc->{name}} = $proc;
            @pending = ();
            next;
        }
        if ($line =~ /^\.endproc\b/) {
            # Labels at the very end become a terminal pseudo node.
            for my $label (@pending) {
                $proc->{labels}{$label} = scalar @{$proc->{nodes}};
            }
            @pending = ();
            $proc = undef;
            next;
        }
        if ($line =~ /^\.callstackextra\s+(\S+)/) {
            my $n = $1;
            die "$path:$line_no: non-numeric .callstackextra '$n'\n" unless $n =~ /^\d+$/;
            die "$path:$line_no: conflicting .callstackextra\n"
                if defined $declared && $declared != $n;
            $declared = 0 + $n;
            next;
        }
        next unless $proc;
        # Directives and metadata assignments that emit no instructions.
        next if $line =~ /^\.(?:export|global|weak|if|ifdef|ifndef|else|endif|callstackextra)\b/;
        next if $line =~ /^[A-Za-z_.\$][\w.\$]*\s*=/;
        if ($line =~ /^([\@A-Za-z_.][\w\@.\$]*):\s*(.*)$/) {
            my ($label, $rest) = ($1, $2);
            push @pending, $label;
            $line = blank($rest);
            next if $line eq '';
        }
        my ($mnemonic, $operand) = $line =~ /^([A-Za-z][A-Za-z0-9]*)(?:\.[A-Za-z]+)?(?:\s+(.*))?$/;
        if (!defined $mnemonic) {
            if ($line =~ /^\.([A-Za-z][\w]*)/) {
                $mnemonic = ".$1";
                $operand = '';
            } else {
                $mnemonic = '<unparsed>';
                $operand = $line;
            }
        }
        my $node = {
            index => scalar @{$proc->{nodes}},
            line => $line_no,
            mnemonic => lc($mnemonic),
            operand => defined $operand ? $operand : '',
            labels => [@pending],
        };
        for my $label (@pending) {
            $proc->{labels}{$label} = $node->{index};
        }
        @pending = ();
        push @{$proc->{nodes}}, $node;
    }
    close($fh);
    return { procs => \@procs, declared => $declared };
}

sub resolve {
    my ($proc, $operand, $all_procs) = @_;
    return undef unless defined $operand;
    my $t = blank($operand);
    $t =~ s/,\s*[xy]$//;
    $t =~ s/^\((.*)\)$/$1/;              # indirect spelling is not a direct label
    return undef if $t =~ /^#/ || $t =~ /^\$/ || $t =~ /^\d/;
    $t =~ s/\s*[+-].*$//;
    return undef if $t eq '';
    return ($t, 'local') if exists $proc->{labels}{$t};
    for my $p (@$all_procs) {
        return ($t, 'external') if $p != $proc && exists $p->{labels}{$t};
    }
    return ($t, 'unresolved');
}

sub analyze_proc {
    my ($proc, $all_procs) = @_;
    my @nodes = @{$proc->{nodes}};
    return { peak => 0, unknown => [], } unless @nodes;
    my @state;
    my @queue = (0);
    $state[0] = [0, 0];
    my $peak = 0;
    my %unknown;
    my $steps = 0;
    my $add_state = sub {
        my ($idx, $mn, $mx) = @_;
        return if $idx == scalar @nodes;   # terminal pseudo target
        if ($mx > 256) { $unknown{'unbounded stack growth'} = 1; return; }
        if ($mn < 0) { $unknown{'stack underflow'} = 1; $mn = 0; }
        if (!defined $state[$idx]) {
            $state[$idx] = [$mn, $mx];
            push @queue, $idx;
        } else {
            my $old = $state[$idx];
            my $changed = 0;
            if ($mn < $old->[0]) { $old->[0] = $mn; $changed = 1; }
            if ($mx > $old->[1]) { $old->[1] = $mx; $changed = 1; }
            push @queue, $idx if $changed;
        }
        $peak = $mx if $mx > $peak;
    };
    while (@queue) {
        die "analysis did not converge in $proc->{name}\n" if ++$steps > 200_000;
        my $i = shift @queue;
        my ($mn, $mx) = @{$state[$i]};
        my $node = $nodes[$i];
        my $op = $node->{operand};
        my $m = $node->{mnemonic};
        my $next = $i + 1;
        if ($m =~ /^\./ || !$known_mnemonic{$m}) {
            $unknown{"unclassified instruction '$m'"} = 1;
            $add_state->($next, $mn, $mx);
        } elsif ($m eq 'pha' || $m eq 'php') {
            $add_state->($next, $mn + 1, $mx + 1);
        } elsif ($m eq 'pla' || $m eq 'plp') {
            $add_state->($next, $mn - 1, $mx - 1);
        } elsif ($m eq 'jsr') {
            my ($target, $where) = resolve($proc, $op, $all_procs);
            if (defined $target && $where eq 'local') {
                # Analyze the subroutine in place with its return address, and
                # independently continue the caller as if it returned. This is
                # an over-approximation, so it cannot hide a deeper path.
                my $t = $proc->{labels}{$target};
                $add_state->($t, $mn + 2, $mx + 2);
                $add_state->($next, $mn, $mx);
            } else {
                $add_state->($next, $mn, $mx);
            }
        } elsif ($m eq 'rts') {
            $unknown{'odd return depth'} = 1 if $mx == 1;
            # terminal: 0 is the ordinary procedure return, 2+ is a local
            # subroutine return whose continuation was analyzed separately.
        } elsif ($m eq 'jmp') {
            my ($target, $where) = resolve($proc, $op, $all_procs);
            if (defined $target && $where eq 'local') {
                $add_state->($proc->{labels}{$target}, $mn, $mx);
            } elsif ($op =~ /\(/) {
                $unknown{'indirect jump'} = 1;
            }
            # direct jump outside the proc is a tail transfer / exit
        } elsif ($branch{$m}) {
            my ($target, $where) = resolve($proc, $op, $all_procs);
            if (defined $target && $where eq 'local') {
                $add_state->($proc->{labels}{$target}, $mn, $mx);
            } else {
                $unknown{'unresolved branch target'} = 1;
            }
            $add_state->($next, $mn, $mx);
        } elsif ($stack_unknown{$m}) {
            $unknown{"$m stack effect"} = 1;
            $add_state->($next, $mn, $mx);
        } else {
            $add_state->($next, $mn, $mx);
        }
    }
    return { peak => $peak, unknown => [sort keys %unknown] };
}

sub analyze_file {
    my ($path) = @_;
    my $parsed = parse_source($path);
    my @procs = @{$parsed->{procs}};
    my $peak = 0;
    my %unknown;
    my %peak_unknown;
    my %proc_peak;
    my $all_proven = 1;
    for my $proc (@procs) {
        my $r = analyze_proc($proc, \@procs);
        $proc_peak{$proc->{name}} = $r->{peak};
        $all_proven = 0 if @{$r->{unknown}};
        if ($r->{peak} > $peak) {
            $peak = $r->{peak};
            %peak_unknown = map { $_ => 1 } @{$r->{unknown}};
        } elsif ($r->{peak} == $peak) {
            $peak_unknown{$_} = 1 for @{$r->{unknown}};
        }
        $unknown{$_} = 1 for @{$r->{unknown}};
    }
    return {
        path => $path,
        declared => $parsed->{declared},
        peak => $peak,
        unknown => [sort keys %unknown],
        peak_unknown => [sort keys %peak_unknown],
        all_proven => $all_proven,
        proc_peak => \%proc_peak,
    };
}

# --- self test --------------------------------------------------------------

my @fixtures = (
    [ "balanced pushes\n.proc f\nphp\npha\npla\nplp\nrts\n.endproc\n", 2, [] ],
    [ "nested local jsr\n.proc f\njsr \@a\nrts\n\@a:\njsr \@b\nrts\n\@b:\nrts\n.endproc\n", 4, [] ],
    [ "external jsr is call graph\n.proc f\njsr other\nrts\n.endproc\n", 0, [] ],
    [ "unbalanced push\n.proc f\npha\nrts\n.endproc\n", 1, ['odd return depth'] ],
    [ "brk is unknown\n.proc f\nbrk\n.endproc\n", 0, ['brk stack effect'] ],
    [ "txs is unknown\n.proc f\ntxs\n.endproc\n", 0, ['txs stack effect'] ],
);

my $tmp = "$repo/test/.stack_effect_probe_$$";
mkdir $tmp or die "cannot create $tmp: $!\n";
my $n = 0;
for my $fixture (@fixtures) {
    my ($text, $want_peak, $want_unknown) = @$fixture;
    my ($name) = split /\n/, $text;
    my $path = "$tmp/case" . (++$n) . ".s26";
    open(my $fh, '>', $path) or die "cannot write $path: $!\n";
    print {$fh} $text;
    close($fh);
    my $r = analyze_file($path);
    check($r->{peak} == $want_peak, "$name: peak $r->{peak} != $want_peak");
    my %got = map { $_ => 1 } @{$r->{unknown}};
    for my $u (@$want_unknown) {
        check($got{$u}, "$name: missing unknown '$u' (got: " . join(',', @{$r->{unknown}}) . ")");
    }
}
unlink glob("$tmp/*");
rmdir $tmp;

for my $path (@ARGV) {
    my $r = analyze_file($path);
    my $declared = defined $r->{declared} ? $r->{declared} : '-';
    my $status;
    my @why;
    if (defined $r->{declared} && $r->{peak} > $r->{declared} && !@{$r->{peak_unknown}}) {
        $status = 'insufficient';
    } elsif (!$r->{all_proven}) {
        $status = 'unproven';
        @why = @{$r->{unknown}};
    } elsif (!defined $r->{declared} || $r->{declared} == 0) {
        $status = 'no-declaration';
    } elsif ($r->{peak} == 0) {
        $status = 'redundant';
    } elsif ($r->{peak} <= $r->{declared}) {
        $status = 'adequate';
    } else {
        $status = 'insufficient';
    }
    printf "%-16s declared=%-4s hidden-peak=%-3d %s%s\n",
        $path, $declared, $r->{peak}, $status,
        @why ? ' [' . join('; ', @why) . ']' : '';
}

if (@failures) {
    print STDERR "stack-effect probe failures:\n";
    print STDERR "  - $_\n" for @failures;
    exit 1;
}
print "stack-effect probe ok\n";
exit 0;
