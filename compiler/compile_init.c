//! @file compiler/compile_init.c
//! @brief Implements initializer lowering for the VCSC compiler.
//! @ingroup compiler

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <ctype.h>
#include <limits.h>

#include "ast.h"
#include "builtin.h"
#include "compile.h"
#include "compile_expr_info.h"
#include "compile_init.h"
#include "compile_internal.h"
extern uint8_t get_compiled_cartridge_bankcall_payload_bytes(void);
#include "compile_support.h"
#include "compile_function_registry.h"
#include "compile_type.h"
#include "emit.h"
#include "check_stack.h"
#include "integer.h"
#include "messages.h"
#include "typename.h"
#include "xray.h"
#include "lextern.h"

typedef struct PendingGlobalInit {
   const char *name;
   const char *symbol;
   const ASTNode *type;
   const ASTNode *declarator;
   ASTNode *expression;
   int size;
   bool is_zeropage;
   bool is_absolute_ref;
   bool is_swapram;
   const char *read_expr;
   const char *write_expr;
} PendingGlobalInit;

static PendingGlobalInit *pending_global_inits = NULL;

/* A file-scope `const` object whose initializer was folded entirely at link time
 * is a compile-time constant, not merely a read-only runtime table.  Recording its
 * link-time bytes lets a later declaration read one of those bytes as a constant
 * expression, so a table DERIVED from another table is itself link-time data
 * instead of a RAM object plus a startup copy.
 *
 * Only byte-granular objects are recorded.  A wider element type would need its
 * own decode and sign handling to yield a value rather than a byte, and nothing
 * needs that yet; an unrecorded object simply keeps today's behaviour, which is a
 * runtime read. */
typedef struct {
   char *name;
   unsigned char *bytes;
   int size;
} ConstLinkTimeTable;

static ConstLinkTimeTable *const_link_time_tables = NULL;
static int const_link_time_table_count = 0;

//! @brief Check the widths handled by the ordinary runtime integer operators.
static const ASTNode *fixed_binary_integer_type(const ASTNode *type) {
   if (!type_is_promotable_integer(type) || type_is_bcd_integer(type)) return NULL;
   int size = type_size_from_node(type);
   return size >= 1 && size <= 4 ? type : NULL;
}

//! @brief Decode the low bytes at a known binary width without host signed overflow.
static long long fixed_binary_integer_value(unsigned long long bits, const ASTNode *type) {
   unsigned int width = (unsigned int) type_size_from_node(type) * 8U;
   unsigned long long modulus = 1ULL << width;

   bits &= modulus - 1;
   if (type_is_signed_integer(type) && (bits & (modulus >> 1))) {
      return (long long) bits - (long long) modulus;
   }
   return (long long) bits;
}

//! @brief Preserve the declared representation of a resolved integer operand.
void init_const_set_integer_type(InitConstValue *value, const ASTNode *type,
                                 const ASTNode *declarator) {
   type = declarator_is_plain_value(declarator) ? fixed_binary_integer_type(type) : NULL;
   if (value->kind == INIT_CONST_INT && type) {
      value->i = fixed_binary_integer_value((unsigned long long) value->i, type);
      value->int_type = type;
      value->int_text = NULL;
   }
}

/** @brief A file-scope `const` scalar whose value is known when compilation finishes.
 *
 * This is the SCALAR counterpart of ConstLinkTimeTable, and it exists for a different
 * reason.  A recorded table lets a later declaration read one of its BYTES as a
 * constant; this lets the expression compiler read the object ITSELF as a constant, so
 * that an expression using it folds instead of being computed byte by byte at runtime.
 *
 * The two pay off differently, which is worth being precise about.  A bare read is
 * already cheap -- `v := W` compiles to the same four instructions as `v := 300` --
 * so replacing a load with an immediate saves nothing there.  What is expensive is
 * arithmetic ON the constant: `v := W & 255` costs 26 instructions against 4 for
 * `v := 300 & 255`, because the expression cannot fold and runs through scratch a byte
 * at a time.  Folding the value fixes that; it does not depend on eliding storage. */
typedef struct ConstScalarValue {
   char *name;
   long long value;
   const ASTNode *int_type;
} ConstScalarValue;

static ConstScalarValue *const_scalar_values = NULL;
static int const_scalar_value_count = 0;

/** @brief Record a file-scope `const` scalar's folded bytes as a compile-time value.
 *
 * Only a genuine scalar is recorded -- an array is left to ConstLinkTimeTable, and a
 * value wider than an InitConstValue's long long is left alone rather than truncated.
 * Little-endian is the encoding the emitter itself writes (see compile_type.c), so the
 * bytes are decoded exactly as they would be read back at runtime. */
void const_scalar_value_record(const char *name, const unsigned char *bytes, int size,
                               const ASTNode *type) {
   unsigned long long bits = 0;
   long long value;
   int i;

   if (!name || !*name || !bytes || size < 1 || size > (int) sizeof(value)) {
      return;
   }
   for (i = size - 1; i >= 0; i--) {
      bits = (bits << 8) | bytes[i];
   }
   type = fixed_binary_integer_type(type);
   value = type ? fixed_binary_integer_value(bits, type) : (long long) bits;
   for (i = 0; i < const_scalar_value_count; i++) {
      if (!strcmp(const_scalar_values[i].name, name)) {
         const_scalar_values[i].value = value;
         const_scalar_values[i].int_type = type;
         return;
      }
   }
   const_scalar_values = (ConstScalarValue *) realloc(const_scalar_values,
                                                      sizeof(ConstScalarValue) *
                                                      (size_t) (const_scalar_value_count + 1));
   if (!const_scalar_values) {
      error_unreachable("out of memory recording const scalar '%s'", name);
   }
   const_scalar_values[const_scalar_value_count].name = strdup(name);
   const_scalar_values[const_scalar_value_count].value = value;
   const_scalar_values[const_scalar_value_count].int_type = type;
   const_scalar_value_count++;
}

static const ConstScalarValue *const_scalar_lookup_record(const char *name) {
   if (!name || !*name) return NULL;
   for (int i = 0; i < const_scalar_value_count; i++) {
      if (!strcmp(const_scalar_values[i].name, name)) {
         return &const_scalar_values[i];
      }
   }
   return NULL;
}

/** @brief Read back a recorded const scalar, or false if the name has no recorded value. */
bool const_scalar_value_lookup(const char *name, long long *out) {
   const ConstScalarValue *record = const_scalar_lookup_record(name);
   if (!record || !out) return false;
   *out = record->value;
   return true;
}

/** @brief Resolve a name to a recorded const scalar, honouring local shadowing.
 *
 * A local declaration of the same name shadows the file-scope object, so consulting the
 * table first would substitute the WRONG value -- `page const uint8_t K := 7;` together
 * with `uint8_t K;` in a function body is legal today.  The Context is therefore asked
 * first, and the table is only consulted when the name resolves to nothing local. */
static bool const_scope_constant_resolver(const char *name, InitConstValue *out, void *opaque) {
   Context *ctx = (Context *) opaque;
   const ConstScalarValue *record;

   if (!name || !out) {
      return false;
   }
   if (ctx && ctx_lookup(ctx, name)) {
      /* Shadowed by a local.  If the inliner has already proven that local constant,
       * its own value is the right answer; otherwise there is nothing to fold and the
       * expression must be compiled as written. */
      ContextEntry *entry = ctx_lookup(ctx, name);
      if (!entry->has_const_value) {
         return false;
      }
      memset(out, 0, sizeof(*out));
      out->kind = INIT_CONST_INT;
      out->i = entry->const_value;
      init_const_set_integer_type(out, entry->type, entry->declarator);
      return true;
   }
   record = const_scalar_lookup_record(name);
   if (!record) {
      return false;
   }
   memset(out, 0, sizeof(*out));
   out->kind = INIT_CONST_INT;
   out->i = record->value;
   out->int_type = record->int_type;
   return true;
}

/** @brief Evaluate a constant expression that may name a const scalar, in this scope.
 *
 * This is eval_constant_initializer_expr with the const-scalar resolver installed.  It
 * is a separate entry point rather than a change to the existing one because a constant
 * expression is also evaluated while PARSING -- to fold an array extent -- where no
 * scope has been built and no const scalar has been recorded.  Leaving the no-context
 * entry point alone keeps that path exactly as it was. */
bool eval_constant_initializer_expr_in_scope(ASTNode *expr, Context *ctx, InitConstValue *out) {
   return eval_constant_initializer_expr_resolved(expr, out, const_scope_constant_resolver, ctx);
}

/* Keep generated .byte directives comfortably below assembler/source-reader
 * line-buffer limits.  This is an output-format detail; C26 source objects do
 * not need to be split merely to constrain generated S26 line length. */
#define INITIALIZER_BYTES_PER_ASM_LINE 128

static bool build_initializer_bytes(unsigned char *buf, int buf_size, int base_offset, const ASTNode *init, const ASTNode *type, const ASTNode *declarator, int total_size);

