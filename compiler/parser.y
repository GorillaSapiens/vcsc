/* ---------- parser.y ---------- */
%{
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdbool.h>

#include "ast.h"
#include "coverage.h"
#include "compile_init.h"
#include "compile_toplevel.h"
#include "enumname.h"
#include "lextern.h"
#include "memname.h"
#include "messages.h"
#include "typename.h"
#include "xform.h"
#include "xray.h"
#include "../bankaddr.h"

// this flattens out fields in structs and unions.
// we need it here because append/prepend is problematic
// when we recursive descend at compile time.
// also makes compile easier.
ASTNode *append_decl_items(ASTNode *parent, ASTNode *fieldlist) {
   for (int i = 0; i < fieldlist->count; i++) {
      for (int j = 0; j < fieldlist->children[i]->count; j++) {
         parent = append_child(parent, fieldlist->children[i]->children[j]);
      }
   }
   return parent;
}

static ASTNode *append_decl_bitfield(ASTNode *declarator, ASTNode *bitfield) {
   if (!bitfield || is_empty(bitfield)) {
      return declarator;
   }
   return append_child(declarator, bitfield);
}

static ASTNode *make_decl_addr_term(char *tok) {
   if (!strcmp(tok, "none")) {
      return make_empty_leaf();
   }
   return make_identifier_leaf(tok);
}

static int bank_address_case_order(const void *a, const void *b) {
   const ASTNode *const *left = a, *const *right = b;
   return strcmp((*left)->children[0]->strval, (*right)->children[0]->strval);
}

static unsigned bank_address_literal(const ASTNode *node) {
   const char *text = node->strval;
   char *end;
   int base = 0;
   if (text[0] == '0' && (text[1] == 'b' || text[1] == 'B')) {
      text += 2;
      base = 2;
   }
   unsigned long value = strtoul(text, &end, base);
   if (end == text || *end || value > 0xfffful)
      error_user("[%s:%d.%d] bank-dependent binding address must be a 16-bit integer",
                 node->file, node->line, node->column);
   return (unsigned)value;
}

static ASTNode *make_bank_address_term(ASTNode *fallback, ASTNode *cases) {
   char symbol[VCSC_BANKADDR_MAX];
   unsigned address = bank_address_literal(fallback);
   bool zp = address < 0x100;
   size_t used = (size_t)snprintf(symbol, sizeof(symbol), VCSC_BANKADDR_PREFIX "%c$%04X",
                                  zp ? 'z' : 'a', address);
   qsort(cases->children, (size_t)cases->count, sizeof(cases->children[0]), bank_address_case_order);
   for (int i = 0; i < cases->count; ++i) {
      const ASTNode *key = cases->children[i]->children[0];
      const char *bank = key->strval;
      unsigned override = bank_address_literal(cases->children[i]->children[1]);
      if (strchr(bank, '$') || (i && !strcmp(bank, cases->children[i - 1]->children[0]->strval)))
         error_user("[%s:%d.%d] invalid or duplicate bank-dependent binding override '%s'",
                    key->file, key->line, key->column, bank);
      if ((override < 0x100) != zp)
         error_user("[%s:%d.%d] bank-dependent binding cannot mix zero-page and absolute addresses on one side",
                    key->file, key->line, key->column);
      if (used + strlen(bank) + 6 >= sizeof(symbol))
         error_user("[%s:%d.%d] bank-dependent binding address map is too long",
                    key->file, key->line, key->column);
      used += (size_t)snprintf(symbol + used, sizeof(symbol) - used, "$%s$%04X", bank, override);
   }
   return make_identifier_leaf(strdup(symbol));
}

/* An array extent is a compile-time integer CONSTANT, not merely an integer
 * token.  `WIDTH * 2`, `BASE + COUNT - 1` and an enum constant are all extents;
 * accepting only a bare token pushed that arithmetic out into the surrounding
 * source, where it had to be repeated and could drift between declarations.
 *
 * Folding in the grammar action keeps the extent in the AST an ordinary integer
 * leaf, so every consumer of a declarator's array children -- the array count,
 * the size multiplier, the ABI bound text -- reads the resolved value and
 * nothing downstream has to learn that an expression ever appeared here.
 *
 * The arithmetic is ordinary integer arithmetic: the shared constant evaluator
 * computes in long long, divides truncating toward zero, and already diagnoses
 * an out-of-range shift count.  A non-integer result (a string or an address) is
 * not an extent.  Zero and negative are rejected here rather than left to
 * declarator_array_multiplier_from, which keeps the identical check for
 * declarators synthesized without the parser.
 */
/* A constant expression that divides by a constant zero does not fold, and
 * "must be a compile-time integer constant" would send the reader hunting for a
 * non-constant operand that is not there.  The shared evaluator declines to fold a
 * zero divisor rather than trapping, so the real cause is named here instead.
 *
 * This runs only after folding has already failed, which also keeps it correct for
 * the untaken arm of a conditional: `0 ? 4 / 0 : 4` folds to 4 and never divides. */
static bool array_extent_divides_by_constant_zero(const ASTNode *expr) {
   if (!expr) {
      return false;
   }

   if (expr->count == 2 && (!strcmp(expr->name, "/") || !strcmp(expr->name, "%"))) {
      InitConstValue divisor = {0};
      if (eval_constant_initializer_expr(expr->children[1], &divisor) &&
          divisor.kind == INIT_CONST_INT && divisor.i == 0) {
         return true;
      }
   }

   for (int i = 0; i < expr->count; i++) {
      if (array_extent_divides_by_constant_zero(expr->children[i])) {
         return true;
      }
   }

   return false;
}

/* A syntax error used to name the offending extent by itself, because the parser
 * rejected anything but an integer token there.  Now that an extent is an
 * expression, the fold-or-refuse decision is made after parsing, so the
 * diagnostic has to supply the text itself or it says only that something was
 * wrong.  The multisprite renderer guard depends on this: its unsupported-line
 * branch is a poison declaration whose whole purpose is to fail with the
 * offending identifier in the message.
 *
 * Bounded by construction.  Unrecognised shapes render as the node's own name,
 * recursion is depth limited, and the result is truncated to a fixed buffer, so
 * this cannot produce an unbounded or self-referential diagnostic. */
static void array_extent_append(char *buf, size_t cap, size_t *len, const char *text) {
   size_t room;

   if (!text || *len + 1 >= cap) {
      return;
   }
   room = cap - *len - 1;
   if (strlen(text) > room) {
      text += strlen(text) - room;      /* keep the tail: the identifier matters most */
   }
   memcpy(buf + *len, text, strlen(text));
   *len += strlen(text);
   buf[*len] = '\0';
}

static void array_extent_render(char *buf, size_t cap, size_t *len, const ASTNode *node, int depth);

static bool array_extent_is_operator(const char *name) {
   static const char *const binary[] = {
      "+", "-", "*", "/", "%", "<<", ">>", "&", "|", "^",
      "==", "!=", "<", ">", "<=", ">=", "&&", "||", NULL
   };
   const char *const *p;

   for (p = binary; *p; p++) {
      if (!strcmp(name, *p)) {
         return true;
      }
   }
   return false;
}

static void array_extent_render(char *buf, size_t cap, size_t *len, const ASTNode *node, int depth) {
   char join[8];
   size_t mark = *len;

   if (!node || depth > 6 || *len + 1 >= cap) {
      return;
   }
   /* Leaf kinds are checked before the childless case: an integer or identifier
    * leaf is exactly a node with no children, so treating "no children" as
    * "nothing to say" first would discard every literal in the expression. */
   if (node->kind == AST_IDENTIFIER || node->kind == AST_TYPENAME ||
       node->kind == AST_INTEGER || node->kind == AST_STRING) {
      /* Quote the spelling the source actually has.  An instantiated renderer has
       * its TEMPLATE_ names rewritten to the instance prefix, so strval can name
       * `game_lines_must_be_181_192_or_228` for a line that reads
       * `TEMPLATE_lines_must_be_181_192_or_228`, and a reader grepping the source
       * they were given would not find it. */
      const char *shown_text = (node->source_spelling && node->source_spelling[0])
                                  ? node->source_spelling : node->strval;
      array_extent_append(buf, cap, len, shown_text ? shown_text : "?");
      return;
   }
   if (node->kind == AST_EMPTY || node->count == 0) {
      return;
   }
   if (!strcmp(node->name, "conditional_expr") && node->count == 4 &&
       node->children[0] && !strcmp(node->children[0]->strval, "?:")) {
      array_extent_render(buf, cap, len, node->children[1], depth + 1);
      array_extent_append(buf, cap, len, " ? ");
      array_extent_render(buf, cap, len, node->children[2], depth + 1);
      array_extent_append(buf, cap, len, " : ");
      array_extent_render(buf, cap, len, node->children[3], depth + 1);
      return;
   }
   if (!strcmp(node->name, "lvalue") && node->count == 2) {
      array_extent_render(buf, cap, len, node->children[0], depth + 1);
      array_extent_render(buf, cap, len, node->children[1], depth + 1);
      return;
   }
   if (!strcmp(node->name, "sizeof")) {
      /* Name the operand rather than eliding it: `sizeof(...)` in a refusal tells a
       * reader nothing about which operand the compiler could not size. */
      array_extent_append(buf, cap, len, "sizeof(");
      if (node->count > 0 && !strcmp(node->children[0]->name, "sizeof_type") &&
          node->children[0]->count > 0) {
         const ASTNode *cast_type = node->children[0]->children[0];
         if (cast_type && !strcmp(cast_type->name, "cast_type") && cast_type->count > 1) {
            const ASTNode *specifiers = cast_type->children[0];
            if (specifiers && specifiers->count > 1) {
               array_extent_render(buf, cap, len, specifiers->children[1], depth + 1);
            }
         }
      }
      else if (node->count > 0) {
         array_extent_render(buf, cap, len, node->children[0]->children[0], depth + 1);
      }
      array_extent_append(buf, cap, len, ")");
      return;
   }
   if (node->count == 2 && array_extent_is_operator(node->name)) {
      array_extent_render(buf, cap, len, node->children[0], depth + 1);
      snprintf(join, sizeof(join), " %s ", node->name);
      array_extent_append(buf, cap, len, join);
      array_extent_render(buf, cap, len, node->children[1], depth + 1);
      return;
   }
   if (node->count == 1 && node->name[0] && !node->name[1] && strchr("!~-+", node->name[0])) {
      array_extent_append(buf, cap, len, node->name);
      array_extent_render(buf, cap, len, node->children[0], depth + 1);
      return;
   }
   if (node->count == 1) {
      /* A single-child wrapper such as `expr` or `assign_expr`: the operand is the
       * useful part, and unwrapping it keeps the message readable. */
      array_extent_render(buf, cap, len, node->children[0], depth + 1);
      if (*len == mark) {
         array_extent_append(buf, cap, len, node->name);
      }
      return;
   }
   array_extent_append(buf, cap, len, node->name);
}

/* An extent that folds except for a sizeof says nothing useful if it is reported as
 * simply not constant.  A sizeof of a type or typedef IS constant and folds; what
 * does not fold is a struct or union, whose size is computed from the whole program,
 * or an object, whose size needs a scope.  Neither exists yet while a declaration is
 * being parsed, so the refusal names the reason instead of the symptom. */
static bool array_extent_contains_sizeof(const ASTNode *expr) {
   if (!expr) {
      return false;
   }
   if (!strcmp(expr->name, "sizeof")) {
      return true;
   }
   for (int i = 0; i < expr->count; i++) {
      if (array_extent_contains_sizeof(expr->children[i])) {
         return true;
      }
   }
   return false;
}

static ASTNode *make_array_extent_leaf(ASTNode *extent) {
   InitConstValue value = {0};
   char text[32];
   char shown[160];
   size_t shown_len = 0;

   shown[0] = '\0';
   array_extent_render(shown, sizeof(shown), &shown_len, extent, 0);

   if (!extent ||
       !eval_constant_initializer_expr(extent, &value) ||
       value.kind != INIT_CONST_INT) {
      if (array_extent_divides_by_constant_zero(extent)) {
         error_user("[%s:%d.%d] array size '%s' divides by zero",
                    extent->file, extent->line, extent->column, shown);
      }
      if (array_extent_contains_sizeof(extent)) {
         /* Say what is actually true.  An extent is folded while its declaration is
          * parsed, and two things a sizeof can ask about are not available then: a
          * struct or union size, because those are laid out after parsing from the
          * whole program, and an object's size, because that needs a scope.  Both ARE
          * known to the language elsewhere -- `sizeof(S)` works in any expression --
          * so the old wording, which implied they were not known at all, sent a reader
          * looking for a missing feature instead of at the one real restriction. */
         error_user("[%s:%d.%d] array size '%s' is not a compile-time constant: an "
                    "extent is resolved while this declaration is parsed, and a struct "
                    "or union size is laid out only after parsing, while an object's "
                    "size needs a scope. Give the size a name -- an enum constant, or "
                    "a `type` -- and use that",
                    extent->file, extent->line, extent->column, shown);
      }
      error_user("[%s:%d.%d] array size '%s' must be a compile-time integer constant",
                 extent ? extent->file : "<input>",
                 extent ? extent->line : 0,
                 extent ? extent->column : 0,
                 shown);
   }

   /* A zero extent silently produced a zero-sized object, which then let
    * `extern const uint8_t x[0]` act as a decorative compile-time "guard": it
    * was accepted, never allocated, and never diagnosed, so code guarded by it
    * built and ran without the guard ever taking effect. */
   if (value.i <= 0) {
      error_user("[%s:%d.%d] array size must be greater than zero, not %lld",
                 extent->file, extent->line, extent->column, value.i);
   }

   snprintf(text, sizeof(text), "%lld", value.i);
   return make_integer_leaf(strdup(text));
}


%}

