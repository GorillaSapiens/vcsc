//! @file compiler/compile_expr_ops.c
//! @brief Implements operator lowering helpers for the VCSC compiler.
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
#include "compile.h"
#include "compile_call.h"
#include "compile_expr.h"
#include "compile_expr_flow.h"
#include "compile_expr_info.h"
#include "compile_function.h"
#include "compile_init.h"
#include "compile_internal.h"
#include "compile_lvalue.h"
#include "compile_function_registry.h"
#include "compile_support.h"
#include "compile_type.h"
#include "emit.h"
#include "integer.h"
#include "memname.h"
#include "messages.h"
#include "pair.h"
#include "set.h"
#include "typename.h"
#include "xray.h"
#include "lextern.h"

#include "compile_expr_ops.h"
#include "compile_expr_slot.h"

static int expr_byte_index(const ASTNode *type, int size, int i);


typedef enum CommonLValuePairResult {
   COMMON_LVALUE_PAIR_NOT_APPLICABLE = 0,
   COMMON_LVALUE_PAIR_OK = 1,
   COMMON_LVALUE_PAIR_ERROR = -1
} CommonLValuePairResult;

//! @brief Compare expression structure while ignoring source positions and pass flags.
static bool expression_tree_equal(const ASTNode *lhs, const ASTNode *rhs) {
   if (lhs == rhs) {
      return true;
   }
   if (!lhs || !rhs || lhs->kind != rhs->kind || lhs->count != rhs->count ||
       strcmp(lhs->name ? lhs->name : "", rhs->name ? rhs->name : "")) {
      return false;
   }
   if (lhs->kind == AST_IDENTIFIER || lhs->kind == AST_TYPENAME ||
       lhs->kind == AST_INTEGER || lhs->kind == AST_STRING || lhs->kind == AST_ASM) {
      if (strcmp(lhs->strval ? lhs->strval : "", rhs->strval ? rhs->strval : "")) {
         return false;
      }
   }
   for (int i = 0; i < lhs->count; i++) {
      if (!expression_tree_equal(lhs->children[i], rhs->children[i])) {
         return false;
      }
   }
   return true;
}

//! @brief Return whether an exact lvalue load can be written to a binary work slot.
static bool common_lvalue_slot_compatible(const LValueRef *lv, const ContextEntry *slot) {
   if (!lv || !slot || lv->size != slot->size || lv->size <= 0) {
      return false;
   }
   return same_named_value_type(lv->type, lv->declarator, slot->type, slot->declarator);
}

//! @brief Copy one ptr0-relative object into an scratch-relative work slot.
static void emit_copy_ptr0_relative_to_slot(int ptr_offset, const ContextEntry *slot) {
   for (int i = 0; i < slot->size; i++) {
      emit(&es_code, "    ldy #%d\n", ptr_offset + i);
      emit(&es_code, "    lda (ptr0),y\n");
      emit_store_a_to_expr_address(compiler_scratch_active_symbol(), slot->offset + i);
   }
}

//! @brief Load two fields sharing one runtime-indexed aggregate address with one ptr0 calculation.
//!
//! This is deliberately narrow: both operands must be direct fields of the same
//! dynamic array element, with structurally identical index expressions and no
//! pointer dereference, bitfield, conversion, or absolute-binding semantics.  Those
//! restrictions make reusing ptr0 side-effect-free and mechanically safe.
static CommonLValuePairResult compile_common_indexed_lvalue_pair(Context *ctx,
                                                                 ASTNode *lhs_expr,
                                                                 ASTNode *rhs_expr,
                                                                 ContextEntry *lhs_slot,
                                                                 ContextEntry *rhs_slot) {
   LValueRef lhs;
   LValueRef rhs;
   const ASTNode *lhs_prefix;
   const ASTNode *rhs_prefix;
   const LValueRef *anchor;
   int lhs_relative;
   int rhs_relative;

   lhs_expr = (ASTNode *) unwrap_expr_node(lhs_expr);
   rhs_expr = (ASTNode *) unwrap_expr_node(rhs_expr);
   if (!lhs_expr || !rhs_expr || strcmp(lhs_expr->name, "lvalue") ||
       strcmp(rhs_expr->name, "lvalue") ||
       !resolve_lvalue(ctx, lhs_expr, &lhs) || !resolve_lvalue(ctx, rhs_expr, &rhs)) {
      return COMMON_LVALUE_PAIR_NOT_APPLICABLE;
   }
   if (!lhs.needs_runtime_address || !rhs.needs_runtime_address ||
       lhs.indirect || rhs.indirect || lhs.is_ref || rhs.is_ref ||
       lhs.is_absolute_ref || rhs.is_absolute_ref || lhs.is_bitfield || rhs.is_bitfield ||
       !lhs.name || !rhs.name || strcmp(lhs.name, rhs.name) ||
       lhs.base_offset != rhs.base_offset || lhs.ptr_adjust != rhs.ptr_adjust ||
       lhs.deref_depth != rhs.deref_depth ||
       lhs.is_static != rhs.is_static || lhs.is_zeropage != rhs.is_zeropage ||
       lhs.is_global != rhs.is_global ||
       !same_named_value_type(lhs.base_type, lhs.base_declarator,
                              rhs.base_type, rhs.base_declarator) ||
       !common_lvalue_slot_compatible(&lhs, lhs_slot) ||
       !common_lvalue_slot_compatible(&rhs, rhs_slot)) {
      return COMMON_LVALUE_PAIR_NOT_APPLICABLE;
   }
   if (!lhs.suffixes || !rhs.suffixes || strcmp(lhs.suffixes->name, ".") ||
       strcmp(rhs.suffixes->name, ".") || lhs.suffixes->count < 2 ||
       rhs.suffixes->count < 2) {
      return COMMON_LVALUE_PAIR_NOT_APPLICABLE;
   }
   lhs_prefix = lhs.suffixes->children[0];
   rhs_prefix = rhs.suffixes->children[0];
   if (!lhs_prefix || !rhs_prefix || is_empty(lhs_prefix) || is_empty(rhs_prefix) ||
       !expression_tree_equal(lhs_prefix, rhs_prefix)) {
      return COMMON_LVALUE_PAIR_NOT_APPLICABLE;
   }

   if (lhs.offset <= rhs.offset) {
      anchor = &lhs;
      lhs_relative = 0;
      rhs_relative = rhs.offset - lhs.offset;
   }
   else {
      anchor = &rhs;
      rhs_relative = 0;
      lhs_relative = lhs.offset - rhs.offset;
   }
   if (lhs_relative < 0 || rhs_relative < 0 ||
       lhs_relative + lhs.size > 256 || rhs_relative + rhs.size > 256) {
      return COMMON_LVALUE_PAIR_NOT_APPLICABLE;
   }
   if (!emit_prepare_lvalue_ptr(ctx, anchor, LVALUE_ACCESS_READ)) {
      return COMMON_LVALUE_PAIR_ERROR;
   }
   emit_copy_ptr0_relative_to_slot(lhs_relative, lhs_slot);
   emit_copy_ptr0_relative_to_slot(rhs_relative, rhs_slot);
   return COMMON_LVALUE_PAIR_OK;
}

typedef CompilerScratchLease ExprFixedScratch;

//! @brief Prepare one fixed-address expression working area without activating it.
static void expr_fixed_scratch_prepare(Context *ctx, int reserved,
                                       ExprFixedScratch *scratch) {
   compiler_scratch_acquire(ctx, reserved, scratch);
}

//! @brief Activate a prepared fixed-address expression working area.
static void expr_fixed_scratch_activate(Context *ctx, ExprFixedScratch *scratch) {
   compiler_scratch_activate(ctx, scratch);
}

//! @brief Begin and activate one fixed-address expression working area.
static void expr_fixed_scratch_begin(Context *ctx, int reserved,
                                     ExprFixedScratch *scratch) {
   expr_fixed_scratch_prepare(ctx, reserved, scratch);
   expr_fixed_scratch_activate(ctx, scratch);
}

//! @brief Deactivate the scratch lease live for result copy-out.
static void expr_fixed_scratch_deactivate(Context *ctx, ExprFixedScratch *scratch) {
   compiler_scratch_deactivate(ctx, scratch);
}

//! @brief Release one inactive expression scratch lease.
static void expr_fixed_scratch_finish(ExprFixedScratch *scratch) {
   compiler_scratch_release(scratch);
}

//! @brief Deactivate and release an expression scratch lease on an error path.
static void expr_fixed_scratch_abort(Context *ctx, ExprFixedScratch *scratch) {
   compiler_scratch_deactivate(ctx, scratch);
   compiler_scratch_release(scratch);
}

