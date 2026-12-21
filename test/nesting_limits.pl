#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: compile
# expectstdout: nesting_limits ok
# expectexit: 0

# Every compiler pass walks the syntax tree recursively, so nesting that the parser
# accepts without limit ends as a C stack overflow: a crash with no message, at a depth
# that depends on the host (8 MB of stack on Linux, 2 MB for a MinGW program). Deep
# nesting must be refused with an ordinary error, and a long flat list, which is not
# nesting, must still compile.

use strict;
use warnings;
use Cwd qw(abs_path);
use File::Spec;
use File::Path qw(make_path);

@ARGV == 2 or die "usage: $0 REPO TMP\n";
my ($repo, $tmp) = @ARGV;
make_path($tmp);
$repo = abs_path($repo) or die "could not resolve repo\n";
$tmp = abs_path($tmp);
my $cc1 = File::Spec->catfile($repo, 'compiler', 'vcsc-cc1');
my $include = File::Spec->catdir($repo, 'test');

my $tree = qr/source is nested too deeply/;
my $cond = qr/conditional expression nesting too deep/;
my $nested_function = qr/function definition is not allowed inside a function body/;

# Compile one program; return its exit status and everything it wrote to stderr.
sub compile {
   my ($name, $source) = @_;
   my $file = File::Spec->catfile($tmp, "$name.c26");
   my $log = File::Spec->catfile($tmp, "$name.err");
   open(my $out, '>', $file) or die "could not write $file: $!\n";
   print $out $source;
   close($out) or die "could not close $file: $!\n";
   my $pid = fork();
   defined $pid or die "fork failed: $!\n";
   if (!$pid) {
      open(STDERR, '>', $log) or die "could not write $log: $!\n";
      exec($cc1, '-I', $include, $file, '-o', File::Spec->catfile($tmp, "$name.s26")) or exit 126;
   }
   waitpid($pid, 0);
   my $status = $?;
   open(my $in, '<', $log) or die "could not read $log: $!\n";
   local $/;
   my $text = <$in>;
   close($in);
   return ($status, defined($text) ? $text : '');
}

my $head = "include \"machine_6502.c26\"\nuint8_t x;\nuint8_t y[4];\n";
sub body { return $head . "void t(void) {\n$_[0]\n}\n"; }
sub wrap { my ($open, $inner, $close, $n) = @_; return ($open x $n) . $inner . ($close x $n); }

my $n = 2000;
my $statements = 1000; # The generated parser's own stack holds about 1200 nested switches.
my @refused = (
   ['sum', $tree, body('x := 1' . (' + 1' x $n) . ';')],
   ['logical', $tree, body('if (x == 1' . (' || x == 2' x $n) . ') { x := 1; }')],
   ['parentheses', $tree, body('x := ' . wrap('(', '1', ')', $n) . ';')],
   ['unary', $tree, body('x := ' . ('!' x $n) . 'x;')],
   ['cast', $tree, body('x := ' . ('(uint8_t)' x $n) . 'x;')],
   ['conditional', $tree, body('x := ' . wrap('(', 'x', ' ? 1 : 2)', $n) . ';')],
   ['subscripts', $tree, body('x := y' . ('[0]' x $n) . ';')],
   ['blocks', $tree, body(wrap('{', 'x := 1;', '}', $n))],
   ['ifs', $tree, body(wrap('if (x) {', 'x := 1;', '}', $statements))],
   ['switches', $tree, body(wrap('switch (x) { case 1:', 'x := 1;', '}', $statements))],
   ['loops', $tree, body(wrap('while (x) {', 'break;', '}', 200))],
   ['initializer', $tree, $head . 'const uint8_t z[1] := ' . wrap('{', '1', '}', $n) . ";\n"],
   ['extent', $tree, $head . 'uint8_t z[1' . (' + 1' x $n) . "];\n"],
   ['if_parentheses', $cond, '#if ' . wrap('(', '1', ')', $n) . "\n#endif\n$head"],
   ['if_unary', $cond, '#if ' . ('!' x $n) . "1\n#endif\n$head"],
   ['inline_chain', qr/inline expansion is nested too deeply/,
      $head . "inline void f0(void) { x := 1; }\n" .
      join('', map { "inline void f$_(void) { " . wrap('if (x) {', 'f' . ($_ - 1) . '();', '}', 60) . " }\n" } 1 .. 20) .
      "void t(void) { f20(); }\n"],
   ['function_in_switch', $nested_function, body('switch (x) { case 1: void g(void) { } }')],
   ['function_after_label', $nested_function, body('here: void g(void) { }')],
);

for my $case (@refused) {
   my ($name, $expected, $source) = @$case;
   my ($status, $text) = compile($name, $source);
   die "$name: compiled, expected an error\n" if $status == 0;
   die "$name: signal " . ($status & 127) . "\n" if $status & 127;
   die "$name: exit " . ($status >> 8) . " without the expected error:\n" . substr($text, 0, 400) . "\n"
      if $text !~ $expected;
}

my @accepted = (
   ['deep_sum', body('x := 1' . (' + 1' x 200) . ';')],
   ['deep_ifs', body(wrap('if (x) {', 'x := 1;', '}', 100))],
   ['deep_loops', body(wrap('while (x) {', 'break;', '}', 100))],
   ['deep_if_parentheses', '#if ' . wrap('(', '1', ')', 200) . "\n#endif\n$head"],
   ['long_table', $head . 'const uint8_t z[20000] := {1' . (',1' x 19999) . "};\n"],
   ['long_local_table', body('uint8_t z[20000] := {1' . (',1' x 19999) . '};')],
   ['long_statement_list', body("x := 1;\n" x 3000)],
);

for my $case (@accepted) {
   my ($name, $source) = @$case;
   my ($status, $text) = compile($name, $source);
   die "$name: refused with status $status:\n" . substr($text, 0, 400) . "\n" if $status != 0;
}

print "nesting_limits ok\n";