%union {
    char    *str;
    ASTNode *node;
}

%token <str> CHAR          /* string, because xform shenanigans */
%token <str> FLAG
%token <str> IDENTIFIER
%token <str> INTEGER       /* string, because value might be outside hosts abilities */
%token <str> MEMNAME
%token <str> STRING
%token <str> ASM
%token ASM_BLOCK_BEGIN ASM_BLOCK_END
%token <str> TYPENAME
%token <str> ENUMNAME
%token <str> XFORMNAME

%token AS
%token ADD_ASSIGN
%token AND
%token AND_ASSIGN
%token ARROW
%token ASSIGN
%token BANK
%token BREAK
%token CARTRIDGE
%token CASE
%token CONST
%token CONTINUE
%token DEC
%token DEFAULT
%token DIV_ASSIGN
%token DOLLAR_DOLLAR
%token DRA_A
%token DRA_X
%token DRA_Y
%token DRA_S
%token DRA_C
%token DRA_Z
%token DRA_I
%token DRA_D
%token DRA_V
%token DRA_N
%token DO
%token ELSE
%token ENUM
%token EQ
%token EXTERN
%token FOR
%token GE
%token GOTO
%token IF
%token INLINE
%token INC
%token INCLUDE
%token INSTANTIATE
%token LE
%token LSHIFT
%token LSHIFT_ASSIGN
%token MEM
%token MOD_ASSIGN
%token NOINIT
%token MUL_ASSIGN
%token NE
%token OR
%token OR_ASSIGN
%token PAGE
%token PARAMETER
%token ALIGN
%token READ_ADDRESS
%token RECOMMEND
%token REF
%token REQUIRE
%token RETURN
%token RSHIFT
%token RSHIFT_ASSIGN
%token STATIC
%token STRUCT
%token SIZEOF
%token SUB_ASSIGN
%token SWITCH
%token TO
%token TYPE
%token TYPEDEF
%token UNION
%token WHILE
%token WRITEONLY
%token WRITE_ADDRESS
%token XFORM
%token XOR_ASSIGN