//! @brief Record a file-scope `const` object's link-time bytes as a compile-time constant table.
void const_link_time_table_record(const char *name, const unsigned char *bytes, int size, int elem_size) {
   ConstLinkTimeTable *items;
   int i;

   if (!name || !*name || !bytes || size <= 0) {
      return;
   }
   /* Only byte-granular tables are readable as constants here; see the type
    * comment.  An object of any other element size keeps its runtime-read
    * behaviour rather than being recorded with a width this code cannot honour. */
   if (elem_size != 1) {
      return;
   }
   for (i = 0; i < const_link_time_table_count; i++) {
      if (!strcmp(const_link_time_tables[i].name, name)) {
         /* A later declaration of the same name supersedes the earlier one, which
          * is what a redeclaration inside a second instantiation of one template
          * must see. */
         free(const_link_time_tables[i].bytes);
         memcpy(const_link_time_tables[i].bytes, bytes, (size_t) size);
         const_link_time_tables[i].size = size;
         return;
      }
   }
   items = (ConstLinkTimeTable *) realloc(const_link_time_tables,
                                          sizeof(*items) * (size_t) (const_link_time_table_count + 1));
   if (!items) {
      error_unreachable("out of memory");
   }
   const_link_time_tables = items;
   items = &const_link_time_tables[const_link_time_table_count++];
   items->name = strdup(name);
   items->bytes = (unsigned char *) malloc((size_t) size);
   if (!items->name || !items->bytes) {
      error_unreachable("out of memory");
   }
   memcpy(items->bytes, bytes, (size_t) size);
   items->size = size;
}

//! @brief Read one recorded link-time table byte as a constant value.
bool const_link_time_table_byte(const ASTNode *at, const char *name, long long index, long long *out) {
   int i;

   if (!name || !*name || !out || index < 0) {
      return false;
   }
   for (i = 0; i < const_link_time_table_count; i++) {
      if (strcmp(const_link_time_tables[i].name, name)) {
         continue;
      }
      if (index >= (long long) const_link_time_tables[i].size) {
         /* Out of range.  A constant expression has no runtime bounds check left
          * to defer to, so this is refused rather than folded to whatever byte
          * would follow the table in link-time data. */
         error_user("[%s:%d.%d] constant read index %lld must be less than the size of link-time table '%s' (%d)",
                    at && at->file ? at->file : "<unknown>",
                    at ? at->line : 0, at ? at->column : 0,
                    index, name, const_link_time_tables[i].size);
         return false;
      }
      *out = (long long) const_link_time_tables[i].bytes[(size_t) index];
      return true;
   }
   return false;
}

//! @brief Return whether a constant initializer explicitly names a packed-BCD type.
static bool initializer_expr_mentions_bcd_type(const ASTNode *expr) {
   const ASTNode *literal_type;

   expr = unwrap_expr_node((ASTNode *) expr);
   if (!expr) {
      return false;
   }

   literal_type = literal_annotation_type(expr);
   if (literal_type && type_is_bcd_integer(literal_type)) {
      return true;
   }
   if (!strcmp(expr->name, "cast")) {
      const ASTNode *target_type = cast_expr_target_type(expr);
      if (target_type && type_is_bcd_integer(target_type)) {
         return true;
      }
   }

   for (int i = 0; i < expr->count; i++) {
      if (initializer_expr_mentions_bcd_type(expr->children[i])) {
         return true;
      }
   }
   return false;
}

//! @brief Enforce packed-BCD representation rules before folding a scalar initializer.
static void validate_bcd_scalar_initializer(const ASTNode *expr, const ASTNode *type, const ASTNode *declarator) {
   bool mentions_bcd;

   if (!expr || !type || (declarator && !declarator_is_plain_value(declarator))) {
      return;
   }

   mentions_bcd = initializer_expr_mentions_bcd_type(expr);
   if (!type_is_bcd_integer(type) && !mentions_bcd) {
      return;
   }

   require_valid_bcd_operator_expr((ASTNode *) expr, NULL);

   if (mentions_bcd) {
      const ASTNode *src_type = expr_value_type((ASTNode *) expr, NULL);
      const ASTNode *src_decl = expr_value_declarator((ASTNode *) expr, NULL);
      if (!bcd_implicit_conversion_allowed(type, declarator, src_type, src_decl, expr)) {
         error_user("[%s:%d.%d] packed-BCD and binary integer values cannot be mixed implicitly",
                    expr->file ? expr->file : "<unknown>", expr->line, expr->column);
      }
   }
}

static int pending_global_init_count = 0;
static int pending_global_init_max_size = 0;
static char runtime_global_init_symbol_buf[64];
static bool runtime_global_init_symbol_ready = false;

/* The ternary accessors below used to be file-local copies here that recognised an
 * "expr" node with a "question_expr" child.  The grammar builds a ternary as a
 * `conditional_expr` node with four children, the first being an identifier "?:",
 * so those copies could never match anything and the ternary arm of the constant
 * evaluator was unreachable: `page const uint8_t t := 1 ? 5 : 6;` folded only
 * because expropt.c happens to fold the same shape later, and the same expression
 * in any other constant context did not fold at all.  The shared accessors in
 * compile_expr_info.c accept both the current and the legacy shape. */

//! @brief Return whether type is aggregate in compiler initializer lowering.
bool type_is_aggregate(const ASTNode *type) {
   const ASTNode *node;
   if (!type) {
      return false;
   }
   node = get_typename_node(type_name_from_node(type));
   return node && (!strcmp(node->name, "struct_decl_stmt") || !strcmp(node->name, "union_decl_stmt"));
}

//! @brief Return whether initializer is list in compiler initializer lowering.
bool initializer_is_list(const ASTNode *init) {
   if (!init || is_empty(init)) {
      return false;
   }
   return !strcmp(init->name, "expr_list") || !strcmp(init->name, "named_expr");
}

//! @brief Handle initializer item count logic for compiler initializer lowering.
static int initializer_item_count(const ASTNode *node) {
   if (!node || is_empty(node)) {
      return 0;
   }
   if (!strcmp(node->name, "expr_list")) {
      int total = 0;
      for (int i = 0; i < node->count; i++) {
         total += initializer_item_count(node->children[i]);
      }
      return total;
   }
   return 1;
}

//! @brief Handle initializer collect items logic for compiler initializer lowering.
static void initializer_collect_items(const ASTNode *node, const ASTNode **items, int *index) {
   if (!node || is_empty(node)) {
      return;
   }
   if (!strcmp(node->name, "expr_list")) {
      for (int i = 0; i < node->count; i++) {
         initializer_collect_items(node->children[i], items, index);
      }
      return;
   }
   items[(*index)++] = node;
}

//! @brief Return scalar braced initializer value data used by compiler initializer lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const ASTNode *scalar_braced_initializer_value(const ASTNode *uinit, const ASTNode *type, const ASTNode *declarator) {
   const ASTNode *item = NULL;
   const ASTNode *items[1] = { NULL };
   int index = 0;

   if (!initializer_is_list(uinit)) {
      return NULL;
   }

   if ((declarator && declarator_array_count(declarator) > 0 && declarator_pointer_depth(declarator) == 0) || type_is_aggregate(type)) {
      return NULL;
   }

   initializer_collect_items(uinit, items, &index);
   if (initializer_item_count(uinit) != 1 || index != 1 || !items[0] || items[0]->count < 2) {
      error_user("[%s:%d.%d] too many initializers for scalar", uinit->file, uinit->line, uinit->column);
   }

   item = items[0];
   if (!is_empty(item->children[0])) {
      error_user("[%s:%d.%d] designated initializer not valid for scalar", item->file, item->line, item->column);
   }

   return item->children[1];
}

//! @brief Handle scalar storage size logic for compiler initializer lowering.
static int scalar_storage_size(const ASTNode *type, const ASTNode *declarator, int total_size) {
   if (total_size > 0) {
      return total_size;
   }
   if (declarator) {
      return declarator_storage_size(type, declarator);
   }
   return get_size(type_name_from_node(type));
}

//! @brief Return the declarator for one element of a multidimensional array.
static const ASTNode *array_inner_declarator(const ASTNode *declarator) {
   const ASTNode *value_decl;

   if (!declarator || declarator_array_count(declarator) <= 1) {
      return NULL;
   }
   value_decl = declarator_value_declarator(declarator);
   if (!value_decl) {
      return NULL;
   }
   return clone_declarator_variant(value_decl, declarator_pointer_depth(declarator),
                                   declarator_suffix_start_index(value_decl) + 1);
}

//! @brief Handle init const truthy logic for compiler initializer lowering.
static bool init_const_truthy(const InitConstValue *value) {
   if (!value) {
      return false;
   }
   switch (value->kind) {
      case INIT_CONST_INT:
         return value->i != 0;
      case INIT_CONST_ADDRESS:
         return value->symbol != NULL || value->addend != 0;
      default:
         break;
   }
   return false;
}