//! @brief Copy a converted fixed-scratch result into the caller destination.
static void emit_fixed_scratch_result(Context *ctx, const ExprFixedScratch *scratch,
                                      int src_offset, int src_size, const ASTNode *src_type,
                                      ContextEntry *dst) {
   char dst_symbol[256];
   if (!dst || dst->size <= 0) {
      return;
   }
   if ((dst->is_static || dst->is_zeropage || dst->is_global) &&
       entry_symbol_name(ctx, dst, dst_symbol, sizeof(dst_symbol))) {
      emit_copy_symbol_to_symbol_convert_offset(dst_symbol, 0, dst->size, dst->type,
                                                scratch->symbol, src_offset, src_size, src_type);
   }
   else {
      emit_copy_symbol_to_scratch_convert_offset(dst->offset, dst->size, dst->type,
                                            scratch->symbol, src_offset, src_size, src_type);
   }
}


//! @brief Parse incdec lvalue expr into the normalized representation used by compiler operator lowering.
bool classify_incdec_lvalue_expr(ASTNode *expr, bool *inc, bool *pre) {
   const char *op;

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "lvalue") || expr->count < 3 || !expr->children[2] || expr->children[2]->kind != AST_IDENTIFIER) {
      return false;
   }

   op = expr->children[2]->strval;
   if (!op) {
      return false;
   }

   if (!strcmp(op, "pre++")) {
      if (inc) *inc = true;
      if (pre) *pre = true;
      return true;
   }
   if (!strcmp(op, "post++")) {
      if (inc) *inc = true;
      if (pre) *pre = false;
      return true;
   }
   if (!strcmp(op, "pre--")) {
      if (inc) *inc = false;
      if (pre) *pre = true;
      return true;
   }
   if (!strcmp(op, "post--")) {
      if (inc) *inc = false;
      if (pre) *pre = false;
      return true;
   }
   return false;
}

//! @brief Create incdec delta bytes for compiler operator lowering.
static bool make_incdec_delta_bytes(const ASTNode *type, const ASTNode *declarator, int size, unsigned char *bytes) {
   int step = 1;
   char step_buf[64];

   if (!bytes || size <= 0) {
      return false;
   }

   memset(bytes, 0, (size_t) size);
   if (declarator && declarator_pointer_depth(declarator) > 0) {
      step = declarator_first_element_size(type, declarator);
      if (step <= 0) {
         step = 1;
      }
   }

   snprintf(step_buf, sizeof(step_buf), "%d", step);
   make_le_int(step_buf, bytes, size);
   return true;
}

//! @brief Emit copy scratch to scratch for compiler operator lowering diagnostics or output files.
void emit_copy_scratch_to_scratch(int dst_offset, int src_offset, int size) {
   bool dst_direct;
   bool src_direct;

   if (size <= 0 || dst_offset == src_offset) {
      return;
   }

   dst_direct = dst_offset >= 0;
   src_direct = src_offset >= 0;

   if (!src_direct) {
      emit_prepare_scratch_ptr(0, src_offset);
   }
   if (!dst_direct) {
      emit_prepare_scratch_ptr(1, dst_offset);
   }

   for (int i = 0; i < size; i++) {
      if (src_direct) emit_load_a_from_expr_address(compiler_scratch_active_symbol(), src_offset + i);
      else {
         emit(&es_code, "    ldy #%d\n", i);
         emit(&es_code, "    lda (ptr0),y\n");
      }
      if (dst_direct) emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst_offset + i);
      else {
         emit(&es_code, "    ldy #%d\n", i);
         emit(&es_code, "    sta (ptr1),y\n");
      }
   }
}

//! @brief Store one scratch byte or zero into another scratch byte.
static void emit_bcd_copy_or_zero_byte(int dst_offset, int src_offset, bool have_source) {
   if (have_source) {
      emit_load_a_from_expr_address(compiler_scratch_active_symbol(), src_offset);
   }
   else {
      emit(&es_code, "    lda #0\n");
   }
   emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst_offset);
}

//! @brief Shift packed BCD by a constant decimal power using only loads, shifts, and masks.
void emit_bcd_power_of_ten_scratch(const char *op, int dst_offset, int src_offset,
                                   int size, int decimal_digits) {
   int byte_digits;
   bool odd;
   char opcode;

   if (!op || size <= 0 || decimal_digits < 0) {
      return;
   }
   opcode = op[0];
   if (opcode != '*' && opcode != '/' && opcode != '%') {
      return;
   }

   byte_digits = decimal_digits / 2;
   odd = (decimal_digits & 1) != 0;

   if (opcode == '%') {
      for (int i = 0; i < size; i++) {
         if (i < byte_digits) {
            emit_bcd_copy_or_zero_byte(dst_offset + i, src_offset + i, true);
         }
         else if (odd && i == byte_digits && i < size) {
            emit_load_a_from_expr_address(compiler_scratch_active_symbol(), src_offset + i);
            emit(&es_code, "    and #$0f\n");
            emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst_offset + i);
         }
         else {
            emit_bcd_copy_or_zero_byte(dst_offset + i, 0, false);
         }
      }
      return;
   }

   if (!odd) {
      for (int i = 0; i < size; i++) {
         int source_index = opcode == '*' ? i - byte_digits : i + byte_digits;
         bool have_source = source_index >= 0 && source_index < size;
         emit_bcd_copy_or_zero_byte(dst_offset + i,
                                    src_offset + (have_source ? source_index : 0),
                                    have_source);
      }
      return;
   }

   for (int i = 0; i < size; i++) {
      int low_source;
      int high_source;
      bool have_low;
      bool have_high;

      if (opcode == '*') {
         low_source = i - byte_digits - 1;
         high_source = i - byte_digits;
      }
      else {
         low_source = i + byte_digits;
         high_source = i + byte_digits + 1;
      }
      have_low = low_source >= 0 && low_source < size;
      have_high = high_source >= 0 && high_source < size;

      if (have_low) {
         emit_load_a_from_expr_address(compiler_scratch_active_symbol(), src_offset + low_source);
         emit(&es_code, "    lsr\n");
         emit(&es_code, "    lsr\n");
         emit(&es_code, "    lsr\n");
         emit(&es_code, "    lsr\n");
      }
      else {
         emit(&es_code, "    lda #0\n");
      }
      emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst_offset + i);

      if (have_high) {
         emit_load_a_from_expr_address(compiler_scratch_active_symbol(), src_offset + high_source);
         emit(&es_code, "    and #$0f\n");
         emit(&es_code, "    asl\n");
         emit(&es_code, "    asl\n");
         emit(&es_code, "    asl\n");
         emit(&es_code, "    asl\n");
         emit_fixed_address_op("ora", compiler_scratch_active_symbol(), dst_offset + i);
         emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst_offset + i);
      }
   }
}

//! @brief Copy one contiguous packed-BCD digit window to a new position.
static void emit_bcd_digit_window_scratch(int dst_offset, int src_offset, int size,
                                          int src_digit, int dst_digit,
                                          int digit_count) {
   int total_digits = size * 2;

   if (size <= 0) {
      return;
   }
   for (int byte = 0; byte < size; byte++) {
      int dst_low_digit = byte * 2;
      int dst_high_digit = dst_low_digit + 1;
      int src_low_digit = -1;
      int src_high_digit = -1;

      if (dst_low_digit >= dst_digit && dst_low_digit < dst_digit + digit_count) {
         src_low_digit = src_digit + (dst_low_digit - dst_digit);
      }
      if (dst_high_digit >= dst_digit && dst_high_digit < dst_digit + digit_count) {
         src_high_digit = src_digit + (dst_high_digit - dst_digit);
      }
      if (src_low_digit < 0 || src_low_digit >= total_digits) {
         src_low_digit = -1;
      }
      if (src_high_digit < 0 || src_high_digit >= total_digits) {
         src_high_digit = -1;
      }

      if (src_low_digit >= 0) {
         emit_load_a_from_expr_address(compiler_scratch_active_symbol(), src_offset + src_low_digit / 2);
         if (src_low_digit & 1) {
            emit(&es_code, "    lsr\n");
            emit(&es_code, "    lsr\n");
            emit(&es_code, "    lsr\n");
            emit(&es_code, "    lsr\n");
         }
         else {
            emit(&es_code, "    and #$0f\n");
         }
      }
      else {
         emit(&es_code, "    lda #0\n");
      }
      emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst_offset + byte);

      if (src_high_digit >= 0) {
         emit_load_a_from_expr_address(compiler_scratch_active_symbol(), src_offset + src_high_digit / 2);
         if (src_high_digit & 1) {
            emit(&es_code, "    and #$f0\n");
         }
         else {
            emit(&es_code, "    and #$0f\n");
            emit(&es_code, "    asl\n");
            emit(&es_code, "    asl\n");
            emit(&es_code, "    asl\n");
            emit(&es_code, "    asl\n");
         }
         emit_fixed_address_op("ora", compiler_scratch_active_symbol(), dst_offset + byte);
         emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst_offset + byte);
      }
   }
}