%precedence LOWER_THAN_RPAREN
%precedence '('
%precedence ')'


%type <node> additive_expr
%type <node> arg_list
%type <node> array_initializer
%type <node> asm_stmt
%type <node> assign_expr
%type <node> bitwise_and_expr
%type <node> bitwise_or_expr
%type <node> bitwise_xor_expr
%type <node> block
%type <node> bank_decl_stmt
%type <node> bank_name
%type <node> break_stmt
%type <node> cartridge_decl_stmt
%type <node> cast_type
%type <node> case_block
%type <node> case_choice
%type <node> case_additive_expr
%type <node> case_bitwise_and_expr
%type <node> case_bitwise_or_expr
%type <node> case_bitwise_xor_expr
%type <node> case_conditional_expr
%type <node> case_equality_expr
%type <node> case_logical_and_expr
%type <node> case_logical_or_expr
%type <node> case_multiplicative_expr
%type <node> case_num_primary_expr
%type <node> case_primary_expr
%type <node> case_relational_expr
%type <node> case_shift_expr
%type <node> case_term
%type <node> case_unary_expr
%type <node> case_section
%type <node> comma_expr
%type <node> conditional_expr
%type <node> continue_stmt
%type <node> decl
%type <node> decl_item
%type <node> decl_list
%type <node> decl_specifiers
%type <node> decl_subitem
%type <node> decl_addr_term
%type <node> bank_address_cases bank_address_case bank_address_name
%type <node> declarator
%type <node> defdecl_stmt
%type <node> direct_declarator
%type <node> do_stmt
%type <node> dra_pseudo
%type <node> enum_decl_stmt
%type <node> enum_names
%type <node> enum_value
%type <node> equality_expr
%type <node> expr
%type <node> expr_args
%type <node> expr_list
%type <node> expr_stmt
%type <node> field
%type <node> field_list
%type <node> flag
%type <node> flag_list
%type <node> for_stmt
%type <node> for_init
%type <node> goto_stmt
%type <node> if_stmt
%type <node> include_stmt
%type <node> instantiate_stmt
%type <node> parameter_decl_stmt
%type <node> initializer
%type <node> label_stmt
%type <node> logical_and_expr
%type <node> logical_or_expr
%type <node> lvalue
%type <node> lvalue_primary
%type <node> postfix_lvalue
%type <node> postfix_lvalue_core
%type <node> unary_lvalue
%type <node> mem_decl_stmt
%type <node> modifier
%type <node> modifier_list
%type <node> multiplicative_expr
%type <node> named_expr
%type <node> nonnum_primary_expr
%type <node> num_primary_expr
%type <node> opt_bitfield_width
%type <node> opt_expr
%type <node> opt_flags
%type <node> opt_identifier
%type <node> parameter
%type <node> parameter_list
%type <node> pointer
%type <node> postfix_expr
%type <node> primary_expr
%type <node> program
%type <node> program_item
%type <node> relational_expr
%type <node> return_stmt
%type <node> shift_expr
%type <node> statement
%type <node> statement_list
%type <node> struct_decl_stmt
%type <node> switch_stmt
%type <node> sizeof_operand
%type <node> type_decl_stmt
%type <node> typedef_decl_stmt
%type <node> unary_expr
%type <node> union_decl_stmt
%type <node> while_stmt
%type <node> xform_decl_stmt
%type <node> xform_item
%type <node> xform_list

%locations
%define parse.error verbose
%define parse.lac full
%expect 0
/* %expect-rr 0 */

%%

program:
    program_item                             { COVER; root = $$ = MAKE_NODE($1); }
  | program program_item                     { COVER; root = $$ = append_child($1, $2); }
  ;

program_item:
    include_stmt                             { COVER; $$ = $1; }
  | instantiate_stmt                         { COVER; $$ = $1; }
  | parameter_decl_stmt                      { COVER; $$ = $1; }
  | xform_decl_stmt                          { COVER; $$ = $1; register_xform($$->children[0]->strval, $$->children[1]); }
  | mem_decl_stmt                            { COVER; $$ = $1; }
  | cartridge_decl_stmt                      { COVER; $$ = $1; }
  | bank_decl_stmt                           { COVER; $$ = $1; }
  | type_decl_stmt                           { COVER; $$ = $1; }
  | typedef_decl_stmt                        { COVER; $$ = $1; }
  | enum_decl_stmt                           { COVER; $$ = $1; }
  | struct_decl_stmt                         { COVER; $$ = $1; }
  | union_decl_stmt                          { COVER; $$ = $1; }
  | defdecl_stmt                             { COVER; $$ = $1; }
  ;

include_stmt:
    INCLUDE STRING                           {
                                                COVER;
                                                $$ = MAKE_NODE(make_string_leaf($2));
                                                if (push_file($2) != 0) {
                                                   yyerror("failed to include file: %s", $2);
                                                   YYABORT;
                                                }
                                             }
  ;

instantiate_stmt:
    INSTANTIATE STRING AS IDENTIFIER          {
                                                COVER;
                                                $$ = MAKE_NAMED_NODE("instantiate_stmt", make_string_leaf($2), make_identifier_leaf($4));
                                                const char *instance_source = lexer_token_source_spelling($4);
                                                if (push_instantiated_file($2, instance_source ? instance_source : $4,
                                                                           current_filename,
                                                                           @1.first_line, @1.first_column) != 0) {
                                                   yyerror("failed to instantiate source file: %s", $2);
                                                   YYABORT;
                                                }
                                             }
  ;

parameter_decl_stmt:
    PARAMETER IDENTIFIER ';'                 {
                                                COVER;
                                                if (lexer_declare_instantiation_parameter($2, NULL, current_filename,
                                                                                          @1.first_line, @1.first_column) != 0) {
                                                   YYABORT;
                                                }
                                                $$ = MAKE_NAMED_NODE("parameter_decl_stmt", make_identifier_leaf($2));
                                             }
  | PARAMETER IDENTIFIER ASSIGN INTEGER ';'  {
                                                COVER;
                                                if (lexer_declare_instantiation_parameter($2, $4, current_filename,
                                                                                          @1.first_line, @1.first_column) != 0) {
                                                   YYABORT;
                                                }
                                                $$ = MAKE_NAMED_NODE("parameter_decl_stmt", make_identifier_leaf($2), make_integer_leaf($4));
                                             }
  ;