//! @brief Handle constant shift width bits logic for compiler initializer lowering.
static int constant_shift_width_bits(ASTNode *expr) {
   int size = expr_value_size(expr, NULL);

   if (size <= 0) {
      size = (int) sizeof(long long);
   }
   if (size > (int) sizeof(long long)) {
      size = (int) sizeof(long long);
   }
   return size * 8;
}

//! @brief Handle diagnose constant shift count logic for compiler initializer lowering.
void diagnose_constant_shift_count(ASTNode *count_expr, int lhs_bits) {
   InitConstValue value = {0};

   if (!count_expr) {
      return;
   }
   if (lhs_bits <= 0) {
      lhs_bits = (int) (sizeof(long long) * 8);
   }
   if (!eval_constant_initializer_expr(count_expr, &value) || value.kind != INIT_CONST_INT) {
      return;
   }

   if (value.i < 0) {
      error_user("[%s:%d.%d] negative shift count %lld", count_expr->file, count_expr->line, count_expr->column, value.i);
   }
   if (value.i >= lhs_bits) {
      error_user("[%s:%d.%d] shift count %lld exceeds %d-bit left operand", count_expr->file, count_expr->line, count_expr->column, value.i, lhs_bits);
   }
}

//! @brief Handle arithmetic right shift ll logic for compiler initializer lowering.
static long long arithmetic_right_shift_ll(long long value, unsigned int count) {
   unsigned long long bits;

   if (count == 0) {
      return value;
   }
   if (count >= sizeof(long long) * 8U) {
      return value < 0 ? -1LL : 0LL;
   }
   if (value >= 0) {
      return (long long) (((unsigned long long) value) >> count);
   }

   bits = (unsigned long long) value;
   return (long long) (~((~bits) >> count));
}

//! @brief Evaluate a child expression with the same identifier resolver.
#define EVAL_CONST(expr_, out_) \
   eval_constant_initializer_expr_resolved((expr_), (out_), resolver, resolver_opaque)

//! @brief Choose the working type for two fixed-width or contextual integer operands.
static const ASTNode *constant_binary_work_type(const InitConstValue *lhs,
                                                const InitConstValue *rhs) {
   if (!lhs->int_type) return rhs->int_type;
   if (!rhs->int_type) return lhs->int_type;
   if (type_is_signed_integer(lhs->int_type) != type_is_signed_integer(rhs->int_type)) {
      return NULL;
   }
   return type_size_from_node(lhs->int_type) >= type_size_from_node(rhs->int_type)
      ? lhs->int_type : rhs->int_type;
}

static void set_constant_integer_result(InitConstValue *out, const ASTNode *type,
                                        unsigned long long bits) {
   out->kind = INIT_CONST_INT;
   out->int_type = type;
   out->i = type ? fixed_binary_integer_value(bits, type) : (long long) bits;
}

//! @brief Offset a relocatable address by a number of pointed-to elements.
static bool offset_constant_address(const InitConstValue *address, long long index,
                                    bool add, InitConstValue *out) {
   int stride = address->pointer_stride > 0 ? address->pointer_stride : 1;
   long long delta;

   if (index > LLONG_MAX / stride || index < LLONG_MIN / stride) {
      return false;
   }
   delta = index * stride;
   if (add ? (delta > 0 && address->addend > LLONG_MAX - delta) ||
             (delta < 0 && address->addend < LLONG_MIN - delta)
           : (delta > 0 && address->addend < LLONG_MIN + delta) ||
             (delta < 0 && address->addend > LLONG_MAX + delta)) {
      return false;
   }
   *out = *address;
   out->addend = add ? address->addend + delta : address->addend - delta;
   return true;
}

//! @brief Handle eval constant cast expr logic for compiler initializer lowering.
static bool eval_constant_cast_expr_resolved(ASTNode *expr, InitConstValue *out,
                                               InitConstIdentifierResolver resolver,
                                               void *resolver_opaque) {
   InitConstValue inner = {0};
   const ASTNode *target_type = cast_expr_target_type(expr);
   const ASTNode *target_decl = cast_expr_target_declarator(expr);
   int target_size;
   bool target_is_pointer;
   bool target_is_signed;
   unsigned long long bits;
   unsigned long long mask;
   long long ival;

   if (!expr || !out || !target_type || expr->count < 2) {
      return false;
   }
   if (!EVAL_CONST(expr->children[1], &inner)) {
      return false;
   }

   target_size = declarator_storage_size(target_type, target_decl);
   if (target_size <= 0) {
      target_size = type_size_from_node(target_type);
   }
   if (target_size <= 0) {
      return false;
   }

   target_is_pointer = (target_decl && declarator_pointer_depth(target_decl) > 0) ||
      !strcmp(type_name_from_node(target_type), "*");
   target_is_signed = !target_is_pointer && type_is_signed_integer(target_type);

   if (inner.kind == INIT_CONST_ADDRESS) {
      if (target_is_pointer) {
         *out = inner;
         out->pointer_stride = declarator_pointer_depth(target_decl) > 0
            ? declarator_storage_size(target_type, declarator_after_deref(target_decl))
            : 1;
         return true;
      }
      return false;
   }

   if (inner.kind == INIT_CONST_INT) {
      ival = inner.i;
   }
   else {
      return false;
   }

   bits = (unsigned long long) ival;
   if (target_size < (int) sizeof(bits)) {
      mask = (1ULL << (target_size * 8)) - 1ULL;
      bits &= mask;
      if (target_is_signed && target_size > 0) {
         unsigned long long sign = 1ULL << (target_size * 8 - 1);
         if (bits & sign) {
            bits |= ~mask;
         }
      }
   }

   out->kind = INIT_CONST_INT;
   out->i = (long long) bits;
   init_const_set_integer_type(out, target_type, target_decl);
   return true;
}