//! @brief Lower packed-BCD remainder by two or five from the lowest decimal digit.
void emit_bcd_small_remainder_scratch(int dst_offset, int src_offset,
                                      int size, int divisor) {
   const char *done_label = NULL;

   if (size <= 0 || (divisor != 2 && divisor != 5)) {
      return;
   }
   emit_load_a_from_expr_address(compiler_scratch_active_symbol(), src_offset);
   emit(&es_code, "    and #$0f\n");
   if (divisor == 2) {
      emit(&es_code, "    and #$01\n");
   }
   else {
      done_label = next_label("bcd_mod5_done");
      emit(&es_code, "    cmp #5\n");
      emit(&es_code, "    bcc %s\n", done_label);
      emit(&es_code, "    sbc #5\n");
      emit(&es_code, "%s:\n", done_label);
   }
   emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst_offset);
   for (int i = 1; i < size; i++) {
      emit_bcd_copy_or_zero_byte(dst_offset + i, 0, false);
   }
   free((void *) done_label);
}

typedef struct BcdDigitTransform {
   const ASTNode *value_expr;
   const ASTNode *type;
   int size;
   int src_digit;
   int dst_digit;
   int digit_count;
   int operation_count;
   bool truncation_subtract;
} BcdDigitTransform;

//! @brief Initialize a packed-BCD transform from an arbitrary value expression.
static bool init_bcd_digit_transform(const ASTNode *expr, Context *ctx,
                                     BcdDigitTransform *out) {
   const ASTNode *type;
   const ASTNode *decl;
   int size;

   expr = unwrap_expr_node(expr);
   type = expr_value_type((ASTNode *) expr, ctx);
   decl = expr_value_declarator((ASTNode *) expr, ctx);
   size = type ? type_size_from_node(type) : 0;
   if (!expr || !type_is_bcd_integer(type) || size <= 0 ||
       (decl && !declarator_is_plain_value(decl))) {
      return false;
   }
   *out = (BcdDigitTransform){
      .value_expr = expr,
      .type = type,
      .size = size,
      .src_digit = 0,
      .dst_digit = 0,
      .digit_count = size * 2,
      .operation_count = 0,
      .truncation_subtract = false
   };
   return true;
}

//! @brief Apply one decimal-power operation to a packed-BCD digit transform.
static void apply_bcd_digit_transform(BcdDigitTransform *transform,
                                      char opcode, int decimal_digits) {
   int total_digits = transform->size * 2;

   if (decimal_digits < 0) {
      transform->digit_count = 0;
      return;
   }
   if (opcode == '*') {
      transform->dst_digit += decimal_digits;
      if (transform->dst_digit >= total_digits) {
         transform->digit_count = 0;
      }
      else if (transform->digit_count > total_digits - transform->dst_digit) {
         transform->digit_count = total_digits - transform->dst_digit;
      }
   }
   else if (opcode == '/') {
      if (decimal_digits <= transform->dst_digit) {
         transform->dst_digit -= decimal_digits;
      }
      else {
         int removed = decimal_digits - transform->dst_digit;
         transform->src_digit += removed;
         transform->digit_count -= removed;
         transform->dst_digit = 0;
      }
      if (transform->digit_count < 0 || transform->src_digit >= total_digits) {
         transform->digit_count = 0;
      }
      else if (transform->digit_count > total_digits - transform->src_digit) {
         transform->digit_count = total_digits - transform->src_digit;
      }
   }
   else if (opcode == '%') {
      if (transform->dst_digit >= decimal_digits) {
         transform->digit_count = 0;
      }
      else if (transform->digit_count > decimal_digits - transform->dst_digit) {
         transform->digit_count = decimal_digits - transform->dst_digit;
      }
   }
   transform->operation_count++;
}

//! @brief Recursively classify a chain of packed-BCD decimal digit operations.
static bool classify_bcd_digit_transform_chain(const ASTNode *expr, Context *ctx,
                                               BcdDigitTransform *out,
                                               bool allow_plain_value) {
   const ASTNode *value_expr = NULL;
   int decimal_digits;

   expr = unwrap_expr_node(expr);
   if (!expr) {
      return false;
   }
   if (classify_bcd_power_of_ten_binary_expr(expr, ctx, &value_expr,
                                             &decimal_digits)) {
      if (!classify_bcd_digit_transform_chain(value_expr, ctx, out, true)) {
         return false;
      }
      apply_bcd_digit_transform(out, expr->name[0], decimal_digits);
      return true;
   }
   if (!strcmp(expr->name, "-") && expr->count == 2) {
      const ASTNode *rhs = unwrap_expr_node(expr->children[1]);
      const ASTNode *rhs_value = NULL;
      LValueRef lhs_lvalue;
      if (rhs && !strcmp(rhs->name, "%") &&
          classify_bcd_power_of_ten_binary_expr(rhs, ctx, &rhs_value,
                                                &decimal_digits) &&
          expression_tree_equal(unwrap_expr_node(expr->children[0]), rhs_value) &&
          expr_bare_identifier_name(expr->children[0]) &&
          resolve_lvalue(ctx, expr->children[0], &lhs_lvalue) &&
          !lhs_lvalue.is_absolute_ref && !lhs_lvalue.indirect &&
          !lhs_lvalue.needs_runtime_address &&
          init_bcd_digit_transform(expr->children[0], ctx, out)) {
         int total_digits = out->size * 2;
         if (decimal_digits >= total_digits) {
            out->digit_count = 0;
         }
         else {
            out->src_digit = decimal_digits;
            out->dst_digit = decimal_digits;
            out->digit_count = total_digits - decimal_digits;
         }
         out->operation_count = 1;
         out->truncation_subtract = true;
         return true;
      }
   }
   return allow_plain_value && init_bcd_digit_transform(expr, ctx, out);
}

//! @brief Classify only profitable multi-operation or truncation packed-BCD transforms.
static bool classify_fused_bcd_digit_transform(const ASTNode *expr, Context *ctx,
                                               BcdDigitTransform *out) {
   if (!classify_bcd_digit_transform_chain(expr, ctx, out, false)) {
      return false;
   }
   return out->operation_count >= 2 || out->truncation_subtract;
}

//! @brief Handle expr byte index logic for compiler operator lowering.
static int expr_byte_index(const ASTNode *type, int size, int i) {
   (void) type;
   (void) size;
   return i;
}

//! @brief Emit add immediate to scratch for compiler operator lowering diagnostics or output files.
void emit_add_immediate_to_scratch(const ASTNode *type, int offset, const unsigned char *bytes, int size) {
   bool direct = offset >= 0;
   bool bcd = type_is_bcd_integer(type);

   if (!direct) {
      emit_prepare_scratch_ptr(0, offset);
   }

   if (bcd) {
      emit(&es_code, "    sed\n");
   }
   emit(&es_code, "    clc\n");
   for (int i = 0; i < size; i++) {
      int j = expr_byte_index(type, size, i);
      if (direct) emit_load_a_from_expr_address(compiler_scratch_active_symbol(), offset + j);
      else {
         emit(&es_code, "    ldy #%d\n", j);
         emit(&es_code, "    lda (ptr0),y\n");
      }
      emit(&es_code, "    adc #$%02x\n", bytes[j]);
      if (direct) emit_store_a_to_expr_address(compiler_scratch_active_symbol(), offset + j);
      else emit(&es_code, "    sta (ptr0),y\n");
   }
   if (bcd) {
      emit(&es_code, "    cld\n");
   }
}