xform_decl_stmt:
    XFORM opt_identifier '{' xform_list ',' '}' ';' { COVER; $$ = MAKE_NODE($2, $4); }
  | XFORM opt_identifier '{' xform_list '}' ';'     { COVER; $$ = MAKE_NODE($2, $4); }
  ;

opt_identifier:
    IDENTIFIER  { $$ = make_identifier_leaf($1); }
  | %empty      { $$ = make_identifier_leaf(strdup("")); }
  ;

xform_list:
    xform_item                               { COVER; $$ = MAKE_NODE($1); }
  | xform_list ',' xform_item                { COVER; $$ = append_child($1, $3); }
  ;

xform_item:
    CHAR                                     { COVER; $$ = MAKE_NODE(make_string_leaf($1)); }
  | xform_item INTEGER                       { COVER; $$ = append_child($1, make_integer_leaf($2)); }
  ;

mem_decl_stmt:
    MEM IDENTIFIER '{' opt_flags '}' ';'     { COVER; if (register_memname($2) < 0) YYABORT; $$ = MAKE_NODE(make_identifier_leaf($2), $4); }
  ;

cartridge_decl_stmt:
    CARTRIDGE '{' opt_flags '}' ';'          { COVER; $$ = MAKE_NODE($3); }
  ;

bank_name:
    IDENTIFIER                               { COVER; $$ = make_identifier_leaf($1); }
  | MEMNAME                                  { COVER; $$ = make_identifier_leaf($1); }
  ;

bank_decl_stmt:
    BANK bank_name '{' opt_flags '}' ';'     { COVER; $$ = MAKE_NODE($2, $4); }
  ;

type_decl_stmt:
    TYPE IDENTIFIER '{' opt_flags '}' ';'    { COVER; if (register_typename($2) < 0) YYABORT; $$ = MAKE_NODE(make_identifier_leaf($2), $4); attach_typename($2, $$); }
  | TYPE '*' '{' opt_flags '}' ';'           { COVER; if (register_typename("*") < 0) YYABORT; $$ = MAKE_NODE(make_identifier_leaf("*"), $4); attach_typename("*", $$); }
  ;

typedef_decl_stmt:
    TYPEDEF TYPENAME IDENTIFIER ';'          { COVER; if (register_typename($3) < 0) YYABORT; $$ = MAKE_NODE(make_typename_leaf($2), make_identifier_leaf($3)); attach_typename($3, make_typename_leaf($2)); }
  ;

enum_decl_stmt:
    ENUM IDENTIFIER '{' enum_names '}' ';'     { COVER; if (register_typename($2) < 0) YYABORT; $$ = MAKE_NODE(make_identifier_leaf($2), $4); register_enumnames($$); }
  | ENUM IDENTIFIER '{' enum_names ',' '}' ';' { COVER; if (register_typename($2) < 0) YYABORT; $$ = MAKE_NODE(make_identifier_leaf($2), $4); register_enumnames($$); }
  ;

enum_names:
    enum_value                               { COVER; $$ = MAKE_NODE($1); }
  | enum_names ',' enum_value                { COVER; $$ = append_child($1, $3); }
  ;

enum_value:
    IDENTIFIER                               { COVER; $$ = MAKE_NODE(make_identifier_leaf($1)); }
  | IDENTIFIER ASSIGN INTEGER                { COVER; $$ = MAKE_NODE(make_identifier_leaf($1), make_integer_leaf($3)); }
  ;

struct_decl_stmt:
    STRUCT IDENTIFIER ';'                    { COVER; if (register_typename($2) < 0) YYABORT; $$ = make_empty_leaf(); $$->strval = strdup($2); } // Add early to type table
  | STRUCT TYPENAME '{' field_list '}' ';'   { COVER; $$ = append_decl_items(MAKE_NODE(make_identifier_leaf($2)), $4); record_declared_struct_union_size($$, $2, true); }
  | STRUCT IDENTIFIER '{'                    {
                                                COVER;
                                                if (register_typename($2) < 0) YYABORT;  // Add early to type table
                                             }
    field_list '}' ';'                       {
                                                COVER;
                                                $$ = append_decl_items(MAKE_NODE(make_identifier_leaf($2)), $5);
                                                record_declared_struct_union_size($$, $2, true);
                                             }
  ;

union_decl_stmt:
    UNION IDENTIFIER ';'                     { COVER; if (register_typename($2) < 0) YYABORT; $$ = make_empty_leaf(); $$->strval = strdup($2); } // Add early to type table
  | UNION TYPENAME '{' field_list '}' ';'    { COVER; $$ = append_decl_items(MAKE_NODE(make_identifier_leaf($2)), $4); record_declared_struct_union_size($$, $2, false); }
  | UNION IDENTIFIER '{'                     {
                                                COVER;
                                                if (register_typename($2) < 0) YYABORT;  // Add early to type table
                                             }
    field_list '}' ';'                       {
                                                COVER;
                                                $$ = append_decl_items(MAKE_NODE(make_identifier_leaf($2)), $5);
                                                record_declared_struct_union_size($$, $2, false);
                                             }
  ;

defdecl_stmt:
    decl ';'                                 { COVER; $$ = MAKE_NODE($1); }
  | decl_specifiers declarator block         { COVER; $$ = MAKE_NODE($1, $2, $3); }
  ;

field_list:
    field                                    { COVER; $$ = MAKE_NODE($1); }
  | field_list field                         { COVER; $$ = append_child($1, $2); }
  ;

field:
    decl ';'                                 { COVER; $$ = $1; }
  ;

modifier_list:
    modifier_list modifier                   { COVER; $$ = append_child($1, $2); }
  | modifier                                 { COVER; $$ = MAKE_NODE($1); }
  ;

modifier:
    CONST                                    { COVER; $$ = make_identifier_leaf("const"); }
  | EXTERN                                   { COVER; $$ = make_identifier_leaf("extern"); }
  | INLINE                                   { COVER; $$ = make_identifier_leaf("inline"); }
  | PAGE                                     { COVER; $$ = make_identifier_leaf("page"); }
  | ALIGN '(' expr ')'                       { COVER; $$ = MAKE_NAMED_NODE("align_modifier", $3); $$->strval = strdup("align"); }
  | RECOMMEND                                { COVER; $$ = make_identifier_leaf("recommend"); }
  | REF                                      { COVER; $$ = make_identifier_leaf("ref"); }
  | REQUIRE                                  { COVER; $$ = make_identifier_leaf("require"); }
  | STATIC                                   { COVER; $$ = make_identifier_leaf("static"); }
  | NOINIT                                   { COVER; $$ = make_identifier_leaf("noinit"); }
  | WRITEONLY                                { COVER; $$ = make_identifier_leaf("writeonly"); }
  | MEMNAME                                  { COVER; $$ = make_identifier_leaf($1); }
  ;

decl:
    decl_specifiers decl_list                {
                                                COVER;
                                                for (int i = 0; i < $2->count; i++) {
                                                   replace_child($2, i, prepend_children_from($2->children[i], $1));
                                                }
                                                $$ = $2;
                                             }
  ;