//! @brief Handle eval constant initializer expr logic for compiler initializer lowering.
bool eval_constant_initializer_expr_resolved(ASTNode *expr, InitConstValue *out,
                                             InitConstIdentifierResolver resolver,
                                             void *resolver_opaque) {
   InitConstValue lhs = {0};
   InitConstValue rhs = {0};

   check_stack();
   if (!out) {
      return false;
   }
   memset(out, 0, sizeof(*out));
   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr || is_empty(expr)) {
      return false;
   }

   if (resolver) {
      const char *resolved_name = expr_bare_identifier_name(expr);
      InitConstValue resolved = {0};
      if (resolved_name && resolver(resolved_name, &resolved, resolver_opaque)) {
         *out = resolved;
         return true;
      }
   }

   if (!strcmp(expr->name, "comma_expr") && expr->count > 0) {
      return EVAL_CONST(expr->children[expr->count - 1], out);
   }

   if (!strcmp(expr->name, "cast")) {
      return eval_constant_cast_expr_resolved(expr, out, resolver, resolver_opaque);
   }

   if (expr->kind == AST_INTEGER) {
      const ASTNode *annotation = literal_annotation_type(expr);
      out->kind = INIT_CONST_INT;
      out->i = parse_int(expr->strval);
      out->int_text = expr->strval;
      /* The parser gives enumerators an implicit enum annotation. Keep them
       * contextual; the backing storage width does not bound enum arithmetic. */
      if (annotation && !enum_backing_type_name(type_name_from_node(annotation))) {
         init_const_set_integer_type(out, annotation, NULL);
      }
      return true;
   }

   if (expr->kind == AST_STRING) {
      long long ch_value = 0;

       if (decode_char_constant_value(expr, &ch_value)) {
         out->kind = INIT_CONST_INT;
         out->i = ch_value;
         return true;
      }

      out->kind = INIT_CONST_ADDRESS;
       out->symbol = remember_string_literal(expr);
      out->addend = 0;
      out->pointer_stride = 1;
      return true;
   }

   if (!strcmp(expr->name, "()") && builtin_call_result_type_name(expr)) {
      return builtin_eval_constant_call(expr, out);
   }

   /* Types and string literals can provide a size even during parsing. Other
    * expression operands need scope and are handled during lowering. */
   if (!strcmp(expr->name, "sizeof")) {
      int size = expr->count > 0 ? expr_sizeof_type_size(expr->children[0]) : 0;
      if (size <= 0 && expr->count > 0) {
         size = expr_sizeof_string_literal(expr->children[0]);
      }
      if (size <= 0) {
         return false;
      }
      out->kind = INIT_CONST_INT;
      out->i = size;
      return true;
   }

   /* A single-subscript read of a file-scope `const` object that was itself
    * folded at link time is a compile-time constant.  Folding it here rather than
    * in the caller's initializer walk is what lets the result compose with the
    * surrounding constant arithmetic, so `src[2]+1` and `src[7]` both fold. */
   if (!strcmp(expr->name, "lvalue") && expr->count >= 2) {
      ASTNode *base = expr->children[0];
      ASTNode *suffix = expr->children[1];
      const char *table = (base && !strcmp(base->name, "lvalue_base") && base->count > 0 &&
                           base->children[0] && base->children[0]->kind == AST_IDENTIFIER)
                             ? base->children[0]->strval : NULL;

      if (table && suffix && !strcmp(suffix->name, "[") && suffix->count >= 2 &&
          is_empty(suffix->children[0])) {
         InitConstValue index = {0};
         long long byte = 0;

         if (eval_constant_initializer_expr_resolved((ASTNode *) unwrap_expr_node(suffix->children[1]),
                                                     &index, resolver, resolver_opaque) &&
             index.kind == INIT_CONST_INT &&
             const_link_time_table_byte(expr, table, index.i, &byte)) {
            out->kind = INIT_CONST_INT;
            out->i = byte;
            return true;
         }
      }
   }

   {
      const char *ident = (expr->kind == AST_IDENTIFIER) ? expr->strval : NULL;
      if (ident) {
         const ASTNode *fn = resolve_function_designator_target(ident);
         if (fn) {
            error_user("[%s:%d.%d] function pointers are not supported; call '%s' directly",
                       expr->file, expr->line, expr->column, ident);
         }
      }
   }

   if (expr_is_ternary_node(expr)) {
      InitConstValue cond = {0};
      ASTNode *test = expr_ternary_test(expr);
      ASTNode *iftrue = expr_ternary_true(expr);
      ASTNode *iffalse = expr_ternary_false(expr);

      if (!test || !iftrue || !iffalse) {
         return false;
      }
      if (!EVAL_CONST(test, &cond)) {
         return false;
      }
      if (init_const_truthy(&cond)) {
         return EVAL_CONST(iftrue, out);
      }
      return EVAL_CONST(iffalse, out);
   }

   if (expr->count == 1) {
      ASTNode *child = expr->children[0];
      if (!strcmp(expr->name, "+")) {
         return EVAL_CONST(child, out);
      }
      if (!strcmp(expr->name, "-")) {
         if (!EVAL_CONST(child, &lhs)) {
            return false;
         }
          if (lhs.kind == INIT_CONST_INT) {
             set_constant_integer_result(out, lhs.int_type, 0ULL - (unsigned long long) lhs.i);
            return true;
         }
         return false;
      }
      if (!strcmp(expr->name, "~")) {
         if (!EVAL_CONST(child, &lhs) || lhs.kind != INIT_CONST_INT) {
            return false;
         }
          set_constant_integer_result(out, lhs.int_type, ~(unsigned long long) lhs.i);
         return true;
      }
      if (!strcmp(expr->name, "!")) {
         if (!EVAL_CONST(child, &lhs)) {
            return false;
         }
         out->kind = INIT_CONST_INT;
         out->i = init_const_truthy(&lhs) ? 0 : 1;
         return true;
      }
      if (!strcmp(expr->name, "&") || !strcmp(expr->name, "&<") ||
          !strcmp(expr->name, "&>")) {
         ASTNode *inner = (ASTNode *) unwrap_expr_node(child);
         LValueRef lv;
         bool read_projection = !strcmp(expr->name, "&<");
         bool write_projection = !strcmp(expr->name, "&>");

         if (inner && !strcmp(inner->name, "lvalue") &&
             resolve_lvalue(NULL, inner, &lv) && !lv.indirect && !lv.is_bitfield) {
            static char symbuf[512];
            const char *address_expr = NULL;
            long long addend = lv.offset + lv.ptr_adjust;

            if (lv.is_absolute_ref) {
               if (vcsc_is_bankaddr(lv.read_expr) || vcsc_is_bankaddr(lv.write_expr))
                  error_user("[%s:%d.%d] bank-dependent binding '%s' cannot be used as a pointer initializer",
                             inner->file, inner->line, inner->column, lv.name);
               if (read_projection) {
                  address_expr = lv.read_expr;
                  if (!address_expr || !*address_expr) {
                     error_user("[%s:%d.%d] lvalue '%s' has no readable address for '&<'",
                                inner->file, inner->line, inner->column,
                                lv.name ? lv.name : "<unnamed>");
                  }
               }
               else if (write_projection) {
                  address_expr = lv.write_expr;
                  if (!address_expr || !*address_expr) {
                     error_user("[%s:%d.%d] lvalue '%s' has no writable address for '&>'",
                                inner->file, inner->line, inner->column,
                                lv.name ? lv.name : "<unnamed>");
                  }
                  if (lv.has_split_alias_delta && lv.read_expr && *lv.read_expr) {
                     address_expr = lv.read_expr;
                     addend += lv.split_alias_delta;
                  }
               }
               else {
                  if (!lv.read_expr || !lv.write_expr ||
                      strcmp(lv.read_expr, lv.write_expr)) {
                     error_user("[%s:%d.%d] absolute external binding '%s' does not have one conventional read/write address for plain '&'; use '&<' for its read address or '&>' for its write address",
                                inner->file, inner->line, inner->column,
                                lv.name ? lv.name : "<unnamed>");
                  }
                  address_expr = lv.read_expr;
               }
               out->kind = INIT_CONST_ADDRESS;
               out->symbol = strdup(address_expr);
               out->addend = addend;
               out->pointer_stride = lv.size;
               return true;
            }

            if (!entry_symbol_name(NULL, &(ContextEntry){ .name = lv.name,
                  .type = lv.type, .declarator = lv.declarator,
                  .is_static = lv.is_static, .is_zeropage = lv.is_zeropage,
                  .is_global = lv.is_global, .offset = lv.offset,
                  .size = lv.size }, symbuf, sizeof(symbuf))) {
               return false;
            }
            out->kind = INIT_CONST_ADDRESS;
            out->symbol = strdup(symbuf);
            out->addend = addend;
            out->pointer_stride = lv.size;
            return true;
         }
         {
            const char *ident = (inner && inner->kind == AST_IDENTIFIER) ? inner->strval : NULL;
            const ASTNode *fn = ident ? resolve_function_designator_target(ident) : NULL;
            if (fn) {
               error_user("[%s:%d.%d] function pointers are not supported; call '%s' directly",
                          inner->file, inner->line, inner->column, ident);
            }
         }
         if (!read_projection && !write_projection &&
             EVAL_CONST(inner, &lhs) && lhs.kind == INIT_CONST_INT) {
            out->kind = INIT_CONST_INT;
            out->i = lhs.i;
            return true;
         }
         return false;
      }
   }

   if (expr->count == 2) {
      if (!strcmp(expr->name, "&&") || !strcmp(expr->name, "||")) {
         bool lhs_truthy;

         if (!EVAL_CONST(expr->children[0], &lhs)) {
            return false;
         }
         lhs_truthy = init_const_truthy(&lhs);
         out->kind = INIT_CONST_INT;
         if (!strcmp(expr->name, "&&") && !lhs_truthy) {
            out->i = 0;
            return true;
         }
         if (!strcmp(expr->name, "||") && lhs_truthy) {
            out->i = 1;
            return true;
         }
         if (!EVAL_CONST(expr->children[1], &rhs)) {
            return false;
         }
         out->i = init_const_truthy(&rhs) ? 1 : 0;
         return true;
      }

      if (!EVAL_CONST(expr->children[0], &lhs) ||
          !EVAL_CONST(expr->children[1], &rhs)) {
         return false;
      }

      if (!strcmp(expr->name, "+") || !strcmp(expr->name, "-")) {
         bool add = !strcmp(expr->name, "+");
         if (lhs.kind == INIT_CONST_ADDRESS && rhs.kind == INIT_CONST_INT) {
            return offset_constant_address(&lhs, rhs.i, add, out);
         }
         if (lhs.kind == INIT_CONST_INT && rhs.kind == INIT_CONST_ADDRESS && add) {
            return offset_constant_address(&rhs, lhs.i, true, out);
         }
          if (lhs.kind == INIT_CONST_INT && rhs.kind == INIT_CONST_INT) {
             const ASTNode *type = constant_binary_work_type(&lhs, &rhs);
             unsigned long long a = (unsigned long long) lhs.i;
             unsigned long long b = (unsigned long long) rhs.i;
             set_constant_integer_result(out, type, add ? a + b : a - b);
            return true;
         }
         return false;
      }

       if (!strcmp(expr->name, "*") || !strcmp(expr->name, "/") || !strcmp(expr->name, "%")) {
          if (lhs.kind == INIT_CONST_INT && rhs.kind == INIT_CONST_INT) {
             const ASTNode *type = constant_binary_work_type(&lhs, &rhs);
             long long a = lhs.i;
             long long b = rhs.i;
             if (!strcmp(expr->name, "*")) {
                set_constant_integer_result(out, type, (unsigned long long) a * (unsigned long long) b);
                return true;
             }
             if (type) {
                a = fixed_binary_integer_value((unsigned long long) a, type);
                b = fixed_binary_integer_value((unsigned long long) b, type);
             }
             if (b == 0 || (a == LLONG_MIN && b == -1)) {
                return false;
             }
             set_constant_integer_result(out, type, (unsigned long long)
                (!strcmp(expr->name, "/") ? a / b : a % b));
            return true;
         }
         return false;
      }

       if (!strcmp(expr->name, "<<") || !strcmp(expr->name, ">>") ||
           !strcmp(expr->name, "&") || !strcmp(expr->name, "|") || !strcmp(expr->name, "^")) {
          const ASTNode *type;
          unsigned long long bits;

          if (lhs.kind != INIT_CONST_INT || rhs.kind != INIT_CONST_INT) {
             return false;
          }
          if (!strcmp(expr->name, "<<") || !strcmp(expr->name, ">>")) {
             type = lhs.int_type ? lhs.int_type : rhs.int_type;
             int lhs_bits = type ? type_size_from_node(type) * 8 : constant_shift_width_bits(expr->children[0]);
             unsigned int shift_count;
             long long left = type ? fixed_binary_integer_value((unsigned long long) lhs.i, type) : lhs.i;

            if (rhs.i < 0) {
               error_user("[%s:%d.%d] negative shift count %lld", expr->children[1]->file, expr->children[1]->line, expr->children[1]->column, rhs.i);
            }
            if (rhs.i >= lhs_bits) {
               error_user("[%s:%d.%d] shift count %lld exceeds %d-bit left operand", expr->children[1]->file, expr->children[1]->line, expr->children[1]->column, rhs.i, lhs_bits);
            }
             shift_count = (unsigned int) rhs.i;
             if (!strcmp(expr->name, "<<")) {
                bits = (unsigned long long) left << shift_count;
             }
             else {
                const ASTNode *lhs_type = type ? type : expr_value_type(expr->children[0], NULL);
                if (lhs_type && type_is_promotable_integer(lhs_type) && !type_is_signed_integer(lhs_type)) {
                   bits = (unsigned long long) left >> shift_count;
                }
                else {
                   bits = (unsigned long long) arithmetic_right_shift_ll(left, shift_count);
                }
             }
          }
          else {
             type = constant_binary_work_type(&lhs, &rhs);
             if (!strcmp(expr->name, "&")) bits = (unsigned long long) lhs.i & (unsigned long long) rhs.i;
             else if (!strcmp(expr->name, "|")) bits = (unsigned long long) lhs.i | (unsigned long long) rhs.i;
             else bits = (unsigned long long) lhs.i ^ (unsigned long long) rhs.i;
          }
          set_constant_integer_result(out, type, bits);
         return true;
      }

      if (!strcmp(expr->name, "==") || !strcmp(expr->name, "!=") ||
          !strcmp(expr->name, "<") || !strcmp(expr->name, ">") ||
          !strcmp(expr->name, "<=") || !strcmp(expr->name, ">=")) {
         bool result;
         if (lhs.kind == INIT_CONST_ADDRESS || rhs.kind == INIT_CONST_ADDRESS) {
            if (lhs.kind != INIT_CONST_ADDRESS || rhs.kind != INIT_CONST_ADDRESS) {
               return false;
            }
            if ((lhs.symbol == NULL) != (rhs.symbol == NULL)) {
               return false;
            }
            if (lhs.symbol && rhs.symbol && strcmp(lhs.symbol, rhs.symbol)) {
               return false;
            }
            if (!strcmp(expr->name, "==")) result = lhs.addend == rhs.addend;
            else if (!strcmp(expr->name, "!=")) result = lhs.addend != rhs.addend;
            else if (!strcmp(expr->name, "<")) result = lhs.addend < rhs.addend;
            else if (!strcmp(expr->name, ">")) result = lhs.addend > rhs.addend;
            else if (!strcmp(expr->name, "<=")) result = lhs.addend <= rhs.addend;
            else result = lhs.addend >= rhs.addend;
            out->kind = INIT_CONST_INT;
            out->i = result ? 1 : 0;
            return true;
         }
         if (lhs.kind == INIT_CONST_INT && rhs.kind == INIT_CONST_INT) {
             require_contextual_integer_literal_range(expr->children[0], rhs.int_type, NULL);
             require_contextual_integer_literal_range(expr->children[1], lhs.int_type, NULL);
             if (!strcmp(expr->name, "==")) result = lhs.i == rhs.i;
            else if (!strcmp(expr->name, "!=")) result = lhs.i != rhs.i;
            else if (!strcmp(expr->name, "<")) result = lhs.i < rhs.i;
            else if (!strcmp(expr->name, ">")) result = lhs.i > rhs.i;
            else if (!strcmp(expr->name, "<=")) result = lhs.i <= rhs.i;
            else result = lhs.i >= rhs.i;
            out->kind = INIT_CONST_INT;
            out->i = result ? 1 : 0;
            return true;
         }
         return false;
      }
   }

   return false;
}