//! @brief Extract emit sub immediate from scratch for compiler operator lowering.
static void emit_sub_immediate_from_scratch(const ASTNode *type, int offset, const unsigned char *bytes, int size) {
   bool direct = offset >= 0;
   bool bcd = type_is_bcd_integer(type);

   if (!direct) {
      emit_prepare_scratch_ptr(0, offset);
   }

   if (bcd) {
      emit(&es_code, "    sed\n");
   }
   emit(&es_code, "    sec\n");
   for (int i = 0; i < size; i++) {
      int j = expr_byte_index(type, size, i);
      if (direct) emit_load_a_from_expr_address(compiler_scratch_active_symbol(), offset + j);
      else {
         emit(&es_code, "    ldy #%d\n", j);
         emit(&es_code, "    lda (ptr0),y\n");
      }
      emit(&es_code, "    sbc #$%02x\n", bytes[j]);
      if (direct) emit_store_a_to_expr_address(compiler_scratch_active_symbol(), offset + j);
      else emit(&es_code, "    sta (ptr0),y\n");
   }
   if (bcd) {
      emit(&es_code, "    cld\n");
   }
}

//! @brief Emit add scratch to scratch for compiler operator lowering diagnostics or output files.
void emit_add_scratch_to_scratch(const ASTNode *type, int dst_offset, int src_offset, int size) {
   bool dst_direct = dst_offset >= 0;
   bool src_direct = src_offset >= 0;
   bool bcd = type_is_bcd_integer(type);


   if (!dst_direct) {
      emit_prepare_scratch_ptr(0, dst_offset);
   }
   if (!src_direct) {
      emit_prepare_scratch_ptr(1, src_offset);
   }

   if (bcd) {
      emit(&es_code, "    sed\n");
   }
   emit(&es_code, "    clc\n");
   for (int i = 0; i < size; i++) {
      int j = expr_byte_index(type, size, i);
      if (dst_direct) emit_load_a_from_expr_address(compiler_scratch_active_symbol(), dst_offset + j);
      else {
         emit(&es_code, "    ldy #%d\n", j);
         emit(&es_code, "    lda (ptr0),y\n");
      }
      if (src_direct) emit_fixed_address_op("adc", compiler_scratch_active_symbol(), src_offset + j);
      else {
         emit(&es_code, "    ldy #%d\n", j);
         emit(&es_code, "    adc (ptr1),y\n");
      }
      if (dst_direct) emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst_offset + j);
      else {
         emit(&es_code, "    ldy #%d\n", j);
         emit(&es_code, "    sta (ptr0),y\n");
      }
   }
   if (bcd) {
      emit(&es_code, "    cld\n");
   }
}

//! @brief Extract emit sub scratch from scratch for compiler operator lowering.
void emit_sub_scratch_from_scratch(const ASTNode *type, int dst_offset, int src_offset, int size) {
   bool dst_direct = dst_offset >= 0;
   bool src_direct = src_offset >= 0;
   bool bcd = type_is_bcd_integer(type);


   if (!dst_direct) {
      emit_prepare_scratch_ptr(0, dst_offset);
   }
   if (!src_direct) {
      emit_prepare_scratch_ptr(1, src_offset);
   }

   if (bcd) {
      emit(&es_code, "    sed\n");
   }
   emit(&es_code, "    sec\n");
   for (int i = 0; i < size; i++) {
      int j = expr_byte_index(type, size, i);
      if (dst_direct) emit_load_a_from_expr_address(compiler_scratch_active_symbol(), dst_offset + j);
      else {
         emit(&es_code, "    ldy #%d\n", j);
         emit(&es_code, "    lda (ptr0),y\n");
      }
      if (src_direct) emit_fixed_address_op("sbc", compiler_scratch_active_symbol(), src_offset + j);
      else {
         emit(&es_code, "    ldy #%d\n", j);
         emit(&es_code, "    sbc (ptr1),y\n");
      }
      if (dst_direct) emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst_offset + j);
      else {
         emit(&es_code, "    ldy #%d\n", j);
         emit(&es_code, "    sta (ptr0),y\n");
      }
   }
   if (bcd) {
      emit(&es_code, "    cld\n");
   }
}