decl_list:
    decl_item                                { COVER; $$ = MAKE_NODE($1); }
  | decl_list ',' decl_item                  { COVER; $$ = append_child($1, $3); }
  ;

decl_item:
    decl_subitem                                     { COVER; $$ = MAKE_NODE($1, make_empty_leaf()); }
  | decl_subitem ASSIGN initializer                  { COVER; $$ = MAKE_NODE($1, $3); }
  ;

opt_bitfield_width:
    %empty                                   { COVER; $$ = make_empty_leaf(); }
  | ':' INTEGER                              { COVER; $$ = MAKE_NAMED_NODE("bitfield_width", make_integer_leaf($2)); }
  ;

decl_subitem:
    declarator opt_bitfield_width            { COVER; $$ = append_decl_bitfield($1, $2); }
  | declarator opt_bitfield_width '@' INTEGER
                                             { COVER; $$ = MAKE_NODE(append_decl_bitfield($1, $2), MAKE_NAMED_NODE("rw_addr_spec", make_integer_leaf($4), make_integer_leaf($4))); }
  | declarator opt_bitfield_width '@' IDENTIFIER
                                             {
                                                COVER;
                                                if (!strcmp($4, "none")) {
                                                   $$ = MAKE_NODE(append_decl_bitfield($1, $2), MAKE_NAMED_NODE("rw_addr_spec", make_empty_leaf(), make_empty_leaf()));
                                                }
                                                else {
                                                   $$ = MAKE_NODE(append_decl_bitfield($1, $2), MAKE_NAMED_NODE("rw_addr_spec", make_identifier_leaf($4), make_identifier_leaf($4)));
                                                }
                                             }
  | declarator opt_bitfield_width '@' '[' decl_addr_term '/' decl_addr_term ']'
                                             { COVER; $$ = MAKE_NODE(append_decl_bitfield($1, $2), MAKE_NAMED_NODE("rw_addr_spec", $5, $7)); }
  ;


decl_addr_term:
    INTEGER                                  { COVER; $$ = make_integer_leaf($1); }
  | IDENTIFIER                               { COVER; $$ = make_decl_addr_term($1); }
  | DEFAULT ':' INTEGER ',' bank_address_cases
                                             { COVER; $$ = make_bank_address_term(make_integer_leaf($3), $5); }
  ;

bank_address_cases:
    bank_address_case                        { COVER; $$ = MAKE_NAMED_NODE("bank_address_cases", $1); }
  | bank_address_cases ',' bank_address_case { COVER; $$ = append_child($1, $3); }
  ;

bank_address_case:
    bank_address_name ':' INTEGER            { COVER; $$ = MAKE_NAMED_NODE("bank_address_case", $1, make_integer_leaf($3)); }
  ;

bank_address_name:
    IDENTIFIER                               { COVER; $$ = make_identifier_leaf($1); }
  | MEMNAME                                  { COVER; $$ = make_identifier_leaf($1); }
  ;

decl_specifiers:
    TYPENAME                                 { COVER; $$ = MAKE_NODE(make_empty_leaf(), make_typename_leaf($1)); }
  | modifier_list TYPENAME                   { COVER; $$ = MAKE_NODE($1, make_typename_leaf($2)); }
  ;

declarator:
    pointer direct_declarator                { COVER; $$ = MAKE_NODE($1); $$ = append_children_from($$, $2); }
  | direct_declarator                        { COVER; $$ = MAKE_NODE(make_integer_leaf(strdup("0"))); $$->children[0]->name = "pointer"; $$ = append_children_from($$, $1); }
  | pointer                                  { COVER; $$ = MAKE_NODE($1, make_empty_leaf()); }
  | %empty                                   { COVER; $$ = MAKE_NODE(make_integer_leaf(strdup("0")), make_empty_leaf()); $$->children[0]->name = "pointer"; }
  ;

pointer:
    '*'                                      { COVER; $$ = make_integer_leaf(strdup("1")); $$->name = "pointer"; }
  | '*' pointer                              { COVER; $$ = $2; increment_integer_leaf($$); }
  ;

direct_declarator:
    IDENTIFIER                               { COVER; $$ = MAKE_NODE(make_identifier_leaf($1)); }
  | DOLLAR_DOLLAR                            { COVER; $$ = MAKE_NODE(make_identifier_leaf(strdup("$$"))); }
  | dra_pseudo                               { COVER; $$ = MAKE_NODE($1); }
  | '(' declarator ')'                       { COVER; $$ = MAKE_NODE($2); }
  | direct_declarator '[' case_term ']' { COVER; $$ = append_child($1, make_array_extent_leaf($3)); }
  | direct_declarator '(' parameter_list ')' { COVER; $$ = append_child($1, $3); }
  | direct_declarator '(' ')'                { COVER; $$ = append_child($1, MAKE_NAMED_NODE("parameter_list", NULL)); }
  ;

parameter_list:
    parameter_list ',' parameter             { COVER; $$ = append_child($1, $3); }
  | parameter                                { COVER; $$ = MAKE_NODE($1); }
  ;

parameter:
    decl_specifiers decl_item                { COVER; $$ = MAKE_NODE($1, $2); }
  ;

cast_type:
    decl_specifiers declarator               { COVER; $$ = MAKE_NAMED_NODE("cast_type", $1, $2); }
  ;

block:
    '{' statement_list '}'                   { COVER; $$ = $2; }
  ;

statement_list:
    %empty                                   { COVER; $$ = MAKE_NODE(NULL); }
  | statement statement_list                 { COVER; $$ = prepend_child($2, $1); }
  ;

statement:
    block                                    { COVER; $$ = $1; }
  | ASM_BLOCK_BEGIN statement_list ASM_BLOCK_END { COVER; $$ = $2; }
  | expr_stmt                                { COVER; $$ = $1; }
  | defdecl_stmt                             {
                                                COVER;
                                                if ($1->count == 3) {
                                                   error_user("[%s:%d.%d] function definition is not allowed inside a function body",
                                                              $1->file, $1->line, $1->column);
                                                }
                                                $$ = $1;
                                             }
  | return_stmt                              { COVER; $$ = $1; }
  | goto_stmt                                { COVER; $$ = $1; }
  | break_stmt                               { COVER; $$ = $1; }
  | continue_stmt                            { COVER; $$ = $1; }
  | switch_stmt                              { COVER; $$ = $1; }
  | if_stmt                                  { COVER; $$ = $1; }
  | while_stmt                               { COVER; $$ = $1; }
  | for_stmt                                 { COVER; $$ = $1; }
  | do_stmt                                  { COVER; $$ = $1; }
  | label_stmt                               { COVER; $$ = $1; }
  | asm_stmt                                 { COVER; $$ = $1; }
  ;

asm_stmt:
    ASM                                      { COVER; $$ = MAKE_NODE(make_asm_leaf($1)); }
  ;

return_stmt:
    RETURN opt_expr ';'                      { COVER; $$ = MAKE_NODE($2); }
  ;

goto_stmt:
    GOTO IDENTIFIER ';'                      { COVER; $$ = MAKE_NODE(make_identifier_leaf($2)); }
  ;

break_stmt:
    BREAK ';'                                { COVER; $$ = MAKE_NODE(make_empty_leaf()); }
  | BREAK IDENTIFIER ';'                     { COVER; $$ = MAKE_NODE(make_identifier_leaf($2)); }
  ;