//! @brief Handle encode integer initializer value logic for compiler initializer lowering.
bool encode_integer_initializer_value(long long value, unsigned char *buf, int size, const ASTNode *type) {
   char tmp[128];
   unsigned long long mag;

   if (!buf || size < 0 || !type) {
      return false;
   }

   if (type_is_bcd_integer(type)) {
      unsigned long long remaining;
      unsigned long long max_value = bcd_max_value_for_size(size);

      if (value < 0 || (unsigned long long) value > max_value) {
         error_user("packed-BCD value %lld is outside the range 0..%llu for a %d-byte type",
                    value, max_value, size);
      }
      memset(buf, 0, (size_t) size);
      remaining = (unsigned long long) value;
      for (int i = 0; i < size; i++) {
         unsigned int pair = (unsigned int) (remaining % 100ULL);
         buf[i] = (unsigned char) (((pair / 10U) << 4) | (pair % 10U));
         remaining /= 100ULL;
      }
      return true;
   }

   mag = value < 0 ? (unsigned long long) (-(value + 1)) + 1ULL : (unsigned long long) value;
   snprintf(tmp, sizeof(tmp), "%llu", mag);
   make_le_int(tmp, buf, size);
   if (value < 0) {
      negate_le_int(buf, size);
   }
   return true;
}


#undef EVAL_CONST

//! @brief Evaluate a source constant expression without optimizer-bound identifiers.
bool eval_constant_initializer_expr(ASTNode *expr, InitConstValue *out) {
   return eval_constant_initializer_expr_resolved(expr, out, NULL, NULL);
}

//! @brief Encode an integer literal according to the destination representation.
bool encode_integer_literal_text(const char *text, unsigned char *buf, int size, const ASTNode *type) {
   if (!text || !buf || size < 0 || !type) {
      return false;
   }
   if (type_is_bcd_integer(type) || text[0] == '-') {
      return encode_integer_initializer_value(parse_int(text), buf, size, type);
   }
   make_le_int(text, buf, size);
   return true;
}

//! @brief Handle encode init const int value logic for compiler initializer lowering.
bool encode_init_const_int_value(const InitConstValue *value, unsigned char *buf, int size, const ASTNode *type) {
   if (!value) {
      return false;
   }

   if (type_is_bcd_integer(type)) {
      return encode_integer_initializer_value(value->i, buf, size, type);
   }

   if (value->int_text && value->i >= 0) {
      make_le_int(value->int_text, buf, size);
      return true;
   }

   return encode_integer_initializer_value(value->i, buf, size, type);
}

//! @brief Emit symbol address initializer for compiler initializer lowering diagnostics or output files.
static bool emit_symbol_address_initializer(EmitSink *es, int size, const ASTNode *type, const char *symbol, long long addend) {
   if (!es || !type || !symbol || size <= 0) {
      return false;
   }
   if (size != 2) {
      return false;
   }
   emit(es, "\t.byte <{%s%+lld}, >{%s%+lld}\n", symbol, addend, symbol, addend);
   return true;
}

//! @brief Emit initializer bytes as assembler-safe .byte lines.
void emit_initializer_bytes_line(EmitSink *es, const unsigned char *bytes, int size) {
   int offset = 0;

   if (!es || !bytes || size <= 0) {
      return;
   }

   while (offset < size) {
      int count = size - offset;
      if (count > INITIALIZER_BYTES_PER_ASM_LINE) {
         count = INITIALIZER_BYTES_PER_ASM_LINE;
      }

      emit(es, "\t.byte $%02x", bytes[offset]);
      for (int i = 1; i < count; i++) {
         emit(es, ", $%02x", bytes[offset + i]);
      }
      emit(es, "\n");
      offset += count;
   }
}

//! @brief Emit a file-scope pointer initializer from ordinary array-to-pointer decay.
static bool emit_global_array_decay_pointer_initializer(EmitSink *es,
                                                        const ASTNode *type,
                                                        const ASTNode *declarator,
                                                        ASTNode *expr, int size) {
   LValueRef lv;
   ContextEntry entry;
   char symbol[256];

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!es || !type || !declarator || !expr || size != 2 ||
       declarator_pointer_depth(declarator) != 1 || strcmp(expr->name, "lvalue") ||
       !resolve_lvalue(NULL, expr, &lv) || lv.is_bitfield || lv.is_absolute_ref ||
       lv.indirect || lv.needs_runtime_address || lv.is_ref ||
       declarator_pointer_depth(lv.declarator) != 0 ||
       declarator_array_count(lv.declarator) <= 0 || !lv.name) {
      return false;
   }

   entry = (ContextEntry){ .name = lv.name, .type = lv.type,
      .declarator = lv.declarator, .is_static = lv.is_static,
      .is_zeropage = lv.is_zeropage, .is_global = lv.is_global,
      .offset = lv.offset, .size = lv.size };
   if (!entry_symbol_name(NULL, &entry, symbol, sizeof(symbol))) {
      return false;
   }
   return emit_symbol_address_initializer(es, size, type, symbol,
                                          lv.offset + lv.ptr_adjust);
}