//! @brief Lower expr operator to slot from AST/semantic state into generated assembly or linker-visible metadata.
bool compile_expr_operator_to_slot(ASTNode *expr, Context *ctx, ContextEntry *dst) {
   if (!strcmp(expr->name, "lvalue") && expr->count > 0 && expr->count >= 3 && expr->children[2] &&
       expr->children[2]->kind == AST_IDENTIFIER &&
       (!strcmp(expr->children[2]->strval, "pre++") || !strcmp(expr->children[2]->strval, "post++") ||
        !strcmp(expr->children[2]->strval, "pre--") || !strcmp(expr->children[2]->strval, "post--"))) {
      LValueRef lv;
      bool inc;
      bool pre;
      if (!resolve_lvalue(ctx, expr, &lv)) {
         return false;
      }
      require_lvalue_readable(&lv);
      require_lvalue_writable(&lv);
      emit_lvalue_semantic_use(ctx, &lv, "read");
      emit_lvalue_semantic_use(ctx, &lv, "write");
      if (lv.is_absolute_ref) {
         if (!lv.read_expr) {
            error_user("[%s:%d.%d] absolute external binding '%s' is write-only", expr->file, expr->line, expr->column, lv.name ? lv.name : "<unnamed>");
         }
         if (!lv.write_expr) {
            error_user("[%s:%d.%d] absolute external binding '%s' is read-only", expr->file, expr->line, expr->column, lv.name ? lv.name : "<unnamed>");
         }
      }
      classify_incdec_lvalue_expr(expr, &inc, &pre);
      {
         int tmp_size;
         unsigned char *one;
         ExprFixedScratch scratch;
         tmp_size = lv.size > 0 ? lv.size : dst->size;
         /* A runtime-indexed pointer field must evaluate its address once too:
            otherwise the read and write can repeat an index's ++/-- effects. */
         bool save_address = lv.pointer_expr || (lv.is_address_view && lv.needs_runtime_address) ||
            (declarator_pointer_depth(lv.declarator) > 0 && lv.needs_runtime_address &&
             !lv.is_absolute_ref && !lv.is_swapram);
         expr_fixed_scratch_prepare(ctx, tmp_size + (save_address ? get_size("*") : 0), &scratch);
         if (save_address && !emit_save_lvalue_address(ctx, &lv, scratch.symbol, tmp_size)) {
            expr_fixed_scratch_finish(&scratch);
            return false;
         }
         if (!emit_copy_lvalue_to_symbol(ctx, scratch.symbol, 0, &lv, tmp_size)) {
            expr_fixed_scratch_finish(&scratch);
            return false;
         }
         if (!pre) {
            emit_fixed_scratch_result(ctx, &scratch, 0, tmp_size, lv.type, dst);
         }
         one = (unsigned char *) calloc(tmp_size ? tmp_size : 1, sizeof(unsigned char));
         if (!one) {
            expr_fixed_scratch_finish(&scratch);
            return false;
         }
         if (!make_incdec_delta_bytes(lv.type, lv.declarator, tmp_size, one)) {
            free(one);
            expr_fixed_scratch_finish(&scratch);
            return false;
         }
         expr_fixed_scratch_activate(ctx, &scratch);
         if (inc) {
            emit_add_immediate_to_scratch(lv.type, 0, one, tmp_size);
         }
         else {
            emit_sub_immediate_from_scratch(lv.type, 0, one, tmp_size);
         }
         free(one);
         expr_fixed_scratch_deactivate(ctx, &scratch);
         if (!emit_copy_symbol_to_lvalue(ctx, &lv, scratch.symbol, 0, tmp_size)) {
            expr_fixed_scratch_finish(&scratch);
            return false;
         }
         if (pre) {
            emit_fixed_scratch_result(ctx, &scratch, 0, tmp_size, lv.type, dst);
         }
         expr_fixed_scratch_finish(&scratch);
         return true;
      }
   }

   require_no_mixed_signed_integer_binary_expr(expr, ctx);

   if (expr->count == 1 && !strcmp(expr->name, "+")) {
      return compile_expr_to_slot(expr->children[0], ctx, dst);
   }

   if (expr->count == 1 && !strcmp(expr->name, "!")) {
      const char *false_label = next_label("not_false");
      const char *end_label = next_label("not_end");
      unsigned char *zeroes = (unsigned char *) calloc(dst->size ? dst->size : 1, sizeof(unsigned char));
      unsigned char *ones = (unsigned char *) calloc(dst->size ? dst->size : 1, sizeof(unsigned char));
      bool ok = false;
      if (!false_label || !end_label || !zeroes || !ones) {
         free(zeroes);
         free(ones);
         free((void *) false_label);
         free((void *) end_label);
         return false;
      }
      ones[0] = 1;
      if (!compile_condition_branch_false(expr->children[0], ctx, false_label)) {
         goto unary_not_done;
      }
      emit_store_immediate_to_scratch(dst->offset, zeroes, dst->size);
      emit(&es_code, "    jmp %s\n", end_label);
      emit(&es_code, "%s:\n", false_label);
      emit_store_immediate_to_scratch(dst->offset, ones, dst->size);
      emit(&es_code, "%s:\n", end_label);
      ok = true;
unary_not_done:
      free(zeroes);
      free(ones);
      free((void *) false_label);
      free((void *) end_label);
      return ok;
   }

   if (expr->count == 1 && !strcmp(expr->name, "~")) {
      if (!compile_expr_to_slot(expr->children[0], ctx, dst)) {
         return false;
      }
      for (int i = 0; i < dst->size; i++) {
         emit_load_a_from_expr_address(compiler_scratch_active_symbol(), dst->offset + i);
         emit(&es_code, "    eor #$ff\n");
         emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst->offset + i);
      }
      return true;
   }

   if (expr->count == 1 && !strcmp(expr->name, "-")) {
      const ASTNode *neg_type = expr_value_type(expr, ctx);
      if (!compile_expr_to_slot(expr->children[0], ctx, dst)) {
         return false;
      }
      if (!neg_type) {
         neg_type = dst->type;
      }
      (void) neg_type;
      emit_fixed_twos_complement_scratch(dst->offset, dst->size);
      return true;
   }

   if (expr->count == 2 && (!strcmp(expr->name, "&&") || !strcmp(expr->name, "||"))) {
      const char *false_label = next_label(!strcmp(expr->name, "&&") ? "and_false" : "or_false");
      const char *end_label = next_label(!strcmp(expr->name, "&&") ? "and_end" : "or_end");
      unsigned char *zeroes;
      unsigned char *ones;

      if (!false_label || !end_label) {
         free((void *) false_label);
         free((void *) end_label);
         return false;
      }

      zeroes = (unsigned char *) calloc(dst->size ? dst->size : 1, sizeof(unsigned char));
      ones = (unsigned char *) calloc(dst->size ? dst->size : 1, sizeof(unsigned char));
      if (!zeroes || !ones) {
         free(zeroes);
         free(ones);
         free((void *) false_label);
         free((void *) end_label);
         return false;
      }
      ones[0] = 1;

      if (!strcmp(expr->name, "&&")) {
         if (!compile_condition_branch_false(expr->children[0], ctx, false_label) ||
             !compile_condition_branch_false(expr->children[1], ctx, false_label)) {
            free(zeroes);
            free(ones);
            free((void *) false_label);
            free((void *) end_label);
            return false;
         }
      }
      else {
         const char *rhs_label = next_label("or_rhs");
         if (!rhs_label) {
            free(zeroes);
            free(ones);
            free((void *) false_label);
            free((void *) end_label);
            return false;
         }
         if (!compile_condition_branch_false(expr->children[0], ctx, rhs_label)) {
            free(zeroes);
            free(ones);
            free((void *) rhs_label);
            free((void *) false_label);
            free((void *) end_label);
            return false;
         }
         emit_store_immediate_to_scratch(dst->offset, ones, dst->size);
         emit(&es_code, "    jmp %s\n", end_label);
         emit(&es_code, "%s:\n", rhs_label);
         if (!compile_condition_branch_false(expr->children[1], ctx, false_label)) {
            free(zeroes);
            free(ones);
            free((void *) rhs_label);
            free((void *) false_label);
            free((void *) end_label);
            return false;
         }
         free((void *) rhs_label);
         emit_store_immediate_to_scratch(dst->offset, ones, dst->size);
         emit(&es_code, "    jmp %s\n", end_label);
         emit(&es_code, "%s:\n", false_label);
         emit_store_immediate_to_scratch(dst->offset, zeroes, dst->size);
         emit(&es_code, "%s:\n", end_label);
         free(zeroes);
         free(ones);
         free((void *) false_label);
         free((void *) end_label);
         return true;
      }

      emit_store_immediate_to_scratch(dst->offset, ones, dst->size);
      emit(&es_code, "    jmp %s\n", end_label);
      emit(&es_code, "%s:\n", false_label);
      emit_store_immediate_to_scratch(dst->offset, zeroes, dst->size);
      emit(&es_code, "%s:\n", end_label);
      free(zeroes);
      free(ones);
      free((void *) false_label);
      free((void *) end_label);
      return true;
   }

   if (expr->count == 2 && (!strcmp(expr->name, "==") || !strcmp(expr->name, "!=") ||
                            !strcmp(expr->name, "<") || !strcmp(expr->name, ">") ||
                            !strcmp(expr->name, "<=") || !strcmp(expr->name, ">="))) {
      const char *false_label = next_label("cmp_false");
      const char *end_label = next_label("cmp_end");
      unsigned char *zeroes = (unsigned char *) calloc(dst->size ? dst->size : 1, sizeof(unsigned char));
      unsigned char *ones = (unsigned char *) calloc(dst->size ? dst->size : 1, sizeof(unsigned char));
      if (!false_label || !end_label || !zeroes || !ones) {
         free(zeroes);
         free(ones);
         free((void *) false_label);
         free((void *) end_label);
         return false;
      }
      ones[0] = 1;
      if (!compile_condition_branch_false(expr, ctx, false_label)) {
         free(zeroes);
         free(ones);
         free((void *) false_label);
         free((void *) end_label);
         return false;
      }
      emit_store_immediate_to_scratch(dst->offset, ones, dst->size);
      emit(&es_code, "    jmp %s\n", end_label);
      emit(&es_code, "%s:\n", false_label);
      emit_store_immediate_to_scratch(dst->offset, zeroes, dst->size);
      emit(&es_code, "%s:\n", end_label);
      free(zeroes);
      free(ones);
      free((void *) false_label);
      free((void *) end_label);
      return true;
   }

   {
      BcdDigitTransform transform;

      if (!strcmp(expr->name, "-") &&
          classify_fused_bcd_digit_transform(expr, ctx, &transform) &&
          transform.truncation_subtract) {
         int result_offset = transform.size;
         int out_offset = transform.size * 2;
         ContextEntry value_tmp;
         ExprFixedScratch scratch;

         if (!dst || dst->size <= 0) {
            return false;
         }
         value_tmp = (ContextEntry){
            .name = "$bcd_truncate_value",
            .type = transform.type,
            .declarator = NULL,
            .is_static = false,
            .is_zeropage = false,
            .is_global = false,
            .target_typed = true,
            .offset = 0,
            .size = transform.size
         };
         expr_fixed_scratch_begin(ctx, transform.size * 2 + dst->size, &scratch);
         if (!compile_expr_to_slot((ASTNode *) transform.value_expr, ctx, &value_tmp)) {
            expr_fixed_scratch_abort(ctx, &scratch);
            return false;
         }
         emit_bcd_digit_window_scratch(result_offset, 0, transform.size,
                                       transform.src_digit, transform.dst_digit,
                                       transform.digit_count);
         emit_copy_scratch_to_scratch_convert(out_offset, dst->size, dst->type,
                                              result_offset, transform.size,
                                              transform.type);
         expr_fixed_scratch_deactivate(ctx, &scratch);
         emit_fixed_scratch_result(ctx, &scratch, out_offset, dst->size,
                                   dst->type, dst);
         expr_fixed_scratch_finish(&scratch);
         return true;
      }
   }

   if (expr->count == 2 && (!strcmp(expr->name, "+") || !strcmp(expr->name, "-"))) {
      const ASTNode *rhs = unwrap_expr_node(expr->children[1]);
      const ASTNode *lhs_type = NULL;
      const ASTNode *lhs_decl = NULL;
      const ASTNode *rhs_type = NULL;
      const ASTNode *rhs_decl = NULL;
      const ASTNode *work_type = NULL;
      int work_size = expr_value_size(expr, ctx);
      int pointer_scale = 1;

      if (!dst || dst->size <= 0) {
         return false;
      }
      expr_match_signature(expr->children[0], ctx, &lhs_type, &lhs_decl);
      expr_match_signature(expr->children[1], ctx, &rhs_type, &rhs_decl);

      bool scaled_pointer_arith = lhs_decl && declarator_pointer_depth(lhs_decl) > 0;
      work_type = expr_value_type(expr, ctx);

      if (scaled_pointer_arith) {
         work_size = declarator_storage_size(lhs_type, lhs_decl);
         if (work_size <= 0) {
            work_size = dst->size;
         }
      }
      else if (!strcmp(expr->name, "+") && rhs_decl && declarator_pointer_depth(rhs_decl) > 0) {
      }
      if (work_size <= 0) {
         work_size = dst->size;
      }
      if (work_size <= 0) {
         work_size = 1;
      }
      if (!work_type) {
         work_type = scaled_pointer_arith ? lhs_type : dst->type;
      }
      if (scaled_pointer_arith) {
         pointer_scale = declarator_first_element_size(lhs_type, lhs_decl);
         if (pointer_scale <= 0) {
            pointer_scale = 1;
         }
      }

      if (!strcmp(expr->name, "-") && lhs_decl && declarator_pointer_depth(lhs_decl) > 0 && rhs_decl && declarator_pointer_depth(rhs_decl) > 0) {
         const ASTNode *pointer_type = required_typename_node("*");
         const ASTNode *difference_type = pointer_difference_type(expr);
         int ptr_size = declarator_storage_size(lhs_type, lhs_decl);
         int elem_size = pointer_scale > 0 ? pointer_scale : 1;
         bool divide_by_element_size = elem_size != 1;
         int work_total = ptr_size * 4 + (divide_by_element_size ? 1 : 0);
         int remainder_offset = ptr_size * 3;
         int sign_offset = ptr_size * 4;
         int out_offset = work_total;
         int result_offset = 0;
         ExprFixedScratch scratch;
         ContextEntry lhs_tmp = { .name = "$lhs", .type = lhs_type, .declarator = lhs_decl, .is_static = false, .is_zeropage = false, .is_global = false, .offset = 0, .size = ptr_size };
         ContextEntry rhs_tmp = { .name = "$rhs", .type = rhs_type, .declarator = rhs_decl, .is_static = false, .is_zeropage = false, .is_global = false, .offset = ptr_size, .size = ptr_size };
         const char *absolute_done = NULL;
         const char *quotient_done = NULL;

         expr_fixed_scratch_begin(ctx, work_total + dst->size, &scratch);
         if (!compile_expr_to_slot(expr->children[0], ctx, &lhs_tmp) ||
             !compile_expr_to_slot((ASTNode *) rhs, ctx, &rhs_tmp)) {
            expr_fixed_scratch_abort(ctx, &scratch);
            return false;
         }
         emit_sub_scratch_from_scratch(pointer_type, 0, ptr_size, ptr_size);

         if (divide_by_element_size) {
            unsigned char *factor_bytes;
            char factor_buf[64];
            int sign_index = ptr_size - 1;

            absolute_done = next_label("ptrdiff_absolute_done");
            quotient_done = next_label("ptrdiff_quotient_done");
            if (!absolute_done || !quotient_done) {
               free((void *) absolute_done);
               free((void *) quotient_done);
               expr_fixed_scratch_abort(ctx, &scratch);
               return false;
            }

            emit(&es_code, "    lda #0\n");
            emit_store_a_to_expr_address(compiler_scratch_active_symbol(), sign_offset);
            emit_load_a_from_expr_address(compiler_scratch_active_symbol(), sign_index);
            emit(&es_code, "    bpl %s\n", absolute_done);
            emit(&es_code, "    lda #1\n");
            emit_store_a_to_expr_address(compiler_scratch_active_symbol(), sign_offset);
            emit_fixed_twos_complement_scratch(0, ptr_size);
            emit(&es_code, "%s:\n", absolute_done);

            factor_bytes = (unsigned char *) calloc(ptr_size ? ptr_size : 1, sizeof(unsigned char));
            if (!factor_bytes) {
               free((void *) absolute_done);
               free((void *) quotient_done);
               expr_fixed_scratch_abort(ctx, &scratch);
               return false;
            }
            snprintf(factor_buf, sizeof(factor_buf), "%d", elem_size);
            make_le_int(factor_buf, factor_bytes, ptr_size);
            emit_store_immediate_to_scratch(ptr_size, factor_bytes, ptr_size);
            free(factor_bytes);
            emit_prepare_scratch_ptr(0, 0);
            emit_prepare_scratch_ptr(1, ptr_size);
            emit_prepare_scratch_ptr(2, ptr_size * 2);
            (void) remainder_offset;
            remember_runtime_import(int_div_helper_name(difference_type));
            emit(&es_code, "    jsr _%s\n", int_div_helper_name(difference_type));

            emit_load_a_from_expr_address(compiler_scratch_active_symbol(), sign_offset);
            emit(&es_code, "    beq %s\n", quotient_done);
            emit_fixed_twos_complement_scratch(ptr_size * 2, ptr_size);
            emit(&es_code, "%s:\n", quotient_done);
            result_offset = ptr_size * 2;
         }

         emit_copy_scratch_to_scratch_convert(out_offset, dst->size, dst->type, result_offset, ptr_size, difference_type);
         expr_fixed_scratch_deactivate(ctx, &scratch);
         emit_fixed_scratch_result(ctx, &scratch, out_offset, dst->size, dst->type, dst);
         expr_fixed_scratch_finish(&scratch);
         free((void *) absolute_done);
         free((void *) quotient_done);
         return true;
      }

      {
         int lhs_offset = 0;
         int rhs_offset = work_size;
         int factor_offset = 0;
         int scaled_offset = 0;
         int value_offset = rhs_offset;
         int work_total = work_size * 2;
         int out_offset;
         const ASTNode *rhs_slot_type = scaled_pointer_arith ? (expr_is_literal_node(rhs) ? work_type : rhs_type) : work_type;
         ContextEntry lhs_tmp = { .name = "$lhs", .type = work_type, .declarator = lhs_decl, .is_static = false, .is_zeropage = false, .is_global = false, .target_typed = dst->target_typed, .offset = lhs_offset, .size = work_size };
         ContextEntry rhs_tmp = { .name = "$rhs", .type = rhs_slot_type ? rhs_slot_type : work_type, .declarator = NULL, .is_static = false, .is_zeropage = false, .is_global = false, .target_typed = dst->target_typed, .offset = rhs_offset, .size = work_size };
         ExprFixedScratch scratch;

         if (scaled_pointer_arith && pointer_scale != 1) {
            work_total += work_size * 2;
            factor_offset = rhs_offset + work_size;
            scaled_offset = factor_offset + work_size;
            value_offset = scaled_offset;
         }
         out_offset = work_total;
         expr_fixed_scratch_begin(ctx, work_total + dst->size, &scratch);

         {
            CommonLValuePairResult pair_result = compile_common_indexed_lvalue_pair(
               ctx, expr->children[0], (ASTNode *) rhs, &lhs_tmp, &rhs_tmp);
            if (pair_result == COMMON_LVALUE_PAIR_ERROR ||
                (pair_result == COMMON_LVALUE_PAIR_NOT_APPLICABLE &&
                 (!compile_expr_to_slot(expr->children[0], ctx, &lhs_tmp) ||
                  !compile_expr_to_slot((ASTNode *) rhs, ctx, &rhs_tmp)))) {
               expr_fixed_scratch_abort(ctx, &scratch);
               return false;
            }
         }

         if (scaled_pointer_arith && pointer_scale != 1) {
            unsigned char *factor_bytes = (unsigned char *) calloc(work_size ? work_size : 1, sizeof(unsigned char));
            char scaled_buf[64];
            const ASTNode *factor_type = rhs_slot_type ? rhs_slot_type : work_type;
            if (!factor_bytes) {
               expr_fixed_scratch_abort(ctx, &scratch);
               return false;
            }
            snprintf(scaled_buf, sizeof(scaled_buf), "%d", pointer_scale);
            make_le_int(scaled_buf, factor_bytes, work_size);
            emit_store_immediate_to_scratch(factor_offset, factor_bytes, work_size);
            free(factor_bytes);
            emit_runtime_binary_scratch(int_mul_helper_name(factor_type ? factor_type : work_type), scaled_offset, rhs_offset, factor_offset, work_size);
            value_offset = int_mul_result_offset(factor_type ? factor_type : work_type, scaled_offset, work_size);
         }

         if (!strcmp(expr->name, "+")) {
            emit_add_scratch_to_scratch(work_type, lhs_offset, value_offset, work_size);
         }
         else {
            emit_sub_scratch_from_scratch(work_type, lhs_offset, value_offset, work_size);
         }

         emit_copy_scratch_to_scratch_convert(out_offset, dst->size, dst->type, lhs_offset, work_size, work_type);
         expr_fixed_scratch_deactivate(ctx, &scratch);
         emit_fixed_scratch_result(ctx, &scratch, out_offset, dst->size, dst->type, dst);
         expr_fixed_scratch_finish(&scratch);
         return true;
      }
   }



   if (expr->count == 2 && (!strcmp(expr->name, "<<") || !strcmp(expr->name, ">>"))) {
      const char *op = expr->name;
      const ASTNode *rhs_type = expr_value_type(expr->children[1], ctx);
      const ASTNode *op_type = NULL;
      if (!dst || dst->size <= 0) {
         return false;
      }
      op_type = expr_value_type(expr, ctx);
      const ASTNode *rhs_slot_type = expr_is_literal_node(expr->children[1]) ? op_type : (rhs_type ? rhs_type : op_type);
      int lhs_size = op_type ? type_size_from_node(op_type) : 0;
      int rhs_size = rhs_slot_type ? type_size_from_node(rhs_slot_type) : 0;
      int work_total;
      int lhs_offset = 0;
      int rhs_offset;
      int aux_offset;
      int out_offset;
      ContextEntry lhs_tmp;
      ContextEntry rhs_tmp;
      const char *helper;
      ExprFixedScratch scratch;

      if (lhs_size <= 0) {
         lhs_size = expr_value_size(expr->children[0], ctx);
      }
      if (lhs_size <= 0) {
         lhs_size = expr_value_size(expr, ctx);
      }
      if (lhs_size <= 0) {
         lhs_size = dst->size > 0 ? dst->size : 1;
      }
      if (rhs_size <= 0) {
         rhs_size = expr_value_size(expr->children[1], ctx);
      }
      if (rhs_size <= 0) {
         rhs_size = 1;
      }

      diagnose_constant_shift_count(expr->children[1], lhs_size * 8);

      rhs_offset = lhs_size;
      aux_offset = rhs_offset + rhs_size;
      work_total = lhs_size + rhs_size + lhs_size;
      out_offset = work_total;
      lhs_tmp = (ContextEntry){ .name = "$lhs", .type = op_type, .declarator = NULL, .is_static = false, .is_zeropage = false, .is_global = false, .target_typed = dst->target_typed, .offset = lhs_offset, .size = lhs_size };
      rhs_tmp = (ContextEntry){ .name = "$rhs", .type = rhs_slot_type, .declarator = NULL, .is_static = false, .is_zeropage = false, .is_global = false, .target_typed = dst->target_typed, .offset = rhs_offset, .size = rhs_size };

      expr_fixed_scratch_begin(ctx, work_total + dst->size, &scratch);
      {
         CommonLValuePairResult pair_result = compile_common_indexed_lvalue_pair(
            ctx, expr->children[0], expr->children[1], &lhs_tmp, &rhs_tmp);
         if (pair_result == COMMON_LVALUE_PAIR_ERROR ||
             (pair_result == COMMON_LVALUE_PAIR_NOT_APPLICABLE &&
              (!compile_expr_to_slot(expr->children[0], ctx, &lhs_tmp) ||
               !compile_expr_to_slot(expr->children[1], ctx, &rhs_tmp)))) {
            expr_fixed_scratch_abort(ctx, &scratch);
            return false;
         }
      }

      helper = int_shift_helper_name(op_type, !strcmp(op, "<<"));
      emit_fixed_shift_scratch(helper, lhs_offset, aux_offset, rhs_offset, rhs_type, rhs_size, lhs_size);
      emit_copy_scratch_to_scratch_convert(out_offset, dst->size, dst->type, aux_offset, lhs_size, op_type);
      expr_fixed_scratch_deactivate(ctx, &scratch);
      emit_fixed_scratch_result(ctx, &scratch, out_offset, dst->size, dst->type, dst);
      expr_fixed_scratch_finish(&scratch);
      return true;
   }


   {
      const ASTNode *value_expr = NULL;
      bool copy_value = false;

      if (classify_trivial_integer_binary_expr(expr, ctx, &value_expr,
                                               &copy_value)) {
         const ASTNode *value_type = expr_value_type((ASTNode *) value_expr, ctx);
         int value_size = value_type ? type_size_from_node(value_type) : 0;
         int out_offset;
         ContextEntry value_tmp;
         ExprFixedScratch scratch;

         if (!dst || dst->size <= 0) {
            return false;
         }
         if (value_size <= 0) {
            value_size = expr_value_size((ASTNode *) value_expr, ctx);
         }
         if (value_size <= 0 || !value_type) {
            return false;
         }
         out_offset = value_size;
         value_tmp = (ContextEntry){
            .name = "$trivial_value",
            .type = value_type,
            .declarator = NULL,
            .is_static = false,
            .is_zeropage = false,
            .is_global = false,
            .target_typed = true,
            .offset = 0,
            .size = value_size
         };
         expr_fixed_scratch_begin(ctx, value_size + dst->size, &scratch);
         if (!compile_expr_to_slot((ASTNode *) value_expr, ctx, &value_tmp)) {
            expr_fixed_scratch_abort(ctx, &scratch);
            return false;
         }
         if (copy_value) {
            emit_copy_scratch_to_scratch_convert(out_offset, dst->size, dst->type,
                                                 0, value_size, value_type);
         }
         else {
            unsigned char *zeroes = (unsigned char *) calloc(dst->size, 1);
            if (!zeroes) {
               error_unreachable("out of memory");
            }
            emit_store_immediate_to_scratch(out_offset, zeroes, dst->size);
            free(zeroes);
         }
         expr_fixed_scratch_deactivate(ctx, &scratch);
         emit_fixed_scratch_result(ctx, &scratch, out_offset, dst->size,
                                   dst->type, dst);
         expr_fixed_scratch_finish(&scratch);
         return true;
      }
   }

   {
      BcdDigitTransform transform;

      if (classify_fused_bcd_digit_transform(expr, ctx, &transform)) {
         int result_offset = transform.size;
         int out_offset = transform.size * 2;
         ContextEntry value_tmp;
         ExprFixedScratch scratch;

         if (!dst || dst->size <= 0) {
            return false;
         }
         value_tmp = (ContextEntry){
            .name = "$bcd_window_value",
            .type = transform.type,
            .declarator = NULL,
            .is_static = false,
            .is_zeropage = false,
            .is_global = false,
            .target_typed = true,
            .offset = 0,
            .size = transform.size
         };
         expr_fixed_scratch_begin(ctx, transform.size * 2 + dst->size, &scratch);
         if (!compile_expr_to_slot((ASTNode *) transform.value_expr, ctx, &value_tmp)) {
            expr_fixed_scratch_abort(ctx, &scratch);
            return false;
         }
         emit_bcd_digit_window_scratch(result_offset, 0, transform.size,
                                       transform.src_digit, transform.dst_digit,
                                       transform.digit_count);
         emit_copy_scratch_to_scratch_convert(out_offset, dst->size, dst->type,
                                              result_offset, transform.size,
                                              transform.type);
         expr_fixed_scratch_deactivate(ctx, &scratch);
         emit_fixed_scratch_result(ctx, &scratch, out_offset, dst->size,
                                   dst->type, dst);
         expr_fixed_scratch_finish(&scratch);
         return true;
      }
   }

   {
      const ASTNode *bcd_value_expr = NULL;
      int divisor = 0;

      if (classify_bcd_small_remainder_binary_expr(expr, ctx, &bcd_value_expr,
                                                   &divisor)) {
         const ASTNode *op_type = expr_value_type((ASTNode *) bcd_value_expr, ctx);
         int op_size = op_type ? type_size_from_node(op_type) : 0;
         int result_offset;
         int out_offset;
         ContextEntry value_tmp;
         ExprFixedScratch scratch;

         if (!dst || dst->size <= 0 || op_size <= 0) {
            return false;
         }
         result_offset = op_size;
         out_offset = op_size * 2;
         value_tmp = (ContextEntry){
            .name = "$bcd_remainder_value",
            .type = op_type,
            .declarator = NULL,
            .is_static = false,
            .is_zeropage = false,
            .is_global = false,
            .target_typed = true,
            .offset = 0,
            .size = op_size
         };
         expr_fixed_scratch_begin(ctx, op_size * 2 + dst->size, &scratch);
         if (!compile_expr_to_slot((ASTNode *) bcd_value_expr, ctx, &value_tmp)) {
            expr_fixed_scratch_abort(ctx, &scratch);
            return false;
         }
         emit_bcd_small_remainder_scratch(result_offset, 0, op_size, divisor);
         emit_copy_scratch_to_scratch_convert(out_offset, dst->size, dst->type,
                                              result_offset, op_size, op_type);
         expr_fixed_scratch_deactivate(ctx, &scratch);
         emit_fixed_scratch_result(ctx, &scratch, out_offset, dst->size,
                                   dst->type, dst);
         expr_fixed_scratch_finish(&scratch);
         return true;
      }
   }

   {
      const ASTNode *bcd_value_expr = NULL;
      int power_a = 0;
      int power_b = 0;
      bool subtract = false;

      if (classify_bcd_cheap_constant_multiply_binary_expr(expr, ctx,
                                                           &bcd_value_expr,
                                                           &power_a, &power_b,
                                                           &subtract)) {
         const ASTNode *op_type = expr_value_type((ASTNode *) bcd_value_expr, ctx);
         int op_size = op_type ? type_size_from_node(op_type) : 0;
         int term_a_offset;
         int term_b_offset;
         int out_offset;
         ContextEntry value_tmp;
         ExprFixedScratch scratch;

         if (!dst || dst->size <= 0 || op_size <= 0) {
            return false;
         }
         term_a_offset = op_size;
         term_b_offset = op_size * 2;
         out_offset = op_size * 3;
         value_tmp = (ContextEntry){
            .name = "$bcd_multiplier_value",
            .type = op_type,
            .declarator = NULL,
            .is_static = false,
            .is_zeropage = false,
            .is_global = false,
            .target_typed = true,
            .offset = 0,
            .size = op_size
         };
         expr_fixed_scratch_begin(ctx, op_size * 3 + dst->size, &scratch);
         if (!compile_expr_to_slot((ASTNode *) bcd_value_expr, ctx, &value_tmp)) {
            expr_fixed_scratch_abort(ctx, &scratch);
            return false;
         }
         emit_bcd_power_of_ten_scratch("*", term_a_offset, 0, op_size, power_a);
         emit_bcd_power_of_ten_scratch("*", term_b_offset, 0, op_size, power_b);
         if (subtract) {
            emit_sub_scratch_from_scratch(op_type, term_a_offset,
                                          term_b_offset, op_size);
         }
         else {
            emit_add_scratch_to_scratch(op_type, term_a_offset,
                                        term_b_offset, op_size);
         }
         emit_copy_scratch_to_scratch_convert(out_offset, dst->size, dst->type,
                                              term_a_offset, op_size, op_type);
         expr_fixed_scratch_deactivate(ctx, &scratch);
         emit_fixed_scratch_result(ctx, &scratch, out_offset, dst->size,
                                   dst->type, dst);
         expr_fixed_scratch_finish(&scratch);
         return true;
      }
   }

   {
      const ASTNode *bcd_value_expr = NULL;
      int decimal_digits = 0;

      if (classify_bcd_power_of_ten_binary_expr(expr, ctx, &bcd_value_expr,
                                                &decimal_digits)) {
         const ASTNode *op_type = expr_value_type((ASTNode *) bcd_value_expr, ctx);
         int op_size = op_type ? type_size_from_node(op_type) : 0;
         int value_offset = 0;
         int result_offset;
         int out_offset;
         ContextEntry value_tmp;
         ExprFixedScratch scratch;

         if (!dst || dst->size <= 0) {
            return false;
         }
         if (op_size <= 0) {
            op_size = expr_value_size((ASTNode *) bcd_value_expr, ctx);
         }
         if (op_size <= 0) {
            op_size = dst->size;
         }
         if (op_size <= 0 || !op_type || !type_is_bcd_integer(op_type)) {
            return false;
         }

         result_offset = op_size;
         out_offset = op_size * 2;
         value_tmp = (ContextEntry){
            .name = "$bcd_value",
            .type = op_type,
            .declarator = NULL,
            .is_static = false,
            .is_zeropage = false,
            .is_global = false,
            .target_typed = true,
            .offset = value_offset,
            .size = op_size
         };

         expr_fixed_scratch_begin(ctx, op_size * 2 + dst->size, &scratch);
         if (!compile_expr_to_slot((ASTNode *) bcd_value_expr, ctx, &value_tmp)) {
            expr_fixed_scratch_abort(ctx, &scratch);
            return false;
         }
         emit_bcd_power_of_ten_scratch(expr->name, result_offset, value_offset,
                                       op_size, decimal_digits);
         emit_copy_scratch_to_scratch_convert(out_offset, dst->size, dst->type,
                                              result_offset, op_size, op_type);
         expr_fixed_scratch_deactivate(ctx, &scratch);
         emit_fixed_scratch_result(ctx, &scratch, out_offset, dst->size, dst->type, dst);
         expr_fixed_scratch_finish(&scratch);
         return true;
      }
   }


   if (expr->count == 2 && (!strcmp(expr->name, "&") || !strcmp(expr->name, "|") || !strcmp(expr->name, "^") ||
                            !strcmp(expr->name, "*") || !strcmp(expr->name, "/") || !strcmp(expr->name, "%"))) {
      const char *op = expr->name;
      const ASTNode *op_type = NULL;
      int op_size = expr_value_size(expr, ctx);
      int work_total;
      int lhs_offset = 0;
      int rhs_offset;
      int aux_offset;
      int out_offset;
      ContextEntry lhs_tmp;
      ContextEntry rhs_tmp;
      const char *helper = NULL;
      ExprFixedScratch scratch;

      if (!dst || dst->size <= 0) {
         return false;
      }
      op_type = expr_value_type(expr, ctx);
      if (op_size <= 0) {
         op_size = expr_value_size(expr->children[0], ctx);
      }
      if (op_size <= 0 && expr->count > 1) {
         op_size = expr_value_size(expr->children[1], ctx);
      }
      if (op_size <= 0) {
         op_size = dst->size > 0 ? dst->size : 1;
      }
      if (!op_type) {
         op_type = dst->type;
      }

      work_total = op_size * 2;
      if (!strcmp(op, "*")) {
         work_total += op_size;
      }
      else if (!strcmp(op, "/") || !strcmp(op, "%")) {
         work_total += op_size * 2;
      }
      rhs_offset = op_size;
      aux_offset = rhs_offset + op_size;
      out_offset = work_total;
      lhs_tmp = (ContextEntry){ .name = "$lhs", .type = op_type, .declarator = NULL, .is_static = false, .is_zeropage = false, .is_global = false, .target_typed = dst->target_typed, .offset = lhs_offset, .size = op_size };
      rhs_tmp = (ContextEntry){ .name = "$rhs", .type = op_type, .declarator = NULL, .is_static = false, .is_zeropage = false, .is_global = false, .target_typed = dst->target_typed, .offset = rhs_offset, .size = op_size };

      expr_fixed_scratch_begin(ctx, work_total + dst->size, &scratch);
      {
         CommonLValuePairResult pair_result = compile_common_indexed_lvalue_pair(
            ctx, expr->children[0], expr->children[1], &lhs_tmp, &rhs_tmp);
         if (pair_result == COMMON_LVALUE_PAIR_ERROR ||
             (pair_result == COMMON_LVALUE_PAIR_NOT_APPLICABLE &&
              (!compile_expr_to_slot(expr->children[0], ctx, &lhs_tmp) ||
               !compile_expr_to_slot(expr->children[1], ctx, &rhs_tmp)))) {
            expr_fixed_scratch_abort(ctx, &scratch);
            return false;
         }
      }

      if (!strcmp(op, "&")) helper = "and";
      else if (!strcmp(op, "|")) helper = "ora";
      else if (!strcmp(op, "^")) helper = "eor";

      if (helper) {
         emit_fixed_bitwise_scratch(helper, lhs_offset, lhs_offset, rhs_offset, op_size);
      }
      else if (!strcmp(op, "*")) {
         emit_runtime_binary_scratch(int_mul_helper_name(op_type), aux_offset, lhs_offset, rhs_offset, op_size);
         emit_copy_scratch_to_scratch(lhs_offset, int_mul_result_offset(op_type, aux_offset, op_size), op_size);
      }
      else if (!strcmp(op, "/") || !strcmp(op, "%")) {
         int rem_offset = aux_offset + op_size;
         diagnose_runtime_power_of_two_divisor(expr, expr->children[1], op);
         emit_prepare_scratch_ptr(0, lhs_offset);
         emit_prepare_scratch_ptr(1, rhs_offset);
         emit_prepare_scratch_ptr(2, aux_offset);
         (void) rem_offset;
         remember_runtime_import(int_div_helper_name(op_type));
         emit(&es_code, "    jsr _%s\n", int_div_helper_name(op_type));
         emit_copy_scratch_to_scratch(lhs_offset, !strcmp(op, "/") ? aux_offset : rem_offset, op_size);
      }

      emit_copy_scratch_to_scratch_convert(out_offset, dst->size, dst->type, lhs_offset, op_size, op_type);
      expr_fixed_scratch_deactivate(ctx, &scratch);
      emit_fixed_scratch_result(ctx, &scratch, out_offset, dst->size, dst->type, dst);
      expr_fixed_scratch_finish(&scratch);
      return true;
   }

   return false;
}