continue_stmt:
    CONTINUE ';'                             { COVER; $$ = MAKE_NODE(make_empty_leaf()); }
  | CONTINUE IDENTIFIER ';'                  { COVER; $$ = MAKE_NODE(make_identifier_leaf($2)); }
  ;

switch_stmt:
    SWITCH '(' expr ')' '{' case_section '}' { COVER; $$ = MAKE_NODE($3,$6); }
  ;

if_stmt:
    IF '(' expr ')' block ELSE block         { COVER; $$ = MAKE_NODE($3, $5, $7); }
  | IF '(' expr ')' block                    { COVER; $$ = MAKE_NODE($3, $5); }
  ;

while_stmt:
    WHILE '(' expr ')' block                 { COVER; $$ = MAKE_NODE($3, $5); }
  ;

for_init:
    %empty                                   { COVER; $$ = make_empty_leaf(); }
  | expr                                     { COVER; $$ = $1; }
  | decl                                     { COVER; $$ = MAKE_NAMED_NODE("defdecl_stmt", $1); }
  ;

for_stmt:
    FOR '(' for_init ';' opt_expr ';' opt_expr ')' block { COVER; $$ = MAKE_NODE($3, $5, $7, $9); }
  ;

do_stmt:
    DO block WHILE '(' expr ')' ';'          { COVER; $$ = MAKE_NODE($2, $5); }
  ;

label_stmt:
    IDENTIFIER ':' statement                 { COVER; $$ = MAKE_NODE(make_identifier_leaf($1), $3); }
  ;

initializer:
    assign_expr                              { COVER; $$ = $1; }
  | array_initializer                        { COVER; $$ = $1; }
  ;

array_initializer:
    '{' expr_list ',' '}'                    { COVER; $$ = $2; }
  | '{' expr_list '}'                        { COVER; $$ = $2; }
  ;

expr_list:
    named_expr                               { COVER; $$ = $1; }
  | expr_list ',' named_expr                 { COVER; if (!strcmp($1->name, "expr_list")) { $$ = append_list_item($1, $3); } else { $$ = MAKE_NODE($1, $3); } }
;

named_expr:
    initializer                              { COVER; $$ = MAKE_NODE(make_empty_leaf(), $1); }
  | '.' IDENTIFIER ASSIGN initializer        { COVER; $$ = MAKE_NODE(make_identifier_leaf($2), $4); }
  ;

expr_stmt:
    expr ';'                                 { COVER; $$ = $1; }
  | ';'                                      { COVER; $$ = make_empty_leaf(); }
  ;

opt_expr:
    %empty                                   { COVER; $$ = make_empty_leaf(); }
  | expr                                     { COVER; $$ = $1; }
  ;

expr:
    comma_expr                               { COVER; $$ = $1; }
  ;

comma_expr:
    assign_expr                              { COVER; $$ = $1; }
  | comma_expr ',' assign_expr               { COVER; if (!strcmp($1->name, "comma_expr")) { $$ = append_child($1, $3); } else { $$ = MAKE_NAMED_NODE("comma_expr", $1, $3); } }
  ;

conditional_expr:
    logical_or_expr                             { COVER; $$ = $1; }
  | logical_or_expr '?' expr ':' conditional_expr  { COVER; $$ = MAKE_NODE(make_identifier_leaf("?:"), $1, $3, $5); }
  ;

assign_expr:
    conditional_expr                              { COVER; $$ = MAKE_NODE($1); }
  | dra_pseudo ASSIGN initializer                 { COVER; $$ = MAKE_NAMED_NODE("dra_assign", $1, $3); }
  | lvalue ASSIGN initializer                     { COVER; $$ = MAKE_NODE(make_identifier_leaf(":="), $1, $3); }
  | lvalue ADD_ASSIGN assign_expr                 { COVER; $$ = MAKE_NODE(make_identifier_leaf("+="), $1, $3); }
  | lvalue SUB_ASSIGN assign_expr                 { COVER; $$ = MAKE_NODE(make_identifier_leaf("-="), $1, $3); }
  | lvalue MUL_ASSIGN assign_expr                 { COVER; $$ = MAKE_NODE(make_identifier_leaf("*="), $1, $3); }
  | lvalue DIV_ASSIGN assign_expr                 { COVER; $$ = MAKE_NODE(make_identifier_leaf("/="), $1, $3); }
  | lvalue MOD_ASSIGN assign_expr                 { COVER; $$ = MAKE_NODE(make_identifier_leaf("%="), $1, $3); }
  | lvalue AND_ASSIGN assign_expr                 { COVER; $$ = MAKE_NODE(make_identifier_leaf("&="), $1, $3); }
  | lvalue OR_ASSIGN assign_expr                  { COVER; $$ = MAKE_NODE(make_identifier_leaf("|="), $1, $3); }
  | lvalue XOR_ASSIGN assign_expr                 { COVER; $$ = MAKE_NODE(make_identifier_leaf("^="), $1, $3); }
  | lvalue LSHIFT_ASSIGN assign_expr              { COVER; $$ = MAKE_NODE(make_identifier_leaf("<<="), $1, $3); }
  | lvalue RSHIFT_ASSIGN assign_expr              { COVER; $$ = MAKE_NODE(make_identifier_leaf(">>="), $1, $3); }
  ;

logical_or_expr:
    logical_and_expr                         { COVER; $$ = $1; }
  | logical_or_expr OR logical_and_expr      { COVER; $$ = MAKE_NAMED_NODE("||", $1, $3); }
  ;

logical_and_expr:
    bitwise_or_expr                          { COVER; $$ = $1; }
  | logical_and_expr AND bitwise_or_expr     { COVER; $$ = MAKE_NAMED_NODE("&&", $1, $3); }
  ;

bitwise_or_expr:
    bitwise_xor_expr                         { COVER; $$ = $1; }
  | bitwise_or_expr '|' bitwise_xor_expr     { COVER; $$ = MAKE_NAMED_NODE("|", $1, $3); }
  ;

bitwise_xor_expr:
    bitwise_and_expr                         { COVER; $$ = $1; }
  | bitwise_xor_expr '^' bitwise_and_expr    { COVER; $$ = MAKE_NAMED_NODE("^", $1, $3); }
  ;

bitwise_and_expr:
    equality_expr                            { COVER; $$ = $1; }
  | bitwise_and_expr '&' equality_expr       { COVER; $$ = MAKE_NAMED_NODE("&", $1, $3); }
  ;

equality_expr:
    relational_expr                          { COVER; $$ = $1; }
  | equality_expr EQ relational_expr         { COVER; $$ = MAKE_NAMED_NODE("==", $1, $3); }
  | equality_expr NE relational_expr         { COVER; $$ = MAKE_NAMED_NODE("!=", $1, $3); }
  ;

relational_expr:
    shift_expr                               { COVER; $$ = $1; }
  | relational_expr '<' shift_expr           { COVER; $$ = MAKE_NAMED_NODE("<", $1, $3); }
  | relational_expr '>' shift_expr           { COVER; $$ = MAKE_NAMED_NODE(">", $1, $3); }
  | relational_expr LE shift_expr            { COVER; $$ = MAKE_NAMED_NODE("<=", $1, $3); }
  | relational_expr GE shift_expr            { COVER; $$ = MAKE_NAMED_NODE(">=", $1, $3); }
  ;