//! @brief Return whether a link-time initializer is representable entirely as zero bytes.
bool global_initializer_is_all_zero(const ASTNode *type, const ASTNode *declarator, ASTNode *expression, int size) {
   ASTNode *uexpr = (ASTNode *) unwrap_expr_node(expression);
   unsigned char *bytes;
   bool all_zero = true;

   if (!type || size < 0 || !expression) {
      return false;
   }
   if (uexpr) {
      if (pointer_initializer_uses_backing_object(type, declarator, uexpr)) {
         return false;
      }
   }
   bytes = (unsigned char *) calloc(size ? size : 1, sizeof(unsigned char));
   if (!bytes) {
      return false;
   }
   if (!build_initializer_bytes(bytes, size, 0, uexpr ? uexpr : expression,
                                type, declarator, size)) {
      free(bytes);
      return false;
   }
   for (int i = 0; i < size; i++) {
      if (bytes[i] != 0) {
         all_zero = false;
         break;
      }
   }
   free(bytes);
   return all_zero;
}

//! @brief Emit a flat byte array whose elements may name link-time addresses.
//!
//! Ordinary byte arrays are folded into an integer byte buffer, which cannot
//! retain relocation information.  This path handles the narrow shape where
//! every element is one byte and at least one element is a symbol address, so
//! the assembler resolves the byte exactly as it resolves an explicit `.byte`
//! directive.  Validation runs before emission, so a rejected shape leaves the
//! sink untouched for the caller's normal initializer path.
bool emit_symbolic_byte_array_initializer(EmitSink *es, const ASTNode *type,
                                          const ASTNode *declarator,
                                          ASTNode *expression, int size) {
   ASTNode *uinit = (ASTNode *) unwrap_expr_node(expression);
   const ASTNode **items = NULL;
   struct SymbolicByte {
      bool address;
      unsigned char byte;
      const char *symbol;
      long long addend;
   } *values = NULL;
   int item_count = 0;
   int index = 0;
   int elem_count;
   int elem_size;
   bool has_address = false;
   bool ok = true;

   if (!es || !type || !declarator || !uinit || size <= 0) {
      return false;
   }
   if (declarator_array_count(declarator) <= 0 || declarator_pointer_depth(declarator) != 0) {
      return false;
   }
   elem_size = declarator_first_element_size(type, declarator);
   if (elem_size != 1 || type_is_aggregate(type) || !initializer_is_list(uinit)) {
      return false;
   }

   elem_count = atoi(declarator->children[2]->strval);
   item_count = initializer_item_count(uinit);
   items = (const ASTNode **) calloc(item_count ? item_count : 1, sizeof(*items));
   values = (struct SymbolicByte *) calloc(item_count ? item_count : 1, sizeof(*values));
   if (!items || !values) {
      free(items);
      free(values);
      error_unreachable("out of memory");
   }
   initializer_collect_items(uinit, items, &index);
   if (index != elem_count || index > item_count) {
      ok = false;
   }
   for (int i = 0; ok && i < index; i++) {
      const ASTNode *item = items[i];
      InitConstValue value = {0};

      if (!item || item->count < 2 || !is_empty(item->children[0])) {
         ok = false;
         break;
      }
      if (!eval_constant_initializer_expr((ASTNode *) unwrap_expr_node((ASTNode *) item->children[1]),
                                          &value)) {
         ok = false;
         break;
      }
      if (value.kind == INIT_CONST_INT) {
         if (!encode_init_const_int_value(&value, &values[i].byte, 1, type)) {
            ok = false;
         }
      }
      else if (value.kind == INIT_CONST_ADDRESS && value.symbol) {
         values[i].address = true;
         values[i].symbol = value.symbol;
         values[i].addend = value.addend;
         has_address = true;
      }
      else {
         ok = false;
      }
   }

   if (ok && has_address) {
      for (int i = 0; i < index; i++) {
         if (values[i].address) {
            emit(es, "\t.byte <{%s%+lld}\n", values[i].symbol, values[i].addend);
         }
         else {
            emit(es, "\t.byte $%02x\n", values[i].byte);
         }
      }
   }
   free(items);
   free(values);
   return ok && has_address;
}

//! @brief Emit global initializer for compiler initializer lowering diagnostics or output files.
bool emit_global_initializer(EmitSink *es, const ASTNode *type, const ASTNode *declarator, ASTNode *expression, int size,
                             unsigned char **link_time_bytes) {
   ASTNode *uexpr = (ASTNode *) unwrap_expr_node(expression);
   unsigned char *bytes;
   InitConstValue value = {0};

   if (!es || !type || size < 0) {
      return false;
   }

   if (link_time_bytes) {
      *link_time_bytes = NULL;
   }

   if (uexpr) {
      const char *label = emit_pointer_initializer_backing_object(type, declarator, uexpr);
      if (label) {
         return emit_symbol_address_initializer(es, size, type, label, 0);
      }
      if (emit_global_array_decay_pointer_initializer(es, type, declarator, uexpr, size)) {
         return true;
      }
   }

   bytes = (unsigned char *) calloc(size ? size : 1, sizeof(unsigned char));
   if (!bytes) {
      return false;
   }

   if (build_initializer_bytes(bytes, size, 0, uexpr ? uexpr : expression, type, declarator, size)) {
      emit_initializer_bytes_line(es, bytes, size);
      if (link_time_bytes) {
         /* Hand the bytes to the caller rather than only emitting them: a caller
          * that owns a file-scope `const` object records them as a compile-time
          * constant, which is what makes a derived table link-time data too. */
         *link_time_bytes = bytes;
         return true;
      }
      free(bytes);
      return true;
   }
   free(bytes);

   if (!initializer_is_list(uexpr ? uexpr : expression) && eval_constant_initializer_expr(uexpr ? uexpr : expression, &value)) {
      if (value.kind == INIT_CONST_ADDRESS) {
         return emit_symbol_address_initializer(es, size, type, value.symbol, value.addend);
      }
   }

   return false;
}

//! @brief Emit sink append for compiler initializer lowering diagnostics or output files.
void emit_sink_append(EmitSink *dst, const EmitSink *src) {
   if (!dst || !src) {
      return;
   }
   for (EmitPiece *piece = src->head; piece; piece = piece->next) {
      emit(dst, "%s", piece->txt);
   }
}

//! @brief Add pending global init to compiler initializer lowering state, growing storage or preserving uniqueness as needed.
void remember_pending_global_init(const char *name, const char *symbol, const ASTNode *type, const ASTNode *declarator, ASTNode *expression, int size, bool is_zeropage, bool is_absolute_ref, bool is_swapram, const char *read_expr, const char *write_expr) {
   PendingGlobalInit *items;
   PendingGlobalInit *entry;

   items = (PendingGlobalInit *) realloc(pending_global_inits,
                                         sizeof(*pending_global_inits) * (pending_global_init_count + 1));
   if (!items) {
      error_unreachable("out of memory");
   }
   pending_global_inits = items;

   entry = &pending_global_inits[pending_global_init_count++];
   entry->name = strdup(name);
   entry->symbol = strdup(symbol ? symbol : name);
   entry->type = type;
   entry->declarator = declarator;
   entry->expression = expression;
   entry->size = size;
   entry->is_zeropage = is_zeropage;
   entry->is_absolute_ref = is_absolute_ref;
   entry->is_swapram = is_swapram;
   entry->read_expr = read_expr ? strdup(read_expr) : NULL;
   entry->write_expr = write_expr ? strdup(write_expr) : NULL;

   {
      int scratch_need = (!expression && is_swapram) ? 1 : size;
      if (scratch_need > pending_global_init_max_size) {
         pending_global_init_max_size = scratch_need;
      }
   }
}

//! @brief Handle hash runtime init name logic for compiler initializer lowering.
static unsigned long hash_runtime_init_name(const char *text) {
   unsigned long hash = 2166136261u;

   if (!text) {
      return 0u;
   }

   for (const unsigned char *p = (const unsigned char *) text; *p; ++p) {
      hash ^= (unsigned long) *p;
      hash *= 16777619u;
   }

   return hash;
}

