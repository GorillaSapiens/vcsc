//! @file compiler/compile_stmt.c
//! @brief Implements statement lowering for the VCSC compiler.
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
#include "abi_meta.h"
#include "compile.h"
#include "compile_init.h"
#include "compile_expr_flow.h"
#include "compile_expr_info.h"
#include "compile_function.h"
#include "compile_function_registry.h"
#include "compile_inline_specialize.h"
#include "compile_scope.h"
#include "compile_internal.h"
#include "compile_support.h"
#include "compile_lvalue.h"
#include "compile_stmt.h"
#include "compile_type.h"
#include "check_stack.h"
#include "emit.h"
#include "enumname.h"
#include "memname.h"
#include "messages.h"
#include "pair.h"
#include "set.h"
#include "typename.h"
#include "xray.h"
#include "lextern.h"

void emit_mem_region_metadata_for_modifiers(const ASTNode *origin, const ASTNode *modifiers);


//! @brief Mark subsequent generated assembly with its originating C26 statement.
void emit_statement_source_marker(const ASTNode *node) {
   if (!listing_provenance_enabled() || !node || !node->file || node->line <= 0) {
      return;
   }
   emit(&es_code, "    ;@@SOURCE %d %s\n", node->line, node->file);
}

static const char *loop_break_stack[128];
static const char *loop_continue_stack[128];
static int loop_depth = 0;
static const char *named_loop_names[128];
static const char *named_loop_break_stack[128];
static const char *named_loop_continue_stack[128];
static int named_loop_depth = 0;
static const char *pending_loop_label_name = NULL;

void statement_compile_state_push(StatementCompileState *saved) {
   if (!saved) {
      return;
   }
   saved->loop_depth = loop_depth;
   saved->named_loop_depth = named_loop_depth;
   saved->pending_loop_label_name = pending_loop_label_name;
   loop_depth = 0;
   named_loop_depth = 0;
   pending_loop_label_name = NULL;
}

void statement_compile_state_pop(const StatementCompileState *saved) {
   if (!saved) {
      return;
   }
   if (loop_depth != 0 || named_loop_depth != 0 || pending_loop_label_name != NULL) {
      error_unreachable("unbalanced statement-control state while lowering inline function");
   }
   loop_depth = saved->loop_depth;
   named_loop_depth = saved->named_loop_depth;
   pending_loop_label_name = saved->pending_loop_label_name;
}

typedef CompilerScratchLease StmtFixedScratch;

//! @brief Prepare one reusable fixed-address statement working area.
static void stmt_fixed_scratch_prepare(Context *ctx, int reserved,
                                       StmtFixedScratch *scratch) {
   compiler_scratch_acquire(ctx, reserved, scratch);
}

//! @brief Activate a prepared fixed-address statement working area.
static void stmt_fixed_scratch_activate(Context *ctx, StmtFixedScratch *scratch) {
   compiler_scratch_activate(ctx, scratch);
}

//! @brief Deactivate a reusable statement scratch area after one use.
static void stmt_fixed_scratch_deactivate(Context *ctx, StmtFixedScratch *scratch) {
   compiler_scratch_deactivate(ctx, scratch);
}

//! @brief Declare the maximum fixed storage required by a statement scratch area.
static void stmt_fixed_scratch_finish(StmtFixedScratch *scratch) {
   compiler_scratch_release(scratch);
}

static void predeclare_local_decl_item(ASTNode *node, Context *ctx);
static ASTNode *captured_copy_decl_item(ASTNode *decl, bool allow_const);
static bool byte_region_mentions_outside(const ASTNode *node, const char *name,
                                         ASTNode *list, int start, int count);
static void compile_local_decl_item(ASTNode *node, Context *ctx);
static bool compile_runtime_initializer_to_symbol(ASTNode *expression, Context *ctx,
      const ASTNode *type, const ASTNode *declarator,
      PointerAccessQualifier pointer_access, const char *symbol, int size,
      bool allow_direct_u8);
static bool compile_runtime_initializer_to_lvalue(ASTNode *expression, Context *ctx,
      const ASTNode *type, const ASTNode *declarator,
      PointerAccessQualifier pointer_access, const LValueRef *lv, int size);
static bool compile_expr_to_return_object(ASTNode *expr, Context *ctx, ContextEntry *ret);
static void compile_if_stmt(ASTNode *node, Context *ctx);
static void compile_while_stmt(ASTNode *node, Context *ctx);
static void compile_for_stmt(ASTNode *node, Context *ctx);
static bool dual_index_mentions(ASTNode *node, const char *name);
static void compile_break_stmt(ASTNode *node, Context *ctx);
static void compile_continue_stmt(ASTNode *node, Context *ctx);
static void compile_do_stmt(ASTNode *node, Context *ctx);
static void compile_label_stmt(ASTNode *node, Context *ctx);
static void compile_goto_stmt(ASTNode *node, Context *ctx);
static void compile_switch_stmt(ASTNode *node, Context *ctx);
static void compile_return_stmt(ASTNode *node, Context *ctx);
static void compile_asm_stmt(ASTNode *node, Context *ctx);

static void format_context_local_label(const Context *ctx, const char *base,
                                       char *buf, size_t bufsize) {
   if (!buf || bufsize == 0) {
      return;
   }
   if (ctx && ctx->inline_label_prefix && *ctx->inline_label_prefix) {
      snprintf(buf, bufsize, "@%s_%s", ctx->inline_label_prefix, base ? base : "");
   }
   else {
      snprintf(buf, bufsize, "@%s", base ? base : "");
   }
}

//! @brief Return decl subitem declarator data used by compiler statement lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const ASTNode *decl_subitem_declarator(const ASTNode *node) {
   if (!node) {
      return NULL;
   }
   if (strcmp(node->name, "decl_subitem") || node->count <= 0) {
      return node;
   }
   return node->children[0];
}

//! @brief Return decl subitem address spec data used by compiler statement lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const ASTNode *decl_subitem_address_spec(const ASTNode *node) {
   if (!node || strcmp(node->name, "decl_subitem") || node->count <= 1) {
      return NULL;
   }
   return node->children[1];
}

//! @brief Return decl node declarator data used by compiler statement lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const ASTNode *stmt_decl_node_declarator(const ASTNode *node) {
   if (!node || node->count < 3) {
      return NULL;
   }
   return decl_subitem_declarator(node->children[2]);
}

//! @brief Return decl node address spec data used by compiler statement lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const ASTNode *decl_node_address_spec(const ASTNode *node) {
   if (!node || node->count < 3) {
      return NULL;
   }
   return decl_subitem_address_spec(node->children[2]);
}

//! @brief Return address spec read expr data used by compiler statement lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const char *address_spec_read_expr(const ASTNode *node) {
   if (!node || is_empty(node)) {
      return NULL;
   }
   if (!strcmp(node->name, "rw_addr_spec")) {
      return (node->count > 0 && node->children[0] && !is_empty(node->children[0])) ? node->children[0]->strval : NULL;
   }
   return node->strval;
}

//! @brief Return address spec write expr data used by compiler statement lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const char *address_spec_write_expr(const ASTNode *node) {
   if (!node || is_empty(node)) {
      return NULL;
   }
   if (!strcmp(node->name, "rw_addr_spec")) {
      return (node->count > 1 && node->children[1] && !is_empty(node->children[1])) ? node->children[1]->strval : NULL;
   }
   return node->strval;
}

//! @brief Return whether address spec has read in compiler statement lowering.
static bool address_spec_has_read(const ASTNode *node) {
   return address_spec_read_expr(node) != NULL;
}

//! @brief Return whether address spec has write in compiler statement lowering.
static bool address_spec_has_write(const ASTNode *node) {
   return address_spec_write_expr(node) != NULL;
}

//! @brief Reject the legacy object-level ref spelling now reserved for parameters.
static void diagnose_ref_object_modifier(const ASTNode *node, const char *name) {
   if (!node) {
      error_unreachable("internal error: !node in %s %s:%d\n",
         __func__, __FILE__, __LINE__);
      return;
   }
   error_user("[%s:%d.%d] 'ref' applies only to function parameters; absolute external binding '%s' must use '@[read/write]' without 'ref'",
      node->file, node->line, node->column, name ? name : "?");
}

//! @brief Add loop labels to compiler statement lowering state, growing storage or preserving uniqueness as needed.
static void push_loop_labels(const char *break_label, const char *continue_label) {
   if (loop_depth < (int)(sizeof(loop_break_stack) / sizeof(loop_break_stack[0]))) {
      loop_break_stack[loop_depth] = break_label;
      loop_continue_stack[loop_depth] = continue_label;
      loop_depth++;
   }
}

//! @brief Handle pop loop labels logic for compiler statement lowering.
static void pop_loop_labels(void) {
   if (loop_depth > 0) {
      loop_depth--;
      loop_break_stack[loop_depth] = NULL;
      loop_continue_stack[loop_depth] = NULL;
   }
}

//! @brief Return current break label data used by compiler statement lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const char *current_break_label(void) {
   return loop_depth > 0 ? loop_break_stack[loop_depth - 1] : NULL;
}

//! @brief Return current continue label data used by compiler statement lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const char *current_continue_label(void) {
   return loop_depth > 0 ? loop_continue_stack[loop_depth - 1] : NULL;
}

//! @brief Add named loop labels to compiler statement lowering state, growing storage or preserving uniqueness as needed.
static void push_named_loop_labels(const char *name, const char *break_label, const char *continue_label) {
   if (!name) {
      return;
   }
   if (named_loop_depth < (int)(sizeof(named_loop_names) / sizeof(named_loop_names[0]))) {
      named_loop_names[named_loop_depth] = name;
      named_loop_break_stack[named_loop_depth] = break_label;
      named_loop_continue_stack[named_loop_depth] = continue_label;
      named_loop_depth++;
   }
}

//! @brief Handle pop named loop labels logic for compiler statement lowering.
static void pop_named_loop_labels(void) {
   if (named_loop_depth > 0) {
      named_loop_depth--;
      named_loop_names[named_loop_depth] = NULL;
      named_loop_break_stack[named_loop_depth] = NULL;
      named_loop_continue_stack[named_loop_depth] = NULL;
   }
}

//! @brief Find named break label in compiler statement lowering tables without transferring ownership.
static const char *lookup_named_break_label(const char *name) {
   if (!name) {
      return NULL;
   }
   for (int i = named_loop_depth - 1; i >= 0; i--) {
      if (named_loop_names[i] && !strcmp(named_loop_names[i], name)) {
         return named_loop_break_stack[i];
      }
   }
   return NULL;
}

//! @brief Find named continue label in compiler statement lowering tables without transferring ownership.
static const char *lookup_named_continue_label(const char *name) {
   if (!name) {
      return NULL;
   }
   for (int i = named_loop_depth - 1; i >= 0; i--) {
      if (named_loop_names[i] && !strcmp(named_loop_names[i], name)) {
         return named_loop_continue_stack[i];
      }
   }
   return NULL;
}

//! @brief Return whether an lvalue carries one direct subscript suffix.
static bool stmt_lvalue_has_direct_subscript(ASTNode *expr) {
   ASTNode *suffix;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "lvalue") || expr->count < 2) return false;
   suffix = expr->children[1];
   return suffix && !strcmp(suffix->name, "[") && suffix->count >= 2 &&
      is_empty(suffix->children[0]);
}

static bool global_array_guarantees_page_base(const ASTNode *g);
static void clear_pointer_low_range_fact(Context *ctx);

//! @brief Return whether expr contains a runtime pointer subscript.
//!
//! Direct byte subscript lowering can use `(symbol),Y` only when the pointer slot
//! itself is known to live in machine zero page.  Runtime-initializer storage is
//! target-agnostic, so keep pointer-backed subscripts on the general path here.
static bool stmt_expr_contains_pointer_subscript(ASTNode *expr, Context *ctx) {
   LValueRef lv;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr) return false;
   if (!strcmp(expr->name, "lvalue") && stmt_lvalue_has_direct_subscript(expr) &&
       resolve_ref_argument_lvalue(ctx, expr, &lv) && lv.base_declarator &&
       declarator_pointer_depth(lv.base_declarator) > 0) {
      return true;
   }
   for (int i = 0; i < expr->count; i++) {
      if (stmt_expr_contains_pointer_subscript(expr->children[i], ctx)) return true;
   }
   return false;
}

//! @brief Fuse `pointer := array; pointer += byte_offset` for a non-page array base.
//!
//! The generic two-statement lowering first materializes the complete base pointer and
//! then adds the byte offset through memory.  For a relocatable non-page base, compute
//! the final low byte in A and propagate its carry directly into the high byte instead.
static bool compile_compact_array_pointer_base_update(ASTNode *base_stmt,
                                                       ASTNode *update_stmt,
                                                       Context *ctx) {
   const char *base_op;
   const char *update_op;
   ASTNode *base_rhs;
   LValueRef dst;
   LValueRef src;
   LValueRef update_dst;
   const ASTNode *g;
   const ASTNode *mods;
   ContextEntry dst_entry;
   ContextEntry src_entry;
   char dst_symbol[256];
   char src_symbol[256];
   char dst_buf[256];
   char src_buf[256];
   const char *dst_fmt;
   const char *src_fmt;
   int rhs_min = 0;
   int rhs_max = 255;

   if (!base_stmt || !update_stmt || !ctx ||
       strcmp(base_stmt->name, "assign_expr") || base_stmt->count != 3 ||
       strcmp(update_stmt->name, "assign_expr") || update_stmt->count != 3 ||
       !(base_op = base_stmt->children[0] ? base_stmt->children[0]->strval : NULL) ||
       strcmp(base_op, ":=") ||
       !(update_op = update_stmt->children[0] ? update_stmt->children[0]->strval : NULL) ||
       strcmp(update_op, "+=") ||
       !resolve_lvalue(ctx, base_stmt->children[1], &dst) || !dst.name ||
       dst.is_bitfield || dst.indirect || dst.needs_runtime_address || dst.is_absolute_ref ||
       dst.size != 2 || declarator_pointer_depth(dst.declarator) != 1 ||
       declarator_first_element_size(dst.type, dst.declarator) != 1 ||
       !resolve_lvalue(ctx, update_stmt->children[1], &update_dst) || !update_dst.name ||
       strcmp(update_dst.name, dst.name) || update_dst.offset != dst.offset ||
       update_dst.is_bitfield || update_dst.indirect || update_dst.needs_runtime_address ||
       update_dst.is_absolute_ref || update_dst.size != 2 ||
       declarator_pointer_depth(update_dst.declarator) != 1 ||
       !direct_u8_expr_range(ctx, update_stmt->children[2], &rhs_min, &rhs_max) ||
       rhs_min < 0 || rhs_max > 255) {
      return false;
   }

   base_rhs = (ASTNode *)unwrap_expr_node(base_stmt->children[2]);
   if (!base_rhs || strcmp(base_rhs->name, "lvalue") ||
       stmt_lvalue_has_direct_subscript(base_rhs) ||
       !resolve_ref_argument_lvalue(ctx, base_rhs, &src) || !src.name || src.is_ref ||
       src.is_absolute_ref || src.indirect || src.needs_runtime_address ||
       declarator_pointer_depth(src.declarator) != 0 ||
       declarator_array_count(src.declarator) <= 0) {
      return false;
   }

   /* Page-aligned bases already have a better dedicated path that can omit the
      low-base addition entirely. */
   if (src.is_global && src.base_offset == 0 &&
       (g = global_decl_lookup(src.name)) != NULL && g->count >= 3 &&
       (mods = g->children[0]) != NULL && global_array_guarantees_page_base(g)) {
      return false;
   }

   dst_entry = (ContextEntry){ .name = dst.name, .type = dst.type,
      .declarator = dst.declarator, .is_static = dst.is_static,
      .is_zeropage = dst.is_zeropage, .is_global = dst.is_global,
      .offset = dst.offset, .size = dst.size };
   src_entry = (ContextEntry){ .name = src.name, .type = src.base_type,
      .declarator = src.base_declarator, .is_static = src.is_static,
      .is_zeropage = src.is_zeropage, .is_global = src.is_global,
      .offset = src.base_offset,
      .size = declarator_storage_size(src.base_type, src.base_declarator) };
   if (!entry_symbol_name(ctx, &dst_entry, dst_symbol, sizeof(dst_symbol)) ||
       !entry_symbol_name(ctx, &src_entry, src_symbol, sizeof(src_symbol))) {
      return false;
   }
   dst_fmt = assembler_address_expr(dst_symbol, dst_buf, sizeof(dst_buf));
   src_fmt = assembler_address_expr(src_symbol, src_buf, sizeof(src_buf));

   if (!compile_direct_u8_expr_to_a(ctx, update_stmt->children[2])) return false;
   emit_lvalue_semantic_use(ctx, &src, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit(&es_code, "    clc\n");
   emit(&es_code, "    adc #<{%s + %d}\n", src_fmt, src.base_offset);
   emit(&es_code, "    sta %s + %d\n", dst_fmt, dst.offset);
   emit(&es_code, "    lda #>{%s + %d}\n", src_fmt, src.base_offset);
   emit(&es_code, "    adc #0\n");
   emit(&es_code, "    sta %s + %d\n", dst_fmt, dst.offset + 1);
   clear_pointer_low_range_fact(ctx);
   return true;
}

//! @brief Return whether one global array declaration guarantees a low-byte-zero base.
static bool global_array_guarantees_page_base(const ASTNode *g) {
   const ASTNode *modifiers;
   const ASTNode *declarator;
   unsigned int alignment = 0;
   int size;

   if (!g || g->count < 3 || !(modifiers = g->children[0])) return false;
   if (declaration_alignment(modifiers, &alignment) && alignment >= 256) return true;
   if (!has_modifier((ASTNode *)modifiers, "page")) return false;
   declarator = decl_node_declarator(g);
   if (!declarator) return false;
   size = declarator_storage_size(g->children[1], declarator);
   return size == 256;
}

//! @brief Return whether one direct assignment selects a guaranteed page-aligned array base.
static bool classify_page_pointer_base_assignment(ASTNode *stmt, Context *ctx,
                                                  const char **target_name_out) {
   const char *op;
   LValueRef dst;
   LValueRef src;
   ASTNode *rhs;
   const ASTNode *g;
   const ASTNode *modifiers;

   if (!stmt || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
       !(op = stmt->children[0] ? stmt->children[0]->strval : NULL) || strcmp(op, ":=") ||
       !resolve_lvalue(ctx, stmt->children[1], &dst) || dst.is_bitfield || dst.indirect ||
       dst.needs_runtime_address || dst.is_absolute_ref || dst.size != 2 ||
       declarator_pointer_depth(dst.declarator) != 1) {
      return false;
   }
   rhs = (ASTNode *)unwrap_expr_node(stmt->children[2]);
   if (!rhs || strcmp(rhs->name, "lvalue") || stmt_lvalue_has_direct_subscript(rhs) ||
       !resolve_ref_argument_lvalue(ctx, rhs, &src) || !src.name || !src.is_global ||
       src.is_ref || src.is_absolute_ref || src.indirect || src.needs_runtime_address ||
       src.base_offset != 0 || declarator_pointer_depth(src.declarator) != 0 ||
       declarator_array_count(src.declarator) <= 0) {
      return false;
   }
   g = global_decl_lookup(src.name);
   if (!g || g->count < 3 || !(modifiers = g->children[0]) ||
       !global_array_guarantees_page_base(g)) {
      return false;
   }
   if (target_name_out) *target_name_out = dst.name;
   return dst.name != NULL;
}

enum { MAX_COMPACT_PAGE_SELECTOR_ARMS = 8 };

typedef struct {
   LValueRef selector;
   bool selector_set;
   LValueRef target;
   bool target_set;
   unsigned char limits[MAX_COMPACT_PAGE_SELECTOR_ARMS];
   const char *pages[MAX_COMPACT_PAGE_SELECTOR_ARMS + 1];
   int arm_count;
   const char *target_name;
} CompactPageSelector;

//! @brief Return one page-array source name from a selector leaf assignment.
static bool classify_page_pointer_leaf(ASTNode *stmt, Context *ctx,
                                       const char **target_name_out,
                                       const char **page_name_out,
                                       LValueRef *target_out) {
   LValueRef dst;
   LValueRef src;
   ASTNode *rhs;

   while (stmt && !strcmp(stmt->name, "statement_list") && stmt->count == 1)
      stmt = stmt->children[0];
   if (!classify_page_pointer_base_assignment(stmt, ctx, target_name_out)) return false;
   if (!resolve_lvalue(ctx, stmt->children[1], &dst)) return false;
   rhs = (ASTNode *)unwrap_expr_node(stmt->children[2]);
   if (!rhs || !resolve_ref_argument_lvalue(ctx, rhs, &src) || !src.name ||
       src.base_offset != 0) {
      return false;
   }
   if (page_name_out) *page_name_out = src.name;
   if (target_out) *target_out = dst;
   return true;
}

//! @brief Recognize an unsigned-byte "same selector < constant" page-choice condition.
static bool classify_compact_page_condition(ASTNode *expr, Context *ctx,
                                            CompactPageSelector *sel,
                                            unsigned char *limit_out) {
   LValueRef lv;
   InitConstValue value = {0};
   unsigned char encoded = 0;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || expr->count != 2 || strcmp(expr->name, "<") ||
       !resolve_lvalue(ctx, expr->children[0], &lv) || lv.is_bitfield || lv.indirect ||
       lv.needs_runtime_address || lv.is_absolute_ref || lv.size != 1 ||
       type_is_signed_integer(lv.type) || type_is_bcd_integer(lv.type) ||
       !eval_constant_initializer_expr(expr->children[1], &value) ||
       value.kind != INIT_CONST_INT ||
       !integer_value_fits_type(value.i, lv.type) ||
       !encode_integer_initializer_value(value.i, &encoded, 1, lv.type)) {
      return false;
   }

   if (!sel->selector_set) {
      sel->selector = lv;
      sel->selector_set = true;
   }
   else if (!sel->selector.name || !lv.name || strcmp(sel->selector.name, lv.name) ||
            sel->selector.offset != lv.offset || sel->selector.base_offset != lv.base_offset ||
            sel->selector.is_global != lv.is_global || sel->selector.is_static != lv.is_static ||
            sel->selector.is_zeropage != lv.is_zeropage) {
      return false;
   }
   if (limit_out) *limit_out = encoded;
   return true;
}

//! @brief Flatten a nested if/else page selector into ordered threshold/page arms.
static bool collect_compact_page_selector(ASTNode *stmt, Context *ctx,
                                          CompactPageSelector *sel) {
   const char *target = NULL;
   const char *page = NULL;

   if (!stmt || !sel) return false;
   if (!strcmp(stmt->name, "statement_list")) {
      if (stmt->count != 1) return false;
      return collect_compact_page_selector(stmt->children[0], ctx, sel);
   }
   if (!strcmp(stmt->name, "assign_expr")) {
      LValueRef dst;
      if (!classify_page_pointer_leaf(stmt, ctx, &target, &page, &dst) || !target || !page) {
         return false;
      }
      if (sel->target_name && strcmp(sel->target_name, target)) return false;
      sel->target_name = target;
      if (!sel->target_set) {
         sel->target = dst;
         sel->target_set = true;
      }
      sel->pages[sel->arm_count] = page;
      return true;
   }
   if (strcmp(stmt->name, "if_stmt") || stmt->count < 3 ||
       !stmt->children[1] || !stmt->children[2] || is_empty(stmt->children[2]) ||
       sel->arm_count >= MAX_COMPACT_PAGE_SELECTOR_ARMS) {
      return false;
   }
   if (!classify_compact_page_condition(stmt->children[0], ctx, sel,
                                        &sel->limits[sel->arm_count]) ||
       !classify_page_pointer_leaf(stmt->children[1], ctx, &target, &page, NULL) ||
       !target || !page || (sel->target_name && strcmp(sel->target_name, target))) {
      return false;
   }
   sel->target_name = target;
   sel->pages[sel->arm_count] = page;
   sel->arm_count++;
   return collect_compact_page_selector(stmt->children[2], ctx, sel);
}

//! @brief Emit one compact hard-page selector while preserving the page-low zero fact.
static bool compile_compact_page_pointer_selector(ASTNode *stmt, Context *ctx,
                                                  const char *expected_target) {
   CompactPageSelector sel = {0};
   ContextEntry dst_entry;
   char selector_symbol[256];
   char selector_buf[256];
   char dst_symbol[256];
   char dst_buf[256];
   const char *selector_fmt;
   const char *dst_fmt;
   const char *store_label;
   const char *leaf_labels[MAX_COMPACT_PAGE_SELECTOR_ARMS] = {0};

   if (!collect_compact_page_selector(stmt, ctx, &sel) || !sel.selector_set || !sel.target_set ||
       sel.arm_count <= 0 || !sel.target_name ||
       (expected_target && strcmp(expected_target, sel.target_name))) {
      return false;
   }
   {
      ContextEntry selector_entry = {
         .name = sel.selector.name, .type = sel.selector.type,
         .declarator = sel.selector.declarator, .is_static = sel.selector.is_static,
         .is_zeropage = sel.selector.is_zeropage, .is_global = sel.selector.is_global,
         .offset = sel.selector.offset, .size = sel.selector.size
      };
      if (!entry_symbol_name(ctx, &selector_entry, selector_symbol, sizeof(selector_symbol))) {
         return false;
      }
   }
   dst_entry = (ContextEntry){
      .name = sel.target.name, .type = sel.target.type, .declarator = sel.target.declarator,
      .is_static = sel.target.is_static, .is_zeropage = sel.target.is_zeropage,
      .is_global = sel.target.is_global, .offset = sel.target.offset, .size = sel.target.size
   };
   if (!entry_symbol_name(ctx, &dst_entry, dst_symbol, sizeof(dst_symbol))) return false;
   selector_fmt = assembler_address_expr(selector_symbol, selector_buf, sizeof(selector_buf));
   dst_fmt = assembler_address_expr(dst_symbol, dst_buf, sizeof(dst_buf));
   store_label = next_label("page_select_store");
   if (!store_label) return false;
   for (int i = 0; i < sel.arm_count; i++) {
      leaf_labels[i] = next_label("page_select_leaf");
      if (!leaf_labels[i]) {
         for (int j = 0; j < i; j++) free((void *)leaf_labels[j]);
         free((void *)store_label);
         return false;
      }
   }

   emit_lvalue_semantic_use(ctx, &sel.selector, "read");
   if (sel.selector.offset == 0) emit(&es_code, "    lda %s\n", selector_fmt);
   else emit(&es_code, "    lda %s + %d\n", selector_fmt, sel.selector.offset);
   for (int i = 0; i < sel.arm_count; i++) {
      emit(&es_code, "    cmp #$%02x\n", (unsigned int)sel.limits[i]);
      emit(&es_code, "    bcc %s\n", leaf_labels[i]);
   }
   emit(&es_code, "    lda #>{%s + 0}\n", sel.pages[sel.arm_count]);
   emit(&es_code, "    jmp %s\n", store_label);
   for (int i = 0; i < sel.arm_count; i++) {
      emit(&es_code, "%s:\n", leaf_labels[i]);
      emit(&es_code, "    lda #>{%s + 0}\n", sel.pages[i]);
      if (i + 1 < sel.arm_count) emit(&es_code, "    jmp %s\n", store_label);
   }
   emit(&es_code, "%s:\n", store_label);
   emit_lvalue_semantic_use(ctx, &sel.target, "write");
   emit(&es_code, "    sta %s + 1\n", dst_fmt);

   for (int i = 0; i < sel.arm_count; i++) free((void *)leaf_labels[i]);
   free((void *)store_label);
   return true;
}

//! @brief Prove every path through a structured selector assigns the same pointer from a page base.
static bool classify_page_pointer_selector(ASTNode *stmt, Context *ctx,
                                           const char **target_name_out) {
   const char *then_name = NULL;
   const char *else_name = NULL;

   if (!stmt) return false;
   if (!strcmp(stmt->name, "statement_list")) {
      if (stmt->count != 1) return false;
      return classify_page_pointer_selector(stmt->children[0], ctx, target_name_out);
   }
   if (!strcmp(stmt->name, "assign_expr")) {
      return classify_page_pointer_base_assignment(stmt, ctx, target_name_out);
   }
   if (strcmp(stmt->name, "if_stmt") || stmt->count < 3 ||
       !stmt->children[1] || !stmt->children[2] || is_empty(stmt->children[2])) {
      return false;
   }
   if (!classify_page_pointer_selector(stmt->children[1], ctx, &then_name) ||
       !classify_page_pointer_selector(stmt->children[2], ctx, &else_name) ||
       !then_name || !else_name || strcmp(then_name, else_name)) {
      return false;
   }
   if (target_name_out) *target_name_out = then_name;
   return true;
}

//! @brief Return whether a statement is a compatible byte-pointer update for one tracked pointer.
static bool classify_tracked_pointer_u8_update(ASTNode *stmt, Context *ctx,
                                               const char *target_name) {
   const char *op;
   LValueRef dst;
   int rhs_min = 0;
   int rhs_max = 255;

   if (!stmt || !target_name || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
       !(op = stmt->children[0] ? stmt->children[0]->strval : NULL) || strcmp(op, "+=") ||
       !resolve_lvalue(ctx, stmt->children[1], &dst) || !dst.name || strcmp(dst.name, target_name) ||
       dst.is_bitfield || dst.indirect || dst.needs_runtime_address || dst.is_absolute_ref ||
       dst.size != 2 || declarator_pointer_depth(dst.declarator) != 1 ||
       declarator_first_element_size(dst.type, dst.declarator) != 1 ||
       !direct_u8_expr_range(ctx, stmt->children[2], &rhs_min, &rhs_max)) {
      return false;
   }
   return rhs_min >= 0 && rhs_max <= 255;
}

//! @brief Return the sole executable statement in a simple branch block.
static ASTNode *single_branch_statement(ASTNode *block) {
   while (block && !strcmp(block->name, "statement_list")) {
      if (block->count != 1) return NULL;
      block = block->children[0];
   }
   return block;
}

//! @brief Return whether two direct byte lvalues denote the same storage byte.
static bool stmt_same_direct_u8_lvalue(Context *ctx, ASTNode *a, ASTNode *b,
                                       LValueRef *resolved_out) {
   LValueRef la;
   LValueRef lb;

   if (!ctx || !resolve_lvalue(ctx, a, &la) || !resolve_lvalue(ctx, b, &lb) ||
       !la.name || !lb.name || strcmp(la.name, lb.name) ||
       la.offset != lb.offset || la.base_offset != lb.base_offset ||
       la.size != 1 || lb.size != 1 || la.is_bitfield || lb.is_bitfield ||
       la.indirect || lb.indirect || la.needs_runtime_address || lb.needs_runtime_address ||
       la.is_absolute_ref || lb.is_absolute_ref ||
       declarator_pointer_depth(la.declarator) != 0 ||
       declarator_pointer_depth(lb.declarator) != 0 ||
       type_is_signed_integer(la.type) || type_is_signed_integer(lb.type) ||
       type_is_bcd_integer(la.type) || type_is_bcd_integer(lb.type)) {
      return false;
   }
   if (resolved_out) *resolved_out = la;
   return true;
}

//! @brief Return whether one direct byte lvalue denotes an already-resolved byte.
static bool stmt_direct_u8_lvalue_matches_ref(Context *ctx, ASTNode *expr,
                                              const LValueRef *ref,
                                              LValueRef *resolved_out) {
   LValueRef lv;
   ASTNode *u = (ASTNode *)unwrap_expr_node(expr);

   /* These statement-pair optimizations need a side-effect-free storage read.
      A valued postfix/prefix ++/-- is represented as an lvalue too, but merely
      resolving that lvalue and reusing prior N/Z would silently drop its update. */
   if (u && classify_incdec_lvalue_expr(u, NULL, NULL)) {
      return false;
   }
   if (!ctx || !ref || !resolve_lvalue(ctx, expr, &lv) || !lv.name || !ref->name ||
       strcmp(lv.name, ref->name) || lv.offset != ref->offset ||
       lv.base_offset != ref->base_offset || lv.size != 1 || ref->size != 1 ||
       lv.is_bitfield || ref->is_bitfield || lv.indirect || ref->indirect ||
       lv.needs_runtime_address || ref->needs_runtime_address ||
       lv.is_absolute_ref || ref->is_absolute_ref ||
       lv.is_global != ref->is_global || lv.is_static != ref->is_static ||
       lv.is_zeropage != ref->is_zeropage ||
       declarator_pointer_depth(lv.declarator) != 0 ||
       declarator_pointer_depth(ref->declarator) != 0 ||
       type_is_signed_integer(lv.type) || type_is_signed_integer(ref->type) ||
       type_is_bcd_integer(lv.type) || type_is_bcd_integer(ref->type)) {
      return false;
   }
   if (resolved_out) *resolved_out = lv;
   return true;
}

//! @brief Resolve one ordinary directly-addressed unsigned-byte scalar and its symbol.
static bool stmt_direct_u8_scalar_symbol(Context *ctx, ASTNode *expr,
                                         LValueRef *lv_out,
                                         char *symbol, size_t symbol_size) {
   LValueRef lv;
   ContextEntry entry;
   ASTNode *value = (ASTNode *)unwrap_expr_node(expr);

   if (!ctx || !value || !symbol || symbol_size == 0 ||
       !resolve_lvalue(ctx, value, &lv) || !lv.name || lv.size != 1 ||
       lv.is_bitfield || lv.indirect || lv.needs_runtime_address ||
       lv.is_absolute_ref || lv.is_ref || lv.is_swapram ||
       declarator_pointer_depth(lv.declarator) != 0 ||
       type_is_signed_integer(lv.type) || type_is_bcd_integer(lv.type)) {
      return false;
   }

   entry = (ContextEntry){ .name = lv.name, .type = lv.type,
      .declarator = lv.declarator, .is_static = lv.is_static,
      .is_zeropage = lv.is_zeropage, .is_global = lv.is_global,
      .offset = lv.offset, .size = lv.size };
   if (!entry_symbol_name(ctx, &entry, symbol, symbol_size)) {
      return false;
   }
   if (lv_out) *lv_out = lv;
   return true;
}

//! @brief Find two directly addressable backing bytes for an explicit cast/deref.
static bool stmt_zp_two_byte_view(Context *ctx, ASTNode *expr, int depth, LValueRef *backing,
                                  char *symbol, size_t size) {
   ASTNode *base, *cast, *address;
   const ASTNode *decl, *whole;
   ContextEntry entry;
   int storage_size;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "lvalue") || expr->count != 2 ||
       !(base = expr->children[0]) || strcmp(base->name, "*") || base->count != 1 ||
       !(cast = (ASTNode *)unwrap_expr_node(base->children[0])) ||
       strcmp(cast->name, "cast") || cast->count != 2 ||
       !(decl = cast_expr_target_declarator(cast)) || declarator_pointer_depth(decl) != depth ||
       declarator_array_count(decl) ||
       !(address = (ASTNode *)unwrap_expr_node(cast->children[1])) ||
       strcmp(address->name, "&") || address->count != 1 ||
       !resolve_ref_argument_lvalue(ctx, address->children[0], backing) ||
       backing->is_ref || backing->is_absolute_ref || backing->is_swapram ||
       backing->is_address_view || backing->is_bitfield || backing->indirect || backing->needs_runtime_address ||
       backing->object_is_const || !backing->is_global || !backing->name || backing->write_expr ||
       !(whole = global_decl_lookup(backing->name))) return false;

   /* Like a byte pointer declared in page zero, the view can use (zp),Y.
      The complete two-byte pointer must still lie within its backing object. */
   if (!backing->is_zeropage) {
      MemRegionSet regions;
      bool page_zero;
      mem_region_set_collect(whole->children[0], &regions);
       page_zero = (regions.count == 0 && compiler_default_writable_storage_is_zeropage()) ||
          (regions.count == 1 && mem_decl_is_zeropage(get_memname_node(regions.names[0])));
      mem_region_set_release(&regions);
      if (!page_zero) return false;
   }
   storage_size = declarator_storage_size(whole->children[1], decl_node_declarator(whole));
   if (backing->offset < 0 || backing->offset > storage_size - 2) return false;
   entry = (ContextEntry){ .name = backing->name, .type = backing->base_type,
       .declarator = backing->base_declarator, .is_zeropage = backing->is_zeropage, .is_global = true };
   return entry_symbol_name(ctx, &entry, symbol, size);
}

//! @brief Classify a byte subscript through a pointer view of named RAM.
static bool stmt_zp_pointer_view_byte(Context *ctx, ASTNode *expr, LValueRef *backing,
                                      LValueRef *byte, char *symbol, size_t size, ASTNode **index) {
   ASTNode *suffix;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "lvalue") || expr->count != 2 ||
       !(suffix = expr->children[1]) || strcmp(suffix->name, "[") || suffix->count != 2 ||
       !is_empty(suffix->children[0]) || type_is_bcd_integer(expr_value_type(suffix->children[1], ctx)) ||
       !resolve_lvalue(ctx, expr, byte) || byte->size != 1 ||
       !type_is_unsigned_integer(byte->type) || type_is_bcd_integer(byte->type) ||
       !stmt_zp_two_byte_view(ctx, expr, 2, backing, symbol, size)) return false;
   *index = suffix->children[1];
   return true;
}

//! @brief Recognize an explicit uint16_t cast of a mapped object address.
static bool stmt_mapped_word_address(Context *ctx, ASTNode *expr, const char *access,
                                     LValueRef *object, char *symbol, size_t size) {
   ASTNode *call, *args;
   const ASTNode *type, *decl;
   const char *name;
   expr = (ASTNode *)unwrap_expr_node(expr);
   return expr && !strcmp(expr->name, "cast") && expr->count == 2 &&
      (type = cast_expr_target_type(expr)) && type_size_from_node(type) == 2 &&
      type_is_unsigned_integer(type) && !type_is_bcd_integer(type) &&
      (decl = cast_expr_target_declarator(expr)) && declarator_is_plain_value(decl) &&
      (call = (ASTNode *)unwrap_expr_node(expr->children[1])) && !strcmp(call->name, "()") &&
      call->count == 2 && (name = expr_bare_identifier_name(call->children[0])) && !strcmp(name, access) &&
      declarator_pointer_depth(expr_value_declarator(call, ctx)) == 1 && (args = call->children[1]) &&
      !is_empty(args) && args->count == 1 && expr_bare_identifier_name(args->children[0]) &&
      resolve_ref_argument_lvalue(ctx, args->children[0], object) &&
      swapram_object_symbol(ctx, object, symbol, size);
}

//! @brief Add a constant displacement plus the same-object mapper window bias.
//! The window values come from the authoritative mem declaration, not final placement.
static bool compile_mapped_word_view_add(ASTNode *stmt, Context *ctx) {
   ASTNode *sum, *base, *delta, *expr[2];
   LValueRef view[2], backing[2], write_object, read_object;
   char sym[2][256], buffer[256], write_sym[256], read_sym[256];
   unsigned int bias;
   long long step = 0;
   const char *op;
   int first_byte;
   stmt = (ASTNode *)unwrap_expr_node(stmt);
   if (!stmt || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
       !(op = stmt->children[0]->strval) ||
       !(sum = (ASTNode *)unwrap_expr_node(stmt->children[2]))) return false;
   expr[1] = (ASTNode *)unwrap_expr_node(stmt->children[1]);
   if (!strcmp(op, "+=")) {
      expr[0] = expr[1];
      delta = sum;
   } else if (!strcmp(op, ":=")) {
      if (strcmp(sum->name, "+") || sum->count != 2 ||
          !(base = (ASTNode *)unwrap_expr_node(sum->children[0])) || strcmp(base->name, "+") || base->count != 2 ||
          !expr_is_integer_constant_expr_in_scope(base->children[1], ctx, &step) || step < 0 || step > 65535 ||
          type_is_bcd_integer(expr_value_type(base->children[1], ctx))) return false;
      expr[0] = (ASTNode *)unwrap_expr_node(base->children[0]);
      delta = (ASTNode *)unwrap_expr_node(sum->children[1]);
   } else return false;
   if (!delta || strcmp(delta->name, "-") || delta->count != 2 ||
       !stmt_mapped_word_address(ctx, delta->children[0], "swapram_write_addr", &write_object,
                                 write_sym, sizeof(write_sym)) ||
       !stmt_mapped_word_address(ctx, delta->children[1], "swapram_read_addr", &read_object,
                                 read_sym, sizeof(read_sym)) || strcmp(write_sym, read_sym) ||
       write_object.offset != read_object.offset || !swapram_window_bias(write_object.mem_region_name, &bias))
      return false;
   for (int i = 0; i < 2; ++i) {
      if (!stmt_zp_two_byte_view(ctx, expr[i], 1, &backing[i], sym[i], sizeof(sym[i])) ||
          !is_empty(expr[i]->children[1]) || !resolve_lvalue(ctx, expr[i], &view[i]) ||
          view[i].size != 2 || !type_is_unsigned_integer(view[i].type) || type_is_bcd_integer(view[i].type))
         return false;
   }
   /* Restrict the new path to one backing object with a non-clobbered source high byte. */
   if (strcmp(sym[0], sym[1]) || backing[1].offset == backing[0].offset + 1) return false;
   require_lvalue_readable(&view[0]);
   require_lvalue_writable(&view[1]);
   emit_statement_source_marker(stmt);
   emit_lvalue_semantic_use(ctx, &backing[0], "read");
   emit_lvalue_semantic_use(ctx, &backing[1], "write");
   const char *address = assembler_address_expr(sym[0], buffer, sizeof(buffer));
   bias = (bias + (unsigned int)step) & 65535u;
   /* A whole-page in-place displacement neither reads nor changes the low byte. */
   first_byte = !(bias & 255u) && backing[0].offset == backing[1].offset;
   for (int i = first_byte; i < 2; ++i) {
       emit_load_a_from_expr_address(address, backing[0].offset + i);
       if (i == first_byte) emit(&es_code, "    clc\n");
      emit(&es_code, "    adc #$%02x\n", (bias >> (8*i)) & 255u);
      emit_store_a_to_expr_address(address, backing[1].offset + i);
   }
   return true;
}

//! @brief Adjacent copies through a pointer view share Y, not the pointer value.
static bool compile_adjacent_pointer_view_copies(ASTNode *first, ASTNode *second, Context *ctx,
                                                 bool write) {
   ASTNode *copies[] = { first, second };
   LValueRef backing[2], byte[2], scalar[2];
   char ptr_symbol[2][256], scalar_symbol[2][256], buffer[256];
   long long index[2];
   const char *address;
   for (int i = 0; i < 2; ++i) {
      ASTNode *copy = (ASTNode *)unwrap_expr_node(copies[i]);
      ASTNode *subscript, *direct;
      if (!copy || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
          !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=") ||
          !(direct = copy->children[write ? 2 : 1]) || !expr_bare_identifier_name(direct) ||
          !stmt_direct_u8_scalar_symbol(ctx, direct, &scalar[i], scalar_symbol[i], sizeof(scalar_symbol[i])) ||
          scalar[i].is_address_view || scalar[i].object_is_const || scalar[i].write_expr ||
          !stmt_zp_pointer_view_byte(ctx, copy->children[write ? 1 : 2], &backing[i], &byte[i],
                                      ptr_symbol[i], sizeof(ptr_symbol[i]), &subscript) ||
          !expr_is_integer_constant_expr_in_scope(subscript, ctx, &index[i]) ||
          index[i] < 0 || index[i] > 255) return false;
   }
   if (strcmp(ptr_symbol[0], ptr_symbol[1]) || backing[0].offset != backing[1].offset ||
       index[1] != index[0] + 1) return false;
   for (int i = 0; i < 2; ++i) {
      require_lvalue_readable(write ? &scalar[i] : &byte[i]);
      require_lvalue_writable(write ? &byte[i] : &scalar[i]);
   }
   for (int i = 0; i < 2; ++i) {
      emit_statement_source_marker(copies[i]);
      emit_lvalue_semantic_use(ctx, &backing[i], "read");
      if (i == 0) emit(&es_code, "    ldy #%lld\n", index[i]);
      else emit(&es_code, "    iny\n");
      if (write) {
         emit_lvalue_semantic_use(ctx, &scalar[i], "read");
         address = assembler_address_expr(scalar_symbol[i], buffer, sizeof(buffer));
         emit_load_a_from_expr_address(address, scalar[i].offset);
      }
      address = assembler_address_expr(ptr_symbol[i], buffer, sizeof(buffer));
      if (backing[i].offset) emit(&es_code, "    %s (%s + %d),y\n", write ? "sta" : "lda", address, backing[i].offset);
      else emit(&es_code, "    %s (%s),y\n", write ? "sta" : "lda", address);
      if (!write) {
         emit_lvalue_semantic_use(ctx, &scalar[i], "write");
         address = assembler_address_expr(scalar_symbol[i], buffer, sizeof(buffer));
         emit_store_a_to_expr_address(address, scalar[i].offset);
      }
   }
   return true;
}

//! @brief Classify an index that can be used in Y without truncation or side effects.
static bool stmt_ordinary_byte_index(Context *ctx, ASTNode *index) {
   return expr_value_size(index, ctx) == 1 && type_is_unsigned_integer(expr_value_type(index, ctx)) &&
      !type_is_bcd_integer(expr_value_type(index, ctx)) && can_compile_ordinary_direct_u8_expr(ctx, index);
}

//! @brief Store an ordinary byte through an indexed zero-page pointer view.
static bool compile_pointer_view_store(ASTNode *stmt, Context *ctx) {
   ASTNode *index;
   LValueRef backing, target, value;
   char ptr[256], src[256], buffer[256];
   stmt = (ASTNode *)unwrap_expr_node(stmt);
   if (!ctx || ctx->register_x_active || !stmt || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
       !stmt->children[0]->strval || strcmp(stmt->children[0]->strval, ":=") ||
       !stmt_zp_pointer_view_byte(ctx, stmt->children[1], &backing, &target, ptr, sizeof(ptr), &index) ||
       !stmt_ordinary_byte_index(ctx, index) || classify_incdec_lvalue_expr(stmt->children[2], NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, stmt->children[2], &value, src, sizeof(src)) ||
       !type_is_unsigned_integer(value.type) || value.is_address_view || value.read_expr ||
       (!value.is_global && !value.is_static && !value.is_zeropage)) return false;

   require_lvalue_readable(&value);
   require_lvalue_writable(&target);
   emit_statement_source_marker(stmt);
   /* Both inputs are ordinary reads. Form Y first so the later value load
      can go straight into A, then read the live pointer exactly once. */
   if (!compile_direct_u8_expr_to_index_register(ctx, index, 'y'))
      error_unreachable("validated byte store index could not be lowered");
   emit_lvalue_semantic_use(ctx, &value, "read");
   emit_load_a_from_expr_address(assembler_address_expr(src, buffer, sizeof(buffer)), value.offset);
   emit_lvalue_semantic_use(ctx, &backing, "read");
   emit(&es_code, "    sta (%s + %d),y\n", assembler_address_expr(ptr, buffer, sizeof(buffer)), backing.offset);
   return true;
}

//! @brief Copy one ordinary byte to two adjacent scalar destinations with one load.
//! Restrict this to bare, non-reference scalars: neither store can change the
//! source except by storing its own unchanged value. Do not cross statements
//! with calls, hardware accesses, pointer aliases, or valued increment effects.
static bool compile_repeated_u8_copy(ASTNode *first, ASTNode *second, Context *ctx) {
   ASTNode *copies[2] = { first, second };
   LValueRef src[2], dst[2];
   char src_symbol[2][256], dst_symbol[2][256], buffer[256];
   const char *formatted;

   if (!ctx || ctx->register_x_active) return false;
   for (int i = 0; i < 2; i++) {
      ASTNode *copy = copies[i];
      if (!copy || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
          !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=") ||
          !expr_bare_identifier_name((ASTNode *)unwrap_expr_node(copy->children[1])) ||
          !expr_bare_identifier_name((ASTNode *)unwrap_expr_node(copy->children[2])) ||
          !stmt_direct_u8_scalar_symbol(ctx, copy->children[1], &dst[i],
                                        dst_symbol[i], sizeof(dst_symbol[i])) ||
          dst[i].object_is_const ||
          !stmt_direct_u8_scalar_symbol(ctx, copy->children[2], &src[i],
                                        src_symbol[i], sizeof(src_symbol[i]))) return false;
   }
   if (strcmp(src_symbol[0], src_symbol[1]) || src[0].offset != src[1].offset)
      return false;

   for (int i = 0; i < 2; i++) {
      require_lvalue_readable(&src[i]);
      require_lvalue_writable(&dst[i]);
   }
   for (int i = 0; i < 2; i++) {
      emit_statement_source_marker(copies[i]);
      emit_lvalue_semantic_use(ctx, &src[i], "read");
      if (i == 0) {
         formatted = assembler_address_expr(src_symbol[i], buffer, sizeof(buffer));
         emit_load_a_from_expr_address(formatted, src[i].offset);
      }
      emit_lvalue_semantic_use(ctx, &dst[i], "write");
      formatted = assembler_address_expr(dst_symbol[i], buffer, sizeof(buffer));
      emit_store_a_to_expr_address(formatted, dst[i].offset);
   }
   return true;
}

//! @brief Emit one direct-byte compound operator using the current A value as lhs.
static bool stmt_emit_u8_compound_to_live_a(Context *ctx, const LValueRef *dst,
                                             const char *op, ASTNode *rhs) {
   long long constant;

   if (!ctx || !dst || !op || !rhs) return false;
   if (expr_is_integer_constant_expr(rhs, &constant) && constant >= 0 && constant <= 255) {
      unsigned int value = (unsigned int)constant;
      if (!strcmp(op, "+=")) {
         emit(&es_code, "    clc\n    adc #$%02x\n", value);
         return true;
      }
      if (!strcmp(op, "-=")) {
         emit(&es_code, "    sec\n    sbc #$%02x\n", value);
         return true;
      }
      if (!strcmp(op, "&=")) {
         emit(&es_code, "    and #$%02x\n", value);
         return true;
      }
      if (!strcmp(op, "|=")) {
         emit(&es_code, "    ora #$%02x\n", value);
         return true;
      }
      if (!strcmp(op, "^=")) {
         emit(&es_code, "    eor #$%02x\n", value);
         return true;
      }
      if (!strcmp(op, "<<=") || !strcmp(op, ">>=")) {
         if (value >= 8) return false;
         for (unsigned int i = 0; i < value; ++i) {
            emit(&es_code, !strcmp(op, "<<=") ? "    asl\n" : "    lsr\n");
         }
         return true;
      }
      return false;
   }

   if (!strcmp(op, "+=") || !strcmp(op, "-=") || !strcmp(op, "&=") ||
       !strcmp(op, "|=") || !strcmp(op, "^=")) {
      LValueRef src;
      char src_symbol[256];
      char src_buf[256];
      const char *src_fmt;

      if (!stmt_direct_u8_scalar_symbol(ctx, rhs, &src, src_symbol, sizeof(src_symbol)) ||
          !src.name || !dst->name ||
          (!strcmp(src.name, dst->name) && src.offset == dst->offset &&
           src.base_offset == dst->base_offset)) {
         return false;
      }
      src_fmt = assembler_address_expr(src_symbol, src_buf, sizeof(src_buf));
      require_lvalue_readable(&src);
      emit_lvalue_semantic_use(ctx, &src, "read");
      if (!strcmp(op, "+=")) emit(&es_code, "    clc\n");
      else if (!strcmp(op, "-=")) emit(&es_code, "    sec\n");
      if (src.offset == 0) {
         emit(&es_code, !strcmp(op, "+=") ? "    adc %s\n" :
                        !strcmp(op, "-=") ? "    sbc %s\n" :
                        !strcmp(op, "&=") ? "    and %s\n" :
                        !strcmp(op, "|=") ? "    ora %s\n" : "    eor %s\n",
              src_fmt);
      }
      else {
         emit(&es_code, !strcmp(op, "+=") ? "    adc %s + %d\n" :
                        !strcmp(op, "-=") ? "    sbc %s + %d\n" :
                        !strcmp(op, "&=") ? "    and %s + %d\n" :
                        !strcmp(op, "|=") ? "    ora %s + %d\n" : "    eor %s + %d\n",
              src_fmt, src.offset);
      }
      return true;
   }

   return false;
}

//! @brief Keep an assigned byte in A across one independent conditional update.
//!
//! Only ordinary scalar storage, a directly lowered byte RHS, an immediate equality test
//! on another byte, and a single constant bitwise update are accepted. The
//! condition must not observe the deferred store, and X must not be live.
//! Absolute bindings (including hardware/aliases), refs, pointers, calls in the
//! condition/update, and extra statements retain store-before-condition lowering.
static int compile_direct_u8_conditional_update(ASTNode *list, int start, Context *ctx) {
   ASTNode *first, *branch, *condition, *body, *update;
   LValueRef dst, test, updated;
   const char *op;
   const char *label;
   const char *formatted;
   char dst_symbol[256], test_symbol[256], buffer[256];
   long long comparison, mask;

   if (!list || !ctx || ctx->register_x_active || start + 1 >= list->count) return 0;
   first = list->children[start];
   branch = list->children[start + 1];
   if (!first || strcmp(first->name, "assign_expr") || first->count != 3 ||
       !first->children[0]->strval || strcmp(first->children[0]->strval, ":=") ||
       !stmt_direct_u8_scalar_symbol(ctx, first->children[1], &dst,
                                     dst_symbol, sizeof(dst_symbol)) || dst.object_is_const ||
       type_is_bcd_integer(expr_value_type(first->children[2], ctx)) ||
       !direct_u8_expr_range(ctx, first->children[2], NULL, NULL) ||
       !branch || strcmp(branch->name, "if_stmt") || branch->count < 2 ||
       (branch->count > 2 && !is_empty(branch->children[2]))) return 0;
   condition = (ASTNode *)unwrap_expr_node(branch->children[0]);
   body = branch->children[1];
   if (!condition || condition->count != 2 ||
       (strcmp(condition->name, "==") && strcmp(condition->name, "!=")) ||
       !expr_bare_identifier_name((ASTNode *)unwrap_expr_node(condition->children[0])) ||
       !expr_is_integer_constant_expr(condition->children[1], &comparison) ||
       type_is_bcd_integer(expr_value_type(condition->children[1], ctx)) ||
       comparison < 0 || comparison > 255 ||
       !stmt_direct_u8_scalar_symbol(ctx, condition->children[0], &test,
                                     test_symbol, sizeof(test_symbol)) ||
       (!strcmp(dst_symbol, test_symbol) && dst.offset == test.offset) ||
       !body || strcmp(body->name, "statement_list") || body->count != 1) return 0;
   update = (ASTNode *)unwrap_expr_node(body->children[0]);
   if (!update || strcmp(update->name, "assign_expr") || update->count != 3 ||
       !(op = update->children[0]->strval) ||
       (strcmp(op, "|=") && strcmp(op, "&=") && strcmp(op, "^=")) ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, update->children[1], &dst, &updated) ||
       !expr_is_integer_constant_expr(update->children[2], &mask) ||
       type_is_bcd_integer(expr_value_type(update->children[2], ctx)) || mask < 0 || mask > 255)
      return 0;

   require_lvalue_writable(&dst);
   require_lvalue_readable(&test);
   require_lvalue_readable(&updated);
   label = next_label("u8_update_join");
   if (!label) return 0;
   if (!compile_direct_u8_expr_to_a(ctx, first->children[2])) {
      free((void *)label);
      return 0;
   }
   emit_statement_source_marker(branch);
   emit_lvalue_semantic_use(ctx, &test, "read");
   formatted = assembler_address_expr(test_symbol, buffer, sizeof(buffer));
   if (test.offset) emit(&es_code, "    ldx %s + %d\n", formatted, test.offset);
   else emit(&es_code, "    ldx %s\n", formatted);
   emit(&es_code, "    cpx #$%02x\n    %s %s\n", (unsigned)comparison,
         !strcmp(condition->name, "==") ? "bne" : "beq", label);
   emit_statement_source_marker(update);
   emit_lvalue_semantic_use(ctx, &updated, "read");
   emit_lvalue_semantic_use(ctx, &updated, "write");
   if (!stmt_emit_u8_compound_to_live_a(ctx, &updated, op, update->children[2]))
      error_unreachable("prevalidated conditional byte update changed shape");
   emit(&es_code, "%s:\n", label);
   emit_lvalue_semantic_use(ctx, &dst, "write");
   formatted = assembler_address_expr(dst_symbol, buffer, sizeof(buffer));
   emit_store_a_to_expr_address(formatted, dst.offset);
   free((void *)label);
   return 2;
}

//! @brief Keep adjacent simple byte assignments/compound updates in A until the join.
//!
//! This is the scalar analogue of the existing cross-statement range/update
//! lowering: ordinary non-aliased byte storage has no reason to be written and
//! immediately reloaded between side-effect-free arithmetic statements.  The
//! chain is deliberately restricted to direct scalar storage and constant or
//! other direct-scalar RHS operands, so no call, pointer, hardware register, or
//! runtime-address side effect can observe the delayed store.
static int compile_direct_u8_scalar_statement_chain(ASTNode *list, int start,
                                                     Context *ctx) {
   ASTNode *first;
   const char *first_op;
   LValueRef dst;
   char dst_symbol[256];
   char dst_buf[256];
   const char *dst_fmt;
   int end;

   if (!list || !ctx || start < 0 || start >= list->count) return 0;
   first = list->children[start];
   if (!first || strcmp(first->name, "assign_expr") || first->count != 3 ||
       !(first_op = first->children[0] ? first->children[0]->strval : NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, first->children[1], &dst,
                                    dst_symbol, sizeof(dst_symbol)) ||
       dst.object_is_const) {
      return 0;
   }

   /* Require at least one following update before taking over the statement;
      the ordinary single-statement lowering is already optimal by itself. */
   end = start + 1;
   while (end < list->count) {
      ASTNode *stmt = list->children[end];
      const char *op;
      LValueRef same;
      if (!stmt || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
          !(op = stmt->children[0] ? stmt->children[0]->strval : NULL) ||
          (strcmp(op, "+=") && strcmp(op, "-=") && strcmp(op, "&=") &&
           strcmp(op, "|=") && strcmp(op, "^=") && strcmp(op, "<<=") &&
           strcmp(op, ">>=")) ||
          !stmt_direct_u8_lvalue_matches_ref(ctx, stmt->children[1], &dst, &same)) {
         break;
      }
      /* Prove the RHS form before emitting anything. */
      {
         long long c;
         LValueRef src;
         char src_symbol[256];
         bool rhs_ok = expr_is_integer_constant_expr(stmt->children[2], &c) &&
                       c >= 0 && c <= 255;
         if (!rhs_ok && strcmp(op, "<<=") && strcmp(op, ">>=")) {
            rhs_ok = stmt_direct_u8_scalar_symbol(ctx, stmt->children[2], &src,
                                                  src_symbol, sizeof(src_symbol)) &&
                     (strcmp(src.name, dst.name) || src.offset != dst.offset ||
                      src.base_offset != dst.base_offset);
         }
         if (!rhs_ok) break;
      }
      end++;
   }
   if (end <= start + 1) return 0;

   dst_fmt = assembler_address_expr(dst_symbol, dst_buf, sizeof(dst_buf));
   require_lvalue_writable(&dst);
   if (!strcmp(first_op, ":=")) {
      if (!compile_direct_u8_expr_to_a(ctx, first->children[2])) return 0;
   }
   else if (!strcmp(first_op, "+=") || !strcmp(first_op, "-=") ||
            !strcmp(first_op, "&=") || !strcmp(first_op, "|=") ||
            !strcmp(first_op, "^=") || !strcmp(first_op, "<<=") ||
            !strcmp(first_op, ">>=")) {
      require_lvalue_readable(&dst);
      emit_lvalue_semantic_use(ctx, &dst, "read");
      emit_load_a_from_expr_address(dst_fmt, dst.offset);
      if (!stmt_emit_u8_compound_to_live_a(ctx, &dst, first_op, first->children[2])) {
         return 0;
      }
   }
   else {
      return 0;
   }
   emit_lvalue_semantic_use(ctx, &dst, "write");

   for (int i = start + 1; i < end; ++i) {
      ASTNode *stmt = list->children[i];
      const char *op = stmt->children[0]->strval;
      LValueRef statement_dst;

      if (!stmt_direct_u8_lvalue_matches_ref(ctx, stmt->children[1], &dst,
                                             &statement_dst)) {
         error_unreachable("prevalidated direct byte statement chain lost its lvalue");
      }
      emit_statement_source_marker(stmt);
      emit_lvalue_semantic_use(ctx, &statement_dst, "read");
      emit_lvalue_semantic_use(ctx, &statement_dst, "write");
      if (!stmt_emit_u8_compound_to_live_a(ctx, &statement_dst, op,
                                           stmt->children[2])) {
         error_unreachable("prevalidated direct byte statement chain became invalid");
      }
   }

   emit_store_a_to_expr_address(dst_fmt, dst.offset);
   return end - start;
}


//! @brief Return whether one ++/-- statement targets the exact direct byte reference.
static bool stmt_direct_u8_incdec_matches_ref(Context *ctx, ASTNode *stmt,
                                              const LValueRef *ref,
                                              bool *increment_out,
                                              LValueRef *resolved_out) {
   ASTNode *u = (ASTNode *)unwrap_expr_node(stmt);
   LValueRef lv;
   bool increment = false;
   bool pre = false;

   if (!ctx || !u || !ref ||
       !classify_incdec_lvalue_expr(u, &increment, &pre) ||
       !resolve_lvalue(ctx, u, &lv) || !lv.name || !ref->name ||
       strcmp(lv.name, ref->name) || lv.offset != ref->offset ||
       lv.base_offset != ref->base_offset || lv.size != 1 || ref->size != 1 ||
       lv.is_bitfield || ref->is_bitfield || lv.indirect || ref->indirect ||
       lv.needs_runtime_address || ref->needs_runtime_address ||
       lv.is_absolute_ref || ref->is_absolute_ref ||
       declarator_pointer_depth(lv.declarator) != 0 ||
       declarator_pointer_depth(ref->declarator) != 0 ||
       type_is_signed_integer(lv.type) || type_is_signed_integer(ref->type) ||
       type_is_bcd_integer(lv.type) || type_is_bcd_integer(ref->type)) {
      return false;
   }
   (void)pre; /* The statement value is discarded. */
   if (increment_out) *increment_out = increment;
   if (resolved_out) *resolved_out = lv;
   return true;
}

//! @brief Emit STY to one direct byte symbol selected by normal lvalue resolution.
static void stmt_emit_store_y_to_direct_byte(const char *symbol, int offset) {
   char expr_buf[256];
   const char *formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));

   if (offset == 0) emit(&es_code, "    sty %s\n", formatted);
   else emit(&es_code, "    sty %s + %d\n", formatted, offset);
}

//! @brief Classify one `state := constant - state` byte update.
static bool stmt_classify_live_a_constant_minus_self(Context *ctx, ASTNode *stmt,
                                                       const LValueRef *state,
                                                       unsigned char *constant_out,
                                                       LValueRef *dst_out,
                                                       LValueRef *src_out) {
   ASTNode *rhs;
   long long constant;
   LValueRef dst;
   LValueRef src;
   const char *op;

   if (!ctx || !stmt || !state || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
       !(op = stmt->children[0] ? stmt->children[0]->strval : NULL) || strcmp(op, ":=") ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, stmt->children[1], state, &dst)) {
      return false;
   }
   rhs = (ASTNode *)unwrap_expr_node(stmt->children[2]);
   if (!rhs || strcmp(rhs->name, "-") || rhs->count != 2 ||
       !expr_is_integer_constant_expr(rhs->children[0], &constant) ||
       constant < 0 || constant > 255 ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, rhs->children[1], state, &src)) {
      return false;
   }
   if (constant_out) *constant_out = (unsigned char)constant;
   if (dst_out) *dst_out = dst;
   if (src_out) *src_out = src;
   return true;
}

//! @brief Classify a direct live-A byte compound update with an immediate RHS.
static bool stmt_classify_live_a_immediate_compound(Context *ctx, ASTNode *stmt,
                                                     const LValueRef *state,
                                                     LValueRef *dst_out,
                                                     const char **op_out) {
   const char *op;
   long long constant;
   LValueRef dst;

   if (!ctx || !stmt || !state || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
       !(op = stmt->children[0] ? stmt->children[0]->strval : NULL) ||
       (strcmp(op, "+=") && strcmp(op, "-=") && strcmp(op, "&=") &&
        strcmp(op, "|=") && strcmp(op, "^=") && strcmp(op, "<<=") &&
        strcmp(op, ">>=")) ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, stmt->children[1], state, &dst) ||
       !expr_is_integer_constant_expr(stmt->children[2], &constant) ||
       constant < 0 || constant > 255 ||
       ((!strcmp(op, "<<=") || !strcmp(op, ">>=")) && constant >= 8)) {
      return false;
   }
   if (dst_out) *dst_out = dst;
   if (op_out) *op_out = op;
   return true;
}

//! @brief Keep two direct byte values in A/Y across a repeated-subtraction region.
//!
//! This is a small register-lifetime allocator for a common byte-normalization
//! shape, not a source-name peephole.  It recognizes an immediate-initialized
//! byte accumulator, a `while (state >= k) { state -= k; accumulator++; }`
//! loop, an optional same-state threshold `if`, and subsequent immediate
//! arithmetic on `state`.  The state remains in A and the accumulator in Y;
//! both are written back once at the first unsupported statement.  Every
//! accepted nested operation is chosen specifically because it preserves the
//! other live register, and the loop backedge uses the carry proven by CMP/SBC.
static int compile_direct_u8_register_lifetime_chain(ASTNode *list, int start,
                                                      Context *ctx) {
   ASTNode *init;
   ASTNode *while_stmt;
   ASTNode *cond;
   ASTNode *body;
   ASTNode *first;
   ASTNode *op_node;
   const char *init_op;
   LValueRef counter;
   LValueRef state;
   LValueRef update_state;
   char counter_symbol[256];
   char state_symbol[256];
   long long init_value;
   long long condition_value;
   long long update_value;
   int index;
   int state_updates = 0;
   const char *loop_label = NULL;
   const char *loop_end_label = NULL;

   if (!list || !ctx || start < 0 || start + 1 >= list->count) return 0;
   init = list->children[start];
   while_stmt = list->children[start + 1];
   if (!init || strcmp(init->name, "assign_expr") || init->count != 3 ||
       !(init_op = init->children[0] ? init->children[0]->strval : NULL) ||
       strcmp(init_op, ":=") ||
       !stmt_direct_u8_scalar_symbol(ctx, init->children[1], &counter,
                                    counter_symbol, sizeof(counter_symbol)) ||
       counter.object_is_const ||
       !expr_is_integer_constant_expr(init->children[2], &init_value) ||
       init_value < 0 || init_value > 255 ||
       !while_stmt || strcmp(while_stmt->name, "while_stmt") || while_stmt->count < 2) {
      return 0;
   }

   cond = (ASTNode *)unwrap_expr_node(while_stmt->children[0]);
   body = while_stmt->children[1];
   if (!cond || strcmp(cond->name, ">=") || cond->count != 2 ||
       !expr_is_integer_constant_expr(cond->children[1], &condition_value) ||
       condition_value <= 0 || condition_value > 255 ||
       !stmt_direct_u8_scalar_symbol(ctx, cond->children[0], &state,
                                    state_symbol, sizeof(state_symbol)) ||
       state.object_is_const ||
       (state.name && counter.name && !strcmp(state.name, counter.name) &&
        state.offset == counter.offset && state.base_offset == counter.base_offset) ||
       !body || strcmp(body->name, "statement_list") || body->count < 2) {
      return 0;
   }

   first = body->children[0];
   if (!first || strcmp(first->name, "assign_expr") || first->count != 3 ||
       !(op_node = first->children[0]) || !op_node->strval || strcmp(op_node->strval, "-=") ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, first->children[1], &state, &update_state) ||
       !expr_is_integer_constant_expr(first->children[2], &update_value) ||
       update_value != condition_value) {
      return 0;
   }
   for (int i = 1; i < body->count; ++i) {
      if (!stmt_direct_u8_incdec_matches_ref(ctx, body->children[i], &counter, NULL, NULL)) {
         return 0;
      }
   }

   /* Require at least one following state update.  Without it there is no
      cross-statement A lifetime to justify taking over this region. */
   index = start + 2;
   if (index < list->count && list->children[index] &&
       !strcmp(list->children[index]->name, "if_stmt")) {
      ASTNode *if_stmt = list->children[index];
      ASTNode *if_cond = (ASTNode *)unwrap_expr_node(if_stmt->children[0]);
      ASTNode *if_body = if_stmt->children[1];
      long long threshold;
      bool seen_state_increment = false;
      bool if_ok = if_stmt->count >= 2 &&
                   (if_stmt->count < 3 || !if_stmt->children[2] || is_empty(if_stmt->children[2])) &&
                   if_cond && !strcmp(if_cond->name, ">=") && if_cond->count == 2 &&
                   stmt_direct_u8_lvalue_matches_ref(ctx, if_cond->children[0], &state, NULL) &&
                   expr_is_integer_constant_expr(if_cond->children[1], &threshold) &&
                   threshold >= 0 && threshold <= 255 &&
                   if_body && !strcmp(if_body->name, "statement_list") && if_body->count > 0;

      if (if_ok) {
         for (int i = 0; i < if_body->count; ++i) {
            bool increment = false;
            if (stmt_direct_u8_incdec_matches_ref(ctx, if_body->children[i], &counter,
                                                  NULL, NULL)) {
               continue;
            }
            if (!seen_state_increment &&
                stmt_direct_u8_incdec_matches_ref(ctx, if_body->children[i], &state,
                                                  &increment, NULL) && increment) {
               seen_state_increment = true;
               continue;
            }
            if_ok = false;
            break;
         }
      }
      if (if_ok) index++;
   }

   {
      int probe = index;
      while (probe < list->count) {
         unsigned char c;
         LValueRef dst;
         LValueRef src;
         const char *op;
         if (stmt_classify_live_a_constant_minus_self(ctx, list->children[probe], &state,
                                                       &c, &dst, &src) ||
             stmt_classify_live_a_immediate_compound(ctx, list->children[probe], &state,
                                                      &dst, &op)) {
            state_updates++;
            probe++;
            continue;
         }
         break;
      }
      if (state_updates == 0) return 0;
   }

   loop_label = next_label("u8_reglife_loop");
   loop_end_label = next_label("u8_reglife_loop_end");
   if (!loop_label || !loop_end_label) {
      free((void *)loop_label);
      free((void *)loop_end_label);
      return 0;
   }

   /* The caller already emitted the source marker for the initializer. */
   {
      LValueRef init_counter;
      if (!stmt_direct_u8_lvalue_matches_ref(ctx, init->children[1], &counter, &init_counter)) {
         error_unreachable("prevalidated register-lifetime initializer lost its lvalue");
      }
      require_lvalue_writable(&init_counter);
      emit_lvalue_semantic_use(ctx, &init_counter, "write");
      emit(&es_code, "    ldy #$%02x\n", (unsigned int)init_value);
   }

   emit_statement_source_marker(while_stmt);
   {
      LValueRef cond_state;
      if (!stmt_direct_u8_lvalue_matches_ref(ctx, cond->children[0], &state, &cond_state)) {
         error_unreachable("prevalidated register-lifetime loop condition lost its lvalue");
      }
      require_lvalue_readable(&cond_state);
      emit_lvalue_semantic_use(ctx, &cond_state, "read");
      if (!emit_load_direct_byte_lvalue_to_a(ctx, &cond_state)) {
         error_unreachable("prevalidated register-lifetime state became non-direct");
      }
   }
   emit(&es_code, "%s:\n", loop_label);
   emit(&es_code, "    cmp #$%02x\n", (unsigned int)condition_value);
   emit(&es_code, "    bcc %s\n", loop_end_label);

   emit_statement_source_marker(first);
   {
      LValueRef exact_state;
      if (!stmt_direct_u8_lvalue_matches_ref(ctx, first->children[1], &state, &exact_state)) {
         error_unreachable("prevalidated register-lifetime subtraction lost its lvalue");
      }
      require_lvalue_readable(&exact_state);
      require_lvalue_writable(&exact_state);
      emit_lvalue_semantic_use(ctx, &exact_state, "read");
      emit_lvalue_semantic_use(ctx, &exact_state, "write");
   }
   /* CMP proved A >= k, so carry is set and remains set after SBC. */
   emit(&es_code, "    sbc #$%02x\n", (unsigned int)condition_value);
   for (int i = 1; i < body->count; ++i) {
      bool increment = false;
      LValueRef exact_counter;
      emit_statement_source_marker(body->children[i]);
      if (!stmt_direct_u8_incdec_matches_ref(ctx, body->children[i], &counter,
                                            &increment, &exact_counter)) {
         error_unreachable("prevalidated register-lifetime loop counter changed shape");
      }
      require_lvalue_readable(&exact_counter);
      require_lvalue_writable(&exact_counter);
      emit_lvalue_semantic_use(ctx, &exact_counter, "read");
      emit_lvalue_semantic_use(ctx, &exact_counter, "write");
      emit(&es_code, increment ? "    iny\n" : "    dey\n");
   }
   emit(&es_code, "    bcs %s\n", loop_label);
   emit(&es_code, "%s:\n", loop_end_label);

   index = start + 2;
   if (index < list->count && list->children[index] &&
       !strcmp(list->children[index]->name, "if_stmt")) {
      ASTNode *if_stmt = list->children[index];
      ASTNode *if_cond = (ASTNode *)unwrap_expr_node(if_stmt->children[0]);
      ASTNode *if_body = if_stmt->children[1];
      long long threshold;
      bool if_matches = if_stmt->count >= 2 &&
                        (if_stmt->count < 3 || !if_stmt->children[2] || is_empty(if_stmt->children[2])) &&
                        if_cond && !strcmp(if_cond->name, ">=") && if_cond->count == 2 &&
                        stmt_direct_u8_lvalue_matches_ref(ctx, if_cond->children[0], &state, NULL) &&
                        expr_is_integer_constant_expr(if_cond->children[1], &threshold) &&
                        threshold >= 0 && threshold <= 255 &&
                        if_body && !strcmp(if_body->name, "statement_list") && if_body->count > 0;
      if (if_matches) {
         const char *if_end = next_label("u8_reglife_if_end");
         bool state_incremented = false;
         if (!if_end) error_unreachable("register-lifetime if label allocation failed");
         emit_statement_source_marker(if_stmt);
         {
            LValueRef exact_state;
            if (!stmt_direct_u8_lvalue_matches_ref(ctx, if_cond->children[0], &state,
                                                   &exact_state)) {
               error_unreachable("prevalidated register-lifetime if condition changed shape");
            }
            require_lvalue_readable(&exact_state);
            emit_lvalue_semantic_use(ctx, &exact_state, "read");
         }
         emit(&es_code, "    cmp #$%02x\n", (unsigned int)threshold);
         emit(&es_code, "    bcc %s\n", if_end);
         for (int i = 0; i < if_body->count; ++i) {
            bool increment = false;
            LValueRef exact;
            emit_statement_source_marker(if_body->children[i]);
            if (stmt_direct_u8_incdec_matches_ref(ctx, if_body->children[i], &counter,
                                                  &increment, &exact)) {
               require_lvalue_readable(&exact);
               require_lvalue_writable(&exact);
               emit_lvalue_semantic_use(ctx, &exact, "read");
               emit_lvalue_semantic_use(ctx, &exact, "write");
               emit(&es_code, increment ? "    iny\n" : "    dey\n");
               continue;
            }
            if (!state_incremented &&
                stmt_direct_u8_incdec_matches_ref(ctx, if_body->children[i], &state,
                                                  &increment, &exact) && increment) {
               require_lvalue_readable(&exact);
               require_lvalue_writable(&exact);
               emit_lvalue_semantic_use(ctx, &exact, "read");
               emit_lvalue_semantic_use(ctx, &exact, "write");
               /* No prior accepted operation changes carry, so CMP's C=1 is
                  exactly the +1 required by this discarded byte increment. */
               emit(&es_code, "    adc #$00\n");
               state_incremented = true;
               continue;
            }
            error_unreachable("prevalidated register-lifetime if body changed shape");
         }
         emit(&es_code, "%s:\n", if_end);
         free((void *)if_end);
         index++;
      }
   }

   for (;;) {
      ASTNode *stmt;
      unsigned char constant;
      LValueRef dst;
      LValueRef src;
      const char *op;
      if (index >= list->count) break;
      stmt = list->children[index];
      if (stmt_classify_live_a_constant_minus_self(ctx, stmt, &state,
                                                    &constant, &dst, &src)) {
         emit_statement_source_marker(stmt);
         require_lvalue_readable(&src);
         require_lvalue_writable(&dst);
         emit_lvalue_semantic_use(ctx, &src, "read");
         emit_lvalue_semantic_use(ctx, &dst, "write");
         /* C - A == ~A + C + 1, modulo one byte. */
         emit(&es_code, "    eor #$ff\n");
         emit(&es_code, "    clc\n");
         emit(&es_code, "    adc #$%02x\n", (unsigned int)((constant + 1u) & 0xffu));
         index++;
         continue;
      }
      if (stmt_classify_live_a_immediate_compound(ctx, stmt, &state, &dst, &op)) {
         emit_statement_source_marker(stmt);
         require_lvalue_readable(&dst);
         require_lvalue_writable(&dst);
         emit_lvalue_semantic_use(ctx, &dst, "read");
         emit_lvalue_semantic_use(ctx, &dst, "write");
         if (!stmt_emit_u8_compound_to_live_a(ctx, &dst, op, stmt->children[2])) {
            error_unreachable("prevalidated register-lifetime compound became invalid");
         }
         index++;
         continue;
      }
      break;
   }

   /* Materialize both source-language objects once before generic lowering
      resumes.  Their semantic writes were already attributed to the exact
      source statements above; these stores are only register spill code. */
   if (!emit_store_a_to_direct_byte_lvalue(ctx, &state)) {
      error_unreachable("prevalidated register-lifetime state spill became invalid");
   }
   stmt_emit_store_y_to_direct_byte(counter_symbol, counter.offset);

   free((void *)loop_label);
   free((void *)loop_end_label);
   return index - start;
}

//! @brief Recognize `if (!x) x := constant` for one ordinary direct byte.
static bool classify_direct_u8_zero_replacement_if(ASTNode *node, Context *ctx,
                                                    const LValueRef *state,
                                                    unsigned char *replacement_out,
                                                    LValueRef *condition_out,
                                                    LValueRef *destination_out,
                                                    ASTNode **assignment_out) {
   ASTNode *cond;
   ASTNode *then_stmt;
   ASTNode *value_expr;
   LValueRef cond_lv;
   LValueRef dst_lv;
   InitConstValue value = {0};
   unsigned char encoded = 0;
   const char *op;

   if (!node || !ctx || !state || strcmp(node->name, "if_stmt") || node->count < 2 ||
       (node->count > 2 && node->children[2] && !is_empty(node->children[2]))) {
      return false;
   }
   cond = (ASTNode *)unwrap_expr_node(node->children[0]);
   if (!cond || cond->count != 1 || strcmp(cond->name, "!") ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, cond->children[0], state, &cond_lv)) {
      return false;
   }

   then_stmt = single_branch_statement(node->children[1]);
   if (!then_stmt || strcmp(then_stmt->name, "assign_expr") || then_stmt->count != 3 ||
       !(op = then_stmt->children[0] ? then_stmt->children[0]->strval : NULL) ||
       strcmp(op, ":=") ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, then_stmt->children[1], state, &dst_lv)) {
      return false;
   }
   value_expr = then_stmt->children[2];
   if (!eval_constant_initializer_expr(value_expr, &value) || value.kind != INIT_CONST_INT ||
       !integer_value_fits_type(value.i, dst_lv.type) ||
       !encode_integer_initializer_value(value.i, &encoded, 1, dst_lv.type)) {
      return false;
   }

   if (replacement_out) *replacement_out = encoded;
   if (condition_out) *condition_out = cond_lv;
   if (destination_out) *destination_out = dst_lv;
   if (assignment_out) *assignment_out = then_stmt;
   return true;
}

//! @brief Lower `if (x & 1) x := (x >> 1) ^ k; else x >>= 1` via LSR carry.
//!
//! This is a general flag-preserving byte idiom: the carry produced by LSR is
//! exactly the original bit-zero condition, so re-reading and re-testing the
//! source byte is unnecessary.  It is useful for CRC/LFSR-style state machines
//! without teaching the compiler anything about a particular polynomial.
static bool compile_u8_shift_xor_carry_if(ASTNode *node, ASTNode *next_stmt, Context *ctx,
                                                LValueRef *stored_state_out,
                                                bool *consumed_next_out) {
   ASTNode *cond;
   ASTNode *cond_value = NULL;
   ASTNode *then_stmt;
   ASTNode *else_stmt;
   ASTNode *then_rhs;
   ASTNode *shift_expr = NULL;
   ASTNode *xor_const_expr = NULL;
   ASTNode *else_rhs;
   LValueRef state;
   ContextEntry entry;
   char symbol[256];
   char expr_buf[256];
   const char *formatted;
   const char *skip_xor;
   const char *zero_keep = NULL;
   const char *then_op;
   const char *else_op;
   long long bit = -1;
   long long shift = -1;
   long long xor_value = -1;
   bool sink_zero_replacement = false;
   unsigned char zero_replacement = 0;
   LValueRef zero_condition = {0};
   LValueRef zero_destination = {0};
   ASTNode *zero_assignment = NULL;

   if (consumed_next_out) *consumed_next_out = false;
   if (!node || !ctx || strcmp(node->name, "if_stmt") || node->count < 3 ||
       !node->children[2] || is_empty(node->children[2])) {
      return false;
   }
   cond = (ASTNode *)unwrap_expr_node(node->children[0]);
   if (!cond || cond->count != 2 || strcmp(cond->name, "&")) return false;
   if (expr_is_integer_constant_expr(cond->children[1], &bit) && bit == 1) {
      cond_value = cond->children[0];
   }
   else if (expr_is_integer_constant_expr(cond->children[0], &bit) && bit == 1) {
      cond_value = cond->children[1];
   }
   else {
      return false;
   }

   then_stmt = single_branch_statement(node->children[1]);
   else_stmt = single_branch_statement(node->children[2]);
   if (!then_stmt || !else_stmt || strcmp(then_stmt->name, "assign_expr") ||
       then_stmt->count != 3 || strcmp(else_stmt->name, "assign_expr") ||
       else_stmt->count != 3 ||
       !(then_op = then_stmt->children[0] ? then_stmt->children[0]->strval : NULL) ||
       strcmp(then_op, ":=") ||
       !(else_op = else_stmt->children[0] ? else_stmt->children[0]->strval : NULL)) {
      return false;
   }
   if (!stmt_same_direct_u8_lvalue(ctx, cond_value, then_stmt->children[1], &state) ||
       !stmt_same_direct_u8_lvalue(ctx, cond_value, else_stmt->children[1], NULL)) {
      return false;
   }

   then_rhs = (ASTNode *)unwrap_expr_node(then_stmt->children[2]);
   if (!then_rhs || then_rhs->count != 2 || strcmp(then_rhs->name, "^")) return false;
   if (expr_is_integer_constant_expr(then_rhs->children[1], &xor_value)) {
      shift_expr = (ASTNode *)unwrap_expr_node(then_rhs->children[0]);
      xor_const_expr = then_rhs->children[1];
   }
   else if (expr_is_integer_constant_expr(then_rhs->children[0], &xor_value)) {
      shift_expr = (ASTNode *)unwrap_expr_node(then_rhs->children[1]);
      xor_const_expr = then_rhs->children[0];
   }
   if (!shift_expr || !xor_const_expr || xor_value < 0 || xor_value > 255 ||
       shift_expr->count != 2 || strcmp(shift_expr->name, ">>") ||
       !stmt_same_direct_u8_lvalue(ctx, cond_value, shift_expr->children[0], NULL) ||
       !expr_is_integer_constant_expr(shift_expr->children[1], &shift) || shift != 1) {
      return false;
   }

   if (!strcmp(else_op, ">>=")) {
      if (!expr_is_integer_constant_expr(else_stmt->children[2], &shift) || shift != 1) {
         return false;
      }
   }
   else if (!strcmp(else_op, ":=")) {
      else_rhs = (ASTNode *)unwrap_expr_node(else_stmt->children[2]);
      if (!else_rhs || else_rhs->count != 2 || strcmp(else_rhs->name, ">>") ||
          !stmt_same_direct_u8_lvalue(ctx, cond_value, else_rhs->children[0], NULL) ||
          !expr_is_integer_constant_expr(else_rhs->children[1], &shift) || shift != 1) {
         return false;
      }
   }
   else {
      return false;
   }

   if (!state.is_global && !state.is_static && !state.is_zeropage) return false;
   entry = (ContextEntry){ .name = state.name, .type = state.type,
      .declarator = state.declarator, .is_static = state.is_static,
      .is_zeropage = state.is_zeropage, .is_global = state.is_global,
      .offset = state.offset, .size = state.size };
   if (!entry_symbol_name(ctx, &entry, symbol, sizeof(symbol))) return false;
   formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));
   sink_zero_replacement = next_stmt &&
      classify_direct_u8_zero_replacement_if(next_stmt, ctx, &state,
                                             &zero_replacement, &zero_condition,
                                             &zero_destination, &zero_assignment);
   skip_xor = next_label("u8_shift_xor_skip");
   if (sink_zero_replacement) {
      zero_keep = next_label("u8_zero_keep");
   }
   if (!skip_xor || (sink_zero_replacement && !zero_keep)) {
      free((void *)skip_xor);
      free((void *)zero_keep);
      return false;
   }

   emit_lvalue_semantic_use(ctx, &state, "read");
   emit_lvalue_semantic_use(ctx, &state, "write");
   emit_load_a_from_expr_address(formatted, state.offset);
   emit(&es_code, "    lsr\n");
   emit(&es_code, "    bcc %s\n", skip_xor);
   emit(&es_code, "    eor #$%02x\n", (unsigned int)xor_value);
   emit(&es_code, "%s:\n", skip_xor);
   if (sink_zero_replacement) {
      /* The candidate value is still in A and N/Z.  Delay the ordinary-memory
         store across the zero fallback, then write exactly once at the join. */
      emit_statement_source_marker(next_stmt);
      emit_lvalue_semantic_use(ctx, &zero_condition, "read");
      emit(&es_code, "    bne %s\n", zero_keep);
      emit_statement_source_marker(zero_assignment);
      emit_lvalue_semantic_use(ctx, &zero_destination, "write");
      emit(&es_code, "    lda #$%02x\n", (unsigned int)zero_replacement);
      emit(&es_code, "%s:\n", zero_keep);
      emit_store_a_to_expr_address(formatted, state.offset);
      if (consumed_next_out) *consumed_next_out = true;
   }
   else {
      emit_store_a_to_expr_address(formatted, state.offset);
   }
   if (stored_state_out) *stored_state_out = state;
   free((void *)skip_xor);
   free((void *)zero_keep);
   return true;
}

//! @brief Reuse the byte still in A for an immediately following masked store.
//! Only ordinary-memory source reads are elided; hardware, indexed, indirect,
//! BCD and side-effecting sources keep their normal evaluation. No fact escapes
//! this adjacent statement pair or crosses a call/opaque-assembly boundary.
static bool compile_masked_store_from_stored_u8(ASTNode *node, Context *ctx,
                                               const LValueRef *stored) {
   ASTNode *rhs;
   ASTNode *value;
   const char *op;
   long long mask;
   LValueRef dst;
   LValueRef src;
   ContextEntry entry;
   char symbol[256];
   char expr_buf[256];
   const char *formatted;

   if (!node || !ctx || !stored || stored->is_swapram ||
       strcmp(node->name, "assign_expr") || node->count != 3 ||
       !(op = node->children[0] ? node->children[0]->strval : NULL) ||
       strcmp(op, ":=")) return false;
   rhs = (ASTNode *)unwrap_expr_node(node->children[2]);
   if (!rhs || rhs->count != 2 || strcmp(rhs->name, "&")) return false;
   value = rhs->children[0];
   if (!expr_is_integer_constant_expr(rhs->children[1], &mask)) {
      value = rhs->children[1];
      if (!expr_is_integer_constant_expr(rhs->children[0], &mask)) return false;
   }
   if (mask < 0 || mask > 255 ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, value, stored, &src) ||
       !resolve_lvalue(ctx, node->children[1], &dst) || dst.is_swapram ||
       dst.size != 1 || dst.is_bitfield || dst.indirect || dst.needs_runtime_address ||
       declarator_pointer_depth(dst.declarator) != 0 ||
       type_is_signed_integer(dst.type) || type_is_bcd_integer(dst.type)) return false;

   /* Resolve the destination completely before emitting the mask. */
   if (dst.is_absolute_ref) {
      if (!dst.write_expr || !*dst.write_expr) return false;
      formatted = dst.write_expr;
   }
   else {
      if (!(dst.is_static || dst.is_zeropage || dst.is_global)) return false;
      entry = (ContextEntry){ .name = dst.name, .type = dst.type,
         .declarator = dst.declarator, .is_static = dst.is_static,
         .is_zeropage = dst.is_zeropage, .is_global = dst.is_global,
         .offset = dst.offset, .size = dst.size };
      if (!entry_symbol_name(ctx, &entry, symbol, sizeof(symbol))) return false;
      formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));
   }
   require_lvalue_writable(&dst);
   emit_statement_source_marker(node);
   emit_lvalue_semantic_use(ctx, &src, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit(&es_code, "    and #$%02x\n", (unsigned int)mask);
   emit_store_a_to_expr_address(formatted, dst.offset);
   return true;
}

//! @brief Recognize a plain stored-byte truth test, optionally masked/inverted.
static ASTNode *stored_u8_test_value(Context *ctx, ASTNode *cond,
                                      long long *mask, bool *inverted) {
   ASTNode *value = (ASTNode *)unwrap_expr_node(cond);
   *mask = -1;
   *inverted = false;
   if (value && value->count == 1 && !strcmp(value->name, "!")) {
      *inverted = true;
      value = (ASTNode *)unwrap_expr_node(value->children[0]);
   }
   if (value && value->count == 2 && !strcmp(value->name, "&")) {
      long long bits;
      if (!expr_is_integer_constant_expr(value->children[1], &bits) ||
          type_is_bcd_integer(expr_value_type(value->children[1], ctx)) ||
          bits < 0 || bits > 255) return NULL;
      *mask = bits;
      value = (ASTNode *)unwrap_expr_node(value->children[0]);
   }
   return value;
}

//! @brief Keep A/N/Z live from a plain byte assignment into its next truth test.
//! STA preserves the expression's value and flags. Absolute, indirect, aliased,
//! indexed, and packed-BCD lvalues retain their ordinary lowering.
static bool compile_direct_u8_assignment_for_stored_nz(ASTNode *node, ASTNode *next_stmt,
                                                         Context *ctx,
                                                         LValueRef *stored_out) {
   const char *op;
   ASTNode *cond;
   ASTNode *value;
   LValueRef dst;
   LValueRef cond_lv;
   ContextEntry entry;
   char symbol[256];
   char expr_buf[256];
   const char *formatted;
   long long mask;
   bool inverted;

   if (!node || !next_stmt || !ctx || strcmp(node->name, "assign_expr") ||
       node->count != 3 || !(op = node->children[0] ? node->children[0]->strval : NULL) ||
       strcmp(op, ":=") || strcmp(next_stmt->name, "if_stmt") || next_stmt->count < 2 ||
       ctx->pointer_low_range_known ||
       !resolve_lvalue(ctx, node->children[1], &dst) || !dst.name || dst.size != 1 ||
       dst.is_bitfield || dst.indirect || dst.needs_runtime_address || dst.is_absolute_ref ||
       declarator_pointer_depth(dst.declarator) != 0 || type_is_signed_integer(dst.type) ||
       type_is_bcd_integer(dst.type)) {
      return false;
   }

   cond = (ASTNode *)unwrap_expr_node(next_stmt->children[0]);
   if (!cond) return false;
   value = stored_u8_test_value(ctx, cond, &mask, &inverted);
   if (!stmt_direct_u8_lvalue_matches_ref(ctx, value, &dst, &cond_lv)) {
      return false;
   }

   entry = (ContextEntry){ .name = dst.name, .type = dst.type,
      .declarator = dst.declarator, .is_static = dst.is_static,
      .is_zeropage = dst.is_zeropage, .is_global = dst.is_global,
      .offset = dst.offset, .size = dst.size };
   if (!entry_symbol_name(ctx, &entry, symbol, sizeof(symbol))) {
      return false;
    }
    /* Finish preflight before emitting any of the assignment. */
   /* A mask normally sets fresh flags, except for the sign/negate fast path. */
   if (mask < 0 || (mask == 128 && !inverted)) {
      if (!compile_direct_u8_expr_to_a_nz(ctx, node->children[2])) return false;
   }
   else if (!compile_direct_u8_expr_to_a(ctx, node->children[2])) return false;
   formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit_store_a_to_expr_address(formatted, dst.offset);
   if (stored_out) *stored_out = dst;
   return true;
}

static bool compile_direct_u8_if_from_stored_nz(ASTNode *node, Context *ctx,
                                                 const LValueRef *stored) {
   ASTNode *cond;
   ASTNode *value;
   ASTNode *then_block;
   ASTNode *else_block;
   LValueRef cond_lv;
   const char *false_label;
   const char *end_label;
   bool inverted = false;
   long long mask;

   if (!node || !ctx || !stored || strcmp(node->name, "if_stmt") || node->count < 2 ||
       ctx->pointer_low_range_known) {
      return false;
   }

   cond = (ASTNode *)unwrap_expr_node(node->children[0]);
   if (!cond) return false;
   value = stored_u8_test_value(ctx, cond, &mask, &inverted);
   if (!stmt_direct_u8_lvalue_matches_ref(ctx, value, stored, &cond_lv)) {
      return false;
   }

   false_label = next_label("stored_u8_if_false");
   end_label = next_label("stored_u8_if_end");
   if (!false_label || !end_label) {
      free((void *)false_label);
      free((void *)end_label);
      return false;
   }

   emit_statement_source_marker(node);
   emit_lvalue_semantic_use(ctx, &cond_lv, "read");
   /* Canonical unsigned-byte absolute value. The preceding store retained A
      and N, so test the sign without destroying A or reading the object again.
      Do not forward into arbitrary bodies that could observe register state. */
   if (mask == 128 && !inverted &&
       (node->count < 3 || is_empty(node->children[2]))) {
      ASTNode *store = single_branch_statement(node->children[1]);
      ASTNode *rhs = store && store->count == 3 && !strcmp(store->name, "assign_expr") ?
         (ASTNode *)unwrap_expr_node(store->children[2]) : NULL;
      long long zero;
      if (store && store->children[0] && store->children[0]->strval &&
          !strcmp(store->children[0]->strval, ":=") && rhs && rhs->count == 2 &&
          !strcmp(rhs->name, "-") && expr_is_integer_constant_expr(rhs->children[0], &zero) &&
          zero == 0 && !type_is_bcd_integer(expr_value_type(rhs->children[0], ctx)) &&
          stmt_direct_u8_lvalue_matches_ref(ctx, store->children[1], stored, NULL) &&
          stmt_direct_u8_lvalue_matches_ref(ctx, rhs->children[1], stored, NULL)) {
         emit(&es_code, "    bpl %s\n", false_label);
         emit_statement_source_marker(store);
         emit_lvalue_semantic_use(ctx, stored, "read");
         emit_lvalue_semantic_use(ctx, stored, "write");
         emit(&es_code, "    eor #$ff\n    clc\n    adc #1\n");
         if (!emit_store_a_to_direct_byte_lvalue(ctx, stored))
            error_unreachable("prevalidated stored absolute-value destination failed");
         emit(&es_code, "%s:\n", false_label);
         free((void *)false_label);
         free((void *)end_label);
         return true;
      }
   }
   if (mask >= 0) emit(&es_code, "    and #$%02x\n", (unsigned)mask);
   emit(&es_code, inverted ? "    bne %s\n" : "    beq %s\n", false_label);

   then_block = node->children[1];
   else_block = (node->count > 2) ? node->children[2] : NULL;
   compile_statement_list(then_block, ctx);
   if (else_block && !is_empty(else_block)) {
      emit(&es_code, "    jmp %s\n", end_label);
   }
   emit(&es_code, "%s:\n", false_label);
   if (else_block && !is_empty(else_block)) {
      compile_statement_list(else_block, ctx);
      emit(&es_code, "%s:\n", end_label);
   }

   free((void *)false_label);
   free((void *)end_label);
   return true;
}

//! @brief Prove both arms of an if are byte updates of the same tracked pointer.
static bool classify_tracked_pointer_u8_conditional_update(ASTNode *stmt, Context *ctx,
                                                           const char *target_name) {
   ASTNode *then_stmt;
   ASTNode *else_stmt;

   if (!stmt || !target_name || strcmp(stmt->name, "if_stmt") || stmt->count < 3 ||
       !stmt->children[2] || is_empty(stmt->children[2])) return false;
   then_stmt = single_branch_statement(stmt->children[1]);
   else_stmt = single_branch_statement(stmt->children[2]);
   return then_stmt && else_stmt &&
      classify_tracked_pointer_u8_update(then_stmt, ctx, target_name) &&
      classify_tracked_pointer_u8_update(else_stmt, ctx, target_name);
}

static void clear_pointer_low_range_fact(Context *ctx);

//! @brief Lower a no-carry conditional byte-pointer update with one shared add/store suffix.
static bool compile_compact_pointer_u8_conditional_update(ASTNode *node, Context *ctx) {
   ASTNode *then_stmt;
   ASTNode *else_stmt;
   LValueRef dst;
   ContextEntry entry;
   char symbol[256];
   char addr_buf[256];
   const char *formatted;
   const char *false_label;
   const char *join_label;
   int then_min = 0, then_max = 255;
   int else_min = 0, else_max = 255;
   int base_min;
   int base_max;

   if (!ctx || !ctx->pointer_low_range_known || !ctx->pointer_low_range_name ||
       !classify_tracked_pointer_u8_conditional_update(node, ctx,
                                                      ctx->pointer_low_range_name)) {
      return false;
   }
   then_stmt = single_branch_statement(node->children[1]);
   else_stmt = single_branch_statement(node->children[2]);
   if (!then_stmt || !else_stmt ||
       !direct_u8_expr_range(ctx, then_stmt->children[2], &then_min, &then_max) ||
       !direct_u8_expr_range(ctx, else_stmt->children[2], &else_min, &else_max)) {
      return false;
   }
   base_min = ctx->pointer_low_range_min;
   base_max = ctx->pointer_low_range_max;
   if (base_max + then_max > 255 || base_max + else_max > 255 ||
       !resolve_lvalue(ctx, then_stmt->children[1], &dst) || dst.is_bitfield ||
       dst.indirect || dst.needs_runtime_address || dst.is_absolute_ref) {
      return false;
   }
   entry = (ContextEntry){ .name = dst.name, .type = dst.type,
      .declarator = dst.declarator, .is_static = dst.is_static,
      .is_zeropage = dst.is_zeropage, .is_global = dst.is_global,
      .offset = dst.offset, .size = dst.size };
   if (!entry_symbol_name(ctx, &entry, symbol, sizeof(symbol))) return false;
   formatted = assembler_address_expr(symbol, addr_buf, sizeof(addr_buf));
   false_label = next_label("ptr_cond_false");
   join_label = next_label("ptr_cond_value");
   if (!false_label || !join_label) {
      free((void *)false_label);
      free((void *)join_label);
      return false;
   }

   if (!compile_condition_branch_false(node->children[0], ctx, false_label) ||
       !compile_direct_u8_expr_to_a(ctx, then_stmt->children[2])) {
      free((void *)false_label);
      free((void *)join_label);
      return false;
   }
   emit(&es_code, "    jmp %s\n", join_label);
   emit(&es_code, "%s:\n", false_label);
   if (!compile_direct_u8_expr_to_a(ctx, else_stmt->children[2])) {
      free((void *)false_label);
      free((void *)join_label);
      return false;
   }
   emit(&es_code, "%s:\n", join_label);
   emit_lvalue_semantic_use(ctx, &dst, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit(&es_code, "    clc\n");
   emit(&es_code, "    adc %s + %d\n", formatted, dst.offset);
   emit(&es_code, "    sta %s + %d\n", formatted, dst.offset);
   ctx->pointer_low_range_min = base_min + (then_min < else_min ? then_min : else_min);
   ctx->pointer_low_range_max = base_max + (then_max > else_max ? then_max : else_max);
   ctx->pointer_low_range_known = true;
   free((void *)false_label);
   free((void *)join_label);
   return true;
}

typedef struct {
   const char *name;
   int mask;
   int shift;
} U8MaskedShift;

//! @brief Recognize one byte expression as a masked value shifted left by a constant.
static bool classify_u8_masked_shift(ASTNode *expr, Context *ctx, U8MaskedShift *out) {
   long long shift = 0;
   long long mask = 0xff;
   ASTNode *value;
   ASTNode *mask_expr;
   const char *name;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || !out || !direct_u8_expr_range(ctx, expr, NULL, NULL)) return false;
   if (expr->count == 2 && !strcmp(expr->name, "<<")) {
      if (!expr_is_integer_constant_expr(expr->children[1], &shift) || shift < 0 || shift > 7)
         return false;
      expr = (ASTNode *)unwrap_expr_node(expr->children[0]);
   }
   if (expr && expr->count == 2 && !strcmp(expr->name, "&")) {
      value = expr->children[0];
      mask_expr = expr->children[1];
      if (!expr_is_integer_constant_expr(mask_expr, &mask)) {
         value = expr->children[1];
         mask_expr = expr->children[0];
         if (!expr_is_integer_constant_expr(mask_expr, &mask)) return false;
      }
      if (mask < 0 || mask > 255) return false;
   }
   else {
      value = expr;
   }
   name = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(value));
   if (!name) return false;
   out->name = name;
   out->mask = (int)mask;
   out->shift = (int)shift;
   return true;
}

//! @brief Prove rhs_new is exactly twice rhs_old modulo one byte for every input value.
static bool u8_expr_is_double_mod256(ASTNode *old_expr, ASTNode *new_expr,
                                     Context *ctx, const char **name_out) {
   U8MaskedShift oldv;
   U8MaskedShift newv;

   if (!classify_u8_masked_shift(old_expr, ctx, &oldv) ||
       !classify_u8_masked_shift(new_expr, ctx, &newv) ||
       strcmp(oldv.name, newv.name)) return false;
   for (int x = 0; x < 256; x++) {
      unsigned int a = ((unsigned int)(x & oldv.mask) << oldv.shift) & 0xffu;
      unsigned int b = ((unsigned int)(x & newv.mask) << newv.shift) & 0xffu;
      if (b != ((a << 1) & 0xffu)) return false;
   }
   if (name_out) *name_out = oldv.name;
   return true;
}

//! @brief Compare simple expression trees used as duplicated selector conditions.
static bool simple_expr_same(ASTNode *a, ASTNode *b) {
   long long av, bv;
   const char *an;
   const char *bn;

   a = (ASTNode *)unwrap_expr_node(a);
   b = (ASTNode *)unwrap_expr_node(b);
   if (!a || !b) return a == b;
   an = expr_bare_identifier_name(a);
   bn = expr_bare_identifier_name(b);
   if (an || bn) return an && bn && !strcmp(an, bn);
   if (expr_is_integer_constant_expr(a, &av) && expr_is_integer_constant_expr(b, &bv))
      return av == bv;
   if (strcmp(a->name, b->name) || a->count != b->count) return false;
   for (int i = 0; i < a->count; i++) {
      if (!simple_expr_same(a->children[i], b->children[i])) return false;
   }
   return true;
}

//! @brief Prove two pointer-update statements compute byte offsets related by x2 modulo 256.
static bool pointer_update_is_double(ASTNode *old_stmt, ASTNode *new_stmt, Context *ctx,
                                     const char *target_name, const char **value_name_out) {
   old_stmt = single_branch_statement(old_stmt);
   new_stmt = single_branch_statement(new_stmt);
   if (!old_stmt || !new_stmt ||
       !classify_tracked_pointer_u8_update(old_stmt, ctx, target_name) ||
       !classify_tracked_pointer_u8_update(new_stmt, ctx, target_name)) return false;
   return u8_expr_is_double_mod256(old_stmt->children[2], new_stmt->children[2],
                                  ctx, value_name_out);
}

//! @brief Prove duplicated conditional pointer updates also double every selected offset.
static bool pointer_conditional_update_is_double(ASTNode *old_stmt, ASTNode *new_stmt,
                                                 Context *ctx, const char *target_name,
                                                 const char **value_name_out) {
   ASTNode *old_then;
   ASTNode *old_else;
   ASTNode *new_then;
   ASTNode *new_else;
   const char *then_name = NULL;
   const char *else_name = NULL;

   if (!old_stmt || !new_stmt || strcmp(old_stmt->name, "if_stmt") ||
       strcmp(new_stmt->name, "if_stmt") || old_stmt->count < 3 || new_stmt->count < 3 ||
       !simple_expr_same(old_stmt->children[0], new_stmt->children[0])) return false;
   old_then = single_branch_statement(old_stmt->children[1]);
   old_else = single_branch_statement(old_stmt->children[2]);
   new_then = single_branch_statement(new_stmt->children[1]);
   new_else = single_branch_statement(new_stmt->children[2]);
   if (!pointer_update_is_double(old_then, new_then, ctx, target_name, &then_name) ||
       !pointer_update_is_double(old_else, new_else, ctx, target_name, &else_name) ||
       !then_name || !else_name || strcmp(then_name, else_name)) return false;
   if (value_name_out) *value_name_out = then_name;
   return true;
}

//! @brief Conservatively reject loops that can alter values reused after the loop.
static bool ast_may_modify_reused_pointer_inputs(ASTNode *node, Context *ctx,
                                                 const char *pointer_name,
                                                 const char *value0,
                                                 const char *value1) {
   if (!node) return false;
   if (!strcmp(node->name, "asm_stmt") || !strcmp(node->name, "()")) return true;
   if (!strcmp(node->name, "assign_expr") && node->count >= 2) {
      LValueRef lv;
      if (resolve_lvalue(ctx, node->children[1], &lv) && lv.name &&
          (!strcmp(lv.name, pointer_name) || (value0 && !strcmp(lv.name, value0)) ||
           (value1 && !strcmp(lv.name, value1)))) return true;
   }
   if ((node->count == 1) && (!strcmp(node->name, "++") || !strcmp(node->name, "--"))) {
      LValueRef lv;
      if (resolve_lvalue(ctx, node->children[0], &lv) && lv.name &&
          (!strcmp(lv.name, pointer_name) || (value0 && !strcmp(lv.name, value0)) ||
           (value1 && !strcmp(lv.name, value1)))) return true;
   }
   for (int i = 0; i < node->count; i++) {
      if (ast_may_modify_reused_pointer_inputs(node->children[i], ctx, pointer_name,
                                               value0, value1)) return true;
   }
   return false;
}

//! @brief Reuse a packed page-pointer low byte when the next offsets are its proven double.
static bool compile_doubled_page_pointer_reuse(ASTNode *list, int index, Context *ctx,
                                               int *skip_out) {
   const char *old_target = NULL;
   const char *new_target = NULL;
   const char *value0 = NULL;
   const char *value1 = NULL;
   ASTNode *loop;
   LValueRef dst;
   ContextEntry entry;
   char symbol[256];
   char addr_buf[256];
   const char *formatted;

   if (!list || !ctx || index < 4 || index + 2 >= list->count ||
       !classify_page_pointer_selector(list->children[index - 4], ctx, &old_target) ||
       !classify_page_pointer_selector(list->children[index], ctx, &new_target) ||
       !old_target || !new_target || strcmp(old_target, new_target) ||
       !pointer_update_is_double(list->children[index - 3], list->children[index + 1],
                                 ctx, new_target, &value0)) return false;
   if (!pointer_update_is_double(list->children[index - 2], list->children[index + 2],
                                 ctx, new_target, &value1) &&
       !pointer_conditional_update_is_double(list->children[index - 2],
                                             list->children[index + 2], ctx,
                                             new_target, &value1)) return false;
   loop = list->children[index - 1];
   if (!loop || strcmp(loop->name, "for_stmt") ||
       ast_may_modify_reused_pointer_inputs(loop, ctx, new_target, value0, value1)) return false;

   {
      ASTNode *update = single_branch_statement(list->children[index + 1]);
      if (!update || !resolve_lvalue(ctx, update->children[1], &dst)) return false;
   }
   entry = (ContextEntry){ .name = dst.name, .type = dst.type,
      .declarator = dst.declarator, .is_static = dst.is_static,
      .is_zeropage = dst.is_zeropage, .is_global = dst.is_global,
      .offset = dst.offset, .size = dst.size };
   if (!entry_symbol_name(ctx, &entry, symbol, sizeof(symbol))) return false;
   formatted = assembler_address_expr(symbol, addr_buf, sizeof(addr_buf));
   emit_lvalue_semantic_use(ctx, &dst, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit(&es_code, "    asl %s + %d\n", formatted, dst.offset);
   if (!compile_compact_page_pointer_selector(list->children[index], ctx, new_target)) return false;
   clear_pointer_low_range_fact(ctx);
   if (skip_out) *skip_out = 2;
   return true;
}

//! @brief Drop the narrow page-pointer low-byte fact at a non-straight-line boundary.
static void clear_pointer_low_range_fact(Context *ctx) {
   if (!ctx) return;
   ctx->pointer_low_range_name = NULL;
   ctx->pointer_low_range_min = 0;
   ctx->pointer_low_range_max = 0;
   ctx->pointer_low_range_known = false;
}

//! @brief Resolve a condition made constant by single-callsite value binding.
static bool optimizer_bound_condition_truth(ASTNode *expr, Context *ctx, bool *truth_out) {
   InitConstValue value = {0};

   if (!expr || !truth_out) return false;
   if (!optimizer_eval_context_constant_expr(expr, ctx, &value) ||
       value.kind != INIT_CONST_INT) return false;
   *truth_out = value.i != 0;
   return true;
}

//! @brief Return the single goto of a non-folded if without an else arm.
static ASTNode *conditional_goto_arm(ASTNode *node, Context *ctx) {
   ASTNode *jump;
   bool truth;
   if (!node || strcmp(node->name, "if_stmt") || node->count < 2 ||
       (node->count > 2 && !is_empty(node->children[2])) ||
       optimizer_bound_condition_truth(node->children[0], ctx, &truth) ||
       !(jump = single_branch_statement(node->children[1])) ||
       strcmp(jump->name, "goto_stmt") || jump->count != 1 ||
       !jump->children[0] || !jump->children[0]->strval) return NULL;
   return jump;
}

//! @brief Prove one if has only a goto arm and a bounded direct-byte test.
static ASTNode *direct_byte_guard_goto(ASTNode *node, Context *ctx) {
   ASTNode *jump = conditional_goto_arm(node, ctx);
   return jump && compile_direct_u8_goto_test(ctx, node->children[0], NULL) ? jump : NULL;
}

//! @brief Format the same user-label namespace as ordinary goto/label lowering.
static void guard_goto_target(ASTNode *jump, Context *ctx, char *label, size_t size) {
   char base[384];
   snprintf(base, sizeof(base), "user_%s", jump->children[0]->strval);
   format_context_local_label(ctx, base, label, size);
}

//! @brief Admit a directly stored two-byte global pointer, excluding views and refs.
static bool plain_global_pointer_lvalue(Context *ctx, const char *name, const LValueRef *lv,
                                        char *symbol, size_t size) {
   if (!(name && ctx &&
       lv->is_global && lv->name && !strcmp(name, lv->name) &&
      lv->size == 2 && !lv->offset && !lv->is_absolute_ref && !lv->is_ref && !lv->is_swapram &&
      !lv->is_bitfield && !lv->is_address_view && !lv->indirect && !lv->needs_runtime_address &&
      declarator_pointer_depth(lv->declarator) == 1 && !declarator_array_count(lv->declarator))) return false;
   ContextEntry entry = { .name = lv->name, .type = lv->type, .declarator = lv->declarator,
      .is_global = lv->is_global, .is_static = lv->is_static, .is_zeropage = lv->is_zeropage, .size = lv->size };
   return entry_symbol_name(ctx, &entry, symbol, size);
}

static bool plain_global_pointer_storage(Context *ctx, ASTNode *expr, const char *name, LValueRef *lv,
                                         char *symbol, size_t size) {
   return name && ctx && resolve_lvalue(ctx, expr, lv) &&
      plain_global_pointer_lvalue(ctx, name, lv, symbol, size);
}

//! @brief Test the stored pointer value, not the pointee. OR its bytes without a spill.
static bool compile_pointer_truth_goto(ASTNode *node, Context *ctx) {
   ASTNode *jump = conditional_goto_arm(node, ctx);
   ASTNode *expr;
   LValueRef lv;
   char symbol[256], buffer[256], target[512];
   if (!jump) return false;
   expr = (ASTNode *)unwrap_expr_node(node->children[0]);
   bool negated = expr && expr->count == 1 && !strcmp(expr->name, "!");
   if (negated) expr = (ASTNode *)unwrap_expr_node(expr->children[0]);
   if (!expr || classify_incdec_lvalue_expr(expr, NULL, NULL) ||
       !plain_global_pointer_storage(ctx, expr, expr_bare_identifier_name(expr), &lv, symbol, sizeof(symbol))) return false;
   require_lvalue_readable(&lv);
   emit_lvalue_semantic_use(ctx, &lv, "read");
   guard_goto_target(jump, ctx, target, sizeof(target));
   const char *address = assembler_address_expr(symbol, buffer, sizeof(buffer));
   emit(&es_code, "    lda %s\n    ora %s + 1\n    %s %s\n", address, address, negated ? "beq" : "bne", target);
   return true;
}

//! @brief Classify an immediate X/Y load that leaves A and ordinary RAM untouched.
static bool immediate_index_register_load(ASTNode *stmt, const char **reg,
                                           long long *value) {
   ASTNode *src;
   const char *name;
   if (!stmt || strcmp(stmt->name, "dra_assign") || stmt->count != 2 ||
       !stmt->children[0] || stmt->children[0]->kind != AST_DRA ||
       !(name = stmt->children[0]->strval) ||
       (strcmp(name, "$X") && strcmp(name, "$Y")) ||
       !(src = (ASTNode *)unwrap_expr_node(stmt->children[1])) || src->kind != AST_INTEGER ||
       !expr_is_integer_constant_expr(src, value) || *value < 0 || *value > 255) return false;
   *reg = name;
   return true;
}

//! @brief Reuse a byte truth-test's A across an X/Y-only load and nested mask test.
//! No call, alias write, label or hardware/ref read may intervene. The two arms
//! remain explicit DRA loads; this is AST lowering, not a mixed-asm peephole.
static bool compile_index_register_mask_select(ASTNode *node, Context *ctx) {
   ASTNode *body, *nested, *mask, *last, *test;
   LValueRef src;
   const char *reg, *last_reg, *ready;
   long long initial, final, bits;
   if (!ctx || !node || strcmp(node->name, "if_stmt") || node->count < 2 ||
       (node->count > 2 && !is_empty(node->children[2])) ||
       !(body = node->children[1]) || strcmp(body->name, "statement_list") ||
       body->count != 2 || !immediate_index_register_load(body->children[0], &reg, &initial) ||
       (ctx->register_x_active && !strcmp(reg, "$X")) ||
       !(nested = body->children[1]) || strcmp(nested->name, "if_stmt") || nested->count < 2 ||
       (nested->count > 2 && !is_empty(nested->children[2])) ||
       !(last = single_branch_statement(nested->children[1])) ||
       !immediate_index_register_load(last, &last_reg, &final) || strcmp(reg, last_reg) ||
       !(mask = (ASTNode *)unwrap_expr_node(nested->children[0])) ||
       strcmp(mask->name, "&") || mask->count != 2 ||
       !expr_is_integer_constant_expr(mask->children[1], &bits) || bits < 0 || bits > 255 ||
       type_is_bcd_integer(expr_value_type(mask->children[1], ctx)) ||
       !(test = (ASTNode *)unwrap_expr_node(node->children[0])) ||
       !resolve_ref_argument_lvalue(ctx, test, &src) ||
       src.is_ref || src.is_swapram || src.is_address_view || src.pointer_expr ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, test, &src, NULL) ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, mask->children[0], &src, NULL)) return false;
   ready = next_label("register_mask_ready");
   if (!ready) return false;
   if (!compile_direct_u8_expr_to_a(ctx, node->children[0])) {
      free((void *)ready);
      return false;
   }
   emit(&es_code, "    beq %s\n", ready);
   emit_statement_source_marker(body->children[0]);
   emit(&es_code, "%s\n    %s #$%02x\n%s\n", EMIT_DRA_BEGIN_MARKER,
        !strcmp(reg, "$X") ? "ldx" : "ldy", (unsigned)initial, EMIT_DRA_END_MARKER);
   emit_statement_source_marker(nested);
   emit_lvalue_semantic_use(ctx, &src, "read");
   emit(&es_code, "    and #$%02x\n    beq %s\n", (unsigned)bits, ready);
   emit_statement_source_marker(last);
   emit(&es_code, "%s\n    %s #$%02x\n%s\n%s:\n", EMIT_DRA_BEGIN_MARKER,
        !strcmp(reg, "$X") ? "ldx" : "ldy", (unsigned)final, EMIT_DRA_END_MARKER, ready);
   free((void *)ready);
   return true;
}

//! @brief Lower if stmt from AST/semantic state into generated assembly or linker-visible metadata.
//! @brief Return the logical inverse of a comparison operator.
static const char *negate_compare_operator(const char *op) {
   if (!op) return NULL;
   if (!strcmp(op, "==")) return "!=";
   if (!strcmp(op, "!=")) return "==";
   if (!strcmp(op, "<")) return ">=";
   if (!strcmp(op, ">=")) return "<";
   if (!strcmp(op, "<=")) return ">";
   if (!strcmp(op, ">")) return "<=";
   return NULL;
}

//! @brief Find a single void call followed by an explicit return from an if arm.
static ASTNode *conditional_tail_call_expr(ASTNode *block) {
   ASTNode *call, *last;
   if (!block || is_empty(block) || strcmp(block->name, "statement_list")) return NULL;
   if (block->count != 2) return NULL;
   call = block->children[0];
   last = block->children[1];
   if (!last || strcmp(last->name, "return_stmt") ||
       (last->count && !is_empty(last->children[0]))) return NULL;
   return call ? (ASTNode *)unwrap_expr_node(call) : NULL;
}

//! @brief Whether a single shared BIT flag pair guards an early tail transfer.
//! This branch pair already shares one memory read; branching the second flag
//! directly to the callee avoids rebuilding a local transfer around the pair.
static bool shared_bit_guard_tail_test(Context *ctx, ASTNode *cond, const char *label) {
   cond = (ASTNode *)unwrap_expr_node(cond);
   if (!cond || cond->count != 2 || strcmp(cond->name, "&&")) return false;
   return compile_shared_bit_nv_guard_test(ctx, cond, label);
}

static void compile_if_stmt(ASTNode *node, Context *ctx) {
   ASTNode *bound_cond = node && node->count > 0 ? node->children[0] : NULL;
   bool bound_truth = false;

   if (optimizer_bound_condition_truth(bound_cond, ctx, &bound_truth)) {
      ASTNode *selected = bound_truth
         ? (node->count > 1 ? node->children[1] : NULL)
         : (node->count > 2 ? node->children[2] : NULL);
      if (selected && !is_empty(selected)) {
         compile_statement_list(selected, ctx);
      }
      return;
   }
   if (node && node->count > 1 &&
       (node->count == 2 || !node->children[2] || is_empty(node->children[2]))) {
      ASTNode *single = single_branch_statement(node->children[1]);
      /* This shortcut only knows the innermost loop. Let the ordinary
       * statement lowering resolve named exits (and diagnose unknown names). */
      if (single && (!strcmp(single->name, "break_stmt") ||
                     !strcmp(single->name, "continue_stmt")) &&
          (single->count == 0 || !single->children[0] || is_empty(single->children[0]))) {
         const char *target = !strcmp(single->name, "break_stmt")
            ? current_break_label() : current_continue_label();
         if (target && compile_condition_branch_true(node->children[0], ctx, target))
            return;
      }
      ASTNode *tail_call = conditional_tail_call_expr(node->children[1]);
      char target[512];
      if (tail_call &&
          shared_bit_guard_tail_test(ctx, node->children[0], NULL) &&
          compile_void_tail_branch_target(tail_call, ctx, target, sizeof(target)) &&
          shared_bit_guard_tail_test(ctx, node->children[0], target))
         return;
      if (tail_call &&
          compile_direct_u8_guard_test(ctx, node->children[0], NULL, false) &&
          compile_void_tail_branch_target(tail_call, ctx, target, sizeof(target))) {
         const char *skip = next_label("tail_guard_skip");
         if (!skip) error_unreachable("unable to allocate tail guard label");
         if (!compile_direct_u8_guard_test(ctx, node->children[0], skip, false))
            error_unreachable("prevalidated tail guard changed shape");
         emit(&es_code, "    jmp %s\n", target);
         emit(&es_code, "%s:\n", skip);
         free((void *)skip);
         return;
      }
   }
   ASTNode *guard_jump = direct_byte_guard_goto(node, ctx);
   if (guard_jump) {
      char target[512];
      guard_goto_target(guard_jump, ctx, target, sizeof(target));
      if (!compile_direct_u8_goto_test(ctx, node->children[0], target))
         error_unreachable("prevalidated goto guard changed shape");
      return;
   }
   if (compile_index_register_mask_select(node, ctx)) return;
   if (compile_pointer_truth_goto(node, ctx)) return;
   if (compile_compact_pointer_u8_conditional_update(node, ctx)) return;

   if (node && node->count == 2) {
      ASTNode *then_stmt = single_branch_statement(node->children[1]);
      ASTNode *cond = (ASTNode *) unwrap_expr_node(node->children[0]);
      if (then_stmt && !strcmp(then_stmt->name, "goto_stmt") && then_stmt->count > 0 &&
          then_stmt->children[0] && cond) {
         char target[512];
         guard_goto_target(then_stmt, ctx, target, sizeof(target));
         if (compile_condition_branch_true(cond, ctx, target)) return;
         const char *negated = negate_compare_operator(cond->name);
         if (cond->count == 2 && negated) {
            const char *original = cond->name;
            bool lowered;
            cond->name = negated;
            lowered = compile_condition_branch_false(cond, ctx, target);
            cond->name = original;
            if (lowered) return;
         }
      }
   }

   if (node && node->count > 2 && node->children[2] && !is_empty(node->children[2])) {
       ASTNode *then_stmt = single_branch_statement(node->children[1]);
       ASTNode *else_stmt = single_branch_statement(node->children[2]);
       if (then_stmt && else_stmt &&
           !strcmp(then_stmt->name, "goto_stmt") && then_stmt->count == 1 &&
           !strcmp(else_stmt->name, "goto_stmt") && else_stmt->count == 1 &&
           then_stmt->children[0]->strval && else_stmt->children[0]->strval) {
          char yes[512], no[512];
          guard_goto_target(then_stmt, ctx, yes, sizeof(yes));
          guard_goto_target(else_stmt, ctx, no, sizeof(no));
          if (compile_direct_u8_if_else_gotos(ctx, node->children[0], yes, no)) {
             clear_pointer_low_range_fact(ctx);
             return;
          }
       }
       if (then_stmt && else_stmt &&
          compile_direct_u8_array_incdec_conditional(ctx, node->children[0],
                                                     then_stmt, else_stmt)) {
         return;
      }
   }

   const char *false_label = next_label("if_false");
   const char *end_label = next_label("if_end");
   ASTNode *cond = node->children[0];
   ASTNode *then_block = node->children[1];
   ASTNode *else_block = (node->count > 2) ? node->children[2] : NULL;
   const char *tracked_pointer = NULL;
   int base_min = 0;
   int base_max = 0;
   bool merge_pointer_range = false;

   if (ctx && ctx->pointer_low_range_known && ctx->pointer_low_range_name &&
       else_block && !is_empty(else_block) &&
       classify_tracked_pointer_u8_conditional_update(node, ctx,
                                                      ctx->pointer_low_range_name)) {
      tracked_pointer = ctx->pointer_low_range_name;
      base_min = ctx->pointer_low_range_min;
      base_max = ctx->pointer_low_range_max;
      merge_pointer_range = true;
   }

   bool copied = !merge_pointer_range && then_block &&
      !strcmp(then_block->name, "statement_list") && then_block->count > 0 &&
      compile_direct_u8_compare_chain_copy(ctx, cond, then_block->children[0], false_label);
   if (!copied && !compile_condition_branch_false(cond, ctx, false_label)) {
      error_user("[%s:%d.%d] invalid if condition", node->file, node->line, node->column);
      free((void *) false_label);
      free((void *) end_label);
      return;
   }

   if (copied) {
      ASTNode *rest = malloc(sizeof(*rest) + then_block->count * sizeof(rest->children[0]));
      if (!rest) error_unreachable("out of memory");
      *rest = *then_block;
      rest->count--;
      memcpy(rest->children, then_block->children + 1,
             rest->count * sizeof(rest->children[0]));
      compile_statement_list(rest, ctx);
      free(rest);
   }
   else compile_statement_list(then_block, ctx);
   int then_min = 0;
   int then_max = 0;
   if (merge_pointer_range && ctx->pointer_low_range_known && ctx->pointer_low_range_name &&
       !strcmp(ctx->pointer_low_range_name, tracked_pointer)) {
      then_min = ctx->pointer_low_range_min;
      then_max = ctx->pointer_low_range_max;
   }
   else {
      merge_pointer_range = false;
   }
   if (else_block && !is_empty(else_block)) {
      emit(&es_code, "    jmp %s\n", end_label);
   }
   emit(&es_code, "%s:\n", false_label);
   if (else_block && !is_empty(else_block)) {
      if (merge_pointer_range) {
         ctx->pointer_low_range_name = tracked_pointer;
         ctx->pointer_low_range_min = base_min;
         ctx->pointer_low_range_max = base_max;
         ctx->pointer_low_range_known = true;
      }
      compile_statement_list(else_block, ctx);
      if (merge_pointer_range && ctx->pointer_low_range_known && ctx->pointer_low_range_name &&
          !strcmp(ctx->pointer_low_range_name, tracked_pointer)) {
         int else_min = ctx->pointer_low_range_min;
         int else_max = ctx->pointer_low_range_max;
         ctx->pointer_low_range_min = then_min < else_min ? then_min : else_min;
         ctx->pointer_low_range_max = then_max > else_max ? then_max : else_max;
      }
      else if (merge_pointer_range) {
         clear_pointer_low_range_fact(ctx);
      }
      emit(&es_code, "%s:\n", end_label);
   }
   free((void *) false_label);
   free((void *) end_label);
}

static void compile_statement_list_range(ASTNode *node, Context *ctx, int start_index);

//! @brief Fuse a direct-byte `while (x >= k) { x -= k; ... }` compare/subtract pair.
//!
//! CMP already leaves A holding x and carry set on the loop-entering path.  For
//! ordinary direct unsigned-byte storage, reloading x and issuing SEC before the
//! immediately following subtraction is redundant.  Keep this deliberately
//! narrow: the subtraction must be the first body statement, target the exact
//! condition byte, and use the exact same nonzero byte constant.
static bool compile_u8_while_ge_subtract_first(ASTNode *cond, ASTNode *body,
                                                Context *ctx,
                                                const char *end_label) {
   ASTNode *cmp = (ASTNode *)unwrap_expr_node(cond);
   ASTNode *first;
   ASTNode *op_node;
   LValueRef state;
   LValueRef update_state;
   char state_symbol[256];
   long long condition_value;
   long long update_value;

   if (!cmp || strcmp(cmp->name, ">=") || cmp->count != 2 ||
       !body || strcmp(body->name, "statement_list") || body->count < 1 ||
       !expr_is_integer_constant_expr(cmp->children[1], &condition_value) ||
       condition_value <= 0 || condition_value > 255 ||
       !stmt_direct_u8_scalar_symbol(ctx, cmp->children[0], &state,
                                    state_symbol, sizeof(state_symbol)) ||
       state.object_is_const) {
      return false;
   }

   first = body->children[0];
   if (!first || strcmp(first->name, "assign_expr") || first->count != 3 ||
       !(op_node = first->children[0]) || !op_node->strval ||
       strcmp(op_node->strval, "-=") ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, first->children[1], &state,
                                         &update_state) ||
       !expr_is_integer_constant_expr(first->children[2], &update_value) ||
       update_value != condition_value) {
      return false;
   }

   require_lvalue_readable(&state);
   require_lvalue_writable(&update_state);
   emit_lvalue_semantic_use(ctx, &state, "read");
   if (!emit_load_direct_byte_lvalue_to_a(ctx, &state)) return false;
   emit(&es_code, "    cmp #$%02x\n", (unsigned int)condition_value);
   emit(&es_code, "    bcc %s\n", end_label);

   emit_statement_source_marker(first);
   emit_lvalue_semantic_use(ctx, &update_state, "read");
   emit_lvalue_semantic_use(ctx, &update_state, "write");
   /* CMP proved A >= k, so carry is already set here. */
   emit(&es_code, "    sbc #$%02x\n", (unsigned int)condition_value);
   if (!emit_store_a_to_direct_byte_lvalue(ctx, &update_state)) {
      error_unreachable("prevalidated direct byte while/subtract target became invalid");
   }

   if (body->count > 1) {
      compile_statement_list_range(body, ctx, 1);
   }
   return true;
}

//! @brief Lower while stmt from AST/semantic state into generated assembly or linker-visible metadata.
static void compile_while_stmt(ASTNode *node, Context *ctx) {
   const char *named_loop = pending_loop_label_name;
   ASTNode *cond = node->children[0];
   ASTNode *body = node->children[1];
   bool bound_truth = false;
   bool bound_condition = optimizer_bound_condition_truth(cond, ctx, &bound_truth);
   const char *start_label;
   const char *end_label;

   pending_loop_label_name = NULL;

   /* A readonly single-callsite binding can make an entire loop unreachable.
      Conversely, a proven-true condition needs no generated condition test. */
   if (bound_condition && !bound_truth) return;

   start_label = next_label("while_start");
   end_label = next_label("while_end");
   if (!start_label || !end_label) {
      free((void *) start_label);
      free((void *) end_label);
      warning("[%s:%d.%d] while label generation failed", node->file, node->line, node->column);
      return;
   }

   push_loop_labels(end_label, start_label);
   if (named_loop) {
      push_named_loop_labels(named_loop, end_label, start_label);
   }
   emit(&es_code, "%s:\n", start_label);
   bool fused_u8_ge_subtract = false;
   if (!bound_condition) {
      fused_u8_ge_subtract = compile_u8_while_ge_subtract_first(cond, body, ctx, end_label);
      if (!fused_u8_ge_subtract && !compile_condition_branch_false(cond, ctx, end_label)) {
         error_user("[%s:%d.%d] invalid while condition", node->file, node->line, node->column);
         pop_loop_labels();
         if (named_loop) {
            pop_named_loop_labels();
         }
         free((void *) start_label);
         free((void *) end_label);
         return;
      }
   }
   if (!fused_u8_ge_subtract) {
      compile_statement_list(body, ctx);
   }
   emit(&es_code, "    jmp %s\n", start_label);
   emit(&es_code, "%s:\n", end_label);
   pop_loop_labels();
   if (named_loop) {
      pop_named_loop_labels();
   }
   free((void *) start_label);
   free((void *) end_label);
}

//! @brief Read one unsigned-byte compile-time integer for counted-loop recognition.
static bool counted_loop_u8_constant(ASTNode *expr, int *out) {
   InitConstValue value = {0};
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || !eval_constant_initializer_expr(expr, &value) ||
       value.kind != INIT_CONST_INT || value.i < 0 || value.i > 255) {
      return false;
   }
   if (out) *out = (int)value.i;
   return true;
}

//! @brief Return whether one byte array element is addressed by the counted-loop X index.
static bool counted_loop_x_direct_array_operand(ASTNode *expr, Context *ctx,
                                                const char *counter) {
   ASTNode *u = (ASTNode *)unwrap_expr_node(expr);
   ASTNode *suffix;
   ASTNode *index;
   LValueRef lv;
   const char *name;

   if (!u || strcmp(u->name, "lvalue") || u->count < 2 ||
       !(suffix = u->children[1]) || strcmp(suffix->name, "[") || suffix->count < 2 ||
       !is_empty(suffix->children[0])) {
      return false;
   }
   index = (ASTNode *)unwrap_expr_node(suffix->children[1]);
   name = expr_bare_identifier_name(index);
   if (!name || !counter || strcmp(name, counter) ||
       !resolve_ref_argument_lvalue(ctx, u, &lv) || lv.size != 1 || lv.is_bitfield ||
       lv.is_absolute_ref || lv.is_ref || lv.is_swapram ||
       type_is_signed_integer(lv.type) || type_is_bcd_integer(lv.type) ||
       declarator_array_count(lv.base_declarator) <= 0 ||
       declarator_first_element_size(lv.base_type, lv.base_declarator) != 1 ||
       (!lv.is_global && !lv.is_static && !lv.is_zeropage)) {
      return false;
   }
   return true;
}

//! @brief Prove one byte expression preserves X; shifts require direct lowering.
static bool counted_loop_x_safe_byte_expr(ASTNode *expr, Context *ctx, const char *counter,
                                         bool allow_inline_shift) {
   const ASTNode *type;
   const ASTNode *decl;
   int constant;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr) return false;
   if (counter) {
      const char *name = expr_bare_identifier_name(expr);
      if (name && !strcmp(name, counter)) return true;
   }
   if (counted_loop_u8_constant(expr, &constant)) return true;
   if (expr_is_ternary_node(expr)) {
      /* Byte selection now joins in A. Its condition and both arms must keep
         the live X index intact; the selector disables X comparisons here. */
       return counted_loop_x_safe_byte_expr(expr_ternary_test(expr), ctx, counter, allow_inline_shift) &&
              counted_loop_x_safe_byte_expr(expr_ternary_true(expr), ctx, counter, allow_inline_shift) &&
              counted_loop_x_safe_byte_expr(expr_ternary_false(expr), ctx, counter, allow_inline_shift);
   }
   type = expr_value_type(expr, ctx);
   decl = expr_value_declarator(expr, ctx);
   if (!type || type_size_from_node(type) != 1 || type_is_signed_integer(type) ||
       type_is_bcd_integer(type) || (decl && declarator_pointer_depth(decl) > 0)) {
      return false;
   }
   if (!strcmp(expr->name, "lvalue")) {
      /* Scalar byte loads and one-dimensional byte array/pointer subscripts are
         exactly the direct forms used by the register-backed loop. */
      if (expr->count < 2 || is_empty(expr->children[1])) return true;
      if (strcmp(expr->children[1]->name, "[") || expr->children[1]->count < 2)
         return false;
       return counted_loop_x_safe_byte_expr(expr->children[1]->children[1], ctx, counter, allow_inline_shift);
   }
   if (expr->count == 2 && (!strcmp(expr->name, "&") || !strcmp(expr->name, "|") ||
                            !strcmp(expr->name, "^") || !strcmp(expr->name, "+") ||
                            !strcmp(expr->name, "-"))) {
      int left_constant;
      int right_constant;
      bool lc = counted_loop_u8_constant(expr->children[0], &left_constant);
      bool rc = counted_loop_u8_constant(expr->children[1], &right_constant);
       if (rc) return counted_loop_x_safe_byte_expr(expr->children[0], ctx, counter, allow_inline_shift);
       if (lc && strcmp(expr->name, "-"))
          return counted_loop_x_safe_byte_expr(expr->children[1], ctx, counter, allow_inline_shift);
      /* A direct byte array element indexed by the live loop counter is a real
         6502 ALU memory operand (foo,X).  Permit a second safe byte expression
         to remain in A around that operand instead of forcing the loop index
         back into RAM. */
      if (counted_loop_x_direct_array_operand(expr->children[1], ctx, counter) &&
           counted_loop_x_safe_byte_expr(expr->children[0], ctx, counter, allow_inline_shift)) {
         return true;
      }
      if (strcmp(expr->name, "-") &&
          counted_loop_x_direct_array_operand(expr->children[0], ctx, counter) &&
           counted_loop_x_safe_byte_expr(expr->children[1], ctx, counter, allow_inline_shift)) {
         return true;
      }
      return false;
   }
   if (expr->count == 1 && !strcmp(expr->name, "!")) {
       return counted_loop_x_safe_byte_expr(expr->children[0], ctx, counter, allow_inline_shift);
   }
   if (expr->count == 2 && (!strcmp(expr->name, "&&") || !strcmp(expr->name, "||"))) {
       return counted_loop_x_safe_byte_expr(expr->children[0], ctx, counter, allow_inline_shift) &&
              counted_loop_x_safe_byte_expr(expr->children[1], ctx, counter, allow_inline_shift);
   }
   if (expr->count == 2 && (!strcmp(expr->name, "==") || !strcmp(expr->name, "!=") ||
                            !strcmp(expr->name, "<") || !strcmp(expr->name, ">") ||
                            !strcmp(expr->name, "<=") || !strcmp(expr->name, ">=")) &&
       counted_loop_u8_constant(expr->children[1], &constant)) {
      /* Direct unsigned-byte comparisons against an immediate use only A/P;
         an array[counter] lhs continues to use the live X index. */
       return counted_loop_x_safe_byte_expr(expr->children[0], ctx, counter, allow_inline_shift);
   }
   if (expr->count == 2 && (!strcmp(expr->name, "<<") || !strcmp(expr->name, ">>")) &&
       counted_loop_u8_constant(expr->children[1], &constant) && constant < 8) {
       return allow_inline_shift &&
              counted_loop_x_safe_byte_expr(expr->children[0], ctx, counter, true);
   }
   return false;
}

//! @brief Verify one assignment target preserves an X-backed counted-loop index.
static bool counted_loop_x_safe_target(ASTNode *target, Context *ctx, const char *counter) {
   ASTNode *u = (ASTNode *)unwrap_expr_node(target);
   ASTNode *suffix;
   ASTNode *index;
   LValueRef lv;
   const char *name;
   bool incdec = classify_incdec_lvalue_expr(u, NULL, NULL);
   int delta = 0;

   name = expr_bare_identifier_name(u);
   if (!name && incdec && u && !strcmp(u->name, "lvalue") && u->count >= 3 &&
       u->children[1] && is_empty(u->children[1])) {
      ASTNode *base = u->children[0];
      if (base && !strcmp(base->name, "lvalue_base") && base->count == 1 &&
          base->children[0] && base->children[0]->kind == AST_IDENTIFIER) {
         name = base->children[0]->strval;
      }
   }
   if (name) {
      if (counter && !strcmp(name, counter)) return false;
      if (!(incdec ? resolve_lvalue(ctx, u, &lv) : resolve_ref_argument_lvalue(ctx, u, &lv)) ||
          lv.size != 1 || lv.is_bitfield || lv.indirect || lv.needs_runtime_address ||
          type_is_signed_integer(lv.type) || type_is_bcd_integer(lv.type)) {
         return false;
      }
      if (lv.is_absolute_ref) return lv.write_expr && *lv.write_expr;
      return true;
   }

   if (!u || strcmp(u->name, "lvalue") || u->count < 2) return false;
   suffix = u->children[1];
   if (!suffix || strcmp(suffix->name, "[") || suffix->count < 2 ||
       !is_empty(suffix->children[0])) return false;
   index = (ASTNode *)unwrap_expr_node(suffix->children[1]);
   name = expr_bare_identifier_name(index);
   if (!name || strcmp(name, counter)) {
      int value;
      if (!index || strcmp(index->name, "+") || index->count != 2 ||
          !(name = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(index->children[0]))) ||
          strcmp(name, counter) || !counted_loop_u8_constant(index->children[1], &value) ||
          value < 0 || value > 1) return false;
      delta = value;
   }
   (void)delta;
   return (incdec ? resolve_lvalue(ctx, u, &lv) : resolve_ref_argument_lvalue(ctx, u, &lv)) &&
          lv.size == 1 && !lv.is_bitfield && !lv.is_absolute_ref &&
          declarator_array_count(lv.base_declarator) > 0 &&
          declarator_first_element_size(lv.base_type, lv.base_declarator) == 1 &&
          !type_is_signed_integer(lv.type) && !type_is_bcd_integer(lv.type);
}

//! @brief Verify one direct store from physical A is transparent to an X-backed loop index.
//!
//! A validated fixed-address `foo := $A;` lowers to one STA.  STA changes none
//! of A, X, Y, S, or P, independent of zero-page versus absolute placement.
//! Runtime-addressed lvalues are intentionally excluded because address setup
//! would not be a single transparent store.
static bool counted_loop_x_safe_dra_a_store(ASTNode *stmt, Context *ctx,
                                             const char *counter) {
   ASTNode *src;
   ASTNode *target;
   LValueRef lv;
   const char *name;
   const char *op;

   stmt = (ASTNode *)unwrap_expr_node(stmt);
   if (!stmt || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
       !stmt->children[0]) return false;
   op = stmt->children[0]->strval;
   src = (ASTNode *)unwrap_expr_node(stmt->children[2]);
   if (!op || strcmp(op, ":=") || !src || src->kind != AST_DRA ||
       !src->strval || strcmp(src->strval, "$A")) return false;

   target = (ASTNode *)unwrap_expr_node(stmt->children[1]);
   name = expr_bare_identifier_name(target);
   if (!name || (counter && !strcmp(name, counter))) return false;
   if (!resolve_ref_argument_lvalue(ctx, target, &lv) || lv.size != 1 ||
       lv.is_bitfield || lv.indirect || lv.needs_runtime_address || lv.is_swapram) {
      return false;
   }
   if (lv.is_ref && !lv.is_absolute_ref) return false;
   if (lv.is_absolute_ref && (!lv.write_expr || !*lv.write_expr)) return false;
   return lv.is_absolute_ref || lv.is_static || lv.is_zeropage || lv.is_global ||
          lv.offset >= 0;
}

//! @brief A fixed ordinary byte store whose value cannot clobber a live X index.
//! Runtime addresses, aliases, observable hardware and writes to the counter
//! itself remain excluded. The source must be a plain byte array indexed by
//! that exact live local: the complete lowering is LDA table,X followed by STA.
static bool counted_loop_x_safe_fixed_store(ASTNode *stmt, Context *ctx,
                                             const char *counter) {
   LValueRef dst;
   stmt = (ASTNode *)unwrap_expr_node(stmt);
   if (!stmt || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
       !stmt->children[0] || !stmt->children[0]->strval ||
       strcmp(stmt->children[0]->strval, ":=") ||
       !resolve_ref_argument_lvalue(ctx, stmt->children[1], &dst) ||
       dst.size != 1 || dst.is_bitfield || dst.is_ref || dst.is_absolute_ref ||
       dst.is_swapram || dst.is_address_view || dst.pointer_expr || dst.indirect ||
       dst.needs_runtime_address || dst.object_is_const ||
       !dst.name || (counter && !strcmp(dst.name, counter)) ||
       type_is_signed_integer(dst.type) || type_is_bcd_integer(dst.type)) return false;
   return counted_loop_x_direct_array_operand(stmt->children[2], ctx, counter);
}

//! @brief Verify a small counted-loop body cannot clobber its X-backed counter.
static bool counted_loop_x_safe_body_range(ASTNode *body, Context *ctx,
                                               const char *counter, int start) {
   if (!body || strcmp(body->name, "statement_list")) return false;
   if (start < 0) start = 0;
   for (int i = start; i < body->count; ++i) {
      ASTNode *stmt = body->children[i];
      ASTNode *target;
      ASTNode *rhs;
       if (counted_loop_x_safe_dra_a_store(stmt, ctx, counter)) continue;
       if (counted_loop_x_safe_fixed_store(stmt, ctx, counter)) continue;
      if (stmt && (!strcmp(stmt->name, "break_stmt") ||
                   !strcmp(stmt->name, "continue_stmt"))) {
         continue;
      }
      if (stmt && !strcmp(stmt->name, "return_stmt") &&
          (stmt->count == 0 || !stmt->children[0] || is_empty(stmt->children[0]))) {
         continue;
      }
      if (stmt && !strcmp(stmt->name, "if_stmt") && stmt->count >= 2) {
          bool c_ok = counted_loop_x_safe_byte_expr(stmt->children[0], ctx, counter, true);
         bool t_ok = c_ok && counted_loop_x_safe_body_range(stmt->children[1], ctx, counter, 0);
         bool e_ok = t_ok && (stmt->count < 3 || !stmt->children[2] || is_empty(stmt->children[2]) ||
                              counted_loop_x_safe_body_range(stmt->children[2], ctx, counter, 0));
         if (c_ok && t_ok && e_ok) continue;
         return false;
      }
      {
         bool inc = false;
         bool pre = false;
         ASTNode *incdec = (ASTNode *)unwrap_expr_node(stmt);
         if (incdec && classify_incdec_lvalue_expr(incdec, &inc, &pre)) {
            (void)inc;
            (void)pre;
            if (!counted_loop_x_safe_target(incdec, ctx, counter)) {
               return false;
            }
            continue;
         }
      }
      if (!stmt || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
          !stmt->children[0]) {
         return false;
      }
       target = stmt->children[1];
       rhs = stmt->children[2];
       /* A compound update can evaluate its RHS into scratch, where even a
          constant-count runtime shift can call a helper that clobbers X. */
       bool plain_store = !strcmp(stmt->children[0]->strval, ":=");
       if (!counted_loop_x_safe_target(target, ctx, counter) ||
           !counted_loop_x_safe_byte_expr(rhs, ctx, counter, plain_store)) {
          return false;
       }
        if (!plain_store &&
           counter && dual_index_mentions(rhs, counter)) {
          /* Generic compound lowering may need a memory-backed RHS. */
          return false;
       }
        if (!plain_store &&
           strcmp(stmt->children[0]->strval, "+=") &&
          strcmp(stmt->children[0]->strval, "-=") &&
          strcmp(stmt->children[0]->strval, "&=") &&
          strcmp(stmt->children[0]->strval, "|=") &&
          strcmp(stmt->children[0]->strval, "^=") &&
          strcmp(stmt->children[0]->strval, "<<=") &&
          strcmp(stmt->children[0]->strval, ">>=")) {
         return false;
      }
   }
   return true;
}

static bool counted_loop_x_safe_body(ASTNode *body, Context *ctx, const char *counter) {
   return counted_loop_x_safe_body_range(body, ctx, counter, 0);
}

//! @brief Return the bare object name operated on by one ++/-- expression.
static const char *counted_loop_incdec_name(ASTNode *expr) {
   ASTNode *base;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || !classify_incdec_lvalue_expr(expr, NULL, NULL) ||
       strcmp(expr->name, "lvalue") || expr->count < 3) {
      return NULL;
   }
   base = expr->children[0];
   if (!base || strcmp(base->name, "lvalue_base") || base->count != 1 ||
       !base->children[0] || base->children[0]->kind != AST_IDENTIFIER) {
      return NULL;
   }
   return base->children[0]->strval;
}

//! @brief Recognize a narrow register-backed unsigned-byte counted loop.
//!
//! Accepted shapes are the established ascending
//! `for (uint8_t i := C; i < N; i += S)` form and proven-nonempty countdowns
//! `for (uint8_t i := C; i; i--)` / `i > 0` / `i != 0`, where C is nonzero.
//! The latter can use DEX/BNE without materializing the source loop variable.
static bool classify_register_counted_for(ASTNode *node, Context *ctx,
                                          ContextEntry **entry_out,
                                          int *initial_out, int *limit_out,
                                          int *step_out) {
   ASTNode *init;
   ASTNode *cond;
   ASTNode *step;
   ASTNode *body;
   ASTNode *list;
   ASTNode *item;
   ASTNode *type;
   ASTNode *declarator;
   ASTNode *initializer;
   ASTNode *ucond;
   ASTNode *ustep;
   const char *name;
   const char *cond_name;
   const char *step_name;
   ContextEntry *entry;
   int initial, limit, step_value;
   bool decrement = false;

   if (!node || node->count < 4) return false;
   init = node->children[0];
   cond = node->children[1];
   step = node->children[2];
   body = node->children[3];
   if (!init || strcmp(init->name, "defdecl_stmt") || init->count < 1) return false;
   list = init->children[0];
   if (!list || list->count != 1) return false;
   item = list->children[0];
   if (!item || item->count < 4 || !is_empty(item->children[0])) return false;
   type = item->children[1];
   declarator = (ASTNode *)stmt_decl_node_declarator(item);
   initializer = item->children[item->count - 1];
   name = declarator_name(declarator);
   if (!name || type_size_from_node(type) != 1 || type_is_signed_integer(type) ||
       type_is_bcd_integer(type) || declarator_pointer_depth(declarator) != 0 ||
       !counted_loop_u8_constant(initializer, &initial)) {
      return false;
   }
   ustep = (ASTNode *)unwrap_expr_node(step);
   ucond = (ASTNode *)unwrap_expr_node(cond);

   /* Existing ascending form, including idiomatic discarded i++/++i. */
   if (ucond && ucond->count == 2 && !strcmp(ucond->name, "<") &&
       (cond_name = expr_bare_identifier_name(ucond->children[0])) != NULL &&
       !strcmp(cond_name, name) && counted_loop_u8_constant(ucond->children[1], &limit)) {
      bool inc = false;
      bool pre = false;
      bool ascending_step = false;

      if (ustep && !strcmp(ustep->name, "assign_expr") && ustep->count == 3 &&
          ustep->children[0] && ustep->children[0]->strval &&
          !strcmp(ustep->children[0]->strval, "+=") &&
          (step_name = expr_bare_identifier_name(ustep->children[1])) != NULL &&
          !strcmp(step_name, name) && counted_loop_u8_constant(ustep->children[2], &step_value) &&
          step_value > 0) {
         ascending_step = true;
      }
      else if (ustep && classify_incdec_lvalue_expr(ustep, &inc, &pre) && inc &&
               (step_name = counted_loop_incdec_name(ustep)) != NULL &&
               !strcmp(step_name, name)) {
         (void)pre; /* Prefix/postfix value is discarded by the for-step clause. */
         step_value = 1;
         ascending_step = true;
      }

      if (!ascending_step) return false;
      decrement = false;
   }
   else {
      bool inc = true;
      bool pre = false;
      bool zero_condition = false;
      const char *truth_name = expr_bare_identifier_name(ucond);

      if (truth_name && !strcmp(truth_name, name)) {
         zero_condition = true;
      }
      else if (ucond && ucond->count == 2 &&
               (!strcmp(ucond->name, ">") || !strcmp(ucond->name, "!=")) &&
               (cond_name = expr_bare_identifier_name(ucond->children[0])) != NULL &&
               !strcmp(cond_name, name) && counted_loop_u8_constant(ucond->children[1], &limit) &&
               limit == 0) {
         zero_condition = true;
      }

      if (!zero_condition || initial == 0 || !ustep ||
          !classify_incdec_lvalue_expr(ustep, &inc, &pre) || inc ||
          !(step_name = counted_loop_incdec_name(ustep)) || strcmp(step_name, name)) {
         return false;
      }
      (void)pre; /* Prefix/postfix value is discarded by the for-step clause. */
      limit = 0;
      step_value = -1;
      decrement = true;
   }
   entry = ctx_lookup(ctx, name);
   if (!entry || entry->size != 1 || !counted_loop_x_safe_body(body, ctx, name)) {
      return false;
   }
   if (entry_out) *entry_out = entry;
   if (initial_out) *initial_out = initial;
   if (limit_out) *limit_out = limit;
   if (step_out) *step_out = decrement ? -1 : step_value;
   return true;
}

//! @brief Lower the initializer portion of one for statement exactly once.
static void compile_for_init(ASTNode *init, Context *ctx) {
   if (!init || is_empty(init)) return;
   if (!strcmp(init->name, "defdecl_stmt")) {
      ASTNode *list = init->children[0];
      for (int i = 0; i < list->count; i++) compile_local_decl_item(list->children[i], ctx);
   }
   else {
      compile_expr(init, ctx);
   }
}

//! @brief Match a private byte counter whose descending loop ends at wraparound.
static ContextEntry *reverse_byte_loop_counter(ASTNode *node, Context *ctx, int *first) {
   ASTNode *init = node->children[0], *cond = (ASTNode *)unwrap_expr_node(node->children[1]);
   ASTNode *step = (ASTNode *)unwrap_expr_node(node->children[2]);
   ASTNode *items, *item;
   const ASTNode *decl;
   ContextEntry *entry;
   const char *name, *tested, *changed;
   bool inc, prefix;
   int terminal;

   if (!init || strcmp(init->name, "defdecl_stmt") ||
       init->count < 1 || !(items = init->children[0]) || items->count != 1 ||
       !(item = items->children[0]) || item->count < 4 || !is_empty(item->children[0]) ||
       !(decl = stmt_decl_node_declarator(item)) || !declarator_is_plain_value(decl) ||
       !(name = declarator_name(decl)) || type_size_from_node(item->children[1]) != 1 ||
       !type_is_unsigned_integer(item->children[1]) || type_is_bcd_integer(item->children[1]) ||
       !counted_loop_u8_constant(item->children[item->count - 1], first) || *first > 127 ||
       !cond || strcmp(cond->name, "!=") || cond->count != 2 ||
       !(tested = expr_bare_identifier_name(cond->children[0])) || strcmp(tested, name) ||
       !counted_loop_u8_constant(cond->children[1], &terminal) || terminal != 255 ||
       !step || !classify_incdec_lvalue_expr(step, &inc, &prefix) || inc ||
       !(changed = counted_loop_incdec_name(step)) || strcmp(changed, name) ||
       !(entry = ctx_lookup(ctx, name)) || entry->is_register_x || entry->size != 1) return NULL;
   return entry;
}

//! @brief Copy backwards through two byte pointer views with one live Y.
//! Preserve each read and write, even when the views alias one another or
//! the destination overwrites the backing pointer for a later iteration.
static bool compile_pointer_view_reverse_copy(Context *ctx, ASTNode *body, const char *counter,
                                              int first, const char *label) {
   ASTNode *copy = (ASTNode *)unwrap_expr_node(body), *index;
   LValueRef backing[2], byte[2];
   char symbol[2][256], buffer[256];
   const char *name, *address;
   if (!copy || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
       !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=")) return false;
   for (int i = 0; i < 2; ++i) {
      if (!stmt_zp_pointer_view_byte(ctx, copy->children[2-i], &backing[i], &byte[i],
                                    symbol[i], sizeof(symbol[i]), &index) ||
          !(name = expr_bare_identifier_name(index)) || strcmp(name, counter)) return false;
   }
   require_lvalue_readable(&byte[0]);
   require_lvalue_writable(&byte[1]);
   emit(&es_code, "    ldy #$%02x\n%s:\n", (unsigned)first, label);
   emit_statement_source_marker(body);
   for (int i = 0; i < 2; ++i) {
      emit_lvalue_semantic_use(ctx, &backing[i], "read");
      address = assembler_address_expr(symbol[i], buffer, sizeof(buffer));
      emit(&es_code, "    %s (%s + %d),y\n", i ? "sta" : "lda", address, backing[i].offset);
   }
   emit(&es_code, "    dey\n    bpl.same %s\n", label);
   return true;
}

//! @brief Recognize a byte access through a zero-extended integer address.
static ASTNode *zp_byte_address(Context *ctx, ASTNode *expr, LValueRef *byte) {
   ASTNode *base, *cast, *word;
   const ASTNode *type, *decl;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "lvalue") || expr->count != 2 || !is_empty(expr->children[1]) ||
       !(base = expr->children[0]) || strcmp(base->name, "*") || base->count != 1 ||
       !(cast = (ASTNode *)unwrap_expr_node(base->children[0])) || strcmp(cast->name, "cast") || cast->count != 2 ||
       !(decl = cast_expr_target_declarator(cast)) || declarator_pointer_depth(decl) != 1 ||
       declarator_array_count(decl) || !resolve_lvalue(ctx, expr, byte) || byte->size != 1 ||
       !type_is_unsigned_integer(byte->type) || type_is_bcd_integer(byte->type) ||
       !(word = (ASTNode *)unwrap_expr_node(cast->children[1])) || strcmp(word->name, "cast") || word->count != 2 ||
       !(type = cast_expr_target_type(word)) || type_size_from_node(type) != 2 ||
       !type_is_unsigned_integer(type) || type_is_bcd_integer(type) ||
       !(decl = cast_expr_target_declarator(word)) || !declarator_is_plain_value(decl)) return NULL;
   return (ASTNode *)unwrap_expr_node(word->children[1]);
}

//! @brief Match the loop's current byte in a directly named constant address table.
static bool zp_address_table_lookup(Context *ctx, ASTNode *lookup, const char *counter, int first,
                                    LValueRef *table, char *symbol, size_t size) {
   ContextEntry entry;
   lookup = (ASTNode *)unwrap_expr_node(lookup);
   if (!lookup || lookup->count != 2 ||
       !counted_loop_x_direct_array_operand(lookup, ctx, counter) || lookup->children[1]->count != 2 ||
       !resolve_ref_argument_lvalue(ctx, lookup, table) || !table->is_global ||
       !table->object_is_const || table->is_address_view || table->base_offset || table->read_expr ||
       !type_is_unsigned_integer(table->type) || declarator_array_count(table->base_declarator) != 1 ||
       first >= declarator_storage_size(table->base_type, table->base_declarator) ||
       !table->name || strcmp(lookup->children[0]->name, "lvalue_base")) return false;
   entry = (ContextEntry){ .name = table->name, .type = table->base_type,
      .declarator = table->base_declarator, .is_zeropage = table->is_zeropage, .is_global = true };
   return entry_symbol_name(ctx, &entry, symbol, size);
}

//! @brief Copy between a pointer view and addresses gathered from page zero.
//! Scatter captures the destination byte before reading the pointer view. The
//! automatic capture has no other uses, so keep it in X without changing order.
static bool compile_zp_table_reverse_copy(Context *ctx, ASTNode *loop, const char *counter,
                                          int first, const char *label) {
   ASTNode *body = loop->children[3];
   ASTNode *copy = single_branch_statement(body), *capture = NULL, *lookup, *address, *index;
   const ASTNode *decl;
   LValueRef backing, view, byte, table;
   char ptr_symbol[256], table_symbol[256], ptr_buffer[256], table_buffer[256];
   const char *name, *captured_name = NULL, *ptr, *addresses;
   bool scatter = !copy && body && !strcmp(body->name, "statement_list") && body->count == 2;
   if (scatter) {
      capture = body->children[0];
      ASTNode *item = captured_copy_decl_item(capture, false);
      ContextEntry *entry;
      if (!item || !(decl = stmt_decl_node_declarator(item)) || !declarator_is_plain_value(decl) ||
          !(captured_name = declarator_name(decl)) || !strcmp(captured_name, counter) ||
          !(entry = ctx_lookup(ctx, captured_name)) || entry->declarator != decl || entry->is_global ||
          type_size_from_node(item->children[1]) != 1 || !type_is_unsigned_integer(item->children[1]) ||
          type_is_bcd_integer(item->children[1]) || !ctx->statement_root ||
          byte_region_mentions_outside(ctx->statement_root, captured_name, loop, 3, 1) ||
          byte_region_mentions_outside(ctx->statement_root, counter, loop, 0, 4)) return false;
      lookup = item->children[item->count - 1];
      copy = body->children[1];
   }
   copy = (ASTNode *)unwrap_expr_node(copy);
   if (!copy || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
       !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=") ||
       !stmt_zp_pointer_view_byte(ctx, copy->children[scatter ? 2 : 1], &backing, &view,
                                   ptr_symbol, sizeof(ptr_symbol), &index) ||
       !(name = expr_bare_identifier_name(index)) || strcmp(name, counter) ||
       !(address = zp_byte_address(ctx, copy->children[scatter ? 1 : 2], &byte)) ||
       (scatter && (!(name = expr_bare_identifier_name(address)) || strcmp(name, captured_name)))) return false;
   if (!scatter) lookup = address;
   if (!zp_address_table_lookup(ctx, lookup, counter, first, &table, table_symbol, sizeof(table_symbol))) return false;
   require_lvalue_readable(&table);
   require_lvalue_readable(scatter ? &view : &byte);
   require_lvalue_writable(scatter ? &byte : &view);
   emit(&es_code, "    ldy #$%02x\n%s:\n", (unsigned)first, label);
   emit_statement_source_marker(scatter ? capture : copy);
   emit_lvalue_semantic_use(ctx, &table, "read");
   emit_lvalue_semantic_use(ctx, &backing, "read");
   ptr = assembler_address_expr(ptr_symbol, ptr_buffer, sizeof(ptr_buffer));
   addresses = assembler_address_expr(table_symbol, table_buffer, sizeof(table_buffer));
   emit(&es_code, "    ldx %s,y\n", addresses);
   if (scatter) {
      emit_statement_source_marker(copy);
      emit(&es_code, "    lda (%s + %d),y\n    sta $00,x\n", ptr, backing.offset);
   } else emit(&es_code, "    lda $00,x\n    sta (%s + %d),y\n", ptr, backing.offset);
   emit(&es_code, "    dey\n    bpl.same %s\n", label);
   return true;
}

static bool compile_reverse_mapped_exchange(ASTNode *loop, Context *ctx, ContextEntry *entry,
                                             int first, const char *label);

//! @brief Copy a bounded array backwards to a mapped window, including index zero.
static bool compile_reverse_byte_copy(ASTNode *node, Context *ctx, const char *label) {
   ASTNode *body = single_branch_statement(node->children[3]);
   ContextEntry *entry;
   bool eligible;
   int first;
   if (ctx->register_x_active || !(entry = reverse_byte_loop_counter(node, ctx, &first))) return false;
   if (compile_reverse_mapped_exchange(node, ctx, entry, first, label)) return true;
   if (compile_zp_table_reverse_copy(ctx, node, entry->name, first, label)) return true;
   if (!body) return false;
   if (compile_pointer_view_reverse_copy(ctx, body, entry->name, first, label)) return true;

   entry->is_register_x = true;
   ctx->register_x_active = true;
   if (compile_mapped_u8_fill(ctx, body, first, label)) {
      entry->is_register_x = false;
      ctx->register_x_active = false;
      return true;
   }
   eligible = compile_mapped_u8_store(ctx, body, first, false) || compile_mapped_u8_load(ctx, body, first, false);
   if (eligible) {
      emit(&es_code, "    ldx #$%02x\n%s:\n", (unsigned)first, label);
      emit_statement_source_marker(body);
       if (!compile_mapped_u8_store(ctx, body, first, true) && !compile_mapped_u8_load(ctx, body, first, true))
          error_unreachable("mapped copy lost its bounds");
      emit(&es_code, "    dex\n    bpl %s\n", label);
   }
   entry->is_register_x = false;
   ctx->register_x_active = false;
   return eligible;
}

//! @brief Lower for stmt from AST/semantic state into generated assembly or linker-visible metadata.
static void compile_for_stmt(ASTNode *node, Context *ctx) {
   const char *named_loop = pending_loop_label_name;
   ASTNode *init = node->children[0];
   ASTNode *cond = node->children[1];
   ASTNode *step = node->children[2];
   ASTNode *body = node->children[3];
   bool bound_truth = false;
   bool bound_condition = cond && !is_empty(cond) &&
      optimizer_bound_condition_truth(cond, ctx, &bound_truth);
   const char *start_label;
   const char *step_label;
   const char *end_label;

   pending_loop_label_name = NULL;

   /* The initializer always executes.  If a readonly-bound condition is known
      false, no loop labels/body/step are needed after it. */
   if (bound_condition && !bound_truth) {
      compile_for_init(init, ctx);
      return;
   }

   start_label = next_label("for_start");
   step_label = next_label("for_step");
   end_label = next_label("for_end");
   if (!start_label || !step_label || !end_label) {
      free((void *) start_label);
      free((void *) step_label);
      free((void *) end_label);
      warning("[%s:%d.%d] for label generation failed", node->file, node->line, node->column);
      return;
   }

   if (!named_loop && compile_reverse_byte_copy(node, ctx, start_label)) {
      free((void *)start_label);
      free((void *)step_label);
      free((void *)end_label);
      return;
   }

   {
      ContextEntry *register_entry = NULL;
      int initial = 0, limit = 0, increment = 0;
      if (classify_register_counted_for(node, ctx, &register_entry,
                                        &initial, &limit, &increment)) {
         bool saved_register_x_active = ctx->register_x_active;
         bool saved_entry_register_x = register_entry->is_register_x;
         register_entry->is_register_x = true;
         ctx->register_x_active = true;
         push_loop_labels(end_label, step_label);
         if (named_loop) push_named_loop_labels(named_loop, end_label, step_label);
         emit(&es_code, "    ldx #$%02x\n", (unsigned int)initial);
         emit(&es_code, "%s:\n", start_label);
         if (increment > 0 && initial >= limit) {
            emit(&es_code, "    cpx #$%02x\n", (unsigned int)limit);
            emit(&es_code, "    bcs %s\n", end_label);
         }
         compile_statement_list(body, ctx);
         emit(&es_code, "%s:\n", step_label);
         if (increment < 0) {
            emit(&es_code, "    dex\n");
            emit(&es_code, "    bne %s\n", start_label);
         }
         else {
            for (int i = 0; i < increment; ++i) emit(&es_code, "    inx\n");
         }
         if (increment > 0 && initial < limit) {
            emit(&es_code, "    cpx #$%02x\n", (unsigned int)limit);
            emit(&es_code, "    bcc %s\n", start_label);
         }
         else if (increment > 0) {
            emit(&es_code, "    jmp %s\n", start_label);
         }
         emit(&es_code, "%s:\n", end_label);
         pop_loop_labels();
         if (named_loop) pop_named_loop_labels();
         register_entry->is_register_x = saved_entry_register_x;
         ctx->register_x_active = saved_register_x_active;
         free((void *) start_label);
         free((void *) step_label);
         free((void *) end_label);
         return;
      }
   }

   push_loop_labels(end_label, step_label);
   if (named_loop) {
      push_named_loop_labels(named_loop, end_label, step_label);
   }
   compile_for_init(init, ctx);

   emit(&es_code, "%s:\n", start_label);
   if (cond && !is_empty(cond) && !bound_condition) {
      if (!compile_condition_branch_false(cond, ctx, end_label)) {
         error_user("[%s:%d.%d] invalid for condition", node->file, node->line, node->column);
         pop_loop_labels();
         if (named_loop) {
            pop_named_loop_labels();
         }
         free((void *) start_label);
         free((void *) step_label);
         free((void *) end_label);
         return;
      }
   }
   compile_statement_list(body, ctx);
   emit(&es_code, "%s:\n", step_label);
   if (step && !is_empty(step)) {
      compile_expr(step, ctx);
   }
   emit(&es_code, "    jmp %s\n", start_label);
   emit(&es_code, "%s:\n", end_label);
   pop_loop_labels();
   if (named_loop) {
      pop_named_loop_labels();
   }
   free((void *) start_label);
   free((void *) step_label);
   free((void *) end_label);
}

//! @brief Evaluate a runtime initializer directly when safe, otherwise via frame scratch.
static bool compile_runtime_initializer_to_symbol(ASTNode *expression, Context *ctx,
      const ASTNode *type, const ASTNode *declarator,
      PointerAccessQualifier pointer_access, const char *symbol, int size,
      bool allow_direct_u8) {
   StmtFixedScratch scratch;
   bool ok;

   if (!expression || is_empty(expression) || !ctx || !symbol || size <= 0) {
      return false;
   }

   stmt_fixed_scratch_prepare(ctx, size, &scratch);
   stmt_fixed_scratch_activate(ctx, &scratch);

   /* Keep ordinary unsigned-byte scalar initializers and return values in A
      when the expression has an exact direct lowering.  The scratch lease is
      active while resolving automatic locals, but no workspace bytes are
      emitted or imported on this fast path. */
   if (allow_direct_u8 && size == 1 && declarator_pointer_depth(declarator) == 0 &&
       declarator_array_count(declarator) == 0 && !type_is_aggregate(type) &&
       type_is_unsigned_integer(type) && !type_is_bcd_integer(type) &&
       !stmt_expr_contains_pointer_subscript(expression, ctx) &&
       compile_direct_u8_expr_to_a(ctx, expression)) {
      emit(&es_code, "    sta %s\n", symbol);
      stmt_fixed_scratch_deactivate(ctx, &scratch);
      stmt_fixed_scratch_finish(&scratch);
      return true;
   }

   if (initializer_is_list(unwrap_expr_node(expression)) ||
       declarator_array_count(declarator) > 0 || type_is_aggregate(type)) {
      unsigned char *zeroes = (unsigned char *) calloc(size ? size : 1, sizeof(unsigned char));
      if (!zeroes) {
         error_unreachable("out of memory");
      }
      emit_store_immediate_to_scratch(0, zeroes, size);
      free(zeroes);
      ok = compile_initializer_to_scratch(expression, ctx, type, declarator, 0, size);
   }
   else {
      ContextEntry target = {
         .name = "$initializer",
         .type = type,
         .declarator = declarator,
         .is_static = false,
         .is_zeropage = false,
         .is_global = false,
         .target_typed = true,
         .pointer_access = pointer_access,
         .offset = 0,
         .size = size
      };
      ok = compile_expr_to_slot(expression, ctx, &target);
   }

   if (ok) {
      emit_copy_scratch_to_symbol(symbol, 0, size);
   }
   stmt_fixed_scratch_deactivate(ctx, &scratch);
   stmt_fixed_scratch_finish(&scratch);
   return ok;
}

//! @brief Evaluate one runtime initializer through normal lvalue write semantics.
//!
//! This deliberately has no direct-symbol fast path: storage classes such as
//! swapram are not CPU-addressable even though the linker gives them a logical
//! placement symbol.  Stage the value in ordinary compiler scratch and let the
//! lvalue layer decide how the final write is performed.
static bool compile_runtime_initializer_to_lvalue(ASTNode *expression, Context *ctx,
      const ASTNode *type, const ASTNode *declarator,
      PointerAccessQualifier pointer_access, const LValueRef *lv, int size) {
   StmtFixedScratch scratch;
   bool ok;

   if (!expression || is_empty(expression) || !ctx || !lv || size <= 0) {
      return false;
   }

   stmt_fixed_scratch_prepare(ctx, size, &scratch);
   stmt_fixed_scratch_activate(ctx, &scratch);
   if (initializer_is_list(unwrap_expr_node(expression)) ||
       declarator_array_count(declarator) > 0 || type_is_aggregate(type)) {
      unsigned char *zeroes = (unsigned char *) calloc(size ? size : 1, sizeof(unsigned char));
      if (!zeroes) {
         error_unreachable("out of memory");
      }
      emit_store_immediate_to_scratch(0, zeroes, size);
      free(zeroes);
      ok = compile_initializer_to_scratch(expression, ctx, type, declarator, 0, size);
   }
   else {
      ContextEntry target = {
         .name = "$initializer",
         .type = type,
         .declarator = declarator,
         .is_static = false,
         .is_zeropage = false,
         .is_global = false,
         .target_typed = true,
         .pointer_access = pointer_access,
         .offset = 0,
         .size = size
      };
      ok = compile_expr_to_slot(expression, ctx, &target);
   }
   stmt_fixed_scratch_deactivate(ctx, &scratch);
   stmt_fixed_scratch_finish(&scratch);
   if (!ok) {
      return false;
   }
   return emit_copy_symbol_to_lvalue(ctx, lv, scratch.symbol, 0, size);
}

//! @brief Lower expr to the current function return object from AST/semantic state into generated assembly or linker-visible metadata.
static bool compile_expr_to_return_object(ASTNode *expr, Context *ctx, ContextEntry *ret) {
   char sym[256];

   if (!ret) {
      return false;
   }
   if (entry_is_absolute_ref(ret)) {
      StmtFixedScratch scratch;
      ContextEntry target;
      bool ok;

      if (!entry_has_write_address(ret)) {
         return false;
      }
      stmt_fixed_scratch_prepare(ctx, ret->size, &scratch);
      stmt_fixed_scratch_activate(ctx, &scratch);
      memset(&target, 0, sizeof(target));
      target.name = "$return_value";
      target.type = ret->type;
      target.declarator = ret->declarator;
      target.pointer_access = ret->pointer_access;
      target.target_typed = true;
      target.offset = 0;
      target.size = ret->size;
      ok = compile_expr_to_slot(expr, ctx, &target);
      if (ok) {
         emit_copy_scratch_to_address_expr(ret->write_expr, 0, ret->size);
      }
      stmt_fixed_scratch_deactivate(ctx, &scratch);
      stmt_fixed_scratch_finish(&scratch);
      return ok;
   }

   if (!entry_symbol_name(ctx, ret, sym, sizeof(sym))) {
      return false;
   }

   /* A CPU-addressable unsigned-byte object can be copied straight into a
      one-byte memory return slot.  Keep this deliberately narrower than the
      general direct-expression initializer path so optimizer-specialized
      parameters/locals still flow through their existing value propagation.
      Swapram's logical addresses need the ordinary helper path. */
   if (ret->size == 1 && declarator_pointer_depth(ret->declarator) == 0 &&
       type_is_unsigned_integer(ret->type) && !type_is_bcd_integer(ret->type)) {
      LValueRef src;
      if (resolve_ref_argument_lvalue(ctx, expr, &src) && src.size == 1 &&
          !src.is_bitfield && !src.indirect && !src.needs_runtime_address &&
          !src.is_absolute_ref && !src.is_ref && !src.is_swapram &&
          (src.is_global || src.is_static || src.is_zeropage) &&
          declarator_pointer_depth(src.declarator) == 0 &&
          !type_is_signed_integer(src.type) && !type_is_bcd_integer(src.type)) {
         ContextEntry src_entry = { .name = src.name, .type = src.type,
            .declarator = src.declarator, .is_static = src.is_static,
            .is_zeropage = src.is_zeropage, .is_global = src.is_global,
            .offset = src.offset, .size = src.size };
         char src_sym[256];
         long long known;
         /* A file-scope `const` scalar is copied as an immediate rather than read.  Same
          * rule as everywhere else: `ctx_lookup` above has already resolved the name, so
          * no local declaration shadows it, and a const object is never written after
          * initialization, so nothing can disagree with the value recorded here. */
         if (!ctx_lookup(ctx, src.name) && src.offset == 0 &&
             const_scalar_value_lookup(src.name, &known) &&
             integer_value_fits_type(known, src.type)) {
            emit_lvalue_semantic_use(ctx, &src, "read");
            emit(&es_code, "    lda #$%02llx\n",
                 (unsigned long long) (unsigned char) known);
            emit_store_a_to_expr_address(sym, 0);
            return true;
         }
         if (entry_symbol_name(ctx, &src_entry, src_sym, sizeof(src_sym))) {
            emit_lvalue_semantic_use(ctx, &src, "read");
            emit_load_a_from_expr_address(src_sym, src.offset);
            emit_store_a_to_expr_address(sym, 0);
            return true;
         }
      }
   }
   return compile_runtime_initializer_to_symbol(expr, ctx, ret->type, ret->declarator,
                                                ret->pointer_access, sym, ret->size, false);
}

//! @brief Lower break stmt from AST/semantic state into generated assembly or linker-visible metadata.
static void compile_break_stmt(ASTNode *node, Context *ctx) {
   const char *target = current_break_label();

   (void) ctx;
   if (node->count > 0 && node->children[0] && !is_empty(node->children[0])) {
      target = lookup_named_break_label(node->children[0]->strval);
      if (!target) {
         error_user("[%s:%d.%d] labeled break target '%s' not found", node->file, node->line, node->column, node->children[0]->strval);
         return;
      }
   }
   else if (!target) {
      error_user("[%s:%d.%d] break used outside loop", node->file, node->line, node->column);
      return;
   }

   emit(&es_code, "    jmp %s\n", target);
}

//! @brief Lower continue stmt from AST/semantic state into generated assembly or linker-visible metadata.
static void compile_continue_stmt(ASTNode *node, Context *ctx) {
   const char *target = current_continue_label();

   (void) ctx;
   if (node->count > 0 && node->children[0] && !is_empty(node->children[0])) {
      target = lookup_named_continue_label(node->children[0]->strval);
      if (!target) {
         warning("[%s:%d.%d] labeled continue target '%s' not found", node->file, node->line, node->column, node->children[0]->strval);
         return;
      }
   }
   else if (!target) {
      error_user("[%s:%d.%d] continue used outside loop", node->file, node->line, node->column);
      return;
   }

   emit(&es_code, "    jmp %s\n", target);
}

//! @brief Handle predeclare local decl item logic for compiler statement lowering.
static void predeclare_local_decl_item(ASTNode *node, Context *ctx) {
   ASTNode *modifiers  = node->children[0];
   ASTNode *type       = node->children[1];
   ASTNode *declarator = (ASTNode *) stmt_decl_node_declarator(node);
   const ASTNode *addrspec = decl_node_address_spec(node);
   const char *name    = declarator_name(declarator);
   ASTNode *expression = node->children[node->count - 1];
   int size            = declarator_storage_size(type, declarator);
   ContextEntry *entry = (ContextEntry *) set_get(ctx->vars, name);
   validate_nonreserved_implementation_name(name, node);
   validate_declaration_access_qualifiers(node, modifiers, declarator,
                                          "local object declaration");

   if (has_modifier(modifiers, "noinit")) {
      error_user("[%s:%d.%d] 'noinit' applies only to file-scope data-object definitions",
                 node->file, node->line, node->column);
   }

   if (has_modifier(modifiers, "ref")) {
      diagnose_ref_object_modifier(node, name);
   }
   if (modifiers_imply_split_address(modifiers) && addrspec != NULL) {
      error_user("[%s:%d.%d] split-address mem region '%s' supplies allocated read/write aliases and cannot be combined with an '@' absolute binding",
                 node->file, node->line, node->column,
                 find_mem_modifier_name(modifiers));
   }
   emit_mem_region_metadata_for_modifiers(node, modifiers);

   if (has_modifier(modifiers, "inline")) {
      error_user("[%s:%d.%d] 'inline' applies only to function declarations and definitions",
                 node->file, node->line, node->column);
   }

   if (entry != NULL) {
      return;
   }

   if (context_local_decl_is_coalesced_return(ctx, node)) {
      ContextEntry *ret = (ContextEntry *) set_get(ctx->vars, "$$");
      if (!ret) {
         error_unreachable("coalesced return local '%s' has no hidden return object", name);
      }
      entry = (ContextEntry *) calloc(1, sizeof(ContextEntry));
      if (!entry) {
         error_unreachable("out of memory");
      }
      *entry = *ret;
      entry->name = strdup(ret->name);
      if (!entry->name) {
         error_unreachable("out of memory");
      }
      entry->type = type;
      entry->declarator = declarator;
      entry->is_ref = false;
      entry->is_global = false;
      entry->is_swapram = false;
      entry->mem_region_name = NULL;
      entry->object_is_const = declaration_const_applies_to_object(modifiers, declarator);
      entry->pointer_access = declaration_pointer_access(modifiers, declarator);
      entry->size = size;
      set_add(ctx->vars, strdup(name), entry);
      return;
   }

   if (addrspec != NULL) {
      if (has_modifier(modifiers, "static") || has_modifier(modifiers, "extern") ||
          has_modifier(modifiers, "page") || has_modifier(modifiers, "align") || modifiers_imply_mem_storage(modifiers) ||
          declaration_has_use_contract(modifiers)) {
         error_user("[%s:%d.%d] absolute external binding '%s' cannot use allocation, linkage, or use-contract modifiers",
               node->file, node->line, node->column, name);
      }
      if (!is_empty(expression)) {
         error_user("[%s:%d.%d] absolute external binding '%s' cannot have an initializer",
               node->file, node->line, node->column, name);
      }
      if (!address_spec_has_read(addrspec) && !address_spec_has_write(addrspec)) {
         error_user("[%s:%d.%d] absolute external binding '%s' cannot use none for both read and write address",
               node->file, node->line, node->column, name);
      }
      emit_absolute_binding_region_guard_metadata(node, name,
                                                  address_spec_read_expr(addrspec),
                                                  address_spec_write_expr(addrspec),
                                                  size);
      /* Absolute bindings are never compile-time constants. Initialize every
         entry field, including constant facts added to ContextEntry later. */
      entry = (ContextEntry *) calloc(1, sizeof(ContextEntry));
      if (!entry) {
         error_unreachable("out of memory");
      }
      entry->name = strdup(name);
      entry->is_static = false;
      entry->is_zeropage = false;
      entry->is_global = false;
      entry->is_ref = false;
      entry->is_register_x = false;
      entry->is_absolute_ref = true;
      entry->is_swapram = false;
      entry->mem_region_name = NULL;
      entry->read_expr = address_spec_read_expr(addrspec);
      entry->write_expr = address_spec_write_expr(addrspec);
      entry->has_split_alias_delta = false;
      entry->split_alias_delta = 0;
      entry->target_typed = false;
      entry->object_is_const = declaration_const_applies_to_object(modifiers, declarator);
      entry->pointer_access = declaration_pointer_access(modifiers, declarator);
      entry->type = type;
      entry->declarator = declarator;
      entry->size = size;
      entry->offset = 0;
      set_add(ctx->vars, strdup(name), entry);
      return;
   }

   if (modifiers_imply_zeropage(modifiers)) {
      ctx_zeropage(ctx, type, name);
      entry = (ContextEntry *) set_get(ctx->vars, name);
   }
   else {
      ctx_static(ctx, type, name);
      entry = (ContextEntry *) set_get(ctx->vars, name);
   }

   if (entry != NULL) {
      const char *memname = find_mem_modifier_name(modifiers);
      const ASTNode *mem_decl = memname ? find_mem_modifier_node(modifiers) : NULL;
      entry->size = size;
      entry->declarator = declarator;
      entry->is_swapram = mem_decl_is_swapram(mem_decl);
      entry->mem_region_name = entry->is_swapram ? memname : NULL;
      entry->object_is_const = declaration_const_applies_to_object(modifiers, declarator);
      entry->pointer_access = declaration_pointer_access(modifiers, declarator);
      if (modifiers_imply_split_address(modifiers)) {
         char symbol[256];
         if (!entry_symbol_name(ctx, entry, symbol, sizeof(symbol))) {
            error_unreachable("[%s:%d.%d] could not construct split-address local symbol for '%s'",
                              node->file, node->line, node->column, name);
         }
         init_split_mem_entry_addresses_for_symbol(entry, symbol, modifiers);
      }
   }
}



//! @brief Handle predeclare statement list logic for compiler statement lowering.
void predeclare_statement_list(ASTNode *node, Context *ctx) {
   check_stack();
   if (!node || is_empty(node)) {
      return;
   }

   for (int i = 0; i < node->count; i++) {
      ASTNode *stmt = node->children[i];
      if (!strcmp(stmt->name, "defdecl_stmt")) {
         ASTNode *list;
         if (stmt->count == 3) {
            error_user("[%s:%d.%d] function definition is not allowed inside a function body",
                       stmt->file, stmt->line, stmt->column);
         }
         list = stmt->children[0];
         for (int j = 0; j < list->count; j++) {
            predeclare_local_decl_item(list->children[j], ctx);
         }
      }
      else if (!strcmp(stmt->name, "statement_list")) {
         predeclare_statement_list(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "if_stmt")) {
         predeclare_statement_list(stmt->children[1], ctx);
         if (stmt->count > 2) {
            predeclare_statement_list(stmt->children[2], ctx);
         }
      }
      else if (!strcmp(stmt->name, "while_stmt")) {
         predeclare_statement_list(stmt->children[1], ctx);
      }
      else if (!strcmp(stmt->name, "for_stmt")) {
         if (stmt->count > 0 && stmt->children[0] && !is_empty(stmt->children[0]) && !strcmp(stmt->children[0]->name, "defdecl_stmt")) {
            ASTNode *list = stmt->children[0]->children[0];
            for (int j = 0; j < list->count; j++) {
               predeclare_local_decl_item(list->children[j], ctx);
            }
         }
         if (stmt->count > 3) {
            predeclare_statement_list(stmt->children[3], ctx);
         }
      }
      else if (!strcmp(stmt->name, "do_stmt")) {
         predeclare_statement_list(stmt->children[0], ctx);
      }
      else if (!strcmp(stmt->name, "label_stmt")) {
         if (stmt->count > 1) {
            predeclare_statement_list(stmt->children[1], ctx);
         }
      }
      else if (!strcmp(stmt->name, "switch_stmt")) {
         if (stmt->count > 1) {
            predeclare_statement_list(stmt->children[1], ctx);
         }
      }
   }
}

//! @brief Lower local decl item from AST/semantic state into generated assembly or linker-visible metadata.
static void compile_local_decl_item(ASTNode *node, Context *ctx) {
   check_stack();
   ASTNode *modifiers  = node->children[0];
   ASTNode *type       = node->children[1];
   ASTNode *declarator = (ASTNode *) stmt_decl_node_declarator(node);
   const ASTNode *addrspec = decl_node_address_spec(node);
   const char *name    = declarator_name(declarator);
   ASTNode *expression = node->children[node->count - 1];
   validate_nonreserved_implementation_name(name, node);
   if (declaration_has_use_contract(modifiers)) {
      error_user("[%s:%d.%d] local object '%s' cannot use '%s'; use contracts apply only to file-scope objects and functions",
                 node->file, node->line, node->column, name,
                 declaration_use_contract(modifiers) == DECL_USE_CONTRACT_REQUIRE ? "require" : "recommend");
   }
   if (has_modifier(modifiers, "page")) {
      error_user("[%s:%d.%d] 'page' currently applies only to file-scope data-object definitions",
                 node->file, node->line, node->column);
   }
   if (has_modifier(modifiers, "align")) {
      error_user("[%s:%d.%d] align() applies only to file-scope data-object definitions",
                 node->file, node->line, node->column);
   }
   int size            = declarator_storage_size(type, declarator);
   ContextEntry *entry;

   entry = (ContextEntry *) set_get(ctx->vars, name);
   if (entry == NULL) {
      predeclare_local_decl_item(node, ctx);
      entry = (ContextEntry *) set_get(ctx->vars, name);
   }
   if (entry != NULL) {
      entry->size = size;
      entry->declarator = declarator;
   }

   while (expression && expression->count == 1 && !strcmp(expression->name, "assign_expr")) {
      expression = expression->children[0];
   }

   if (entry == NULL) {
      error_unreachable("[%s:%d.%d] internal compiler error: local declaration for '%s' was not predeclared", node->file, node->line, node->column, name);
      return;
   }

   if (!is_empty(expression) && declarator_pointer_depth(declarator) > 0 &&
       !integer_literal_is_zero_expr(expression)) {
      const ASTNode *src_type = NULL;
      const ASTNode *src_decl = NULL;
      expr_match_signature(expression, ctx, &src_type, &src_decl);
      if (src_type && src_decl && declarator_pointer_depth(src_decl) > 0) {
         validate_pointer_access_conversion(expression, entry->pointer_access,
                                            expr_pointer_access(expression, ctx),
                                            "local initializer");
      }
   }

   if (modifiers_imply_split_address(modifiers) &&
       !has_modifier(modifiers, "static") &&
       !context_local_decl_is_coalesced_return(ctx, node)) {
      char segbuf[512];
      if (is_empty(expression) && declaration_const_applies_to_object(modifiers, declarator)) {
         error_user("[%s:%d.%d] 'const' missing initializer", node->file, node->line, node->column);
      }
      if (!entry->read_expr || !*entry->read_expr) {
         error_unreachable("[%s:%d.%d] split-address local '%s' has no allocated read alias",
                           node->file, node->line, node->column, name);
      }
      build_activation_storage_segment(segbuf, sizeof(segbuf), ctx, modifiers, "BSS");
      emit(&es_bss, ".segment \"%s\"\n", segbuf);
      emit(&es_bss, "%s:\n", entry->read_expr);
      emit(&es_bss, "\t.res %d\n", size);
   }

   if (addrspec != NULL) {
      return;
   }

   if (entry->is_absolute_ref && !has_modifier(modifiers, "static")) {
      StmtFixedScratch scratch;
      LValueRef lv;
      bool ok;

      if (is_empty(expression)) {
         return;
      }

      stmt_fixed_scratch_prepare(ctx, size, &scratch);
      stmt_fixed_scratch_activate(ctx, &scratch);
      if (initializer_is_list(unwrap_expr_node(expression)) ||
          declarator_array_count(declarator) > 0 || type_is_aggregate(type)) {
         emit_fill_scratch_bytes(0, 0, size, 0x00);
         ok = compile_initializer_to_scratch(expression, ctx, type, declarator, 0, size);
      }
      else {
         ContextEntry tmp = {
            .name = "$tmp",
            .type = type,
            .declarator = declarator,
            .is_static = false,
            .is_zeropage = false,
            .is_global = false,
            .target_typed = true,
            .pointer_access = entry->pointer_access,
            .offset = 0,
            .size = size
         };
         ok = compile_expr_to_slot(expression, ctx, &tmp);
      }
      stmt_fixed_scratch_deactivate(ctx, &scratch);
      stmt_fixed_scratch_finish(&scratch);
      if (!ok) {
         error_user("[%s:%d.%d] invalid initializer for '%s'", node->file, node->line, node->column, name);
         return;
      }

      lv = (LValueRef){
         .name = entry->name,
         .type = entry->type,
         .declarator = entry->declarator,
         .base_type = entry->type,
         .base_declarator = entry->declarator,
         .is_static = entry->is_static,
         .is_zeropage = entry->is_zeropage,
         .is_global = entry->is_global,
         .is_ref = entry->is_ref,
         .is_absolute_ref = entry->is_absolute_ref,
         .read_expr = entry->read_expr,
         .write_expr = entry->write_expr,
         .has_split_alias_delta = entry->has_split_alias_delta,
         .split_alias_delta = entry->split_alias_delta,
         .offset = entry->offset,
         .size = entry->size
      };
      if (!emit_copy_symbol_to_lvalue(ctx, &lv, scratch.symbol, 0, size)) {
         error_user("[%s:%d.%d] invalid initializer for '%s'", node->file, node->line, node->column, name);
      }
      return;
   }

   if (is_empty(expression) && declaration_const_applies_to_object(modifiers, declarator)) {
      error_user("[%s:%d.%d] 'const' missing initializer", node->file, node->line, node->column);
   }

   {
      char sym[256];
      EmitSink *sink;
      if (modifiers_imply_split_address(modifiers) &&
          has_modifier(modifiers, "static")) {
         if (!entry->read_expr || !*entry->read_expr ||
             !entry->write_expr || !*entry->write_expr) {
            error_unreachable("[%s:%d.%d] split-address static local '%s' has incomplete allocated aliases",
                              node->file, node->line, node->column, name);
         }
         snprintf(sym, sizeof(sym), "%s", entry->read_expr);
      }
      else if (!entry_symbol_name(ctx, entry, sym, sizeof(sym))) {
         error_user("[%s:%d.%d] invalid initializer for '%s'", node->file, node->line, node->column, name);
         return;
      }

      /* Non-static source locals retain automatic initialization semantics,
         but their storage is a fixed per-function symbol. */
      if (!has_modifier(modifiers, "static")) {
         if (!context_local_decl_is_coalesced_return(ctx, node)) {
            if (entry->is_zeropage) {
               char segbuf[512];
               build_activation_storage_segment(segbuf, sizeof(segbuf), ctx, modifiers, "ZEROPAGE");
               sink = &es_zp;
               emit(sink, ".segment \"%s\"\n", segbuf);
            }
            else {
               char segbuf[512];
               build_activation_storage_segment(segbuf, sizeof(segbuf), ctx, modifiers, "BSS");
               sink = &es_bss;
               emit(sink, ".segment \"%s\"\n", segbuf);
            }
            emit(sink, "%s:\n", sym);
            emit(sink, "\t.res %d\n", size);
         }

         if (!is_empty(expression)) {
            bool init_ok;
            if (entry->is_swapram) {
               LValueRef lv = {
                  .name = entry->name,
                  .type = entry->type,
                  .declarator = entry->declarator,
                  .base_type = entry->type,
                  .base_declarator = entry->declarator,
                  .is_static = entry->is_static,
                  .is_zeropage = entry->is_zeropage,
                  .is_global = entry->is_global,
                  .is_ref = entry->is_ref,
                  .is_absolute_ref = entry->is_absolute_ref,
                  .is_swapram = entry->is_swapram,
                  .mem_region_name = entry->mem_region_name,
                  .read_expr = entry->read_expr,
                  .write_expr = entry->write_expr,
                  .has_split_alias_delta = entry->has_split_alias_delta,
                  .split_alias_delta = entry->split_alias_delta,
                  .offset = entry->offset,
                  .size = entry->size
               };
               init_ok = compile_runtime_initializer_to_lvalue(expression, ctx, type, declarator,
                                                                entry->pointer_access, &lv, size);
            }
            else {
               init_ok = compile_runtime_initializer_to_symbol(expression, ctx, type, declarator,
                                                               entry->pointer_access, sym, size,
                                                               !context_local_decl_is_coalesced_return(ctx, node));
            }
            if (!init_ok) {
               error_user("[%s:%d.%d] invalid initializer for '%s'", node->file, node->line, node->column, name);
            }
         }
         return;
      }

      if (is_empty(expression)) {
         if (entry->is_zeropage) {
            char segbuf[256];
            build_named_storage_segment(segbuf, sizeof(segbuf), modifiers, "ZEROPAGE");
            sink = &es_zp;
            emit(sink, ".segment \"%s\"\n", segbuf);
         }
         else {
            char segbuf[256];
            build_named_storage_segment(segbuf, sizeof(segbuf), modifiers, "BSS");
            sink = &es_bss;
            emit(sink, ".segment \"%s\"\n", segbuf);
         }
         emit(sink, "%s:\n", sym);
         emit(sink, "\t.res %d\n", size);
         if (entry->is_swapram) {
            remember_pending_global_init(name, sym, type, declarator, NULL,
                                         size, false, false, true, NULL, NULL);
         }
         return;
      }

      {
         EmitSink init_es = EMIT_INIT;

         /* Static swapram has no startup-visible CPU address.  Reserve the
            storage as BSS and perform its one-time initialization through the
            mapper helper from the translation-unit init function. */
         if (entry->is_swapram) {
            char segbuf[256];
            build_named_storage_segment(segbuf, sizeof(segbuf), modifiers, "BSS");
            sink = &es_bss;
            emit(sink, ".segment \"%s\"\n", segbuf);
            emit(sink, "%s:\n", sym);
            emit(sink, "\t.res %d\n", size);
            remember_pending_global_init(name, sym, type, declarator, expression,
                                         size, false, false, true, NULL, NULL);
            return;
         }

         if (emit_global_initializer(&init_es, type, declarator, expression, size, NULL)) {
            if (entry->is_zeropage) {
               char segbuf[256];
               sink = &es_zpdata;
               build_named_storage_segment(segbuf, sizeof(segbuf), modifiers, "ZEROPAGE");
               emit(sink, ".segment \"%s\"\n", segbuf);
            }
            else if (modifiers_imply_mem_storage(modifiers)) {
               char segbuf[256];
               sink = &es_data;
               build_named_storage_segment(segbuf, sizeof(segbuf), modifiers, "DATA");
               emit(sink, ".segment \"%s\"\n", segbuf);
            }
            else {
               sink = declaration_const_applies_to_object(modifiers, declarator) ? &es_rodata : &es_data;
            }
            emit(sink, "%s:\n", sym);
            emit_sink_append(sink, &init_es);
         }
         else {
            if (entry->is_zeropage) {
               char segbuf[256];
               build_named_storage_segment(segbuf, sizeof(segbuf), modifiers, "ZEROPAGE");
               sink = &es_zp;
               emit(sink, ".segment \"%s\"\n", segbuf);
            }
            else {
               char segbuf[256];
               build_named_storage_segment(segbuf, sizeof(segbuf), modifiers, "BSS");
               sink = &es_bss;
               emit(sink, ".segment \"%s\"\n", segbuf);
            }
            emit(sink, "%s:\n", sym);
            emit(sink, "\t.res %d\n", size);
            if (modifiers_imply_split_address(modifiers)) {
               remember_pending_global_init(name, sym, type, declarator, expression,
                                            size, false, true, false,
                                            entry->read_expr, entry->write_expr);
            }
            else {
               remember_pending_global_init(name, sym, type, declarator, expression,
                                            size, entry->is_zeropage, false, false,
                                            NULL, NULL);
            }
         }
      }
      return;
   }
}



//! @brief Lower do stmt from AST/semantic state into generated assembly or linker-visible metadata.
static void compile_do_stmt(ASTNode *node, Context *ctx) {
   const char *start_label = next_label("do_start");
   const char *cond_label = next_label("do_cond");
   const char *end_label = next_label("do_end");
   const char *named_loop = pending_loop_label_name;
   pending_loop_label_name = NULL;
   if (!start_label || !cond_label || !end_label) {
      free((void *) start_label);
      free((void *) cond_label);
      free((void *) end_label);
      warning("[%s:%d.%d] failed to allocate labels for do statement", node->file, node->line, node->column);
      return;
   }

   emit(&es_code, "%s:\n", start_label);
   push_loop_labels(end_label, cond_label);
   if (named_loop) {
      push_named_loop_labels(named_loop, end_label, cond_label);
   }
   compile_statement_list(node->children[0], ctx);
   emit(&es_code, "%s:\n", cond_label);
   {
      bool bound_truth = false;
      bool bound_condition = optimizer_bound_condition_truth(node->children[1], ctx,
                                                             &bound_truth);
      bool direct_incdec = !bound_condition &&
         compile_direct_u8_incdec_branch_true(node->children[1], ctx, start_label);
      if (!bound_condition && !direct_incdec &&
          !compile_condition_branch_false(node->children[1], ctx, end_label)) {
         error_user("[%s:%d.%d] invalid do/while condition", node->file, node->line, node->column);
      }
      if (!direct_incdec && (!bound_condition || bound_truth))
         emit(&es_code, "    jmp %s\n", start_label);
   }
   emit(&es_code, "%s:\n", end_label);
   pop_loop_labels();
   if (named_loop) {
      pop_named_loop_labels();
   }

   free((void *) start_label);
   free((void *) cond_label);
   free((void *) end_label);
}

//! @brief Lower label stmt from AST/semantic state into generated assembly or linker-visible metadata.
static bool compile_discarded_word_incdec(ASTNode *stmt, Context *ctx);

static void compile_label_stmt(ASTNode *node, Context *ctx) {
   char label[512];
   char base[384];

   snprintf(base, sizeof(base), "user_%s", node->children[0]->strval);
   format_context_local_label(ctx, base, label, sizeof(label));
   emit(&es_code, "%s:\n", label);
   if (node->count > 1) {
      ASTNode *stmt = node->children[1];
      const char *saved_pending = pending_loop_label_name;
      if (!strcmp(stmt->name, "while_stmt") || !strcmp(stmt->name, "for_stmt") || !strcmp(stmt->name, "do_stmt") || !strcmp(stmt->name, "switch_stmt")) {
         pending_loop_label_name = node->children[0]->strval;
      }
      if (!strcmp(stmt->name, "return_stmt")) {
         compile_return_stmt(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "expr") || !strcmp(stmt->name, "assign_expr")) {
         if (!compile_discarded_word_incdec(stmt, ctx)) compile_expr(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "if_stmt")) {
         compile_if_stmt(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "while_stmt")) {
         compile_while_stmt(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "for_stmt")) {
         compile_for_stmt(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "do_stmt")) {
         compile_do_stmt(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "break_stmt")) {
         compile_break_stmt(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "continue_stmt")) {
         compile_continue_stmt(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "goto_stmt")) {
         compile_goto_stmt(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "switch_stmt")) {
         compile_switch_stmt(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "label_stmt")) {
         compile_label_stmt(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "defdecl_stmt")) {
         ASTNode *list;
         if (stmt->count == 3) {
            error_user("[%s:%d.%d] function definition is not allowed inside a function body",
                       stmt->file, stmt->line, stmt->column);
         }
         list = stmt->children[0];
         for (int j = 0; j < list->count; j++) {
            compile_local_decl_item(list->children[j], ctx);
         }
      }
      else if (!strcmp(stmt->name, "asm_stmt")) {
         compile_asm_stmt(stmt, ctx);
      }
      else if (!strcmp(stmt->name, "statement_list")) {
         compile_statement_list(stmt, ctx);
      }
      else if (is_empty(stmt) || !strcmp(stmt->name, "empty")) {
         /* labeled empty statement: no-op */
      }
      else {
         error_user("[%s:%d.%d] unsupported labeled statement '%s'", stmt->file, stmt->line, stmt->column, stmt->name);
      }
      pending_loop_label_name = saved_pending;
   }
}

//! @brief Lower goto stmt from AST/semantic state into generated assembly or linker-visible metadata.
static void compile_goto_stmt(ASTNode *node, Context *ctx) {
   if (node->count > 0 && !is_empty(node->children[0])) {
      char label[512];
      char base[384];
      snprintf(base, sizeof(base), "user_%s", node->children[0]->strval);
      format_context_local_label(ctx, base, label, sizeof(label));
      emit(&es_code, "    jmp %s\n", label);
   }
}

typedef struct {
   long long low;
   long long high;
} SwitchCaseSpan;

//! @brief Reject invalid switch labels before either lowering path emits code.
static void validate_switch_case_labels(const ASTNode *node, const ASTNode *sections,
                                        const ASTNode *type, Context *ctx) {
   SwitchCaseSpan *spans;
   int span_count = 0;
   bool seen_default = false;
   int section_count = sections ? sections->count : 0;

   spans = (SwitchCaseSpan *)calloc((size_t)(section_count > 0 ? section_count : 1),
                                    sizeof(*spans));
   if (!spans) {
      error_unreachable("out of memory");
   }

   for (int i = 0; i < section_count; ++i) {
      ASTNode *section = sections->children[i];
      ASTNode *case_expr = section && section->count > 0 ? section->children[0] : NULL;
      ASTNode *low;
      ASTNode *high;
      InitConstValue low_value = {0};
      InitConstValue high_value = {0};
      bool has_high;
      long long low_number;
      long long high_number;

      if (!case_expr || is_empty(case_expr)) {
         ASTNode *at = case_expr ? case_expr : section;
         if (seen_default) {
            error_user("[%s:%d.%d] multiple 'default' labels in switch",
                       at ? at->file : node->file, at ? at->line : node->line,
                       at ? at->column : node->column);
         }
         seen_default = true;
         continue;
      }
      if (strcmp(case_expr->name, "case_choice") || case_expr->count <= 0) {
         continue;
      }

      low = case_expr->children[0];
      high = case_expr->count > 1 ? case_expr->children[1] : NULL;
      has_high = high && !is_empty(high);
      if (!low || !eval_constant_initializer_expr_in_scope(low, ctx, &low_value) ||
          low_value.kind != INIT_CONST_INT) {
         continue;
      }
      if (has_high &&
          (!eval_constant_initializer_expr_in_scope(high, ctx, &high_value) ||
           high_value.kind != INIT_CONST_INT)) {
         continue;
      }

      low_number = low_value.i;
      high_number = has_high ? high_value.i : low_number;
      if (type && type_is_promotable_integer(type)) {
         if (!integer_value_fits_type(low_number, type)) {
            error_user("[%s:%d.%d] case value %lld is outside the range of '%s'",
                       case_expr->file, case_expr->line, case_expr->column,
                       low_number, type_name_from_node(type));
         }
         if (has_high && !integer_value_fits_type(high_number, type)) {
            error_user("[%s:%d.%d] case value %lld is outside the range of '%s'",
                       case_expr->file, case_expr->line, case_expr->column,
                       high_number, type_name_from_node(type));
         }
      }
      if (high_number < low_number) {
         long long swap = low_number;
         low_number = high_number;
         high_number = swap;
      }

      for (int j = 0; j < span_count; ++j) {
         if (low_number <= spans[j].high && spans[j].low <= high_number) {
            if (low_number == high_number) {
               error_user("[%s:%d.%d] duplicate case value %lld in switch",
                          case_expr->file, case_expr->line, case_expr->column,
                          low_number);
            }
            error_user("[%s:%d.%d] case range overlaps a previous case in switch",
                       case_expr->file, case_expr->line, case_expr->column);
         }
      }
      spans[span_count].low = low_number;
      spans[span_count].high = high_number;
      span_count++;
   }
   free(spans);
}

//! @brief Lower the common direct-byte/constant-case switch without statement scratch.
static bool compile_direct_u8_switch_stmt(ASTNode *node, Context *ctx,
                                          const char *named_loop) {
   ASTNode *expr;
   ASTNode *sections;
   const ASTNode *type;
   LValueRef source;
   const char *cleanup_label = NULL;
   const char *end_label = NULL;
   const char *default_label = NULL;
   const char **case_labels = NULL;
   unsigned char *case_values = NULL;
   int section_count;
   bool ok = false;

   if (!node || node->count < 2) {
      return false;
   }
   expr = (ASTNode *)unwrap_expr_node(node->children[0]);
   sections = node->children[1];
   if (!expr || !sections || is_empty(sections) || sections->count <= 0 ||
       expr_value_size(expr, ctx) != 1) {
      return false;
   }
   type = expr_value_type(expr, ctx);
   if (!resolve_lvalue(ctx, expr, &source) || source.size != 1 ||
       source.is_bitfield || source.indirect || source.needs_runtime_address ||
       !(source.is_absolute_ref || source.is_static || source.is_zeropage || source.is_global) ||
       (source.is_absolute_ref && (!source.read_expr || !*source.read_expr))) {
      return false;
   }

   section_count = sections->count;
   case_values = calloc((size_t)section_count, sizeof(*case_values));
   case_labels = calloc((size_t)section_count, sizeof(*case_labels));
   if (!case_values || !case_labels) {
      error_unreachable("out of memory");
   }

   /* Validate the complete dispatch before emitting anything. Ranges and
      nonconstant case expressions stay on the established generic path. */
   for (int i = 0; i < section_count; i++) {
      ASTNode *section = sections->children[i];
      ASTNode *case_expr = section && section->count > 0 ? section->children[0] : NULL;
      ASTNode *low;
      ASTNode *high;
      InitConstValue value = {0};

      if (!case_expr || is_empty(case_expr)) {
         continue;
      }
      if (strcmp(case_expr->name, "case_choice") || case_expr->count <= 0) {
         goto out;
      }
      low = case_expr->children[0];
      high = case_expr->count > 1 ? case_expr->children[1] : NULL;
      if (!low || (high && !is_empty(high)) ||
          !eval_constant_initializer_expr(low, &value) ||
          value.kind != INIT_CONST_INT || !integer_value_fits_type(value.i, type) ||
          !encode_integer_initializer_value(value.i, &case_values[i], 1, type)) {
         goto out;
      }
   }

   cleanup_label = next_label("switch_cleanup");
   end_label = next_label("switch_end");
   if (!cleanup_label || !end_label) {
      warning("[%s:%d.%d] switch label generation failed", node->file, node->line, node->column);
      goto out;
   }
   for (int i = 0; i < section_count; i++) {
      ASTNode *section = sections->children[i];
      ASTNode *case_expr = section && section->count > 0 ? section->children[0] : NULL;
      case_labels[i] = next_label("case");
      if (!case_labels[i]) {
         warning("[%s:%d.%d] switch case label generation failed", node->file, node->line, node->column);
         goto out;
      }
      if (!case_expr || is_empty(case_expr)) {
         default_label = case_labels[i];
      }
   }

   emit_lvalue_semantic_use(ctx, &source, "read");
   if (!emit_load_direct_byte_lvalue_to_a(ctx, &source)) {
      goto out;
   }
   for (int i = 0; i < section_count; i++) {
      ASTNode *section = sections->children[i];
      ASTNode *case_expr = section && section->count > 0 ? section->children[0] : NULL;
      if (!case_expr || is_empty(case_expr)) {
         continue;
      }
      emit(&es_code, "    cmp #$%02x\n", (unsigned)case_values[i]);
      emit(&es_code, "    beq %s\n", case_labels[i]);
   }
   emit(&es_code, "    jmp %s\n", default_label ? default_label : cleanup_label);

   push_loop_labels(cleanup_label, current_continue_label());
   if (named_loop) {
      push_named_loop_labels(named_loop, cleanup_label, current_continue_label());
   }
   for (int i = 0; i < section_count; i++) {
      ASTNode *section = sections->children[i];
      ASTNode *body = section && section->count > 1 ? section->children[1] : NULL;
      emit(&es_code, "%s:\n", case_labels[i]);
      if (body && !is_empty(body)) {
         compile_statement_list(body, ctx);
      }
   }
   pop_loop_labels();
   if (named_loop) {
      pop_named_loop_labels();
   }
   emit(&es_code, "%s:\n", cleanup_label);
   emit(&es_code, "%s:\n", end_label);
   ok = true;

out:
   if (case_labels) {
      for (int i = 0; i < section_count; i++) {
         free((void *)case_labels[i]);
      }
   }
   free(case_values);
   free(case_labels);
   free((void *)cleanup_label);
   free((void *)end_label);
   return ok;
}

//! @brief Lower switch stmt from AST/semantic state into generated assembly or linker-visible metadata.
static void compile_switch_stmt(ASTNode *node, Context *ctx) {
   const char *named_loop = pending_loop_label_name;
   ASTNode *expr;
   ASTNode *sections;
   const ASTNode *type;
   int size;
   int compare_size;
   StmtFixedScratch scratch;
   ContextEntry lhs;
   ContextEntry rhs;
   const char *cleanup_label;
   const char *default_label = NULL;
   const char *end_label = NULL;
   const char **case_labels = NULL;
   int section_count;

   pending_loop_label_name = NULL;

   if (!node || node->count < 2) {
      return;
   }

   expr = node->children[0];
   sections = node->children[1];
   if (!sections || is_empty(sections) || sections->count <= 0) {
      return;
   }

   type = expr_value_type(expr, ctx);
   validate_switch_case_labels(node, sections, type, ctx);

   if (compile_direct_u8_switch_stmt(node, ctx, named_loop)) {
      return;
   }

   size = expr_value_size(expr, ctx);
   if (size <= 0) {
      size = 1;
   }
   compare_size = size * 2;
   lhs = (ContextEntry){ .name = "$lhs", .type = type, .declarator = NULL, .is_static = false, .is_zeropage = false, .is_global = false, .offset = 0, .size = size };
   rhs = (ContextEntry){ .name = "$rhs", .type = type, .declarator = NULL, .is_static = false, .is_zeropage = false, .is_global = false, .offset = size, .size = size };
   cleanup_label = next_label("switch_cleanup");
   end_label = next_label("switch_end");
   if (!cleanup_label || !end_label) {
      free((void *) cleanup_label);
      free((void *) end_label);
      warning("[%s:%d.%d] switch label generation failed", node->file, node->line, node->column);
      return;
   }

   section_count = sections->count;
   case_labels = calloc((size_t)section_count, sizeof(*case_labels));
   if (!case_labels) {
      free((void *) cleanup_label);
      free((void *) end_label);
      error_unreachable("out of memory");
   }

   stmt_fixed_scratch_prepare(ctx, compare_size, &scratch);
   stmt_fixed_scratch_activate(ctx, &scratch);
   if (!compile_expr_to_slot(expr, ctx, &lhs)) {
      stmt_fixed_scratch_deactivate(ctx, &scratch);
      stmt_fixed_scratch_finish(&scratch);
      error_user("[%s:%d.%d] invalid switch expression", node->file, node->line, node->column);
      free(case_labels);
      free((void *) cleanup_label);
      free((void *) end_label);
      return;
   }
   stmt_fixed_scratch_deactivate(ctx, &scratch);

   for (int i = 0; i < section_count; i++) {
      ASTNode *section = sections->children[i];
      case_labels[i] = next_label("case");
      if (!case_labels[i]) {
         warning("[%s:%d.%d] switch case label generation failed", node->file, node->line, node->column);
         default_label = cleanup_label;
         break;
      }
      if (section->children[0] && is_empty(section->children[0])) {
         default_label = case_labels[i];
      }
   }

   for (int i = 0; i < section_count; i++) {
      ASTNode *section = sections->children[i];
      ASTNode *case_expr = section->children[0];
      if (!case_labels[i] || (case_expr && is_empty(case_expr))) {
         continue;
      }

      if (!strcmp(case_expr->name, "case_choice")) {
         ASTNode *low = case_expr->count > 0 ? case_expr->children[0] : NULL;
         ASTNode *high = case_expr->count > 1 ? case_expr->children[1] : NULL;

         if (!low) {
            error_unreachable("[%s:%d.%d] malformed case label", case_expr->file, case_expr->line, case_expr->column);
            continue;
         }

         if (!high) {
            stmt_fixed_scratch_activate(ctx, &scratch);
            if (!compile_constant_expr_to_slot(low, ctx, &rhs) &&
                !compile_expr_to_slot(low, ctx, &rhs)) {
               stmt_fixed_scratch_deactivate(ctx, &scratch);
               error_user("[%s:%d.%d] invalid case expression", low->file, low->line, low->column);
               continue;
            }
             emit_fixed_compare_scratch(type, "==", lhs.offset, rhs.offset, size, false);
            stmt_fixed_scratch_deactivate(ctx, &scratch);
            emit(&es_code, "    bne %s\n", case_labels[i]);
            continue;
         }

         {
            InitConstValue low_value = {0};
            InitConstValue high_value = {0};
            bool swapped = false;
            ASTNode *ordered_low = low;
            ASTNode *ordered_high = high;
            const char *skip_label = next_label("case_skip");

            if (!skip_label) {
               warning("[%s:%d.%d] switch case label generation failed", case_expr->file, case_expr->line, case_expr->column);
               continue;
            }

            if (eval_constant_initializer_expr(low, &low_value) &&
                eval_constant_initializer_expr(high, &high_value) &&
                low_value.kind == high_value.kind) {
               if (low_value.kind == INIT_CONST_INT && low_value.i > high_value.i) {
                  swapped = true;
                  ordered_low = high;
                  ordered_high = low;
               }
            }

            if (swapped) {
               warning("[%s:%d.%d] case range bounds were reversed; compiling as the inclusive range in ascending order",
                       section->file, section->line, section->column);
            }

            stmt_fixed_scratch_activate(ctx, &scratch);
            if (!compile_constant_expr_to_slot(ordered_low, ctx, &rhs) &&
                !compile_expr_to_slot(ordered_low, ctx, &rhs)) {
               stmt_fixed_scratch_deactivate(ctx, &scratch);
               free((void *) skip_label);
               error_user("[%s:%d.%d] invalid case range start", ordered_low->file, ordered_low->line, ordered_low->column);
               continue;
            }
             /* The selector is the RHS here and remains live across cases. */
             emit_fixed_compare_scratch(type, "<=", rhs.offset, lhs.offset, size, true);
            stmt_fixed_scratch_deactivate(ctx, &scratch);
            emit(&es_code, "    beq %s\n", skip_label);

            stmt_fixed_scratch_activate(ctx, &scratch);
            if (!compile_constant_expr_to_slot(ordered_high, ctx, &rhs) &&
                !compile_expr_to_slot(ordered_high, ctx, &rhs)) {
               stmt_fixed_scratch_deactivate(ctx, &scratch);
               free((void *) skip_label);
               error_user("[%s:%d.%d] invalid case range end", ordered_high->file, ordered_high->line, ordered_high->column);
               continue;
            }
             emit_fixed_compare_scratch(type, "<=", lhs.offset, rhs.offset, size, false);
            stmt_fixed_scratch_deactivate(ctx, &scratch);
            emit(&es_code, "    bne %s\n", case_labels[i]);
            emit(&es_code, "%s:\n", skip_label);
            free((void *) skip_label);
            continue;
         }
      }

      stmt_fixed_scratch_activate(ctx, &scratch);
      if (!compile_expr_to_slot(case_expr, ctx, &rhs)) {
         stmt_fixed_scratch_deactivate(ctx, &scratch);
         error_user("[%s:%d.%d] invalid case expression", case_expr->file, case_expr->line, case_expr->column);
         continue;
      }
       emit_fixed_compare_scratch(type, "==", lhs.offset, rhs.offset, size, false);
      stmt_fixed_scratch_deactivate(ctx, &scratch);
      emit(&es_code, "    bne %s\n", case_labels[i]);
   }

   emit(&es_code, "    jmp %s\n", default_label ? default_label : cleanup_label);

   push_loop_labels(cleanup_label, current_continue_label());
   if (named_loop) {
      push_named_loop_labels(named_loop, cleanup_label, current_continue_label());
   }
   for (int i = 0; i < section_count; i++) {
      ASTNode *section = sections->children[i];
      ASTNode *body = (section->count > 1) ? section->children[1] : NULL;
      if (!case_labels[i]) {
         continue;
      }
      emit(&es_code, "%s:\n", case_labels[i]);
      if (body && !is_empty(body)) {
         compile_statement_list(body, ctx);
      }
   }
   pop_loop_labels();
   if (named_loop) {
      pop_named_loop_labels();
   }

   emit(&es_code, "%s:\n", cleanup_label);
   emit(&es_code, "%s:\n", end_label);
   stmt_fixed_scratch_finish(&scratch);

   for (int i = 0; i < section_count; i++) {
      free((void *) case_labels[i]);
   }
   free(case_labels);
   free((void *) cleanup_label);
   free((void *) end_label);
}

//! @brief Lower return stmt from AST/semantic state into generated assembly or linker-visible metadata.
static void compile_return_stmt(ASTNode *node, Context *ctx) {
   ContextEntry *ret = (ContextEntry *) set_get(ctx->vars, "$$");
   ASTNode *expr = (node->count > 0) ? node->children[0] : NULL;
   const char *return_label = (ctx && ctx->return_label) ? ctx->return_label : "@fini";

   if (!expr || is_empty(expr)) {
      /* Out-of-line functions have no dynamic epilogue: @fini is literally
         RTS (main is the reset tail).  Inline expansions use a distinct
         convergence label and therefore retain the jump. */
      if (ctx && ctx->return_label && !strcmp(ctx->return_label, "@fini") &&
          ctx->name && strcmp(ctx->name, "main"))
         emit(&es_code, "    rts\n");
      else
         emit(&es_code, "    jmp %s\n", return_label);
      return;
   }

   if (!ret) {
      error_user("[%s:%d.%d] void function cannot return a value", node->file, node->line, node->column);
   }

   if (!context_return_expr_is_coalesced_local(ctx, expr) &&
       !compile_expr_to_return_object(expr, ctx, ret)) {
      error_user("[%s:%d.%d] invalid return expression", node->file, node->line, node->column);
   }
   emit(&es_code, "    jmp %s\n", return_label);
}


typedef enum InlineAsmRefAccess {
   INLINE_ASM_REF_UNKNOWN = 0,
   INLINE_ASM_REF_READ,
   INLINE_ASM_REF_WRITE,
   INLINE_ASM_REF_READ_WRITE,
   INLINE_ASM_REF_ADDRESS
} InlineAsmRefAccess;

//! @brief Return whether a byte may begin an inline-assembly identifier token.
static bool inline_asm_identifier_start(unsigned char c) {
   return c == '_' || c == '$' || c >= 0x80 || isalpha(c);
}

//! @brief Return whether a byte may continue an inline-assembly identifier token.
static bool inline_asm_identifier_continue(unsigned char c) {
   return inline_asm_identifier_start(c) || isdigit(c);
}

//! @brief Classify how an inline-assembly opcode accesses its memory operand.
static InlineAsmRefAccess inline_asm_opcode_access(const char *mnemonic) {
   static const char *const read_ops[] = {
      "ADC", "AND", "BIT", "CMP", "CPX", "CPY", "EOR", "LDA", "LDX", "LDY", "ORA", "SBC",
      "ALR", "ANC", "ARR", "AXS", "LAS", "LAX", NULL
   };
   static const char *const write_ops[] = {
      "STA", "STX", "STY", "AHX", "SAX", "SHX", "SHY", "TAS", NULL
   };
   static const char *const read_write_ops[] = {
      "ASL", "DEC", "INC", "LSR", "ROL", "ROR", "DCP", "ISC", "ISB", "RLA", "RRA", "SLO", "SRE", NULL
   };
   static const char *const address_ops[] = {
      "BCC", "BCS", "BEQ", "BMI", "BNE", "BPL", "BRA", "BVC", "BVS", "JMP", "JSR", NULL
   };

   for (int i = 0; read_ops[i]; i++) {
      if (!strcmp(mnemonic, read_ops[i])) {
         return INLINE_ASM_REF_READ;
      }
   }
   for (int i = 0; write_ops[i]; i++) {
      if (!strcmp(mnemonic, write_ops[i])) {
         return INLINE_ASM_REF_WRITE;
      }
   }
   for (int i = 0; read_write_ops[i]; i++) {
      if (!strcmp(mnemonic, read_write_ops[i])) {
         return INLINE_ASM_REF_READ_WRITE;
      }
   }
   for (int i = 0; address_ops[i]; i++) {
      if (!strcmp(mnemonic, address_ops[i])) {
         return INLINE_ASM_REF_ADDRESS;
      }
   }
   return INLINE_ASM_REF_UNKNOWN;
}

//! @brief Resolve a source identifier to an absolute external binding visible at an inline-assembly statement.
//! @brief Record a writable file-scope object use found inside inline assembly.
static void inline_asm_note_phase_use(Context *ctx, const char *name) {
   const ASTNode *global;
   ContextEntry entry;
   char symbol[256];

   if (!name || !*name)
      return;
   global = global_decl_lookup(name);
   if (!global || !init_context_entry_from_global_decl(&entry, name, global) ||
       entry.is_absolute_ref)
      return;
   if (!format_user_asm_symbol(name, symbol, sizeof(symbol)))
      return;
   emit_phase_use_metadata(symbol, ctx ? ctx->phase_mask : 0);
}

static bool inline_asm_lookup_absolute_ref(const ContextEntry *local, const char *name,
                                           ContextEntry *out) {
   const ASTNode *global;

   if (!name || !*name || !out) {
      return false;
   }

   if (local) {
      if (!local->is_absolute_ref) return false;
      *out = *local;
      return true;
   }

   global = global_decl_lookup(name);
   return global && init_context_entry_from_global_decl(out, name, global) && out->is_absolute_ref;
}

//! @brief Select the legal address expression for one inline-assembly absolute-binding use.
static const char *inline_asm_ref_address(const ASTNode *node, const char *mnemonic,
                                          InlineAsmRefAccess access, const ContextEntry *entry,
                                          char *buf, size_t buf_size) {
   char read_buf[256];
   char write_buf[256];
   const char *read_expr = (entry && entry->read_expr && *entry->read_expr)
      ? assembler_address_expr(entry->read_expr, read_buf, sizeof(read_buf)) : NULL;
   const char *write_expr = (entry && entry->write_expr && *entry->write_expr)
      ? assembler_address_expr(entry->write_expr, write_buf, sizeof(write_buf)) : NULL;

   switch (access) {
      case INLINE_ASM_REF_READ:
         if (!read_expr) {
            error_user("[%s:%d.%d] inline asm '%s' reads from write-only absolute binding '%s'",
                       node->file, node->line, node->column, mnemonic, entry->name);
         }
         snprintf(buf, buf_size, "%s", read_expr);
         return buf;

      case INLINE_ASM_REF_WRITE:
         if (!write_expr) {
            error_user("[%s:%d.%d] inline asm '%s' writes to read-only absolute binding '%s'",
                       node->file, node->line, node->column, mnemonic, entry->name);
         }
         snprintf(buf, buf_size, "%s", write_expr);
         return buf;

      case INLINE_ASM_REF_READ_WRITE:
         if (!read_expr || !write_expr) {
            error_user("[%s:%d.%d] inline asm read-modify-write '%s' requires both read and write addresses for ref '%s'",
                       node->file, node->line, node->column, mnemonic, entry->name);
         }
         if (strcmp(read_expr, write_expr)) {
            error_user("[%s:%d.%d] inline asm read-modify-write '%s' cannot use split-address absolute binding '%s' (%s read, %s write)",
                       node->file, node->line, node->column, mnemonic, entry->name, read_expr, write_expr);
         }
         snprintf(buf, buf_size, "%s", read_expr);
         return buf;

      case INLINE_ASM_REF_ADDRESS:
         if (!read_expr || !write_expr || strcmp(read_expr, write_expr)) {
            error_user("[%s:%d.%d] inline asm address use of ref '%s' requires one identical read/write address",
                       node->file, node->line, node->column, entry->name);
         }
         snprintf(buf, buf_size, "%s", read_expr);
         return buf;

      case INLINE_ASM_REF_UNKNOWN:
      default:
         error_user("[%s:%d.%d] inline asm opcode '%s' has unknown ref access semantics for '%s'",
                    node->file, node->line, node->column, mnemonic, entry->name);
   }
}

//! @brief Append bytes to a dynamically grown inline-assembly rewrite buffer.
static void inline_asm_append(char **buf, size_t *len, size_t *cap, const char *text, size_t text_len) {
   size_t needed = *len + text_len + 1;
   if (needed > *cap) {
      size_t new_cap = *cap ? *cap : 128;
      while (new_cap < needed) {
         new_cap *= 2;
      }
      char *grown = realloc(*buf, new_cap);
      if (!grown) {
         free(*buf);
         error_unreachable("out of memory rewriting inline asm");
      }
      *buf = grown;
      *cap = new_cap;
   }
   memcpy(*buf + *len, text, text_len);
   *len += text_len;
   (*buf)[*len] = '\0';
}

//! @brief Resolve absolute-binding source names in one inline assembly statement.
static char *rewrite_inline_asm_refs(const ASTNode *node, Context *ctx, const char *line) {
   const char *p = line;
   const char *mnemonic_start;
   const char *mnemonic_end;
   const char *operand_start;
   char mnemonic[32];
   size_t mnemonic_len;
   InlineAsmRefAccess access;
   bool enum_value_operand;
   char *out = NULL;
   size_t out_len = 0;
   size_t out_cap = 0;
   char quote = '\0';

   while (isspace((unsigned char)*p)) {
      p++;
   }
   mnemonic_start = p;
   while (*p && !isspace((unsigned char)*p)) {
      p++;
   }
   mnemonic_end = p;

   /* Permit an assembler label before the instruction on the same line. */
   if (mnemonic_end > mnemonic_start && mnemonic_end[-1] == ':') {
      while (isspace((unsigned char)*p)) {
         p++;
      }
      if (!*p) {
         return strdup(line);
      }
      mnemonic_start = p;
      while (*p && !isspace((unsigned char)*p)) {
         p++;
      }
      mnemonic_end = p;
   }

   mnemonic_len = (size_t)(mnemonic_end - mnemonic_start);
   if (mnemonic_len == 0 || mnemonic_len >= sizeof(mnemonic)) {
      return strdup(line);
   }
   for (size_t i = 0; i < mnemonic_len; i++) {
      unsigned char c = (unsigned char)mnemonic_start[i];
      if (c == '.') {
         mnemonic_len = i;
         break;
      }
      mnemonic[i] = (char)toupper(c);
   }
   mnemonic[mnemonic_len] = '\0';
   operand_start = mnemonic_end;
   while (isspace((unsigned char)*operand_start)) {
      operand_start++;
   }

   access = inline_asm_opcode_access(mnemonic);
   if (*operand_start == '#') {
      access = INLINE_ASM_REF_ADDRESS;
   }
   /* Enum values are compile-time integers, not addresses. Resolve them only
      in explicit immediate/value contexts; ordinary assembler labels and
      memory operands retain their existing namespace and meaning. */
   enum_value_operand = *operand_start == '#' || *operand_start == '=';

   inline_asm_append(&out, &out_len, &out_cap, line, (size_t)(operand_start - line));
   p = operand_start;
   while (*p) {
      if (quote) {
         inline_asm_append(&out, &out_len, &out_cap, p, 1);
         if (*p == '\\' && p[1]) {
            p++;
            inline_asm_append(&out, &out_len, &out_cap, p, 1);
         }
         else if (*p == quote) {
            quote = '\0';
         }
         p++;
         continue;
      }
      if (*p == '\'' || *p == '"') {
         quote = *p;
         inline_asm_append(&out, &out_len, &out_cap, p, 1);
         p++;
         continue;
      }
      if (*p == ';') {
         inline_asm_append(&out, &out_len, &out_cap, p, strlen(p));
         break;
      }
      if (inline_asm_identifier_start((unsigned char)*p)) {
         const char *start = p;
         ContextEntry entry;
         char name[256];
         size_t name_len;
         char address[256];
         const char *replacement;

         while (inline_asm_identifier_continue((unsigned char)*p)) {
            p++;
         }
         name_len = (size_t)(p - start);
         if (name_len >= sizeof(name)) {
            inline_asm_append(&out, &out_len, &out_cap, start, name_len);
            continue;
         }
         memcpy(name, start, name_len);
         name[name_len] = '\0';

         /* @name is an assembler-local label, never a source ref identifier. */
         if (start > operand_start && start[-1] == '@') {
            inline_asm_append(&out, &out_len, &out_cap, start, name_len);
            continue;
         }

          const char *bound = asm_visible_local_name(node, name);
          if (!bound && !strcmp(name, "$$")) bound = name;
          ContextEntry *local = bound ? ctx_lookup(ctx, bound) : NULL;
          if (enum_value_operand && !local && !global_decl_lookup(name)) {
            ASTNode *enumerator = get_enumname_node(name);
            long long value;
            if (enumerator && enumerator->count >= 2 &&
                expr_is_integer_constant_expr(enumerator->children[1], &value) &&
                !type_is_bcd_integer(expr_value_type(enumerator->children[1], ctx))) {
               snprintf(address, sizeof(address), "{%lld}", value);
               inline_asm_append(&out, &out_len, &out_cap, address, strlen(address));
               continue;
            }
         }

          if (!local || !local->is_absolute_ref) inline_asm_note_phase_use(ctx, name);

          if (!inline_asm_lookup_absolute_ref(local, name, &entry)) {
            inline_asm_append(&out, &out_len, &out_cap, start, name_len);
            continue;
         }

         replacement = inline_asm_ref_address(node, mnemonic, access, &entry, address, sizeof(address));
         if (vcsc_is_bankaddr(replacement)) {
            const char *end = p;
            while (isspace((unsigned char)*end)) ++end;
            if (start != operand_start || (*end && *end != ';') ||
                access == INLINE_ASM_REF_ADDRESS)
               error_user("[%s:%d.%d] bank-dependent binding '%s' requires a direct inline asm memory operand",
                          node->file, node->line, node->column, name);
         }
         inline_asm_append(&out, &out_len, &out_cap, replacement, strlen(replacement));
         continue;
      }
      inline_asm_append(&out, &out_len, &out_cap, p, 1);
      p++;
   }

   if (!out) {
      return strdup(line);
   }
   return out;
}

//! @brief Find a C goto/label spelling without matching assembler text or identifiers.
static bool inline_c_label_use(const ASTNode *node, const char *kind,
                                const char *name, size_t length) {
   if (!node) return false;
   if (!strcmp(node->name, kind) && node->count >= 1 && node->children[0] &&
       node->children[0]->strval && strlen(node->children[0]->strval) == length &&
       !memcmp(node->children[0]->strval, name, length)) return true;
   for (int i = 0; i < node->count; ++i)
      if (inline_c_label_use(node->children[i], kind, name, length)) return true;
   return false;
}

//! @brief Detect an assembler-owned label definition before bridging a C label.
//! Ignore quoted strings and comments; a private @user_name definition must
//! retain its assembly namespace even when a C name label also exists.
static bool inline_asm_defines_label(const ASTNode *node, const char *name, size_t length) {
   if (!node) return false;
   if (node->kind == AST_ASM && node->strval) {
      const char *p = node->strval;
      char quote = '\0';
      while (*p) {
         if (quote) {
            if (*p == '\\' && p[1]) p++;
            else if (*p == quote) quote = '\0';
         }
         else if (*p == '\'' || *p == '"') quote = *p;
         else if (*p == ';') {
            while (*p && *p != '\n') p++;
            if (!*p) break;
         }
         else if (*p == '@' &&
                  (p == node->strval || !inline_asm_identifier_continue((unsigned char)p[-1]))) {
            const char *end = p + 1;
            while (inline_asm_identifier_continue((unsigned char)*end)) end++;
            if ((size_t)(end - p - 1) == length && !memcmp(p + 1, name, length)) {
               while (*end == ' ' || *end == '\t') end++;
               if (*end == ':' || *end == '=') return true;
            }
         }
         p++;
      }
   }
   for (int i = 0; i < node->count; ++i)
      if (inline_asm_defines_label(node->children[i], name, length)) return true;
   return false;
}

//! @brief Reject a C goto whose target has neither a C label nor an inline asm label.
static void validate_goto_targets_in(const ASTNode *node, const ASTNode *root) {
   if (!node) return;
   if (!strcmp(node->name, "goto_stmt") && node->count >= 1 && node->children[0] &&
       node->children[0]->strval) {
      const char *name = node->children[0]->strval;
      size_t length = strlen(name);
      char asm_name[512];
      snprintf(asm_name, sizeof(asm_name), "user_%s", name);
      if (!inline_c_label_use(root, "label_stmt", name, length) &&
          !inline_asm_defines_label(root, asm_name, strlen(asm_name))) {
         error_user("[%s:%d.%d] goto target '%s' is not defined",
                    node->file, node->line, node->column, name);
      }
   }
   for (int i = 0; i < node->count; ++i)
      validate_goto_targets_in(node->children[i], root);
}

//! @brief Validate all C goto targets in one function body before lowering.
void validate_function_goto_targets(ASTNode *body) {
   validate_goto_targets_in(body, body);
}

//! @brief Give assembler-local labels inside one inline expansion a call-site prefix.
static char *rewrite_inline_asm_local_labels(const Context *ctx, const char *line) {
   const char *p = line;
   char *out = NULL;
   size_t out_len = 0;
   size_t out_cap = 0;
   char quote = '\0';

   if (!ctx || !ctx->inline_label_prefix || !*ctx->inline_label_prefix || !line) {
      return strdup(line ? line : "");
   }

   while (*p) {
      if (quote) {
         inline_asm_append(&out, &out_len, &out_cap, p, 1);
         if (*p == '\\' && p[1]) {
            p++;
            inline_asm_append(&out, &out_len, &out_cap, p, 1);
         }
         else if (*p == quote) {
            quote = '\0';
         }
         p++;
         continue;
      }
      if (*p == '\'' || *p == '"') {
         quote = *p;
         inline_asm_append(&out, &out_len, &out_cap, p, 1);
         p++;
         continue;
      }
      if (*p == ';') {
         inline_asm_append(&out, &out_len, &out_cap, p, strlen(p));
         break;
      }
      if (*p == '@' && inline_asm_identifier_start((unsigned char)p[1]) &&
          (p == line || (!inline_asm_identifier_continue((unsigned char)p[-1]) && p[-1] != '?'))) {
         const char *name_start = p + 1;
         const char *name_end = name_start;
         char prefix[320];

         while (inline_asm_identifier_continue((unsigned char)*name_end)) {
            name_end++;
         }
          /* Bridge both C gotos to assembly definitions and assembly references
             to real C labels. An assembly definition with the same spelling
             always keeps the private namespace when a real C label exists. */
          size_t length = (size_t)(name_end - name_start);
          bool bridge = length > 5 && !strncmp(name_start, "user_", 5) &&
             ((inline_c_label_use(ctx->statement_root, "goto_stmt", name_start + 5, length - 5) &&
               !inline_c_label_use(ctx->statement_root, "label_stmt", name_start + 5, length - 5)) ||
              (inline_c_label_use(ctx->statement_root, "label_stmt", name_start + 5, length - 5) &&
               !inline_asm_defines_label(ctx->statement_root, name_start, length)));
         snprintf(prefix, sizeof(prefix), bridge ? "@%s_" : "@%s_asm_", ctx->inline_label_prefix);
         inline_asm_append(&out, &out_len, &out_cap, prefix, strlen(prefix));
         inline_asm_append(&out, &out_len, &out_cap, name_start,
                           (size_t)(name_end - name_start));
         p = name_end;
         continue;
      }
      inline_asm_append(&out, &out_len, &out_cap, p, 1);
      p++;
   }

   return out ? out : strdup(line);
}

//! @brief Lower asm stmt from AST/semantic state into generated assembly or linker-visible metadata.
static void compile_asm_stmt(ASTNode *node, Context *ctx) {
   char *rewritten;
   char *localized;

   if (!node || is_empty(node) || node->count < 1 || !node->children[0]) {
      return;
   }

   const ASTNode *leaf = node->children[0];
   if (leaf->kind != AST_ASM || !leaf->strval) {
      warning("[%s:%d.%d] inline asm statement malformed", node->file, node->line, node->column);
      return;
   }

   rewritten = rewrite_inline_asm_refs(node, ctx, leaf->strval);
   if (!rewritten) {
      error_unreachable("out of memory rewriting inline asm");
   }
   localized = rewrite_inline_asm_local_labels(ctx, rewritten);
   if (!localized) {
      free(rewritten);
      error_unreachable("out of memory localizing inline asm labels");
   }
   emit(&es_code, EMIT_INLINE_ASM_BEGIN_MARKER "\n%s\n" EMIT_INLINE_ASM_END_MARKER "\n", localized);
   free(localized);
   free(rewritten);
}


//! @brief Share one nearby RTS across consecutive simple void-return guards.
//! The last guard falls through to RTS; its false edge skips it. This needs no
//! extra unconditional jump, and bounded groups keep every shared exit nearby.
static int compile_shared_guard_returns(ASTNode *list, int start, Context *ctx) {
   int count = 0;
   if (!ctx || !ctx->return_label || strcmp(ctx->return_label, "@fini") ||
       !ctx->name || !strcmp(ctx->name, "main") || set_get(ctx->vars, "$$")) return 0;
   while (start + count < list->count && count < 8) {
      ASTNode *guard = list->children[start + count];
      ASTNode *ret;
      bool truth;
      if (!guard || strcmp(guard->name, "if_stmt") || guard->count < 2 ||
          (guard->count > 2 && !is_empty(guard->children[2])) ||
          optimizer_bound_condition_truth(guard->children[0], ctx, &truth) ||
          !(ret = single_branch_statement(guard->children[1])) ||
          strcmp(ret->name, "return_stmt") ||
          (ret->count && !is_empty(ret->children[0])) ||
          !compile_direct_u8_guard_test(ctx, guard->children[0], NULL, true)) break;
      count++;
   }
   if (count < 2) return 0;
   const char *exit = next_label("guard_return");
   const char *ready = next_label("guards_ready");
   if (!exit || !ready) {
      free((void *)exit);
      free((void *)ready);
      return 0;
   }
   for (int i = 0; i < count; ++i) {
      ASTNode *guard = list->children[start + i];
      emit_statement_source_marker(guard);
      if (!compile_direct_u8_guard_test(ctx, guard->children[0],
              i == count - 1 ? ready : exit, i != count - 1))
         error_unreachable("prevalidated byte guard changed shape");
   }
   emit(&es_code, "%s:\n    rts\n%s:\n", exit, ready);
   free((void *)exit);
   free((void *)ready);
   return count;
}

/* A small, forward-only C26 selection graph. This is deliberately separate
   from the assembly peepholer: calls, assembly, escapes and unknown entries
   make the entire region ineligible before any instruction is emitted. */
typedef struct ByteSelectState {
   bool reached;
   bool local_in_a;
   int nz; /* -1 unknown, 0 zero, 1 nonzero */
   ASTNode *identity;
} ByteSelectState;

static void byte_select_merge(Context *ctx, ByteSelectState *dst, ByteSelectState src) {
   if (!src.reached) return;
   if (!dst->reached) {
      *dst = src;
      return;
   }
   dst->local_in_a = dst->local_in_a && src.local_in_a;
   if (dst->nz != src.nz) dst->nz = -1;
   if (!dst->identity || !src.identity ||
       !stmt_same_direct_u8_lvalue(ctx, dst->identity, src.identity, NULL))
      dst->identity = NULL;
}

//! @brief Admit only ordinary fixed unsigned scalar storage to the graph.
static bool byte_select_storage(Context *ctx, ASTNode *expr, LValueRef *lv,
                                 char *symbol, size_t size) {
   ASTNode *value = (ASTNode *)unwrap_expr_node(expr);
   return value && !classify_incdec_lvalue_expr(value, NULL, NULL) &&
      stmt_direct_u8_scalar_symbol(ctx, value, lv, symbol, size) &&
      !lv->is_ref && !lv->is_swapram && !lv->is_absolute_ref &&
      !lv->is_address_view && !lv->pointer_expr;
}

//! @brief Prove/emit one graph guard, retaining either a local value or byte identity in A.
static bool byte_select_guard(Context *ctx, ASTNode *expr, ByteSelectState *state,
                               const char *target) {
   ASTNode *test = (ASTNode *)unwrap_expr_node(expr);
   ASTNode *left, *right = NULL;
   LValueRef src, rhs;
   char symbol[256], rhs_symbol[256], buffer[256];
   const char *branch, *address;
   long long value = 0;
   bool invert = false, constant = false, mask = false, compare = false;
   if (test && !strcmp(test->name, "!") && test->count == 1) {
      invert = true;
      test = (ASTNode *)unwrap_expr_node(test->children[0]);
   }
   if (!test) return false;
   left = test;
   if (test->count == 2 && (!strcmp(test->name, "==") || !strcmp(test->name, "!="))) {
      compare = true;
      left = test->children[0];
      right = test->children[1];
      constant = expr_is_integer_constant_expr(right, &value);
      if (constant) {
         if (value < 0 || value > 255 || type_is_bcd_integer(expr_value_type(right, ctx))) return false;
      }
      else if (!byte_select_storage(ctx, right, &rhs, rhs_symbol, sizeof(rhs_symbol))) return false;
   }
   else if (test->count == 2 && !strcmp(test->name, "&")) {
      mask = true;
      left = test->children[0];
      if (!expr_is_integer_constant_expr(test->children[1], &value) || value < 0 || value > 255 ||
          type_is_bcd_integer(expr_value_type(test->children[1], ctx))) return false;
   }
   if (!byte_select_storage(ctx, left, &src, symbol, sizeof(symbol))) return false;
   if (state->local_in_a && !(compare && constant) && !(mask && (value == 64 || value == 128)))
      return false;
   if (target) {
      require_lvalue_readable(&src);
      emit_lvalue_semantic_use(ctx, &src, "read");
   }
   if (mask && (value == 64 || value == 128)) {
      if (target) {
         address = assembler_address_expr(symbol, buffer, sizeof(buffer));
         if (src.offset) emit(&es_code, "    bit %s + %d\n", address, src.offset);
         else emit(&es_code, "    bit %s\n", address);
         branch = value == 64 ? (invert ? "bvc" : "bvs") : (invert ? "bpl" : "bmi");
         emit(&es_code, "    %s %s\n", branch, target);
      }
   }
   else if (state->local_in_a) {
      if (target) {
         address = assembler_address_expr(symbol, buffer, sizeof(buffer));
         if (src.offset) emit(&es_code, "    ldx %s + %d\n", address, src.offset);
         else emit(&es_code, "    ldx %s\n", address);
         emit(&es_code, "    cpx #$%02x\n", (unsigned)value);
      }
   }
   else {
      bool reuse = compare && state->identity &&
         stmt_same_direct_u8_lvalue(ctx, left, state->identity, NULL);
      if (target && !reuse && !emit_load_direct_byte_lvalue_to_a(ctx, &src))
         error_unreachable("validated byte selection load failed");
      if (compare) {
         if (target && constant) emit(&es_code, "    cmp #$%02x\n", (unsigned)value);
         else if (target) {
            require_lvalue_readable(&rhs);
            emit_lvalue_semantic_use(ctx, &rhs, "read");
            address = assembler_address_expr(rhs_symbol, buffer, sizeof(buffer));
            if (rhs.offset) emit(&es_code, "    cmp %s + %d\n", address, rhs.offset);
            else emit(&es_code, "    cmp %s\n", address);
         }
         state->identity = left;
      }
      else {
         if (target && mask) emit(&es_code, "    and #$%02x\n", (unsigned)value);
         state->identity = mask ? NULL : left;
      }
   }
   if (!(mask && (value == 64 || value == 128)) && target) {
      branch = compare ? (!strcmp(test->name, "==") != invert ? "beq" : "bne") :
                         (invert ? "beq" : "bne");
      emit(&es_code, "    %s %s\n", branch, target);
   }
   state->nz = -1;
   return true;
}

//! @brief Prove/emit a byte-bounded ALU/right-shift suffix of a selected local.
//! No left shifts or complements: a wider intermediate must not be truncated
//! before a later right shift merely because the final destination is a byte.
static bool byte_transform_suffix(Context *ctx, ASTNode *expr, const char *name,
                                   bool generate) {
   ASTNode *value = (ASTNode *)unwrap_expr_node(expr);
   const char *source = expr_bare_identifier_name(value);
   const char *instruction;
   long long constant;
   if (source) return !classify_incdec_lvalue_expr(value, NULL, NULL) && !strcmp(source, name);
   if (!value || value->count != 2 ||
       !expr_is_integer_constant_expr(value->children[1], &constant) ||
       type_is_bcd_integer(expr_value_type(value->children[1], ctx))) return false;
   instruction = !strcmp(value->name, "&") ? "and" : !strcmp(value->name, "|") ? "ora" :
                 !strcmp(value->name, "^") ? "eor" : !strcmp(value->name, ">>") ? "lsr" : NULL;
   if (!instruction || constant < 0 || constant > (!strcmp(instruction, "lsr") ? 7 : 255) ||
       !byte_transform_suffix(ctx, value->children[0], name, generate)) return false;
   if (generate) {
      if (!strcmp(instruction, "lsr")) {
         for (int i = 0; i < constant; ++i) emit(&es_code, "    lsr\n");
      }
      else emit(&es_code, "    %s #$%02x\n", instruction, (unsigned)constant);
   }
   return true;
}

//! @brief Keep an unescaped byte snapshot in A across an independent conditional ALU update.
static int compile_byte_conditional_transform(ASTNode *list, int start, Context *ctx) {
   ASTNode *decl, *items, *item, *initializer, *branch, *update, *store, *condition;
   const ASTNode *declarator;
   const char *name, *target, *op, *instruction, *join, *address;
   ContextEntry *entry;
   LValueRef src, gate, dst;
   char src_symbol[256], gate_symbol[256], dst_symbol[256], buffer[256];
   long long constant;
   bool invert = false;
   if (!ctx || !list || ctx->statement_root != list || ctx->register_x_active ||
       start + 2 >= list->count) return 0;
   decl = list->children[start];
   branch = list->children[start + 1];
   store = list->children[start + 2];
   if (!decl || strcmp(decl->name, "defdecl_stmt") || !decl->count ||
       !(items = decl->children[0]) || items->count != 1 ||
       !(item = items->children[0]) || item->count < 4 || !is_empty(item->children[0]) ||
       !branch || strcmp(branch->name, "if_stmt") || branch->count < 2 ||
       (branch->count > 2 && !is_empty(branch->children[2])) ||
       !store || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0]->strval || strcmp(store->children[0]->strval, ":=")) return 0;
   declarator = stmt_decl_node_declarator(item);
   name = declarator_name(declarator);
   initializer = item->children[item->count - 1];
   if (!name || type_size_from_node(item->children[1]) != 1 ||
       !type_is_unsigned_integer(item->children[1]) || type_is_bcd_integer(item->children[1]) ||
       declarator_pointer_depth(declarator) || declarator_array_count(declarator) ||
       dual_index_mentions(initializer, name) ||
       !byte_select_storage(ctx, initializer, &src, src_symbol, sizeof(src_symbol))) return 0;
   entry = ctx_lookup(ctx, name);
   if (!entry || entry->size != 1 || entry->is_global || entry->is_ref || entry->is_absolute_ref ||
       entry->is_swapram || entry->is_register_x || entry->object_is_const) return 0;
   condition = (ASTNode *)unwrap_expr_node(branch->children[0]);
   if (condition && !strcmp(condition->name, "!") && condition->count == 1) {
      invert = true;
      condition = (ASTNode *)unwrap_expr_node(condition->children[0]);
   }
   if (dual_index_mentions(branch->children[0], name) ||
       !byte_select_storage(ctx, condition, &gate, gate_symbol, sizeof(gate_symbol))) return 0;
   update = single_branch_statement(branch->children[1]);
   if (!update || strcmp(update->name, "assign_expr") || update->count != 3 ||
       !(op = update->children[0]->strval) ||
       !(target = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(update->children[1]))) ||
       classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(update->children[1]), NULL, NULL) ||
       strcmp(target, name) || !expr_is_integer_constant_expr(update->children[2], &constant) ||
       constant < 0 || constant > 255 ||
       type_is_bcd_integer(expr_value_type(update->children[2], ctx))) return 0;
   instruction = !strcmp(op, "^=") ? "eor" : !strcmp(op, "&=") ? "and" :
                 !strcmp(op, "|=") ? "ora" : NULL;
   if (!instruction || !byte_transform_suffix(ctx, store->children[2], name, false) ||
       dual_index_mentions(store->children[1], name) ||
       !byte_select_storage(ctx, store->children[1], &dst, dst_symbol, sizeof(dst_symbol)) ||
       dst.object_is_const) return 0;
   for (int i = 0; i < list->count; ++i) {
      if (i >= start && i <= start + 2) continue;
      if (dual_index_mentions(list->children[i], name)) return 0;
   }
   require_lvalue_readable(&src);
   require_lvalue_readable(&gate);
   require_lvalue_writable(&dst);
   join = next_label("byte_transform_end");
   if (!join) return 0;
   emit(&es_code, "    ; begin byte conditional transform\n");
   emit_lvalue_semantic_use(ctx, &src, "read");
   if (!emit_load_direct_byte_lvalue_to_a(ctx, &src))
      error_unreachable("validated byte transform load failed");
   emit_statement_source_marker(branch);
   emit_lvalue_semantic_use(ctx, &gate, "read");
   address = assembler_address_expr(gate_symbol, buffer, sizeof(buffer));
   if (gate.offset) emit(&es_code, "    ldx %s + %d\n", address, gate.offset);
   else emit(&es_code, "    ldx %s\n", address);
   emit(&es_code, "    %s %s\n", invert ? "bne" : "beq", join);
   emit_statement_source_marker(update);
   emit(&es_code, "    %s #$%02x\n%s:\n", instruction, (unsigned)constant, join);
   emit_statement_source_marker(store);
   if (!byte_transform_suffix(ctx, store->children[2], name, true))
      error_unreachable("validated byte transform suffix failed");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit_store_a_to_expr_address(assembler_address_expr(dst_symbol, buffer, sizeof(buffer)), dst.offset);
   free((void *)join);
   return 3;
}

//! @brief Promote an unescaped constant-selected local through an acyclic goto graph.
static int compile_byte_selection_graph(ASTNode *list, int start, Context *ctx) {
   enum { LIMIT = 64 };
   ASTNode *decl, *items, *item, *consumer = NULL;
   const ASTNode *declarator;
   const char *name, *labels[LIMIT] = {0};
   ASTNode *ops[LIMIT] = {0}, *guards[LIMIT] = {0};
   int edges[LIMIT], count = 0, end = -1;
   long long values[LIMIT] = {0};
   ByteSelectState states[LIMIT + 1] = {{0}};
   ContextEntry *entry;
   LValueRef dst;
   char dst_symbol[256], buffer[256];
   if (!ctx || !list || ctx->statement_root != list || ctx->register_x_active ||
       start >= list->count) return 0;
   decl = list->children[start];
   if (!decl || strcmp(decl->name, "defdecl_stmt") || !decl->count ||
       !(items = decl->children[0]) || items->count != 1 ||
       !(item = items->children[0]) || item->count < 4 || !is_empty(item->children[0]) ||
       !is_empty(item->children[item->count - 1])) return 0;
   declarator = stmt_decl_node_declarator(item);
   name = declarator_name(declarator);
   if (!name || type_size_from_node(item->children[1]) != 1 ||
       !type_is_unsigned_integer(item->children[1]) || type_is_bcd_integer(item->children[1]) ||
       declarator_pointer_depth(declarator) || declarator_array_count(declarator)) return 0;
   entry = ctx_lookup(ctx, name);
   if (!entry || entry->size != 1 || entry->is_global || entry->is_ref ||
       entry->is_absolute_ref || entry->is_swapram || entry->is_register_x || entry->object_is_const) return 0;
   for (int i = start + 1; i < list->count && count < LIMIT; ++i) {
      ASTNode *op = list->children[i];
      const char *source;
      if (!strcmp(op->name, "label_stmt")) {
         if (op->count != 2 || !is_empty(op->children[1])) return 0;
         labels[count] = op->children[0]->strval;
         if (!labels[count]) return 0;
         for (int j = 0; j < count; ++j)
            if (labels[j] && !strcmp(labels[j], labels[count])) return 0;
      }
      else if (!strcmp(op->name, "assign_expr") && op->count == 3 &&
               op->children[0]->strval && !strcmp(op->children[0]->strval, ":=")) {
         source = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(op->children[2]));
         if (source && !strcmp(source, name)) {
            if (!byte_select_storage(ctx, op->children[1], &dst, dst_symbol, sizeof(dst_symbol)) ||
                dst.object_is_const || dual_index_mentions(op->children[1], name)) return 0;
            consumer = op;
            end = i;
            break;
         }
         source = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(op->children[1]));
         if (!source || strcmp(source, name) || !expr_is_integer_constant_expr(op->children[2], &values[count]) ||
             values[count] < 0 || values[count] > 255 ||
             type_is_bcd_integer(expr_value_type(op->children[2], ctx))) return 0;
      }
      else if (!strcmp(op->name, "if_stmt")) {
         if (op->count < 2) return 0;
         guards[count] = single_branch_statement(op->children[1]);
         if ((op->count > 2 && !is_empty(op->children[2])) ||
             !guards[count] || strcmp(guards[count]->name, "goto_stmt") ||
             dual_index_mentions(op->children[0], name)) return 0;
      }
      else if (strcmp(op->name, "goto_stmt")) return 0;
      ops[count++] = op;
   }
   if (!consumer || !count) return 0;
   /* No shadow, address escape, assembly spelling or later use of the local. */
   for (int i = 0; i < list->count; ++i) {
      if (i >= start && i <= end) continue;
      if (dual_index_mentions(list->children[i], name)) return 0;
      /* No external predecessor may enter a graph label with unknown A. */
      for (int j = 0; j < count; ++j)
         if (labels[j] && dual_index_mentions(list->children[i], labels[j])) return 0;
   }
   for (int i = 0; i < count; ++i) {
      ASTNode *jump = guards[i] ? guards[i] : (!strcmp(ops[i]->name, "goto_stmt") ? ops[i] : NULL);
      edges[i] = -1;
      if (!jump) continue;
      if (jump->count != 1 || !jump->children[0]->strval) return 0;
      for (int j = 0; j < count; ++j) {
         if (labels[j] && !strcmp(labels[j], jump->children[0]->strval)) {
            if (j <= i) return 0; /* bounded forward DAG only */
            edges[i] = j;
         }
      }
      /* External gotos are exits, but cannot bypass the final consumer and
         reenter an internal label: the external-use check above forbids that. */
   }
   states[0] = (ByteSelectState){.reached = true, .nz = -1};
   for (int i = 0; i < count; ++i) {
      ByteSelectState out = states[i];
      if (!out.reached) return 0;
      if (guards[i]) {
         if (!byte_select_guard(ctx, ops[i]->children[0], &out, NULL)) return 0;
      }
      else if (!strcmp(ops[i]->name, "assign_expr")) {
         out.local_in_a = true;
         out.identity = NULL;
         out.nz = values[i] != 0;
      }
      if (edges[i] >= 0) byte_select_merge(ctx, &states[edges[i]], out);
      if (strcmp(ops[i]->name, "goto_stmt")) byte_select_merge(ctx, &states[i + 1], out);
   }
   if (!states[count].reached || !states[count].local_in_a) return 0;
   require_lvalue_writable(&dst);
   emit(&es_code, "    ; begin byte selection graph\n");
   for (int i = 0; i < count; ++i) {
      ASTNode *op = ops[i];
      ByteSelectState state = states[i];
      char target[512];
      emit_statement_source_marker(op);
      if (labels[i]) compile_label_stmt(op, ctx);
      else if (!strcmp(op->name, "assign_expr"))
         emit(&es_code, "    lda #$%02x\n", (unsigned)values[i]);
      else if (guards[i]) {
         guard_goto_target(guards[i], ctx, target, sizeof(target));
         if (!byte_select_guard(ctx, op->children[0], &state, target))
            error_unreachable("validated byte selection guard failed");
      }
      else {
         guard_goto_target(op, ctx, target, sizeof(target));
         /* Ordinary branches retain assembler/linker range expansion. */
         emit(&es_code, "    %s %s\n", state.nz < 0 ? "jmp" : state.nz ? "bne" : "beq", target);
      }
   }
   emit_statement_source_marker(consumer);
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit_store_a_to_expr_address(assembler_address_expr(dst_symbol, buffer, sizeof(buffer)), dst.offset);
   return end - start + 1;
}

//! @brief Prove a constant assignment to ordinary unsigned-byte storage.
static bool constant_byte_store(ASTNode *node, Context *ctx, LValueRef *dst,
                                 char *symbol, size_t size, long long *value) {
   node = (ASTNode *)unwrap_expr_node(node);
   return node && !strcmp(node->name, "assign_expr") && node->count == 3 &&
      node->children[0]->strval && !strcmp(node->children[0]->strval, ":=") &&
      !classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(node->children[1]), NULL, NULL) &&
      expr_is_integer_constant_expr(node->children[2], value) && *value >= 0 && *value <= 255 &&
      !type_is_bcd_integer(expr_value_type(node->children[2], ctx)) &&
      stmt_direct_u8_scalar_symbol(ctx, node->children[1], dst, symbol, size) && !dst->object_is_const;
}

//! @brief Consume a paired selection's X value in one guard and optional masked copy.
static int paired_byte_x_tail(ASTNode *list, int start, Context *ctx, const LValueRef *first,
                               bool generate) {
   ASTNode *guard, *jump, *test, *store = NULL, *mask;
   LValueRef rhs, dst;
   char rhs_symbol[256], dst_symbol[256], buffer[256], target[512];
   long long value, bits = 0;
   bool immediate, copy = false;
   const char *branch, *address;
   if (start >= list->count || !(guard = list->children[start]) ||
       !(jump = direct_byte_guard_goto(guard, ctx)) ||
       !(test = (ASTNode *)unwrap_expr_node(guard->children[0])) || test->count != 2 ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, test->children[0], first, NULL)) return 0;
   branch = !strcmp(test->name, "==") ? "beq" : !strcmp(test->name, "!=") ? "bne" :
      !strcmp(test->name, "<") ? "bcc" : !strcmp(test->name, ">=") ? "bcs" : NULL;
   if (!branch) return 0;
   immediate = expr_is_integer_constant_expr(test->children[1], &value) && value >= 0 && value <= 255 &&
      !type_is_bcd_integer(expr_value_type(test->children[1], ctx));
   if (!immediate && (classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(test->children[1]), NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, test->children[1], &rhs, rhs_symbol, sizeof(rhs_symbol)))) return 0;
   if (start + 1 < list->count && (store = list->children[start + 1]) &&
       !strcmp(store->name, "assign_expr") && store->count == 3 && store->children[0]->strval &&
       !strcmp(store->children[0]->strval, ":=") &&
       !classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(store->children[1]), NULL, NULL) &&
       (mask = (ASTNode *)unwrap_expr_node(store->children[2])) && mask->count == 2 && !strcmp(mask->name, "&") &&
       stmt_direct_u8_lvalue_matches_ref(ctx, mask->children[0], first, NULL) &&
       expr_is_integer_constant_expr(mask->children[1], &bits) && bits >= 0 && bits <= 255 &&
       !type_is_bcd_integer(expr_value_type(mask->children[1], ctx)) &&
       stmt_direct_u8_scalar_symbol(ctx, store->children[1], &dst, dst_symbol, sizeof(dst_symbol))) copy = true;
   if (!generate) return copy ? 2 : 1;
   require_lvalue_readable(first);
   emit_statement_source_marker(guard);
   emit_lvalue_semantic_use(ctx, first, "read");
   if (immediate) emit(&es_code, "    cpx #$%02llx\n", value);
   else {
      require_lvalue_readable(&rhs);
      emit_lvalue_semantic_use(ctx, &rhs, "read");
      address = assembler_address_expr(rhs_symbol, buffer, sizeof(buffer));
      if (rhs.offset) emit(&es_code, "    cpx %s + %d\n", address, rhs.offset);
      else emit(&es_code, "    cpx %s\n", address);
   }
   guard_goto_target(jump, ctx, target, sizeof(target));
   emit(&es_code, "    %s %s\n", branch, target);
   if (copy) {
      require_lvalue_readable(first);
      require_lvalue_writable(&dst);
      emit_statement_source_marker(store);
      emit_lvalue_semantic_use(ctx, first, "read");
      emit_lvalue_semantic_use(ctx, &dst, "write");
      emit(&es_code, "    txa\n    and #$%02llx\n", bits);
      address = assembler_address_expr(dst_symbol, buffer, sizeof(buffer));
      emit_store_a_to_expr_address(address, dst.offset);
   }
   return copy ? 2 : 1;
}

//! @brief Select two constant bytes in X/A before storing either destination.
//! A pure Y comparison must not alias either delayed ordinary-RAM destination.
//! Both original stores/overrides have no observer, call, assembly or escape
//! between them. No X/A fact escapes the adjacent three-statement region.
static int compile_paired_byte_selection(ASTNode *list, int start, Context *ctx) {
   ASTNode *guard, *body, *test;
   LValueRef first, second, changed, source;
   char first_symbol[256], second_symbol[256], changed_symbol[256], source_symbol[256];
   char buffer[256];
   long long initial_first, initial_second, final_first, final_second, bound;
   const char *ready, *address, *branch;
   int tail;
   if (!ctx || ctx->register_x_active || ctx->pointer_low_range_known || start + 2 >= list->count ||
       !constant_byte_store(list->children[start], ctx, &first, first_symbol, sizeof(first_symbol), &initial_first) ||
       !constant_byte_store(list->children[start + 1], ctx, &second, second_symbol, sizeof(second_symbol), &initial_second) ||
       (!strcmp(first_symbol, second_symbol) && first.offset == second.offset) ||
       !(guard = list->children[start + 2]) || strcmp(guard->name, "if_stmt") || guard->count < 2 ||
       (guard->count > 2 && !is_empty(guard->children[2])) ||
       !(body = guard->children[1]) || strcmp(body->name, "statement_list") || body->count != 2 ||
       !constant_byte_store(body->children[0], ctx, &changed, changed_symbol, sizeof(changed_symbol), &final_first) ||
       strcmp(first_symbol, changed_symbol) || first.offset != changed.offset ||
       !constant_byte_store(body->children[1], ctx, &changed, changed_symbol, sizeof(changed_symbol), &final_second) ||
       strcmp(second_symbol, changed_symbol) || second.offset != changed.offset ||
       !(test = (ASTNode *)unwrap_expr_node(guard->children[0])) || test->count != 2 ||
       classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(test->children[0]), NULL, NULL) ||
       !expr_is_integer_constant_expr(test->children[1], &bound) || bound < 0 || bound > 255 ||
       type_is_bcd_integer(expr_value_type(test->children[1], ctx)) ||
       !stmt_direct_u8_scalar_symbol(ctx, test->children[0], &source, source_symbol, sizeof(source_symbol)) ||
       (!strcmp(first_symbol, source_symbol) && first.offset == source.offset) ||
       (!strcmp(second_symbol, source_symbol) && second.offset == source.offset)) return 0;
   branch = !strcmp(test->name, "<") ? "bcs" : !strcmp(test->name, ">=") ? "bcc" :
      !strcmp(test->name, "==") ? "bne" : !strcmp(test->name, "!=") ? "beq" : NULL;
   if (!branch) return 0;
   tail = paired_byte_x_tail(list, start + 3, ctx, &first, false);
   require_lvalue_writable(&first);
   require_lvalue_writable(&second);
   require_lvalue_readable(&source);
   emit_lvalue_semantic_use(ctx, &first, "write");
   emit_lvalue_semantic_use(ctx, &second, "write");
   emit_lvalue_semantic_use(ctx, &source, "read");
   ready = next_label("paired_byte_ready");
   emit(&es_code, "    ldx #$%02llx\n    lda #$%02llx\n", initial_first, initial_second);
   address = assembler_address_expr(source_symbol, buffer, sizeof(buffer));
   if (source.offset) emit(&es_code, "    ldy %s + %d\n", address, source.offset);
   else emit(&es_code, "    ldy %s\n", address);
   emit(&es_code, "    cpy #$%02llx\n    %s %s\n    ldx #$%02llx\n    lda #$%02llx\n%s:\n",
        bound, branch, ready, final_first, final_second, ready);
   address = assembler_address_expr(first_symbol, buffer, sizeof(buffer));
   if (first.offset) emit(&es_code, "    stx %s + %d\n", address, first.offset);
   else emit(&es_code, "    stx %s\n", address);
   address = assembler_address_expr(second_symbol, buffer, sizeof(buffer));
   emit_store_a_to_expr_address(address, second.offset);
   free((void *)ready);
   if (tail && paired_byte_x_tail(list, start + 3, ctx, &first, true) != tail)
      error_unreachable("prevalidated paired-byte consumer failed");
   return 3 + tail;
}

//! @brief Prove/emit a comparison of a stored byte or a proven-private byte in A.
static bool stored_byte_goto_compare(ASTNode *guard, Context *ctx, const LValueRef *stored,
                                     bool generate, bool *value_nz, bool private_value) {
   ASTNode *jump = direct_byte_guard_goto(guard, ctx);
   ASTNode *test;
   LValueRef rhs;
   char symbol[256], buffer[256], target[512];
   long long value;
   bool immediate;
   const char *branch, *address;
   if (!jump || !(test = (ASTNode *)unwrap_expr_node(guard->children[0])) || test->count != 2 ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, test->children[0], stored, NULL) ||
       (private_value && classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(test->children[0]), NULL, NULL)))
      return false;
   if (private_value && dual_index_mentions(test->children[1], stored->name)) return false;
   branch = !strcmp(test->name, "==") ? "beq" : !strcmp(test->name, "!=") ? "bne" :
      !strcmp(test->name, "<") ? "bcc" : !strcmp(test->name, ">=") ? "bcs" : NULL;
   if (!branch) return false;
   immediate = expr_is_integer_constant_expr(test->children[1], &value) && value >= 0 && value <= 255 &&
      !type_is_bcd_integer(expr_value_type(test->children[1], ctx));
   if (!immediate && (classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(test->children[1]), NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, test->children[1], &rhs, symbol, sizeof(symbol))))
      return false;
   if (!generate) return true;
   require_lvalue_readable(stored);
   emit_statement_source_marker(guard);
   if (!private_value) emit_lvalue_semantic_use(ctx, stored, "read");
   /* CMP preserves A, so later guards in the same prevalidated chain reuse it. */
   if (immediate) {
      bool zero_test = value == 0 && (!strcmp(test->name, "==") || !strcmp(test->name, "!="));
      if (private_value && value_nz && *value_nz && value == 128 &&
          (!strcmp(test->name, "<") || !strcmp(test->name, ">="))) {
         /* Only N from the byte value (not a prior nonzero CMP) can serve this. */
         branch = !strcmp(test->name, "<") ? "bpl" : "bmi";
      }
      else {
         if (!zero_test || !value_nz || !*value_nz) emit(&es_code, "    cmp #$%02llx\n", value);
         if (value_nz) *value_nz = value == 0;
      }
   }
   else {
      require_lvalue_readable(&rhs);
      emit_lvalue_semantic_use(ctx, &rhs, "read");
      address = assembler_address_expr(symbol, buffer, sizeof(buffer));
      if (rhs.offset) emit(&es_code, "    cmp %s + %d\n", address, rhs.offset);
      else emit(&es_code, "    cmp %s\n", address);
      if (value_nz) *value_nz = false;
   }
   guard_goto_target(jump, ctx, target, sizeof(target));
   emit(&es_code, "    %s %s\n", branch, target);
   return true;
}

//! @brief CMP preserves the sampled lhs in A for a copy on the fallthrough path.
static bool compile_byte_guard_fallthrough_copy(ASTNode *guard, ASTNode *copy, Context *ctx) {
   ASTNode *test, *lhs;
   LValueRef src, dst;
   char symbol[256];
   if (ctx->register_x_active || ctx->pointer_low_range_known ||
       !guard || strcmp(guard->name, "if_stmt") || guard->count < 2 ||
       !copy || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
       !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=") ||
       !(test = (ASTNode *)unwrap_expr_node(guard->children[0])) || test->count != 2 ||
       (strcmp(test->name, "==") && strcmp(test->name, "!=")) ||
       !(lhs = (ASTNode *)unwrap_expr_node(test->children[0])) ||
       !stmt_direct_u8_scalar_symbol(ctx, lhs, &src, symbol, sizeof(symbol)) ||
       src.is_address_view || !can_compile_ordinary_direct_u8_expr(ctx, lhs) ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, (ASTNode *)unwrap_expr_node(copy->children[2]), &src, NULL) ||
       classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(copy->children[1]), NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, copy->children[1], &dst, symbol, sizeof(symbol)) ||
       dst.is_address_view || !stored_byte_goto_compare(guard, ctx, &src, false, NULL, false)) return false;
   require_lvalue_writable(&dst);
   if (!compile_direct_u8_expr_to_a(ctx, lhs) ||
       !stored_byte_goto_compare(guard, ctx, &src, true, NULL, false))
      error_unreachable("prevalidated fallthrough comparison failed");
   emit_statement_source_marker(copy);
   emit_lvalue_semantic_use(ctx, &src, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   if (!emit_store_a_to_direct_byte_lvalue(ctx, &dst))
      error_unreachable("prevalidated fallthrough copy failed");
   return true;
}

//! @brief Keep a stored byte in A through adjacent pure conditional-goto comparisons.
//! No facts cross a label, write, call, hardware/ref read or opaque assembly.
//! The store is retained even for locals, preserving all aliases/observers.
static int compile_stored_byte_goto_chain(ASTNode *list, int start, Context *ctx) {
   ASTNode *store;
   LValueRef dst, rhs;
   char symbol[256], buffer[256], rhs_symbol[256], rhs_buffer[256];
   const char *address;
   int end;
   bool value_nz = true, add;
   if (!ctx || !list || start + 1 >= list->count || ctx->pointer_low_range_known ||
       !(store = list->children[start]) || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0]->strval ||
       classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(store->children[1]), NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, store->children[1], &dst, symbol, sizeof(symbol)) ||
       !can_compile_ordinary_direct_u8_expr(ctx, store->children[2])) return 0;
   add = !strcmp(store->children[0]->strval, "+=");
   if (add) {
      if (dst.read_expr || dst.write_expr ||
          !stmt_direct_u8_scalar_symbol(ctx, store->children[2], &rhs, rhs_symbol, sizeof(rhs_symbol)) ||
          rhs.read_expr || rhs.is_address_view) return 0;
   } else if (strcmp(store->children[0]->strval, ":=")) return 0;
   end = start + 1;
   while (end < list->count && stored_byte_goto_compare(list->children[end], ctx, &dst, false, NULL, false)) end++;
   if (end == start + 1) return 0;
   require_lvalue_writable(&dst);
   address = assembler_address_expr(symbol, buffer, sizeof(buffer));
   if (add) {
      require_lvalue_readable(&dst);
      require_lvalue_readable(&rhs);
      emit_lvalue_semantic_use(ctx, &dst, "read");
      emit_lvalue_semantic_use(ctx, &rhs, "read");
      emit(&es_code, "    clc\n");
      emit_load_a_from_expr_address(address, dst.offset);
      emit_fixed_address_op("adc", assembler_address_expr(rhs_symbol, rhs_buffer, sizeof(rhs_buffer)), rhs.offset);
   } else if (!compile_direct_u8_expr_to_a(ctx, store->children[2]))
      error_unreachable("prevalidated stored-byte guard expression failed");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit_store_a_to_expr_address(address, dst.offset);
   for (int i = start + 1; i < end; ++i)
      if (!stored_byte_goto_compare(list->children[i], ctx, &dst, true, &value_nz, false))
         error_unreachable("prevalidated stored-byte goto guard failed");
   return end - start;
}

//! @brief Shift an ordinary RAM byte in place when the assignment value is discarded.
//! Hardware/ref/indirect targets retain ordered accumulator read/one-write lowering.
static bool compile_discarded_u8_memory_shift(ASTNode *stmt, Context *ctx) {
   ASTNode *store = (ASTNode *)unwrap_expr_node(stmt), *shift;
   LValueRef dst;
   char symbol[256], buffer[256];
   const char *address, *opcode;
   long long count;
   if (!store || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0]->strval || strcmp(store->children[0]->strval, ":=") ||
       classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(store->children[1]), NULL, NULL) ||
       !(shift = (ASTNode *)unwrap_expr_node(store->children[2]))) return false;
   if (!strcmp(shift->name, "cast") && shift->count == 2) {
      const ASTNode *type = expr_value_type(shift, ctx);
      const ASTNode *decl = cast_expr_target_declarator(shift);
      if (!type || type_size_from_node(type) != 1 || !type_is_unsigned_integer(type) ||
          type_is_bcd_integer(type) || declarator_pointer_depth(decl) || declarator_array_count(decl))
         return false;
      shift = (ASTNode *)unwrap_expr_node(shift->children[1]);
   }
   if (!shift || shift->count != 2 || (strcmp(shift->name, "<<") && strcmp(shift->name, ">>")) ||
       !expr_is_integer_constant_expr(shift->children[1], &count) || count < 1 || count > 7 ||
       type_is_bcd_integer(expr_value_type(shift->children[1], ctx)) ||
       !stmt_direct_u8_scalar_symbol(ctx, store->children[1], &dst, symbol, sizeof(symbol)) ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, shift->children[0], &dst, NULL)) return false;
   require_lvalue_readable(&dst);
   require_lvalue_writable(&dst);
   emit_lvalue_semantic_use(ctx, &dst, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   address = assembler_address_expr(symbol, buffer, sizeof(buffer));
   opcode = !strcmp(shift->name, "<<") ? "asl" : "lsr";
   for (long long i = 0; i < count; ++i) {
      if (dst.offset) emit(&es_code, "    %s %s + %d\n", opcode, address, dst.offset);
      else emit(&es_code, "    %s %s\n", opcode, address);
   }
   return true;
}

//! @brief Resolve a directly addressed unsigned scalar of an exact byte width.
static bool direct_integer_access_target(Context *ctx, ASTNode *expr, int bytes,
                                         LValueRef *out, char *symbol, size_t size) {
   LValueRef lv;
   ContextEntry entry;
   if (!ctx || !expr || !resolve_lvalue(ctx, expr, &lv) || !lv.name ||
       lv.size != bytes || !type_is_unsigned_integer(lv.type) || type_is_bcd_integer(lv.type) ||
       declarator_pointer_depth(lv.declarator) || declarator_array_count(lv.declarator) ||
       lv.is_ref || lv.is_absolute_ref || lv.is_swapram || lv.is_bitfield || lv.is_address_view ||
       lv.indirect || lv.needs_runtime_address || lv.offset < 0 || lv.offset == INT_MAX ||
       !(lv.is_static || lv.is_zeropage || lv.is_global)) return false;
   entry = (ContextEntry){ .name = lv.name, .type = lv.type, .declarator = lv.declarator,
      .is_static = lv.is_static, .is_zeropage = lv.is_zeropage, .is_global = lv.is_global,
      .offset = lv.offset, .size = lv.size };
   *out = lv;
   return entry_symbol_name(ctx, &entry, symbol, size);
}

//! @brief Resolve a directly addressed unsigned word without requiring a bare name.
static bool direct_word_access_target(Context *ctx, ASTNode *expr,
                                      LValueRef *out, char *symbol, size_t size) {
   return direct_integer_access_target(ctx, expr, 2, out, symbol, size);
}

//! @brief Resolve a directly addressed unsigned double word.
static bool direct_dword_access_target(Context *ctx, ASTNode *expr,
                                       LValueRef *out, char *symbol, size_t size) {
   return direct_integer_access_target(ctx, expr, 4, out, symbol, size);
}

//! @brief Resolve an ordinary directly addressed word for a discarded scalar update.
static bool direct_word_update_target(Context *ctx, ASTNode *expr, const char *name,
                                      LValueRef *out, char *symbol, size_t size) {
   if (!name || !direct_word_access_target(ctx, expr, out, symbol, size) ||
       strcmp(name, out->name)) return false;
   return true;
}

//! @brief Resolve a directly addressed unsigned byte without requiring a bare name.
static bool direct_byte_access_target(Context *ctx, ASTNode *expr,
                                      LValueRef *out, char *symbol, size_t size) {
   LValueRef lv;
   ContextEntry entry;
   if (!ctx || !expr || !resolve_lvalue(ctx, expr, &lv) || !lv.name ||
       lv.size != 1 || !type_is_unsigned_integer(lv.type) || type_is_bcd_integer(lv.type) ||
       declarator_pointer_depth(lv.declarator) || declarator_array_count(lv.declarator) ||
       lv.is_ref || lv.is_absolute_ref || lv.is_swapram || lv.is_bitfield || lv.is_address_view ||
       lv.indirect || lv.needs_runtime_address || lv.offset < 0 || lv.offset == INT_MAX ||
       !(lv.is_static || lv.is_zeropage || lv.is_global)) return false;
   entry = (ContextEntry){ .name = lv.name, .type = lv.type, .declarator = lv.declarator,
      .is_static = lv.is_static, .is_zeropage = lv.is_zeropage, .is_global = lv.is_global,
      .offset = lv.offset, .size = lv.size };
   *out = lv;
   return entry_symbol_name(ctx, &entry, symbol, size);
}

//! @brief Strip an unsigned integer cast from a word-building expression.
static ASTNode *strip_unsigned_cast(ASTNode *expr) {
   ASTNode *node = (ASTNode *) unwrap_expr_node(expr);
   const ASTNode *type;
   int size;
   if (!node || strcmp(node->name, "cast") || node->count != 2) {
      return node;
   }
   type = cast_expr_target_type(node);
   size = type ? type_size_from_node(type) : 0;
   if (!type || (size != 1 && size != 2 && size != 4) || !type_is_unsigned_integer(type) ||
       type_is_bcd_integer(type)) {
      return node;
   }
   return (ASTNode *) unwrap_expr_node(node->children[1]);
}

#define DIRECT_INTEGER_MAX_BYTES 4

typedef struct DirectByteTerm {
   LValueRef lv;
   char symbol[256];
   int shift;
} DirectByteTerm;

//! @brief Flatten an OR tree into byte terms, each optionally shifted by a byte.
static bool collect_direct_byte_terms(Context *ctx, ASTNode *expr,
                                      DirectByteTerm *terms, int *count, int max) {
   ASTNode *node = (ASTNode *) unwrap_expr_node(expr);
   if (node && !strcmp(node->name, "|") && node->count == 2) {
      return collect_direct_byte_terms(ctx, node->children[0], terms, count, max) &&
         collect_direct_byte_terms(ctx, node->children[1], terms, count, max);
   }
   if (*count >= max) {
      return false;
   }
   DirectByteTerm *term = &terms[*count];
   ASTNode *value = strip_unsigned_cast(node);
   ASTNode *shift_node = (ASTNode *) unwrap_expr_node(value);
   long long shift = 0;
   if (shift_node && !strcmp(shift_node->name, "<<") && shift_node->count == 2) {
      if (!expr_is_integer_constant_expr((ASTNode *) unwrap_expr_node(shift_node->children[1]), &shift) ||
          shift < 0 || shift >= max * 8 || (shift % 8)) {
         return false;
      }
      value = strip_unsigned_cast(shift_node->children[0]);
   }
   if (!direct_byte_access_target(ctx, value, &term->lv, term->symbol, sizeof(term->symbol))) {
      return false;
   }
   term->shift = (int) shift;
   (*count)++;
   return true;
}

//! @brief Match a word assembled from shifted bytes, in any source order.
static bool direct_word_byte_terms(Context *ctx, ASTNode *expr, int bytes,
                                   DirectByteTerm *ordered) {
   DirectByteTerm terms[DIRECT_INTEGER_MAX_BYTES];
   int count = 0;
   if (bytes < 1 || bytes > DIRECT_INTEGER_MAX_BYTES ||
       !collect_direct_byte_terms(ctx, expr, terms, &count, bytes) || count != bytes) {
      return false;
   }
   for (int byte = 0; byte < bytes; byte++) {
      int found = -1;
      for (int i = 0; i < count; i++) {
         if (terms[i].shift == byte * 8) {
            if (found >= 0) {
               return false;
            }
            found = i;
         }
      }
      if (found < 0) {
         return false;
      }
      ordered[byte] = terms[found];
   }
   return true;
}

//! @brief Emit an in-place multi-byte update from carry-chained sources.
static void emit_direct_integer_update(const LValueRef *dst, const char *dst_address, bool add,
                                       const char *const *src_addresses,
                                       const int *src_offsets, int bytes) {
   emit(&es_code, add ? "    clc\n" : "    sec\n");
   for (int byte = 0; byte < bytes; ++byte) {
      const char *src_address = src_addresses[byte];
      int src_offset = src_offsets[byte];
      int dst_offset = dst->offset + byte;
      emit_load_a_from_expr_address(dst_address, dst_offset);
      if (src_offset) {
         emit(&es_code, "    %s %s + %d\n", add ? "adc" : "sbc", src_address, src_offset);
      }
      else {
         emit(&es_code, "    %s %s\n", add ? "adc" : "sbc", src_address);
      }
      emit_store_a_to_expr_address(dst_address, dst_offset);
   }
}

//! @brief Lower a discarded unsigned integer +=/-= without expression scratch.
//! Each STA preserves carry/borrow for the next byte.
static bool compile_discarded_integer_delta(ASTNode *stmt, Context *ctx) {
   ASTNode *store = (ASTNode *)unwrap_expr_node(stmt), *lhs, *rhs;
   LValueRef dst, src;
   DirectByteTerm terms[DIRECT_INTEGER_MAX_BYTES];
   const char *src_addresses[DIRECT_INTEGER_MAX_BYTES];
   int src_offsets[DIRECT_INTEGER_MAX_BYTES];
   char dst_symbol[256], dst_buffer[256];
   char src_symbol[256], src_buffer[256];
   char term_buffers[DIRECT_INTEGER_MAX_BYTES][256];
   const char *op;
   bool add;
   int bytes;
   if (!store || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !(op = store->children[0]->strval) || (strcmp(op, "+=") && strcmp(op, "-=")) ||
       !(lhs = (ASTNode *)unwrap_expr_node(store->children[1])) ||
       !(rhs = (ASTNode *)unwrap_expr_node(store->children[2])) ||
       classify_incdec_lvalue_expr(lhs, NULL, NULL)) return false;
   if (direct_word_access_target(ctx, lhs, &dst, dst_symbol, sizeof(dst_symbol))) {
      bytes = 2;
   }
   else if (direct_dword_access_target(ctx, lhs, &dst, dst_symbol, sizeof(dst_symbol))) {
      bytes = 4;
   }
   else {
      return false;
   }
   add = !strcmp(op, "+=");
   require_lvalue_readable(&dst);
   require_lvalue_writable(&dst);
   emit_lvalue_semantic_use(ctx, &dst, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   const char *dst_address = assembler_address_expr(dst_symbol, dst_buffer, sizeof(dst_buffer));
   if (bytes == 2 && direct_word_access_target(ctx, rhs, &src, src_symbol, sizeof(src_symbol))) {
      require_lvalue_readable(&src);
      emit_lvalue_semantic_use(ctx, &src, "read");
      const char *src_address = assembler_address_expr(src_symbol, src_buffer, sizeof(src_buffer));
      for (int byte = 0; byte < bytes; ++byte) {
         src_addresses[byte] = src_address;
         src_offsets[byte] = src.offset + byte;
      }
   }
   else if (bytes == 4 && direct_dword_access_target(ctx, rhs, &src, src_symbol, sizeof(src_symbol))) {
      require_lvalue_readable(&src);
      emit_lvalue_semantic_use(ctx, &src, "read");
      const char *src_address = assembler_address_expr(src_symbol, src_buffer, sizeof(src_buffer));
      for (int byte = 0; byte < bytes; ++byte) {
         src_addresses[byte] = src_address;
         src_offsets[byte] = src.offset + byte;
      }
   }
   else if (direct_word_byte_terms(ctx, rhs, bytes, terms)) {
      for (int byte = 0; byte < bytes; ++byte) {
         require_lvalue_readable(&terms[byte].lv);
         emit_lvalue_semantic_use(ctx, &terms[byte].lv, "read");
         src_addresses[byte] = assembler_address_expr(terms[byte].symbol, term_buffers[byte],
                                                       sizeof(term_buffers[byte]));
         src_offsets[byte] = terms[byte].lv.offset;
      }
   }
   else {
      return false;
   }
   emit_direct_integer_update(&dst, dst_address, add, src_addresses, src_offsets, bytes);
   return true;
}

//! @brief Emit a memory shift/rotate pair without routing through A.
static void emit_direct_shift_memory(const char *address, int offset, const char *opcode) {
   if (offset) {
      emit(&es_code, "    %s %s + %d\n", opcode, address, offset);
   }
   else {
      emit(&es_code, "    %s %s\n", opcode, address);
   }
}

//! @brief Compute an unsigned byte remainder in place when the quotient is dead.
//! The destination supplies the dividend bits; A holds the remainder, with the
//! carry from ROL supplying the ninth bit. A zero divisor leaves the dividend.
static bool compile_discarded_u8_remainder(ASTNode *stmt, Context *ctx) {
   ASTNode *store = (ASTNode *) unwrap_expr_node(stmt);
   ASTNode *lhs, *rhs, *divisor;
   LValueRef dst, den;
   char dst_symbol[256], den_symbol[256], dst_buffer[256], den_buffer[256];
   if (!ctx || ctx->register_x_active || !store || strcmp(store->name, "assign_expr") ||
       store->count != 3 || !store->children[0]->strval || strcmp(store->children[0]->strval, ":=") ||
       !(rhs = (ASTNode *) unwrap_expr_node(store->children[2])) || strcmp(rhs->name, "%") ||
       rhs->count != 2) return false;

   lhs = (ASTNode *) unwrap_expr_node(store->children[1]);
   divisor = (ASTNode *) unwrap_expr_node(rhs->children[1]);
   if (classify_incdec_lvalue_expr(lhs, NULL, NULL) ||
       classify_incdec_lvalue_expr(divisor, NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, lhs, &dst, dst_symbol, sizeof(dst_symbol)) ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, rhs->children[0], &dst, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, divisor, &den, den_symbol, sizeof(den_symbol)) ||
       !type_is_unsigned_integer(dst.type) || !type_is_unsigned_integer(den.type) ||
       dst.is_address_view || den.is_address_view || dst.read_expr || dst.write_expr ||
       den.read_expr || den.write_expr || dst.offset < 0 || den.offset < 0 ||
       (!strcmp(dst_symbol, den_symbol) && dst.offset == den.offset)) return false;

   require_lvalue_readable(&dst);
   require_lvalue_writable(&dst);
   require_lvalue_readable(&den);
   emit_lvalue_semantic_use(ctx, &dst, "read");
   emit_lvalue_semantic_use(ctx, &den, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");

   const char *loop = next_label("remainder_bit");
   const char *subtract = next_label("remainder_subtract");
   const char *next = next_label("remainder_next");
   if (!loop || !subtract || !next) error_unreachable("remainder label generation failed");
   const char *dst_address = assembler_address_expr(dst_symbol, dst_buffer, sizeof(dst_buffer));
   const char *den_address = assembler_address_expr(den_symbol, den_buffer, sizeof(den_buffer));
   emit(&es_code, "    lda #0\n    ldx #8\n%s:\n", loop);
   emit_direct_shift_memory(dst_address, dst.offset, "asl");
   emit(&es_code, "    rol a\n    bcs %s\n", subtract);
   emit_fixed_address_op("cmp", den_address, den.offset);
   emit(&es_code, "    bcc %s\n%s:\n    sec\n", next, subtract);
   emit_fixed_address_op("sbc", den_address, den.offset);
   emit(&es_code, "%s:\n    dex\n    bne %s\n", next, loop);
   emit_store_a_to_expr_address(dst_address, dst.offset);
   free((void *) loop);
   free((void *) subtract);
   free((void *) next);
   return true;
}

//! @brief Lower a discarded directly addressed word shift without expression scratch.
//! The final ROR/ROL leaves the shifted-out bit in carry for a following flag test.
static bool compile_discarded_u16_shift(ASTNode *stmt, Context *ctx) {
   ASTNode *store = (ASTNode *)unwrap_expr_node(stmt), *lhs, *rhs;
   LValueRef lv;
   char symbol[256], buffer[256];
   const char *op;
   long long count;
   if (!store || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !(op = store->children[0]->strval) || (strcmp(op, ">>=") && strcmp(op, "<<=")) ||
       !(rhs = (ASTNode *)unwrap_expr_node(store->children[2])) || rhs->kind != AST_INTEGER ||
       literal_annotation_type(rhs) || !expr_is_integer_constant_expr(rhs, &count) ||
       count < 1 || count > 8 ||
       !(lhs = (ASTNode *)unwrap_expr_node(store->children[1])) ||
       classify_incdec_lvalue_expr(lhs, NULL, NULL) ||
       !direct_word_access_target(ctx, lhs, &lv, symbol, sizeof(symbol))) return false;
   require_lvalue_readable(&lv);
   require_lvalue_writable(&lv);
   emit_lvalue_semantic_use(ctx, &lv, "read");
   emit_lvalue_semantic_use(ctx, &lv, "write");
   const char *address = assembler_address_expr(symbol, buffer, sizeof(buffer));
   for (long long i = 0; i < count; ++i) {
      if (!strcmp(op, ">>=")) {
         emit_direct_shift_memory(address, lv.offset + 1, "lsr");
         emit_direct_shift_memory(address, lv.offset, "ror");
      }
      else {
         emit_direct_shift_memory(address, lv.offset, "asl");
         emit_direct_shift_memory(address, lv.offset + 1, "rol");
      }
   }
   return true;
}

//! @brief Resolve a directly addressed 16-bit scalar, including pointer storage.
static bool direct_negate_target(Context *ctx, ASTNode *expr,
                                 LValueRef *out, char *symbol, size_t size) {
   LValueRef lv;
   ContextEntry entry;
   if (!ctx || !expr || !resolve_lvalue(ctx, expr, &lv) || !lv.name ||
       lv.size != 2 || type_is_bcd_integer(lv.type) ||
       (!type_is_unsigned_integer(lv.type) && declarator_pointer_depth(lv.declarator) == 0) ||
       declarator_array_count(lv.declarator) ||
       lv.is_ref || lv.is_absolute_ref || lv.is_swapram || lv.is_bitfield || lv.is_address_view ||
       lv.indirect || lv.needs_runtime_address || lv.offset < 0 || lv.offset == INT_MAX ||
       !(lv.is_static || lv.is_zeropage || lv.is_global)) return false;
   entry = (ContextEntry){ .name = lv.name, .type = lv.type, .declarator = lv.declarator,
      .is_static = lv.is_static, .is_zeropage = lv.is_zeropage, .is_global = lv.is_global,
      .offset = lv.offset, .size = lv.size };
   *out = lv;
   return entry_symbol_name(ctx, &entry, symbol, size);
}

//! @brief Lower a discarded direct word negation store without expression scratch.
//! The borrow from each SBC is preserved by STA and the following LDA #0.
static bool compile_direct_word_negate_store(ASTNode *stmt, Context *ctx) {
   ASTNode *store = (ASTNode *) unwrap_expr_node(stmt), *lhs, *rhs, *inner;
   LValueRef dst, src;
   char dst_symbol[256], src_symbol[256], dst_buffer[256], src_buffer[256];
   if (!store || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0] || !store->children[0]->strval ||
       strcmp(store->children[0]->strval, ":=") ||
       !(lhs = (ASTNode *) unwrap_expr_node(store->children[1])) ||
       !(rhs = unwrap_fixed_binary_casts(store->children[2], ctx, 2)) ||
       strcmp(rhs->name, "-") || rhs->count != 1 ||
       !(inner = unwrap_fixed_binary_casts(rhs->children[0], ctx, 2)) ||
       !direct_negate_target(ctx, lhs, &dst, dst_symbol, sizeof(dst_symbol)) ||
       !direct_negate_target(ctx, inner, &src, src_symbol, sizeof(src_symbol))) return false;
   require_lvalue_readable(&src);
   require_lvalue_writable(&dst);
   emit_lvalue_semantic_use(ctx, &src, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   const char *dst_address = assembler_address_expr(dst_symbol, dst_buffer, sizeof(dst_buffer));
   const char *src_address = assembler_address_expr(src_symbol, src_buffer, sizeof(src_buffer));
   emit(&es_code, "    sec\n");
   for (int byte = 0; byte < 2; ++byte) {
      int src_offset = src.offset + byte;
      emit(&es_code, "    lda #$00\n");
      if (src_offset) emit(&es_code, "    sbc %s + %d\n", src_address, src_offset);
      else emit(&es_code, "    sbc %s\n", src_address);
      emit_store_a_to_expr_address(dst_address, dst.offset + byte);
   }
   return true;
}

//! @brief Lower a discarded unsigned word +=/-= literal without expression scratch.
//! STA and the high-byte LDA preserve the carry/borrow from the low byte.
static bool compile_discarded_u16_delta(ASTNode *stmt, Context *ctx) {
   ASTNode *store = (ASTNode *)unwrap_expr_node(stmt), *lhs, *rhs;
   LValueRef lv;
   char symbol[256], buffer[256];
   const char *op;
   long long value;
   if (!store || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !(op = store->children[0]->strval) || (strcmp(op, "+=") && strcmp(op, "-=")) ||
       !(rhs = (ASTNode *)unwrap_expr_node(store->children[2])) || rhs->kind != AST_INTEGER ||
       literal_annotation_type(rhs) || !expr_is_integer_constant_expr(rhs, &value) || value < 0 || value > 65535 ||
       !(lhs = (ASTNode *)unwrap_expr_node(store->children[1])) || classify_incdec_lvalue_expr(lhs, NULL, NULL) ||
       !direct_word_access_target(ctx, lhs, &lv, symbol, sizeof(symbol))) return false;
   require_lvalue_readable(&lv);
   require_lvalue_writable(&lv);
   emit_lvalue_semantic_use(ctx, &lv, "read");
   emit_lvalue_semantic_use(ctx, &lv, "write");
   const char *address = assembler_address_expr(symbol, buffer, sizeof(buffer));
   bool add = !strcmp(op, "+=");
   if (value == 256 && !lv.read_expr && !lv.write_expr) {
      emit_fixed_address_op(add ? "inc" : "dec", address, lv.offset + 1);
      return true;
   }
   emit(&es_code, add ? "    clc\n" : "    sec\n");
   for (int byte = 0; byte < 2; ++byte) {
      int offset = lv.offset + byte;
      if (offset) emit(&es_code, "    lda %s + %d\n", address, offset);
      else emit(&es_code, "    lda %s\n", address);
      emit(&es_code, "    %s #$%02x\n", add ? "adc" : "sbc", (unsigned)(value >> (8 * byte)) & 255);
      emit_store_a_to_expr_address(address, offset);
   }
   return true;
}

//! @brief Store a zero-extended byte plus a constant bias, modulo 65536.
//! Keep the byte in A and carry into the known high byte of the bias. Limit
//! this path to an explicit unsigned word cast and ordinary scalar storage.
static bool compile_discarded_biased_byte_store(ASTNode *stmt, Context *ctx) {
   ASTNode *store = (ASTNode *)unwrap_expr_node(stmt), *rhs, *cast, *src, *dst, *lit;
   const ASTNode *type, *decl;
   LValueRef from, to;
   char source[256], target[256], buffer[256];
   long long constant;
   if (!ctx || ctx->register_x_active || !store || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0]->strval || strcmp(store->children[0]->strval, ":=") ||
       !(rhs = (ASTNode *)unwrap_expr_node(store->children[2])) || rhs->count != 2 ||
       (strcmp(rhs->name, "+") && strcmp(rhs->name, "-")) ||
       !(lit = (ASTNode *)unwrap_expr_node(rhs->children[1])) || lit->kind != AST_INTEGER ||
       literal_annotation_type(lit) || !expr_is_integer_constant_expr(lit, &constant) || constant < 0 || constant > 65535 ||
       !(cast = (ASTNode *)unwrap_expr_node(rhs->children[0])) || strcmp(cast->name, "cast") || cast->count != 2 ||
       !(type = cast_expr_target_type(cast)) || type_size_from_node(type) != 2 || !type_is_unsigned_integer(type) ||
       type_is_bcd_integer(type)) return false;
   decl = cast_expr_target_declarator(cast);
   src = (ASTNode *)unwrap_expr_node(cast->children[1]);
   dst = (ASTNode *)unwrap_expr_node(store->children[1]);
   if (declarator_pointer_depth(decl) || declarator_array_count(decl) || !expr_bare_identifier_name(src) ||
       classify_incdec_lvalue_expr(src, NULL, NULL) || classify_incdec_lvalue_expr(dst, NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, src, &from, source, sizeof(source)) ||
       !type_is_unsigned_integer(from.type) || from.is_address_view || declarator_array_count(from.declarator) ||
       !(from.is_static || from.is_zeropage || from.is_global) ||
       !direct_word_update_target(ctx, dst, expr_bare_identifier_name(dst), &to, target, sizeof(target))) return false;
   require_lvalue_readable(&from);
   require_lvalue_writable(&to);
   emit_lvalue_semantic_use(ctx, &from, "read");
   emit_lvalue_semantic_use(ctx, &to, "write");
   unsigned bias = (unsigned)(!strcmp(rhs->name, "-") ? -constant : constant) & 65535;
   emit(&es_code, "    clc\n");
   emit_load_a_from_expr_address(assembler_address_expr(source, buffer, sizeof(buffer)), from.offset);
   emit(&es_code, "    adc #$%02x\n", bias & 255);
   const char *address = assembler_address_expr(target, buffer, sizeof(buffer));
   emit_store_a_to_expr_address(address, to.offset);
   emit(&es_code, "    lda #$%02x\n    adc #$00\n", bias >> 8);
   emit_store_a_to_expr_address(address, to.offset + 1);
   return true;
}

//! @brief In-place word increment or byte-pointer decrement with discarded result.
static bool compile_discarded_word_incdec(ASTNode *stmt, Context *ctx) {
   ASTNode *expr = (ASTNode *)unwrap_expr_node(stmt);
   LValueRef lv;
   char symbol[256], buffer[256];
   const char *address, *done;
   bool increment, prefix;
   if (!classify_incdec_lvalue_expr(expr, &increment, &prefix) || !is_empty(expr->children[1])) return false;
   const char *name = counted_loop_incdec_name(expr);
   if (increment) {
      if (!direct_word_update_target(ctx, expr, name, &lv, symbol, sizeof(symbol))) return false;
   }
   else if (!plain_global_pointer_storage(ctx, expr, name, &lv, symbol, sizeof(symbol)) ||
            declarator_first_element_size(lv.type, lv.declarator) != 1) return false;
   require_lvalue_readable(&lv);
   require_lvalue_writable(&lv);
   emit_lvalue_semantic_use(ctx, &lv, "read");
   emit_lvalue_semantic_use(ctx, &lv, "write");
   address = assembler_address_expr(symbol, buffer, sizeof(buffer));
   if (!increment) {
      done = next_label("pointer_decrement_low");
      emit(&es_code, "    lda %s\n    bne %s\n    dec %s + 1\n%s:\n    dec %s\n", address, done, address, done, address);
      free((void *)done);
      return true;
   }
   done = next_label("word_increment_done");
   if (lv.offset) emit(&es_code, "    inc %s + %d\n", address, lv.offset);
   else emit(&es_code, "    inc %s\n", address);
   emit(&es_code, "    bne %s\n    inc %s + %d\n%s:\n", done, address, lv.offset + 1, done);
   free((void *)done);
   return true;
}

//! @brief Check for any observer of a private byte outside an adjacent AST region.
//! Include assembly text and shadow declarations, not just expression reads.
static bool byte_region_mentions_outside(const ASTNode *node, const char *name,
                                          ASTNode *list, int start, int count) {
   if (!node) return false;
   for (int i = start; i < start + count; ++i)
      if (node == list->children[i]) return false;
   if (node->kind == AST_IDENTIFIER && node->strval && !strcmp(node->strval, name)) return true;
   if (node->kind == AST_ASM && node->strval && strstr(node->strval, name)) return true;
   for (int i = 0; i < node->count; ++i)
      if (byte_region_mentions_outside(node->children[i], name, list, start, count)) return true;
   return false;
}

//! @brief Forward one sampled direct byte through its entire private guard chain.
//! A hardware initializer is evaluated exactly once by normal byte-load lowering;
//! only the dead automatic local's store/reloads disappear. Each adjacent guard
//! is a pure conditional goto, so A remains live but N/Z must be tracked across
//! CMP. A whole-function observer scan rejects escaped, later-used and assembly-
//! named locals. No register/flag fact or alias assumption leaves this region.
static int compile_private_byte_goto_chain(ASTNode *list, int start, Context *ctx) {
   ASTNode *item, *init, *source_expr, *guard, *test, *copy = NULL;
   const ASTNode *declarator;
   ContextEntry *entry;
   LValueRef local, source, copied;
   const char *name;
   char symbol[256];
   int end, declaration = start;
   long long mask = -1;
   bool value_nz = true;
   if (!ctx || !ctx->statement_root || ctx->register_x_active || ctx->pointer_low_range_known ||
        !list || start + 1 >= list->count) return 0;
   item = captured_copy_decl_item(list->children[declaration], false);
   if (!item) {
      copy = list->children[start];
      if (!copy || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
          !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=") ||
          start + 2 >= list->count ||
          !(item = captured_copy_decl_item(list->children[++declaration], false))) return 0;
   }
   declarator = stmt_decl_node_declarator(item);
   name = declarator_name(declarator);
   init = (ASTNode *)unwrap_expr_node(item->children[item->count - 1]);
   source_expr = init;
   /* A private uint8_t initializer truncates an ordinary byte difference
      modulo 256. SBC leaves that wrapped value (and its N/Z) in A. Neither
      operand may have an observable read or a valued update, and a preceding
      copy cannot stand in for this two-operand computation. */
   bool difference = init && init->count == 2 && !strcmp(init->name, "-");
   if (difference) {
      if (copy || !can_compile_ordinary_direct_u8_expr(ctx, init)) return 0;
      for (int i = 0; i < 2; ++i) {
         ASTNode *term = (ASTNode *)unwrap_expr_node(init->children[i]);
         LValueRef lv;
         if (!expr_bare_identifier_name(term) || classify_incdec_lvalue_expr(term, NULL, NULL) ||
             !stmt_direct_u8_scalar_symbol(ctx, term, &lv, symbol, sizeof(symbol)) || lv.is_address_view ||
             !type_is_unsigned_integer(lv.type)) return 0;
      }
      source_expr = (ASTNode *)unwrap_expr_node(init->children[0]);
   }
   /* A constant mask still samples its direct byte exactly once. In particular,
      a constant-index array element is an ordinary byte, not an indexed load
      whose address must be kept live across the guard chain. */
   if (source_expr && source_expr->count == 2 && !strcmp(source_expr->name, "&")) {
      if (!expr_is_integer_constant_expr(source_expr->children[1], &mask) ||
          mask < 0 || mask > 255) return 0;
      source_expr = (ASTNode *)unwrap_expr_node(source_expr->children[0]);
   }
   guard = list->children[declaration + 1];
   if (!name || !declarator_is_plain_value(declarator) ||
       type_size_from_node(item->children[1]) != 1 || !type_is_unsigned_integer(item->children[1]) ||
       type_is_bcd_integer(item->children[1]) ||
       !(entry = ctx_lookup(ctx, name)) || entry->is_global || entry->size != 1 ||
       entry->is_ref || entry->is_absolute_ref || entry->is_swapram || entry->is_register_x || entry->object_is_const ||
        classify_incdec_lvalue_expr(init, NULL, NULL) ||
        !resolve_ref_argument_lvalue(ctx, source_expr, &source) || source.size != 1 ||
       source.is_ref || source.is_swapram || source.is_bitfield || source.is_address_view ||
       source.indirect || source.needs_runtime_address || source.pointer_expr ||
        declarator_pointer_depth(source.declarator) ||
       !type_is_unsigned_integer(source.type) || type_is_bcd_integer(source.type) ||
       dual_index_mentions(init, name) || (!difference && !direct_u8_expr_range(ctx, init, NULL, NULL)) ||
       !guard || strcmp(guard->name, "if_stmt") || guard->count < 2 ||
       !(test = (ASTNode *)unwrap_expr_node(guard->children[0])) || test->count != 2 ||
       !stmt_direct_u8_scalar_symbol(ctx, test->children[0], &local, symbol, sizeof(symbol)) ||
       strcmp(local.name, name) || local.offset || local.is_address_view) return 0;
   /* An adjacent ordinary byte copy leaves its sampled RHS in A. The private
      initializer may reuse it, but never coalesce hardware reads or writes.
      Everything is proved before either statement is emitted. */
   if (copy && (source.is_absolute_ref || dual_index_mentions(copy, name) ||
       classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(copy->children[1]), NULL, NULL) ||
       classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(copy->children[2]), NULL, NULL) ||
       !stmt_same_direct_u8_lvalue(ctx, (ASTNode *)unwrap_expr_node(copy->children[2]), source_expr, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, copy->children[1], &copied, symbol, sizeof(symbol)) ||
       copied.is_absolute_ref || copied.is_ref || copied.is_address_view ||
       copied.is_swapram || copied.indirect || copied.needs_runtime_address ||
       copied.pointer_expr || copied.is_bitfield)) return 0;
   end = declaration + 1;
   while (end < list->count &&
          stored_byte_goto_compare(list->children[end], ctx, &local, false, NULL, true)) end++;
   if (end == declaration + 1 ||
       byte_region_mentions_outside(ctx->statement_root, name, list, start, end - start)) return 0;
   if (source.is_absolute_ref && (!source.read_expr || !*source.read_expr))
      error_user("[%s:%d.%d] absolute external binding '%s' is write-only",
                 init->file, init->line, init->column, source.name ? source.name : "<unnamed>");
   require_lvalue_readable(&source);
   require_lvalue_readable(&local);
   require_lvalue_writable(&local);
   if (copy) {
      require_lvalue_writable(&copied);
      emit_statement_source_marker(copy);
      if (!compile_direct_u8_expr_to_a(ctx, copy->children[2]))
         error_unreachable("prevalidated sampled byte copy failed");
      emit_lvalue_semantic_use(ctx, &copied, "write");
      if (!emit_store_a_to_direct_byte_lvalue(ctx, &copied))
         error_unreachable("prevalidated sampled byte destination failed");
      emit_statement_source_marker(item);
      emit_lvalue_semantic_use(ctx, &source, "read");
      if (mask >= 0) emit(&es_code, "    and #$%02llx\n", mask);
   }
   else if (!compile_direct_u8_expr_to_a(ctx, init))
      error_unreachable("prevalidated private byte initializer failed");
   for (int i = declaration + 1; i < end; ++i)
      if (!stored_byte_goto_compare(list->children[i], ctx, &local, true, &value_nz, true))
         error_unreachable("prevalidated private byte guard failed");
   return end - start;
}

//! @brief Match a pure unsigned-byte bitwise expression using a private byte.
static bool private_byte_binary(ASTNode *expr, Context *ctx, const LValueRef *local,
                                 const char *op, long long *constant) {
   expr = (ASTNode *)unwrap_expr_node(expr);
   return expr && expr->count == 2 && !strcmp(expr->name, op) &&
      !classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(expr->children[0]), NULL, NULL) &&
      stmt_direct_u8_lvalue_matches_ref(ctx, expr->children[0], local, NULL) &&
      expr_is_integer_constant_expr(expr->children[1], constant) &&
      *constant >= 0 && *constant <= 255 &&
      !type_is_bcd_integer(expr_value_type(expr->children[1], ctx));
}

//! @brief Match a single ordinary private-byte transform, not a valued assignment.
static bool private_byte_transform(ASTNode *branch, Context *ctx, const LValueRef *local,
                                    const char *op, long long *constant) {
   ASTNode *store;
   if (!branch || strcmp(branch->name, "if_stmt") || branch->count < 2 ||
       (branch->count > 2 && !is_empty(branch->children[2])) ||
       !(store = single_branch_statement(branch->children[1])) ||
       strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0]->strval || strcmp(store->children[0]->strval, ":=") ||
       classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(store->children[1]), NULL, NULL) ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, store->children[1], local, NULL)) return false;
   return private_byte_binary(store->children[2], ctx, local, op, constant);
}

//! @brief Match a private byte's masked truth/zero goto without evaluating it.
static ASTNode *private_byte_mask_goto(ASTNode *guard, Context *ctx, const LValueRef *local,
                                       long long *mask, bool *zero) {
   ASTNode *jump = direct_byte_guard_goto(guard, ctx);
   ASTNode *test;
   if (!jump) return NULL;
   test = (ASTNode *)unwrap_expr_node(guard->children[0]);
   *zero = test && !strcmp(test->name, "!") && test->count == 1;
   if (*zero) test = (ASTNode *)unwrap_expr_node(test->children[0]);
   return private_byte_binary(test, ctx, local, "&", mask) ? jump : NULL;
}

//! @brief Fuse a packed-byte selection and two masked guards around a pure XOR.
//! This is a private automatic byte's entire lifetime: indexed read, optional
//! shift, masked goto, conditional XOR, masked goto. No label/call/alias/asm or
//! external observer can intervene. Keep the indexed load's parity in C, the
//! selected byte in A/X. After TXA, X is free to test the independent XOR gate.
//! No fact escapes.
//! Hardware/ref/indirect/BCD/signed inputs and X-bound loops retain generic code.
static int compile_private_packed_byte_guards(ASTNode *list, int start, Context *ctx) {
   ASTNode *decl, *item, *init, *base, *suffix, *index, *parity, *shift, *toggle;
   ASTNode *first_jump, *last_jump;
   const ASTNode *declarator;
   ContextEntry *entry;
   LValueRef local, table, source, gate;
   char local_symbol[256], table_symbol[256], source_symbol[256], gate_symbol[256];
   char buffer[256], target[512];
   const char *name, *table_name, *address, *selected, *toggled;
   long long one, bits, first_mask, last_mask, xor_mask;
   bool first_zero, last_zero;
   if (!ctx || !ctx->statement_root || ctx->register_x_active || ctx->pointer_low_range_known ||
       !list || start + 4 >= list->count ||
       !(decl = list->children[start]) || !(item = captured_copy_decl_item(decl, false))) return 0;
   declarator = stmt_decl_node_declarator(item);
   name = declarator_name(declarator);
   init = (ASTNode *)unwrap_expr_node(item->children[item->count - 1]);
   if (!name || !declarator_is_plain_value(declarator) ||
       type_size_from_node(item->children[1]) != 1 || !type_is_unsigned_integer(item->children[1]) ||
       type_is_bcd_integer(item->children[1]) ||
       !(entry = ctx_lookup(ctx, name)) || entry->is_global ||
       entry->is_ref || entry->is_absolute_ref || entry->is_swapram || entry->is_register_x ||
       entry->object_is_const || entry->size != 1 || !init || strcmp(init->name, "lvalue") ||
       init->count < 2 || (init->count > 2 && !is_empty(init->children[2])) ||
       !(base = init->children[0]) || strcmp(base->name, "lvalue_base") || base->count != 1 ||
       !(table_name = expr_bare_identifier_name(base->children[0])) ||
       !(suffix = init->children[1]) || strcmp(suffix->name, "[") || suffix->count != 2 ||
       !is_empty(suffix->children[0]) ||
       !(index = (ASTNode *)unwrap_expr_node(suffix->children[1])) ||
       index->count != 2 || strcmp(index->name, ">>") ||
       !expr_is_integer_constant_expr(index->children[1], &one) || one != 1 ||
       type_is_bcd_integer(expr_value_type(index->children[1], ctx)) ||
       classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(index->children[0]), NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, index->children[0], &source, source_symbol, sizeof(source_symbol)) ||
       !resolve_ref_argument_lvalue(ctx, base->children[0], &table) || table.is_ref || table.is_absolute_ref ||
       table.is_swapram || table.is_address_view || table.indirect || table.needs_runtime_address ||
       declarator_pointer_depth(table.declarator) || declarator_array_count(table.declarator) != 1 ||
       declarator_first_element_size(table.type, table.declarator) != 1 ||
       !type_is_unsigned_integer(table.type) || type_is_bcd_integer(table.type) ||
       dual_index_mentions(init, name) ||
       byte_region_mentions_outside(ctx->statement_root, name, list, start, 5)) return 0;
   /* Resolve the local through its first transform rather than constructing AST. */
   shift = list->children[start + 1];
   toggle = list->children[start + 3];
   if (!shift || strcmp(shift->name, "if_stmt") || shift->count < 2 ||
       !(parity = (ASTNode *)unwrap_expr_node(shift->children[0])) ||
       parity->count != 2 || strcmp(parity->name, "&") ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, parity->children[0], &source, NULL) ||
       classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(parity->children[0]), NULL, NULL) ||
       !expr_is_integer_constant_expr(parity->children[1], &one) || one != 1 ||
       type_is_bcd_integer(expr_value_type(parity->children[1], ctx))) return 0;
   {
      ASTNode *store = single_branch_statement(shift->children[1]);
      if (!store || strcmp(store->name, "assign_expr") || store->count != 3 ||
          !stmt_direct_u8_scalar_symbol(ctx, store->children[1], &local, local_symbol, sizeof(local_symbol)) ||
          strcmp(local.name, name) || local.offset || local.is_address_view) return 0;
   }
   if (!private_byte_transform(shift, ctx, &local, ">>", &bits) || bits < 1 || bits > 7 ||
       !(first_jump = private_byte_mask_goto(list->children[start + 2], ctx, &local, &first_mask, &first_zero)) ||
       !private_byte_transform(toggle, ctx, &local, "^", &xor_mask) ||
       classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(toggle->children[0]), NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, toggle->children[0], &gate, gate_symbol, sizeof(gate_symbol)) ||
       !strcmp(gate.name, name) ||
       !(last_jump = private_byte_mask_goto(list->children[start + 4], ctx, &local, &last_mask, &last_zero))) return 0;
   {
      ContextEntry table_entry = { .name = table_name, .type = table.type, .declarator = table.declarator,
         .is_static = table.is_static, .is_global = table.is_global, .is_zeropage = table.is_zeropage };
      if (!entry_symbol_name(ctx, &table_entry, table_symbol, sizeof(table_symbol))) return 0;
   }
   require_lvalue_readable(&source);
   require_lvalue_readable(&table);
   require_lvalue_readable(&gate);
   require_lvalue_readable(&local);
   require_lvalue_writable(&local);
   selected = next_label("packed_byte_selected");
   toggled = next_label("packed_byte_toggled");
   emit_lvalue_semantic_use(ctx, &source, "read");
   address = assembler_address_expr(source_symbol, buffer, sizeof(buffer));
   if (source.offset) emit(&es_code, "    lda %s + %d\n", address, source.offset);
   else emit(&es_code, "    lda %s\n", address);
   emit(&es_code, "    lsr\n    tax\n");
   emit_lvalue_semantic_use(ctx, &table, "read");
   address = assembler_address_expr(table_symbol, buffer, sizeof(buffer));
   emit(&es_code, "    lda %s,x\n", address);
   emit_statement_source_marker(shift);
   emit(&es_code, "    bcc %s\n", selected);
   for (int i = 0; i < bits; ++i) emit(&es_code, "    lsr\n");
   emit(&es_code, "%s:\n    tax\n    and #$%02llx\n", selected, first_mask);
   emit_statement_source_marker(list->children[start + 2]);
   guard_goto_target(first_jump, ctx, target, sizeof(target));
   emit(&es_code, "    %s %s\n    txa\n", first_zero ? "beq" : "bne", target);
   emit_statement_source_marker(toggle);
   emit_lvalue_semantic_use(ctx, &gate, "read");
   address = assembler_address_expr(gate_symbol, buffer, sizeof(buffer));
   if (gate.offset) emit(&es_code, "    ldx %s + %d\n", address, gate.offset);
   else emit(&es_code, "    ldx %s\n", address);
   emit(&es_code, "    beq %s\n    eor #$%02llx\n%s:\n    and #$%02llx\n",
        toggled, xor_mask, toggled, last_mask);
   emit_statement_source_marker(list->children[start + 4]);
   guard_goto_target(last_jump, ctx, target, sizeof(target));
   emit(&es_code, "    %s %s\n", last_zero ? "beq" : "bne", target);
   free((void *)selected);
   free((void *)toggled);
   return 5;
}

//! @brief Check an initialized private unsigned byte in an adjacent region.
static const char *private_u8_region_initializer(ASTNode *list, int start, int end, int index,
                                                 Context *ctx, ASTNode **init) {
   ASTNode *item = captured_copy_decl_item(list->children[index], false);
   const ASTNode *decl = item ? stmt_decl_node_declarator(item) : NULL;
   const char *name = decl ? declarator_name(decl) : NULL;
   ContextEntry *entry = name ? ctx_lookup(ctx, name) : NULL;
   if (!entry || entry->declarator != decl || entry->is_global || entry->is_register_x ||
       !declarator_is_plain_value(decl) || type_size_from_node(item->children[1]) != 1 ||
       !type_is_unsigned_integer(item->children[1]) || type_is_bcd_integer(item->children[1]) ||
       is_empty(item->children[item->count - 1]) ||
       byte_region_mentions_outside(list, name, list, start, end - start + 1)) return NULL;
   *init = (ASTNode *)unwrap_expr_node(item->children[item->count - 1]);
   return name;
}

//! @brief Keep a private bounded index in X for two mapped stores or guards.
static bool compile_mapped_index_pair(ASTNode *list, int start, Context *ctx) {
   ASTNode *init;
   const char *name;
   ContextEntry *entry;
   int upper;
   bool stores, guards = true;
   ASTNode *jump[2];
   if (!ctx || ctx->statement_root != list || ctx->register_x_active || start + 2 >= list->count ||
       !(name = private_u8_region_initializer(list, start, start + 2, start, ctx, &init)) ||
       dual_index_mentions(init, name) || !stmt_ordinary_byte_index(ctx, init) ||
       !direct_u8_expr_range(ctx, init, NULL, &upper) || !(entry = ctx_lookup(ctx, name))) return false;
   entry->is_register_x = true;
   ctx->register_x_active = true;
   stores = compile_mapped_u8_store(ctx, list->children[start + 1], upper, false) &&
            compile_mapped_u8_store(ctx, list->children[start + 2], upper, false);
   for (int i = 0; i < 2 && !stores; ++i) {
      ASTNode *guard = list->children[start + 1 + i];
      if (!(jump[i] = conditional_goto_arm(guard, ctx)) ||
          !compile_mapped_u8_compare(ctx, guard->children[0], upper, NULL)) {
         guards = false;
         break;
      }
   }
   entry->is_register_x = false;
   ctx->register_x_active = false;
   if (!stores && !guards) return false;

   emit_statement_source_marker(list->children[start]);
   if (!compile_direct_u8_expr_to_index_register(ctx, init, 'x'))
      error_unreachable("validated mapped byte index could not be lowered");
   entry->is_register_x = true;
   ctx->register_x_active = true;
   for (int i = 0; i < 2; ++i) {
      ASTNode *stmt = list->children[start + 1 + i];
      emit_statement_source_marker(stmt);
      if (stores) {
         if (!compile_mapped_u8_store(ctx, stmt, upper, true))
            error_unreachable("validated mapped-store pair could not be lowered");
      } else {
         char target[512];
         guard_goto_target(jump[i], ctx, target, sizeof(target));
         if (!compile_mapped_u8_compare(ctx, stmt->children[0], upper, target))
            error_unreachable("validated mapped guard pair could not be lowered");
      }
   }
   entry->is_register_x = false;
   ctx->register_x_active = false;
   return true;
}

//! @brief Forward an indexed pointer-view read straight into an explicit A handoff.
static bool compile_pointer_view_a_handoff(ASTNode *list, int start, Context *ctx) {
   ASTNode *init, *index, *handoff, *reg;
   LValueRef backing, byte;
   char ptr[256], buffer[256];
   const char *name, *source, *operand;
   if (!ctx || ctx->statement_root != list || ctx->register_x_active || start + 1 >= list->count ||
       !(handoff = list->children[start + 1]) || strcmp(handoff->name, "dra_assign") || handoff->count != 2 ||
       !(reg = handoff->children[0]) || reg->kind != AST_DRA || !reg->strval || strcmp(reg->strval, "$A") ||
       !(source = expr_bare_identifier_name(handoff->children[1])) ||
       !(name = private_u8_region_initializer(list, start, start + 1, start, ctx, &init)) ||
       strcmp(name, source) || !stmt_zp_pointer_view_byte(ctx, init, &backing, &byte, ptr, sizeof(ptr), &index) ||
       !stmt_ordinary_byte_index(ctx, index)) return false;

   require_lvalue_readable(&byte);
   emit_statement_source_marker(list->children[start]);
   if (!compile_direct_u8_expr_to_index_register(ctx, index, 'y'))
      error_unreachable("validated pointer-view index could not be lowered");
   emit_lvalue_semantic_use(ctx, &backing, "read");
   operand = assembler_address_expr(ptr, buffer, sizeof(buffer));
   emit_statement_source_marker(handoff);
   emit(&es_code, "    lda (%s + %d),y\n", operand, backing.offset);
   return true;
}

//! @brief Extract a packed byte using the same sampled byte for its index and odd-bit test.
//! Index transfers, direct or indirect reads and the optional Y reload
//! preserve LSR's carry even if the read can observe the sampled storage.
static int compile_pointer_view_odd_extract(ASTNode *list, int start, Context *ctx) {
   ASTNode *sample, *load, *index, *reload = NULL, *guard, *test, *shift, *result;
   LValueRef from, backing, byte, y, out[2];
   char src[256], ptr[256], ysym[256], dst[2][256], buffer[256];
   const char *sample_name, *packed_name, *name, *join, *operand;
   long long one, bits, mask;
   int count = 0, end;
   bool pointer;
   if (!ctx || ctx->statement_root != list || ctx->register_x_active || start + 3 >= list->count) return 0;
   end = start + 3 + !strcmp(list->children[start + 2]->name, "dra_assign");
   if (end >= list->count ||
       !(sample_name = private_u8_region_initializer(list, start, end, start, ctx, &sample)) ||
       !(packed_name = private_u8_region_initializer(list, start, end, start + 1, ctx, &load)) ||
       !strcmp(sample_name, packed_name) ||
       classify_incdec_lvalue_expr(sample, NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, sample, &from, src, sizeof(src)) || from.is_address_view ||
       from.read_expr || !type_is_unsigned_integer(from.type) ||
       !strcmp(from.name, sample_name) || !strcmp(from.name, packed_name)) return 0;
   pointer = stmt_zp_pointer_view_byte(ctx, load, &backing, &byte, ptr, sizeof(ptr), &index);
   if (!pointer) {
      ASTNode *subscript;
      if (end != start + 3 || !load || strcmp(load->name, "lvalue") || load->count != 2 ||
          !(subscript = load->children[1]) || strcmp(subscript->name, "[") || subscript->count != 2 ||
          !is_empty(subscript->children[0]) || !resolve_ref_argument_lvalue(ctx, load, &byte) ||
          !byte.name || !byte.is_global || byte.size != 1 || byte.base_offset || byte.is_bitfield ||
          byte.is_ref || byte.is_absolute_ref || byte.is_swapram || byte.is_address_view || byte.read_expr ||
          declarator_array_count(byte.base_declarator) <= 0 ||
          declarator_first_element_size(byte.base_type, byte.base_declarator) != 1 ||
          !type_is_unsigned_integer(byte.type) || type_is_bcd_integer(byte.type)) return 0;
      ContextEntry array = { .name = byte.name, .type = byte.base_type,
         .declarator = byte.base_declarator, .is_global = true, .is_zeropage = byte.is_zeropage };
      if (!entry_symbol_name(ctx, &array, ptr, sizeof(ptr))) return 0;
      index = subscript->children[1];
   }
   index = (ASTNode *)unwrap_expr_node(index);
   if (!index || strcmp(index->name, ">>") || index->count != 2 ||
       !(name = expr_bare_identifier_name(index->children[0])) || strcmp(name, sample_name) ||
       !expr_is_integer_constant_expr(index->children[1], &one) || one != 1 ||
       type_is_bcd_integer(expr_value_type(index->children[1], ctx))) return 0;
   if (pointer) {
      if (end != start + 4) return 0;
      reload = list->children[start + 2];
      if (!reload || strcmp(reload->name, "dra_assign") || reload->count != 2 ||
       reload->children[0]->kind != AST_DRA || strcmp(reload->children[0]->strval, "$Y") ||
       classify_incdec_lvalue_expr(reload->children[1], NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, reload->children[1], &y, ysym, sizeof(ysym)) ||
       !strcmp(y.name, sample_name) || !strcmp(y.name, packed_name) ||
          !type_is_unsigned_integer(y.type) || y.is_address_view || y.read_expr) return 0;
   }
   guard = list->children[end - 1];
   if (!guard || strcmp(guard->name, "if_stmt") || guard->count < 2 ||
       (guard->count > 2 && !is_empty(guard->children[2]))) return 0;
   test = (ASTNode *)unwrap_expr_node(guard->children[0]);
   shift = (ASTNode *)unwrap_expr_node(single_branch_statement(guard->children[1]));
   if (!test || strcmp(test->name, "&") || test->count != 2 ||
       !(name = expr_bare_identifier_name(test->children[0])) || strcmp(name, sample_name) ||
       !expr_is_integer_constant_expr(test->children[1], &one) || one != 1 ||
       type_is_bcd_integer(expr_value_type(test->children[1], ctx)) ||
       !shift || strcmp(shift->name, "assign_expr") || shift->count != 3 ||
       !shift->children[0]->strval || strcmp(shift->children[0]->strval, ">>=") ||
       !(name = expr_bare_identifier_name(shift->children[1])) || strcmp(name, packed_name) ||
       !expr_is_integer_constant_expr(shift->children[2], &bits) || bits < 1 || bits > 7 ||
       type_is_bcd_integer(expr_value_type(shift->children[2], ctx))) return 0;
   result = (ASTNode *)unwrap_expr_node(list->children[end]);
   while (result && !strcmp(result->name, "assign_expr") && result->count == 3) {
      if (count >= 2 || !result->children[0]->strval || strcmp(result->children[0]->strval, ":=") ||
          classify_incdec_lvalue_expr(result->children[1], NULL, NULL) ||
          !stmt_direct_u8_scalar_symbol(ctx, result->children[1], &out[count], dst[count], sizeof(dst[count])) ||
          out[count].is_address_view || out[count].write_expr || !type_is_unsigned_integer(out[count].type) ||
          !strcmp(out[count].name, sample_name) || !strcmp(out[count].name, packed_name)) return 0;
      ++count;
      result = (ASTNode *)unwrap_expr_node(result->children[2]);
   }
   if (!count || !result || strcmp(result->name, "&") || result->count != 2 ||
       !(name = expr_bare_identifier_name(result->children[0])) || strcmp(name, packed_name) ||
       !expr_is_integer_constant_expr(result->children[1], &mask) || mask < 0 || mask > 255 ||
       type_is_bcd_integer(expr_value_type(result->children[1], ctx))) return 0;

   require_lvalue_readable(&from);
   require_lvalue_readable(&byte);
   if (pointer) require_lvalue_readable(&y);
   for (int i = 0; i < count; ++i) require_lvalue_writable(&out[i]);
   join = next_label("odd_extract_low");
   if (!join) return 0;
   emit_statement_source_marker(list->children[start]);
   emit_lvalue_semantic_use(ctx, &from, "read");
   emit_load_a_from_expr_address(assembler_address_expr(src, buffer, sizeof(buffer)), from.offset);
   emit_statement_source_marker(list->children[start + 1]);
   operand = assembler_address_expr(ptr, buffer, sizeof(buffer));
   if (pointer) {
      emit_lvalue_semantic_use(ctx, &backing, "read");
      emit(&es_code, "    lsr\n    tay\n    lda (%s + %d),y\n", operand, backing.offset);
      emit_statement_source_marker(reload);
      emit_lvalue_semantic_use(ctx, &y, "read");
      emit_fixed_address_op("ldy", assembler_address_expr(ysym, buffer, sizeof(buffer)), y.offset);
   } else {
      emit_lvalue_semantic_use(ctx, &byte, "read");
      emit(&es_code, "    lsr\n    tax\n    lda %s,x\n", operand);
   }
   emit_statement_source_marker(guard);
   emit(&es_code, "    bcc.same %s\n", join);
   for (int i = 0; i < bits; ++i) emit(&es_code, "    lsr\n");
   emit_statement_source_marker(list->children[end]);
   emit(&es_code, "%s:\n    and #$%02llx\n", join, mask);
   for (int i = count - 1; i >= 0; --i) {
      emit_lvalue_semantic_use(ctx, &out[i], "write");
      emit_store_a_to_expr_address(assembler_address_expr(dst[i], buffer, sizeof(buffer)), out[i].offset);
   }
   free((void *)join);
   return end - start + 1;
}

//! @brief Lower a suffix of one statement list.
static void compile_statement_list_range(ASTNode *node, Context *ctx, int start_index);

//! @brief Require every use of a register-only local to be an array index.
//!
//! The counted-loop safety checker also permits the live X variable as an
//! ordinary byte expression.  That is useful for loops, but this tail-local
//! allocation intentionally has a narrower contract: X is the address index
//! and no storage symbol is emitted.  Reject bare value uses so later generic
//! expression paths can never name the suppressed local slot.
static bool register_x_local_uses_are_indexes(ASTNode *node, const char *name,
                                               bool index_context) {
   const char *bare;
   if (!node || !name) return true;

   bare = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(node));
   if (bare && !strcmp(bare, name)) return index_context;
   if (node->kind == AST_IDENTIFIER && node->strval && !strcmp(node->strval, name))
      return index_context;

   if (!strcmp(node->name, "[") && node->count >= 2) {
      if (node->children[0] && !register_x_local_uses_are_indexes(node->children[0], name, false))
         return false;
      return !node->children[1] ||
             register_x_local_uses_are_indexes(node->children[1], name, true);
   }
   for (int i = 0; i < node->count; ++i) {
      if (node->children[i] &&
          !register_x_local_uses_are_indexes(node->children[i], name, index_context))
         return false;
   }
   return true;
}

static bool register_x_local_tail_uses_are_indexes(ASTNode *node, const char *name, int start) {
   if (!node || strcmp(node->name, "statement_list")) return false;
   for (int i = start; i < node->count; ++i) {
      if (node->children[i] &&
          !register_x_local_uses_are_indexes(node->children[i], name, false))
         return false;
   }
   return true;
}

//! @brief Prove a conditional register-local expression cannot clobber X.
//! Local uses are restricted to immediate equality tests. All other leaves
//! are constants or ordinary direct byte scalars; no aliases or side effects.
static bool conditional_x_expr(ASTNode *expr, Context *ctx, const char *name) {
   long long value;
   LValueRef lv;
   char symbol[256];
   const char *bare;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr) return false;
   if (expr_is_integer_constant_expr(expr, &value))
      return value >= 0 && value <= 255 &&
             !type_is_bcd_integer(expr_value_type(expr, ctx));
   bare = expr_bare_identifier_name(expr);
   if (bare) return strcmp(bare, name) &&
      stmt_direct_u8_scalar_symbol(ctx, expr, &lv, symbol, sizeof(symbol));
   if (expr->count == 1 && !strcmp(expr->name, "!"))
      return conditional_x_expr(expr->children[0], ctx, name);
   if (expr->count != 2) return false;
   if (!strcmp(expr->name, "==") || !strcmp(expr->name, "!=")) {
      bare = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(expr->children[0]));
      if (bare && !strcmp(bare, name))
         return expr_is_integer_constant_expr(expr->children[1], &value) &&
                value >= 0 && value <= 255 &&
                !type_is_bcd_integer(expr_value_type(expr->children[1], ctx));
   }
   if (strcmp(expr->name, "&&") && strcmp(expr->name, "||") &&
       strcmp(expr->name, "==") && strcmp(expr->name, "!=") &&
       strcmp(expr->name, "&") && strcmp(expr->name, "|") && strcmp(expr->name, "^"))
      return false;
   if (strcmp(expr->name, "&&") && strcmp(expr->name, "||") &&
       !register_x_local_uses_are_indexes(expr, name, false)) return false;
   return conditional_x_expr(expr->children[0], ctx, name) &&
          conditional_x_expr(expr->children[1], ctx, name);
}

//! @brief Accept only constant updates, conditional joins and direct X stores.
static bool conditional_x_tail(ASTNode *body, int start, Context *ctx, const char *name) {
   if (!body || strcmp(body->name, "statement_list")) return false;
   for (int i = start; i < body->count; i++) {
      ASTNode *stmt = body->children[i];
      const char *dst, *src;
      long long value;
      LValueRef lv;
      char symbol[256];
      if (!stmt) return false;
      if (!strcmp(stmt->name, "if_stmt") && stmt->count >= 2) {
         if (!conditional_x_expr(stmt->children[0], ctx, name) ||
             !conditional_x_tail(stmt->children[1], 0, ctx, name) ||
             (stmt->count > 2 && !is_empty(stmt->children[2]) &&
              !conditional_x_tail(stmt->children[2], 0, ctx, name))) return false;
         continue;
      }
      if (strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
          !stmt->children[0]->strval || strcmp(stmt->children[0]->strval, ":=")) return false;
      dst = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(stmt->children[1]));
      if (dst && !strcmp(dst, name)) {
         if (!expr_is_integer_constant_expr(stmt->children[2], &value) ||
             value < 0 || value > 255 ||
             type_is_bcd_integer(expr_value_type(stmt->children[2], ctx))) return false;
      } else {
         src = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(stmt->children[2]));
         if (!src || strcmp(src, name) ||
             !stmt_direct_u8_scalar_symbol(ctx, stmt->children[1], &lv, symbol, sizeof(symbol)) ||
             lv.object_is_const) return false;
      }
   }
   return true;
}

//! @brief Branch on a validated condition, consuming local tests with CPX.
static void emit_conditional_x_branch(ASTNode *expr, Context *ctx, const char *name,
                                       const char *label, bool when_true) {
   const char *bare;
   long long value;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (expr->count == 1 && !strcmp(expr->name, "!")) {
      emit_conditional_x_branch(expr->children[0], ctx, name, label, !when_true);
      return;
   }
   if (expr->count == 2 && (!strcmp(expr->name, "&&") || !strcmp(expr->name, "||"))) {
      bool conjunction = !strcmp(expr->name, "&&");
      if (conjunction != when_true) {
         emit_conditional_x_branch(expr->children[0], ctx, name, label, when_true);
         emit_conditional_x_branch(expr->children[1], ctx, name, label, when_true);
      } else {
         const char *end = next_label("x_condition_end");
         emit_conditional_x_branch(expr->children[0], ctx, name, end, !when_true);
         emit_conditional_x_branch(expr->children[1], ctx, name, label, when_true);
         emit(&es_code, "%s:\n", end);
         free((void *)end);
      }
      return;
   }
   bare = expr->count == 2 ?
      expr_bare_identifier_name((ASTNode *)unwrap_expr_node(expr->children[0])) : NULL;
   if (bare && !strcmp(bare, name) &&
       (!strcmp(expr->name, "==") || !strcmp(expr->name, "!=")) &&
       expr_is_integer_constant_expr(expr->children[1], &value)) {
      LValueRef lv;
      if (!resolve_ref_argument_lvalue(ctx, expr->children[0], &lv))
         error_unreachable("conditional X local lost its lvalue");
      require_lvalue_readable(&lv);
      emit_lvalue_semantic_use(ctx, &lv, "read");
      emit(&es_code, "    cpx #$%02x\n    %s %s\n", (unsigned)value,
           (!strcmp(expr->name, "==") == when_true) ? "beq" : "bne", label);
      return;
   }
   if (!when_true) {
      if (!compile_condition_branch_false(expr, ctx, label))
         error_unreachable("validated X condition failed to lower");
   } else {
      const char *end = next_label("x_condition_false");
      if (!compile_condition_branch_false(expr, ctx, end))
         error_unreachable("validated X condition failed to lower");
      emit(&es_code, "    jmp %s\n%s:\n", label, end);
      free((void *)end);
   }
}

static void emit_conditional_x_tail(ASTNode *body, int start, Context *ctx, const char *name) {
   for (int i = start; i < body->count; i++) {
      ASTNode *stmt = body->children[i];
      LValueRef lv;
      char symbol[256], buffer[256];
      long long value;
       emit_statement_source_marker(stmt);

      if (!strcmp(stmt->name, "if_stmt")) {
         const char *otherwise = next_label("x_local_else");
         bool has_else = stmt->count > 2 && !is_empty(stmt->children[2]);
         const char *end = has_else ? next_label("x_local_end") : NULL;
         emit_conditional_x_branch(stmt->children[0], ctx, name, otherwise, false);
         emit_conditional_x_tail(stmt->children[1], 0, ctx, name);
         if (has_else) emit(&es_code, "    jmp %s\n", end);
         emit(&es_code, "%s:\n", otherwise);
         if (has_else) {
            emit_conditional_x_tail(stmt->children[2], 0, ctx, name);
            emit(&es_code, "%s:\n", end);
            free((void *)end);
         }
         free((void *)otherwise);
      } else {
         const char *dst = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(stmt->children[1]));
         if (!resolve_lvalue(ctx, stmt->children[1], &lv))
            error_unreachable("conditional X destination lost its lvalue");
         require_lvalue_writable(&lv);
         emit_lvalue_semantic_use(ctx, &lv, "write");
         if (dst && !strcmp(dst, name)) {
            if (!expr_is_integer_constant_expr(stmt->children[2], &value))
               error_unreachable("conditional X constant changed");
            emit(&es_code, "    ldx #$%02x\n", (unsigned)value);
         } else {
            LValueRef src;
            if (!resolve_ref_argument_lvalue(ctx, stmt->children[2], &src) ||
                !stmt_direct_u8_scalar_symbol(ctx, stmt->children[1], &lv, symbol, sizeof(symbol)))
               error_unreachable("conditional X store changed");
            require_lvalue_readable(&src);
            emit_lvalue_semantic_use(ctx, &src, "read");
            const char *address = assembler_address_expr(symbol, buffer, sizeof(buffer));
            if (lv.offset) emit(&es_code, "    stx %s + %d\n", address, lv.offset);
            else emit(&es_code, "    stx %s\n", address);
         }
      }
   }
}

//! @brief Check lexical uses before eliminating a loop-local storage slot.
static bool dual_index_mentions(ASTNode *node, const char *name) {
   if (!node) return false;
   if (node->kind == AST_IDENTIFIER && node->strval && !strcmp(node->strval, name))
      return true;
   /* Inline assembly may spell the generated function$local symbol directly. */
   if (node->kind == AST_ASM && node->strval && strstr(node->strval, name))
      return true;
   for (int i = 0; i < node->count; ++i) {
      if (dual_index_mentions(node->children[i], name)) return true;
   }
   return false;
}

//! @brief Classify a direct byte-array access and format its base address.
static bool dual_index_array(Context *ctx, ASTNode *expr, const char *index,
                              LValueRef *lv, char *symbol, size_t size) {
   ContextEntry base;
   if (!counted_loop_x_direct_array_operand(expr, ctx, index) ||
       !resolve_ref_argument_lvalue(ctx, expr, lv)) return false;
   base = (ContextEntry){ .name = lv->name, .type = lv->base_type,
      .declarator = lv->base_declarator, .is_static = lv->is_static,
      .is_zeropage = lv->is_zeropage, .is_global = lv->is_global,
      .offset = lv->base_offset,
      .size = declarator_storage_size(lv->base_type, lv->base_declarator) };
   return entry_symbol_name(ctx, &base, symbol, size);
}

//! @brief Keep both induction variables of a byte-copy loop in X and Y.
//!
//! Recognize a byte-local initializer immediately followed by a nonempty,
//! unit-stride ascending counted loop containing only `dst[x] := src[y]; y++`
//! (or y--). An optional direct guard adjusts the seed once without clobbering Y.
//! Neither local escapes, and Y is dead after the loop. Prove the
//! entire shape before emitting: calls, pointers, address bindings, control
//! transfers, extra work, and later uses retain ordinary lowering. This is not
//! a memcpy: each read/write stays ordered, even for overlapping arrays.
static int compile_dual_index_copy_loop(ASTNode *node, int start, Context *ctx) {
   ASTNode *decl, *list, *item, *type, *declarator, *initializer;
   ASTNode *loop, *body, *copy, *update, *guard = NULL, *adjust = NULL;
   ContextEntry *x_entry = NULL;
   ContextEntry *y_entry;
   const char *y_name;
   const char *update_name;
   const char *label;
   const char *formatted;
   int initial, limit, step, loop_at = start + 1;
   bool increment, prefix, adjust_up = false;
   LValueRef src, dst;
   char src_symbol[256], dst_symbol[256], buffer[256];

   if (!node || !ctx || ctx->register_x_active || pending_loop_label_name ||
       start + 1 >= node->count) return 0;
   decl = node->children[start];
   if (!decl || strcmp(decl->name, "defdecl_stmt") || decl->count < 1 ||
       !(list = decl->children[0]) || list->count != 1 ||
       !(item = list->children[0]) || item->count < 4 || !is_empty(item->children[0]))
      return 0;
   type = item->children[1];
   declarator = (ASTNode *)stmt_decl_node_declarator(item);
   initializer = item->children[item->count - 1];
   y_name = declarator_name(declarator);
   if (!y_name || is_empty(initializer) || type_size_from_node(type) != 1 ||
       type_is_signed_integer(type) || type_is_bcd_integer(type) ||
       !declarator_is_plain_value(declarator) ||
       !direct_u8_expr_range(ctx, initializer, NULL, NULL) ||
       dual_index_mentions(initializer, y_name)) return 0;
   y_entry = ctx_lookup(ctx, y_name);
   if (!y_entry || y_entry->size != 1 || y_entry->is_global ||
       y_entry->is_absolute_ref || y_entry->is_ref || y_entry->is_swapram) return 0;
   loop = node->children[loop_at];
   if (loop && !strcmp(loop->name, "if_stmt")) {
       const char *adjusted;
       if (node != ctx->statement_root || loop_at + 1 >= node->count || loop->count < 2 ||
           (loop->count > 2 && !is_empty(loop->children[2])) ||
           dual_index_mentions(loop->children[0], y_name) ||
           !compile_direct_u8_guard_test(ctx, loop->children[0], NULL, false) ||
           !(adjust = (ASTNode *)unwrap_expr_node(single_branch_statement(loop->children[1]))) ||
           !classify_incdec_lvalue_expr(adjust, &adjust_up, NULL) || adjust->count != 3 ||
           !is_empty(adjust->children[1]) || !(adjusted = counted_loop_incdec_name(adjust)) ||
           strcmp(adjusted, y_name)) return 0;
       guard = loop;
       loop = node->children[++loop_at];
   }
   if (!loop || strcmp(loop->name, "for_stmt") ||
       !classify_register_counted_for(loop, ctx, &x_entry, &initial, &limit, &step) ||
       step != 1 || initial >= limit || !x_entry ||
       !strcmp(x_entry->name, y_name) || dual_index_mentions(initializer, x_entry->name) ||
       (guard && dual_index_mentions(guard, x_entry->name)))
      return 0;
   body = loop->children[3];
   if (!body || strcmp(body->name, "statement_list") || body->count != 2) return 0;
   copy = (ASTNode *)unwrap_expr_node(body->children[0]);
   update = (ASTNode *)unwrap_expr_node(body->children[1]);
   if (!copy || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
       !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=") ||
       !update || !classify_incdec_lvalue_expr(update, &increment, &prefix) ||
       !(update_name = counted_loop_incdec_name(update)) || strcmp(update_name, y_name) ||
       !dual_index_array(ctx, copy->children[1], x_entry->name,
                         &dst, dst_symbol, sizeof(dst_symbol)) ||
       !dual_index_array(ctx, copy->children[2], y_name,
                         &src, src_symbol, sizeof(src_symbol))) return 0;
   for (int i = loop_at + 1; i < node->count; ++i) {
      if (dual_index_mentions(node->children[i], y_name)) return 0;
   }
   for (int i = 0; i < start; ++i) {
      if (dual_index_mentions(node->children[i], y_name)) return 0;
   }
   (void)prefix; /* The update's value is discarded. */
   require_lvalue_readable(&src);
   require_lvalue_writable(&dst);
   label = next_label("dual_index_copy");
   if (!label) return 0;
   if (!compile_direct_u8_expr_to_index_register(ctx, initializer, 'y')) {
      free((void *)label);
      return 0;
   }
   if (guard) {
      const char *ready = next_label("dual_index_ready");
      emit_statement_source_marker(guard);
      if (!compile_direct_u8_guard_test(ctx, guard->children[0], ready, false))
         error_unreachable("validated dual-index guard could not be lowered");
      emit_statement_source_marker(adjust);
      emit(&es_code, "    %s\n%s:\n", adjust_up ? "iny" : "dey", ready);
      free((void *)ready);
   }
   emit_lvalue_semantic_use(ctx, &src, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit(&es_code, "    ldx #$%02x\n%s:\n", (unsigned)initial, label);
   formatted = assembler_address_expr(src_symbol, buffer, sizeof(buffer));
   if (src.base_offset) emit(&es_code, "    lda %s + %d,y\n", formatted, src.base_offset);
   else emit(&es_code, "    lda %s,y\n", formatted);
   formatted = assembler_address_expr(dst_symbol, buffer, sizeof(buffer));
   if (dst.base_offset) emit(&es_code, "    sta %s + %d,x\n", formatted, dst.base_offset);
   else emit(&es_code, "    sta %s,x\n", formatted);
   emit(&es_code, increment ? "    iny\n" : "    dey\n");
   emit(&es_code, "    inx\n    cpx #$%02x\n    bcc %s\n", (unsigned)limit, label);
   free((void *)label);
   return loop_at - start + 1;
}

//! @brief Keep one initialized byte local in X for a proven-safe statement tail.
//!
//! This is the non-loop counterpart to the counted-loop X allocator.  It is
//! intentionally narrow: one ordinary unsigned-byte local declaration, one
//! side-effect-safe byte initializer, and a remaining statement tail already
//! proven not to clobber X.  The source local keeps normal lexical semantics but
//! needs no activation storage when every use can consume the live X value.
static int compile_register_x_local_tail(ASTNode *node, int start, Context *ctx) {
   ASTNode *stmt;
   ASTNode *list;
   ASTNode *item;
   ASTNode *modifiers;
   ASTNode *type;
   ASTNode *declarator;
   ASTNode *initializer;
   const char *name;
   ContextEntry *entry;
   bool saved_register_x_active;
   bool saved_entry_register_x;
   bool conditional_tail;

   if (!node || !ctx || ctx->register_x_active || start < 0 || start >= node->count)
      return 0;
   stmt = node->children[start];
   if (!stmt || strcmp(stmt->name, "defdecl_stmt") || stmt->count < 1 ||
       !(list = stmt->children[0]) || list->count != 1 ||
       !(item = list->children[0]) || item->count < 4 || !is_empty(item->children[0]))
      return 0;

   modifiers = item->children[0];
   type = item->children[1];
   declarator = (ASTNode *)stmt_decl_node_declarator(item);
   initializer = item->children[item->count - 1];
   name = declarator_name(declarator);
   if (!name || !is_empty(modifiers) || is_empty(initializer) ||
       type_size_from_node(type) != 1 || type_is_signed_integer(type) ||
       type_is_bcd_integer(type) || declarator_pointer_depth(declarator) != 0 ||
        !counted_loop_x_safe_byte_expr(initializer, ctx, NULL, true))
       return 0;
   conditional_tail = conditional_x_tail(node, start + 1, ctx, name);
   if (!conditional_tail &&
       (!counted_loop_x_safe_body_range(node, ctx, name, start + 1) ||
        !register_x_local_tail_uses_are_indexes(node, name, start + 1))) return 0;

   entry = ctx_lookup(ctx, name);
   if (!entry || entry->size != 1 || entry->is_global || entry->is_absolute_ref ||
       entry->is_ref || entry->is_swapram)
      return 0;

   {
      long long initial;
      if (conditional_tail && expr_is_integer_constant_expr(initializer, &initial) &&
          initial >= 0 && initial <= 255 &&
          !type_is_bcd_integer(expr_value_type(initializer, ctx))) {
         emit(&es_code, "    ldx #$%02x\n", (unsigned)initial);
      } else if (!compile_direct_u8_expr_to_index_register(ctx, initializer, 'x')) {
         return 0;
      }
   }

   saved_register_x_active = ctx->register_x_active;
   saved_entry_register_x = entry->is_register_x;
   entry->is_register_x = true;
   ctx->register_x_active = true;
   if (conditional_tail) emit_conditional_x_tail(node, start + 1, ctx, name);
   else compile_statement_list_range(node, ctx, start + 1);
   entry->is_register_x = saved_entry_register_x;
   ctx->register_x_active = saved_register_x_active;
   return node->count - start;
}

//! @brief Check the whole function except an adjacent declaration/consumer pair.
static bool dead_byte_register_mentions_outside(const ASTNode *node, const char *name,
                                               const ASTNode *decl, const ASTNode *load) {
   if (!node || node == decl || node == load) return false;
   if (node->kind == AST_IDENTIFIER && node->strval && !strcmp(node->strval, name))
      return true;
   if (node->kind == AST_ASM && node->strval && strstr(node->strval, name))
      return true;
   for (int i = 0; i < node->count; ++i) {
      if (dead_byte_register_mentions_outside(node->children[i], name, decl, load))
         return true;
   }
   return false;
}

//! @brief Forward a dead automatic byte into an adjacent explicit register load.
//! Across the entire function no other lexical/assembly use or shadow may
//! observe the slot, including outside a nested block containing the pair.
//! Even a backedge repeats the initializer and consumer atomically.
static int compile_dead_byte_register_tail(ASTNode *node, int start, Context *ctx) {
   ASTNode *decl, *items, *item, *initializer, *load;
   const ASTNode *declarator;
   const char *name, *source, *reg;
   ContextEntry *entry;
    if (!node || !ctx || !ctx->statement_root || start + 1 >= node->count) return 0;
   decl = node->children[start];
   load = node->children[start + 1];
   if (!decl || strcmp(decl->name, "defdecl_stmt") || decl->count < 1 ||
       !(items = decl->children[0]) || items->count != 1 ||
       !(item = items->children[0]) || item->count < 4 ||
       !is_empty(item->children[0]) || !load || strcmp(load->name, "dra_assign") ||
       load->count != 2 || load->children[0]->kind != AST_DRA) return 0;
   declarator = stmt_decl_node_declarator(item);
   name = declarator_name(declarator);
   initializer = item->children[item->count - 1];
   source = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(load->children[1]));
   reg = load->children[0]->strval;
   if (!name || !source || strcmp(name, source) || !reg ||
       (strcmp(reg, "$A") && strcmp(reg, "$X") && strcmp(reg, "$Y")) ||
       type_size_from_node(item->children[1]) != 1 ||
       type_is_signed_integer(item->children[1]) || type_is_bcd_integer(item->children[1]) ||
       declarator_pointer_depth(declarator) || declarator_array_count(declarator) ||
        is_empty(initializer) || dual_index_mentions(initializer, name)) return 0;
   if (dead_byte_register_mentions_outside(ctx->statement_root, name, decl, load))
      return 0;
   entry = ctx_lookup(ctx, name);
    if (!entry || entry->size != 1 || entry->is_global ||
         entry->is_absolute_ref || entry->is_ref ||
         entry->is_swapram || entry->is_register_x) return 0;
      if (!strcmp(reg, "$A") && compile_mapped_u8_access_in_x(ctx, initializer, false, -1, true)) {
        emit_statement_source_marker(load);
        return 2;
     }
     if (ctx->register_x_active || !direct_u8_expr_range(ctx, initializer, NULL, NULL)) return 0;
    if (!strcmp(reg, "$A")) {
       ASTNode *value = (ASTNode *)unwrap_expr_node(initializer);
       LValueRef element;
       /* The final indexed LDA already supplies the A value and N/Z that
          the explicit load would establish. Don't omit a load after an
          arbitrary arithmetic initializer. */
       if (!value || strcmp(value->name, "lvalue") || value->count != 2 ||
           !value->children[1] || strcmp(value->children[1]->name, "[") ||
           !resolve_lvalue(ctx, value, &element) || element.size != 1 ||
           element.indirect || element.is_ref || element.is_absolute_ref || element.is_swapram ||
           declarator_array_count(element.base_declarator) <= 0) return 0;
       emit_statement_source_marker(load);
       return compile_direct_u8_expr_to_a(ctx, initializer) ? 2 : 0;
    }
    if (!compile_direct_u8_expr_to_a(ctx, initializer)) return 0;
   emit_statement_source_marker(load);
   emit(&es_code, "%s\n    %s\n%s\n", EMIT_DRA_BEGIN_MARKER,
        !strcmp(reg, "$X") ? "tax" : "tay", EMIT_DRA_END_MARKER);
   return 2;
}

//! @brief Forward an unobservable automatic X snapshot into a split address or goto guard.
//! The declaration, capture and consumer are adjacent at function scope. No
//! earlier/later C use, address escape or assembler spelling may observe the slot.
static int compile_captured_x_consumer(ASTNode *list, int start, Context *ctx) {
   ASTNode *decl, *items, *item, *capture, *source;
   const ASTNode *declarator;
   const char *name, *target;
   ContextEntry *entry;
   bool lowered;
   int count = 3;
   if (!list || !ctx || ctx->statement_root != list || ctx->register_x_active ||
       start + 2 >= list->count) return 0;
   decl = list->children[start];
   capture = list->children[start + 1];
   if (!decl || strcmp(decl->name, "defdecl_stmt") || decl->count < 1 ||
       !(items = decl->children[0]) || items->count != 1 ||
       !(item = items->children[0]) || item->count < 4 ||
       !is_empty(item->children[0]) || !is_empty(item->children[item->count - 1]) ||
       !capture || strcmp(capture->name, "assign_expr") || capture->count != 3 ||
       !capture->children[0]->strval || strcmp(capture->children[0]->strval, ":=")) return 0;
   declarator = stmt_decl_node_declarator(item);
   name = declarator_name(declarator);
   target = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(capture->children[1]));
   source = (ASTNode *)unwrap_expr_node(capture->children[2]);
   if (!name || !target || strcmp(name, target) || !source || source->kind != AST_DRA ||
       !source->strval || strcmp(source->strval, "$X") ||
       type_size_from_node(item->children[1]) != 1 ||
       !type_is_unsigned_integer(item->children[1]) || type_is_bcd_integer(item->children[1]) ||
       declarator_pointer_depth(declarator) || declarator_array_count(declarator)) return 0;
   for (int i = 0; i < list->count; ++i) {
      if (i >= start && i <= start + 2) continue;
      if (dual_index_mentions(list->children[i], name)) return 0;
   }
   entry = ctx_lookup(ctx, name);
   if (!entry || entry->size != 1 || entry->is_global || entry->is_ref ||
       entry->is_absolute_ref || entry->is_swapram || entry->is_register_x) return 0;
   entry->is_register_x = true;
   ctx->register_x_active = true;
   lowered = compile_direct_indexed_split_address(ctx, list->children[start + 2]);
   if (!lowered) {
      ASTNode *guard = list->children[start + 2];
      ASTNode *jump = direct_byte_guard_goto(guard, ctx);
      if (jump) {
         char target[512];
         guard_goto_target(jump, ctx, target, sizeof(target));
         lowered = compile_direct_u8_goto_test(ctx, guard->children[0], target);
      }
   }
   if (!lowered && start + 3 < list->count && !dual_index_mentions(list->children[start + 3], name)) {
      int consumed = compile_dead_byte_register_tail(list, start + 2, ctx);
      if (consumed) {
         count = 2 + consumed;
         lowered = true;
      }
   }
   entry->is_register_x = false;
   ctx->register_x_active = false;
   return lowered ? count : 0;
}

//! @brief Recognize an adjacent uninitialized automatic byte and register capture.
//! The caller validates every use within its consumed range; all other mentions
//! (including addresses, assembly and shadows) must be absent at function scope.
static const char *private_byte_capture(ASTNode *list, int start, int end,
                                       Context *ctx, const char *reg) {
   ASTNode *decl, *items, *item, *capture, *source;
   const ASTNode *declarator;
   const char *name, *target;
   ContextEntry *entry;
   if (!list || !ctx || ctx->statement_root != list || start < 0 ||
       end >= list->count || start + 1 > end) return NULL;
   decl = list->children[start];
   capture = list->children[start + 1];
   if (!decl || strcmp(decl->name, "defdecl_stmt") || decl->count < 1 ||
       !(items = decl->children[0]) || items->count != 1 ||
       !(item = items->children[0]) || item->count < 4 ||
       !is_empty(item->children[0]) || !is_empty(item->children[item->count - 1]) ||
       !capture || strcmp(capture->name, "assign_expr") || capture->count != 3 ||
       !capture->children[0]->strval || strcmp(capture->children[0]->strval, ":=")) return NULL;
   declarator = stmt_decl_node_declarator(item);
   name = declarator_name(declarator);
   target = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(capture->children[1]));
   source = (ASTNode *)unwrap_expr_node(capture->children[2]);
   if (!name || !target || strcmp(name, target) || !source || source->kind != AST_DRA ||
       !source->strval || strcmp(source->strval, reg) ||
       type_size_from_node(item->children[1]) != 1 ||
       !type_is_unsigned_integer(item->children[1]) || type_is_bcd_integer(item->children[1]) ||
       !declarator_is_plain_value(declarator)) return NULL;
   for (int i = 0; i < list->count; ++i) {
      if (i >= start && i <= end) continue;
      if (dual_index_mentions(list->children[i], name)) return NULL;
   }
   entry = ctx_lookup(ctx, name);
   if (!entry || entry->size != 1 || entry->is_global ||
       entry->is_ref || entry->is_absolute_ref || entry->is_swapram ||
       entry->is_register_x || entry->object_is_const) return NULL;
   return name;
}

//! @brief Keep a biased X capture in Y for the two reads forming a split address.
static int compile_captured_x_biased_split(ASTNode *list, int start, Context *ctx) {
   ASTNode *sum;
   const char *capture, *seed, *lhs;
   ContextEntry *entry;
   bool ok;
   if (!ctx || ctx->register_x_active || start + 3 >= list->count ||
       !(capture = private_byte_capture(list, start, start + 3, ctx, "$X")) ||
       !(seed = private_u8_region_initializer(list, start, start + 3, start + 2, ctx, &sum)) ||
       !strcmp(seed, capture) || !sum || strcmp(sum->name, "+") || sum->count != 2 ||
       classify_incdec_lvalue_expr(sum->children[0], NULL, NULL) ||
       !(lhs = expr_bare_identifier_name(sum->children[0])) || strcmp(lhs, capture) ||
       dual_index_mentions(sum->children[1], capture) || dual_index_mentions(sum->children[1], seed) ||
       dual_index_mentions(list->children[start + 3], capture) ||
       !(entry = ctx_lookup(ctx, seed)) || entry->is_register_x) return 0;
   /* Use the direct-index classifier with only this private seed registered;
      the split emitter itself uses Y and preserves the physical X. */
   entry->is_register_x = ctx->register_x_active = true;
   ok = compile_y_split_address(ctx, list->children[start + 3], sum->children[1]);
   entry->is_register_x = ctx->register_x_active = false;
   return ok ? 4 : 0;
}

//! @brief Write an X-indexed array byte through a zero-page pointer with Y=0.
static int compile_captured_x_pointer_store(ASTNode *list, int start, Context *ctx) {
   ASTNode *store, *lhs, *base, *subscript;
   const char *capture, *pointer;
   LValueRef src, ptr, dst;
   char src_sym[256], ptr_sym[256], buf[256];
   long long index;
   if (!ctx || ctx->register_x_active || ctx->pointer_low_range_known || start + 2 >= list->count ||
       !(capture = private_byte_capture(list, start, start + 2, ctx, "$X")) ||
       !(store = list->children[start + 2]) || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0]->strval || strcmp(store->children[0]->strval, ":=") ||
       !dual_index_array(ctx, store->children[2], capture, &src, src_sym, sizeof(src_sym)) || src.read_expr ||
       !(lhs = (ASTNode *)unwrap_expr_node(store->children[1])) || strcmp(lhs->name, "lvalue") || lhs->count != 2 ||
       !(base = lhs->children[0]) || strcmp(base->name, "lvalue_base") || base->count != 1 ||
       !(pointer = expr_bare_identifier_name(base->children[0])) || !strcmp(pointer, capture) ||
       !(subscript = lhs->children[1]) || strcmp(subscript->name, "[") || subscript->count != 2 ||
       !is_empty(subscript->children[0]) || !expr_is_integer_constant_expr(subscript->children[1], &index) || index ||
       !resolve_ref_argument_lvalue(ctx, base->children[0], &ptr) ||
       !plain_global_pointer_lvalue(ctx, pointer, &ptr, ptr_sym, sizeof(ptr_sym)) ||
       !ptr.is_zeropage || ptr.read_expr || !type_is_unsigned_integer(ptr.type) || type_is_bcd_integer(ptr.type) ||
       declarator_first_element_size(ptr.type, ptr.declarator) != 1 ||
       !resolve_lvalue(ctx, lhs, &dst) || dst.size != 1 || dst.is_bitfield) return 0;
   require_lvalue_readable(&src);
   require_lvalue_readable(&ptr);
   require_lvalue_writable(&dst);
   emit_statement_source_marker(store);
   emit_lvalue_semantic_use(ctx, &src, "read");
   emit_lvalue_semantic_use(ctx, &ptr, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   const char *table = assembler_address_expr(src_sym, buf, sizeof(buf));
   emit(&es_code, "    ldy #0\n");
   if (src.base_offset) emit(&es_code, "    lda %s + %d,x\n", table, src.base_offset);
   else emit(&es_code, "    lda %s,x\n", table);
   emit(&es_code, "    sta (%s),y\n", assembler_address_expr(ptr_sym, buf, sizeof(buf)));
   return 3;
}

//! @brief Add a direct byte to a captured Y and read through a named RAM pointer view.
static int compile_captured_y_biased_load(ASTNode *list, int start, Context *ctx) {
   ASTNode *add, *store, *index, *load;
   LValueRef bias, backing, byte, dst;
   char bias_sym[256], ptr_sym[256], dst_sym[256], buf[256];
   const char *capture, *name;
   if (!ctx || ctx->register_x_active || ctx->pointer_low_range_known || start + 3 >= list->count ||
       !(capture = private_byte_capture(list, start, start + 3, ctx, "$Y")) ||
       !(add = list->children[start + 2]) || strcmp(add->name, "assign_expr") || add->count != 3 ||
       !add->children[0]->strval || strcmp(add->children[0]->strval, "+=") ||
       classify_incdec_lvalue_expr(add->children[1], NULL, NULL) ||
       !(name = expr_bare_identifier_name(add->children[1])) || strcmp(name, capture) ||
       classify_incdec_lvalue_expr(add->children[2], NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, add->children[2], &bias, bias_sym, sizeof(bias_sym)) ||
       bias.is_address_view || bias.read_expr || !type_is_unsigned_integer(bias.type) ||
       dual_index_mentions(add->children[2], capture) ||
       !(store = list->children[start + 3]) || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0]->strval || strcmp(store->children[0]->strval, ":=") ||
       !stmt_direct_u8_scalar_symbol(ctx, store->children[1], &dst, dst_sym, sizeof(dst_sym)) ||
       dst.is_address_view || dst.write_expr || dual_index_mentions(store->children[1], capture) ||
       !(load = (ASTNode *)unwrap_expr_node(store->children[2])) ||
       !stmt_zp_pointer_view_byte(ctx, load, &backing, &byte, ptr_sym, sizeof(ptr_sym), &index) ||
       !(name = expr_bare_identifier_name(index)) || strcmp(name, capture) ||
       classify_incdec_lvalue_expr(index, NULL, NULL) || dual_index_mentions(load->children[0], capture)) return 0;
   require_lvalue_readable(&bias);
   require_lvalue_readable(&backing);
   require_lvalue_readable(&byte);
   require_lvalue_writable(&dst);
   emit_statement_source_marker(add);
   emit_lvalue_semantic_use(ctx, &bias, "read");
   emit(&es_code, "    tya\n    clc\n");
   emit_fixed_address_op("adc", assembler_address_expr(bias_sym, buf, sizeof(buf)), bias.offset);
   emit(&es_code, "    tay\n");
   emit_statement_source_marker(store);
   emit_lvalue_semantic_use(ctx, &backing, "read");
   emit(&es_code, "    lda (%s + %d),y\n", assembler_address_expr(ptr_sym, buf, sizeof(buf)), backing.offset);
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit_store_a_to_expr_address(assembler_address_expr(dst_sym, buf, sizeof(buf)), dst.offset);
   return 4;
}

//! @brief Consume one private X capture as the destination index of a byte copy.
static int compile_captured_x_array_store(ASTNode *list, int start, Context *ctx) {
   ASTNode *copy;
   LValueRef src, dst;
   char src_sym[256], dst_sym[256], buf[256];
   const char *name, *array;
   if (!ctx || ctx->register_x_active || ctx->pointer_low_range_known || start + 2 >= list->count ||
       !(name = private_byte_capture(list, start, start + 2, ctx, "$X")) ||
       !(copy = list->children[start + 2]) || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
       !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=") ||
       classify_incdec_lvalue_expr(copy->children[2], NULL, NULL) ||
       dual_index_mentions(copy->children[2], name) ||
       !stmt_direct_u8_scalar_symbol(ctx, copy->children[2], &src, src_sym, sizeof(src_sym)) ||
       src.is_address_view || src.read_expr ||
       !dual_index_array(ctx, copy->children[1], name, &dst, dst_sym, sizeof(dst_sym)) || dst.write_expr) return 0;
   require_lvalue_readable(&src);
   require_lvalue_writable(&dst);
   emit_statement_source_marker(copy);
   emit_lvalue_semantic_use(ctx, &src, "read");
   emit_load_a_from_expr_address(assembler_address_expr(src_sym, buf, sizeof(buf)), src.offset);
   emit_lvalue_semantic_use(ctx, &dst, "write");
   array = assembler_address_expr(dst_sym, buf, sizeof(buf));
   if (dst.base_offset) emit(&es_code, "    sta %s + %d,x\n", array, dst.base_offset);
   else emit(&es_code, "    sta %s,x\n", array);
   return 3;
}

//! @brief Classify a private byte's equality test against one literal byte.
static const char *captured_byte_literal_branch(ASTNode *test, const char *name,
                                                long long *constant) {
   const char *tested;
   ASTNode *literal;
   if (!test || test->count != 2 || (strcmp(test->name, "==") && strcmp(test->name, "!=")) ||
       !(tested = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(test->children[0]))) ||
       strcmp(tested, name) || !(literal = (ASTNode *)unwrap_expr_node(test->children[1])) ||
       literal->kind != AST_INTEGER || literal_annotation_type(literal) ||
       !expr_is_integer_constant_expr(literal, constant) || *constant < 0 || *constant > 255) return NULL;
   return !strcmp(test->name, "==") ? "beq" : "bne";
}

//! @brief Test a private accumulator snapshot immediately, irrespective of incoming flags.
static int compile_captured_a_guard(ASTNode *list, int start, Context *ctx) {
   const char *name, *tested;
   const char *branch;
   ASTNode *guard, *jump, *test;
   char label[512];
   long long constant = 0;
   if (start + 2 >= list->count || ctx->register_x_active || ctx->pointer_low_range_known ||
       !(name = private_byte_capture(list, start, start + 2, ctx, "$A"))) return 0;
   guard = list->children[start + 2];
   if (!(jump = direct_byte_guard_goto(guard, ctx))) return 0;
   test = (ASTNode *)unwrap_expr_node(guard->children[0]);
   branch = captured_byte_literal_branch(test, name, &constant);
   if (!branch) {
      bool zero = test && test->count == 1 && !strcmp(test->name, "!");
      if (zero) test = (ASTNode *)unwrap_expr_node(test->children[0]);
      tested = expr_bare_identifier_name(test);
      if (!tested || strcmp(tested, name)) return 0;
      constant = 0;
      branch = zero ? "beq" : "bne";
   }
   guard_goto_target(jump, ctx, label, sizeof(label));
   emit_statement_source_marker(guard);
   emit(&es_code, "%s\n    cmp #$%02llx\n    %s %s\n%s\n", EMIT_DRA_BEGIN_MARKER,
        constant, branch, label, EMIT_DRA_END_MARKER);
   return 3;
}

//! @brief Keep a private byte in its captured register through a unit update.
static int compile_captured_unit_update(ASTNode *list, int start, Context *ctx) {
   const char *name, *target, *source, *op, *reg;
   ASTNode *update, *load, *literal;
   bool subtract;
   if (start + 3 >= list->count || ctx->register_x_active || ctx->pointer_low_range_known) return 0;
   load = (ASTNode *)unwrap_expr_node(list->children[start + 3]);
   if (!load || strcmp(load->name, "dra_assign") || load->count != 2 ||
       load->children[0]->kind != AST_DRA || !(reg = load->children[0]->strval) ||
       (strcmp(reg, "$A") && strcmp(reg, "$X")) ||
       !(name = private_byte_capture(list, start, start + 3, ctx, reg))) return 0;
   update = (ASTNode *)unwrap_expr_node(list->children[start + 2]);
   if (!update || strcmp(update->name, "assign_expr") || update->count != 3 ||
       !(op = update->children[0]->strval) || (strcmp(op, "+=") && strcmp(op, "-=")) ||
       !(target = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(update->children[1]))) ||
       strcmp(name, target) || !(literal = (ASTNode *)unwrap_expr_node(update->children[2])) ||
       literal->kind != AST_INTEGER || literal_annotation_type(literal) ||
       !(source = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(load->children[1]))) ||
       strcmp(name, source)) return 0;
   long long step;
   if (!expr_is_integer_constant_expr(literal, &step) || step != 1) return 0;
   subtract = !strcmp(op, "-=");
   emit_statement_source_marker(update);
   if (!strcmp(reg, "$X")) emit(&es_code, "    %s\n", subtract ? "dex" : "inx");
   else emit(&es_code, "    %s\n    %s #$01\n", subtract ? "sec" : "clc", subtract ? "sbc" : "adc");
   return 4;
}

//! @brief Compare a private A snapshot and store it on the fallthrough path.
static int compile_captured_a_guard_store(ASTNode *list, int start, Context *ctx) {
   const char *name, *source, *branch;
   ASTNode *guard, *jump, *test, *store, *destination;
   char label[512], symbol[256], buffer[256];
   LValueRef dst;
   long long constant;
   if (start + 3 >= list->count || ctx->register_x_active || ctx->pointer_low_range_known ||
       !(name = private_byte_capture(list, start, start + 3, ctx, "$A"))) return 0;
   guard = list->children[start + 2];
   if (!(jump = direct_byte_guard_goto(guard, ctx))) return 0;
   test = (ASTNode *)unwrap_expr_node(guard->children[0]);
   if (!(branch = captured_byte_literal_branch(test, name, &constant))) return 0;
   store = (ASTNode *)unwrap_expr_node(list->children[start + 3]);
   if (!store || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0]->strval || strcmp(store->children[0]->strval, ":=") ||
       !(source = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(store->children[2]))) ||
       strcmp(source, name) || !(destination = (ASTNode *)unwrap_expr_node(store->children[1])) ||
       classify_incdec_lvalue_expr(destination, NULL, NULL) ||
       !stmt_direct_u8_scalar_symbol(ctx, destination, &dst, symbol, sizeof(symbol)) ||
       !type_is_unsigned_integer(dst.type) || dst.is_address_view || dst.write_expr || dst.offset < 0) return 0;

   require_lvalue_writable(&dst);
   guard_goto_target(jump, ctx, label, sizeof(label));
   emit_statement_source_marker(guard);
   emit(&es_code, "    cmp #$%02llx\n    %s %s\n", constant, branch, label);
   emit_statement_source_marker(store);
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit_store_a_to_expr_address(assembler_address_expr(symbol, buffer, sizeof(buffer)), dst.offset);
   return 4;
}

//! @brief Consume adjacent private A/Y captures in one byte-pointer store.
//! Both registers are already live. Only a plain named zero-page byte pointer
//! can address the store without clobbering either register; no value/address
//! evaluation or Y reload is needed. In particular, do not assume Y is zero.
static int compile_captured_ay_pointer_store(ASTNode *list, int start, Context *ctx) {
   const char *value, *index, *name;
   ASTNode *store, *lhs, *suffix, *base;
   LValueRef ptr, dst;
   ContextEntry entry;
   char symbol[256], buffer[256];
   const char *formatted;
   if (!ctx || ctx->register_x_active || !list || start + 4 >= list->count) return 0;
   value = private_byte_capture(list, start, start + 4, ctx, "$A");
   index = private_byte_capture(list, start + 2, start + 4, ctx, "$Y");
   if (!value || !index || !strcmp(value, index)) return 0;
   store = list->children[start + 4];
   if (!store || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0]->strval || strcmp(store->children[0]->strval, ":=") ||
       !(name = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(store->children[2]))) ||
       strcmp(name, value)) return 0;
   lhs = (ASTNode *)unwrap_expr_node(store->children[1]);
   if (!lhs || strcmp(lhs->name, "lvalue") || lhs->count < 2 ||
       (lhs->count > 2 && !is_empty(lhs->children[2])) ||
       !(suffix = lhs->children[1]) || strcmp(suffix->name, "[") || suffix->count != 2 ||
       !is_empty(suffix->children[0]) ||
       !(name = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(suffix->children[1]))) ||
       strcmp(name, index)) return 0;
   base = lhs->children[0];
   if (!base || strcmp(base->name, "lvalue_base") || base->count != 1 ||
       !base->children[0] || base->children[0]->kind != AST_IDENTIFIER ||
       !resolve_ref_argument_lvalue(ctx, base->children[0], &ptr)) return 0;
   if (ptr.size != 2 || !ptr.is_zeropage || ptr.is_ref || ptr.is_absolute_ref ||
       ptr.is_swapram || ptr.is_address_view || ptr.indirect || ptr.needs_runtime_address ||
       ptr.offset != 0 || declarator_pointer_depth(ptr.declarator) != 1 ||
       declarator_array_count(ptr.declarator) ||
       declarator_first_element_size(ptr.type, ptr.declarator) != 1 ||
       !type_is_unsigned_integer(ptr.type) || type_is_bcd_integer(ptr.type) ||
       !resolve_ref_argument_lvalue(ctx, lhs, &dst) || dst.size != 1 ||
       dst.is_bitfield || dst.is_ref || dst.is_absolute_ref || dst.is_swapram ||
       dst.object_is_const || type_is_signed_integer(dst.type) || type_is_bcd_integer(dst.type)) return 0;
   entry = (ContextEntry){ .name = ptr.name, .type = ptr.type,
      .declarator = ptr.declarator, .is_static = ptr.is_static,
      .is_zeropage = ptr.is_zeropage, .is_global = ptr.is_global };
   if (!entry_symbol_name(ctx, &entry, symbol, sizeof(symbol))) return 0;
   require_lvalue_readable(&ptr);
   require_lvalue_writable(&dst);
   emit_lvalue_semantic_use(ctx, &ptr, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit_statement_source_marker(store);
   formatted = assembler_address_expr(symbol, buffer, sizeof(buffer));
   emit(&es_code, "    sta (%s),y\n", formatted);
   return 5;
}

//! @brief Use two private snapshots still live in A/X for a proven mapped store.
static int compile_captured_ax_mapped_store(ASTNode *list, int start, Context *ctx) {
   const char *value, *index, *source;
   ASTNode *store;
   ContextEntry *entry;
   bool lowered;
   if (ctx->register_x_active || start + 4 >= list->count ||
       !(value = private_byte_capture(list, start, start + 4, ctx, "$A")) ||
       !(index = private_byte_capture(list, start + 2, start + 4, ctx, "$X")) ||
       dual_index_mentions(list->children[start], index) ||
       dual_index_mentions(list->children[start + 1], index) ||
       dual_index_mentions(list->children[start + 2], value) ||
       dual_index_mentions(list->children[start + 3], value)) return 0;
   store = (ASTNode *)unwrap_expr_node(list->children[start + 4]);
   if (!store || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0]->strval || strcmp(store->children[0]->strval, ":=") ||
       !(source = expr_bare_identifier_name(store->children[2])) || strcmp(source, value) ||
       dual_index_mentions(store->children[1], value)) return 0;
   entry = ctx_lookup(ctx, index);
   entry->is_register_x = true;
   ctx->register_x_active = true;
   lowered = compile_mapped_u8_access_in_x(ctx, store->children[1], true, -1, true);
   entry->is_register_x = false;
   ctx->register_x_active = false;
   return lowered ? 5 : 0;
}

//! @brief Match the destination of a simple assignment from one private capture.
static ASTNode *captured_store_destination(ASTNode *stmt, const char *value) {
   const char *source;
   stmt = (ASTNode *)unwrap_expr_node(stmt);
   if (!stmt || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
       !stmt->children[0]->strval || strcmp(stmt->children[0]->strval, ":=") ||
       !(source = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(stmt->children[2]))) ||
       strcmp(source, value) || dual_index_mentions(stmt->children[1], value)) return NULL;
   return stmt->children[1];
}

static bool captured_register_reload(ASTNode *stmt, const char *reg, const char *value) {
   const char *source;
   return stmt && !strcmp(stmt->name, "dra_assign") && stmt->count == 2 &&
      stmt->children[0]->kind == AST_DRA && stmt->children[0]->strval &&
      !strcmp(stmt->children[0]->strval, reg) &&
      (source = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(stmt->children[1]))) &&
      !strcmp(source, value);
}

//! @brief Exchange a bounded reverse span with mapped RAM, without materializing the two snapshots.
static bool compile_reverse_mapped_exchange(ASTNode *loop, Context *ctx, ContextEntry *entry,
                                             int first, const char *label) {
   ASTNode *body = loop->children[3], *old_read, *mapped_read, *mapped_write, *new_write;
   const char *old_name, *new_name;
   LValueRef src, dst;
   char symbol[256];
   bool ok;
   if (!ctx->statement_root || !body || strcmp(body->name, "statement_list") || body->count != 4 ||
       !(old_name = private_u8_region_initializer(body, 0, 3, 0, ctx, &old_read)) ||
       !(new_name = private_u8_region_initializer(body, 0, 3, 1, ctx, &mapped_read)) ||
       !strcmp(old_name, new_name) || !strcmp(old_name, entry->name) || !strcmp(new_name, entry->name) ||
       byte_region_mentions_outside(ctx->statement_root, old_name, loop, 3, 1) ||
       byte_region_mentions_outside(ctx->statement_root, new_name, loop, 3, 1) ||
       !(mapped_write = captured_store_destination(body->children[2], old_name)) ||
       !(new_write = captured_store_destination(body->children[3], new_name)) ||
       !dual_index_array(ctx, old_read, entry->name, &src, symbol, sizeof(symbol)) ||
       !dual_index_array(ctx, new_write, entry->name, &dst, symbol, sizeof(symbol)) ||
       strcmp(src.name, dst.name) || src.base_offset != dst.base_offset ||
       dual_index_mentions(mapped_read, old_name) || dual_index_mentions(mapped_read, new_name) ||
       dual_index_mentions(mapped_write, new_name)) return false;
   entry->is_register_x = ctx->register_x_active = true;
   ok = compile_mapped_u8_exchange(ctx, old_read, mapped_read, mapped_write, first, false);
   if (ok) {
      emit(&es_code, "    ldx #$%02x\n%s:\n", (unsigned)first, label);
      emit_statement_source_marker(body->children[0]);
      if (!compile_mapped_u8_exchange(ctx, old_read, mapped_read, mapped_write, first, true))
         error_unreachable("validated indexed exchange could not be emitted");
      emit(&es_code, "    dex\n    bpl %s\n", label);
   }
   entry->is_register_x = ctx->register_x_active = false;
   return ok;
}

//! @brief The final explicit Y reload admits a scalar exchange with the old byte left in Y.
static int compile_mapped_exchange_with_y(ASTNode *list, int start, Context *ctx) {
   ASTNode *old_read, *load, *store;
   const char *name;
   if (!ctx || ctx->statement_root != list || ctx->register_x_active || ctx->pointer_low_range_known ||
       start + 3 >= list->count ||
       !(name = private_u8_region_initializer(list, start, start + 3, start, ctx, &old_read)) ||
       !(load = (ASTNode *)unwrap_expr_node(list->children[start + 1])) ||
       strcmp(load->name, "assign_expr") || load->count != 3 ||
       !load->children[0]->strval || strcmp(load->children[0]->strval, ":=") ||
       classify_incdec_lvalue_expr(load->children[1], NULL, NULL) ||
       !stmt_same_direct_u8_lvalue(ctx, old_read, load->children[1], NULL) ||
       dual_index_mentions(load, name) ||
       !(store = captured_store_destination(list->children[start + 2], name)) ||
       !captured_register_reload(list->children[start + 3], "$Y", name) ||
       !compile_mapped_u8_exchange(ctx, old_read, load->children[2], store, -1, false)) return 0;
   emit_statement_source_marker(list->children[start]);
   if (!compile_mapped_u8_exchange(ctx, old_read, load->children[2], store, -1, true))
      error_unreachable("validated scalar exchange could not be emitted");
   return 4;
}

//! @brief Keep private A/X snapshots live across a guarded countdown and a final store.
//! Only the equality arm starts the loop, so its first index is known and nonzero.
//! The separate final store must be safe for every defined incoming index as well.
static int compile_captured_ax_mapped_countdown(ASTNode *list, int start, Context *ctx) {
   const char *value, *index, *counter, *loop_label, *final_label;
   ASTNode *guard, *loop, *body, *step, *loop_dst, *final_dst;
   ContextEntry *entry;
   long long first;
   bool inc, pre, eligible;
   if (ctx->register_x_active || start + 7 >= list->count ||
       !(value = private_byte_capture(list, start, start + 7, ctx, "$A")) ||
       !(index = private_byte_capture(list, start + 2, start + 7, ctx, "$X")) ||
       !strcmp(value, index) || !(entry = ctx_lookup(ctx, index)) ||
       !captured_register_reload(list->children[start + 6], "$X", index) ||
       !captured_register_reload(list->children[start + 7], "$A", value)) return 0;
   guard = list->children[start + 4];
   if (strcmp(guard->name, "if_stmt") || guard->count < 2 ||
       (guard->count > 2 && !is_empty(guard->children[2])) ||
       !(body = (ASTNode *)unwrap_expr_node(guard->children[0])) || strcmp(body->name, "==") ||
       !captured_byte_literal_branch(body, index, &first) || first == 0 ||
       !(loop = single_branch_statement(guard->children[1])) ||
       strcmp(loop->name, "do_stmt") || loop->count != 2 ||
       !(step = (ASTNode *)unwrap_expr_node(loop->children[1])) ||
       !classify_incdec_lvalue_expr(step, &inc, &pre) || inc || !pre ||
       step->count != 3 || !is_empty(step->children[1]) ||
       !(counter = counted_loop_incdec_name(step)) || strcmp(counter, index) ||
       !(body = single_branch_statement(loop->children[0])) ||
       !(loop_dst = captured_store_destination(body, value)) ||
       !(final_dst = captured_store_destination(list->children[start + 5], value))) return 0;

   entry->is_register_x = true;
   ctx->register_x_active = true;
   eligible = compile_mapped_u8_access_in_x(ctx, loop_dst, true, (int)first, false) &&
              compile_mapped_u8_access_in_x(ctx, final_dst, true, -1, false);
   if (eligible) {
      loop_label = next_label("mapped_countdown");
      final_label = next_label("mapped_last_store");
      emit_statement_source_marker(guard);
      emit(&es_code, "    cpx #$%02llx\n    bne %s\n%s:\n", first, final_label, loop_label);
      emit_statement_source_marker(body);
      if (!compile_mapped_u8_access_in_x(ctx, loop_dst, true, (int)first, true))
         error_unreachable("validated mapped countdown store failed");
      emit_statement_source_marker(step);
      emit(&es_code, "    dex\n    bne %s\n%s:\n", loop_label, final_label);
      emit_statement_source_marker(list->children[start + 5]);
      if (!compile_mapped_u8_access_in_x(ctx, final_dst, true, -1, true))
         error_unreachable("validated final mapped store failed");
      emit_statement_source_marker(list->children[start + 7]);
      /* The retained A value still needs the N/Z of the final explicit load. */
      emit(&es_code, "%s\n    ora #$00\n%s\n", EMIT_DRA_BEGIN_MARKER, EMIT_DRA_END_MARKER);
      free((void *)loop_label);
      free((void *)final_label);
   }
   entry->is_register_x = false;
   ctx->register_x_active = false;
   return eligible ? 8 : 0;
}

//! @brief Reload a private A snapshot and set carry after a DRA index store.
//! The immediate index load changes N/Z but not A. CMP #0 supplies the same
//! N/Z and carry as the explicit reload/SEC, without materializing the byte.
static int compile_captured_a_index_store_flags(ASTNode *list, int start, Context *ctx) {
   const char *name, *reg, *source;
   ASTNode *load, *store, *reload, *carry, *rhs;
   long long immediate, flag;
   if (ctx->register_x_active || start + 5 >= list->count ||
       !(name = private_byte_capture(list, start, start + 5, ctx, "$A"))) return 0;
   load = list->children[start + 2];
   store = (ASTNode *)unwrap_expr_node(list->children[start + 3]);
   reload = list->children[start + 4];
   carry = list->children[start + 5];
   if (!immediate_index_register_load(load, &reg, &immediate) || !store ||
       strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0]->strval || strcmp(store->children[0]->strval, ":=") ||
       !(rhs = (ASTNode *)unwrap_expr_node(store->children[2])) || rhs->kind != AST_DRA ||
       !rhs->strval || strcmp(rhs->strval, reg) || dual_index_mentions(store->children[1], name) ||
       !reload || strcmp(reload->name, "dra_assign") || reload->count != 2 ||
       reload->children[0]->kind != AST_DRA || !reload->children[0]->strval ||
       strcmp(reload->children[0]->strval, "$A") ||
       !(source = expr_bare_identifier_name(reload->children[1])) || strcmp(source, name) ||
       !carry || strcmp(carry->name, "dra_assign") || carry->count != 2 ||
       carry->children[0]->kind != AST_DRA || !carry->children[0]->strval ||
       strcmp(carry->children[0]->strval, "$C") ||
       !expr_is_integer_constant_expr(carry->children[1], &flag) || flag != 1) return 0;
   emit_statement_source_marker(load);
   compile_expr(load, ctx);
   emit_statement_source_marker(store);
   compile_expr(store, ctx);
   emit_statement_source_marker(reload);
   emit(&es_code, "%s\n    cmp #0\n%s\n", EMIT_DRA_BEGIN_MARKER, EMIT_DRA_END_MARKER);
   return 6;
}

//! @brief Return a single automatic declaration, permitting only pointee const.
static ASTNode *captured_copy_decl_item(ASTNode *decl, bool allow_const) {
   ASTNode *items, *item, *mods;
   if (!decl || strcmp(decl->name, "defdecl_stmt") || decl->count < 1 ||
       !(items = decl->children[0]) || items->count != 1 ||
       !(item = items->children[0]) || item->count < 4) return NULL;
   mods = item->children[0];
   if (!is_empty(mods) && !(allow_const && mods->count == 1 && has_modifier(mods, "const")))
      return NULL;
   return item;
}

//! @brief Match a named pointer[index] read without effects or extra suffixes.
static bool captured_copy_pointer_index(ASTNode *expr, const char *pointer,
                                        const char *index) {
   ASTNode *base, *suffix;
   const char *name;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "lvalue") || expr->count < 2 ||
       (expr->count > 2 && !is_empty(expr->children[2])) ||
       !(base = expr->children[0]) || strcmp(base->name, "lvalue_base") || base->count != 1 ||
       !(name = expr_bare_identifier_name(base->children[0])) || strcmp(name, pointer) ||
       !(suffix = expr->children[1]) || strcmp(suffix->name, "[") || suffix->count != 2 ||
       !is_empty(suffix->children[0]) ||
       !(name = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(suffix->children[1]))) ||
       strcmp(name, index)) return false;
   return true;
}

//! @brief An automatic byte with one initializer and no observable storage contract.
static const char *guard_sample_decl(ASTNode *stmt, Context *ctx, ASTNode **init) {
   ASTNode *item = captured_copy_decl_item(stmt, false);
   if (!item) return NULL;
   const ASTNode *decl = stmt_decl_node_declarator(item);
   const char *name = declarator_name(decl);
   ContextEntry *entry = name ? ctx_lookup(ctx, name) : NULL;
   if (!entry || entry->size != 1 || entry->is_global || entry->is_ref ||
       entry->is_absolute_ref || entry->is_register_x || entry->is_swapram ||
       entry->object_is_const || !declarator_is_plain_value(decl) ||
       type_size_from_node(item->children[1]) != 1 || !type_is_unsigned_integer(item->children[1]) ||
       type_is_bcd_integer(item->children[1])) return NULL;
   *init = (ASTNode *)unwrap_expr_node(item->children[item->count - 1]);
   return is_empty(*init) || dual_index_mentions(*init, name) ? NULL : name;
}

//! @brief Direct byte loads and immediate masks do not disturb a live index in X.
static bool guard_sample_operand(ASTNode *expr, Context *ctx) {
   LValueRef lv;
   char symbol[256];
   long long mask;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr) return false;
   if (expr->count == 2 && (!strcmp(expr->name, "&") || !strcmp(expr->name, "|"))) {
      return expr_is_integer_constant_expr(expr->children[1], &mask) && mask >= 0 && mask <= 255 &&
             !type_is_bcd_integer(expr_value_type(expr->children[1], ctx)) &&
             guard_sample_operand(expr->children[0], ctx);
   }
   return !classify_incdec_lvalue_expr(expr, NULL, NULL) &&
          stmt_direct_u8_scalar_symbol(ctx, expr, &lv, symbol, sizeof(symbol)) && !lv.is_address_view;
}

//! @brief Ordinary, unmodified array[index] with one byte per element.
static bool guard_sample_table(Context *ctx, ASTNode *expr, const char *index,
                               LValueRef *table, char *array, size_t size) {
   return dual_index_array(ctx, expr, index, table, array, size) &&
          captured_copy_pointer_index(expr, table->name, index) &&
          !declarator_pointer_depth(table->base_declarator) && !table->base_offset &&
          !table->is_address_view && type_is_unsigned_integer(table->type);
}

//! @brief Prove/emit one pure guard of the indexed dispatch.
static bool indexed_dispatch_guard(ASTNode *guard, Context *ctx, const char *index,
                                   const char *sample, bool first, bool generate) {
   ASTNode *jump = conditional_goto_arm(guard, ctx);
   if (!jump) return false;
   ASTNode *test = (ASTNode *)unwrap_expr_node(guard->children[0]);
   if (!test || test->count != 2) return false;
   ASTNode *subject = (ASTNode *)unwrap_expr_node(test->children[0]);
   const char *lhs = expr_bare_identifier_name(subject);
   const char *branch = !strcmp(test->name, "==") ? "beq" : !strcmp(test->name, "!=") ? "bne" :
                        !strcmp(test->name, "<") ? "bcc" : !strcmp(test->name, ">=") ? "bcs" : NULL;
   LValueRef table;
   char array[256], buffer[256], target[512];
   long long imm = 0;
   if (!branch || !lhs || classify_incdec_lvalue_expr(subject, NULL, NULL) ||
       (strcmp(lhs, index) && strcmp(lhs, sample))) return false;
   if (first) {
      if (strcmp(lhs, sample) || !guard_sample_table(ctx, test->children[1], index, &table, array, sizeof(array))) return false;
   } else if (!expr_is_integer_constant_expr(test->children[1], &imm) || imm < 0 || imm > 255 ||
              type_is_bcd_integer(expr_value_type(test->children[1], ctx))) return false;
   if (!generate) return true;
   emit_statement_source_marker(guard);
   if (first) {
      require_lvalue_readable(&table);
      emit_lvalue_semantic_use(ctx, &table, "read");
      emit(&es_code, "    cmp %s,x\n", assembler_address_expr(array, buffer, sizeof(buffer)));
   } else emit(&es_code, "    %s #$%02llx\n", !strcmp(lhs, index) ? "cpx" : "cmp", imm);
   guard_goto_target(jump, ctx, target, sizeof(target));
   emit(&es_code, "    %s %s\n", branch, target);
   return true;
}

//! @brief Compare two private samples using CMP table,X followed by immediate
//! comparisons of either register. Each goto exits; fallthrough preserves A/X.
//! Every branch has its own compare (CPX cannot supply flags for a test of A).
static int indexed_guard_dispatch(ASTNode *list, int start, Context *ctx,
                                  const char *index, ASTNode *index_init) {
   ASTNode *init;
   const char *sample = guard_sample_decl(list->children[start + 1], ctx, &init);
   if (!sample || !strcmp(sample, index) || dual_index_mentions(init, index) ||
       dual_index_mentions(index_init, sample) || !guard_sample_operand(init, ctx) ||
       !can_compile_ordinary_direct_u8_expr(ctx, init)) return 0;

   int first = start + 2, end = first;
   while (end < list->count && indexed_dispatch_guard(list->children[end], ctx, index, sample, end == first, false)) ++end;
   if (end == first || byte_region_mentions_outside(ctx->statement_root, index, list, start, end - start) ||
       byte_region_mentions_outside(ctx->statement_root, sample, list, start, end - start)) return 0;
   emit_statement_source_marker(list->children[start]);
   if (!compile_direct_u8_expr_to_index_register(ctx, index_init, 'x')) error_unreachable("prevalidated dispatch index failed");
   emit_statement_source_marker(list->children[start + 1]);
   if (!compile_direct_u8_expr_to_a(ctx, init)) error_unreachable("prevalidated dispatch sample failed");
   for (int i = first; i < end; ++i) {
      if (!indexed_dispatch_guard(list->children[i], ctx, index, sample, i == first, true))
         error_unreachable("prevalidated dispatch guard failed");
   }
   return end - start;
}

//! @brief Evaluate a private byte in A, branch on it, then publish only on fallthrough.
//! With an index, only base + array[index] is admitted; base is X-transparent.
//! Each optional copy is a plain direct store, not an address computation or RMW.
static int guarded_sample(ASTNode *list, int start, Context *ctx, const char *index, bool generate) {
   ASTNode *init, *base, *test, *guard;
   LValueRef local, table, dst[2];
   char symbol[256], array[256], buffer[256];
   if (start + 1 >= list->count) return 0;
   const char *name = guard_sample_decl(list->children[start], ctx, &init);
   if (!name || init->count != 2) return 0;
   base = init;
   if (index) {
      if (!strcmp(name, index) || strcmp(init->name, "+") ||
          !guard_sample_table(ctx, init->children[1], index, &table, array, sizeof(array)) ||
          dual_index_mentions(init->children[0], index)) return 0;
      base = init->children[0];
   }
   else if (strcmp(init->name, "|")) return 0;
   if (!guard_sample_operand(base, ctx) || !can_compile_ordinary_direct_u8_expr(ctx, base)) return 0;
   guard = list->children[start + 1];
   if (!guard || strcmp(guard->name, "if_stmt") || guard->count < 2 ||
       !(test = (ASTNode *)unwrap_expr_node(guard->children[0])) || test->count != 2 ||
       !stmt_direct_u8_scalar_symbol(ctx, test->children[0], &local, symbol, sizeof(symbol)) ||
       strcmp(local.name, name) || local.offset || local.is_address_view ||
       (index && dual_index_mentions(guard, index)) ||
       !stored_byte_goto_compare(guard, ctx, &local, false, NULL, true)) return 0;
   int copies = 0;
   while (copies < 2 && start + 2 + copies < list->count) {
      ASTNode *copy = list->children[start + 2 + copies];
      if (!copy || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
          !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=") ||
          classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(copy->children[2]), NULL, NULL) ||
          !stmt_direct_u8_lvalue_matches_ref(ctx, (ASTNode *)unwrap_expr_node(copy->children[2]), &local, NULL)) break;
      if (dual_index_mentions(copy->children[1], name) || (index && dual_index_mentions(copy, index)) ||
          classify_incdec_lvalue_expr((ASTNode *)unwrap_expr_node(copy->children[1]), NULL, NULL) ||
          !stmt_direct_u8_scalar_symbol(ctx, copy->children[1], &dst[copies], symbol, sizeof(symbol)) ||
          dst[copies].is_address_view) return 0;
      copies++;
   }
   int count = 2 + copies;
   if (byte_region_mentions_outside(ctx->statement_root, name, list, start, count)) return 0;
   if (!generate) return count;
   require_lvalue_writable(&local);
   emit_statement_source_marker(list->children[start]);
   if (!compile_direct_u8_expr_to_a(ctx, base)) error_unreachable("prevalidated guard base failed");
   if (index) {
      require_lvalue_readable(&table);
      emit_lvalue_semantic_use(ctx, &table, "read");
      emit(&es_code, "    clc\n    adc %s,x\n", assembler_address_expr(array, buffer, sizeof(buffer)));
   }
   if (!stored_byte_goto_compare(guard, ctx, &local, true, NULL, true))
      error_unreachable("prevalidated sample guard failed");
   for (int i = 0; i < copies; ++i) {
      emit_statement_source_marker(list->children[start + 2 + i]);
      emit_lvalue_semantic_use(ctx, &dst[i], "write");
      if (!emit_store_a_to_direct_byte_lvalue(ctx, &dst[i])) error_unreachable("prevalidated guard store failed");
   }
   return count;
}

//! @brief Keep a private index for an indexed dispatch or one or two guarded sums.
//! A taken branch leaves the region. No fact propagates to the branch target.
static int compile_guarded_samples(ASTNode *list, int start, Context *ctx) {
   ASTNode *init;
   if (!ctx->statement_root || ctx->register_x_active || ctx->pointer_low_range_known) return 0;
   const char *index = guard_sample_decl(list->children[start], ctx, &init);
   if (!index) return 0;
   if (start + 2 < list->count && guard_sample_operand(init, ctx) &&
       can_compile_ordinary_direct_u8_expr(ctx, init)) {
      int dispatch = indexed_guard_dispatch(list, start, ctx, index, init);
      if (dispatch) return dispatch;
      int first = guarded_sample(list, start + 1, ctx, index, false);
      int second = first ? guarded_sample(list, start + 1 + first, ctx, index, false) : 0;
      if (first && !byte_region_mentions_outside(ctx->statement_root, index, list, start, 1 + first + second)) {
         if (!compile_direct_u8_expr_to_index_register(ctx, init, 'x') ||
             guarded_sample(list, start + 1, ctx, index, true) != first ||
             (second && guarded_sample(list, start + 1 + first, ctx, index, true) != second))
            error_unreachable("prevalidated indexed guard sequence failed");
         return 1 + first + second;
      }
   }
   return guarded_sample(list, start, ctx, NULL, true);
}

//! @brief Stream a direct byte array through one advancing zero-page pointer.
//! Each write uses Y=0, including when the live pointer crosses a page. Keep
//! the post-test (not a count inferred from the bound), and read the bound
//! after the write so aliases of the source, pointer or bound stay ordered.
static int compile_advancing_pointer_copy(ASTNode *list, int start, Context *ctx) {
   ASTNode *item, *loop, *body, *test, *copy, *store, *base, *subscript, *advance, *step;
   const ASTNode *decl;
   const char *counter, *name, *pointer, *again, *no_carry;
   ContextEntry *entry;
   LValueRef ptr, src, dst, bound;
   char ptr_symbol[256], src_symbol[256], bound_symbol[256], buffer[256];
   long long initial, zero;
   bool increment;
   if (!ctx || ctx->statement_root != list || ctx->register_x_active || pending_loop_label_name ||
       start + 1 >= list->count ||
       !(item = captured_copy_decl_item(list->children[start], false)) ||
       !(decl = stmt_decl_node_declarator(item)) || !declarator_is_plain_value(decl) ||
       !(counter = declarator_name(decl)) || type_size_from_node(item->children[1]) != 1 ||
       !type_is_unsigned_integer(item->children[1]) || type_is_bcd_integer(item->children[1]) ||
       !expr_is_integer_constant_expr(item->children[item->count - 1], &initial) ||
       initial < 0 || initial > 255 || !(entry = ctx_lookup(ctx, counter)) ||
       entry->declarator != decl || entry->is_global || entry->is_register_x ||
       byte_region_mentions_outside(list, counter, list, start, 2)) return 0;
   loop = list->children[start + 1];
   if (!loop || strcmp(loop->name, "do_stmt") || loop->count != 2 ||
       !(body = loop->children[0]) || strcmp(body->name, "statement_list") || body->count != 3 ||
       !(test = (ASTNode *)unwrap_expr_node(loop->children[1])) || strcmp(test->name, "!=") ||
       test->count != 2 || !(name = expr_bare_identifier_name(test->children[0])) ||
       strcmp(name, counter) || dual_index_mentions(test->children[1], counter) ||
       !stmt_direct_u8_scalar_symbol(ctx, test->children[1], &bound, bound_symbol, sizeof(bound_symbol)) ||
       bound.read_expr || bound.is_address_view) return 0;
   copy = (ASTNode *)unwrap_expr_node(body->children[0]);
   advance = (ASTNode *)unwrap_expr_node(body->children[1]);
   step = (ASTNode *)unwrap_expr_node(body->children[2]);
   if (!copy || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
       !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=") ||
       !dual_index_array(ctx, copy->children[2], counter, &src, src_symbol, sizeof(src_symbol)) || src.read_expr ||
       !(store = (ASTNode *)unwrap_expr_node(copy->children[1])) || strcmp(store->name, "lvalue") ||
       store->count != 2 || !(base = store->children[0]) || strcmp(base->name, "lvalue_base") ||
       base->count != 1 || base->children[0]->kind != AST_IDENTIFIER ||
       !(pointer = base->children[0]->strval) || !strcmp(pointer, counter) ||
       !(subscript = store->children[1]) || strcmp(subscript->name, "[") || subscript->count != 2 ||
       !is_empty(subscript->children[0]) || !expr_is_integer_constant_expr(subscript->children[1], &zero) || zero ||
       !classify_incdec_lvalue_expr(advance, &increment, NULL) || !increment ||
       advance->count != 3 || !is_empty(advance->children[1]) ||
       !(name = counted_loop_incdec_name(advance)) || strcmp(name, pointer) ||
       !plain_global_pointer_storage(ctx, advance, pointer, &ptr, ptr_symbol, sizeof(ptr_symbol)) ||
       !ptr.is_zeropage || ptr.read_expr || ptr.write_expr ||
       !type_is_unsigned_integer(ptr.type) || type_is_bcd_integer(ptr.type) ||
       declarator_first_element_size(ptr.type, ptr.declarator) != 1 ||
       !resolve_lvalue(ctx, store, &dst) || dst.size != 1 || dst.is_bitfield ||
       !classify_incdec_lvalue_expr(step, &increment, NULL) || !increment ||
       step->count != 3 || !is_empty(step->children[1]) ||
       !(name = counted_loop_incdec_name(step)) || strcmp(name, counter)) return 0;

   require_lvalue_readable(&src);
   require_lvalue_readable(&ptr);
   require_lvalue_writable(&ptr);
   require_lvalue_writable(&dst);
   require_lvalue_readable(&bound);
   again = next_label("advancing_pointer_copy");
   no_carry = next_label("advancing_pointer_copy_low");
   emit_statement_source_marker(loop);
   emit(&es_code, "    ldy #$00\n    ldx #$%02llx\n%s:\n", initial, again);
   emit_lvalue_semantic_use(ctx, &src, "read");
   if (src.base_offset)
      emit(&es_code, "    lda %s + %d,x\n", assembler_address_expr(src_symbol, buffer, sizeof(buffer)), src.base_offset);
   else emit(&es_code, "    lda %s,x\n", assembler_address_expr(src_symbol, buffer, sizeof(buffer)));
   emit_lvalue_semantic_use(ctx, &ptr, "read");
   emit_lvalue_semantic_use(ctx, &ptr, "write");
   const char *address = assembler_address_expr(ptr_symbol, buffer, sizeof(buffer));
   emit(&es_code, "    sta (%s),y\n    inc %s\n    bne %s\n    inc %s + 1\n%s:\n    inx\n",
        address, address, no_carry, address, no_carry);
   emit_lvalue_semantic_use(ctx, &bound, "read");
   emit_fixed_address_op("cpx", assembler_address_expr(bound_symbol, buffer, sizeof(buffer)), bound.offset);
   emit(&es_code, "    bne %s\n", again);
   free((void *)again);
   free((void *)no_carry);
   clear_pointer_low_range_fact(ctx);
   return 2;
}

//! @brief Keep a captured Y and a post-tested byte-copy counter in Y/X.
//! Recognize only adjacent private capture, dead typed pointer alias, byte
//! counter and do/while. The alias must snapshot an ordinary proven-zero-page
//! word; the loop has exactly one ordered read/write and two unit updates.
//! No calls, escaped locals, address-bound objects or other body effects qualify.
//! The post-test is retained even for zero bounds and wrapped initial counters.
static int compile_captured_y_pointer_copy_loop(ASTNode *list, int start, Context *ctx) {
   ASTNode *ptr_item, *row_item, *alias, *loop, *body, *copy, *y_update, *x_update, *test;
   const ASTNode *ptr_decl, *row_decl, *cast_type, *cast_decl;
   const char *y_name, *ptr_name, *x_name, *name, *label, *formatted;
   ContextEntry *ptr_entry, *x_entry, address_entry;
   LValueRef address, src, dst, bound;
   char ptr_symbol[256], dst_symbol[256], bound_symbol[256], buffer[256];
   long long initial, limit = 0;
   bool y_increment, x_increment, prefix, constant_bound;
   if (!ctx || ctx->register_x_active || pending_loop_label_name || !list ||
       start + 4 >= list->count) return 0;
   y_name = private_byte_capture(list, start, start + 4, ctx, "$Y");
   ptr_item = captured_copy_decl_item(list->children[start + 2], true);
   row_item = captured_copy_decl_item(list->children[start + 3], false);
   loop = list->children[start + 4];
   if (!y_name || !ptr_item || !row_item || !loop || strcmp(loop->name, "do_stmt") ||
       loop->count != 2) return 0;
   ptr_decl = stmt_decl_node_declarator(ptr_item);
   row_decl = stmt_decl_node_declarator(row_item);
   ptr_name = declarator_name(ptr_decl);
   x_name = declarator_name(row_decl);
   alias = (ASTNode *)unwrap_expr_node(ptr_item->children[ptr_item->count - 1]);
   if (!ptr_name || !x_name || !strcmp(ptr_name, x_name) || !strcmp(ptr_name, y_name) ||
       !strcmp(x_name, y_name) || declarator_pointer_depth(ptr_decl) != 1 ||
       declarator_array_count(ptr_decl) || type_size_from_node(ptr_item->children[1]) != 1 ||
       !type_is_unsigned_integer(ptr_item->children[1]) || type_is_bcd_integer(ptr_item->children[1]) ||
       !declarator_is_plain_value(row_decl) || type_size_from_node(row_item->children[1]) != 1 ||
       !type_is_unsigned_integer(row_item->children[1]) || type_is_bcd_integer(row_item->children[1]) ||
       !expr_is_integer_constant_expr(row_item->children[row_item->count - 1], &initial) ||
       initial < 0 || initial > 255 || !alias || strcmp(alias->name, "cast") || alias->count != 2)
      return 0;
   cast_type = cast_expr_target_type(alias);
   cast_decl = cast_expr_target_declarator(alias);
   if (!cast_type || type_size_from_node(cast_type) != 1 ||
       !type_is_unsigned_integer(cast_type) || type_is_bcd_integer(cast_type) ||
       declarator_pointer_depth(cast_decl) != 1 || declarator_array_count(cast_decl) ||
       !resolve_ref_argument_lvalue(ctx, alias->children[1], &address) ||
       address.size != 2 || !address.is_zeropage || address.offset != 0 ||
       address.is_ref || address.is_absolute_ref || address.is_swapram || address.is_address_view ||
       address.indirect || address.needs_runtime_address ||
       declarator_pointer_depth(address.declarator) || declarator_array_count(address.declarator) ||
       !type_is_unsigned_integer(address.type) || type_is_bcd_integer(address.type)) return 0;
   ptr_entry = ctx_lookup(ctx, ptr_name);
   x_entry = ctx_lookup(ctx, x_name);
   if (!ptr_entry || ptr_entry->size != 2 || ptr_entry->is_global || ptr_entry->is_ref ||
       ptr_entry->is_absolute_ref || ptr_entry->is_swapram ||
       ptr_entry->pointer_access != declaration_pointer_access(cast_expr_target_modifiers(alias), cast_decl) ||
       !x_entry || x_entry->size != 1 || x_entry->is_global || x_entry->is_ref ||
       x_entry->is_absolute_ref || x_entry->is_swapram || x_entry->is_register_x ||
       dead_byte_register_mentions_outside(ctx->statement_root, ptr_name,
                                          list->children[start + 2], loop) ||
       dead_byte_register_mentions_outside(ctx->statement_root, x_name,
                                          list->children[start + 3], loop)) return 0;
   body = loop->children[0];
   test = (ASTNode *)unwrap_expr_node(loop->children[1]);
   if (!body || strcmp(body->name, "statement_list") || body->count != 3 ||
       !test || strcmp(test->name, "<") || test->count != 2 ||
       !(name = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(test->children[0]))) ||
       strcmp(name, x_name)) return 0;
   constant_bound = expr_is_integer_constant_expr(test->children[1], &limit);
   if (constant_bound ? (limit < 0 || limit > 255 ||
                         type_is_bcd_integer(expr_value_type(test->children[1], ctx))) :
       !stmt_direct_u8_scalar_symbol(ctx, test->children[1], &bound,
                                    bound_symbol, sizeof(bound_symbol))) return 0;
   if (dual_index_mentions(test->children[1], x_name) ||
       dual_index_mentions(test->children[1], y_name) ||
       dual_index_mentions(test->children[1], ptr_name)) return 0;
   copy = (ASTNode *)unwrap_expr_node(body->children[0]);
   y_update = (ASTNode *)unwrap_expr_node(body->children[1]);
   x_update = (ASTNode *)unwrap_expr_node(body->children[2]);
   if (!copy || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
       !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=") ||
       !classify_incdec_lvalue_expr(y_update, &y_increment, &prefix) ||
       !(name = counted_loop_incdec_name(y_update)) || strcmp(name, y_name) ||
       !classify_incdec_lvalue_expr(x_update, &x_increment, &prefix) || !x_increment ||
       !(name = counted_loop_incdec_name(x_update)) || strcmp(name, x_name) ||
       !dual_index_array(ctx, copy->children[1], x_name, &dst, dst_symbol, sizeof(dst_symbol)) ||
       dst.is_ref || dst.is_absolute_ref || dst.is_swapram || dst.object_is_const ||
       !captured_copy_pointer_index(copy->children[2], ptr_name, y_name) ||
       !resolve_ref_argument_lvalue(ctx, copy->children[2], &src) ||
       src.size != 1 || src.is_ref || src.is_absolute_ref || src.is_swapram || src.is_bitfield)
      return 0;
   address_entry = (ContextEntry){ .name = address.name, .type = address.type,
      .declarator = address.declarator, .is_static = address.is_static,
      .is_zeropage = address.is_zeropage, .is_global = address.is_global };
   if (!entry_symbol_name(ctx, &address_entry, ptr_symbol, sizeof(ptr_symbol))) return 0;
   require_lvalue_readable(&address);
   require_lvalue_readable(&src);
   require_lvalue_writable(&dst);
   emit_lvalue_semantic_use(ctx, &address, "read");
   emit_lvalue_semantic_use(ctx, &src, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   label = next_label("captured_y_copy");
   emit_statement_source_marker(loop);
   emit(&es_code, "    ldx #$%02llx\n%s:\n", initial, label);
   formatted = assembler_address_expr(ptr_symbol, buffer, sizeof(buffer));
   emit(&es_code, "    lda (%s),y\n", formatted);
   formatted = assembler_address_expr(dst_symbol, buffer, sizeof(buffer));
   if (dst.base_offset) emit(&es_code, "    sta %s + %d,x\n", formatted, dst.base_offset);
   else emit(&es_code, "    sta %s,x\n", formatted);
   emit(&es_code, y_increment ? "    iny\n" : "    dey\n");
   emit(&es_code, "    inx\n");
   if (constant_bound) emit(&es_code, "    cpx #$%02llx\n", limit);
   else {
      require_lvalue_readable(&bound);
      emit_lvalue_semantic_use(ctx, &bound, "read");
      formatted = assembler_address_expr(bound_symbol, buffer, sizeof(buffer));
      if (bound.offset) emit(&es_code, "    cpx %s + %d\n", formatted, bound.offset);
      else emit(&es_code, "    cpx %s\n", formatted);
   }
   emit(&es_code, "    bcc %s\n", label);
   free((void *)label);
   return 5;
}

//! @brief Prove/emit an indexed byte shift followed by a descending byte test.
//! A private unsigned counter's `< 128` post-test consumes DEX's N flag exactly,
//! including wrap to 255. The shifted value is stored once; no memory RMW opcode
//! is substituted, so reads/writes and hardware-visible bus effects stay ordered.
static bool indexed_shift_loop(ASTNode *loop, Context *ctx, const char *counter,
                               bool generate) {
   ASTNode *body, *store, *value, *shift, *update, *test;
   const char *name, *instruction;
   const ASTNode *cast_type, *cast_decl;
   LValueRef dst, src;
   char dst_symbol[256], src_symbol[256], buffer[256];
   long long amount, limit;
   bool increment, prefix;
   if (!loop || strcmp(loop->name, "do_stmt") || loop->count != 2 ||
       !(body = loop->children[0]) || strcmp(body->name, "statement_list") || body->count != 2)
      return false;
   store = (ASTNode *)unwrap_expr_node(body->children[0]);
   update = (ASTNode *)unwrap_expr_node(body->children[1]);
   test = (ASTNode *)unwrap_expr_node(loop->children[1]);
   if (!store || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0]->strval || strcmp(store->children[0]->strval, ":=") ||
       !classify_incdec_lvalue_expr(update, &increment, &prefix) || increment ||
       !(name = counted_loop_incdec_name(update)) || strcmp(name, counter) ||
       !test || strcmp(test->name, "<") || test->count != 2 ||
       !(name = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(test->children[0]))) ||
       strcmp(name, counter) || !expr_is_integer_constant_expr(test->children[1], &limit) ||
       limit != 128 || type_is_bcd_integer(expr_value_type(test->children[1], ctx))) return false;
   value = (ASTNode *)unwrap_expr_node(store->children[2]);
   if (value && !strcmp(value->name, "cast")) {
      (void)expr_value_type(value, ctx); /* Preserve cast qualifier diagnostics. */
      cast_type = cast_expr_target_type(value);
      cast_decl = cast_expr_target_declarator(value);
      if (value->count != 2 || !cast_type || type_size_from_node(cast_type) != 1 ||
          !type_is_unsigned_integer(cast_type) || type_is_bcd_integer(cast_type) ||
          declarator_pointer_depth(cast_decl) || declarator_array_count(cast_decl)) return false;
      value = (ASTNode *)unwrap_expr_node(value->children[1]);
   }
   shift = value;
   if (!shift || shift->count != 2 ||
       (strcmp(shift->name, "<<") && strcmp(shift->name, ">>")) ||
       !expr_is_integer_constant_expr(shift->children[1], &amount) || amount < 1 || amount > 7 ||
       type_is_bcd_integer(expr_value_type(shift->children[1], ctx)) ||
       !dual_index_array(ctx, store->children[1], counter, &dst, dst_symbol, sizeof(dst_symbol)) ||
       !dual_index_array(ctx, shift->children[0], counter, &src, src_symbol, sizeof(src_symbol)) ||
       strcmp(dst_symbol, src_symbol) || dst.base_offset != src.base_offset ||
       dst.is_ref || dst.is_absolute_ref || dst.is_swapram ||
       src.is_ref || src.is_absolute_ref || src.is_swapram) return false;
   if (!generate) return true;
   require_lvalue_readable(&src);
   require_lvalue_writable(&dst);
   emit_lvalue_semantic_use(ctx, &src, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   const char *label = next_label("indexed_shift");
   const char *address = assembler_address_expr(dst_symbol, buffer, sizeof(buffer));
   emit_statement_source_marker(loop);
   emit(&es_code, "%s:\n", label);
   if (dst.base_offset) emit(&es_code, "    lda %s + %d,x\n", address, dst.base_offset);
   else emit(&es_code, "    lda %s,x\n", address);
   instruction = !strcmp(shift->name, "<<") ? "asl" : "lsr";
   for (long long i = 0; i < amount; ++i) emit(&es_code, "    %s\n", instruction);
   if (dst.base_offset) emit(&es_code, "    sta %s + %d,x\n", address, dst.base_offset);
   else emit(&es_code, "    sta %s,x\n", address);
   emit(&es_code, "    dex\n    bpl %s\n", label);
   free((void *)label);
   return true;
}

//! @brief Prove/emit one equality guard without clobbering a live X index.
static bool indexed_shift_guard(ASTNode *expr, Context *ctx, const char *masked,
                                 const char **a_local, ASTNode **identity, const char *target) {
   ASTNode *test = (ASTNode *)unwrap_expr_node(expr);
   const char *name;
   long long value;
   LValueRef src;
   char symbol[256];
   if (!test || test->count != 2 || (strcmp(test->name, "==") && strcmp(test->name, "!=")) ||
       !expr_is_integer_constant_expr(test->children[1], &value) || value < 0 || value > 255 ||
       type_is_bcd_integer(expr_value_type(test->children[1], ctx))) return false;
   name = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(test->children[0]));
   if (name && masked && !strcmp(name, masked)) {
      if (!*a_local || strcmp(*a_local, masked)) return false;
   } else {
      if (!byte_select_storage(ctx, test->children[0], &src, symbol, sizeof(symbol))) return false;
      bool reuse = !*a_local && *identity &&
         stmt_same_direct_u8_lvalue(ctx, test->children[0], *identity, NULL);
      if (target) {
         require_lvalue_readable(&src);
         emit_lvalue_semantic_use(ctx, &src, "read");
         if (!reuse && !emit_load_direct_byte_lvalue_to_a(ctx, &src))
            error_unreachable("validated indexed-shift guard load failed");
      }
      *a_local = NULL;
      *identity = test->children[0];
   }
   if (target) emit(&es_code, "    cmp #$%02llx\n    %s %s\n", value,
                    !strcmp(test->name, "==") ? "beq" : "bne", target);
   return true;
}

//! @brief Keep a private byte counter in X across a forward transform dispatch.
//! The complete function suffix is validated before emission. Guards read only
//! ordinary bytes; one optional private masked selector may stay in A until a
//! label/loop invalidates it. All jumps are forward internal guard edges, every
//! loop is independently proven, and no outside predecessor may enter a label.
static int compile_indexed_shift_tail(ASTNode *list, int start, Context *ctx) {
   enum { LIMIT = 64 };
   ASTNode *item, *ops[LIMIT], *jumps[LIMIT], *identity = NULL, *mask_item = NULL;
   const ASTNode *decl;
   const char *counter, *masked = NULL, *a_local = NULL, *labels[LIMIT];
   ContextEntry *entry;
   long long initial, mask = 0;
   int count, loops = 0, mask_op = -1;
   if (!ctx || !list || ctx->statement_root != list || ctx->register_x_active ||
       pending_loop_label_name || start < 0 || start >= list->count ||
       (count = list->count - start - 1) < 1 || count > LIMIT ||
       !(item = captured_copy_decl_item(list->children[start], false))) return 0;
   decl = stmt_decl_node_declarator(item);
   counter = declarator_name(decl);
   if (!counter || !declarator_is_plain_value(decl) || type_size_from_node(item->children[1]) != 1 ||
       !type_is_unsigned_integer(item->children[1]) || type_is_bcd_integer(item->children[1]) ||
       !expr_is_integer_constant_expr(item->children[item->count - 1], &initial) ||
       initial < 0 || initial > 127 || !(entry = ctx_lookup(ctx, counter)) ||
       entry->size != 1 || entry->is_global || entry->is_ref || entry->is_absolute_ref ||
       entry->is_swapram || entry->is_register_x || entry->object_is_const) return 0;
   for (int i = 0; i < start; ++i)
      if (dual_index_mentions(list->children[i], counter)) return 0;
   for (int i = 0; i < count; ++i) {
      ASTNode *op = list->children[start + 1 + i];
      labels[i] = NULL;
      jumps[i] = NULL;
      if (!strcmp(op->name, "label_stmt")) {
         if (op->count != 2 || !(labels[i] = op->children[0]->strval)) return 0;
         for (int j = 0; j < i; ++j)
            if (labels[j] && !strcmp(labels[j], labels[i])) return 0;
         for (int j = 0; j <= start; ++j)
            if (dual_index_mentions(list->children[j], labels[i])) return 0;
         op = op->children[1];
      }
      ops[i] = op;
      if (!strcmp(op->name, "if_stmt")) {
         if (op->count < 2) return 0;
         jumps[i] = single_branch_statement(op->children[1]);
         if ((op->count > 2 && !is_empty(op->children[2])) ||
             !jumps[i] || strcmp(jumps[i]->name, "goto_stmt") ||
             dual_index_mentions(op->children[0], counter)) return 0;
      } else if (!strcmp(op->name, "do_stmt")) {
         if (!indexed_shift_loop(op, ctx, counter, false)) return 0;
         loops++;
      } else if (!strcmp(op->name, "return_stmt")) {
         for (int j = 0; j < op->count; ++j) if (!is_empty(op->children[j])) return 0;
      } else if (!is_empty(op)) {
         if (mask_item || !(mask_item = captured_copy_decl_item(op, false))) return 0;
         const ASTNode *md = stmt_decl_node_declarator(mask_item);
         ASTNode *init = (ASTNode *)unwrap_expr_node(mask_item->children[mask_item->count - 1]);
         masked = declarator_name(md);
         ContextEntry *me = masked ? ctx_lookup(ctx, masked) : NULL;
         if (!masked || !strcmp(masked, counter) || !declarator_is_plain_value(md) ||
             type_size_from_node(mask_item->children[1]) != 1 ||
             !type_is_unsigned_integer(mask_item->children[1]) || type_is_bcd_integer(mask_item->children[1]) ||
             !me || me->is_global || me->is_ref || me->is_absolute_ref || me->is_swapram ||
             me->is_register_x || me->object_is_const || me->size != 1 ||
             !init || strcmp(init->name, "&") || init->count != 2 ||
             dual_index_mentions(init, counter) || dual_index_mentions(init, masked) ||
             !expr_is_integer_constant_expr(init->children[1], &mask) || mask < 0 || mask > 255 ||
             type_is_bcd_integer(expr_value_type(init->children[1], ctx))) return 0;
         LValueRef lv;
         char symbol[256];
         if (!byte_select_storage(ctx, init->children[0], &lv, symbol, sizeof(symbol))) return 0;
         mask_op = i;
      }
   }
   if (!loops) return 0;
   if (masked) {
      for (int i = 0; i <= start; ++i)
         if (dual_index_mentions(list->children[i], masked)) return 0;
      for (int i = 0; i < count; ++i)
         if (i != mask_op && !jumps[i] && dual_index_mentions(ops[i], masked)) return 0;
   }
   /* Simulate only fallthrough accumulator state. Labels conservatively forget
      it, so a branch cannot enter a guard expecting an unmaterialized selector. */
   for (int i = 0; i < count; ++i) {
      if (labels[i] || !strcmp(ops[i]->name, "do_stmt")) {a_local = NULL; identity = NULL;}
      if (i == mask_op) {a_local = masked; identity = NULL;}
      if (jumps[i]) {
         int target = -1;
         if (jumps[i]->count != 1 || !jumps[i]->children[0]->strval) return 0;
         for (int j = i + 1; j < count; ++j)
            if (labels[j] && !strcmp(labels[j], jumps[i]->children[0]->strval)) target = j;
         if (target < 0 || !indexed_shift_guard(ops[i]->children[0], ctx, masked,
                                               &a_local, &identity, NULL)) return 0;
      }
   }
   a_local = NULL;
   identity = NULL;
   emit_statement_source_marker(list->children[start]);
   emit(&es_code, "    ldx #$%02llx\n", initial);
   for (int i = 0; i < count; ++i) {
      char target[512];
      ASTNode *op = ops[i];
      if (labels[i]) {
         char base[384];
         snprintf(base, sizeof(base), "user_%s", labels[i]);
         format_context_local_label(ctx, base, target, sizeof(target));
         emit(&es_code, "%s:\n", target);
         a_local = NULL;
         identity = NULL;
      }
      emit_statement_source_marker(op);
      if (jumps[i]) {
         guard_goto_target(jumps[i], ctx, target, sizeof(target));
         if (!indexed_shift_guard(op->children[0], ctx, masked, &a_local, &identity, target))
            error_unreachable("validated indexed-shift guard failed");
      } else if (i == mask_op) {
         ASTNode *init = (ASTNode *)unwrap_expr_node(mask_item->children[mask_item->count - 1]);
         LValueRef lv;
         char symbol[256];
         if (!byte_select_storage(ctx, init->children[0], &lv, symbol, sizeof(symbol)))
            error_unreachable("validated indexed-shift mask source failed");
         require_lvalue_readable(&lv);
         emit_lvalue_semantic_use(ctx, &lv, "read");
         if (a_local || !identity || !stmt_same_direct_u8_lvalue(ctx, identity, init->children[0], NULL))
            if (!emit_load_direct_byte_lvalue_to_a(ctx, &lv))
               error_unreachable("validated indexed-shift mask load failed");
         emit(&es_code, "    and #$%02llx\n", mask);
         a_local = masked;
         identity = NULL;
      } else if (!strcmp(op->name, "do_stmt")) {
         if (!indexed_shift_loop(op, ctx, counter, true))
            error_unreachable("validated indexed-shift loop failed");
         a_local = NULL;
         identity = NULL;
      } else if (!strcmp(op->name, "return_stmt")) compile_return_stmt(op, ctx);
   }
   return count + 1;
}

//! @brief Forward a private X snapshot through increment, X handoff and guard.
//! This five-statement sequence has no intervening clobber or observable local.
//! INX performs byte wrap before CPX for every bound, including zero and 255.
static int compile_captured_x_increment_guard(ASTNode *list, int start, Context *ctx) {
   const char *name, *used, *branch;
   ASTNode *update, *load, *source, *guard, *jump, *test;
   bool increment, prefix;
   long long bound;
   char target[512];
   if (!ctx || ctx->register_x_active || !list || start + 4 >= list->count) return 0;
   name = private_byte_capture(list, start, start + 4, ctx, "$X");
   if (!name) return 0;
   update = (ASTNode *)unwrap_expr_node(list->children[start + 2]);
   load = list->children[start + 3];
   guard = list->children[start + 4];
   if (!update || !classify_incdec_lvalue_expr(update, &increment, &prefix) ||
       update->count < 2 || !is_empty(update->children[1]) ||
       !(used = counted_loop_incdec_name(update)) || strcmp(used, name) ||
       !load || strcmp(load->name, "dra_assign") || load->count != 2 ||
       !load->children[0] || load->children[0]->kind != AST_DRA ||
       !load->children[0]->strval || strcmp(load->children[0]->strval, "$X") ||
       !(source = (ASTNode *)unwrap_expr_node(load->children[1])) ||
       !(used = expr_bare_identifier_name(source)) || strcmp(used, name) ||
       !(jump = direct_byte_guard_goto(guard, ctx))) return 0;
   test = (ASTNode *)unwrap_expr_node(guard->children[0]);
   if (!test || test->count != 2 ||
       !(used = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(test->children[0]))) ||
       strcmp(used, name) || !expr_is_integer_constant_expr(test->children[1], &bound) ||
       bound < 0 || bound > 255 || type_is_bcd_integer(expr_value_type(test->children[1], ctx))) return 0;
   branch = !strcmp(test->name, "<") ? "bcc" : !strcmp(test->name, ">=") ? "bcs" :
      !strcmp(test->name, "==") ? "beq" : !strcmp(test->name, "!=") ? "bne" : NULL;
   if (!branch) return 0;
   guard_goto_target(jump, ctx, target, sizeof(target));
   emit_statement_source_marker(load);
   emit(&es_code, "%s\n    %s\n%s\n", EMIT_DRA_BEGIN_MARKER, increment ? "inx" : "dex", EMIT_DRA_END_MARKER);
   emit_statement_source_marker(guard);
   emit(&es_code, "    cpx #$%02llx\n    %s %s\n", (unsigned long long)bound, branch, target);
   return 5;
}

//! @brief Match a side-effect-free mask of an ordinary byte already held in A.
static bool live_a_mask(Context *ctx, ASTNode *expr, const LValueRef *src,
                        long long *mask) {
   expr = (ASTNode *)unwrap_expr_node(expr);
   return expr && expr->count == 2 && !strcmp(expr->name, "&") &&
          stmt_direct_u8_lvalue_matches_ref(ctx, expr->children[0], src, NULL) &&
          expr_is_integer_constant_expr(expr->children[1], mask) &&
          *mask >= 0 && *mask <= 255 &&
          !type_is_bcd_integer(expr_value_type(expr->children[1], ctx));
}

//! @brief Guard a masked copy while preserving the source value in A.
//! The source's store has already happened. Only ordinary byte reads and an
//! optional immediate equality test through free X may intervene; hardware,
//! calls, aliases, and a live X retain ordinary lowering.
static bool compile_live_a_masked_copy(ASTNode *branch, Context *ctx,
                                       const LValueRef *src) {
   ASTNode *condition, *test, *independent = NULL, *copy;
   LValueRef dst, gate;
   char symbol[256], gate_symbol[256], buffer[256];
   long long mask, copy_mask, comparison, gate_value = 0;
   const char *end, *formatted;
   if (!branch || strcmp(branch->name, "if_stmt") || branch->count < 2 ||
       (branch->count > 2 && !is_empty(branch->children[2]))) return false;
   condition = (ASTNode *)unwrap_expr_node(branch->children[0]);
   test = condition;
   if (condition && condition->count == 2 && !strcmp(condition->name, "&&")) {
      test = (ASTNode *)unwrap_expr_node(condition->children[0]);
      independent = (ASTNode *)unwrap_expr_node(condition->children[1]);
   }
   if (!test || test->count != 2 ||
       (strcmp(test->name, "==") && strcmp(test->name, "!=")) ||
       !live_a_mask(ctx, test->children[0], src, &mask) ||
       !expr_is_integer_constant_expr(test->children[1], &comparison) ||
       comparison < 0 || comparison > 255 ||
       type_is_bcd_integer(expr_value_type(test->children[1], ctx))) return false;
   copy = single_branch_statement(branch->children[1]);
   if (!copy || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
       !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=") ||
       !stmt_direct_u8_scalar_symbol(ctx, copy->children[1], &dst, symbol, sizeof(symbol)) ||
       dst.object_is_const || !live_a_mask(ctx, copy->children[2], src, &copy_mask) ||
       mask != copy_mask) return false;
   if (independent && (ctx->register_x_active || independent->count != 2 ||
       (strcmp(independent->name, "==") && strcmp(independent->name, "!=")) ||
       !expr_bare_identifier_name((ASTNode *)unwrap_expr_node(independent->children[0])) ||
       !stmt_direct_u8_scalar_symbol(ctx, independent->children[0], &gate,
                                     gate_symbol, sizeof(gate_symbol)) ||
       !expr_is_integer_constant_expr(independent->children[1], &gate_value) ||
       gate_value < 0 || gate_value > 255 ||
       type_is_bcd_integer(expr_value_type(independent->children[1], ctx)))) return false;

   require_lvalue_readable(src);
   require_lvalue_writable(&dst);
   if (independent) require_lvalue_readable(&gate);
   end = next_label("masked_copy_end");
   if (!end) return false;
   emit_statement_source_marker(branch);
   emit_lvalue_semantic_use(ctx, src, "read");
   emit(&es_code, "    and #$%02x\n    cmp #$%02x\n    %s %s\n",
         (unsigned)mask, (unsigned)comparison, !strcmp(test->name, "==") ? "bne" : "beq", end);
   if (independent) {
      emit_lvalue_semantic_use(ctx, &gate, "read");
      formatted = assembler_address_expr(gate_symbol, buffer, sizeof(buffer));
      if (gate.offset) emit(&es_code, "    ldx %s + %d\n", formatted, gate.offset);
      else emit(&es_code, "    ldx %s\n", formatted);
      emit(&es_code, "    cpx #$%02x\n    %s %s\n", (unsigned)gate_value,
            !strcmp(independent->name, "==") ? "bne" : "beq", end);
   }
   emit_statement_source_marker(copy);
   emit_lvalue_semantic_use(ctx, src, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   formatted = assembler_address_expr(symbol, buffer, sizeof(buffer));
   emit_store_a_to_expr_address(formatted, dst.offset);
   emit(&es_code, "%s:\n", end);
   free((void *)end);
   return true;
}

//! @brief Forward a dead automatic byte into its guarded commutative consumer.
//! `byte t := expr; if (t) { dst ^= t; ... }` needs neither a spill nor a
//! reload. Prove all other lexical/assembly uses absent before eliminating t.
//! Store dst immediately, allowing the following masked-copy guard to reuse A.
static int compile_guarded_byte_local(ASTNode *node, int start, Context *ctx) {
   ASTNode *decl, *items, *item, *declarator, *initializer, *branch, *body, *update;
   ASTNode *condition, *value;
   ContextEntry *entry;
   LValueRef dst;
   const char *name, *op, *end, *formatted;
   char symbol[256], buffer[256];
   if (!node || !ctx || start != 0 || ctx->statement_root != node || node->count < 2)
      return 0;
   decl = node->children[start];
   if (!decl || strcmp(decl->name, "defdecl_stmt") || decl->count < 1 ||
       !(items = decl->children[0]) || items->count != 1 ||
       !(item = items->children[0]) || item->count < 4 || !is_empty(item->children[0]))
      return 0;
   declarator = (ASTNode *)stmt_decl_node_declarator(item);
   initializer = item->children[item->count - 1];
   value = (ASTNode *)unwrap_expr_node(initializer);
   name = declarator_name(declarator);
   if (!name || is_empty(initializer) || type_size_from_node(item->children[1]) != 1 ||
       type_is_signed_integer(item->children[1]) || type_is_bcd_integer(item->children[1]) ||
       declarator_pointer_depth(declarator) != 0 ||
       dual_index_mentions(initializer, name) ||
       /* A final bitwise ALU instruction establishes N/Z from the byte result.
          In particular, an A-preserving ternary alone need not do so. */
       !value || value->count != 2 ||
       (strcmp(value->name, "&") && strcmp(value->name, "|") && strcmp(value->name, "^")) ||
       !direct_u8_expr_range(ctx, initializer, NULL, NULL)) return 0;
   entry = ctx_lookup(ctx, name);
   if (!entry || entry->size != 1 || entry->is_global ||
       entry->is_absolute_ref || entry->is_ref || entry->is_swapram || entry->is_register_x)
      return 0;
   branch = node->children[start + 1];
   if (!branch || strcmp(branch->name, "if_stmt") || branch->count < 2 ||
       (branch->count > 2 && !is_empty(branch->children[2]))) return 0;
   condition = (ASTNode *)unwrap_expr_node(branch->children[0]);
   body = branch->children[1];
   if (!condition || !expr_bare_identifier_name(condition) ||
       strcmp(expr_bare_identifier_name(condition), name) ||
       !body || strcmp(body->name, "statement_list") || body->count < 1) return 0;
   update = (ASTNode *)unwrap_expr_node(body->children[0]);
   if (!update || strcmp(update->name, "assign_expr") || update->count != 3 ||
       !(op = update->children[0]->strval) ||
       (strcmp(op, "^=") && strcmp(op, "|=") && strcmp(op, "&=")) ||
       !expr_bare_identifier_name((ASTNode *)unwrap_expr_node(update->children[2])) ||
       strcmp(expr_bare_identifier_name((ASTNode *)unwrap_expr_node(update->children[2])), name) ||
       dual_index_mentions(update->children[1], name) ||
       !stmt_direct_u8_scalar_symbol(ctx, update->children[1], &dst, symbol, sizeof(symbol)) ||
       dst.object_is_const) return 0;
   for (int i = 1; i < body->count; ++i)
      if (dual_index_mentions(body->children[i], name)) return 0;
   for (int i = start + 2; i < node->count; ++i)
      if (dual_index_mentions(node->children[i], name)) return 0;
   require_lvalue_readable(&dst);
   require_lvalue_writable(&dst);
   end = next_label("byte_local_end");
   if (!end) return 0;
   if (!compile_direct_u8_expr_to_a(ctx, initializer)) {
      free((void *)end);
      return 0;
   }
   emit_statement_source_marker(branch);
   emit(&es_code, "    beq %s\n", end);
   emit_statement_source_marker(update);
   emit_lvalue_semantic_use(ctx, &dst, "read");
   formatted = assembler_address_expr(symbol, buffer, sizeof(buffer));
   if (dst.offset) emit(&es_code, "    %s %s + %d\n",
         !strcmp(op, "^=") ? "eor" : !strcmp(op, "|=") ? "ora" : "and", formatted, dst.offset);
   else emit(&es_code, "    %s %s\n",
         !strcmp(op, "^=") ? "eor" : !strcmp(op, "|=") ? "ora" : "and", formatted);
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit_store_a_to_expr_address(formatted, dst.offset);
   if (body->count > 1 && compile_live_a_masked_copy(body->children[1], ctx, &dst))
      compile_statement_list_range(body, ctx, 2);
   else compile_statement_list_range(body, ctx, 1);
   emit(&es_code, "%s:\n", end);
   free((void *)end);
   return 2;
}

//! @brief Prove an expression cannot observe a delayed ordinary-byte store.
static bool zero_exit_expr_safe(ASTNode *expr, Context *ctx, const LValueRef *dst,
                                const char *dst_symbol) {
   LValueRef src;
   char symbol[256];
   long long value;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr) return false;
   if (expr_is_integer_constant_expr(expr, &value))
      return value >= 0 && value <= 255 && !type_is_bcd_integer(expr_value_type(expr, ctx));
   if (expr_bare_identifier_name(expr)) {
      return stmt_direct_u8_scalar_symbol(ctx, expr, &src, symbol, sizeof(symbol)) &&
             (strcmp(symbol, dst_symbol) || src.offset != dst->offset);
   }
   if (expr->count == 1 && !strcmp(expr->name, "!"))
      return zero_exit_expr_safe(expr->children[0], ctx, dst, dst_symbol);
   if (expr->count == 2 &&
       (!strcmp(expr->name, "&&") || !strcmp(expr->name, "||") ||
        !strcmp(expr->name, "&") || !strcmp(expr->name, "|") ||
        !strcmp(expr->name, "^") || !strcmp(expr->name, "==") ||
        !strcmp(expr->name, "!=") || !strcmp(expr->name, "<") ||
        !strcmp(expr->name, ">=") || !strcmp(expr->name, ">") ||
        !strcmp(expr->name, "<=")))
      return zero_exit_expr_safe(expr->children[0], ctx, dst, dst_symbol) &&
             zero_exit_expr_safe(expr->children[1], ctx, dst, dst_symbol);
   return false;
}

//! @brief Prove/emit a call-free guard tree with void returns and byte updates.
//! No declaration, label, pointer, assembly, or reference may observe the output
//! before the common exit. A proof pass (join == NULL) precedes all emission.
static bool zero_exit_tree(ASTNode *node, Context *ctx, const LValueRef *dst,
                           const char *dst_symbol, const char *join, int *returns) {
   if (!node || is_empty(node)) return true;
   if (!strcmp(node->name, "statement_list")) {
      for (int i = 0; i < node->count; ++i) {
         if (!zero_exit_tree(node->children[i], ctx, dst, dst_symbol, join, returns))
            return false;
      }
      return true;
   }
   if (!strcmp(node->name, "return_stmt")) {
      if (node->count && !is_empty(node->children[0])) return false;
      ++*returns;
      if (join) emit(&es_code, "    lda #$00\n    beq %s\n", join);
      return true;
   }
   if (!strcmp(node->name, "if_stmt")) {
      const char *end;
      bool known_truth;
      if (node->count < 2 || (node->count > 2 && !is_empty(node->children[2])) ||
          optimizer_bound_condition_truth(node->children[0], ctx, &known_truth) ||
          !zero_exit_expr_safe(node->children[0], ctx, dst, dst_symbol)) return false;
      if (!join) return zero_exit_tree(node->children[1], ctx, dst, dst_symbol, NULL, returns);
      end = next_label("zero_exit_guard");
      if (!end) return false;
      if (!compile_condition_branch_false(node->children[0], ctx, end) ||
          !zero_exit_tree(node->children[1], ctx, dst, dst_symbol, join, returns)) {
         free((void *)end);
         return false;
      }
      emit(&es_code, "%s:\n", end);
      free((void *)end);
      return true;
   }
   {
      ASTNode *update = (ASTNode *)unwrap_expr_node(node);
      LValueRef counter;
      char symbol[256];
      char buffer[256];
      const char *formatted;
      bool increment, prefix;
      if (!classify_incdec_lvalue_expr(update, &increment, &prefix) ||
          !stmt_direct_u8_scalar_symbol(ctx, update, &counter, symbol, sizeof(symbol)) ||
          counter.object_is_const ||
          (!strcmp(symbol, dst_symbol) && counter.offset == dst->offset)) return false;
      (void)prefix;
      if (!join) return true;
      require_lvalue_readable(&counter);
      require_lvalue_writable(&counter);
      emit_lvalue_semantic_use(ctx, &counter, "read");
      emit_lvalue_semantic_use(ctx, &counter, "write");
      formatted = assembler_address_expr(symbol, buffer, sizeof(buffer));
      if (counter.offset)
         emit(&es_code, "    %s %s + %d\n", increment ? "inc" : "dec", formatted, counter.offset);
      else emit(&es_code, "    %s %s\n", increment ? "inc" : "dec", formatted);
      return true;
   }
}

//! @brief Sink a boolean output store to a shared zero-return/function exit.
//! Restrict this to a root void-function suffix with two early returns, whose
//! first guard is `if (!byte) return`. That edge already has zero in A; sharing
//! its store and one other zero exit is smaller than materializing the default.
//! More general trees keep normal lowering rather than risking code growth.
static int compile_shared_zero_output_exit(ASTNode *list, int start, Context *ctx) {
   ASTNode *first, *last, *guard, *condition, *ret;
   LValueRef dst, last_dst, gate;
   char dst_symbol[256], gate_symbol[256], buffer[256];
   const char *join;
   const char *formatted;
   long long zero, one;
   int returns = 0;
   if (!ctx || ctx->statement_root != list || ctx->register_x_active ||
       set_get(ctx->vars, "$$") || start + 3 >= list->count) return 0;
   first = list->children[start];
   last = list->children[list->count - 1];
   guard = list->children[start + 1];
   if (!first || strcmp(first->name, "assign_expr") || first->count != 3 ||
       !first->children[0]->strval || strcmp(first->children[0]->strval, ":=") ||
       !expr_is_integer_constant_expr(first->children[2], &zero) || zero != 0 ||
       type_is_bcd_integer(expr_value_type(first->children[2], ctx)) ||
       !stmt_direct_u8_scalar_symbol(ctx, first->children[1], &dst, dst_symbol, sizeof(dst_symbol)) ||
       dst.object_is_const || !last || strcmp(last->name, "assign_expr") || last->count != 3 ||
       !last->children[0]->strval || strcmp(last->children[0]->strval, ":=") ||
       !expr_is_integer_constant_expr(last->children[2], &one) || one != 1 ||
       type_is_bcd_integer(expr_value_type(last->children[2], ctx)) ||
       !stmt_direct_u8_lvalue_matches_ref(ctx, last->children[1], &dst, &last_dst) ||
       !guard || strcmp(guard->name, "if_stmt") || guard->count < 2 ||
       (guard->count > 2 && !is_empty(guard->children[2]))) return 0;
   condition = (ASTNode *)unwrap_expr_node(guard->children[0]);
   ret = single_branch_statement(guard->children[1]);
   if (!condition || strcmp(condition->name, "!") || condition->count != 1 ||
       !expr_bare_identifier_name((ASTNode *)unwrap_expr_node(condition->children[0])) ||
       !stmt_direct_u8_scalar_symbol(ctx, condition->children[0], &gate, gate_symbol, sizeof(gate_symbol)) ||
       gate.object_is_const ||
       (!strcmp(gate_symbol, dst_symbol) && gate.offset == dst.offset) ||
       !ret || strcmp(ret->name, "return_stmt") ||
       (ret->count && !is_empty(ret->children[0]))) return 0;
   for (int i = start + 1; i < list->count - 1; ++i) {
      if (!zero_exit_tree(list->children[i], ctx, &dst, dst_symbol, NULL, &returns)) return 0;
   }
   if (returns != 2) return 0;
   require_lvalue_writable(&dst);
   join = next_label("zero_output_exit");
   if (!join) return 0;
   if (!emit_load_direct_byte_lvalue_to_a(ctx, &gate)) {
      free((void *)join);
      return 0;
   }
   emit_lvalue_semantic_use(ctx, &gate, "read");
   emit(&es_code, "    beq %s\n", join);
   for (int i = start + 2; i < list->count - 1; ++i) {
      emit_statement_source_marker(list->children[i]);
      if (!zero_exit_tree(list->children[i], ctx, &dst, dst_symbol, join, &returns))
         error_unreachable("prevalidated zero-output exit changed shape");
   }
   emit_statement_source_marker(last);
   emit(&es_code, "    lda #$01\n%s:\n", join);
   emit_lvalue_semantic_use(ctx, &dst, "write");
   formatted = assembler_address_expr(dst_symbol, buffer, sizeof(buffer));
   emit_store_a_to_expr_address(formatted, dst.offset);
   free((void *)join);
   return list->count - start;
}

//! @brief Lower a suffix of one statement list.
static void compile_statement_list_range(ASTNode *node, Context *ctx, int start_index) {
   check_stack();
   if (!node || is_empty(node)) {
      return;
   }
   if (start_index < 0) start_index = 0;
   if (start_index >= node->count) return;

   for (int i = start_index; i < node->count; i++) {
      ASTNode *stmt = node->children[i];
      if (compile_mapped_index_pair(node, i, ctx)) {
         clear_pointer_low_range_fact(ctx);
         i += 2;
         continue;
      }
      if (compile_pointer_view_a_handoff(node, i, ctx)) {
         clear_pointer_low_range_fact(ctx);
         ++i;
         continue;
      }
      int extracted = compile_pointer_view_odd_extract(node, i, ctx);
      if (extracted) {
         clear_pointer_low_range_fact(ctx);
         i += extracted - 1;
         continue;
      }
      if (compile_mapped_word_view_add(stmt, ctx)) {
         clear_pointer_low_range_fact(ctx);
         continue;
      }
      int shared_guards = compile_shared_guard_returns(node, i, ctx);
      if (shared_guards) {
         i += shared_guards - 1;
         continue;
      }
      const char *page_selector_target = NULL;
      bool page_selector_sequence = false;
      int reused_pointer_skip = 0;
      int direct_u8_chain_count = 0;

       emit_statement_source_marker(stmt);

      if (i + 1 < node->count &&
          (compile_adjacent_pointer_view_copies(stmt, node->children[i + 1], ctx, false) ||
           compile_adjacent_pointer_view_copies(stmt, node->children[i + 1], ctx, true))) {
          ++i;
          continue;
      }
      if (compile_pointer_view_store(stmt, ctx)) {
         clear_pointer_low_range_fact(ctx);
         continue;
      }

       if (i + 1 < node->count &&
           compile_signed_comparison_pair(ctx, stmt, node->children[i + 1])) {
          ++i;
          continue;
       }

       direct_u8_chain_count = compile_guarded_samples(node, i, ctx);
      if (!direct_u8_chain_count)
         direct_u8_chain_count = compile_private_byte_goto_chain(node, i, ctx);
      if (direct_u8_chain_count) {
         i += direct_u8_chain_count - 1;
         continue;
      }
      direct_u8_chain_count = compile_private_packed_byte_guards(node, i, ctx);
      if (direct_u8_chain_count) {
         i += direct_u8_chain_count - 1;
         continue;
      }
      direct_u8_chain_count = compile_paired_byte_selection(node, i, ctx);
      if (direct_u8_chain_count) {
         i += direct_u8_chain_count - 1;
         continue;
      }
      direct_u8_chain_count = compile_stored_byte_goto_chain(node, i, ctx);
      if (direct_u8_chain_count) {
         i += direct_u8_chain_count - 1;
         continue;
      }

       direct_u8_chain_count = compile_byte_conditional_transform(node, i, ctx);
       if (direct_u8_chain_count > 0) {
          i += direct_u8_chain_count - 1;
          continue;
       }

       direct_u8_chain_count = compile_byte_selection_graph(node, i, ctx);
       if (direct_u8_chain_count > 0) {
          i += direct_u8_chain_count - 1;
          continue;
       }

        direct_u8_chain_count = compile_captured_x_biased_split(node, i, ctx);
        if (!direct_u8_chain_count) direct_u8_chain_count = compile_captured_x_pointer_store(node, i, ctx);
        if (!direct_u8_chain_count) direct_u8_chain_count = compile_captured_x_array_store(node, i, ctx);
        if (!direct_u8_chain_count) direct_u8_chain_count = compile_captured_y_biased_load(node, i, ctx);
        if (!direct_u8_chain_count) direct_u8_chain_count = compile_captured_x_consumer(node, i, ctx);
      if (direct_u8_chain_count > 0) {
         i += direct_u8_chain_count - 1;
         continue;
      }

      direct_u8_chain_count = compile_indexed_shift_tail(node, i, ctx);
      if (direct_u8_chain_count) {
         i += direct_u8_chain_count - 1;
         continue;
      }
       direct_u8_chain_count = compile_advancing_pointer_copy(node, i, ctx);
       if (!direct_u8_chain_count)
          direct_u8_chain_count = compile_captured_y_pointer_copy_loop(node, i, ctx);
      if (direct_u8_chain_count) {
         i += direct_u8_chain_count - 1;
         continue;
      }
       direct_u8_chain_count = compile_captured_a_guard(node, i, ctx);
       if (!direct_u8_chain_count)
          direct_u8_chain_count = compile_captured_unit_update(node, i, ctx);
       if (!direct_u8_chain_count)
          direct_u8_chain_count = compile_captured_a_guard_store(node, i, ctx);
       if (!direct_u8_chain_count)
          direct_u8_chain_count = compile_captured_ay_pointer_store(node, i, ctx);
       if (!direct_u8_chain_count)
          direct_u8_chain_count = compile_captured_ax_mapped_countdown(node, i, ctx);
       if (!direct_u8_chain_count)
           direct_u8_chain_count = compile_captured_ax_mapped_store(node, i, ctx);
        if (!direct_u8_chain_count)
           direct_u8_chain_count = compile_mapped_exchange_with_y(node, i, ctx);
      if (!direct_u8_chain_count)
         direct_u8_chain_count = compile_captured_a_index_store_flags(node, i, ctx);
      if (!direct_u8_chain_count)
         direct_u8_chain_count = compile_captured_x_increment_guard(node, i, ctx);
      if (direct_u8_chain_count > 0) {
         i += direct_u8_chain_count - 1;
         continue;
      }

      if (i + 1 < node->count) {
         ASTNode *first_jump = direct_byte_guard_goto(stmt, ctx);
         ASTNode *second_guard = node->children[i + 1];
         ASTNode *second_jump = direct_byte_guard_goto(second_guard, ctx);
         if (first_jump && second_jump) {
            char first_target[512], second_target[512];
            guard_goto_target(first_jump, ctx, first_target, sizeof(first_target));
            guard_goto_target(second_jump, ctx, second_target, sizeof(second_target));
            if (compile_direct_u8_goto_pair(ctx, stmt->children[0], first_target,
                                             second_guard->children[0], second_target)) {
               i++;
               continue;
            }
         }
      }

      if (i + 1 < node->count &&
          compile_byte_guard_fallthrough_copy(stmt, node->children[i + 1], ctx)) {
         i++;
         continue;
      }
      if (i + 1 < node->count &&
          compile_repeated_u8_copy(stmt, node->children[i + 1], ctx)) {
         i++;
         continue;
      }

      direct_u8_chain_count = compile_dead_byte_register_tail(node, i, ctx);
      if (direct_u8_chain_count > 0) {
         i += direct_u8_chain_count - 1;
         continue;
      }

      direct_u8_chain_count = compile_guarded_byte_local(node, i, ctx);
      if (direct_u8_chain_count > 0) {
         i += direct_u8_chain_count - 1;
         continue;
      }

      direct_u8_chain_count = compile_shared_zero_output_exit(node, i, ctx);
      if (direct_u8_chain_count > 0) {
         i += direct_u8_chain_count - 1;
         continue;
      }

      direct_u8_chain_count = compile_direct_u8_conditional_update(node, i, ctx);
      if (direct_u8_chain_count > 0) {
         i += direct_u8_chain_count - 1;
         continue;
      }

      direct_u8_chain_count = compile_dual_index_copy_loop(node, i, ctx);
      if (direct_u8_chain_count > 0) {
         i += direct_u8_chain_count - 1;
         continue;
      }

      direct_u8_chain_count = compile_register_x_local_tail(node, i, ctx);
      if (direct_u8_chain_count > 0) {
         i += direct_u8_chain_count - 1;
         continue;
      }

      direct_u8_chain_count = compile_direct_u8_register_lifetime_chain(node, i, ctx);
      if (direct_u8_chain_count > 0) {
         i += direct_u8_chain_count - 1;
         continue;
      }

      direct_u8_chain_count = compile_direct_u8_scalar_statement_chain(node, i, ctx);
      if (direct_u8_chain_count > 0) {
         i += direct_u8_chain_count - 1;
         continue;
      }

      if (ctx && i + 1 < node->count &&
          compile_compact_array_pointer_base_update(stmt, node->children[i + 1], ctx)) {
         i++;
         continue;
      }

      if (compile_doubled_page_pointer_reuse(node, i, ctx, &reused_pointer_skip)) {
         i += reused_pointer_skip;
         continue;
      }

      if (ctx && i + 1 < node->count &&
          classify_page_pointer_selector(stmt, ctx, &page_selector_target) &&
          page_selector_target &&
          classify_tracked_pointer_u8_update(node->children[i + 1], ctx,
                                             page_selector_target)) {
         clear_pointer_low_range_fact(ctx);
         ctx->suppress_page_pointer_low_name = page_selector_target;
         page_selector_sequence = true;
      }
      else if (ctx && ctx->pointer_low_range_known && ctx->pointer_low_range_name &&
               !classify_tracked_pointer_u8_update(stmt, ctx,
                                                   ctx->pointer_low_range_name) &&
               !classify_tracked_pointer_u8_conditional_update(stmt, ctx,
                                                               ctx->pointer_low_range_name)) {
         clear_pointer_low_range_fact(ctx);
      }

      if (page_selector_sequence &&
          compile_compact_page_pointer_selector(stmt, ctx, page_selector_target)) {
         /* The compact selector installs only the proven page high byte. */
      }
      else {
         LValueRef stored_u8 = {0};
         bool consumed_shift_next = false;
         ASTNode *next_stmt = (i + 1 < node->count) ? node->children[i + 1] : NULL;
         if (((next_stmt && !strcmp(next_stmt->name, "return_stmt") &&
               (!next_stmt->count || is_empty(next_stmt->children[0]))) ||
              (ctx && node == ctx->statement_root && i + 1 == node->count)) &&
             compile_void_tail_call(stmt, ctx,
                node == ctx->statement_root && i + (next_stmt ? 2 : 1) == node->count)) {
            if (next_stmt) i++;
         }
         else if (next_stmt && compile_direct_u8_update_if_adjust(stmt, next_stmt, ctx)) {
            i++;
         }
         else if (next_stmt &&
             compile_direct_u8_assignment_for_stored_nz(stmt, next_stmt, ctx, &stored_u8) &&
             compile_direct_u8_if_from_stored_nz(next_stmt, ctx, &stored_u8)) {
            i++;
         }
         else if (compile_u8_shift_xor_carry_if(stmt, next_stmt, ctx, &stored_u8,
                                                &consumed_shift_next)) {
            /* The carry from LSR is the original bit-zero condition.  STA does
               not disturb its final N/Z result, so the immediately following
               truth test may consume those flags directly. */
            if (consumed_shift_next) {
               i++;
            }
             else if (next_stmt &&
                      compile_direct_u8_if_from_stored_nz(next_stmt, ctx, &stored_u8)) {
                i++;
             }
             else if (next_stmt &&
                      compile_masked_store_from_stored_u8(next_stmt, ctx, &stored_u8)) {
                i++;
             }
         }
         else if (!strcmp(stmt->name, "return_stmt")) {
            compile_return_stmt(stmt, ctx);
         }
         else if (!strcmp(stmt->name, "expr") || !strcmp(stmt->name, "assign_expr")) {
             if (!compile_discarded_u8_remainder(stmt, ctx) &&
                 !compile_discarded_u8_memory_shift(stmt, ctx) &&
                !compile_discarded_word_incdec(stmt, ctx) && !compile_direct_word_negate_store(stmt, ctx) && !compile_discarded_u16_shift(stmt, ctx) && !compile_discarded_integer_delta(stmt, ctx) && !compile_discarded_u16_delta(stmt, ctx) &&
                !compile_discarded_biased_byte_store(stmt, ctx)) compile_expr(stmt, ctx);
         }
         else if (!strcmp(stmt->name, "defdecl_stmt")) {
            ASTNode *list;
            if (stmt->count == 3) {
               error_user("[%s:%d.%d] function definition is not allowed inside a function body",
                          stmt->file, stmt->line, stmt->column);
            }
            list = stmt->children[0];
            for (int j = 0; j < list->count; j++) {
               compile_local_decl_item(list->children[j], ctx);
            }
         }
         else if (!strcmp(stmt->name, "if_stmt")) {
            compile_if_stmt(stmt, ctx);
         }
         else if (!strcmp(stmt->name, "while_stmt")) {
            compile_while_stmt(stmt, ctx);
         }
         else if (!strcmp(stmt->name, "for_stmt")) {
            compile_for_stmt(stmt, ctx);
         }
         else if (!strcmp(stmt->name, "break_stmt")) {
            compile_break_stmt(stmt, ctx);
         }
         else if (!strcmp(stmt->name, "continue_stmt")) {
            compile_continue_stmt(stmt, ctx);
         }
         else if (!strcmp(stmt->name, "do_stmt")) {
            compile_do_stmt(stmt, ctx);
         }
         else if (!strcmp(stmt->name, "label_stmt")) {
            compile_label_stmt(stmt, ctx);
         }
         else if (!strcmp(stmt->name, "goto_stmt")) {
            compile_goto_stmt(stmt, ctx);
         }
         else if (!strcmp(stmt->name, "switch_stmt")) {
            compile_switch_stmt(stmt, ctx);
         }
         else if (!strcmp(stmt->name, "asm_stmt")) {
            compile_asm_stmt(stmt, ctx);
         }
         else if (!strcmp(stmt->name, "statement_list")) {
            compile_statement_list(stmt, ctx);
         }
         else {
             if (!compile_discarded_u8_remainder(stmt, ctx) &&
                 !compile_discarded_u8_memory_shift(stmt, ctx) &&
                !compile_discarded_word_incdec(stmt, ctx) && !compile_direct_word_negate_store(stmt, ctx) && !compile_discarded_u16_shift(stmt, ctx) && !compile_discarded_integer_delta(stmt, ctx) && !compile_discarded_u16_delta(stmt, ctx) &&
                !compile_discarded_biased_byte_store(stmt, ctx)) compile_expr(stmt, ctx);
         }
      }

      if (page_selector_sequence && ctx) {
         ctx->suppress_page_pointer_low_name = NULL;
         ctx->pointer_low_range_name = page_selector_target;
         ctx->pointer_low_range_min = 0;
         ctx->pointer_low_range_max = 0;
         ctx->pointer_low_range_known = true;
      }
   }
}

//! @brief Lower statement list from AST/semantic state into generated assembly or linker-visible metadata.
void compile_statement_list(ASTNode *node, Context *ctx) {
   compile_statement_list_range(node, ctx, 0);
}