shift_expr:
    additive_expr                            { COVER; $$ = $1; }
  | shift_expr LSHIFT additive_expr          { COVER; $$ = MAKE_NAMED_NODE("<<", $1, $3); }
  | shift_expr RSHIFT additive_expr          { COVER; $$ = MAKE_NAMED_NODE(">>", $1, $3); }
  ;

additive_expr:
    multiplicative_expr                      { COVER; $$ = $1; }
  | additive_expr '+' multiplicative_expr    { COVER; $$ = MAKE_NAMED_NODE("+", $1, $3); }
  | additive_expr '-' multiplicative_expr    { COVER; $$ = MAKE_NAMED_NODE("-", $1, $3); }
  ;

multiplicative_expr:
    unary_expr                               { COVER; $$ = $1; }
  | multiplicative_expr '*' unary_expr       { COVER; $$ = MAKE_NAMED_NODE("*", $1, $3); }
  | multiplicative_expr '/' unary_expr       { COVER; $$ = MAKE_NAMED_NODE("/", $1, $3); }
  | multiplicative_expr '%' unary_expr       { COVER; $$ = MAKE_NAMED_NODE("%", $1, $3); }
  ;

lvalue:
    unary_lvalue                            { COVER; $$ = $1; }
  ;

unary_lvalue:
    postfix_lvalue                          { COVER; $$ = $1; }
  | INC unary_lvalue                        { COVER; $$ = append_child($2, make_identifier_leaf("pre++")); }
  | DEC unary_lvalue                        { COVER; $$ = append_child($2, make_identifier_leaf("pre--")); }
  | '*' unary_lvalue                        { COVER; $$ = MAKE_NAMED_NODE("lvalue", MAKE_NAMED_NODE("*", $2), make_empty_leaf()); }
  | '*' '(' cast_type ')' unary_expr        { COVER; $$ = MAKE_NAMED_NODE("lvalue", MAKE_NAMED_NODE("*", MAKE_NAMED_NODE("cast", $3, $5)), make_empty_leaf()); }
  ;

postfix_lvalue:
    postfix_lvalue_core                     { COVER; $$ = $1; }
  | postfix_lvalue_core INC                 { COVER; $$ = append_child($1, make_identifier_leaf("post++")); }
  | postfix_lvalue_core DEC                 { COVER; $$ = append_child($1, make_identifier_leaf("post--")); }
  ;

postfix_lvalue_core:
    lvalue_primary                          { COVER; $$ = $1; }
  | postfix_lvalue_core '[' expr ']'        { COVER; replace_child($1, 1, MAKE_NAMED_NODE("[", $1->children[1], $3)); $$ = $1; }
  | postfix_lvalue_core '.' IDENTIFIER      { COVER; replace_child($1, 1, MAKE_NAMED_NODE(".", $1->children[1], make_identifier_leaf($3))); $$ = $1; }
  | postfix_lvalue_core ARROW IDENTIFIER    { COVER; replace_child($1, 1, MAKE_NAMED_NODE("->", $1->children[1], make_identifier_leaf($3))); $$ = $1; }
  ;

lvalue_primary:
    IDENTIFIER                              { COVER; $$ = MAKE_NAMED_NODE("lvalue", MAKE_NAMED_NODE("lvalue_base", make_identifier_leaf($1)), make_empty_leaf()); }
  | DOLLAR_DOLLAR                           { COVER; $$ = MAKE_NAMED_NODE("lvalue", MAKE_NAMED_NODE("lvalue_base", make_identifier_leaf(strdup("$$"))), make_empty_leaf()); }
  | '(' lvalue ')'                          { COVER; $$ = $2; }
  ;

unary_expr:
    postfix_expr %prec LOWER_THAN_RPAREN      { COVER; $$ = $1; }
  | SIZEOF sizeof_operand                    { COVER; $$ = MAKE_NAMED_NODE("sizeof", $2); }
  | '!' unary_expr                           { COVER; $$ = MAKE_NAMED_NODE("!", $2); }
  | '~' unary_expr                           { COVER; $$ = MAKE_NAMED_NODE("~", $2); }
  | '-' unary_expr                           { COVER; $$ = MAKE_NAMED_NODE("-", $2); }
  | '+' unary_expr                           { COVER; $$ = MAKE_NAMED_NODE("+", $2); }
  | '&' unary_expr                           { COVER; $$ = MAKE_NAMED_NODE("&", $2); }
  | READ_ADDRESS unary_expr                  { COVER; $$ = MAKE_NAMED_NODE("&<", $2); }
  | WRITE_ADDRESS unary_expr                 { COVER; $$ = MAKE_NAMED_NODE("&>", $2); }
  | '(' FLAG ')' unary_expr                  { COVER; $$ = MAKE_NAMED_NODE("flag_cast", make_identifier_leaf($2), $4); }
  | '(' cast_type ')' unary_expr             { COVER; $$ = MAKE_NAMED_NODE("cast", $2, $4); }
  ;


sizeof_operand:
    '(' expr ')'                             { COVER; $$ = MAKE_NAMED_NODE("sizeof_expr", $2); }
  | '(' cast_type ')'                        { COVER; $$ = MAKE_NAMED_NODE("sizeof_type", $2); }
  ;

postfix_expr:
    primary_expr                             { COVER; $$ = $1; }
  | postfix_expr '(' arg_list ')'            { COVER; $$ = MAKE_NAMED_NODE("()", $1, $3); }
  ;

primary_expr:
    num_primary_expr                         { COVER; $$ = $1; }
  | nonnum_primary_expr                      { COVER; $$ = $1; }
  ;

num_primary_expr:
    INTEGER                                  { COVER; $$ = make_integer_leaf($1); }
  | INTEGER '`' TYPENAME                     { COVER; $$ = make_integer_leaf_with_type($1, make_typename_leaf($3)); }
  | ENUMNAME                                 { COVER; $$ = make_enumname_expr($1); }
  | ENUMNAME '`' TYPENAME                    { COVER; $$ = make_enumname_expr_with_type($1, make_typename_leaf($3)); }
  | CHAR                                     { COVER; $$ = do_xform(make_char_leaf($1), NULL); }
  | CHAR '`' XFORMNAME                       { COVER; $$ = do_xform(make_char_leaf($1), $3); }
  ;

nonnum_primary_expr:
    STRING                                   { COVER; $$ = do_xform(make_string_leaf($1), NULL); }
  | STRING '`' XFORMNAME                     { COVER; $$ = do_xform(make_string_leaf($1), $3); }
  | dra_pseudo                               { COVER; $$ = $1; }
  | lvalue %prec LOWER_THAN_RPAREN           { COVER; $$ = $1; }
  | '(' expr ')'                             { COVER; $$ = $2; }
  ;

dra_pseudo:
    DRA_A                                    { COVER; $$ = make_dra_leaf("$A"); }
  | DRA_X                                    { COVER; $$ = make_dra_leaf("$X"); }
  | DRA_Y                                    { COVER; $$ = make_dra_leaf("$Y"); }
  | DRA_S                                    { COVER; $$ = make_dra_leaf("$S"); }
  | DRA_C                                    { COVER; $$ = make_dra_leaf("$C"); }
  | DRA_Z                                    { COVER; $$ = make_dra_leaf("$Z"); }
  | DRA_I                                    { COVER; $$ = make_dra_leaf("$I"); }
  | DRA_D                                    { COVER; $$ = make_dra_leaf("$D"); }
  | DRA_V                                    { COVER; $$ = make_dra_leaf("$V"); }
  | DRA_N                                    { COVER; $$ = make_dra_leaf("$N"); }
  ;