//! @brief Return runtime global init symbol data used by compiler initializer lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const char *runtime_global_init_symbol(void) {
   if (!runtime_global_init_symbol_ready) {
      unsigned long hash = hash_runtime_init_name(root_filename ? root_filename : "<stdin>");
      snprintf(runtime_global_init_symbol_buf, sizeof(runtime_global_init_symbol_buf), "__init_%08lx", hash & 0xfffffffful);
      runtime_global_init_symbol_ready = true;
   }
   return runtime_global_init_symbol_buf;
}

//! @brief Copy staged initializer bytes into one linker-placed swapram symbol.
static void emit_copy_scratch_to_swapram_symbol(const char *symbol, int src_offset, int size) {
   int done = 0;
   while (done < size) {
      int chunk = size - done;
      char helper[32];
      if (chunk > 4) chunk = 4;
      emit_load_address_to_ptr(2, compiler_scratch_active_symbol(), src_offset + done);
      emit_load_address_to_ptr(1, symbol, done);
      emit(&es_code, "    lda #^{%s + %d}\n", symbol, done);
      emit(&es_code, "    sta arg0\n");
      snprintf(helper, sizeof(helper), "swapram_write%d", chunk);
      remember_symbol_import(helper);
      emit(&es_code, "    jsr %s\n", helper);
      emit(&es_code, (get_compiled_cartridge_bankcall_payload_bytes() == 4) ? "    .banktarget4 %s\n" : "    .banktarget %s\n", helper);
      done += chunk;
   }
}

//! @brief Zero one linker-placed swapram object without staging its bytes in RIOT RAM.
static void emit_zero_swapram_symbol(const char *symbol, int size) {
   if (!symbol || size <= 0) return;
   emit_load_address_to_ptr(1, symbol, 0);
   emit(&es_code, "    lda #^{%s + 0}\n", symbol);
   emit(&es_code, "    sta arg0\n");
   emit(&es_code, "    lda #<%d\n", size);
   emit(&es_code, "    sta ptr2\n");
   emit(&es_code, "    lda #>%d\n", size);
   emit(&es_code, "    sta ptr2+1\n");
   remember_symbol_import("swapram_zero");
   emit(&es_code, "    jsr swapram_zero\n");
   emit(&es_code, (get_compiled_cartridge_bankcall_payload_bytes() == 4) ? "    .banktarget4 swapram_zero\n" : "    .banktarget swapram_zero\n");
}

//! @brief Emit runtime global init function for compiler initializer lowering diagnostics or output files.
void emit_runtime_global_init_function(void) {
   Context ctx;
   const char *sym;
   CompilerScratchLease scratch;

   if (pending_global_init_count <= 0) {
      return;
   }

   sym = runtime_global_init_symbol();
   emit(&es_export, ".export %s\n", sym);

   memset(&ctx, 0, sizeof(ctx));
   ctx.name = sym;
   ctx.activation_owner = NULL;
   ctx.locals = 0;
   ctx.locals_high_water = 0;
   ctx.params = 0;
   ctx.vars = new_set();
   ctx.break_label = NULL;
   ctx.continue_label = NULL;
   ctx.return_label = NULL;
   ctx.inline_label_prefix = NULL;

   compiler_scratch_acquire(&ctx, pending_global_init_max_size, &scratch);
   emit(&es_code, ".proc %s\n", sym);
   compiler_scratch_activate(&ctx, &scratch);

   for (int i = 0; i < pending_global_init_count; i++) {
      PendingGlobalInit *entry = &pending_global_inits[i];

      if (entry->size > 0) {
         emit_fill_scratch_bytes(0, 0, (!entry->expression && entry->is_swapram) ? 1 : entry->size, 0x00);
      }
      if (entry->expression &&
          !compile_initializer_to_scratch(entry->expression, &ctx, entry->type, entry->declarator, 0, entry->size)) {
         error_user("[%s:%d.%d] invalid runtime global initializer for '%s'",
               entry->expression->file, entry->expression->line, entry->expression->column, entry->name);
      }
      if (entry->is_swapram) {
         if (!entry->symbol) {
            error_unreachable("missing runtime swapram initializer symbol for '%s'", entry->name);
         }
         if (entry->expression)
            emit_copy_scratch_to_swapram_symbol(entry->symbol, 0, entry->size);
         else
            emit_zero_swapram_symbol(entry->symbol, entry->size);
      }
      else if (entry->is_absolute_ref) {
         LValueRef lv = { .name = entry->name, .type = entry->type, .declarator = entry->declarator, .base_type = entry->type, .base_declarator = entry->declarator, .is_static = false, .is_zeropage = false, .is_global = true, .is_ref = true, .is_absolute_ref = true, .read_expr = entry->read_expr, .write_expr = entry->write_expr, .offset = 0, .size = entry->size };
         if (!emit_copy_scratch_to_lvalue(&ctx, &lv, 0, entry->size)) {
            error_user("[%s:%d.%d] could not store runtime initializer for absolute external binding '%s'",
                  entry->expression->file, entry->expression->line, entry->expression->column, entry->name);
         }
      }
      else {
         if (!entry->symbol) {
            error_unreachable("[%s:%d.%d] missing runtime initializer symbol for '%s'",
                  entry->expression->file, entry->expression->line, entry->expression->column, entry->name);
         }

         emit_copy_scratch_to_symbol(entry->symbol, 0, entry->size);
      }
   }

   compiler_scratch_deactivate(&ctx, &scratch);
   compiler_scratch_release(&scratch);
   emit(&es_code, "    rts\n");
   emit(&es_code, ".endproc\n");
}

//! @brief Return aggregate initializer target name data used by compiler initializer lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const char *aggregate_initializer_target_name(const ASTNode *type) {
   const char *name = type ? type_name_from_node(type) : NULL;
   return name ? name : "aggregate";
}

//! @brief Resolve a designated or positional initializer through the member layout.
static void resolve_initializer_member(const ASTNode *type, const ASTNode *agg,
                                       const ASTNode *item, int *field_pos,
                                       AggregateMemberInfo *info) {
   const ASTNode *designator = item->children[0];
   if (!is_empty(designator)) {
      if (!find_aggregate_member_info(type, designator->strval, info)) {
         error_user("[%s:%d.%d] unknown initializer field '%s' for '%s'",
                    designator->file ? designator->file : item->file,
                    designator->line, designator->column,
                    designator->strval ? designator->strval : "<unknown>",
                    aggregate_initializer_target_name(type));
      }
      return;
   }
   while (agg && *field_pos < agg->count) {
      const ASTNode *field = agg->children[(*field_pos)++];
      if (field && field->count >= 3 &&
          find_aggregate_member_info(type, declarator_name(field->children[2]), info)) {
         return;
      }
   }
   error_user("[%s:%d.%d] too many initializers for '%s'", item->file, item->line,
              item->column, aggregate_initializer_target_name(type));
}

//! @brief Count field bits until the next source or destination byte boundary.
static int bitfield_initializer_chunk_width(const AggregateMemberInfo *info, int bit) {
   int width = info->bit_width - bit;
   int src_left = 8 - bit % 8;
   int dst_left = 8 - (info->bit_offset + bit) % 8;
   if (width > src_left) width = src_left;
   if (width > dst_left) width = dst_left;
   return width;
}

//! @brief Evaluate once into a scalar slot, then merge its low bits into the aggregate.
static bool compile_bitfield_initializer(const ASTNode *init, Context *ctx,
                                        const AggregateMemberInfo *info, int offset) {
   const char *target = compiler_scratch_active_symbol();
   int size = declarator_storage_size(info->type, info->declarator);
   CompilerScratchLease value;
   bool ok;

   compiler_scratch_acquire(ctx, size, &value);
   compiler_scratch_activate(ctx, &value);
   ok = compile_initializer_to_scratch(init, ctx, info->type, info->declarator, 0, size);
   compiler_scratch_deactivate(ctx, &value);
   if (ok) {
      for (int bit = 0; bit < info->bit_width;) {
         int width = bitfield_initializer_chunk_width(info, bit);
         int target_bit = info->bit_offset + bit;
         int target_byte = offset + target_bit / 8;
         unsigned int mask = ((1U << width) - 1U) << (target_bit % 8);

         if (mask != 0xff) {
            emit_load_a_from_expr_address(target, target_byte);
            emit(&es_code, "    and #$%02x\n", 0xffU ^ mask);
            emit_store_a_to_expr_address(target, target_byte);
         }
         emit_load_a_from_expr_address(value.symbol, bit / 8);
         for (int i = 0; i < bit % 8; i++) emit(&es_code, "    lsr a\n");
         for (int i = 0; i < target_bit % 8; i++) emit(&es_code, "    asl a\n");
         if (mask != 0xff) {
            emit(&es_code, "    and #$%02x\n", mask);
            emit_fixed_address_op("ora", target, target_byte);
         }
         emit_store_a_to_expr_address(target, target_byte);
         bit += width;
      }
   }
   compiler_scratch_release(&value);
   return ok;
}

//! @brief Pack a link-time initializer without overwriting neighbouring fields.
static bool build_bitfield_initializer(unsigned char *buf, int buf_size, int offset,
                                       const ASTNode *init, const AggregateMemberInfo *info) {
   int size = declarator_storage_size(info->type, info->declarator);
   if (offset < 0 || offset > buf_size || info->storage_size > buf_size - offset) return false;
   unsigned char *value = (unsigned char *) calloc(size, 1);
   if (!value) error_unreachable("out of memory");
   bool ok = build_initializer_bytes(value, size, 0, init, info->type, info->declarator, size);
   if (ok) {
      for (int bit = 0; bit < info->bit_width;) {
         int width = bitfield_initializer_chunk_width(info, bit);
         int target_bit = info->bit_offset + bit;
         int target_byte = offset + target_bit / 8;
         unsigned int mask = ((1U << width) - 1U) << (target_bit % 8);
         unsigned int bits = (unsigned int) (value[bit / 8] >> (bit % 8)) << (target_bit % 8);
         buf[target_byte] = (unsigned char) ((buf[target_byte] & ~mask) | (bits & mask));
         bit += width;
      }
   }
   free(value);
   return ok;
}

//! @brief Lower initializer to scratch from AST/semantic state into generated assembly or linker-visible metadata.
bool compile_initializer_to_scratch(const ASTNode *init, Context *ctx, const ASTNode *type, const ASTNode *declarator, int base_offset, int total_size) {
   const ASTNode *uinit = unwrap_expr_node((ASTNode *) init);
   int size = scalar_storage_size(type, declarator, total_size);

   if (!uinit || is_empty(uinit)) {
      return true;
   }

   if (uinit->kind == AST_STRING && !uinit->is_char_literal) {
      return emit_string_initializer_to_scratch(type, declarator, base_offset, size, uinit);
   }

   if (!initializer_is_list(uinit)) {
      ContextEntry dst = { .name = "$init", .type = type, .declarator = declarator, .is_static = false, .is_zeropage = false, .is_global = false, .target_typed = true, .offset = base_offset, .size = size };
      return compile_expr_to_slot((ASTNode *) uinit, ctx, &dst);
   }

   {
      const ASTNode *scalar_init = scalar_braced_initializer_value(uinit, type, declarator);
      if (scalar_init) {
         return compile_initializer_to_scratch(scalar_init, ctx, type, declarator, base_offset, total_size);
      }
   }

   if (declarator && declarator_array_count(declarator) > 0 && declarator_pointer_depth(declarator) == 0) {
      int item_count = initializer_item_count(uinit);
      const ASTNode **items = (const ASTNode **) calloc(item_count ? item_count : 1, sizeof(*items));
      int index = 0;
      int elem_count = atoi(declarator->children[2]->strval);
      int elem_size = declarator_first_element_size(type, declarator);
      const ASTNode *inner_decl = array_inner_declarator(declarator);
      bool ok = true;
      initializer_collect_items(uinit, items, &index);
      if (index > elem_count) {
         const char *name = declarator_name(declarator);
         free(items);
         error_user("[%s:%d.%d] too many initializers for array '%s': %d provided, %d allowed",
               uinit->file, uinit->line, uinit->column,
               name ? name : "<anonymous>", index, elem_count);
      }
      for (int i = 0; i < index; i++) {
         const ASTNode *item = items[i];
         if (!item || item->count < 2) {
            continue;
         }
         if (!is_empty(item->children[0])) {
            ok = false;
            break;
         }
         ok = compile_initializer_to_scratch(item->children[1], ctx, type, inner_decl, base_offset + i * elem_size, elem_size);
         if (!ok) {
            break;
         }
      }
      free(items);
      return ok;
   }

   if (type_is_aggregate(type)) {
      const ASTNode *agg = get_typename_node(type_name_from_node(type));
      int item_count = initializer_item_count(uinit);
      const ASTNode **items = (const ASTNode **) calloc(item_count ? item_count : 1, sizeof(*items));
      int index = 0;
      int field_pos = 1;
      bool is_union = agg && !strcmp(agg->name, "union_decl_stmt");
      bool ok = true;

      initializer_collect_items(uinit, items, &index);
      if (is_union && index > 1) {
         free(items);
         error_user("[%s:%d.%d] too many initializers for '%s'", uinit->file, uinit->line, uinit->column,
               aggregate_initializer_target_name(type));
      }
       for (int i = 0; i < index; i++) {
          const ASTNode *item = items[i];
          AggregateMemberInfo info = {0};
          if (!item || item->count < 2) {
             continue;
          }
          resolve_initializer_member(type, agg, item, &field_pos, &info);
          int offset = base_offset + info.byte_offset;
          ok = info.is_bitfield
             ? compile_bitfield_initializer(item->children[1], ctx, &info, offset)
             : compile_initializer_to_scratch(item->children[1], ctx, info.type, info.declarator,
                                              offset, info.storage_size);
         if (!ok || is_union) {
            break;
         }
      }
      free(items);
      return ok;
   }

   return false;
}

//! @brief Handle build initializer bytes logic for compiler initializer lowering.
static bool build_initializer_bytes(unsigned char *buf, int buf_size, int base_offset, const ASTNode *init, const ASTNode *type, const ASTNode *declarator, int total_size) {
   const ASTNode *uinit = unwrap_expr_node((ASTNode *) init);
   int size = scalar_storage_size(type, declarator, total_size);

   if (!uinit || is_empty(uinit)) {
      return true;
   }
   if (base_offset < 0 || base_offset + size > buf_size) {
      return false;
   }

   if (uinit->kind == AST_STRING && !uinit->is_char_literal) {
      return emit_string_initializer_bytes(buf, buf_size, base_offset, type, declarator, uinit);
   }

   if (pointer_initializer_uses_backing_object(type, declarator, uinit)) {
      return false;
   }

   if (!initializer_is_list(uinit)) {
      InitConstValue value = {0};
      validate_bcd_scalar_initializer(uinit, type, declarator);
      require_contextual_integer_literal_range(uinit, type, declarator);
      if (!eval_constant_initializer_expr((ASTNode *) uinit, &value)) {
         return false;
      }
      if (value.kind != INIT_CONST_INT) {
         return false;
      }
      return encode_init_const_int_value(&value, buf + base_offset, size, type);
   }

   {
      const ASTNode *scalar_init = scalar_braced_initializer_value(uinit, type, declarator);
      if (scalar_init) {
         return build_initializer_bytes(buf, buf_size, base_offset, scalar_init, type, declarator, total_size);
      }
   }

   if (declarator && declarator_array_count(declarator) > 0 && declarator_pointer_depth(declarator) == 0) {
      int item_count = initializer_item_count(uinit);
      const ASTNode **items = (const ASTNode **) calloc(item_count ? item_count : 1, sizeof(*items));
      int index = 0;
      int elem_count = atoi(declarator->children[2]->strval);
      int elem_size = declarator_first_element_size(type, declarator);
      const ASTNode *inner_decl = array_inner_declarator(declarator);
      bool ok = true;
      initializer_collect_items(uinit, items, &index);
      if (index > elem_count) {
         const char *name = declarator_name(declarator);
         free(items);
         error_user("[%s:%d.%d] too many initializers for array '%s': %d provided, %d allowed",
               uinit->file, uinit->line, uinit->column,
               name ? name : "<anonymous>", index, elem_count);
      }
      for (int i = 0; i < index; i++) {
         const ASTNode *item = items[i];
         if (!item || item->count < 2) {
            continue;
         }
         if (!is_empty(item->children[0])) {
            ok = false;
            break;
         }
         ok = build_initializer_bytes(buf, buf_size, base_offset + i * elem_size, item->children[1], type, inner_decl, elem_size);
         if (!ok) {
            break;
         }
      }
      free(items);
      return ok;
   }

   if (type_is_aggregate(type)) {
      const ASTNode *agg = get_typename_node(type_name_from_node(type));
      int item_count = initializer_item_count(uinit);
      const ASTNode **items = (const ASTNode **) calloc(item_count ? item_count : 1, sizeof(*items));
      int index = 0;
      int field_pos = 1;
      bool is_union = agg && !strcmp(agg->name, "union_decl_stmt");
      bool ok = true;

      initializer_collect_items(uinit, items, &index);
      if (is_union && index > 1) {
         free(items);
         error_user("[%s:%d.%d] too many initializers for '%s'", uinit->file, uinit->line, uinit->column,
               aggregate_initializer_target_name(type));
      }
       for (int i = 0; i < index; i++) {
          const ASTNode *item = items[i];
          AggregateMemberInfo info = {0};
          if (!item || item->count < 2) {
             continue;
          }
          resolve_initializer_member(type, agg, item, &field_pos, &info);
          int offset = base_offset + info.byte_offset;
          ok = info.is_bitfield
             ? build_bitfield_initializer(buf, buf_size, offset, item->children[1], &info)
             : build_initializer_bytes(buf, buf_size, offset, item->children[1], info.type,
                                       info.declarator, info.storage_size);
         if (!ok || is_union) {
            break;
         }
      }
      free(items);
      return ok;
   }

   return false;
}