arg_list:
    %empty                                   { COVER; $$ = MAKE_NAMED_NODE("expr_args", NULL); }
  | expr_args                                { COVER; $$ = $1; }
  ;

expr_args:
    assign_expr                              { COVER; $$ = MAKE_NODE($1); }
  | expr_args ',' assign_expr                { COVER; $$ = append_child($1, $3); }
  ;


case_section:
    case_section case_block                  { COVER; $$ = append_child($1, $2); }
  | case_block                               { COVER; $$ = MAKE_NODE($1); }
  ;

case_block:
    CASE case_choice ':' statement_list      { COVER; $$ = MAKE_NODE($2, $4); }
  | DEFAULT ':' statement_list               { COVER; $$ = MAKE_NODE(make_empty_leaf(), $3); }
  ;

case_choice:
    case_term                                { COVER; $$ = MAKE_NODE($1); }
  | case_term TO case_term                   { COVER; $$ = MAKE_NODE($1, $3); }
  ;

case_term:
    case_conditional_expr                    { COVER; $$ = $1; }
  ;

case_conditional_expr:
    case_logical_or_expr                     { COVER; $$ = $1; }
  | case_logical_or_expr '?' case_conditional_expr ':' case_conditional_expr
                                             { COVER; $$ = MAKE_NODE(make_identifier_leaf("?:"), $1, $3, $5); }
  ;

case_logical_or_expr:
    case_logical_and_expr                                  { COVER; $$ = $1; }
  | case_logical_or_expr OR case_logical_and_expr          { COVER; $$ = MAKE_NAMED_NODE("||", $1, $3); }
  ;

case_logical_and_expr:
    case_bitwise_or_expr                                   { COVER; $$ = $1; }
  | case_logical_and_expr AND case_bitwise_or_expr         { COVER; $$ = MAKE_NAMED_NODE("&&", $1, $3); }
  ;

case_bitwise_or_expr:
    case_bitwise_xor_expr                                  { COVER; $$ = $1; }
  | case_bitwise_or_expr '|' case_bitwise_xor_expr         { COVER; $$ = MAKE_NAMED_NODE("|", $1, $3); }
  ;

case_bitwise_xor_expr:
    case_bitwise_and_expr                                  { COVER; $$ = $1; }
  | case_bitwise_xor_expr '^' case_bitwise_and_expr        { COVER; $$ = MAKE_NAMED_NODE("^", $1, $3); }
  ;

case_bitwise_and_expr:
    case_equality_expr                                     { COVER; $$ = $1; }
  | case_bitwise_and_expr '&' case_equality_expr           { COVER; $$ = MAKE_NAMED_NODE("&", $1, $3); }
  ;

case_equality_expr:
    case_relational_expr                                   { COVER; $$ = $1; }
  | case_equality_expr EQ case_relational_expr             { COVER; $$ = MAKE_NAMED_NODE("==", $1, $3); }
  | case_equality_expr NE case_relational_expr             { COVER; $$ = MAKE_NAMED_NODE("!=", $1, $3); }
  ;

case_relational_expr:
    case_shift_expr                                        { COVER; $$ = $1; }
  | case_relational_expr '<' case_shift_expr               { COVER; $$ = MAKE_NAMED_NODE("<", $1, $3); }
  | case_relational_expr '>' case_shift_expr               { COVER; $$ = MAKE_NAMED_NODE(">", $1, $3); }
  | case_relational_expr LE case_shift_expr                { COVER; $$ = MAKE_NAMED_NODE("<=", $1, $3); }
  | case_relational_expr GE case_shift_expr                { COVER; $$ = MAKE_NAMED_NODE(">=", $1, $3); }
  ;

case_shift_expr:
    case_additive_expr                                     { COVER; $$ = $1; }
  | case_shift_expr LSHIFT case_additive_expr              { COVER; $$ = MAKE_NAMED_NODE("<<", $1, $3); }
  | case_shift_expr RSHIFT case_additive_expr              { COVER; $$ = MAKE_NAMED_NODE(">>", $1, $3); }
  ;

case_additive_expr:
    case_multiplicative_expr                               { COVER; $$ = $1; }
  | case_additive_expr '+' case_multiplicative_expr        { COVER; $$ = MAKE_NAMED_NODE("+", $1, $3); }
  | case_additive_expr '-' case_multiplicative_expr        { COVER; $$ = MAKE_NAMED_NODE("-", $1, $3); }
  ;

case_multiplicative_expr:
    case_unary_expr                                        { COVER; $$ = $1; }
  | case_multiplicative_expr '*' case_unary_expr           { COVER; $$ = MAKE_NAMED_NODE("*", $1, $3); }
  | case_multiplicative_expr '/' case_unary_expr           { COVER; $$ = MAKE_NAMED_NODE("/", $1, $3); }
  | case_multiplicative_expr '%' case_unary_expr           { COVER; $$ = MAKE_NAMED_NODE("%", $1, $3); }
  ;

case_unary_expr:
    case_primary_expr                                      { COVER; $$ = $1; }
  | '!' case_unary_expr                                    { COVER; $$ = MAKE_NAMED_NODE("!", $2); }
  | '~' case_unary_expr                                    { COVER; $$ = MAKE_NAMED_NODE("~", $2); }
  | '-' case_unary_expr                                    { COVER; $$ = MAKE_NAMED_NODE("-", $2); }
  | '+' case_unary_expr                                    { COVER; $$ = MAKE_NAMED_NODE("+", $2); }
  ;

case_primary_expr:
    case_num_primary_expr                                  { COVER; $$ = $1; }
  | '(' case_conditional_expr ')'                          { COVER; $$ = $2; }
  ;

case_num_primary_expr:
    INTEGER                                                { COVER; $$ = make_integer_leaf($1); }
  | INTEGER '`' TYPENAME                                   { COVER; $$ = make_integer_leaf_with_type($1, make_typename_leaf($3)); }
  | CHAR                                                   { COVER; $$ = do_xform(make_char_leaf($1), NULL); }
  | CHAR '`' XFORMNAME                                     { COVER; $$ = do_xform(make_char_leaf($1), $3); }
  | ENUMNAME                                               { COVER; $$ = make_enumname_expr($1); }
  | ENUMNAME '`' TYPENAME                                  { COVER; $$ = make_enumname_expr_with_type($1, make_typename_leaf($3)); }
  | SIZEOF sizeof_operand                                  { COVER; $$ = MAKE_NAMED_NODE("sizeof", $2); }
  ;

opt_flags:
    flag_list                                { COVER; $$ = $1; }
  | %empty                                   { COVER; $$ = make_empty_leaf(); }
  ;

flag_list:
    flag_list flag                           { COVER; $$ = append_child($1, $2); }
  | flag                                     { COVER; $$ = MAKE_NODE($1); }
  ;

flag:
    FLAG                                     { COVER; $$ = make_identifier_leaf($1); }
  ;

%%

/* vim: set expandtab nu nowrap tabstop=3 shiftwidth=3 softtabstop=3: */
