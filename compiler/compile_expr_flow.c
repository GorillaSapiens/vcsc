//! @file compiler/compile_expr_flow.c
//! @brief Implements control-flow expression lowering for the VCSC compiler.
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
#include "compile_declarator.h"
#include "compile_expr.h"
#include "compile_expr_flow.h"
#include "compile_expr_info.h"
#include "compile_function.h"
#include "compile_init.h"
#include "compile_inline_specialize.h"
#include "compile_internal.h"
#include "compile_lvalue.h"
#include "compile_stmt.h"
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

static const ASTNode *expr_lvalue_base_identifier_node(ASTNode *expr);

typedef CompilerScratchLease FlowFixedScratch;

//! @brief Prepare one fixed-address flow-expression working area without activating it.
static void flow_fixed_scratch_prepare(Context *ctx, int reserved,
                                       FlowFixedScratch *scratch) {
   compiler_scratch_acquire(ctx, reserved, scratch);
}

//! @brief Activate a prepared fixed-address flow-expression working area.
static void flow_fixed_scratch_activate(Context *ctx, FlowFixedScratch *scratch) {
   compiler_scratch_activate(ctx, scratch);
}

//! @brief Deactivate the flow scratch lease live for copy-out.
static void flow_fixed_scratch_deactivate(Context *ctx, FlowFixedScratch *scratch) {
   compiler_scratch_deactivate(ctx, scratch);
}

//! @brief Release one inactive flow scratch lease.
static void flow_fixed_scratch_finish(FlowFixedScratch *scratch) {
   compiler_scratch_release(scratch);
}

//! @brief Deactivate and release a flow scratch lease on an error path.
static void flow_fixed_scratch_abort(Context *ctx, FlowFixedScratch *scratch) {
   compiler_scratch_deactivate(ctx, scratch);
   compiler_scratch_release(scratch);
}

//! @brief Evaluate an expression in fixed BSS scratch and restore the caller frame.
static bool compile_expr_to_fixed_scratch(ASTNode *expr, Context *ctx,
                                          const ASTNode *type,
                                          const ASTNode *declarator,
                                          int size,
                                          bool target_typed,
                                          PointerAccessQualifier pointer_access,
                                          char *symbol,
                                          size_t symbol_size,
                                          int *allocated_size,
                                          CompilerScratchLease *scratch_out) {
   bool ok;
   ContextEntry tmp;

   if (!expr || !symbol || symbol_size == 0 || size <= 0 || !scratch_out) {
      return false;
   }

   compiler_scratch_acquire(ctx, size, scratch_out);
   snprintf(symbol, symbol_size, "%s", scratch_out->symbol);
   memset(&tmp, 0, sizeof(tmp));
   tmp.name = "$fixedtmp";
   tmp.type = type;
   tmp.declarator = declarator;
   tmp.target_typed = target_typed;
   tmp.pointer_access = pointer_access;
   tmp.offset = 0;
   tmp.size = size;

   compiler_scratch_activate(ctx, scratch_out);
   ok = compile_expr_to_slot(expr, ctx, &tmp);
   compiler_scratch_deactivate(ctx, scratch_out);
   if (allocated_size) {
      *allocated_size = scratch_out->used;
   }
   if (!ok) {
      compiler_scratch_release(scratch_out);
   }
   return ok;
}

//! @brief Return lvalue base identifier node data used by compiler short-circuit/control-flow expression lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const ASTNode *lvalue_base_identifier_node(ASTNode *base) {
   if (!base) {
      return NULL;
   }
   if (!strcmp(base->name, "lvalue_base")) {
      if (base->count <= 0 || !base->children[0] || base->children[0]->kind != AST_IDENTIFIER) {
         return NULL;
      }
      return base->children[0];
   }
   if (!strcmp(base->name, "*") && base->count > 0) {
      return expr_lvalue_base_identifier_node(base->children[0]);
   }
   return NULL;
}

//! @brief Return expr lvalue base identifier node data used by compiler short-circuit/control-flow expression lowering; returned pointers alias existing storage unless explicitly allocated by the function name.
static const ASTNode *expr_lvalue_base_identifier_node(ASTNode *expr) {
   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr || is_empty(expr)) {
      return NULL;
   }
   if (expr->kind == AST_IDENTIFIER) {
      return expr;
   }
   if (strcmp(expr->name, "lvalue") || expr->count < 1) {
      return NULL;
   }
   return lvalue_base_identifier_node(expr->children[0]);
}

//! @brief Return whether declarator is not pointer in compiler short-circuit/control-flow expression lowering.
static bool declarator_is_not_pointer(const ASTNode *declarator) {
   return declarator_pointer_depth(declarator) == 0;
}

//! @brief Return whether type node is plain void in compiler short-circuit/control-flow expression lowering.
static bool type_node_is_plain_void(const ASTNode *type, const ASTNode *declarator) {
   const char *name = type_name_from_node(type);
   return name && !strcmp(name, "void") && declarator_is_not_pointer(declarator);
}

//! @brief Return whether expr is plain void cast in compiler short-circuit/control-flow expression lowering.
static bool expr_is_plain_void_cast(ASTNode *expr) {
   const ASTNode *target_type;
   const ASTNode *target_decl;

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "cast")) {
      return false;
   }
   target_type = cast_expr_target_type(expr);
   target_decl = cast_expr_target_declarator(expr);
   return type_node_is_plain_void(target_type, target_decl);
}

//! @brief Report unknown identifier node diagnostics with the location/context expected by compiler short-circuit/control-flow expression lowering callers.
static void error_unknown_identifier_node(const ASTNode *idnode, const ASTNode *fallback, const char *ident) {
   error_user("[%s:%d.%d] unknown identifier '%s'",
         idnode && idnode->file ? idnode->file : (fallback && fallback->file ? fallback->file : "<unknown>"),
         idnode ? idnode->line : (fallback ? fallback->line : 0),
         idnode ? idnode->column : (fallback ? fallback->column : 0),
         ident ? ident : "<unknown>");
}

//! @brief Return whether a pointer-targeted assignment must decay an array RHS to its address.
static bool assignment_requires_array_decay(Context *ctx, const ContextEntry *dst, ASTNode *rhs) {
   const ASTNode *src_decl;

   if (!dst || !dst->declarator || declarator_pointer_depth(dst->declarator) <= 0) {
      return false;
   }
   src_decl = expr_value_declarator(rhs, ctx);
   return src_decl && declarator_pointer_depth(src_decl) == 0 && declarator_array_count(src_decl) > 0;
}

//! @brief Report unresolved assignment target diagnostics with the location/context expected by compiler short-circuit/control-flow expression lowering callers.
static void error_unresolved_assignment_target(Context *ctx, ASTNode *target, ASTNode *fallback) {
   const ASTNode *idnode = expr_lvalue_base_identifier_node(target);
   const char *ident = idnode ? idnode->strval : NULL;

   if (ident && !ctx_lookup(ctx, ident) && !global_decl_lookup(ident)) {
      error_unknown_identifier_node(idnode, target, ident);
   }
   error_user("[%s:%d.%d] invalid assignment target",
         target && target->file ? target->file : (fallback && fallback->file ? fallback->file : "<unknown>"),
         target ? target->line : (fallback ? fallback->line : 0),
         target ? target->column : (fallback ? fallback->column : 0));
}


//! @brief Zero a frame-pointer initializer target before applying a braced initializer.
static void emit_zero_assignment_initializer_scratch_target(int offset, int size) {
   if (size <= 0) {
      return;
   }
   emit_fill_scratch_bytes(offset, 0, size, 0x00);
}

//! @brief Lower simple assignment from a braced initializer into an lvalue target.
static bool compile_braced_assignment_to_lvalue(ASTNode *node, Context *ctx, const LValueRef *lv,
                                                const ContextEntry *dst, ASTNode *rhs) {
   int size;

   if (!node || !ctx || !lv || !dst || !rhs) {
      return false;
   }

   size = dst->size;
   if (size <= 0) {
      size = declarator_storage_size(dst->type, dst->declarator);
   }
   if (size <= 0) {
      size = type_size_from_node(dst->type);
   }
   if (size <= 0) {
      error_user("[%s:%d.%d] invalid braced assignment target size", node->file, node->line, node->column);
      return false;
   }

   {
      int tmp_offset = 0;
      char sym[256];
      FlowFixedScratch scratch;
      bool dst_symbol = !lv->is_swapram && !lv->is_bitfield && !lv->indirect && !lv->needs_runtime_address &&
                        !lv->is_absolute_ref && (dst->is_static || dst->is_zeropage || dst->is_global) &&
                        entry_symbol_name(ctx, dst, sym, sizeof(sym));
      bool dst_direct_scratch = !lv->is_bitfield && !lv->indirect && !lv->needs_runtime_address &&
                           !lv->is_absolute_ref && !dst->is_static && !dst->is_zeropage && !dst->is_global;

      flow_fixed_scratch_prepare(ctx, size, &scratch);
      flow_fixed_scratch_activate(ctx, &scratch);

      emit_zero_assignment_initializer_scratch_target(tmp_offset, size);
      if (!compile_initializer_to_scratch(rhs, ctx, dst->type, dst->declarator, tmp_offset, size)) {
         flow_fixed_scratch_abort(ctx, &scratch);
         error_user("[%s:%d.%d] invalid assignment initializer", node->file, node->line, node->column);
         return false;
      }

      flow_fixed_scratch_deactivate(ctx, &scratch);
      if (dst_symbol) {
         emit_copy_symbol_to_symbol_convert_offset(sym, lv->offset, size, dst->type,
                                                   scratch.symbol, tmp_offset, size, dst->type);
      }
      else if (dst_direct_scratch) {
         emit_copy_symbol_to_scratch_convert_offset(dst->offset, size, dst->type,
                                               scratch.symbol, tmp_offset, size, dst->type);
      }
      else if (!emit_copy_symbol_to_lvalue(ctx, lv, scratch.symbol, tmp_offset, size)) {
         flow_fixed_scratch_finish(&scratch);
         error_user("[%s:%d.%d] invalid assignment target", node->file, node->line, node->column);
         return false;
      }
      flow_fixed_scratch_finish(&scratch);

      return true;
   }
}

//! @brief Describe a one-byte lvalue for compact comparison lowering.
typedef struct DirectByteOperand {
   LValueRef lv;
   bool valid;
   /* Set when the expression names a `const` scalar whose value is known, so the
    * instruction uses an immediate instead of reading the object.  `lv` is still
    * populated, deliberately: the semantic-use record for the object is emitted from
    * it, and eliding that record would change what the linker cross-checks without
    * eliding the object.  Only the INSTRUCTION changes. */
   bool immediate;
   long long immediate_value;
   bool direct_memory;
   bool local_scratch;
   bool register_x;
   bool indexed_x;
   bool symbol_backed;
   char expr[256];
   int offset;
} DirectByteOperand;

//! @brief Return whether a classified operand is an ordinary unsigned byte.
static bool direct_byte_operand_is_plain_uint8(const DirectByteOperand *op) {
   return op && op->valid && op->lv.size == 1 &&
          declarator_pointer_depth(op->lv.declarator) == 0 &&
          !type_is_signed_integer(op->lv.type) &&
          !type_is_bcd_integer(op->lv.type);
}

//! @brief Evaluate one compile-time byte constant using the destination representation.
static bool eval_direct_byte_constant(ASTNode *expr, const ASTNode *type,
                                      unsigned char *encoded) {
   InitConstValue value = {0};

   if (!expr || !encoded || !eval_constant_initializer_expr(expr, &value) ||
       value.kind != INIT_CONST_INT || !integer_value_fits_type(value.i, type)) {
      return false;
   }
   return encode_integer_initializer_value(value.i, encoded, 1, type);
}

//! @brief Classify an unsigned one-byte lvalue without emitting code.
static DirectByteOperand classify_direct_byte_operand_impl(Context *ctx, ASTNode *expr,
                                                            bool allow_runtime_pointer,
                                                            bool allow_incdec,
                                                            bool allow_signed) {
   DirectByteOperand out;
   ContextEntry entry;

   memset(&out, 0, sizeof(out));
   /* Most compact expression paths read an lvalue directly and therefore must
      not accept valued ++/-- expressions whose required side effect belongs to
      expression lowering.  A dedicated truth-test path opts in below so it can
      preserve postfix value semantics while still avoiding generic scratch. */
   if (!allow_incdec && classify_incdec_lvalue_expr(expr, NULL, NULL)) {
      return out;
   }
   if (!(allow_incdec ? resolve_lvalue(ctx, expr, &out.lv)
                       : resolve_ref_argument_lvalue(ctx, expr, &out.lv)) ||
       out.lv.size != 1 || (!allow_signed && type_is_signed_integer(out.lv.type)) ||
       out.lv.is_bitfield || out.lv.is_swapram) {
      return out;
   }
   out.valid = true;
   out.offset = out.lv.offset;
   if (out.lv.name) {
      const ContextEntry *entry = ctx_lookup(ctx, out.lv.name);
      if (entry && entry->has_const_value) {
         /* A specialized scalar has no backing storage, even at offset zero. */
         if (!out.lv.indirect && !out.lv.needs_runtime_address && out.lv.offset == 0 &&
             !type_is_bcd_integer(out.lv.type)) {
            out.immediate = true;
            out.immediate_value = entry->const_value;
         }
         else {
            out.valid = false;
         }
         return out;
      }
      if (entry && entry->is_register_x && !out.lv.indirect &&
          !out.lv.needs_runtime_address && out.lv.offset == 0) {
         out.register_x = true;
         return out;
      }
      /* A name with no local declaration of its own may be a file-scope `const` scalar
       * whose value is known.  `ctx_lookup` above has already answered the shadowing
       * question: a local of the same name would have been found and returned, so
       * `!entry` here IS the proof that nothing shadows it.
       *
       * Restricted to a whole object at offset zero.  An element of a const ARRAY is
       * not one known value, and a field of a const STRUCT is a separate object whose
       * address is its own; folding those would substitute one object's value for
       * another's.  A `ref` binding is excluded for the same reason -- it names a
       * caller-side object, not this one. */
      if (!entry && !out.lv.is_ref && !out.lv.is_absolute_ref && out.lv.offset == 0 &&
          !out.lv.indirect && !out.lv.needs_runtime_address) {
         long long known;
         if (const_scalar_value_lookup(out.lv.name, &known) &&
             integer_value_fits_type(known, out.lv.type)) {
            out.immediate = true;
            out.immediate_value = known;
            return out;
         }
      }
   }

   if (out.lv.is_absolute_ref && out.lv.read_expr && *out.lv.read_expr &&
       !out.lv.indirect && !out.lv.needs_runtime_address) {
      snprintf(out.expr, sizeof(out.expr), "%s", out.lv.read_expr);
      out.direct_memory = true;
      out.symbol_backed = false;
      return out;
   }

   if (!out.lv.indirect && !out.lv.needs_runtime_address &&
       (out.lv.is_static || out.lv.is_zeropage || out.lv.is_global)) {
      entry = (ContextEntry){ .name = out.lv.name, .type = out.lv.type,
         .declarator = out.lv.declarator, .is_static = out.lv.is_static,
         .is_zeropage = out.lv.is_zeropage, .is_global = out.lv.is_global,
         .offset = out.lv.offset, .size = out.lv.size };
      if (!entry_symbol_name(ctx, &entry, out.expr, sizeof(out.expr))) {
         out.valid = false;
         return out;
      }
      out.direct_memory = true;
      out.symbol_backed = true;
      return out;
   }

   if (!out.lv.indirect && !out.lv.needs_runtime_address && !out.lv.is_static &&
       !out.lv.is_zeropage && !out.lv.is_global && out.lv.offset >= 0) {
      out.local_scratch = true;
      return out;
   }

   if (!allow_runtime_pointer) {
      out.valid = false;
   }
   return out;
}

//! @brief Classify an ordinary direct byte operand while rejecting valued ++/--.
static DirectByteOperand classify_direct_byte_operand(Context *ctx, ASTNode *expr,
                                                       bool allow_runtime_pointer) {
   return classify_direct_byte_operand_impl(ctx, expr, allow_runtime_pointer, false, false);
}

//! @brief Classify the lvalue storage underlying one valued ++/-- expression.
static DirectByteOperand classify_direct_incdec_operand(Context *ctx, ASTNode *expr) {
   return classify_direct_byte_operand_impl(ctx, expr, false, true, false);
}

//! @brief Classify one raw one-byte integer lvalue, allowing signed storage.
//!
//! This is used only when an explicit cast to uint8_t makes the low-byte bit pattern
//! the complete value.  Packed BCD remains excluded by the caller because it is a
//! representation conversion rather than a raw reinterpretation.
static DirectByteOperand classify_direct_raw_byte_operand(Context *ctx, ASTNode *expr) {
   DirectByteOperand out = classify_direct_byte_operand_impl(ctx, expr, false, false, true);

   if (out.valid) {
      if (out.lv.is_absolute_ref && (!out.lv.read_expr || !*out.lv.read_expr)) {
         error_user("[%s:%d.%d] absolute external binding '%s' is write-only",
                    expr->file, expr->line, expr->column,
                    out.lv.name ? out.lv.name : "<unnamed>");
         out.valid = false;
      }
      else {
         require_lvalue_readable(&out.lv);
      }
   }
   return out;
}

//! @brief Load a classified direct byte operand into A.
static bool emit_load_direct_byte_operand_impl(Context *ctx,
                                               const DirectByteOperand *op,
                                               bool record_semantic_use) {
   if (!op || !op->valid) {
      return false;
   }
   if (record_semantic_use) {
      emit_lvalue_semantic_use(ctx, &op->lv, "read");
   }
   if (op->register_x) {
      emit(&es_code, "    txa\n");
      return true;
   }
   if (op->immediate) {
      emit(&es_code, "    lda #$%02llx\n", (unsigned long long) (unsigned char) (op->immediate_value));
      return true;
   }
   if (op->indexed_x) {
      char expr_buf[256];
      const char *formatted = assembler_address_expr(op->expr, expr_buf, sizeof(expr_buf));
      if (op->offset == 0)
         emit(&es_code, "    lda %s,x\n", formatted);
      else
         emit(&es_code, "    lda %s + %d,x\n", formatted, op->offset);
      return true;
   }
   if (op->direct_memory) {
      if (op->symbol_backed) {
         char expr_buf[256];
         const char *formatted = assembler_address_expr(op->expr, expr_buf, sizeof(expr_buf));
         if (op->offset == 0)
            emit(&es_code, "    lda %s\n", formatted);
         else
            emit(&es_code, "    lda %s + %d\n", formatted, op->offset);
      }
      else {
         emit_load_a_from_expr_address(op->expr, op->offset);
      }
      return true;
   }
   if (op->local_scratch) {
      emit_load_a_from_expr_address(compiler_scratch_active_symbol(), op->offset);
      return true;
   }
   if (!emit_prepare_lvalue_ptr(ctx, &op->lv, LVALUE_ACCESS_READ)) {
      return false;
   }
   emit(&es_code, "    ldy #0\n");
   emit(&es_code, "    lda (ptr0),y\n");
   return true;
}

//! @brief Load a classified direct byte operand and record its source read.
static bool emit_load_direct_byte_operand(Context *ctx, const DirectByteOperand *op) {
   return emit_load_direct_byte_operand_impl(ctx, op, true);
}

//! @brief Classify truncation of a direct unsigned binary integer to one byte.
static bool classify_direct_u8_byte_slice(Context *ctx, ASTNode *expr,
                                           DirectByteOperand *out) {
   ASTNode *source;
   const ASTNode *type;
   const ASTNode *decl;
   const ASTNode *target;
   const ASTNode *target_decl;
   LValueRef lv;
   DirectByteOperand op = {0};
   long long shift = 0;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "cast") || expr->count != 2 || !out) return false;
   target = expr_value_type(expr, ctx);
   target_decl = cast_expr_target_declarator(expr);
   if (!target || type_size_from_node(target) != 1 ||
       !type_is_unsigned_integer(target) || type_is_bcd_integer(target) ||
       declarator_pointer_depth(target_decl) || declarator_array_count(target_decl)) return false;
   source = (ASTNode *)unwrap_expr_node(expr->children[1]);
   if (source && !strcmp(source->name, ">>") && source->count == 2) {
      if (!expr_is_integer_constant_expr_in_scope(source->children[1], ctx, &shift) ||
          shift < 0 || shift % 8 != 0) return false;
      source = (ASTNode *)unwrap_expr_node(source->children[0]);
   }
   type = expr_value_type(source, ctx);
   decl = expr_value_declarator(source, ctx);
   if (!type || !type_is_unsigned_integer(type) || type_is_bcd_integer(type) ||
       declarator_pointer_depth(decl) || declarator_array_count(decl) ||
       !resolve_ref_argument_lvalue(ctx, source, &lv) || lv.size < 2 || lv.size > 4 ||
       shift / 8 >= lv.size || lv.is_ref || lv.is_absolute_ref || lv.is_swapram ||
       lv.is_bitfield || lv.indirect || lv.needs_runtime_address || lv.object_is_const ||
       lv.offset < 0 || lv.offset > INT_MAX - shift / 8) return false;
   op.lv = lv;
   op.lv.type = target;
   op.lv.size = 1;
   op.lv.offset += (int)(shift / 8);
   op.offset = op.lv.offset;
   if (lv.is_static || lv.is_zeropage || lv.is_global) {
      ContextEntry entry = { .name = lv.name, .type = lv.type, .declarator = lv.declarator,
         .is_static = lv.is_static, .is_zeropage = lv.is_zeropage, .is_global = lv.is_global };
      if (!entry_symbol_name(ctx, &entry, op.expr, sizeof(op.expr))) return false;
      op.direct_memory = true;
      op.symbol_backed = true;
   }
   else {
      op.local_scratch = true;
   }
   op.valid = true;
   *out = op;
   return true;
}

//! @brief Classify an explicit uint8_t cast whose source is one ordinary integer byte.
static bool classify_direct_u8_cast_operand(Context *ctx, ASTNode *expr,
                                            DirectByteOperand *out) {
   const ASTNode *target_type;
   const ASTNode *target_decl;
   const ASTNode *source_type;
   const ASTNode *source_decl;
   ASTNode *source;
   DirectByteOperand op;

   if (classify_direct_u8_byte_slice(ctx, expr, out)) return true;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "cast") || expr->count < 2 || !out) {
      return false;
   }
   target_type = cast_expr_target_type(expr);
   target_decl = cast_expr_target_declarator(expr);
   if (!target_type || type_size_from_node(target_type) != 1 ||
       type_is_signed_integer(target_type) || type_is_bcd_integer(target_type) ||
       (target_decl && declarator_pointer_depth(target_decl) != 0)) {
      return false;
   }
   source = (ASTNode *)unwrap_expr_node(expr->children[1]);
   source_type = expr_value_type(source, ctx);
   source_decl = expr_value_declarator(source, ctx);
   if (!source_type || type_size_from_node(source_type) != 1 ||
       type_is_bcd_integer(source_type) ||
       (source_decl && declarator_pointer_depth(source_decl) != 0)) {
      return false;
   }
   op = classify_direct_raw_byte_operand(ctx, source);
   if (!op.valid) {
      return false;
   }
   *out = op;
   return true;
}

static ASTNode *direct_single_subscript_expr(ASTNode *expr);
static bool direct_lvalue_storage_is_zeropage(const LValueRef *lv);
static bool direct_lvalue_base_symbol(Context *ctx, const LValueRef *lv,
                                      char *symbol, size_t symbol_size);
static bool direct_register_x_index(Context *ctx, ASTNode *expr, int *delta);
static bool direct_byte_operand_same_storage(const DirectByteOperand *a,
                                              const DirectByteOperand *b);

//! @brief Keep the tested RAM byte in A for an unsigned constant upper clamp.
static bool compile_direct_u8_upper_clamp(Context *ctx, ASTNode *test,
                                           ASTNode *yes, ASTNode *no) {
   DirectByteOperand value, selected;
   long long limit, replacement;
   const char *ready;

   test = (ASTNode *)unwrap_expr_node(test);
   if (!test || test->count != 2 || strcmp(test->name, "<") ||
       !expr_is_integer_constant_expr(test->children[1], &limit) ||
       !expr_is_integer_constant_expr(no, &replacement) ||
       type_is_bcd_integer(expr_value_type(test->children[1], ctx)) ||
       type_is_bcd_integer(expr_value_type(no, ctx)) ||
       limit < 0 || limit > 255 || replacement != limit) return false;
   value = classify_direct_byte_operand(ctx, test->children[0], false);
   selected = classify_direct_byte_operand(ctx, yes, false);
   if (!direct_byte_operand_is_plain_uint8(&value) ||
       !direct_byte_operand_is_plain_uint8(&selected) ||
       value.lv.is_absolute_ref || value.lv.is_ref ||
       selected.lv.is_absolute_ref || selected.lv.is_ref ||
       (!value.direct_memory && !value.local_scratch && !value.register_x) ||
       !direct_byte_operand_same_storage(&value, &selected)) return false;
   ready = next_label("u8_clamp_ready");
   if (!ready) return false;
   emit_load_direct_byte_operand(ctx, &value);
   emit_lvalue_semantic_use(ctx, &selected.lv, "read");
   emit(&es_code, "    cmp #$%02x\n    bcc %s\n    lda #$%02x\n%s:\n",
        (unsigned)limit, ready, (unsigned)limit, ready);
   free((void *)ready);
   return true;
}
static bool classify_direct_u8_indexed_x_operand(Context *ctx, ASTNode *expr,
                                                  DirectByteOperand *out);

//! @brief Classify one expression that can serve as a direct byte ALU operand.
static bool classify_direct_u8_value_operand(Context *ctx, ASTNode *expr,
                                             DirectByteOperand *out) {
   DirectByteOperand op;

   op = classify_direct_byte_operand(ctx, expr, false);
   if (direct_byte_operand_is_plain_uint8(&op)) {
      if (out) *out = op;
      return true;
   }
   if (classify_direct_u8_indexed_x_operand(ctx, expr, &op)) {
      if (out) *out = op;
      return true;
   }
   return classify_direct_u8_cast_operand(ctx, expr, out);
}

//! @brief Return whether one classified byte can be used as a 6502 memory ALU operand.
static bool direct_byte_operand_is_alu_memory(const DirectByteOperand *op) {
   return op && op->valid && !op->register_x &&
          (op->immediate || op->direct_memory || op->local_scratch || op->indexed_x);
}

//! @brief Apply one 6502 memory ALU operation to A from a direct byte operand.
static bool emit_alu_direct_byte_operand(Context *ctx, const char *mnemonic,
                                         const DirectByteOperand *op) {
   char expr_buf[256];
   const char *formatted;

   if (!mnemonic || !direct_byte_operand_is_alu_memory(op)) {
      return false;
   }
   emit_lvalue_semantic_use(ctx, &op->lv, "read");
   if (op->immediate) {
      emit(&es_code, "    %s #$%02llx\n", mnemonic, (unsigned long long) (unsigned char) (op->immediate_value));
      return true;
   }
   if (op->indexed_x) {
      formatted = assembler_address_expr(op->expr, expr_buf, sizeof(expr_buf));
      if (op->offset == 0) emit(&es_code, "    %s %s,x\n", mnemonic, formatted);
      else emit(&es_code, "    %s %s + %d,x\n", mnemonic, formatted, op->offset);
      return true;
   }
   if (op->direct_memory) {
      formatted = assembler_address_expr(op->expr, expr_buf, sizeof(expr_buf));
      if (op->offset == 0) emit(&es_code, "    %s %s\n", mnemonic, formatted);
      else emit(&es_code, "    %s %s + %d\n", mnemonic, formatted, op->offset);
      return true;
   }
   formatted = assembler_address_expr(compiler_scratch_active_symbol(), expr_buf,
                                      sizeof(expr_buf));
   if (op->offset == 0) emit(&es_code, "    %s %s\n", mnemonic, formatted);
   else emit(&es_code, "    %s %s + %d\n", mnemonic, formatted, op->offset);
   return true;
}

//! @brief Store A into a classified directly addressable byte operand.
static bool emit_store_a_to_direct_byte_operand(const DirectByteOperand *op) {
   char expr_buf[256];
   const char *formatted;

   if (!op || !op->valid) {
      return false;
   }
   if (op->register_x) {
      emit(&es_code, "    tax\n");
      return true;
   }
   if (op->indexed_x) {
      formatted = assembler_address_expr(op->expr, expr_buf, sizeof(expr_buf));
      if (op->offset == 0)
         emit(&es_code, "    sta %s,x\n", formatted);
      else
         emit(&es_code, "    sta %s + %d,x\n", formatted, op->offset);
      return true;
   }
   if (op->direct_memory) {
      if (op->symbol_backed) {
         formatted = assembler_address_expr(op->expr, expr_buf, sizeof(expr_buf));
         if (op->offset == 0)
            emit(&es_code, "    sta %s\n", formatted);
         else
            emit(&es_code, "    sta %s + %d\n", formatted, op->offset);
      }
      else {
         if (!op->lv.write_expr || !*op->lv.write_expr) {
            return false;
         }
         emit_store_a_to_expr_address(op->lv.write_expr, op->offset);
      }
      return true;
   }
   if (op->local_scratch) {
      emit_store_a_to_expr_address(compiler_scratch_active_symbol(), op->offset);
      return true;
   }
   return false;
}

//! @brief Increment or decrement one ordinary directly addressable byte in place.
static bool emit_modify_direct_byte_operand(const DirectByteOperand *op, bool increment) {
   char expr_buf[256];
   const char *formatted;

   if (!direct_byte_operand_is_plain_uint8(op) || op->lv.is_absolute_ref) {
      return false;
   }
   if (op->register_x) {
      emit(&es_code, increment ? "    inx\n" : "    dex\n");
      return true;
   }
   if (op->direct_memory && op->symbol_backed) {
      formatted = assembler_address_expr(op->expr, expr_buf, sizeof(expr_buf));
      if (op->offset == 0)
         emit(&es_code, increment ? "    inc %s\n" : "    dec %s\n", formatted);
      else
         emit(&es_code, increment ? "    inc %s + %d\n" : "    dec %s + %d\n",
              formatted, op->offset);
      return true;
   }
   if (op->local_scratch) {
      formatted = assembler_address_expr(compiler_scratch_active_symbol(), expr_buf,
                                         sizeof(expr_buf));
      if (op->offset == 0)
         emit(&es_code, increment ? "    inc %s\n" : "    dec %s\n", formatted);
      else
         emit(&es_code, increment ? "    inc %s + %d\n" : "    dec %s + %d\n",
              formatted, op->offset);
      return true;
   }
   return false;
}

//! @brief Lower a direct ordinary-byte ++/-- truth test without expression scratch.
//!
//! Postfix must branch on the old value while still applying the side effect even
//! when that old value is zero.  Loading the old byte into A, modifying storage in
//! place, and then comparing A with zero preserves those semantics.  Prefix can
//! branch directly on the flags produced by INC/DEC.  This compact path matters
//! for scanline loops: the generic valued-expression scratch path can exceed one
//! 6507 scanline before a following WSYNC.
static bool compile_direct_u8_incdec_test_branch_false(ASTNode *expr, Context *ctx,
                                                        const char *false_label,
                                                        bool invert) {
   DirectByteOperand operand;
   bool increment;
   bool pre;

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!classify_incdec_lvalue_expr(expr, &increment, &pre)) {
      return false;
   }
   operand = classify_direct_incdec_operand(ctx, expr);
   if (!direct_byte_operand_is_plain_uint8(&operand) || operand.lv.is_absolute_ref) {
      return false;
   }

   require_lvalue_readable(&operand.lv);
   require_lvalue_writable(&operand.lv);
   emit_lvalue_semantic_use(ctx, &operand.lv, "read");
   emit_lvalue_semantic_use(ctx, &operand.lv, "write");

   if (!pre) {
      if (!emit_load_direct_byte_operand_impl(ctx, &operand, false) ||
          !emit_modify_direct_byte_operand(&operand, increment)) {
         return false;
      }
      /* INC/DEC changes Z for the new value; restore flags from the postfix
         expression's old value, which remains in A. */
      emit(&es_code, "    cmp #0\n");
   }
   else if (!emit_modify_direct_byte_operand(&operand, increment)) {
      return false;
   }

   emit(&es_code, invert ? "    bne %s\n" : "    beq %s\n", false_label);
   return true;
}

//! @brief Branch directly to a loop head on a valued byte update's truth value.
bool compile_direct_u8_incdec_branch_true(ASTNode *expr, Context *ctx, const char *label) {
   return compile_direct_u8_incdec_test_branch_false(expr, ctx, label, true);
}

//! @brief Return the sole subscript expression of a simple lvalue, or NULL.
static ASTNode *direct_single_subscript_expr(ASTNode *expr) {
   ASTNode *suffix;

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "lvalue") || expr->count < 2) {
      return NULL;
   }
   suffix = expr->children[1];
   if (!suffix || strcmp(suffix->name, "[") || suffix->count < 2 ||
       !is_empty(suffix->children[0])) {
      return NULL;
   }
   return (ASTNode *) unwrap_expr_node(suffix->children[1]);
}

//! @brief Format the directly addressable base symbol of an lvalue.
static bool direct_lvalue_base_symbol(Context *ctx, const LValueRef *lv,
                                      char *symbol, size_t symbol_size) {
   ContextEntry entry;

   if (!lv || !lv->name || !symbol || symbol_size == 0 || lv->is_absolute_ref ||
       lv->is_swapram ||
       (!lv->is_global && !lv->is_static && !lv->is_zeropage)) {
      return false;
   }
   entry = (ContextEntry){ .name = lv->name, .type = lv->base_type,
      .declarator = lv->base_declarator, .is_static = lv->is_static,
      .is_zeropage = lv->is_zeropage, .is_global = lv->is_global,
      .is_ref = lv->is_ref, .is_absolute_ref = lv->is_absolute_ref,
      .read_expr = lv->read_expr, .write_expr = lv->write_expr,
      .target_typed = true, .pointer_access = lv->pointer_access,
      .offset = lv->base_offset,
      .size = declarator_storage_size(lv->base_type, lv->base_declarator) };
   return entry_symbol_name(ctx, &entry, symbol, symbol_size);
}

//! @brief Classify a direct byte-array element addressed by the live X loop index.
static bool classify_direct_u8_indexed_x_operand(Context *ctx, ASTNode *expr,
                                                  DirectByteOperand *out) {
   DirectByteOperand op;
   LValueRef lv;
   ASTNode *idx = direct_single_subscript_expr(expr);
   char symbol[256];
   int delta = 0;

   memset(&op, 0, sizeof(op));
   if (!idx || !direct_register_x_index(ctx, idx, &delta) ||
       !resolve_ref_argument_lvalue(ctx, expr, &lv) || lv.size != 1 ||
       lv.is_bitfield || lv.is_absolute_ref || lv.is_ref || lv.is_swapram ||
       type_is_signed_integer(lv.type) || type_is_bcd_integer(lv.type) ||
       declarator_array_count(lv.base_declarator) <= 0 ||
       declarator_first_element_size(lv.base_type, lv.base_declarator) != 1 ||
       !direct_lvalue_base_symbol(ctx, &lv, symbol, sizeof(symbol))) {
      return false;
   }
   op.lv = lv;
   op.valid = true;
   op.indexed_x = true;
   op.symbol_backed = true;
   op.offset = lv.base_offset + delta;
   snprintf(op.expr, sizeof(op.expr), "%s", symbol);
   if (out) *out = op;
   return true;
}

//! @brief Prove/emit short-circuit byte comparisons without disturbing A.
//! Only direct unsigned storage and immediate comparisons are admitted. X
//! must be free; calls, indexed accesses and observable address bindings retain
//! ordinary condition lowering. The proof pass emits nothing.
static bool ternary_condition_preserving_a(Context *ctx, ASTNode *expr,
                                            const char *false_label) {
   DirectByteOperand op;
   long long value;
   char buffer[256];
   const char *address;
   const char *branch;
   bool strict_upper;
   bool inclusive_upper;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!ctx || ctx->register_x_active || !expr) return false;
   /* BIT exposes bits 6/7 without disturbing a ternary's already loaded
      constant arm. Ordinary fixed storage only, never hardware/ref reads. */
   if (expr->count == 2 && !strcmp(expr->name, "&") &&
       expr_is_integer_constant_expr(expr->children[1], &value) &&
       (value == 64 || value == 128) &&
       !type_is_bcd_integer(expr_value_type(expr->children[1], ctx))) {
      op = classify_direct_byte_operand(ctx, expr->children[0], false);
      if (!direct_byte_operand_is_plain_uint8(&op) || !op.direct_memory ||
           !op.symbol_backed || op.lv.is_ref || op.lv.is_swapram || op.lv.is_absolute_ref ||
          op.lv.is_address_view || op.lv.pointer_expr) return false;
      if (!false_label) return true;
      require_lvalue_readable(&op.lv);
      emit_lvalue_semantic_use(ctx, &op.lv, "read");
      address = assembler_address_expr(op.expr, buffer, sizeof(buffer));
      if (op.offset) emit(&es_code, "    bit %s + %d\n", address, op.offset);
      else emit(&es_code, "    bit %s\n", address);
      emit(&es_code, "    %s %s\n", value == 64 ? "bvc" : "bpl", false_label);
      return true;
   }
   if (expr->count == 2 && !strcmp(expr->name, "&&")) {
      return ternary_condition_preserving_a(ctx, expr->children[0], false_label) &&
             ternary_condition_preserving_a(ctx, expr->children[1], false_label);
   }
   if (expr->count != 2 ||
       (strcmp(expr->name, "==") && strcmp(expr->name, "!=") &&
        strcmp(expr->name, "<") && strcmp(expr->name, ">=") &&
        strcmp(expr->name, ">") && strcmp(expr->name, "<=")) ||
       !expr_is_integer_constant_expr(expr->children[1], &value) ||
       type_is_bcd_integer(expr_value_type(expr->children[1], ctx)) ||
       value < 0 || value > 255) return false;
   op = classify_direct_byte_operand(ctx, expr->children[0], false);
   if (!direct_byte_operand_is_plain_uint8(&op) || op.register_x ||
       op.lv.is_absolute_ref || (!op.direct_memory && !op.local_scratch)) return false;
   if (!false_label) return true;
   require_lvalue_readable(&op.lv);
   emit_lvalue_semantic_use(ctx, &op.lv, "read");
   address = assembler_address_expr(op.direct_memory ? op.expr : compiler_scratch_active_symbol(),
                                    buffer, sizeof(buffer));
   if (!op.offset) {
      emit(&es_code, "    ldx %s\n", address);
   } else {
      emit(&es_code, "    ldx %s + %d\n", address, op.offset);
   }
   strict_upper = !strcmp(expr->name, ">");
   inclusive_upper = !strcmp(expr->name, "<=");
   /* x > C is x >= C+1, and x <= C is x < C+1. Do not wrap
      the comparison immediate at 255: those two tests are constant. */
   if ((strict_upper || inclusive_upper) && value == 255) {
      if (strict_upper) emit(&es_code, "    jmp %s\n", false_label);
      return true;
   }
   if (strict_upper || inclusive_upper) ++value;
   branch = !strcmp(expr->name, "==") ? "bne" :
            !strcmp(expr->name, "!=") ? "beq" :
            (!strcmp(expr->name, "<") || inclusive_upper) ? "bcs" : "bcc";
   emit(&es_code, "    cpx #$%02x\n", (unsigned)value);
   emit(&es_code, "    %s %s\n", branch, false_label);
   return true;
}

//! @brief Recognize an explicit binary unsigned-byte cast, not a pointer cast.
static ASTNode *direct_u8_cast_value(ASTNode *expr) {
   const ASTNode *type, *decl;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "cast") || expr->count != 2) return NULL;
   type = cast_expr_target_type(expr);
   decl = cast_expr_target_declarator(expr);
   if (!type || type_size_from_node(type) != 1 || !type_is_unsigned_integer(type) ||
       type_is_bcd_integer(type) || declarator_pointer_depth(decl) ||
       declarator_array_count(decl)) return NULL;
   return expr->children[1];
}

static bool direct_lvalue_is_page_base(const LValueRef *lv);

//! @brief Classify a low/high byte of an explicit mapped address as an ALU immediate.
static bool mapped_address_byte(Context *ctx, ASTNode *expr, char *symbol, size_t size,
                                const char **intrinsic, bool *high, bool *zero) {
   ASTNode *part = (ASTNode *)unwrap_expr_node(direct_u8_cast_value(expr));
   ASTNode *call, *args;
   const ASTNode *type, *decl;
   const char *name;
   LValueRef object;
   long long bits;
   bool write;
   *high = part && !strcmp(part->name, ">>") && part->count == 2;
   if (*high) {
      if (!expr_is_integer_constant_expr(part->children[1], &bits) || bits != 8) return false;
      part = (ASTNode *)unwrap_expr_node(part->children[0]);
   }
   if (!part || strcmp(part->name, "cast") || part->count != 2 ||
       !(type = cast_expr_target_type(part)) || type_size_from_node(type) != 2 ||
       !type_is_unsigned_integer(type) || type_is_bcd_integer(type)) return false;
   decl = cast_expr_target_declarator(part);
   if (declarator_pointer_depth(decl) || declarator_array_count(decl)) return false;
   call = (ASTNode *)unwrap_expr_node(part->children[1]);
   if (!call || strcmp(call->name, "()") || call->count != 2 ||
       !(name = expr_bare_identifier_name(call->children[0])) ||
       (strcmp(name, "swapram_read_addr") && strcmp(name, "swapram_write_addr")) ||
       declarator_pointer_depth(expr_value_declarator(call, ctx)) != 1 ||
       !(args = call->children[1]) || is_empty(args) || args->count != 1 ||
       !expr_bare_identifier_name(args->children[0]) ||
       !resolve_ref_argument_lvalue(ctx, args->children[0], &object) ||
       !swapram_object_symbol(ctx, &object, symbol, size)) return false;
   write = !strcmp(name, "swapram_write_addr");
   *intrinsic = name;
   *zero = !*high && direct_lvalue_is_page_base(&object) &&
      swapram_window_preserves_page_alignment(object.mem_region_name, write);
   return true;
}

//! @brief Find a mapped additive byte operand and leave the other operand in C26.
static ASTNode *mapped_byte_addend(Context *ctx, ASTNode *expr, char *symbol, size_t size,
                                  const char **intrinsic, bool *high, bool *zero) {
   if (expr->count != 2 || strcmp(expr->name, "+")) return NULL;
   for (int i = 1; i >= 0; --i) {
      if (mapped_address_byte(ctx, expr->children[i], symbol, size, intrinsic, high, zero))
         return expr->children[1 - i];
   }
   return NULL;
}

//! @brief Test whether a masked right shift leaves its final shifted bit clear.
static bool masked_shift_leaves_carry_clear(Context *ctx, ASTNode *expr) {
   ASTNode *input;
   long long shift, mask;
   expr = (ASTNode *)unwrap_expr_node(expr);
   return expr && expr->count == 2 && !strcmp(expr->name, ">>") &&
      !expr_is_integer_constant_expr(expr, NULL) &&
      expr_is_integer_constant_expr(expr->children[1], &shift) && shift > 0 && shift < 8 &&
      (input = (ASTNode *)unwrap_expr_node(expr->children[0])) &&
      input->count == 2 && !strcmp(input->name, "&") &&
      expr_is_integer_constant_expr(input->children[1], &mask) && mask >= 0 && mask <= 255 &&
      !type_is_bcd_integer(expr_value_type(input->children[1], ctx)) && !(mask & (1 << (shift - 1)));
}

//! @brief Exclude observable/ref/runtime-address reads from new algebraic cast paths.
static bool direct_u8_expr_is_ordinary(Context *ctx, ASTNode *expr) {
   LValueRef lv;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr) return false;
   if (expr_is_integer_constant_expr(expr, NULL)) return true;
   if (expr->kind == AST_IDENTIFIER || !strcmp(expr->name, "lvalue")) {
      return !classify_incdec_lvalue_expr(expr, NULL, NULL) &&
         resolve_ref_argument_lvalue(ctx, expr, &lv) && !lv.is_absolute_ref &&
         !lv.is_ref && !lv.is_swapram && !lv.is_bitfield && !lv.indirect &&
         !lv.needs_runtime_address;
   }
   if (!strcmp(expr->name, "cast") && expr->count == 2)
      return direct_u8_expr_is_ordinary(ctx, expr->children[1]);
   if (expr->count < 1 || expr->count > 2) return false;
   for (int i = 0; i < expr->count; ++i)
      if (!direct_u8_expr_is_ordinary(ctx, expr->children[i])) return false;
   return true;
}

//! @brief Return whether an expression can be evaluated directly into A as uint8_t.
static bool direct_u8_expr_supported(Context *ctx, ASTNode *expr) {
   DirectByteOperand op;
   LValueRef lv;
   ASTNode *idx;
   long long value;
   const ASTNode *type;
   const ASTNode *decl;
   bool narrowable_byte_expr = false;
   bool high, zero;
   char symbol[256];
   const char *intrinsic;
   ASTNode *addend;

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr) {
      return false;
   }
   if (mapped_address_byte(ctx, expr, symbol, sizeof(symbol), &intrinsic, &high, &zero)) return true;
   addend = mapped_byte_addend(ctx, expr, symbol, sizeof(symbol), &intrinsic, &high, &zero);
   if (addend) return direct_u8_expr_supported(ctx, addend);

   if (expr_is_ternary_node(expr)) {
      return direct_u8_expr_supported(ctx, expr_ternary_true(expr)) &&
             direct_u8_expr_supported(ctx, expr_ternary_false(expr));
   }

   if (classify_direct_u8_cast_operand(ctx, expr, &op)) {
      return true;
   }
   if (direct_u8_cast_value(expr)) {
      return direct_u8_expr_is_ordinary(ctx, direct_u8_cast_value(expr)) &&
             direct_u8_expr_supported(ctx, direct_u8_cast_value(expr));
   }

   /* Integer promotions may widen an expression whose low-byte result can still
      be computed exactly in A.  Permit only forms whose recursive byte operand
      and constant make truncation to uint8_t semantics mechanical. */
   if (expr->count == 2 && (!strcmp(expr->name, "&") || !strcmp(expr->name, "|") ||
                            !strcmp(expr->name, "^") || !strcmp(expr->name, "+") ||
                            !strcmp(expr->name, "-"))) {
      long long c;
      if ((expr_is_integer_constant_expr(expr->children[0], &c) ||
           expr_is_integer_constant_expr(expr->children[1], &c)) &&
          c >= 0 && c <= 255) {
         narrowable_byte_expr = true;
      }
      else if (direct_u8_expr_supported(ctx, expr->children[0]) &&
               direct_u8_expr_supported(ctx, expr->children[1])) {
         DirectByteOperand left_op;
         DirectByteOperand right_op;
         bool left_mem = classify_direct_u8_value_operand(ctx, expr->children[0], &left_op) &&
                         direct_byte_operand_is_alu_memory(&left_op);
         bool right_mem = classify_direct_u8_value_operand(ctx, expr->children[1], &right_op) &&
                          direct_byte_operand_is_alu_memory(&right_op);
         narrowable_byte_expr = right_mem || (strcmp(expr->name, "-") && left_mem);
      }
   }
   else if (expr->count == 2 && !strcmp(expr->name, "*")) {
      ASTNode *value_expr = expr->children[0];
      ASTNode *constant_expr = expr->children[1];
      long long c;
      DirectByteOperand value_op;
      if (!expr_is_integer_constant_expr(constant_expr, &c)) {
         constant_expr = expr->children[0];
         value_expr = expr->children[1];
      }
      if (expr_is_integer_constant_expr(constant_expr, &c) && c >= 0 && c <= 255 &&
          direct_u8_expr_supported(ctx, value_expr) &&
          classify_direct_u8_value_operand(ctx, value_expr, &value_op) &&
          (c <= 1 || direct_byte_operand_is_alu_memory(&value_op))) {
         narrowable_byte_expr = true;
      }
   }
   else if (expr->count == 2 && (!strcmp(expr->name, "<<") || !strcmp(expr->name, ">>")) &&
            expr_is_integer_constant_expr(expr->children[1], &value) &&
            value >= 0 && value < 8) {
      const ASTNode *child_type = expr_value_type(expr->children[0], ctx);
      const ASTNode *child_decl = expr_value_declarator(expr->children[0], ctx);
      if (child_type && type_size_from_node(child_type) == 1 &&
          !type_is_signed_integer(child_type) && !type_is_bcd_integer(child_type) &&
          (!child_decl || declarator_pointer_depth(child_decl) == 0)) {
         narrowable_byte_expr = true;
      }
   }

   type = expr_value_type(expr, ctx);
   decl = expr_value_declarator(expr, ctx);
   if (!narrowable_byte_expr && type &&
       (type_size_from_node(type) != 1 || type_is_signed_integer(type) ||
        type_is_bcd_integer(type)) &&
       !(expr_is_integer_constant_expr(expr, &value) && value >= 0 && value <= 255)) {
      return false;
   }
   if (decl && declarator_pointer_depth(decl) > 0) {
      return false;
   }
   if (expr_is_integer_constant_expr(expr, &value)) {
      return value >= 0 && value <= 255;
   }

   op = classify_direct_byte_operand(ctx, expr, false);
   if (direct_byte_operand_is_plain_uint8(&op)) {
      return true;
   }

   idx = direct_single_subscript_expr(expr);
   if (idx && resolve_ref_argument_lvalue(ctx, expr, &lv) && lv.size == 1 &&
       !type_is_signed_integer(lv.type) && !type_is_bcd_integer(lv.type) &&
       !lv.is_bitfield && !lv.is_absolute_ref && lv.name) {
      char symbol[256];
      if (!direct_lvalue_base_symbol(ctx, &lv, symbol, sizeof(symbol))) {
         return false;
      }
      if (declarator_pointer_depth(lv.base_declarator) > 0) {
         return !lv.is_ref && lv.base_offset == 0 &&
                direct_lvalue_storage_is_zeropage(&lv) &&
                declarator_first_element_size(lv.base_type, lv.base_declarator) == 1 &&
                direct_u8_expr_supported(ctx, idx);
      }
      if (declarator_array_count(lv.base_declarator) > 0) {
         /* A ref-array formal is pointer-backed storage even when its source
            declarator retains array shape.  Absolute-index lowering is valid
            only for a real directly allocated array object. */
         return !lv.is_ref &&
                declarator_first_element_size(lv.base_type, lv.base_declarator) == 1 &&
                direct_u8_expr_supported(ctx, idx);
      }
   }

   if (expr->count == 2 && (!strcmp(expr->name, "&") || !strcmp(expr->name, "|") ||
                            !strcmp(expr->name, "^") || !strcmp(expr->name, "+") ||
                            !strcmp(expr->name, "-"))) {
      long long left_value;
      long long right_value;
      bool left_const = expr_is_integer_constant_expr(expr->children[0], &left_value) &&
                        left_value >= 0 && left_value <= 255;
      bool right_const = expr_is_integer_constant_expr(expr->children[1], &right_value) &&
                         right_value >= 0 && right_value <= 255;
      if (!strcmp(expr->name, "-") && right_const) {
         return direct_u8_expr_supported(ctx, expr->children[0]);
      }
      if (right_const) {
         return direct_u8_expr_supported(ctx, expr->children[0]);
      }
      if (left_const && !strcmp(expr->name, "-")) {
         DirectByteOperand rhs_op;
         return classify_direct_u8_value_operand(ctx, expr->children[1], &rhs_op) &&
                direct_byte_operand_is_alu_memory(&rhs_op);
      }
      if (left_const) {
         return direct_u8_expr_supported(ctx, expr->children[1]);
      }
      {
         DirectByteOperand left_op;
         DirectByteOperand right_op;
         bool left_ok = direct_u8_expr_supported(ctx, expr->children[0]);
         bool right_ok = direct_u8_expr_supported(ctx, expr->children[1]);
         bool left_mem = classify_direct_u8_value_operand(ctx, expr->children[0], &left_op) &&
                         direct_byte_operand_is_alu_memory(&left_op);
         bool right_mem = classify_direct_u8_value_operand(ctx, expr->children[1], &right_op) &&
                          direct_byte_operand_is_alu_memory(&right_op);
         return left_ok && right_ok &&
                (right_mem || (strcmp(expr->name, "-") && left_mem));
      }
   }

   if (expr->count == 2 && !strcmp(expr->name, "*")) {
      ASTNode *value_expr = expr->children[0];
      ASTNode *constant_expr = expr->children[1];
      long long constant;
      DirectByteOperand value_op;
      if (!expr_is_integer_constant_expr(constant_expr, &constant)) {
         constant_expr = expr->children[0];
         value_expr = expr->children[1];
      }
      if (!expr_is_integer_constant_expr(constant_expr, &constant) ||
          constant < 0 || constant > 255 ||
          !direct_u8_expr_supported(ctx, value_expr) ||
          !classify_direct_u8_value_operand(ctx, value_expr, &value_op)) {
         return false;
      }
      return constant <= 1 || direct_byte_operand_is_alu_memory(&value_op);
   }

   if (expr->count == 2 && (!strcmp(expr->name, "<<") || !strcmp(expr->name, ">>")) &&
       expr_is_integer_constant_expr(expr->children[1], &value) && value >= 0 && value < 8) {
      return direct_u8_expr_supported(ctx, expr->children[0]);
   }
   return false;
}

//! @brief Conservatively bound one direct unsigned-byte expression without evaluating it.
bool direct_u8_expr_range(Context *ctx, ASTNode *expr, int *min_out, int *max_out) {
   long long value;
   int lo = 0;
   int hi = 255;

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr || !direct_u8_expr_supported(ctx, expr)) {
      return false;
   }
   if (expr_is_integer_constant_expr(expr, &value)) {
      lo = hi = (int)(value & 0xff);
   }
   else if (expr->count == 2 && !strcmp(expr->name, "&")) {
      ASTNode *value_expr = expr->children[0];
      ASTNode *constant_expr = expr->children[1];
      long long mask;
      if (!expr_is_integer_constant_expr(constant_expr, &mask)) {
         constant_expr = expr->children[0];
         value_expr = expr->children[1];
         if (!expr_is_integer_constant_expr(constant_expr, &mask)) {
            goto done;
         }
      }
      if (mask < 0 || mask > 255) {
         goto done;
      }
      {
         int child_lo = 0;
         int child_hi = 255;
         if (!direct_u8_expr_range(ctx, value_expr, &child_lo, &child_hi)) {
            goto done;
         }
         (void)child_lo;
         (void)child_hi;
         lo = 0;
         hi = (int)mask;
      }
   }
   else if (expr->count == 2 && (!strcmp(expr->name, "<<") || !strcmp(expr->name, ">>")) &&
            expr_is_integer_constant_expr(expr->children[1], &value) && value >= 0 && value < 8) {
      int child_lo = 0;
      int child_hi = 255;
      int shift = (int)value;
      if (!direct_u8_expr_range(ctx, expr->children[0], &child_lo, &child_hi)) {
         goto done;
      }
      if (!strcmp(expr->name, ">>")) {
         lo = child_lo >> shift;
         hi = child_hi >> shift;
      }
      else if (child_hi <= (255 >> shift)) {
         lo = child_lo << shift;
         hi = child_hi << shift;
      }
   }
   else if (expr->count == 2 && (!strcmp(expr->name, "+") || !strcmp(expr->name, "-"))) {
      ASTNode *value_expr = expr->children[0];
      ASTNode *constant_expr = expr->children[1];
      long long constant;
      int child_lo = 0;
      int child_hi = 255;

      if (!expr_is_integer_constant_expr(constant_expr, &constant) || constant < 0 || constant > 255 ||
          !direct_u8_expr_range(ctx, value_expr, &child_lo, &child_hi)) {
         goto done;
      }
      if (!strcmp(expr->name, "+")) {
         if (child_hi + constant <= 255) {
            lo = child_lo + (int)constant;
            hi = child_hi + (int)constant;
         }
      }
      else if (child_lo >= constant) {
         lo = child_lo - (int)constant;
         hi = child_hi - (int)constant;
      }
   }

done:
   if (min_out) *min_out = lo;
   if (max_out) *max_out = hi;
   return true;
}

//! @brief Return whether a named pointer's storage is guaranteed to lie in zero page.
//!
//! 6502 `(zp),Y` indirect addressing reads the two-byte pointer itself from a
//! zero-page address.  An explicit zero-page object is safe.  Default BSS/DATA
//! storage is safe only when the program's writable region layout proves it
//! lands in zero page (the VCS 128-byte RIOT RAM case); generic layouts with a
//! separate higher or tied RAM region must retain the ptr0 copy path.
static bool direct_lvalue_storage_is_zeropage(const LValueRef *lv) {
   const ASTNode *g;
   const ASTNode *modifiers;
   MemRegionSet regions;
   bool page_zero;

   if (!lv) return false;
   if (lv->is_zeropage) return true;
   if (!lv->is_global || !lv->name || !*lv->name || lv->is_ref ||
       lv->is_absolute_ref || lv->is_swapram || lv->is_address_view ||
       lv->object_is_const) {
      return false;
   }
   g = global_decl_lookup(lv->name);
   if (!g || g->count < 3 || !(modifiers = g->children[0]) ||
       has_modifier((ASTNode *)modifiers, "extern")) {
      return false;
   }
   mem_region_set_collect(modifiers, &regions);
   page_zero = (regions.count == 0 && compiler_default_writable_storage_is_zeropage()) ||
      (regions.count == 1 && mem_decl_is_zeropage(get_memname_node(regions.names[0])));
   mem_region_set_release(&regions);
   return page_zero;
}

//! @brief Return whether a directly allocated source object has a guaranteed low-byte-zero base.
static bool direct_lvalue_is_page_base(const LValueRef *lv) {
   const ASTNode *g;
   const ASTNode *modifiers;
   const ASTNode *declarator;
   unsigned int alignment = 0;
   int size;

   if (!lv || !lv->name || !lv->is_global || lv->is_ref || lv->is_absolute_ref ||
       lv->indirect || lv->needs_runtime_address || lv->base_offset != 0) {
      return false;
   }
   g = global_decl_lookup(lv->name);
   if (!g || g->count < 3 || !(modifiers = g->children[0])) return false;
   if (declaration_alignment(modifiers, &alignment) && alignment >= 256) return true;
   if (!has_modifier((ASTNode *)modifiers, "page")) return false;
   declarator = decl_node_declarator(g);
   if (!declarator) return false;
   size = declarator_storage_size(g->children[1], declarator);
   return size == 256;
}

//! @brief Evaluate one supported byte expression directly into X or Y when possible.
bool compile_direct_u8_expr_to_index_register(Context *ctx, ASTNode *expr,
                                               char reg) {
   DirectByteOperand op;
   char expr_buf[256];
   const char *formatted = NULL;
   const char *mnemonic = reg == 'x' ? "ldx" : "ldy";

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr || (reg != 'x' && reg != 'y')) {
      return false;
   }

   op = classify_direct_byte_operand(ctx, expr, false);
   if (direct_byte_operand_is_plain_uint8(&op)) {
      if (op.register_x) {
         if (reg == 'x') {
            return true;
         }
         emit(&es_code, "    txa\n    tay\n");
         return true;
      }
      if (op.direct_memory) {
         formatted = assembler_address_expr(op.expr, expr_buf, sizeof(expr_buf));
      }
      else if (op.local_scratch) {
         formatted = assembler_address_expr(compiler_scratch_active_symbol(),
                                             expr_buf, sizeof(expr_buf));
      }
      if (formatted) {
         emit_lvalue_semantic_use(ctx, &op.lv, "read");
         if (op.offset == 0)
            emit(&es_code, "    %s %s\n", mnemonic, formatted);
         else
            emit(&es_code, "    %s %s + %d\n", mnemonic, formatted, op.offset);
         return true;
      }
   }

   if (!compile_direct_u8_expr_to_a(ctx, expr)) {
      return false;
   }
   emit(&es_code, reg == 'x' ? "    tax\n" : "    tay\n");
   return true;
}

//! @brief Choose Y for a computed array subscript when X holds another value.
static char direct_u8_array_index_register(Context *ctx, ASTNode *expr) {
   int delta;
   if (!ctx || !ctx->register_x_active ||
       (direct_register_x_index(ctx, expr, &delta) && delta == 0)) return 'x';
   return 'y';
}

//! @brief Prove a byte expression can be lowered in A without hardware/ref accesses.
bool can_compile_ordinary_direct_u8_expr(Context *ctx, ASTNode *expr) {
   return direct_u8_expr_is_ordinary(ctx, expr) && direct_u8_expr_supported(ctx, expr);
}

//! @brief Evaluate a supported byte, fixing its N/Z flags only when requested.
static bool compile_direct_u8_expr_to_a_impl(Context *ctx, ASTNode *expr,
                                             bool require_nz) {
   DirectByteOperand op;
   LValueRef lv;
   ASTNode *idx;
   long long value;
   char mapped_symbol[256];
   const char *intrinsic;
   bool high, zero;
   ASTNode *addend;

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr || !direct_u8_expr_supported(ctx, expr)) {
      return false;
   }
   if (mapped_address_byte(ctx, expr, mapped_symbol, sizeof(mapped_symbol), &intrinsic, &high, &zero)) {
      if (zero) emit(&es_code, "    lda #0\n");
      else emit(&es_code, "    lda #%c.%s(%s)\n", high ? '>' : '<', intrinsic, mapped_symbol);
      return true;
   }
   addend = mapped_byte_addend(ctx, expr, mapped_symbol, sizeof(mapped_symbol), &intrinsic, &high, &zero);
   if (addend) {
      if (!compile_direct_u8_expr_to_a_impl(ctx, addend, zero && require_nz)) return false;
      if (!zero) {
         if (!masked_shift_leaves_carry_clear(ctx, addend)) emit(&es_code, "    clc\n");
         emit(&es_code, "    adc #%c.%s(%s)\n", high ? '>' : '<', intrinsic, mapped_symbol);
      }
      return true;
   }
   if (expr_is_ternary_node(expr)) {
      ASTNode *test = expr_ternary_test(expr);
      ASTNode *yes = expr_ternary_true(expr);
      ASTNode *no = expr_ternary_false(expr);
      InitConstValue bound = {0};
      /* Match slot lowering: instantiated palettes and optimizer-bound tests
         must select their arm before constructing runtime control flow. */
       if (optimizer_eval_context_constant_expr(test, ctx, &bound) &&
           bound.kind == INIT_CONST_INT) {
          return compile_direct_u8_expr_to_a_impl(ctx, bound.i ? yes : no, require_nz);
       }
       if (compile_direct_u8_upper_clamp(ctx, test, yes, no)) {
          /* On the unclamped edge, CMP left flags for A minus the limit. */
          if (require_nz) emit(&es_code, "    ora #$00\n");
          return true;
       }
       /* An unsigned-byte mask is already zero on the false edge. Reuse that
          A value instead of branching around a redundant LDA #0. Keep the
          existing BIT-preserving palette path preferred when available. */
       {
          ASTNode *mask = (ASTNode *)unwrap_expr_node(test);
          long long bits, zero, selected;
          DirectByteOperand source;
          if (mask && !strcmp(mask->name, "&") && mask->count == 2 &&
              expr_is_integer_constant_expr(mask->children[1], &bits) && bits >= 0 && bits <= 255 &&
              !type_is_bcd_integer(expr_value_type(mask->children[1], ctx)) &&
              expr_is_integer_constant_expr(no, &zero) && zero == 0 &&
              expr_is_integer_constant_expr(yes, &selected) && selected >= 0 && selected <= 255 &&
              !type_is_bcd_integer(expr_value_type(yes, ctx)) &&
              !type_is_bcd_integer(expr_value_type(no, ctx)) &&
              !ternary_condition_preserving_a(ctx, test, NULL) &&
              (source = classify_direct_byte_operand(ctx, mask->children[0], false),
               direct_byte_operand_is_plain_uint8(&source)) &&
              !source.lv.is_ref && !source.lv.is_absolute_ref && !source.lv.is_swapram &&
              !source.lv.is_address_view && !source.lv.pointer_expr) {
             const char *end = next_label("u8_mask_select_end");
             bool ok = compile_direct_u8_expr_to_a(ctx, test);
             if (!end || !ok) error_unreachable("validated byte mask selection failed");
             emit(&es_code, "    beq %s\n", end);
             ok = compile_direct_u8_expr_to_a(ctx, yes);
             emit(&es_code, "%s:\n", end);
             free((void *)end);
             return ok;
          }
       }
       /* LSR samples bit zero into carry. Loading either literal preserves
          that carry, so the selection needs just one conditional branch. */
       ASTNode *bit_test = (ASTNode *)unwrap_expr_node(test);
       ASTNode *on = (ASTNode *)unwrap_expr_node(yes), *off = (ASTNode *)unwrap_expr_node(no);
       long long mask_bit, on_byte, off_byte;
       if (bit_test && bit_test->count == 2 && !strcmp(bit_test->name, "&") &&
           expr_is_integer_constant_expr(bit_test->children[1], &mask_bit) && mask_bit == 1 &&
           !type_is_bcd_integer(expr_value_type(bit_test->children[1], ctx)) &&
           on && off && on->kind == AST_INTEGER && off->kind == AST_INTEGER &&
           !literal_annotation_type(on) && !literal_annotation_type(off) &&
           expr_is_integer_constant_expr(on, &on_byte) && on_byte >= 0 && on_byte <= 255 &&
           expr_is_integer_constant_expr(off, &off_byte) && off_byte >= 0 && off_byte <= 255 &&
           can_compile_ordinary_direct_u8_expr(ctx, bit_test->children[0])) {
          const char *end = next_label("u8_bit0_select_end");
          if (!end || !compile_direct_u8_expr_to_a(ctx, bit_test->children[0]))
             error_unreachable("validated bit-zero selection failed");
          emit(&es_code, "    lsr\n    lda #$%02llx\n    bcs %s\n    lda #$%02llx\n%s:\n",
               on_byte, end, off_byte, end);
          free((void *)end);
          return true;
       }
       const char *false_label = next_label("u8_select_false");
      const char *end_label = next_label("u8_select_end");
      bool preserve = expr_is_integer_constant_expr(yes, NULL) &&
                      expr_is_integer_constant_expr(no, NULL) &&
                      ternary_condition_preserving_a(ctx, test, NULL);
      bool ok;
      if (!false_label || !end_label) {
         free((void *)false_label);
         free((void *)end_label);
         return false;
      }
      if (preserve) {
         ok = compile_direct_u8_expr_to_a(ctx, no) &&
              ternary_condition_preserving_a(ctx, test, end_label) &&
              compile_direct_u8_expr_to_a(ctx, yes);
      } else {
         ok = compile_condition_branch_false(test, ctx, false_label) &&
              compile_direct_u8_expr_to_a_impl(ctx, yes, require_nz);
         emit(&es_code, "    jmp %s\n", end_label);
         emit(&es_code, "%s:\n", false_label);
         ok = compile_direct_u8_expr_to_a_impl(ctx, no, require_nz) && ok;
      }
      emit(&es_code, "%s:\n", end_label);
      /* The edge that keeps the preloaded arm retains BIT/CPX's flags. */
      if (ok && preserve && require_nz) emit(&es_code, "    ora #$00\n");
      free((void *)false_label);
      free((void *)end_label);
      return ok;
   }
   if (expr_is_integer_constant_expr(expr, &value)) {
      emit(&es_code, "    lda #$%02x\n", (unsigned int) (value & 0xff));
      return true;
   }

   if (classify_direct_u8_cast_operand(ctx, expr, &op)) {
      return emit_load_direct_byte_operand(ctx, &op);
   }
   if (direct_u8_cast_value(expr)) {
      return compile_direct_u8_expr_to_a_impl(ctx, direct_u8_cast_value(expr), require_nz);
   }

   op = classify_direct_byte_operand(ctx, expr, false);
   if (direct_byte_operand_is_plain_uint8(&op)) {
      return emit_load_direct_byte_operand(ctx, &op);
   }

   idx = direct_single_subscript_expr(expr);
   if (idx && resolve_ref_argument_lvalue(ctx, expr, &lv)) {
      char symbol[256];
      char expr_buf[256];
      const char *formatted;
      if (!direct_lvalue_base_symbol(ctx, &lv, symbol, sizeof(symbol))) {
         return false;
      }
      formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));
      emit_lvalue_semantic_use(ctx, &lv, "read");
      if (declarator_array_count(lv.base_declarator) > 0 && !lv.is_ref) {
         long long index_value;
         if (expr_is_integer_constant_expr(idx, &index_value) && index_value >= 0) {
            emit_load_a_from_expr_address(formatted, lv.base_offset + (int)index_value);
            return true;
         }
      }
      if (declarator_pointer_depth(lv.base_declarator) > 0) {
         long long index_value;
         if (lv.is_ref || lv.base_offset != 0 ||
             !direct_lvalue_storage_is_zeropage(&lv)) {
            return false;
         }
         if (expr_is_integer_constant_expr(idx, &index_value)) {
            emit(&es_code, "    ldy #%d\n", (int)(index_value & 0xff));
         }
         else {
            if (!compile_direct_u8_expr_to_index_register(ctx, idx, 'y')) {
               return false;
            }
         }
         emit(&es_code, "    lda (%s),y\n", formatted);
         return true;
      }
      if (declarator_array_count(lv.base_declarator) > 0 && !lv.is_ref) {
         /* Preserve an unrelated X-backed counted-loop counter by using Y,
            but when the subscript IS that counter, use X directly.  Copying X
            through A into Y for `array[i]` only wastes bytes and cycles. */
         char reg = direct_u8_array_index_register(ctx, idx);
         if (!compile_direct_u8_expr_to_index_register(ctx, idx, reg)) {
            return false;
         }
         if (lv.base_offset == 0)
            emit(&es_code, reg == 'x' ? "    lda %s,x\n" : "    lda %s,y\n", formatted);
         else
            emit(&es_code, reg == 'x' ? "    lda %s + %d,x\n" : "    lda %s + %d,y\n",
                 formatted, lv.base_offset);
         return true;
      }
   }

   if (expr->count == 2 && (!strcmp(expr->name, "&") || !strcmp(expr->name, "|") ||
                            !strcmp(expr->name, "^") || !strcmp(expr->name, "+") ||
                            !strcmp(expr->name, "-"))) {
      ASTNode *value_expr = expr->children[0];
      ASTNode *constant_expr = expr->children[1];
      bool constant_first = false;
      long long constant;
      if (!expr_is_integer_constant_expr(constant_expr, &constant)) {
         constant_expr = expr->children[0];
         value_expr = expr->children[1];
         constant_first = true;
         if (!expr_is_integer_constant_expr(constant_expr, &constant)) {
            DirectByteOperand left_op;
            DirectByteOperand right_op;
            bool left_mem = classify_direct_u8_value_operand(ctx, expr->children[0], &left_op) &&
                            direct_byte_operand_is_alu_memory(&left_op);
            bool right_mem = classify_direct_u8_value_operand(ctx, expr->children[1], &right_op) &&
                             direct_byte_operand_is_alu_memory(&right_op);
            ASTNode *accum_expr = expr->children[0];
            DirectByteOperand *mem_op = &right_op;

            if (!right_mem && strcmp(expr->name, "-") && left_mem) {
               accum_expr = expr->children[1];
               mem_op = &left_op;
            }
            else if (!right_mem) {
               return false;
            }
            if (!compile_direct_u8_expr_to_a(ctx, accum_expr)) {
               return false;
            }
            if (!strcmp(expr->name, "+")) {
               emit(&es_code, "    clc\n");
               return emit_alu_direct_byte_operand(ctx, "adc", mem_op);
            }
            if (!strcmp(expr->name, "-")) {
               emit(&es_code, "    sec\n");
               return emit_alu_direct_byte_operand(ctx, "sbc", mem_op);
            }
            if (!strcmp(expr->name, "&")) return emit_alu_direct_byte_operand(ctx, "and", mem_op);
            if (!strcmp(expr->name, "|")) return emit_alu_direct_byte_operand(ctx, "ora", mem_op);
            return emit_alu_direct_byte_operand(ctx, "eor", mem_op);
         }
      }
      if (constant_first && !strcmp(expr->name, "-")) {
         DirectByteOperand rhs_op;
         if (!classify_direct_u8_value_operand(ctx, value_expr, &rhs_op) ||
             !direct_byte_operand_is_alu_memory(&rhs_op)) {
            return false;
         }
         emit(&es_code, "    lda #$%02x\n    sec\n", (unsigned int) constant);
         return emit_alu_direct_byte_operand(ctx, "sbc", &rhs_op);
      }
      if (!compile_direct_u8_expr_to_a(ctx, value_expr)) {
         return false;
      }
      if (!strcmp(expr->name, "&")) emit(&es_code, "    and #$%02x\n", (unsigned int) constant);
      else if (!strcmp(expr->name, "|")) emit(&es_code, "    ora #$%02x\n", (unsigned int) constant);
      else if (!strcmp(expr->name, "^")) emit(&es_code, "    eor #$%02x\n", (unsigned int) constant);
      else if (!strcmp(expr->name, "+")) emit(&es_code, "    clc\n    adc #$%02x\n", (unsigned int) constant);
      else emit(&es_code, "    sec\n    sbc #$%02x\n", (unsigned int) constant);
      return true;
   }

   if (expr->count == 2 && !strcmp(expr->name, "*")) {
      ASTNode *value_expr = expr->children[0];
      ASTNode *constant_expr = expr->children[1];
      DirectByteOperand value_op;
      long long constant;
      int top_bit;

      if (!expr_is_integer_constant_expr(constant_expr, &constant)) {
         constant_expr = expr->children[0];
         value_expr = expr->children[1];
      }
      if (!expr_is_integer_constant_expr(constant_expr, &constant) ||
          constant < 0 || constant > 255 ||
          !classify_direct_u8_value_operand(ctx, value_expr, &value_op)) {
         return false;
      }
      if (constant == 0) {
         emit(&es_code, "    lda #$00\n");
         return true;
      }
      if (!emit_load_direct_byte_operand(ctx, &value_op)) {
         return false;
      }
      if (constant == 1) {
         return true;
      }
      if (!direct_byte_operand_is_alu_memory(&value_op)) {
         return false;
      }
      top_bit = 7;
      while (top_bit > 0 && ((constant >> top_bit) & 1) == 0) top_bit--;
      for (int bit = top_bit - 1; bit >= 0; bit--) {
         emit(&es_code, "    asl\n");
         if ((constant >> bit) & 1) {
            emit(&es_code, "    clc\n");
            if (!emit_alu_direct_byte_operand(ctx, "adc", &value_op)) return false;
         }
      }
      return true;
   }

   if (expr->count == 2 && (!strcmp(expr->name, "<<") || !strcmp(expr->name, ">>")) &&
       expr_is_integer_constant_expr(expr->children[1], &value)) {
      ASTNode *input = (ASTNode *)unwrap_expr_node(expr->children[0]);
      long long mask;
      if (value == 6 && !strcmp(expr->name, "<<") && input && input->count == 2 &&
          !strcmp(input->name, "&") && expr_is_integer_constant_expr(input->children[1], &mask) && mask == 3 &&
          !type_is_bcd_integer(expr_value_type(input->children[1], ctx)) &&
          can_compile_ordinary_direct_u8_expr(ctx, input->children[0])) {
         if (!compile_direct_u8_expr_to_a(ctx, input->children[0])) return false;
         emit(&es_code, "    lsr\n    ror\n    ror\n    and #$c0\n");
         return true;
      }
      if (!compile_direct_u8_expr_to_a_impl(ctx, expr->children[0], value == 0 && require_nz)) {
         return false;
      }
      for (int i = 0; i < value; i++) {
         emit(&es_code, !strcmp(expr->name, "<<") ? "    asl\n" : "    lsr\n");
      }
      return true;
   }
   return false;
}

//! @brief Evaluate a direct byte in A without promising result flags.
bool compile_direct_u8_expr_to_a(Context *ctx, ASTNode *expr) {
   return compile_direct_u8_expr_to_a_impl(ctx, expr, false);
}

//! @brief Evaluate a direct byte in A with N/Z matching the result on every path.
bool compile_direct_u8_expr_to_a_nz(Context *ctx, ASTNode *expr) {
   return compile_direct_u8_expr_to_a_impl(ctx, expr, true);
}

//! @brief Recognize the X-backed counted-loop variable as index + small constant.
static bool direct_register_x_index(Context *ctx, ASTNode *expr, int *delta) {
   const char *name;
   ContextEntry *entry;
   long long value;

   expr = (ASTNode *)unwrap_expr_node(expr);
   name = expr_bare_identifier_name(expr);
   if (name && (entry = ctx_lookup(ctx, name)) != NULL && entry->is_register_x) {
      if (delta) *delta = 0;
      return true;
   }
   if (expr && expr->count == 2 && !strcmp(expr->name, "+") &&
       expr_is_integer_constant_expr(expr->children[1], &value) &&
       value >= 0 && value <= 255) {
      name = expr_bare_identifier_name((ASTNode *)unwrap_expr_node(expr->children[0]));
      entry = name ? ctx_lookup(ctx, name) : NULL;
      if (entry && entry->is_register_x) {
         if (delta) *delta = (int)value;
         return true;
      }
   }
   return false;
}

//! @brief Classify a symbolic mapped byte address before emitting any code.
//! With X active, max_x is either a proved bound or -1 for all in-object indices.
static bool classify_mapped_u8_address(Context *ctx, ASTNode *expr, bool write,
                                        bool indexed, int max_x, LValueRef *byte_out,
                                        char *operand, size_t size) {
   ASTNode *base, *address, *index, *args;
   const char *callee, *name;
   LValueRef byte, object;
   ContextEntry *entry;
   char symbol[256];
   long long offset = 0;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "lvalue") ||
       expr->count != 2 || !is_empty(expr->children[1]) ||
       !(base = expr->children[0]) || strcmp(base->name, "*") || base->count != 1 ||
       !(base = (ASTNode *)unwrap_expr_node(base->children[0])) || strcmp(base->name, "cast") || base->count != 2 ||
       !(address = (ASTNode *)unwrap_expr_node(base->children[1]))) return false;

   /* Match a pointer plus a byte index, not a byte sum that may wrap before
      being promoted to pointer width. The only remaining addend is constant. */
   if (indexed) {
      if (!ctx->register_x_active || strcmp(address->name, "+") || address->count != 2) return false;
      index = address->children[1];
      name = expr_bare_identifier_name(index);
      entry = name ? ctx_lookup(ctx, name) : NULL;
      if (!entry || !entry->is_register_x) return false;
      address = (ASTNode *)unwrap_expr_node(address->children[0]);
   }
   while (address && !strcmp(address->name, "+") && address->count == 2) {
      long long part;
      if (!expr_is_integer_constant_expr_in_scope(address->children[1], ctx, &part) ||
          part < 0 || part > 65535 - offset || type_is_bcd_integer(expr_value_type(address->children[1], ctx)))
         return false;
      offset += part;
      address = (ASTNode *)unwrap_expr_node(address->children[0]);
   }
   if (!address || strcmp(address->name, "()") || address->count != 2 ||
       !(callee = expr_bare_identifier_name(address->children[0])) ||
       strcmp(callee, write ? "swapram_write_addr" : "swapram_read_addr") ||
       declarator_pointer_depth(expr_value_declarator(address, ctx)) != 1 ||
       type_size_from_node(expr_value_type(address, ctx)) != 1 ||
       !(args = address->children[1]) || is_empty(args) || args->count != 1 ||
       !expr_bare_identifier_name(args->children[0]) ||
       !resolve_ref_argument_lvalue(ctx, args->children[0], &object) || offset >= object.size ||
       !swapram_object_symbol(ctx, &object, symbol, sizeof(symbol)) ||
       !resolve_lvalue(ctx, expr, &byte) || byte.pointer_expr != base || byte.size != 1 || byte.deref_depth ||
       !type_is_unsigned_integer(byte.type) || type_is_bcd_integer(byte.type)) return false;

   if (indexed && (write || max_x >= 0)) {
      /* STA abs,X and page-crossing LDA abs,X perform dummy reads. For
         bounded window accesses, keep those reads out of other pages. */
      long long max_index = object.size - offset - 1;
      if (max_index > 255) max_index = 255;
      if (max_x > max_index) return false;
      if (max_x >= 0) max_index = max_x;
      if (!direct_lvalue_is_page_base(&object) ||
           !swapram_window_preserves_page_alignment(object.mem_region_name, write) ||
          (offset & 255) + max_index > 255) return false;
   }
   *byte_out = byte;
   snprintf(operand, size, ".%s(%s + %lld)%s", callee, symbol, offset, indexed ? ",x" : "");
   return true;
}

//! @brief Validate or emit a mapped load/store of A through a live X.
bool compile_mapped_u8_access_in_x(Context *ctx, ASTNode *expr, bool write, int max_x, bool generate) {
   char operand[384];
   LValueRef byte;
   if (!classify_mapped_u8_address(ctx, expr, write, true, max_x, &byte, operand, sizeof(operand)))
      return false;
   if (generate) {
      if (write) require_lvalue_writable(&byte);
      else require_lvalue_readable(&byte);
      emit(&es_code, "    %s %s\n", write ? "sta" : "lda", operand);
   }
   return true;
}

//! @brief Copy a directly addressable unsigned byte into a mapped window.
bool compile_mapped_u8_store(Context *ctx, ASTNode *stmt, int max_x, bool generate) {
   char operand[384];
   LValueRef dst;
   DirectByteOperand src;
   stmt = (ASTNode *)unwrap_expr_node(stmt);
   if (!stmt || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
       !stmt->children[0]->strval || strcmp(stmt->children[0]->strval, ":=") ||
       !classify_mapped_u8_address(ctx, stmt->children[1], true, max_x >= 0, max_x,
                                   &dst, operand, sizeof(operand)) ||
       !classify_direct_u8_value_operand(ctx, stmt->children[2], &src) ||
       !direct_byte_operand_is_plain_uint8(&src) || src.lv.indirect ||
       (!src.indexed_x && src.lv.needs_runtime_address) ||
       src.lv.is_ref || src.lv.is_absolute_ref || src.lv.is_address_view || src.lv.is_swapram ||
       (!src.immediate && !src.register_x && !src.indexed_x && !src.direct_memory && !src.local_scratch) ||
        (src.indexed_x && (max_x < 0 || src.offset != 0 ||
           max_x >= declarator_storage_size(src.lv.base_type, src.lv.base_declarator)))) return false;
   if (!generate) return true;
   require_lvalue_writable(&dst);
   if (!emit_load_direct_byte_operand(ctx, &src)) error_unreachable("validated mapped byte copy failed");
   emit(&es_code, "    sta %s\n", operand);
   return true;
}

//! @brief Read one symbolic mapped byte into direct scalar or X-indexed RAM.
bool compile_mapped_u8_load(Context *ctx, ASTNode *stmt, int max_x, bool generate) {
   char operand[384], buffer[256];
   LValueRef src;
   DirectByteOperand dst;
   stmt = (ASTNode *)unwrap_expr_node(stmt);
   if (!stmt || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
       !stmt->children[0]->strval || strcmp(stmt->children[0]->strval, ":=") ||
       classify_incdec_lvalue_expr(stmt->children[1], NULL, NULL) ||
       !classify_mapped_u8_address(ctx, stmt->children[2], false, max_x >= 0, max_x,
                                   &src, operand, sizeof(operand)) ||
       !classify_direct_u8_value_operand(ctx, stmt->children[1], &dst) ||
       !direct_byte_operand_is_plain_uint8(&dst) || dst.lv.indirect ||
       dst.lv.is_ref || dst.lv.is_absolute_ref || dst.lv.is_address_view || dst.lv.is_swapram ||
       dst.lv.write_expr || dst.register_x || dst.immediate ||
       (!dst.indexed_x && (dst.lv.needs_runtime_address || (!dst.direct_memory && !dst.local_scratch))) ||
       (dst.indexed_x && (max_x < 0 || dst.offset != 0 ||
          max_x >= declarator_storage_size(dst.lv.base_type, dst.lv.base_declarator)))) return false;
   if (!generate) return true;
   require_lvalue_readable(&src);
   require_lvalue_writable(&dst.lv);
   emit(&es_code, "    lda %s\n", operand);
   emit_lvalue_semantic_use(ctx, &dst.lv, "write");
   if (dst.indexed_x) emit(&es_code, "    sta %s,x\n", assembler_address_expr(dst.expr, buffer, sizeof(buffer)));
   else if (!emit_store_a_to_direct_byte_lvalue(ctx, &dst.lv))
      error_unreachable("validated mapped byte destination failed");
   return true;
}

//! @brief Keep both bytes of a symbolic mapped exchange in A/Y.
//! The indexed form writes the outgoing value first; the scalar form leaves
//! the outgoing value in Y after updating ordinary RAM first.
bool compile_mapped_u8_exchange(Context *ctx, ASTNode *ordinary, ASTNode *read, ASTNode *write,
                                int max_x, bool generate) {
   char read_operand[384], write_operand[384], buffer[256];
   LValueRef src, dst;
   DirectByteOperand cell;
   const char *address;
   bool indexed = max_x >= 0;
   if (classify_incdec_lvalue_expr(ordinary, NULL, NULL) ||
       !classify_mapped_u8_address(ctx, read, false, indexed, max_x, &src, read_operand, sizeof(read_operand)) ||
       !classify_mapped_u8_address(ctx, write, true, indexed, max_x, &dst, write_operand, sizeof(write_operand)) ||
       !classify_direct_u8_value_operand(ctx, ordinary, &cell) ||
       !direct_byte_operand_is_plain_uint8(&cell) || !cell.symbol_backed ||
       cell.lv.indirect || cell.lv.is_ref || cell.lv.is_absolute_ref || cell.lv.is_address_view ||
       cell.lv.is_swapram || cell.lv.read_expr || cell.lv.write_expr ||
       (indexed ? (!cell.indexed_x || cell.offset || max_x >=
                    declarator_storage_size(cell.lv.base_type, cell.lv.base_declarator)) :
                  (!cell.direct_memory || cell.lv.needs_runtime_address))) return false;
   if (!generate) return true;
   require_lvalue_readable(&src);
   require_lvalue_writable(&dst);
   require_lvalue_readable(&cell.lv);
   require_lvalue_writable(&cell.lv);
   address = assembler_address_expr(cell.expr, buffer, sizeof(buffer));
   emit_lvalue_semantic_use(ctx, &cell.lv, "read");
   if (indexed) {
      emit(&es_code, "    lda %s,x\n    ldy %s\n    sta %s\n    tya\n",
           address, read_operand, write_operand);
      emit_lvalue_semantic_use(ctx, &cell.lv, "write");
      emit(&es_code, "    sta %s,x\n", address);
   }
   else {
      emit_fixed_address_op("ldy", address, cell.offset);
      emit(&es_code, "    lda %s\n", read_operand);
      emit_lvalue_semantic_use(ctx, &cell.lv, "write");
      emit_fixed_address_op("sta", address, cell.offset);
      emit(&es_code, "    sty %s\n", write_operand);
   }
   return true;
}

//! @brief Compare a bounded mapped read to an ordinary byte using a live X.
bool compile_mapped_u8_compare(Context *ctx, ASTNode *test, int max_x, const char *label) {
   char operand[384];
   LValueRef lhs;
   DirectByteOperand rhs;
   test = (ASTNode *)unwrap_expr_node(test);
   if (max_x < 0 || !test || test->count != 2 || (strcmp(test->name, "==") && strcmp(test->name, "!=")) ||
       !classify_mapped_u8_address(ctx, test->children[0], false, true, max_x,
                                   &lhs, operand, sizeof(operand)) ||
       !classify_direct_u8_value_operand(ctx, test->children[1], &rhs) ||
       !direct_byte_operand_is_plain_uint8(&rhs) || !direct_byte_operand_is_alu_memory(&rhs) ||
       rhs.indexed_x || rhs.lv.is_absolute_ref || rhs.lv.is_ref || rhs.lv.is_swapram ||
       rhs.lv.is_address_view || rhs.lv.indirect || rhs.lv.needs_runtime_address) return false;
   if (!label) return true;
   require_lvalue_readable(&lhs);
   emit(&es_code, "    lda %s\n", operand);
   if (!emit_alu_direct_byte_operand(ctx, "cmp", &rhs))
      error_unreachable("validated mapped compare operand failed");
   emit(&es_code, "    %s %s\n", !strcmp(test->name, "==") ? "beq" : "bne", label);
   return true;
}

//! @brief Load an invariant fill byte once, then store from X down to zero.
//! The mapped indexed-store classifier proves both bounds and dummy-read safety.
bool compile_mapped_u8_fill(Context *ctx, ASTNode *stmt, int first, const char *label) {
   char operand[384];
   LValueRef dst;
   unsigned char value;
   stmt = (ASTNode *)unwrap_expr_node(stmt);
   if (!stmt || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
       !stmt->children[0]->strval || strcmp(stmt->children[0]->strval, ":=") ||
       !classify_mapped_u8_address(ctx, stmt->children[1], true, true, first,
                                   &dst, operand, sizeof(operand)) ||
       type_is_bcd_integer(expr_value_type(stmt->children[2], ctx)) ||
       !eval_direct_byte_constant(stmt->children[2], dst.type, &value)) return false;

   require_lvalue_writable(&dst);
   emit_statement_source_marker(stmt);
   emit(&es_code, "    lda #$%02x\n    ldx #$%02x\n%s:\n    sta %s\n    dex\n    bpl %s\n",
        (unsigned)value, (unsigned)first, label, operand, label);
   return true;
}

//! @brief Store one relocatable address directly into an ordinary unsigned word.
static bool compile_direct_u16_address_assignment(Context *ctx, ASTNode *target,
                                                   ASTNode *rhs) {
   LValueRef dst;
   ASTNode *value_expr;
   const ASTNode *cast_type;
   const ASTNode *cast_decl;
   InitConstValue value = {0};
   char symbol[256];
   char expr_buf[256];
   char address_buf[512];
   const char *formatted;
   const char *address_expr;
   int byte_offset;

   rhs = (ASTNode *)unwrap_expr_node(rhs);
   if (!rhs || strcmp(rhs->name, "cast") || rhs->count != 2 ||
       !resolve_ref_argument_lvalue(ctx, target, &dst) || dst.size != 2 ||
       dst.is_bitfield || dst.is_absolute_ref || dst.is_ref || dst.is_swapram ||
       dst.indirect || dst.needs_runtime_address || dst.offset < 0 || dst.offset == INT_MAX ||
       !type_is_unsigned_integer(dst.type) || type_is_bcd_integer(dst.type) ||
       declarator_pointer_depth(dst.declarator) || declarator_array_count(dst.declarator)) {
      return false;
   }
   if (dst.is_global || dst.is_static || dst.is_zeropage) {
      if (!direct_lvalue_base_symbol(ctx, &dst, symbol, sizeof(symbol))) return false;
   }
   else snprintf(symbol, sizeof(symbol), "%s", compiler_scratch_active_symbol());
   cast_type = cast_expr_target_type(rhs);
   cast_decl = cast_expr_target_declarator(rhs);
   if (!cast_type || type_size_from_node(cast_type) != 2 ||
       declarator_pointer_depth(cast_decl) != 0 || type_is_signed_integer(cast_type) ||
       type_is_bcd_integer(cast_type)) {
      return false;
   }
   value_expr = (ASTNode *)unwrap_expr_node(rhs->children[1]);
   if (!value_expr || !eval_constant_initializer_expr(value_expr, &value) ||
       value.kind != INIT_CONST_ADDRESS || !value.symbol) {
      return false;
   }

   formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));
   address_expr = assembler_address_expr(value.symbol, address_buf, sizeof(address_buf));
   byte_offset = dst.offset;
   require_lvalue_writable(&dst);
   emit_lvalue_semantic_use(ctx, &dst, "write");
   emit(&es_code, "    lda #<{%s + %lld}\n", address_expr, value.addend);
   if (byte_offset == 0) emit(&es_code, "    sta %s\n", formatted);
   else emit(&es_code, "    sta %s + %d\n", formatted, byte_offset);
   emit(&es_code, "    lda #>{%s + %lld}\n", address_expr, value.addend);
   emit(&es_code, "    sta %s + %d\n", formatted, byte_offset + 1);
   return true;
}

//! @brief Lower a byte-array store without constructing a runtime lvalue pointer.
static bool same_direct_u8_scalar_index(Context *ctx, ASTNode *a, ASTNode *b);

static bool compile_direct_u8_array_assignment(Context *ctx, ASTNode *target,
                                               ASTNode *rhs) {
   LValueRef dst;
   ASTNode *index;
   char symbol[256];
   char expr_buf[256];
   const char *formatted;
   int x_delta = 0;

   index = direct_single_subscript_expr(target);
   if (!index || !resolve_ref_argument_lvalue(ctx, target, &dst) ||
       dst.size != 1 || dst.is_bitfield || dst.is_absolute_ref || dst.is_ref ||
       dst.object_is_const || declarator_array_count(dst.base_declarator) <= 0 ||
       declarator_first_element_size(dst.base_type, dst.base_declarator) != 1 ||
       !direct_lvalue_base_symbol(ctx, &dst, symbol, sizeof(symbol)) ||
       !direct_u8_expr_supported(ctx, rhs)) {
      return false;
   }
   formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));

   {
      long long index_value;
      if (expr_is_integer_constant_expr(index, &index_value) && index_value >= 0) {
         if (!compile_direct_u8_expr_to_a(ctx, rhs)) return false;
         emit_lvalue_semantic_use(ctx, &dst, "write");
         emit_store_a_to_expr_address(formatted, dst.base_offset + (int)index_value);
         return true;
      }
   }

   /* A literal RHS cannot clobber an index register.  Load the runtime index
      first and then the literal, rather than parking the literal in arg0 while
      evaluating the index. */
   {
      unsigned char value;
      if (eval_direct_byte_constant(rhs, dst.type, &value)) {
         char reg = direct_u8_array_index_register(ctx, index);
         if (!compile_direct_u8_expr_to_index_register(ctx, index, reg)) return false;
         emit(&es_code, "    lda #$%02x\n", (unsigned int)value);
         emit_lvalue_semantic_use(ctx, &dst, "write");
         if (dst.base_offset == 0)
            emit(&es_code, "    sta %s,%c\n", formatted, reg);
         else
            emit(&es_code, "    sta %s + %d,%c\n", formatted, dst.base_offset, reg);
         return true;
      }
   }

   /* `dst[i] := src[i]` needs only one index load.  The generic path used X
      for the read, saved A in arg0, then loaded the identical index into Y for
      the write. */
   {
      ASTNode *src_index = direct_single_subscript_expr(rhs);
      LValueRef src;
      char src_symbol[256];
      char src_buf[256];
      const char *src_formatted;
      char reg = direct_u8_array_index_register(ctx, index);
      if (src_index && same_direct_u8_scalar_index(ctx, index, src_index) &&
          resolve_ref_argument_lvalue(ctx, rhs, &src) && src.size == 1 &&
          !src.is_bitfield && !src.is_absolute_ref && !src.is_ref &&
          !src.object_is_const && declarator_array_count(src.base_declarator) > 0 &&
          declarator_first_element_size(src.base_type, src.base_declarator) == 1 &&
          direct_lvalue_base_symbol(ctx, &src, src_symbol, sizeof(src_symbol)) &&
           compile_direct_u8_expr_to_index_register(ctx, index, reg)) {
         src_formatted = assembler_address_expr(src_symbol, src_buf, sizeof(src_buf));
         emit_lvalue_semantic_use(ctx, &src, "read");
         if (src.base_offset == 0)
            emit(&es_code, "    lda %s,%c\n", src_formatted, reg);
         else
            emit(&es_code, "    lda %s + %d,%c\n", src_formatted, src.base_offset, reg);
         emit_lvalue_semantic_use(ctx, &dst, "write");
         if (dst.base_offset == 0)
            emit(&es_code, "    sta %s,%c\n", formatted, reg);
         else
            emit(&es_code, "    sta %s + %d,%c\n", formatted, dst.base_offset, reg);
         return true;
      }
   }

   if (direct_register_x_index(ctx, index, &x_delta) && x_delta <= 1) {
      if (!compile_direct_u8_expr_to_a(ctx, rhs)) {
         return false;
      }
      emit_lvalue_semantic_use(ctx, &dst, "write");
      if (x_delta == 1) emit(&es_code, "    inx\n");
      if (dst.base_offset == 0)
         emit(&es_code, "    sta %s,x\n", formatted);
      else
         emit(&es_code, "    sta %s + %d,x\n", formatted, dst.base_offset);
      if (x_delta == 1) emit(&es_code, "    dex\n");
      return true;
   }

   /* Generic byte index: hold the completed RHS in the existing runtime arg0
      byte while the index is evaluated into Y. This is runtime workspace, not
      function activation storage. */
   if (!compile_direct_u8_expr_to_a(ctx, rhs)) {
      return false;
   }
   emit(&es_code, "    sta arg0\n");
   if (!compile_direct_u8_expr_to_index_register(ctx, index, 'y')) {
      return false;
   }
   emit(&es_code, "    lda arg0\n");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   if (dst.base_offset == 0)
      emit(&es_code, "    sta %s,y\n", formatted);
   else
      emit(&es_code, "    sta %s + %d,y\n", formatted, dst.base_offset);
   return true;
}

//! @brief Update an ordinary byte without losing the live loop index.
static bool emit_direct_u8_indexed_incdec(Context *ctx, ASTNode *index,
                                         const char *base, int offset, bool increment) {
   int delta = 0;
   if (ctx && ctx->register_x_active) {
      /* NMOS 6502 has no INC/DEC abs,Y. The counted-loop proof admits i
         and i+1 here; for the latter, restore X immediately after the RMW. */
      if (!direct_register_x_index(ctx, index, &delta) || delta > 1) return false;
      if (delta) emit(&es_code, "    inx\n");
   }
   else if (!compile_direct_u8_expr_to_index_register(ctx, index, 'x')) return false;

   const char *op = increment ? "inc" : "dec";
   if (offset) emit(&es_code, "    %s %s + %d,x\n", op, base, offset);
   else emit(&es_code, "    %s %s,x\n", op, base);
   if (delta) emit(&es_code, "    dex\n");
   return true;
}

//! @brief Lower a discarded direct byte-array ++/-- without a runtime pointer.
static bool compile_direct_u8_array_incdec(Context *ctx, ASTNode *target, bool increment) {
   LValueRef dst;
   ASTNode *index;
   char symbol[256];
   char expr_buf[256];
   const char *formatted;

   if (!(index = direct_single_subscript_expr(target)) ||
       !resolve_lvalue(ctx, target, &dst) || dst.size != 1 ||
       dst.is_bitfield || dst.is_absolute_ref || dst.is_ref || dst.object_is_const ||
       type_is_signed_integer(dst.type) || type_is_bcd_integer(dst.type) ||
       declarator_array_count(dst.base_declarator) <= 0 ||
       declarator_first_element_size(dst.base_type, dst.base_declarator) != 1 ||
       !direct_lvalue_base_symbol(ctx, &dst, symbol, sizeof(symbol)) ||
       !direct_u8_expr_supported(ctx, index)) {
      return false;
   }

   formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));
   require_lvalue_readable(&dst);
   require_lvalue_writable(&dst);
   emit_lvalue_semantic_use(ctx, &dst, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");

   {
      long long index_value;
      if (expr_is_integer_constant_expr(index, &index_value) && index_value >= 0) {
         int offset = dst.base_offset + (int)index_value;
         if (offset == 0)
            emit(&es_code, increment ? "    inc %s\n" : "    dec %s\n", formatted);
         else
            emit(&es_code, increment ? "    inc %s + %d\n" : "    dec %s + %d\n",
                 formatted, offset);
         return true;
      }
   }

   return emit_direct_u8_indexed_incdec(ctx, index, formatted, dst.base_offset, increment);
}

//! @brief Describe one discarded direct byte-array ++/-- statement.
static bool classify_direct_u8_array_incdec_stmt(Context *ctx, ASTNode *stmt,
                                                  LValueRef *dst_out,
                                                  ASTNode **index_out,
                                                  bool *increment_out,
                                                  char *symbol,
                                                  size_t symbol_size) {
   ASTNode *expr = (ASTNode *)unwrap_expr_node(stmt);
   ASTNode *index;
   LValueRef dst;
   const char *op;

   if (!expr || strcmp(expr->name, "lvalue") || expr->count < 3 ||
       !expr->children[2] || expr->children[2]->kind != AST_IDENTIFIER ||
       !(op = expr->children[2]->strval) ||
       (strcmp(op, "pre++") && strcmp(op, "post++") &&
        strcmp(op, "pre--") && strcmp(op, "post--")) ||
       !(index = direct_single_subscript_expr(expr)) ||
       !resolve_lvalue(ctx, expr, &dst) || dst.size != 1 ||
       dst.is_bitfield || dst.is_absolute_ref || dst.is_ref || dst.object_is_const ||
       type_is_signed_integer(dst.type) || type_is_bcd_integer(dst.type) ||
       declarator_array_count(dst.base_declarator) <= 0 ||
       declarator_first_element_size(dst.base_type, dst.base_declarator) != 1 ||
       !direct_lvalue_base_symbol(ctx, &dst, symbol, symbol_size) ||
       !direct_u8_expr_supported(ctx, index)) {
      return false;
   }

   if (dst_out) *dst_out = dst;
   if (index_out) *index_out = index;
   if (increment_out) {
      *increment_out = !strcmp(op, "pre++") || !strcmp(op, "post++");
   }
   return true;
}

//! @brief Return whether two side-effect-free direct scalar byte indexes are identical.
static bool same_direct_u8_scalar_index(Context *ctx, ASTNode *a, ASTNode *b) {
   DirectByteOperand ao;
   DirectByteOperand bo;
   long long av;
   long long bv;

   a = (ASTNode *)unwrap_expr_node(a);
   b = (ASTNode *)unwrap_expr_node(b);
   if (!a || !b) return false;
   if (expr_is_integer_constant_expr(a, &av) && expr_is_integer_constant_expr(b, &bv)) {
      return av == bv;
   }

   ao = classify_direct_byte_operand(ctx, a, false);
   bo = classify_direct_byte_operand(ctx, b, false);
   if (!direct_byte_operand_is_plain_uint8(&ao) ||
       !direct_byte_operand_is_plain_uint8(&bo) ||
       ao.register_x || bo.register_x ||
       ao.lv.is_absolute_ref || bo.lv.is_absolute_ref) {
      return false;
   }
   if (ao.direct_memory != bo.direct_memory || ao.local_scratch != bo.local_scratch ||
       ao.offset != bo.offset) {
      return false;
   }
   if (ao.direct_memory) return !strcmp(ao.expr, bo.expr);
   if (ao.local_scratch) return ao.offset == bo.offset;
   return false;
}

//! @brief Lower `if (c) a[i]++/--; else a[i]++/--` with one shared X-index load.
//!
//! The generic lowering quite reasonably compiles each arm independently, but
//! on 6502 that duplicates the LDX needed by indexed INC/DEC.  For a pure byte
//! condition and the same side-effect-free scalar index in both arms, loading X
//! before evaluating the condition is semantics-preserving and saves one LDX.
bool compile_direct_u8_array_incdec_conditional(Context *ctx, ASTNode *cond,
                                                 ASTNode *then_stmt,
                                                 ASTNode *else_stmt) {
   LValueRef then_dst;
   LValueRef else_dst;
   ASTNode *then_index = NULL;
   ASTNode *else_index = NULL;
   bool then_increment = false;
   bool else_increment = false;
   char then_symbol[256];
   char else_symbol[256];
   char expr_buf[256];
   const char *formatted;
   const char *false_label = NULL;
   const char *end_label = NULL;

   if (!ctx || ctx->register_x_active || !cond || !then_stmt || !else_stmt ||
       !direct_u8_expr_supported(ctx, cond) ||
       !classify_direct_u8_array_incdec_stmt(ctx, then_stmt, &then_dst, &then_index,
                                             &then_increment, then_symbol,
                                             sizeof(then_symbol)) ||
       !classify_direct_u8_array_incdec_stmt(ctx, else_stmt, &else_dst, &else_index,
                                             &else_increment, else_symbol,
                                             sizeof(else_symbol)) ||
       strcmp(then_symbol, else_symbol) ||
       then_dst.base_offset != else_dst.base_offset ||
       !same_direct_u8_scalar_index(ctx, then_index, else_index)) {
      return false;
   }

   /* A constant index has no duplicated register load to save; leave it to the
      ordinary lowering so this optimization stays narrowly about runtime X. */
   {
      long long index_value;
      if (expr_is_integer_constant_expr(then_index, &index_value)) return false;
   }

   false_label = next_label("u8_indexed_if_false");
   end_label = next_label("u8_indexed_if_end");
   if (!false_label || !end_label) {
      free((void *)false_label);
      free((void *)end_label);
      return false;
   }

   if (!compile_direct_u8_expr_to_index_register(ctx, then_index, 'x') ||
       !compile_condition_branch_false(cond, ctx, false_label)) {
      free((void *)false_label);
      free((void *)end_label);
      return false;
   }

   formatted = assembler_address_expr(then_symbol, expr_buf, sizeof(expr_buf));
   require_lvalue_readable(&then_dst);
   require_lvalue_writable(&then_dst);
   emit_lvalue_semantic_use(ctx, &then_dst, "read");
   emit_lvalue_semantic_use(ctx, &then_dst, "write");
   if (then_dst.base_offset == 0)
      emit(&es_code, then_increment ? "    inc %s,x\n" : "    dec %s,x\n", formatted);
   else
      emit(&es_code, then_increment ? "    inc %s + %d,x\n" : "    dec %s + %d,x\n",
           formatted, then_dst.base_offset);
   emit(&es_code, "    jmp %s\n", end_label);
   emit(&es_code, "%s:\n", false_label);
   if (else_dst.base_offset == 0)
      emit(&es_code, else_increment ? "    inc %s,x\n" : "    dec %s,x\n", formatted);
   else
      emit(&es_code, else_increment ? "    inc %s + %d,x\n" : "    dec %s + %d,x\n",
           formatted, else_dst.base_offset);
   emit(&es_code, "%s:\n", end_label);

   free((void *)false_label);
   free((void *)end_label);
   return true;
}

//! @brief Lower a direct runtime-indexed byte-array compound update by a constant.
static bool compile_direct_u8_array_constant_update(Context *ctx, ASTNode *target,
                                                    const char *op, ASTNode *rhs) {
   LValueRef dst;
   ASTNode *index;
   char symbol[256];
   char expr_buf[256];
   const char *formatted;
   unsigned char value;

   if (!op || (strcmp(op, "+=") && strcmp(op, "-=")) ||
       !(index = direct_single_subscript_expr(target)) ||
       !resolve_ref_argument_lvalue(ctx, target, &dst) || dst.size != 1 ||
       dst.is_bitfield || dst.is_absolute_ref || dst.is_ref || dst.object_is_const ||
       type_is_signed_integer(dst.type) || type_is_bcd_integer(dst.type) ||
       declarator_array_count(dst.base_declarator) <= 0 ||
       declarator_first_element_size(dst.base_type, dst.base_declarator) != 1 ||
       !direct_lvalue_base_symbol(ctx, &dst, symbol, sizeof(symbol)) ||
       !direct_u8_expr_supported(ctx, index) ||
       !eval_direct_byte_constant(rhs, dst.type, &value)) {
      return false;
   }

   formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));
   {
      long long index_value;
      if (expr_is_integer_constant_expr(index, &index_value) && index_value >= 0) {
         int offset = dst.base_offset + (int)index_value;
         emit_lvalue_semantic_use(ctx, &dst, "read");
         emit_lvalue_semantic_use(ctx, &dst, "write");
         if (value == 1) {
            if (offset == 0)
               emit(&es_code, !strcmp(op, "+=") ? "    inc %s\n" : "    dec %s\n", formatted);
            else
               emit(&es_code, !strcmp(op, "+=") ? "    inc %s + %d\n" : "    dec %s + %d\n",
                    formatted, offset);
            return true;
         }
         emit_load_a_from_expr_address(formatted, offset);
         if (value != 0) {
            emit(&es_code, !strcmp(op, "+=") ? "    clc\n    adc #$%02x\n" :
                                               "    sec\n    sbc #$%02x\n",
                 (unsigned int) value);
         }
         emit_store_a_to_expr_address(formatted, offset);
         return true;
      }
   }
   emit_lvalue_semantic_use(ctx, &dst, "read");
   emit_lvalue_semantic_use(ctx, &dst, "write");
   if (value == 1) {
       return emit_direct_u8_indexed_incdec(ctx, index, formatted, dst.base_offset,
                                            !strcmp(op, "+="));
   }
   {
      int x_delta = 0;
      if (direct_register_x_index(ctx, index, &x_delta)) {
         int offset = dst.base_offset + x_delta;
         if (offset == 0)
            emit(&es_code, "    lda %s,x\n", formatted);
         else
            emit(&es_code, "    lda %s + %d,x\n", formatted, offset);
         if (value != 0) {
            emit(&es_code, !strcmp(op, "+=") ? "    clc\n    adc #$%02x\n" :
                                               "    sec\n    sbc #$%02x\n",
                 (unsigned int)value);
         }
         if (offset == 0)
            emit(&es_code, "    sta %s,x\n", formatted);
         else
            emit(&es_code, "    sta %s + %d,x\n", formatted, offset);
         return true;
      }
   }
   if (!compile_direct_u8_expr_to_index_register(ctx, index, 'y')) {
      return false;
   }
   if (dst.base_offset == 0)
      emit(&es_code, "    lda %s,y\n", formatted);
   else
      emit(&es_code, "    lda %s + %d,y\n", formatted, dst.base_offset);
   if (value != 0) {
      emit(&es_code, !strcmp(op, "+=") ? "    clc\n    adc #$%02x\n" :
                                         "    sec\n    sbc #$%02x\n",
           (unsigned int) value);
   }
   if (dst.base_offset == 0)
      emit(&es_code, "    sta %s,y\n", formatted);
   else
      emit(&es_code, "    sta %s + %d,y\n", formatted, dst.base_offset);
   return true;
}

//! @brief Lower a direct byte assignment whose RHS stays entirely in A/Y.
static bool compile_direct_u8_expression_assignment(Context *ctx, ASTNode *target,
                                                    ASTNode *rhs) {
   DirectByteOperand dst = classify_direct_byte_operand(ctx, target, false);

   if (!direct_byte_operand_is_plain_uint8(&dst) || dst.lv.is_absolute_ref ||
       !direct_u8_expr_supported(ctx, rhs) ||
       !compile_direct_u8_expr_to_a(ctx, rhs)) {
      return false;
   }
   return emit_store_a_to_direct_byte_operand(&dst);
}

//! @brief Lower direct pointer assignment from an ordinary array decay.
static bool compile_direct_pointer_array_assignment(Context *ctx, ASTNode *target,
                                                    ASTNode *rhs) {
   LValueRef dst;
   LValueRef src;
   ASTNode *urhs = (ASTNode *) unwrap_expr_node(rhs);
   ContextEntry dst_entry;
   char dst_symbol[256];
   char src_symbol[256];
   char dst_buf[256];
   char src_buf[256];
   const char *dst_fmt;
   const char *src_fmt;
   bool suppress_low;

   if (!resolve_lvalue(ctx, target, &dst) || dst.is_bitfield || dst.indirect ||
       dst.needs_runtime_address || dst.is_absolute_ref || dst.size != 2 ||
       declarator_pointer_depth(dst.declarator) != 1 || !urhs ||
       strcmp(urhs->name, "lvalue") || direct_single_subscript_expr(urhs) ||
       !resolve_ref_argument_lvalue(ctx, urhs, &src) || src.is_absolute_ref ||
       src.indirect || src.needs_runtime_address ||
       declarator_pointer_depth(src.declarator) != 0 ||
       declarator_array_count(src.declarator) <= 0 ||
       !direct_lvalue_base_symbol(ctx, &src, src_symbol, sizeof(src_symbol))) {
      return false;
   }
   dst_entry = (ContextEntry){ .name = dst.name, .type = dst.type,
      .declarator = dst.declarator, .is_static = dst.is_static,
      .is_zeropage = dst.is_zeropage, .is_global = dst.is_global,
      .offset = dst.offset, .size = dst.size };
   if (!entry_symbol_name(ctx, &dst_entry, dst_symbol, sizeof(dst_symbol))) {
      return false;
   }
   dst_fmt = assembler_address_expr(dst_symbol, dst_buf, sizeof(dst_buf));
   src_fmt = assembler_address_expr(src_symbol, src_buf, sizeof(src_buf));
   suppress_low = ctx && ctx->suppress_page_pointer_low_name && dst.name &&
      !strcmp(ctx->suppress_page_pointer_low_name, dst.name) &&
      direct_lvalue_is_page_base(&src);
   emit_lvalue_semantic_use(ctx, &src, "read");
   if (!suppress_low) {
      emit(&es_code, "    lda #<{%s + %d}\n", src_fmt, src.base_offset);
      emit(&es_code, "    sta %s + %d\n", dst_fmt, dst.offset);
   }
   emit(&es_code, "    lda #>{%s + %d}\n", src_fmt, src.base_offset);
   emit(&es_code, "    sta %s + %d\n", dst_fmt, dst.offset + 1);
   return true;
}

//! @brief Lower direct byte-pointer +=/-= a simple unsigned-byte expression.
static bool compile_direct_pointer_u8_update(Context *ctx, ASTNode *target,
                                             const char *op, ASTNode *rhs) {
   LValueRef dst;
   ContextEntry entry;
   char symbol[256];
   char expr_buf[256];
   const char *formatted;
   const char *done;
   int elem_size;
   int rhs_min = 0;
   int rhs_max = 255;
   bool have_range;

   if (!op || (strcmp(op, "+=") && strcmp(op, "-=")) ||
       !resolve_lvalue(ctx, target, &dst) || dst.is_bitfield || dst.indirect ||
       dst.needs_runtime_address || dst.is_absolute_ref || dst.size != 2 ||
       declarator_pointer_depth(dst.declarator) != 1 ||
       !direct_u8_expr_supported(ctx, rhs)) {
      return false;
   }
   elem_size = declarator_first_element_size(dst.type, dst.declarator);
   if (elem_size != 1) {
      return false;
   }
   entry = (ContextEntry){ .name = dst.name, .type = dst.type,
      .declarator = dst.declarator, .is_static = dst.is_static,
      .is_zeropage = dst.is_zeropage, .is_global = dst.is_global,
      .offset = dst.offset, .size = dst.size };
   if (!entry_symbol_name(ctx, &entry, symbol, sizeof(symbol))) {
      return false;
   }
   formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));
   have_range = direct_u8_expr_range(ctx, rhs, &rhs_min, &rhs_max);
   if (!compile_direct_u8_expr_to_a(ctx, rhs)) {
      return false;
   }
   if (ctx && ctx->pointer_low_range_known && ctx->pointer_low_range_name && dst.name &&
       !strcmp(ctx->pointer_low_range_name, dst.name) && have_range) {
      if (!strcmp(op, "+=") && ctx->pointer_low_range_max + rhs_max <= 255) {
         if (ctx->pointer_low_range_min == 0 && ctx->pointer_low_range_max == 0) {
            emit(&es_code, "    sta %s + %d\n", formatted, dst.offset);
         }
         else {
            emit(&es_code, "    clc\n");
            emit(&es_code, "    adc %s + %d\n", formatted, dst.offset);
            emit(&es_code, "    sta %s + %d\n", formatted, dst.offset);
         }
         ctx->pointer_low_range_min += rhs_min;
         ctx->pointer_low_range_max += rhs_max;
         return true;
      }
      if (!strcmp(op, "-=") && ctx->pointer_low_range_min >= rhs_max) {
         emit(&es_code, "    sta arg0\n");
         emit(&es_code, "    lda %s + %d\n", formatted, dst.offset);
         emit(&es_code, "    sec\n    sbc arg0\n");
         emit(&es_code, "    sta %s + %d\n", formatted, dst.offset);
         ctx->pointer_low_range_min -= rhs_max;
         ctx->pointer_low_range_max -= rhs_min;
         return true;
      }
   }
   if (ctx && ctx->pointer_low_range_name && dst.name && !strcmp(ctx->pointer_low_range_name, dst.name)) {
      ctx->pointer_low_range_known = false;
      ctx->pointer_low_range_name = NULL;
   }
   if (!strcmp(op, "+=")) {
      emit(&es_code, "    clc\n");
      emit(&es_code, "    adc %s + %d\n", formatted, dst.offset);
      emit(&es_code, "    sta %s + %d\n", formatted, dst.offset);
      done = next_label("ptr_u8_add_done");
      if (!done) return false;
      emit(&es_code, "    bcc %s\n", done);
      emit(&es_code, "    inc %s + %d\n", formatted, dst.offset + 1);
   }
   else {
      emit(&es_code, "    sta arg0\n");
      emit(&es_code, "    lda %s + %d\n", formatted, dst.offset);
      emit(&es_code, "    sec\n    sbc arg0\n");
      emit(&es_code, "    sta %s + %d\n", formatted, dst.offset);
      done = next_label("ptr_u8_sub_done");
      if (!done) return false;
      emit(&es_code, "    bcs %s\n", done);
      emit(&es_code, "    dec %s + %d\n", formatted, dst.offset + 1);
   }
   emit(&es_code, "%s:\n", done);
   free((void *) done);
   return true;
}

//! @brief Lower a direct byte truth or constant-mask test without expression scratch.
static bool compile_direct_u8_test_branch_false(ASTNode *expr, Context *ctx,
                                                const char *false_label,
                                                bool invert) {
   DirectByteOperand operand;
   ASTNode *constant_expr = NULL;
   unsigned char mask = 0xff;

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr) {
      return false;
   }
   if (expr->count == 2 && !strcmp(expr->name, "&")) {
      DirectByteOperand left = classify_direct_byte_operand(ctx, expr->children[0], false);
      DirectByteOperand right = classify_direct_byte_operand(ctx, expr->children[1], false);

      if (direct_byte_operand_is_plain_uint8(&left)) {
         operand = left;
         constant_expr = expr->children[1];
      }
      else if (direct_byte_operand_is_plain_uint8(&right)) {
         operand = right;
         constant_expr = expr->children[0];
      }
      else {
         /* A runtime-indexed byte expression is not a DirectByteOperand because
            it has no fixed address, but the direct expression lowerer can still
            keep it entirely in A/Y.  Let that path handle the complete test
            instead of falling through to generic pointer/scratch lowering. */
         if (!compile_direct_u8_expr_to_a_nz(ctx, expr)) {
            return false;
         }
         emit(&es_code, invert ? "    bne %s\n" : "    beq %s\n", false_label);
         return true;
      }
      if (!eval_direct_byte_constant(constant_expr, operand.lv.type, &mask)) {
         return false;
      }
   }
   else {
      operand = classify_direct_byte_operand(ctx, expr, false);
      if (!direct_byte_operand_is_plain_uint8(&operand)) {
         if (!compile_direct_u8_expr_to_a_nz(ctx, expr)) {
            return false;
         }
         emit(&es_code, invert ? "    bne %s\n" : "    beq %s\n", false_label);
         return true;
      }
   }

   /* BIT exposes memory bits 6/7 directly in V/N without destroying A.
      Ordinary direct storage only: never change hardware/ref read semantics. */
   if ((mask == 0x40 || mask == 0x80) && operand.direct_memory &&
       operand.symbol_backed && !operand.lv.is_ref && !operand.lv.is_absolute_ref) {
      char buffer[256];
      const char *address = assembler_address_expr(operand.expr, buffer, sizeof(buffer));
      require_lvalue_readable(&operand.lv);
      emit_lvalue_semantic_use(ctx, &operand.lv, "read");
      if (operand.offset) emit(&es_code, "    bit %s + %d\n", address, operand.offset);
      else emit(&es_code, "    bit %s\n", address);
      emit(&es_code, "    %s %s\n", mask == 0x40 ? (invert ? "bvs" : "bvc") :
           (invert ? "bmi" : "bpl"), false_label);
      return true;
   }
   if (!emit_load_direct_byte_operand(ctx, &operand)) {
      return false;
   }
   /* A truth test of bit 7 can branch directly on N.  Besides being two
      bytes smaller than AND #$80 + BEQ/BNE, this is exactly the natural
      6502 lowering of byte & 0x80 and preserves all source semantics. */
   if (mask == 0x80) {
      emit(&es_code, invert ? "    bmi %s\n" : "    bpl %s\n", false_label);
      return true;
   }
   /* Bit zero is the carry out of LSR, so byte & 1 needs no AND. */
   if (mask == 0x01) {
      emit(&es_code, "    lsr\n");
      emit(&es_code, invert ? "    bcs %s\n" : "    bcc %s\n", false_label);
      return true;
   }
   if (mask != 0xff) {
      emit(&es_code, "    and #$%02x\n", (unsigned int) mask);
   }
   emit(&es_code, invert ? "    bne %s\n" : "    beq %s\n", false_label);
   return true;
}

//! @brief Compare A against a direct byte memory operand.
static bool emit_cmp_direct_byte_operand(Context *ctx, const DirectByteOperand *op) {
   char asm_expr[256];
   const char *formatted;

   if (!op || !op->valid) {
      return false;
   }
   emit_lvalue_semantic_use(ctx, &op->lv, "read");
   if (op->immediate) {
      emit(&es_code, "    cmp #$%02llx\n", (unsigned long long) (unsigned char) (op->immediate_value));
      return true;
   }
   if (op->direct_memory) {
      formatted = assembler_address_expr(op->expr, asm_expr, sizeof(asm_expr));
      if (op->offset == 0) {
         emit(&es_code, "    cmp %s\n", formatted);
      }
      else {
         emit(&es_code, "    cmp %s + %d\n", formatted, op->offset);
      }
      return true;
   }
   if (op->local_scratch) {
      emit_fixed_address_op("cmp", compiler_scratch_active_symbol(), op->offset);
      return true;
   }
   /* ptr0 must already have been prepared before loading A. */
   emit(&es_code, "    ldy #0\n");
   emit(&es_code, "    cmp (ptr0),y\n");
   return true;
}

//! @brief Prove a direct array comparison index is byte-sized without truncation.
//! Integer-promoted sums/products must keep their full index, while byte masks
//! have a mathematically bounded result even after integer promotion.
static bool direct_u8_compare_array_index(Context *ctx, ASTNode *expr) {
   ASTNode *index = (ASTNode *)unwrap_expr_node(direct_single_subscript_expr(expr));
   const ASTNode *type;
   long long value;
   if (!index || !direct_u8_expr_supported(ctx, index)) return false;
   if (expr_is_integer_constant_expr(index, &value)) return value >= 0 && value <= 255;
   type = expr_value_type(index, ctx);
   if (type && type_size_from_node(type) == 1 && !type_is_signed_integer(type) &&
       !type_is_bcd_integer(type) &&
       declarator_pointer_depth(expr_value_declarator(index, ctx)) == 0) return true;
   if (index->count == 2 && !strcmp(index->name, "&") &&
       expr_is_integer_constant_expr(index->children[1], &value) && value >= 0 && value <= 255) {
      type = expr_value_type(index->children[0], ctx);
      return type && type_size_from_node(type) == 1 && !type_is_signed_integer(type) &&
         !type_is_bcd_integer(type) &&
         declarator_pointer_depth(expr_value_declarator(index->children[0], ctx)) == 0;
   }
   return false;
}

//! @brief Classify an explicitly extracted byte of ordinary unsigned storage.
//! `(uint8_t)(word >> 8*k)` needs only one read of the selected byte. Restrict
//! this comparison operand to direct RAM/ROM; hardware, refs and side effects
//! must retain normal evaluation and its full access behavior.
static DirectByteOperand classify_direct_extracted_u8_operand(Context *ctx, ASTNode *expr) {
   DirectByteOperand out = {0};
   ASTNode *shift;
   const ASTNode *target_type;
   const ASTNode *target_decl;
   LValueRef lv;
   long long bits;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "cast") || expr->count < 2) return out;
   target_type = cast_expr_target_type(expr);
   target_decl = cast_expr_target_declarator(expr);
   if (!target_type || type_size_from_node(target_type) != 1 ||
       !type_is_unsigned_integer(target_type) || type_is_bcd_integer(target_type) ||
       declarator_pointer_depth(target_decl) != 0) return out;
   shift = (ASTNode *)unwrap_expr_node(expr->children[1]);
   if (!shift || shift->count != 2 || strcmp(shift->name, ">>") ||
       !expr_is_integer_constant_expr(shift->children[1], &bits) ||
       bits < 0 || bits % 8 ||
       !resolve_ref_argument_lvalue(ctx, shift->children[0], &lv) ||
       lv.size < 2 || lv.size > 4 || bits >= lv.size * 8 ||
       lv.is_bitfield || lv.is_absolute_ref || lv.is_ref || lv.is_swapram ||
       lv.indirect || lv.needs_runtime_address ||
       !type_is_unsigned_integer(lv.type) || type_is_bcd_integer(lv.type) ||
       declarator_pointer_depth(lv.declarator) != 0 ||
       !direct_lvalue_base_symbol(ctx, &lv, out.expr, sizeof(out.expr))) return out;
   out.lv = lv;
   out.lv.offset += (int)(bits / 8);
   out.lv.size = 1;
   out.offset = out.lv.offset;
   out.valid = true;
   out.direct_memory = true;
   out.symbol_backed = true;
   return out;
}

//! @brief Emit the false branch for an unsigned byte comparison, if eligible.
static bool compile_direct_u8_compare_branch_false(ASTNode *expr, Context *ctx,
                                                   const char *false_label) {
   DirectByteOperand lhs;
   DirectByteOperand rhs;
   ASTNode *lhs_expr;
   ASTNode *rhs_expr;
   const ASTNode *lhs_type;
   LValueRef lhs_array;
   char lhs_array_symbol[256];
   bool lhs_direct_expr = false;
   bool lhs_bounded_mask = false;
   bool lhs_direct_array = false;
   bool lhs_byte_slice = false;
   const char *op;
   bool rhs_immediate = false;
   InitConstValue rhs_constant = {0};
   unsigned char rhs_encoded = 0;
   unsigned char compare_encoded = 0;

   if (!expr || expr->count != 2) {
      return false;
   }
   op = expr->name;
   if (strcmp(op, "==") && strcmp(op, "!=") && strcmp(op, "<") &&
       strcmp(op, ">") && strcmp(op, "<=") && strcmp(op, ">=")) {
      return false;
   }

   lhs_expr = (ASTNode *) unwrap_expr_node(expr->children[0]);
   lhs = classify_direct_byte_operand(ctx, lhs_expr, false);
   if (!lhs.valid) lhs_byte_slice = classify_direct_u8_byte_slice(ctx, lhs_expr, &lhs);
   if (!lhs.valid) {
      lhs_type = expr_value_type(lhs_expr, ctx);
      /* Integer promotion widens `byte & mask`, but its mathematical result
         still fits a byte. Do not extend this to truncating sums/products. */
      if (lhs_expr && lhs_expr->count == 2 && !strcmp(lhs_expr->name, "&")) {
         long long mask;
         const ASTNode *value_type = expr_value_type(lhs_expr->children[0], ctx);
         const ASTNode *value_decl = expr_value_declarator(lhs_expr->children[0], ctx);
         lhs_bounded_mask = value_type && type_size_from_node(value_type) == 1 &&
            !type_is_signed_integer(value_type) && !type_is_bcd_integer(value_type) &&
            declarator_pointer_depth(value_decl) == 0 &&
            expr_is_integer_constant_expr(lhs_expr->children[1], &mask) &&
            !type_is_bcd_integer(expr_value_type(lhs_expr->children[1], ctx)) &&
            mask >= 0 && mask <= 255 && direct_u8_expr_supported(ctx, lhs_expr);
         if (lhs_bounded_mask) lhs_type = value_type;
      }
      /* Keep subscript lvalues on their dedicated path.  In particular a
         pointer local may live in ordinary BSS, while 6502 (zp),Y requires the
         pointer storage itself to be zero-page; the generic lvalue lowering
         copies such pointers through ptr0 before indirect access. */
      if (!direct_single_subscript_expr(lhs_expr) &&
          lhs_type && type_size_from_node(lhs_type) == 1 &&
          !type_is_signed_integer(lhs_type) && !type_is_bcd_integer(lhs_type) &&
          direct_u8_expr_supported(ctx, lhs_expr)) {
         /* The direct byte-expression lowerer can already keep masks, shifts,
            and other side-effect-free unsigned-byte expressions entirely in A.
            Let immediate comparisons consume that A value directly instead of
            manufacturing generic expression scratch merely because the lhs is
            not a single lvalue. */
         lhs_direct_expr = true;
      }
      else {
         if (!direct_single_subscript_expr(lhs_expr) ||
             !resolve_ref_argument_lvalue(ctx, lhs_expr, &lhs_array) ||
             lhs_array.size != 1 || lhs_array.is_bitfield || lhs_array.is_absolute_ref ||
             lhs_array.is_ref ||
             !direct_u8_compare_array_index(ctx, lhs_expr) ||
             type_is_signed_integer(lhs_array.type) || type_is_bcd_integer(lhs_array.type) ||
             declarator_pointer_depth(lhs_array.base_declarator) > 0 ||
             declarator_array_count(lhs_array.base_declarator) <= 0 ||
             declarator_first_element_size(lhs_array.base_type, lhs_array.base_declarator) != 1 ||
             !direct_lvalue_base_symbol(ctx, &lhs_array, lhs_array_symbol, sizeof(lhs_array_symbol)) ||
             !direct_u8_expr_supported(ctx, lhs_expr)) {
            return false;
         }
         lhs_direct_expr = true;
         lhs_direct_array = true;
         lhs_type = expr_value_type(lhs_expr, ctx);
      }
   }
   else {
      lhs_type = lhs.lv.type;
   }

   rhs_expr = (ASTNode *) unwrap_expr_node(expr->children[1]);
   if (rhs_expr && eval_constant_initializer_expr_in_scope(rhs_expr, ctx, &rhs_constant) &&
       rhs_constant.kind == INIT_CONST_INT) {
      rhs_immediate = lhs_type && integer_value_fits_type(rhs_constant.i, lhs_type) &&
                      encode_integer_initializer_value(rhs_constant.i, &rhs_encoded,
                                                       1, lhs_type);
      if (!rhs_immediate) {
         return false;
      }
      if (lhs_direct_expr) {
         if (!compile_direct_u8_expr_to_a(ctx, lhs_expr)) {
            return false;
         }
      }
      else if (!emit_load_direct_byte_operand(ctx, &lhs)) {
         return false;
      }
      compare_encoded = rhs_encoded;
      if (ctx && ctx->register_x_active &&
          (!strcmp(op, ">") || !strcmp(op, "<=")) && rhs_encoded < 0xff) {
         compare_encoded = (unsigned char)(rhs_encoded + 1);
      }
      /* A direct byte-slice load or final byte bitwise ALU operation establishes Z from exactly the
         value being compared. Equality with zero needs no CMP; retain it for
         relational tests (which need carry) and other expression forms. In
         particular an A-preserving ternary can leave flags from its X test. */
      if (!(lhs_byte_slice && compare_encoded == 0 &&
            (!strcmp(op, "==") || !strcmp(op, "!="))) &&
          !(lhs_direct_expr && compare_encoded == 0 &&
            (!strcmp(op, "==") || !strcmp(op, "!=")) &&
            lhs_expr->count == 2 &&
            (!strcmp(lhs_expr->name, "&") || !strcmp(lhs_expr->name, "|") ||
             !strcmp(lhs_expr->name, "^")))) {
         emit(&es_code, "    cmp #$%02x\n", (unsigned int) compare_encoded);
      }
   }
   else {
      /* Keep byte-slice comparisons with an evaluated RHS on the snapshot
         path, preserving the source read before any RHS address effects. */
      if (lhs_byte_slice) return false;
      rhs = classify_direct_byte_operand(ctx, expr->children[1], true);
      if (!rhs.valid && lhs_direct_expr)
         rhs = classify_direct_extracted_u8_operand(ctx, expr->children[1]);
      if (!rhs.valid) return false;
      if (lhs_direct_expr) {
         /* CMP must not need address setup after the result is live in A.
            Signed/wide/ref/hardware operands retain the generic path. */
         if (!(lhs_bounded_mask || lhs_direct_array) || !direct_byte_operand_is_plain_uint8(&rhs) ||
             rhs.lv.is_ref || rhs.lv.is_absolute_ref ||
             (!rhs.direct_memory && !rhs.local_scratch)) return false;
         if (!compile_direct_u8_expr_to_a(ctx, lhs_expr) ||
             !emit_cmp_direct_byte_operand(ctx, &rhs)) return false;
      }
      else {
         if (!rhs.direct_memory && !rhs.local_scratch &&
             !emit_prepare_lvalue_ptr(ctx, &rhs.lv, LVALUE_ACCESS_READ)) return false;
         if (!emit_load_direct_byte_operand(ctx, &lhs) ||
             !emit_cmp_direct_byte_operand(ctx, &rhs)) return false;
       }
   }

   /* A byte-slice equality is newly lowered directly from its source read;
      use one branch and let assembler range relaxation expand it if needed.
      This does not enable cycle-changing peepholes on mixed-assembly routines.
      A register-backed counted loop is already a compact-code contract. For
      immediate byte comparisons, branch directly to the false destination.
      Normalize >C and <=C through C+1 so they also need only one branch. */
   if ((rhs_immediate && lhs_byte_slice && (!strcmp(op, "==") || !strcmp(op, "!="))) ||
       (rhs_immediate && ctx && ctx->register_x_active) ||
       (lhs_bounded_mask && (!strcmp(op, "==") || !strcmp(op, "!=") ||
                            !strcmp(op, "<") || !strcmp(op, ">=")))) {
      if (!strcmp(op, "==")) emit(&es_code, "    bne %s\n", false_label);
      else if (!strcmp(op, "!=")) emit(&es_code, "    beq %s\n", false_label);
      else if (!strcmp(op, "<")) emit(&es_code, "    bcs %s\n", false_label);
      else if (!strcmp(op, ">=")) emit(&es_code, "    bcc %s\n", false_label);
      else if (!strcmp(op, ">")) {
         if (rhs_encoded == 0xff) emit(&es_code, "    jmp %s\n", false_label);
         else emit(&es_code, "    bcc %s\n", false_label);
      }
      else { /* <= */
         if (rhs_encoded != 0xff) emit(&es_code, "    bcs %s\n", false_label);
      }
      return true;
   }

   /* Preserve the established control-flow shape for ordinary comparisons.
      These extra jumps are not activation scratch, and VCS application code may
      execute such tests inside scheduler-owned blanking work whose exact phase
      has existing hardware regressions.  Compact counted loops use their own
      proven branch form instead. */
   if (!strcmp(op, "==")) {
      const char *true_label = next_label("u8_eq_true");
      emit(&es_code, "    beq %s\n", true_label);
      emit(&es_code, "    jmp %s\n", false_label);
      emit(&es_code, "%s:\n", true_label);
      free((void *) true_label);
   }
   else if (!strcmp(op, "!=")) {
      const char *true_label = next_label("u8_ne_true");
      emit(&es_code, "    bne %s\n", true_label);
      emit(&es_code, "    jmp %s\n", false_label);
      emit(&es_code, "%s:\n", true_label);
      free((void *) true_label);
   }
   else if (!strcmp(op, "<")) {
      const char *true_label = next_label("u8_lt_true");
      emit(&es_code, "    bcc %s\n", true_label);
      emit(&es_code, "    jmp %s\n", false_label);
      emit(&es_code, "%s:\n", true_label);
      free((void *) true_label);
   }
   else if (!strcmp(op, ">=")) {
      const char *true_label = next_label("u8_ge_true");
      emit(&es_code, "    bcs %s\n", true_label);
      emit(&es_code, "    jmp %s\n", false_label);
      emit(&es_code, "%s:\n", true_label);
      free((void *) true_label);
   }
   else if (!strcmp(op, ">")) {
      const char *true_label = next_label("u8_gt_true");
      const char *false_jump = next_label("u8_gt_false");
      emit(&es_code, "    bcc %s\n", false_jump);
      emit(&es_code, "    bne %s\n", true_label);
      emit(&es_code, "%s:\n", false_jump);
      emit(&es_code, "    jmp %s\n", false_label);
      emit(&es_code, "%s:\n", true_label);
      free((void *) false_jump);
      free((void *) true_label);
   }
   else { /* <= : false only when lhs > rhs. */
      const char *true_label = next_label("u8_le_true");
      emit(&es_code, "    bcc %s\n", true_label);
      emit(&es_code, "    beq %s\n", true_label);
      emit(&es_code, "    jmp %s\n", false_label);
      emit(&es_code, "%s:\n", true_label);
      free((void *) true_label);
   }
   return true;
}

//! @brief Lower truthy expression branch false from AST/semantic state into generated assembly or linker-visible metadata.
static bool compile_truthy_expr_branch_false(ASTNode *expr, Context *ctx,
                                             const ASTNode *type,
                                             const ASTNode *declarator,
                                             int size,
                                             const char *false_label) {
   char scratch_sym[96];
   CompilerScratchLease scratch;

   if (size <= 0) {
      size = expr_value_size(expr, ctx);
   }
   if (size <= 0) {
      size = 1;
   }
   if (!type) {
      type = expr_value_type(expr, ctx);
   }

   if (!compile_expr_to_fixed_scratch(expr, ctx, type, declarator, size,
                                      declarator != NULL, POINTER_ACCESS_READWRITE,
                                      scratch_sym,
                                      sizeof(scratch_sym), NULL, &scratch)) {
      return false;
   }

   emit(&es_code, "    lda #0\n");
   for (int i = 0; i < size; i++) {
      emit_fixed_address_op("ora", scratch_sym, i);
   }
   emit(&es_code, "    beq %s\n", false_label);
   compiler_scratch_release(&scratch);
   return true;
}

//! @brief Return whether two compact byte operands name the same storage byte.
static bool direct_byte_operand_same_storage(const DirectByteOperand *a,
                                             const DirectByteOperand *b) {
   if (!a || !b || !a->valid || !b->valid ||
       a->immediate != b->immediate ||
       a->register_x != b->register_x || a->indexed_x != b->indexed_x ||
       a->direct_memory != b->direct_memory || a->local_scratch != b->local_scratch ||
       a->offset != b->offset) {
      return false;
   }
   /* An immediate is not storage, so it can only match another immediate of the same
    * value.  The flag test above already separates immediates from every other kind;
    * this states the positive case, which otherwise fell through to `return false` and
    * quietly lost the elision when both operands were the same constant. */
   if (a->immediate) {
      return a->immediate_value == b->immediate_value;
   }
   if (a->register_x) return true;
   if (a->indexed_x || a->direct_memory) return !strcmp(a->expr, b->expr);
   if (a->local_scratch) return a->offset == b->offset;
   return false;
}

static void flow_emit_statement_source_marker(const ASTNode *node);

//! @brief Prove/emit a short-circuit comparison chain with one live RAM byte in A.
static bool direct_u8_compare_chain(ASTNode *expr, Context *ctx,
                                      DirectByteOperand *shared, int *count,
                                      const char *false_label, bool disjunction,
                                      const char *true_label, int total) {
   DirectByteOperand lhs, rhs;
   long long constant;
   const char *branch;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || expr->count != 2) return false;
   if (!strcmp(expr->name, disjunction ? "||" : "&&")) {
      return direct_u8_compare_chain(expr->children[0], ctx, shared, count,
                                    false_label, disjunction, true_label, total) &&
             direct_u8_compare_chain(expr->children[1], ctx, shared, count,
                                    false_label, disjunction, true_label, total);
   }
   branch = !strcmp(expr->name, "==") ? "bne" :
            !strcmp(expr->name, "!=") ? "beq" :
            !strcmp(expr->name, "<") ? "bcs" :
            !strcmp(expr->name, ">=") ? "bcc" : NULL;
   if (!branch) return false;
   lhs = classify_direct_byte_operand(ctx, expr->children[0], false);
   rhs = classify_direct_byte_operand(ctx, expr->children[1], false);
   bool immediate = expr_is_integer_constant_expr(expr->children[1], &constant) &&
      constant >= 0 && constant <= 255 &&
      !type_is_bcd_integer(expr_value_type(expr->children[1], ctx));
   if (!direct_byte_operand_is_plain_uint8(&lhs) ||
       lhs.lv.is_absolute_ref || lhs.lv.is_ref ||
       (!lhs.direct_memory && !lhs.local_scratch && !lhs.register_x) ||
       (!immediate && (!direct_byte_operand_is_plain_uint8(&rhs) ||
        rhs.lv.is_absolute_ref || rhs.lv.is_ref ||
        (!rhs.immediate && !rhs.direct_memory && !rhs.local_scratch)))) return false;
   if (*count && !direct_byte_operand_same_storage(shared, &lhs)) return false;
   if (!*count) *shared = lhs;
   if (false_label) {
      if (!*count) emit_load_direct_byte_operand(ctx, &lhs);
      else emit_lvalue_semantic_use(ctx, &lhs.lv, "read");
      if (immediate) emit(&es_code, "    cmp #$%02x\n", (unsigned)constant);
      else emit_cmp_direct_byte_operand(ctx, &rhs);
      if (disjunction && *count + 1 < total) {
         const char *inverse = !strcmp(branch, "bne") ? "beq" :
            !strcmp(branch, "beq") ? "bne" : !strcmp(branch, "bcs") ? "bcc" : "bcs";
         emit(&es_code, "    %s %s\n", inverse, true_label);
      }
      else emit(&es_code, "    %s %s\n", branch, false_label);
   }
   ++*count;
   return true;
}

//! @brief Extend a comparison chain's live A through its first plain-byte copy.
bool compile_direct_u8_compare_chain_copy(Context *ctx, ASTNode *cond,
                                            ASTNode *copy, const char *false_label) {
   DirectByteOperand shared = {0}, source, dst;
   int count = 0;
   if (!copy || strcmp(copy->name, "assign_expr") || copy->count != 3 ||
       !copy->children[0]->strval || strcmp(copy->children[0]->strval, ":=") ||
       !direct_u8_compare_chain(cond, ctx, &shared, &count, NULL, false, NULL, 0) || count < 2)
      return false;
   source = classify_direct_byte_operand(ctx, copy->children[2], false);
   dst = classify_direct_byte_operand(ctx, copy->children[1], false);
   if (!direct_byte_operand_is_plain_uint8(&source) ||
       source.lv.is_absolute_ref || source.lv.is_ref ||
       !direct_byte_operand_same_storage(&shared, &source) ||
       !direct_byte_operand_is_plain_uint8(&dst) || dst.lv.object_is_const ||
       dst.lv.is_absolute_ref || dst.lv.is_ref ||
       (!dst.direct_memory && !dst.local_scratch)) return false;
   count = 0;
   direct_u8_compare_chain(cond, ctx, &shared, &count, false_label, false, NULL, 0);
   flow_emit_statement_source_marker(copy);
   emit_lvalue_semantic_use(ctx, &source.lv, "read");
   emit_lvalue_semantic_use(ctx, &dst.lv, "write");
   return emit_store_a_to_direct_byte_operand(&dst);
}

//! @brief Reuse A across independent comparisons of the same ordinary byte.
static bool compile_direct_u8_compare_chain_branch_false(ASTNode *expr, Context *ctx,
                                                         const char *false_label) {
   DirectByteOperand shared = {0};
   int count = 0;
   if (!direct_u8_compare_chain(expr, ctx, &shared, &count, NULL, false, NULL, 0) || count < 2)
      return false;
   count = 0;
   return direct_u8_compare_chain(expr, ctx, &shared, &count, false_label, false, NULL, 0);
}

//! @brief Keep a plain byte in A across an OR chain, branching on earlier hits.
static bool compile_direct_u8_or_chain_branch_false(ASTNode *expr, Context *ctx,
                                                     const char *false_label) {
   DirectByteOperand shared = {0};
   int count = 0;
   if (!direct_u8_compare_chain(expr, ctx, &shared, &count, NULL, true, NULL, 0) || count < 2)
      return false;
   int total = count;
   const char *ready = next_label("u8_or_ready");
   if (!ready) return false;
   count = 0;
   direct_u8_compare_chain(expr, ctx, &shared, &count, false_label, true, ready, total);
   emit(&es_code, "%s:\n", ready);
   free((void *)ready);
   return true;
}

//! @brief Prove/emit bounded byte guards without materializing their truth value.
//! A NULL label is a side-effect-free proof pass. Hardware reads remain ordered
//! and short-circuited; only the ordinary-RAM chain lowerer may reuse a load.
static bool compile_shared_bit_nv_test(Context *ctx, ASTNode *expr, const char *label, bool branch_true);

bool compile_shared_bit_nv_guard_test(Context *ctx, ASTNode *expr, const char *label) {
   if (!expr || expr->count != 2 || strcmp(expr->name, "&&")) return false;
   return compile_shared_bit_nv_test(ctx, expr, label, true);
}

//! @brief Branch on both N and V from one BIT of an ordinary byte.
static bool compile_shared_bit_nv_test(Context *ctx, ASTNode *expr, const char *label, bool branch_true) {
   DirectByteOperand operands[2];
   long long masks[2];
   bool inverted[2] = {false, false};
   const char *pass[2], *fail[2];
   char buffer[256];
   for (int i = 0; i < 2; ++i) {
      ASTNode *part = (ASTNode *)unwrap_expr_node(expr->children[i]);
      if (part && part->count == 1 && !strcmp(part->name, "!")) {
         inverted[i] = true;
         part = (ASTNode *)unwrap_expr_node(part->children[0]);
      }
      if (!part || part->count != 2 || strcmp(part->name, "&") ||
          !expr_is_integer_constant_expr(part->children[1], &masks[i]) ||
          (masks[i] != 64 && masks[i] != 128) ||
          type_is_bcd_integer(expr_value_type(part->children[1], ctx))) return false;
      operands[i] = classify_direct_byte_operand(ctx, part->children[0], false);
      const DirectByteOperand *op = &operands[i];
      if (!direct_byte_operand_is_plain_uint8(op) || !op->direct_memory || !op->symbol_backed ||
          op->lv.is_absolute_ref || op->lv.is_ref || op->lv.is_swapram || op->lv.is_address_view ||
          op->lv.pointer_expr || op->lv.read_expr) return false;
      pass[i] = masks[i] == 64 ? (inverted[i] ? "bvc" : "bvs") : (inverted[i] ? "bpl" : "bmi");
      fail[i] = masks[i] == 64 ? (inverted[i] ? "bvs" : "bvc") : (inverted[i] ? "bmi" : "bpl");
   }
   if (masks[0] == masks[1] || !direct_byte_operand_same_storage(&operands[0], &operands[1])) return false;
   if (!label) return true;
   require_lvalue_readable(&operands[0].lv);
   emit_lvalue_semantic_use(ctx, &operands[0].lv, "read");
   emit_fixed_address_op("bit", assembler_address_expr(operands[0].expr, buffer, sizeof(buffer)), operands[0].offset);
   if (!branch_true) emit(&es_code, "    %s %s\n    %s %s\n", fail[0], label, fail[1], label);
   else {
      const char *skip = next_label("bit_pair_skip");
      if (!skip) error_unreachable("unable to allocate bit guard label");
      emit(&es_code, "    %s %s\n    %s %s\n%s:\n", fail[0], skip, pass[1], label, skip);
      free((void *)skip);
   }
   return true;
}

bool compile_direct_u8_guard_test(Context *ctx, ASTNode *expr,
                                   const char *label, bool branch_true) {
   DirectByteOperand lhs, rhs;
   DirectByteOperand mask_operand = {0};
   ASTNode *source;
   unsigned char mask = 0xff;
   long long constant;
   bool masked = false, immediate;
   const char *op;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr) return false;
   if (expr->count == 1 && !strcmp(expr->name, "!"))
      return compile_direct_u8_guard_test(ctx, expr->children[0], label, !branch_true);
   if (expr->count == 2 && !strcmp(expr->name, "&&")) {
      if (compile_shared_bit_nv_test(ctx, expr, label, branch_true)) return true;
      if (!compile_direct_u8_guard_test(ctx, expr->children[0], NULL, false) ||
          !compile_direct_u8_guard_test(ctx, expr->children[1], NULL, false)) return false;
      if (!label) return true;
      if (!branch_true) {
         if (compile_direct_u8_compare_chain_branch_false(expr, ctx, label)) return true;
         return compile_direct_u8_guard_test(ctx, expr->children[0], label, false) &&
                compile_direct_u8_guard_test(ctx, expr->children[1], label, false);
      }
      const char *skip = next_label("guard_and_next");
      if (!skip) return false;
      compile_direct_u8_guard_test(ctx, expr->children[0], skip, false);
      compile_direct_u8_guard_test(ctx, expr->children[1], label, true);
      emit(&es_code, "%s:\n", skip);
      free((void *)skip);
      return true;
   }
   op = expr->name;
   bool comparison = expr->count == 2 &&
      (!strcmp(op, "==") || !strcmp(op, "!=") || !strcmp(op, "<") ||
       !strcmp(op, ">=") || !strcmp(op, ">") || !strcmp(op, "<="));
   source = comparison ? (ASTNode *)unwrap_expr_node(expr->children[0]) : expr;
   if (source && source->count == 2 && !strcmp(source->name, "&")) {
      masked = true;
      lhs = classify_direct_byte_operand(ctx, source->children[0], false);
      if (!direct_byte_operand_is_plain_uint8(&lhs)) return false;
      if (!eval_direct_byte_constant(source->children[1], lhs.lv.type, &mask)) {
         mask_operand = classify_direct_byte_operand(ctx, source->children[1], false);
         /* Do not move hardware reads or address setup across the live A value. */
         if (!comparison || !direct_byte_operand_is_plain_uint8(&mask_operand) ||
             !mask_operand.direct_memory || mask_operand.lv.is_absolute_ref ||
             mask_operand.lv.is_ref) return false;
      }
   }
   else {
      lhs = classify_direct_byte_operand(ctx, source, false);
      if (!lhs.valid && comparison) classify_direct_u8_byte_slice(ctx, source, &lhs);
   }
   if (!direct_byte_operand_is_plain_uint8(&lhs) || lhs.immediate ||
       (!lhs.direct_memory && !lhs.local_scratch && !lhs.register_x)) return false;
   if (!comparison) {
      if (!label) return true;
      return compile_direct_u8_test_branch_false(expr, ctx, label, branch_true);
   }
   immediate = expr_is_integer_constant_expr(expr->children[1], &constant) &&
      constant >= 0 && constant <= 255 &&
      !type_is_bcd_integer(expr_value_type(expr->children[1], ctx));
   rhs = classify_direct_byte_operand(ctx, expr->children[1], false);
   if (!immediate && (!direct_byte_operand_is_plain_uint8(&rhs) ||
       (!rhs.immediate && !rhs.direct_memory && !rhs.local_scratch))) return false;
   if (!label) return true;
   if (lhs.register_x && !masked && immediate) {
      emit_lvalue_semantic_use(ctx, &lhs.lv, "read");
      emit(&es_code, "    cpx #$%02x\n", (unsigned)constant);
   }
   else {
      emit_load_direct_byte_operand(ctx, &lhs);
      if (masked) {
         if (mask_operand.valid) {
            emit_lvalue_semantic_use(ctx, &mask_operand.lv, "read");
            emit_fixed_address_op("and", mask_operand.expr, mask_operand.offset);
         }
         else emit(&es_code, "    and #$%02x\n", (unsigned)mask);
      }
      if (immediate) emit(&es_code, "    cmp #$%02x\n", (unsigned)constant);
      else emit_cmp_direct_byte_operand(ctx, &rhs);
   }
   const char *branch = !strcmp(op, "==") ? (branch_true ? "beq" : "bne") :
      !strcmp(op, "!=") ? (branch_true ? "bne" : "beq") :
      !strcmp(op, "<") ? (branch_true ? "bcc" : "bcs") :
      !strcmp(op, ">=") ? (branch_true ? "bcs" : "bcc") : NULL;
   if (branch) emit(&es_code, "    %s %s\n", branch, label);
   else if ((!strcmp(op, ">") && !branch_true) || (!strcmp(op, "<=") && branch_true))
      emit(&es_code, "    bcc %s\n    beq %s\n", label, label);
   else {
      const char *equal = next_label("guard_equal_next");
      if (!equal) error_unreachable("unable to allocate byte-guard label");
      emit(&es_code, "    beq %s\n    bcs %s\n%s:\n", equal, label, equal);
      free((void *)equal);
   }
   return true;
}

//! @brief Emit a conditional goto directly, including load-produced Z for ==/!=0.
//! Separate entry point keeps existing structured-if and shared-return shapes.
bool compile_direct_u8_goto_test(Context *ctx, ASTNode *expr, const char *label) {
   long long constant;
   DirectByteOperand source;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!compile_direct_u8_guard_test(ctx, expr, NULL, true)) {
      ASTNode *value_expr = expr;
      bool negated = false;
      while (value_expr && value_expr->count == 1 && !strcmp(value_expr->name, "!")) {
         negated = !negated;
         value_expr = (ASTNode *)unwrap_expr_node(value_expr->children[0]);
      }
      /* A final byte mask makes truth depend on the low byte even when
         promotions widen an inner expression. Never apply this to an
         unmasked sum: 255+1 is nonzero despite its zero low byte. */
      if (!value_expr || value_expr->count != 2 || strcmp(value_expr->name, "&") ||
          !expr_is_integer_constant_expr(value_expr->children[1], &constant) ||
          constant < 0 || constant > 255 ||
          !direct_u8_expr_is_ordinary(ctx, value_expr) ||
          !direct_u8_expr_supported(ctx, value_expr)) return false;
      if (!label) return true;
      if (!compile_direct_u8_expr_to_a(ctx, value_expr))
         error_unreachable("prevalidated masked byte guard changed shape");
      emit(&es_code, "    %s %s\n", negated ? "beq" : "bne", label);
      return true;
   }
   if (!label) return true;
   if (expr->count == 2 && (!strcmp(expr->name, "==") || !strcmp(expr->name, "!=")) &&
       expr_is_integer_constant_expr(expr->children[1], &constant) && constant == 0) {
      source = classify_direct_byte_operand(ctx, expr->children[0], false);
      if (!source.valid && classify_direct_u8_byte_slice(ctx, expr->children[0], &source)) {
         emit_load_direct_byte_operand(ctx, &source);
         emit(&es_code, "    %s %s\n", !strcmp(expr->name, "!=") ? "bne" : "beq", label);
         return true;
      }
      if (direct_byte_operand_is_plain_uint8(&source))
         return compile_direct_u8_test_branch_false(expr->children[0], ctx, label,
                                                   !strcmp(expr->name, "!="));
   }
   return compile_direct_u8_guard_test(ctx, expr, label, true);
}

//! @brief Use both outcomes of one byte test for a two-way goto.
//! The two branches consume the same unchanged flags. The assembler can
//! expand either branch normally when its destination is out of range.
bool compile_direct_u8_if_else_gotos(Context *ctx, ASTNode *expr, const char *yes, const char *no) {
   ASTNode *value = (ASTNode *)unwrap_expr_node(expr);
   bool negated = false;
   long long constant;
   while (value && value->count == 1 && !strcmp(value->name, "!")) {
      negated = !negated;
      value = (ASTNode *)unwrap_expr_node(value->children[0]);
   }
   if (!value || value->count != 2 ||
       !expr_is_integer_constant_expr(value->children[1], &constant) ||
       constant < 0 || constant > 255 ||
       type_is_bcd_integer(expr_value_type(value->children[1], ctx))) return false;
   if (!strcmp(value->name, "&")) {
      if (!can_compile_ordinary_direct_u8_expr(ctx, value)) return false;
      if (!compile_direct_u8_expr_to_a(ctx, value))
         error_unreachable("prevalidated masked two-way branch failed");
      emit(&es_code, "    beq %s\n    bne %s\n", negated ? yes : no, negated ? no : yes);
      return true;
   }
   if (!strcmp(value->name, "<") || !strcmp(value->name, ">=")) {
      const bool carry_on_true = (!strcmp(value->name, ">=")) != negated;
      DirectByteOperand lhs = classify_direct_byte_operand(ctx, value->children[0], false);
      if (!direct_byte_operand_is_plain_uint8(&lhs) || lhs.immediate || lhs.register_x ||
          (!lhs.direct_memory && !lhs.local_scratch) || !direct_u8_expr_is_ordinary(ctx, value->children[0]) ||
          !compile_direct_u8_guard_test(ctx, value, NULL, true)) return false;
      if (!compile_direct_u8_guard_test(ctx, expr, yes, true))
         error_unreachable("prevalidated two-way compare failed");
      emit(&es_code, "    %s %s\n", carry_on_true ? "bcc" : "bcs", no);
      return true;
   }
   return false;
}

//! @brief Share A across two adjacent immediate compare/goto guards of ordinary RAM.
//! CMP and either short or assembler-expanded branches preserve A on fallthrough.
//! No label, statement, RHS effect or hardware/ref read can occur between guards.
bool compile_direct_u8_goto_pair(Context *ctx, ASTNode *first, const char *first_label,
                                  ASTNode *second, const char *second_label) {
   DirectByteOperand lhs[2];
   ASTNode *expr[2] = { (ASTNode *)unwrap_expr_node(first),
                      (ASTNode *)unwrap_expr_node(second) };
   long long constant[2];
   const char *branch[2];
   for (int i = 0; i < 2; ++i) {
      if (!expr[i] || expr[i]->count != 2) return false;
      const char *op = expr[i]->name;
      branch[i] = !strcmp(op, "==") ? "beq" : !strcmp(op, "!=") ? "bne" :
         !strcmp(op, "<") ? "bcc" : !strcmp(op, ">=") ? "bcs" : NULL;
      if (!branch[i] ||
          !expr_is_integer_constant_expr(expr[i]->children[1], &constant[i]) ||
          constant[i] < 0 || constant[i] > 255 ||
          type_is_bcd_integer(expr_value_type(expr[i]->children[1], ctx))) return false;
       lhs[i] = classify_direct_byte_operand(ctx, expr[i]->children[0], false);
       if (!lhs[i].valid) classify_direct_u8_byte_slice(ctx, expr[i]->children[0], &lhs[i]);
       if (!direct_byte_operand_is_plain_uint8(&lhs[i]) ||
           (!lhs[i].direct_memory && !lhs[i].local_scratch) ||
           lhs[i].lv.is_absolute_ref || lhs[i].lv.is_ref || lhs[i].lv.is_swapram ||
           lhs[i].lv.is_bitfield || lhs[i].lv.is_address_view ||
           lhs[i].lv.indirect || lhs[i].lv.needs_runtime_address)
         return false;
   }
   if (!direct_byte_operand_same_storage(&lhs[0], &lhs[1])) return false;
   if (!compile_direct_u8_goto_test(ctx, first, first_label))
      error_unreachable("prevalidated first compare/goto changed shape");
   emit_lvalue_semantic_use(ctx, &lhs[1].lv, "read");
   /* Even ==0 must refresh Z here: the first CMP may have changed it. */
   emit(&es_code, "    cmp #$%02x\n    %s %s\n", (unsigned)constant[1],
        branch[1], second_label);
   return true;
}

//! @brief Lower `value < low || value > high` as one unsigned range test.
//!
//! Subtracting the lower bound modulo 256 maps the inclusive legal interval
//! low..high to 0..(high-low). Values below low wrap high, so one comparison
//! catches both ends. This keeps readable source from expanding into two loads,
//! two compares, and the generic short-circuit jump bridge.
static bool compile_direct_u8_outside_range_branch_false(ASTNode *expr, Context *ctx,
                                                          const char *false_label) {
   ASTNode *left;
   ASTNode *right;
   DirectByteOperand lhs;
   DirectByteOperand rhs;
   InitConstValue low = {0};
   InitConstValue high = {0};
   unsigned int span;

   if (!expr || expr->count != 2 || strcmp(expr->name, "||")) return false;
   left = (ASTNode *)unwrap_expr_node(expr->children[0]);
   right = (ASTNode *)unwrap_expr_node(expr->children[1]);
   if (!left || !right || left->count != 2 || right->count != 2 ||
       strcmp(left->name, "<") || strcmp(right->name, ">") ||
       !eval_constant_initializer_expr(left->children[1], &low) ||
       !eval_constant_initializer_expr(right->children[1], &high) ||
       low.kind != INIT_CONST_INT || high.kind != INIT_CONST_INT ||
       low.i < 0 || low.i > 255 || high.i < 0 || high.i > 255 || low.i > high.i ||
       high.i - low.i >= 255 ||
       !classify_direct_u8_value_operand(ctx, left->children[0], &lhs) ||
       !classify_direct_u8_value_operand(ctx, right->children[0], &rhs) ||
       !direct_byte_operand_same_storage(&lhs, &rhs)) {
      return false;
   }

   span = (unsigned int)(high.i - low.i + 1);
   if (!emit_load_direct_byte_operand(ctx, &lhs)) return false;
   if (low.i != 0) {
      emit(&es_code, "    sec\n");
      emit(&es_code, "    sbc #$%02x\n", (unsigned int)low.i);
   }
   emit(&es_code, "    cmp #$%02x\n", span);
   emit(&es_code, "    bcc %s\n", false_label);
   return true;
}


//! @brief Return the sole executable statement in one simple branch block.
static ASTNode *flow_single_branch_statement(ASTNode *block) {
   while (block && !strcmp(block->name, "statement_list")) {
      if (block->count != 1) return NULL;
      block = block->children[0];
   }
   return block;
}

//! @brief Emit source provenance for a statement consumed by a cross-statement lowering.
static void flow_emit_statement_source_marker(const ASTNode *node) {
   if (!listing_provenance_enabled() || !node || !node->file || node->line <= 0) return;
   emit(&es_code, "    ;@@SOURCE %d %s\n", node->line, node->file);
}

//! @brief Classify one writable direct unsigned-byte lvalue, including array[X].
static bool classify_direct_u8_writable_operand(Context *ctx, ASTNode *expr,
                                                 DirectByteOperand *out) {
   DirectByteOperand op = classify_direct_byte_operand(ctx, expr, false);

   if (!direct_byte_operand_is_plain_uint8(&op) || op.lv.object_is_const ||
       op.lv.is_absolute_ref) {
      if (!classify_direct_u8_indexed_x_operand(ctx, expr, &op) ||
          !direct_byte_operand_is_plain_uint8(&op) || op.lv.object_is_const) {
         return false;
      }
   }
   if (!op.register_x && !op.direct_memory && !op.local_scratch && !op.indexed_x) {
      return false;
   }
   if (out) *out = op;
   return true;
}

//! @brief Classify a same-lvalue byte comparison against one immediate.
static bool classify_direct_u8_same_compare(Context *ctx, ASTNode *expr,
                                            const DirectByteOperand *dst,
                                            const char *cmp,
                                            unsigned int *value_out) {
   DirectByteOperand lhs;
   unsigned char value;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || expr->count != 2 || strcmp(expr->name, cmp) ||
       !classify_direct_u8_value_operand(ctx, expr->children[0], &lhs) ||
       !direct_byte_operand_same_storage(dst, &lhs) ||
       !eval_direct_byte_constant(expr->children[1], dst->lv.type, &value)) {
      return false;
   }
   if (value_out) *value_out = value;
   return true;
}

//! @brief Recognize `dst < low || dst > high` for the same direct byte.
static bool classify_direct_u8_same_outside_range(Context *ctx, ASTNode *expr,
                                                  const DirectByteOperand *dst,
                                                  unsigned int *low_out,
                                                  unsigned int *high_out) {
   ASTNode *left;
   ASTNode *right;
   unsigned int low;
   unsigned int high;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || expr->count != 2 || strcmp(expr->name, "||")) return false;
   left = (ASTNode *)unwrap_expr_node(expr->children[0]);
   right = (ASTNode *)unwrap_expr_node(expr->children[1]);
   if (!classify_direct_u8_same_compare(ctx, left, dst, "<", &low) ||
       !classify_direct_u8_same_compare(ctx, right, dst, ">", &high) ||
       low > high) {
      return false;
   }
   if (low_out) *low_out = low;
   if (high_out) *high_out = high;
   return true;
}

//! @brief Emit one direct byte +=/-= into A without storing the intermediate result.
static bool emit_direct_u8_update_to_a(Context *ctx, const DirectByteOperand *dst,
                                       const char *op, ASTNode *rhs) {
   DirectByteOperand src;
   unsigned char value;

   if (!dst || !op || (strcmp(op, "+=") && strcmp(op, "-=")) ||
       !emit_load_direct_byte_operand(ctx, dst)) {
      return false;
   }
   emit(&es_code, !strcmp(op, "+=") ? "    clc\n" : "    sec\n");
   if (eval_direct_byte_constant(rhs, dst->lv.type, &value)) {
      emit(&es_code, !strcmp(op, "+=") ? "    adc #$%02x\n" : "    sbc #$%02x\n",
           (unsigned int)value);
      return true;
   }
   if (!classify_direct_u8_value_operand(ctx, rhs, &src) ||
       !direct_byte_operand_is_alu_memory(&src)) {
      return false;
   }
   return emit_alu_direct_byte_operand(ctx, !strcmp(op, "+=") ? "adc" : "sbc", &src);
}

//! @brief Fold `byte +=/-= rhs; if (byte range-test) byte -=/+= constant`.
//!
//! The ordinary lowering stores the intermediate byte, reloads it for the test,
//! and reloads it again for the correction.  On 6502 the updated byte is already
//! in A and CMP preserves it, so keep the candidate live and perform one final
//! store.  This is a general modulo/range-correction idiom; it is not tied to
//! Tanks or to any particular constants.
bool compile_direct_u8_update_if_adjust(ASTNode *update_stmt, ASTNode *if_stmt,
                                        Context *ctx) {
   const char *update_op;
   const char *adjust_op;
   ASTNode *then_stmt;
   DirectByteOperand dst;
   DirectByteOperand adjust_dst;
   unsigned char adjust_value;
   unsigned int threshold;
   unsigned int low;
   unsigned int high;
   const char *skip_adjust = NULL;
   const char *do_adjust = NULL;
   bool simple_gt = false;
   bool outside_range = false;

   if (!update_stmt || !if_stmt || !ctx || strcmp(update_stmt->name, "assign_expr") ||
       update_stmt->count != 3 ||
       !(update_op = update_stmt->children[0] ? update_stmt->children[0]->strval : NULL) ||
       (strcmp(update_op, "+=") && strcmp(update_op, "-=")) ||
       strcmp(if_stmt->name, "if_stmt") || if_stmt->count < 2 ||
       (if_stmt->count > 2 && if_stmt->children[2] && !is_empty(if_stmt->children[2])) ||
       !classify_direct_u8_writable_operand(ctx, update_stmt->children[1], &dst)) {
      return false;
   }

   then_stmt = flow_single_branch_statement(if_stmt->children[1]);
   if (!then_stmt || strcmp(then_stmt->name, "assign_expr") || then_stmt->count != 3 ||
       !(adjust_op = then_stmt->children[0] ? then_stmt->children[0]->strval : NULL) ||
       (strcmp(adjust_op, "+=") && strcmp(adjust_op, "-=")) ||
       !strcmp(update_op, adjust_op) ||
       !classify_direct_u8_writable_operand(ctx, then_stmt->children[1], &adjust_dst) ||
       !direct_byte_operand_same_storage(&dst, &adjust_dst) ||
       !eval_direct_byte_constant(then_stmt->children[2], dst.lv.type, &adjust_value)) {
      return false;
   }

   simple_gt = classify_direct_u8_same_compare(ctx, if_stmt->children[0], &dst,
                                               ">", &threshold);
   outside_range = classify_direct_u8_same_outside_range(ctx, if_stmt->children[0], &dst,
                                                         &low, &high);
   if (!simple_gt && !outside_range) return false;
   if (simple_gt && threshold == 255u) return false;
   if (outside_range && high == 255u) return false;

   /* Prove the complete shape before emitting anything. */
   {
      DirectByteOperand rhs_mem;
      unsigned char rhs_const;
      if (!eval_direct_byte_constant(update_stmt->children[2], dst.lv.type, &rhs_const) &&
          (!classify_direct_u8_value_operand(ctx, update_stmt->children[2], &rhs_mem) ||
           !direct_byte_operand_is_alu_memory(&rhs_mem))) {
         return false;
      }
   }

   skip_adjust = next_label("u8_update_adjust_done");
   if (outside_range) do_adjust = next_label("u8_update_adjust_do");
   if (!skip_adjust || (outside_range && !do_adjust)) {
      free((void *)skip_adjust);
      free((void *)do_adjust);
      return false;
   }

   require_lvalue_readable(&dst.lv);
   require_lvalue_writable(&dst.lv);
   if (!emit_direct_u8_update_to_a(ctx, &dst, update_op, update_stmt->children[2])) {
      free((void *)skip_adjust);
      free((void *)do_adjust);
      return false;
   }
   emit_lvalue_semantic_use(ctx, &dst.lv, "write");

   flow_emit_statement_source_marker(if_stmt);
   emit_lvalue_semantic_use(ctx, &dst.lv, "read");
   if (simple_gt) {
      emit(&es_code, "    cmp #$%02x\n", threshold + 1u);
      emit(&es_code, "    bcc %s\n", skip_adjust);
   }
   else {
      emit(&es_code, "    cmp #$%02x\n", low);
      emit(&es_code, "    bcc %s\n", do_adjust);
      emit(&es_code, "    cmp #$%02x\n", high + 1u);
      emit(&es_code, "    bcc %s\n", skip_adjust);
      emit(&es_code, "%s:\n", do_adjust);
   }

   flow_emit_statement_source_marker(then_stmt);
   emit_lvalue_semantic_use(ctx, &dst.lv, "read");
   emit_lvalue_semantic_use(ctx, &dst.lv, "write");
   emit(&es_code, !strcmp(adjust_op, "+=") ? "    clc\n" : "    sec\n");
   emit(&es_code, !strcmp(adjust_op, "+=") ? "    adc #$%02x\n" : "    sbc #$%02x\n",
        (unsigned int)adjust_value);
   emit(&es_code, "%s:\n", skip_adjust);
   if (!emit_store_a_to_direct_byte_operand(&dst)) {
      free((void *)skip_adjust);
      free((void *)do_adjust);
      return false;
   }

   free((void *)skip_adjust);
   free((void *)do_adjust);
   return true;
}

//! @brief Emit one exact DRA5 conditional branch for a bare/negated readable flag.
bool compile_dra_flag_branch(ASTNode *expr, const char *label, bool branch_true) {
   ASTNode *flag;
   const char *name;
   const char *mnemonic = NULL;
   bool negated = false;

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (expr && expr->count == 1 && expr->name && !strcmp(expr->name, "!")) {
      negated = true;
      expr = (ASTNode *) unwrap_expr_node(expr->children[0]);
   }
   flag = expr;
   if (!flag || flag->kind != AST_DRA || !(name = flag->strval)) return false;

   /* A true edge uses the opposite opcode from a false edge. */
   negated ^= branch_true;
   if (!strcmp(name, "$C")) mnemonic = negated ? "bcs" : "bcc";
   else if (!strcmp(name, "$Z")) mnemonic = negated ? "beq" : "bne";
   else if (!strcmp(name, "$N")) mnemonic = negated ? "bmi" : "bpl";
   else if (!strcmp(name, "$V")) mnemonic = negated ? "bvs" : "bvc";
   else return false;

   emit(&es_code, "%s\n", EMIT_DRA_BEGIN_MARKER);
   emit(&es_code, "    %s %s\n", mnemonic, label);
   emit(&es_code, "%s\n", EMIT_DRA_END_MARKER);
   return true;
}

static bool compile_dra_register_compare_branch(ASTNode *expr, Context *ctx,
                                                const char *label, bool branch_true);

//! @brief Classify an explicit int8_t cast of one raw direct byte.
static bool classify_direct_signed_u8_cast_operand(Context *ctx, ASTNode *expr,
                                                   DirectByteOperand *out) {
   const ASTNode *target_type;
   const ASTNode *target_decl;
   const ASTNode *source_type;
   const ASTNode *source_decl;
   ASTNode *source;
   DirectByteOperand op;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "cast") || expr->count < 2 || !out) return false;
   target_type = cast_expr_target_type(expr);
   target_decl = cast_expr_target_declarator(expr);
   if (!target_type || type_size_from_node(target_type) != 1 ||
       !type_is_signed_integer(target_type) || type_is_bcd_integer(target_type) ||
       (target_decl && declarator_pointer_depth(target_decl) != 0)) return false;
   source = (ASTNode *)unwrap_expr_node(expr->children[1]);
   source_type = expr_value_type(source, ctx);
   source_decl = expr_value_declarator(source, ctx);
   if (!source_type || type_size_from_node(source_type) != 1 ||
       type_is_bcd_integer(source_type) ||
       (source_decl && declarator_pointer_depth(source_decl) != 0)) return false;
   op = classify_direct_raw_byte_operand(ctx, source);
   if (!op.valid) return false;
   *out = op;
   return true;
}

//! @brief Branch on `(int8_t)byte <op> constant` using the byte's sign and value.
//! Constants are restricted to 0..127, where a negative byte is always ordered
//! below the constant and a non-negative byte follows the unsigned comparison.
static bool compile_direct_signed_u8_compare(Context *ctx, ASTNode *expr,
                                             const char *label, bool branch_true) {
   DirectByteOperand op;
   long long constant;
   const char *skip = NULL;
   bool needs_skip = false;

   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!ctx || !expr || expr->count != 2 || !expr->name || !label) return false;
   if (!expr_is_integer_constant_expr(expr->children[1], &constant) ||
       constant < 0 || constant > 127 ||
       type_is_bcd_integer(expr_value_type(expr->children[1], ctx))) return false;
   if (!classify_direct_signed_u8_cast_operand(ctx, expr->children[0], &op)) return false;
   if (!strcmp(expr->name, "<"))
      needs_skip = !branch_true;
   else if (!strcmp(expr->name, ">="))
      needs_skip = branch_true;
   else if (!strcmp(expr->name, "=="))
      needs_skip = branch_true;
   else if (!strcmp(expr->name, "!="))
      needs_skip = !branch_true;
   else return false;

   if (needs_skip) {
      skip = next_label("signed_u8_skip");
      if (!skip) return false;
   }
   emit_load_direct_byte_operand(ctx, &op);
   if (!strcmp(expr->name, "<"))
      emit(&es_code, "    bmi %s\n", branch_true ? label : skip);
   else if (!strcmp(expr->name, ">="))
      emit(&es_code, "    bmi %s\n", branch_true ? skip : label);
   else if (!strcmp(expr->name, "=="))
      emit(&es_code, "    bmi %s\n", branch_true ? skip : label);
   else
      emit(&es_code, "    bmi %s\n", branch_true ? label : skip);
   emit(&es_code, "    cmp #$%02llx\n", constant);
   if (!strcmp(expr->name, "<"))
      emit(&es_code, "    %s %s\n", branch_true ? "bcc" : "bcs", label);
   else if (!strcmp(expr->name, ">="))
      emit(&es_code, "    %s %s\n", branch_true ? "bcs" : "bcc", label);
   else if (!strcmp(expr->name, "=="))
      emit(&es_code, "    %s %s\n", branch_true ? "beq" : "bne", label);
   else
      emit(&es_code, "    %s %s\n", branch_true ? "bne" : "beq", label);
   if (needs_skip) {
      emit(&es_code, "%s:\n", skip);
      free((void *)skip);
   }
   return true;
}

//! @brief Emit a condition as a direct branch to its true edge when supported.
bool compile_condition_branch_true(ASTNode *expr, Context *ctx, const char *label) {
   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr || !label) return false;
   if (compile_dra_flag_branch(expr, label, true)) return true;
   if (compile_dra_register_compare_branch(expr, ctx, label, true)) return true;
   if (compile_direct_signed_u8_compare(ctx, expr, label, true)) return true;
   if (compile_direct_u8_guard_test(ctx, expr, label, true)) return true;
   return false;
}

//! @brief Emit one exact DRA register-vs-byte compare branch.
static bool compile_dra_register_compare_branch(ASTNode *expr, Context *ctx, const char *label, bool branch_true) {
   ASTNode *left;
   ASTNode *right;
   const char *reg;
   const char *mnemonic;
   const char *branch;
   long long value;
   DirectByteOperand operand = {0};
   char buffer[256];
   bool immediate;
   bool strict_greater;
   const char *skip = NULL;

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr || expr->count != 2 || !expr->name) return false;
   left = (ASTNode *) unwrap_expr_node(expr->children[0]);
   right = (ASTNode *) unwrap_expr_node(expr->children[1]);
   if (!left || left->kind != AST_DRA || !(reg = left->strval) ||
       (strcmp(reg, "$A") && strcmp(reg, "$X") && strcmp(reg, "$Y"))) return false;
   mnemonic = !strcmp(reg, "$A") ? "cmp" : (!strcmp(reg, "$X") ? "cpx" : "cpy");
   immediate = expr_is_integer_constant_expr(right, &value) && value >= 0 && value <= 0xff;
   if (!immediate) {
      operand = classify_direct_byte_operand(ctx, right, false);
      if (!direct_byte_operand_is_plain_uint8(&operand) || !operand.direct_memory) return false;
   }
   if (!strcmp(expr->name, ">=")) branch = branch_true ? "bcs" : "bcc";
   else if (!strcmp(expr->name, "<")) branch = branch_true ? "bcc" : "bcs";
   else if (!strcmp(expr->name, "==")) branch = branch_true ? "beq" : "bne";
   else if (!strcmp(expr->name, "!=")) branch = branch_true ? "bne" : "beq";
   else if (!strcmp(expr->name, ">") || !strcmp(expr->name, "<=")) branch = NULL;
   else return false;

   strict_greater = (!strcmp(expr->name, ">") && branch_true) ||
                    (!strcmp(expr->name, "<=") && !branch_true);
   if (branch == NULL && strict_greater) {
      skip = next_label("dra_cmp_skip");
      if (!skip) return false;
   }

   emit(&es_code, "%s\n", EMIT_DRA_BEGIN_MARKER);
   if (immediate) emit(&es_code, "    %s #$%02llx\n", mnemonic, value & 0xff);
   else {
      emit_lvalue_semantic_use(ctx, &operand.lv, "read");
      emit_fixed_address_op(mnemonic, assembler_address_expr(operand.expr, buffer, sizeof(buffer)), operand.offset);
   }
   if (branch == NULL) {
      if (strict_greater) {
         emit(&es_code, "    beq %s\n", skip);
         emit(&es_code, "    bcs %s\n", label);
         emit(&es_code, "%s:\n", skip);
         free((void *) skip);
      }
      else {
         emit(&es_code, "    bcc %s\n", label);
         emit(&es_code, "    beq %s\n", label);
      }
   }
   else {
      emit(&es_code, "    %s %s\n", branch, label);
   }
   emit(&es_code, "%s\n", EMIT_DRA_END_MARKER);
   return true;
}

//! @brief Resolve one directly addressed compare operand of an exact width.
static bool direct_compare_operand(Context *ctx, ASTNode *expr, int size,
                                   LValueRef *out, char *symbol, size_t symbol_size) {
   LValueRef lv;
   ContextEntry entry;
   ASTNode *value = unwrap_fixed_binary_casts(expr, ctx, size);
   if (!ctx || !value || classify_incdec_lvalue_expr(value, NULL, NULL) ||
       !resolve_lvalue(ctx, value, &lv) || !lv.name ||
        lv.size != size || declarator_array_count(lv.declarator) > 0 || type_is_bcd_integer(lv.type) ||
       (!type_is_unsigned_integer(lv.type) && !type_is_signed_integer(lv.type) &&
        declarator_pointer_depth(lv.declarator) == 0) ||
       lv.is_ref || lv.is_absolute_ref || lv.is_swapram || lv.is_bitfield ||
       lv.is_address_view || lv.indirect || lv.needs_runtime_address ||
       lv.offset < 0 || lv.offset == INT_MAX ||
       !(lv.is_static || lv.is_zeropage || lv.is_global)) {
      return false;
   }
   entry = (ContextEntry){ .name = lv.name, .type = lv.type, .declarator = lv.declarator,
      .is_static = lv.is_static, .is_zeropage = lv.is_zeropage, .is_global = lv.is_global,
      .offset = lv.offset, .size = lv.size };
   *out = lv;
   return entry_symbol_name(ctx, &entry, symbol, symbol_size);
}

//! @brief Lower array comparison operands as addresses, not as their stored bytes.
static bool compile_address_compare_operand(ASTNode *expr, Context *ctx, ContextEntry *slot) {
   const ASTNode *decl = expr_value_declarator(expr, ctx);
   if (declarator_pointer_depth(decl) == 0 && declarator_array_count(decl) > 0) {
      expr_match_signature(expr, ctx, NULL, &slot->declarator);
      slot->pointer_access = expr_pointer_access(expr, ctx);
   }
   return compile_expr_to_slot(expr, ctx, slot);
}

//! @brief Compare two directly addressed values and leave A as 0 or 1.
static void emit_direct_compare(const ASTNode *type, const char *op,
                                const LValueRef *lhs, const char *lhs_symbol,
                                const LValueRef *rhs, const char *rhs_symbol,
                                int size, const char *temp_symbol, int temp_offset) {
   const char *true_label = next_label("cmp_true");
   const char *false_label = next_label("cmp_false");
   const char *done_label = next_label("cmp_done");
   bool is_equal = !strcmp(op, "==");
   bool is_le = !strcmp(op, "<=");
   bool is_signed = type_is_signed_integer(type);

   if (!true_label || !false_label || !done_label) {
      error_unreachable("comparison label generation failed");
   }
   if (is_equal) {
      for (int i = size - 1; i >= 0; i--) {
         emit_load_a_from_expr_address(lhs_symbol, lhs->offset + i);
         emit_fixed_address_op("cmp", rhs_symbol, rhs->offset + i);
         emit(&es_code, "    bne %s\n", false_label);
      }
      emit(&es_code, "    jmp %s\n", true_label);
   }
   else {
      int first = size - 1;
      if (is_signed) {
         emit_load_a_from_expr_address(rhs_symbol, rhs->offset + size - 1);
         emit(&es_code, "    eor #$80\n");
         emit_store_a_to_expr_address(temp_symbol, temp_offset);
         emit_load_a_from_expr_address(lhs_symbol, lhs->offset + size - 1);
         emit(&es_code, "    eor #$80\n");
         emit_fixed_address_op("cmp", temp_symbol, temp_offset);
         emit(&es_code, "    bcc %s\n", true_label);
         emit(&es_code, "    bne %s\n", false_label);
         first--;
      }
      for (int i = first; i >= 0; i--) {
         emit_load_a_from_expr_address(lhs_symbol, lhs->offset + i);
         emit_fixed_address_op("cmp", rhs_symbol, rhs->offset + i);
         emit(&es_code, "    bcc %s\n", true_label);
         emit(&es_code, "    bne %s\n", false_label);
      }
      emit(&es_code, "    jmp %s\n", is_le ? true_label : false_label);
   }
   emit(&es_code, "%s:\n", true_label);
   emit(&es_code, "    lda #1\n");
   emit(&es_code, "    bne %s\n", done_label);
   emit(&es_code, "%s:\n", false_label);
   emit(&es_code, "    lda #0\n");
   emit(&es_code, "%s:\n", done_label);
   free((void *) true_label);
   free((void *) false_label);
   free((void *) done_label);
}

//! @brief Compare directly addressed values and branch straight to the false target.
static bool compile_direct_integer_compare_branch_false(ASTNode *expr, Context *ctx,
                                                         const char *false_label,
                                                         const char *shared_bias,
                                                         bool reuse_bias) {
   const ASTNode *type;
   ASTNode *lhs_expr;
   ASTNode *rhs_expr;
   LValueRef lhs;
   LValueRef rhs;
   char lhs_symbol[256];
   char rhs_symbol[256];
   CompilerScratchLease scratch;
   const char *done_label;
   bool is_equal;
   bool is_not_equal;
   bool is_le;
   bool is_ge;
   bool swap = false;
   int size;

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!ctx || !expr || expr->count != 2 || !expr->name) return false;
   is_equal = !strcmp(expr->name, "==");
   is_not_equal = !strcmp(expr->name, "!=");
   is_le = !strcmp(expr->name, "<=");
   is_ge = !strcmp(expr->name, ">=");
   if (!strcmp(expr->name, ">")) swap = true;
   else if (!is_equal && !is_not_equal && strcmp(expr->name, "<") && !is_le && !is_ge) return false;
   lhs_expr = swap ? expr->children[1] : expr->children[0];
   rhs_expr = swap ? expr->children[0] : expr->children[1];
   type = value_compare_integer_work_type(expr->children[0], expr->children[1], ctx, expr);
   if (!type) type = expr_value_type(lhs_expr, ctx);
   size = type ? type_size_from_node(type) : 0;
   if (size <= 0) size = expr_value_size(lhs_expr, ctx);
   if (size <= 0) size = 1;
   if (!direct_compare_operand(ctx, lhs_expr, size, &lhs, lhs_symbol, sizeof(lhs_symbol)) ||
       !direct_compare_operand(ctx, rhs_expr, size, &rhs, rhs_symbol, sizeof(rhs_symbol))) {
      return false;
   }
   require_lvalue_readable(&lhs);
   require_lvalue_readable(&rhs);
   emit_lvalue_semantic_use(ctx, &lhs, "read");
   emit_lvalue_semantic_use(ctx, &rhs, "read");

   if (!shared_bias) compiler_scratch_acquire(ctx, 1, &scratch);
   const char *temp_symbol = shared_bias ? shared_bias : scratch.symbol;
   done_label = next_label("cmp_done");
   if (!done_label) {
      error_unreachable("comparison label generation failed");
   }

   if (is_equal) {
      for (int i = size - 1; i >= 0; i--) {
         emit_load_a_from_expr_address(lhs_symbol, lhs.offset + i);
         emit_fixed_address_op("cmp", rhs_symbol, rhs.offset + i);
         emit(&es_code, "    bne %s\n", false_label);
      }
   }
   else if (is_not_equal) {
      for (int i = size - 1; i >= 0; i--) {
         emit_load_a_from_expr_address(lhs_symbol, lhs.offset + i);
         emit_fixed_address_op("cmp", rhs_symbol, rhs.offset + i);
         if (i) emit(&es_code, "    bne %s\n", done_label);
         else emit(&es_code, "    beq %s\n", false_label);
      }
   }
   else if (is_ge) {
      /* False when lhs < rhs. */
      int first = size - 1;
      if (type_is_signed_integer(type)) {
         if (!reuse_bias) {
            emit_load_a_from_expr_address(rhs_symbol, rhs.offset + size - 1);
            emit(&es_code, "    eor #$80\n");
            emit_store_a_to_expr_address(temp_symbol, 0);
         }
         emit_load_a_from_expr_address(lhs_symbol, lhs.offset + size - 1);
         emit(&es_code, "    eor #$80\n");
         emit_fixed_address_op("cmp", temp_symbol, 0);
         emit(&es_code, "    bcc %s\n", false_label);
         emit(&es_code, "    bne %s\n", done_label);
         first--;
      }
      for (int i = first; i > 0; i--) {
         emit_load_a_from_expr_address(lhs_symbol, lhs.offset + i);
         emit_fixed_address_op("cmp", rhs_symbol, rhs.offset + i);
         emit(&es_code, "    bcc %s\n", false_label);
         emit(&es_code, "    bne %s\n", done_label);
      }
      if (first >= 0) {
         emit_load_a_from_expr_address(lhs_symbol, lhs.offset);
         emit_fixed_address_op("cmp", rhs_symbol, rhs.offset);
         emit(&es_code, "    bcc %s\n", false_label);
      }
   }
   else {
      int first = size - 1;
      if (type_is_signed_integer(type)) {
         if (!reuse_bias) {
            emit_load_a_from_expr_address(rhs_symbol, rhs.offset + size - 1);
            emit(&es_code, "    eor #$80\n");
            emit_store_a_to_expr_address(temp_symbol, 0);
         }
         emit_load_a_from_expr_address(lhs_symbol, lhs.offset + size - 1);
         emit(&es_code, "    eor #$80\n");
         emit_fixed_address_op("cmp", temp_symbol, 0);
         emit(&es_code, "    bcc %s\n", done_label);
         emit(&es_code, "    bne %s\n", false_label);
         first--;
      }
      for (int i = first; i > 0; i--) {
         emit_load_a_from_expr_address(lhs_symbol, lhs.offset + i);
         emit_fixed_address_op("cmp", rhs_symbol, rhs.offset + i);
         emit(&es_code, "    bcc %s\n", done_label);
         emit(&es_code, "    bne %s\n", false_label);
      }
      if (first < 0) {
         if (!is_le) emit(&es_code, "    beq %s\n", false_label);
      }
      else {
         emit_load_a_from_expr_address(lhs_symbol, lhs.offset);
         emit_fixed_address_op("cmp", rhs_symbol, rhs.offset);
         if (is_le) {
            emit(&es_code, "    bcc %s\n", done_label);
            emit(&es_code, "    bne %s\n", false_label);
         }
         else {
            emit(&es_code, "    bcs %s\n", false_label);
         }
      }
   }
   emit(&es_code, "%s:\n", done_label);
   free((void *) done_label);
   if (!shared_bias) compiler_scratch_release(&scratch);
   return true;
}

//! @brief Find the RHS of a signed direct less-than guard without an else arm.
static bool signed_comparison_rhs(Context *ctx, ASTNode *stmt, LValueRef *rhs,
                                  char *symbol, size_t symbol_size) {
   LValueRef lhs;
   char lhs_symbol[256];
   if (!stmt || strcmp(stmt->name, "if_stmt") || stmt->count != 2) return false;
   ASTNode *cond = (ASTNode *) unwrap_expr_node(stmt->children[0]);
   if (!cond || strcmp(cond->name, "<") || cond->count != 2) return false;
   const ASTNode *type = value_compare_integer_work_type(cond->children[0], cond->children[1], ctx, cond);
   if (!type || !type_is_signed_integer(type)) return false;
   int size = type_size_from_node(type);
   return size >= 2 && size <= 4 &&
          direct_compare_operand(ctx, cond->children[0], size, &lhs, lhs_symbol, sizeof(lhs_symbol)) &&
          direct_compare_operand(ctx, cond->children[1], size, rhs, symbol, symbol_size) &&
          !rhs->read_expr && !rhs->write_expr;
}

//! @brief Prove the intervening code consists solely of direct, disjoint copies.
static bool comparison_bias_survives(Context *ctx, ASTNode *body, const char *protected_symbol) {
   if (!body || strcmp(body->name, "statement_list")) return false;
   for (int i = 0; i < body->count; i++) {
      ASTNode *stmt = (ASTNode *) unwrap_expr_node(body->children[i]);
      LValueRef dst, src;
      char dst_symbol[256], src_symbol[256];
      if (!stmt || strcmp(stmt->name, "assign_expr") || stmt->count != 3 ||
          !stmt->children[0]->strval || strcmp(stmt->children[0]->strval, ":=")) return false;
      int size = expr_value_size(stmt->children[1], ctx);
      if (!direct_compare_operand(ctx, stmt->children[1], size, &dst, dst_symbol, sizeof(dst_symbol)) ||
          !direct_compare_operand(ctx, stmt->children[2], size, &src, src_symbol, sizeof(src_symbol)) ||
          dst.read_expr || dst.write_expr || src.read_expr || src.write_expr ||
          strcmp(dst_symbol, protected_symbol) == 0) return false;
   }
   return true;
}

//! @brief Share the sign-biased high byte across adjacent signed less-than guards.
bool compile_signed_comparison_pair(Context *ctx, ASTNode *first, ASTNode *second) {
   LValueRef rhs1, rhs2;
   char symbol1[256], symbol2[256];
   CompilerScratchLease bias;
   if (!ctx || ctx->pointer_low_range_known ||
       !signed_comparison_rhs(ctx, first, &rhs1, symbol1, sizeof(symbol1)) ||
       !signed_comparison_rhs(ctx, second, &rhs2, symbol2, sizeof(symbol2)) ||
       strcmp(symbol1, symbol2) || rhs1.offset != rhs2.offset || rhs1.size != rhs2.size ||
       !comparison_bias_survives(ctx, first->children[1], symbol1)) return false;

   const char *after_first = next_label("if_false");
   const char *after_second = next_label("if_false");
   if (!after_first || !after_second) error_unreachable("comparison label generation failed");

   compiler_scratch_acquire(ctx, 1, &bias);
   if (!compile_direct_integer_compare_branch_false(first->children[0], ctx, after_first, bias.symbol, false))
      error_unreachable("prevalidated comparison changed shape");
   compile_statement_list(first->children[1], ctx);
   emit(&es_code, "%s:\n", after_first);
   emit_statement_source_marker(second);
   if (!compile_direct_integer_compare_branch_false(second->children[0], ctx, after_second, bias.symbol, true))
      error_unreachable("prevalidated comparison changed shape");
   compiler_scratch_release(&bias);
   compile_statement_list(second->children[1], ctx);
   emit(&es_code, "%s:\n", after_second);
   free((void *) after_first);
   free((void *) after_second);
   return true;
}

//! @brief Lower condition branch false from AST/semantic state into generated assembly or linker-visible metadata.
bool compile_condition_branch_false(ASTNode *expr, Context *ctx, const char *false_label) {
   expr = (ASTNode *) unwrap_expr_node(expr);

   if (compile_dra_flag_branch(expr, false_label, false) ||
       compile_dra_register_compare_branch(expr, ctx, false_label, false) ||
       compile_direct_signed_u8_compare(ctx, expr, false_label, false)) {
      return true;
   }

   if (!expr || is_empty(expr)) {
      emit(&es_code, "    jmp %s\n", false_label);
      return true;
   }

   if (expr->count == 1 && !strcmp(expr->name, "!")) {
      if (compile_direct_u8_incdec_test_branch_false(expr->children[0], ctx,
                                                     false_label, true) ||
          compile_direct_u8_test_branch_false(expr->children[0], ctx, false_label,
                                              true)) {
         return true;
      }
      const char *end_label = next_label("not_cond_end");
      if (!end_label) {
         return false;
      }
      if (!compile_condition_branch_false(expr->children[0], ctx, end_label)) {
         free((void *) end_label);
         return false;
      }
      emit(&es_code, "    jmp %s\n", false_label);
      emit(&es_code, "%s:\n", end_label);
      free((void *) end_label);
      return true;
   }

   if (expr->count == 2 && !strcmp(expr->name, "&&")) {
      if (compile_shared_bit_nv_test(ctx, expr, false_label, false)) return true;
      if (compile_direct_u8_compare_chain_branch_false(expr, ctx, false_label)) return true;
      if (!compile_condition_branch_false(expr->children[0], ctx, false_label)) {
         return false;
      }
      return compile_condition_branch_false(expr->children[1], ctx, false_label);
   }

   if (expr->count == 2 && !strcmp(expr->name, "||") &&
       compile_direct_u8_or_chain_branch_false(expr, ctx, false_label)) return true;

   if (expr->count == 2 && !strcmp(expr->name, "||") &&
       compile_direct_u8_outside_range_branch_false(expr, ctx, false_label)) {
      return true;
   }

   if (expr->count == 2 && !strcmp(expr->name, "||")) {
      ASTNode *lhs = (ASTNode *) unwrap_expr_node(expr->children[0]);
      const char *rhs_label = NULL;
      const char *end_label = next_label("or_end");
      if (!end_label) {
         return false;
      }

      /* A memory-masked comparison has a compact true edge as well as a
         false edge. Keep existing scalar/constant-mask lowering unchanged. */
      ASTNode *masked_lhs = lhs && lhs->count == 2
         ? (ASTNode *)unwrap_expr_node(lhs->children[0]) : NULL;
      long long mask_constant;
      if (masked_lhs && masked_lhs->count == 2 && !strcmp(masked_lhs->name, "&") &&
          !expr_is_integer_constant_expr(masked_lhs->children[1], &mask_constant) &&
          compile_direct_u8_guard_test(ctx, lhs, NULL, true)) {
         compile_direct_u8_guard_test(ctx, lhs, end_label, true);
         if (!compile_condition_branch_false(expr->children[1], ctx, false_label)) {
            free((void *)end_label);
            return false;
         }
         emit(&es_code, "%s:\n", end_label);
         free((void *)end_label);
         return true;
      }

      /* !A || B is false only when A is true and B is false.  Branching to
         the OR end when A is false avoids the generic branch-plus-JMP bridge
         and is both smaller and closer to how this expression is written by
         hand on a 6502. */
      if (lhs && lhs->count == 1 && !strcmp(lhs->name, "!")) {
         if (!compile_condition_branch_false(lhs->children[0], ctx, end_label) ||
             !compile_condition_branch_false(expr->children[1], ctx, false_label)) {
            free((void *) end_label);
            return false;
         }
         emit(&es_code, "%s:\n", end_label);
         free((void *) end_label);
         return true;
      }

      rhs_label = next_label("or_rhs");
      if (!rhs_label) {
         free((void *) end_label);
         return false;
      }
      if (!compile_condition_branch_false(expr->children[0], ctx, rhs_label)) {
         free((void *) rhs_label);
         free((void *) end_label);
         return false;
      }
      emit(&es_code, "    jmp %s\n", end_label);
      emit(&es_code, "%s:\n", rhs_label);
      if (!compile_condition_branch_false(expr->children[1], ctx, false_label)) {
         free((void *) rhs_label);
         free((void *) end_label);
         return false;
      }
      emit(&es_code, "%s:\n", end_label);
      free((void *) rhs_label);
      free((void *) end_label);
      return true;
   }

   if (expr->kind == AST_INTEGER) {
      if (!expr->strval || !strcmp(expr->strval, "0")) {
         emit(&es_code, "    jmp %s\n", false_label);
      }
      return true;
   }

   require_no_mixed_signed_integer_binary_expr(expr, ctx);

   if (compile_direct_u8_incdec_test_branch_false(expr, ctx, false_label, false)) {
      return true;
   }

   if (compile_direct_u8_compare_branch_false(expr, ctx, false_label)) {
      return true;
   }

   if (compile_direct_integer_compare_branch_false(expr, ctx, false_label, NULL, false)) {
      return true;
   }

   if (compile_direct_u8_test_branch_false(expr, ctx, false_label, false)) {
      return true;
   }

   if (expr->count == 2 &&
       (!strcmp(expr->name, "==") || !strcmp(expr->name, "!=") ||
        !strcmp(expr->name, "<")  || !strcmp(expr->name, ">")  ||
        !strcmp(expr->name, "<=") || !strcmp(expr->name, ">="))) {
      const ASTNode *lhs_type = expr_value_type(expr->children[0], ctx);
      const ASTNode *rhs_type = expr_value_type(expr->children[1], ctx);
      const ASTNode *type = NULL;
      int size;
      int compare_size;
      CompilerScratchLease scratch;
      ContextEntry lhs;
      ContextEntry rhs;
      const char *helper = NULL;
      bool invert = false;
      bool ok;

      type = value_compare_integer_work_type(expr->children[0], expr->children[1], ctx, expr);
      if (!type) {
         type = lhs_type ? lhs_type : rhs_type;
      }
      size = type ? type_size_from_node(type) : 0;
      if (size <= 0) {
         size = expr_value_size(expr->children[0], ctx);
      }
      if (size <= 0) {
         size = expr_value_size(expr->children[1], ctx);
      }
      if (size <= 0) {
         size = 1;
      }
      compare_size = size * 2;
      compiler_scratch_acquire(ctx, compare_size, &scratch);
      compiler_scratch_activate(ctx, &scratch);

      ASTNode *lhs_expr = expr->children[0];
      ASTNode *rhs_expr = expr->children[1];
      if (!strcmp(expr->name, "==")) {
         helper = "==";
      }
      else if (!strcmp(expr->name, "!=")) {
         helper = "==";
         invert = true;
      }
      else if (!strcmp(expr->name, "<")) {
         helper = "<";
      }
      else if (!strcmp(expr->name, ">")) {
         helper = "<";
         ASTNode *t = lhs_expr; lhs_expr = rhs_expr; rhs_expr = t;
      }
      else if (!strcmp(expr->name, "<=")) {
         helper = "<=";
      }
      else if (!strcmp(expr->name, ">=")) {
         helper = "<=";
         ASTNode *t = lhs_expr; lhs_expr = rhs_expr; rhs_expr = t;
      }

      LValueRef lhs_lv;
      LValueRef rhs_lv;
      char lhs_symbol[256];
      char rhs_symbol[256];
      if (direct_compare_operand(ctx, lhs_expr, size, &lhs_lv, lhs_symbol, sizeof(lhs_symbol)) &&
          direct_compare_operand(ctx, rhs_expr, size, &rhs_lv, rhs_symbol, sizeof(rhs_symbol))) {
         require_lvalue_readable(&lhs_lv);
         require_lvalue_readable(&rhs_lv);
         emit_lvalue_semantic_use(ctx, &lhs_lv, "read");
         emit_lvalue_semantic_use(ctx, &rhs_lv, "read");
         emit_direct_compare(type, helper, &lhs_lv, lhs_symbol, &rhs_lv, rhs_symbol,
                             size, compiler_scratch_active_symbol(), 0);
      }
      else {
         lhs = (ContextEntry){ .name = "$lhs", .type = type, .declarator = NULL, .is_static = false, .is_zeropage = false, .is_global = false, .target_typed = true, .offset = 0, .size = size };
         rhs = (ContextEntry){ .name = "$rhs", .type = type, .declarator = NULL, .is_static = false, .is_zeropage = false, .is_global = false, .target_typed = true, .offset = size, .size = size };
          if (type && !strcmp(type_name_from_node(type), "*")) {
             ok = compile_address_compare_operand(lhs_expr, ctx, &lhs) &&
                  compile_address_compare_operand(rhs_expr, ctx, &rhs);
          }
          else {
             ok = compile_expr_to_slot(lhs_expr, ctx, &lhs) &&
                  compile_expr_to_slot(rhs_expr, ctx, &rhs);
          }
         if (!ok) {
            compiler_scratch_deactivate(ctx, &scratch);
            compiler_scratch_release(&scratch);
            return false;
         }
          emit_fixed_compare_scratch(type, helper, lhs.offset, rhs.offset, size, false);
      }
      compiler_scratch_deactivate(ctx, &scratch);
      compiler_scratch_release(&scratch);
      emit(&es_code, "    %s %s\n", invert ? "bne" : "beq", false_label);
      return true;
   }

   {
      const ASTNode *type = expr_value_type(expr, ctx);
      int size = expr_value_size(expr, ctx);
      return compile_truthy_expr_branch_false(expr, ctx, type, NULL, size, false_label);
   }
}

//! @brief Assign a one- through four-byte integer/pointer constant without a fixed BSS bridge object.
static bool compile_direct_scalar_constant_assignment(Context *ctx,
                                                       const LValueRef *dst,
                                                       ASTNode *rhs) {
   InitConstValue value = {0};
   ContextEntry entry;
   const ASTNode *encoding_type;
   char symbol[256];
   unsigned char encoded[4] = {0, 0, 0, 0};

   if (!dst || dst->is_swapram || dst->size < 1 || dst->size > 4 || dst->is_bitfield ||
       !eval_constant_initializer_expr_in_scope(rhs, ctx, &value) ||
       value.kind != INIT_CONST_INT) {
      return false;
   }
   encoding_type = dst->type;
   if (declarator_pointer_depth(dst->declarator) > 0) {
      /* A pointer's type node describes its pointee, not the address value.
         Only plain direct objects take this path; keep ref/hardware/indirect
         writes and constants needing truncation on their established paths. */
      if (dst->is_ref || dst->is_absolute_ref || dst->indirect ||
          dst->needs_runtime_address ||
          (!dst->is_static && !dst->is_zeropage && !dst->is_global) ||
          value.i < 0 || (unsigned long long)value.i >= (1ULL << (dst->size * 8))) {
         return false;
      }
      encoding_type = required_typename_node("*");
   }
   else if (!integer_value_fits_type(value.i, dst->type)) {
      return false;
   }
   if (!encode_integer_initializer_value(value.i, encoded, dst->size, encoding_type)) {
      return false;
   }

   if (dst->is_absolute_ref && !dst->indirect && !dst->needs_runtime_address) {
      if (!dst->write_expr || !*dst->write_expr) {
         return false;
      }
      for (int i = 0; i < dst->size; i++) {
         emit(&es_code, "    lda #$%02x\n", (unsigned)encoded[i]);
         emit_store_a_to_expr_address(dst->write_expr, dst->offset + i);
      }
      return true;
   }

   if (!dst->indirect && !dst->needs_runtime_address &&
       (dst->is_static || dst->is_zeropage || dst->is_global)) {
      entry = (ContextEntry){ .name = dst->name, .type = dst->type,
         .declarator = dst->declarator, .is_static = dst->is_static,
         .is_zeropage = dst->is_zeropage, .is_global = dst->is_global,
         .offset = dst->offset, .size = dst->size };
      if (!entry_symbol_name(ctx, &entry, symbol, sizeof(symbol))) {
         return false;
      }
      {
         char expr_buf[256];
         const char *formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));
         for (int i = 0; i < dst->size; i++) {
            emit(&es_code, "    lda #$%02x\n", (unsigned)encoded[i]);
            if (dst->offset + i == 0)
               emit(&es_code, "    sta %s\n", formatted);
            else
               emit(&es_code, "    sta %s + %d\n", formatted, dst->offset + i);
         }
      }
      return true;
   }

   /* The remaining direct-scratch and indirect forms are byte-only. Wider
      constants fall back to the established generic lvalue path. */
   if (dst->size != 1) {
      return false;
   }
   if (!dst->indirect && !dst->needs_runtime_address && !dst->is_static &&
       !dst->is_zeropage && !dst->is_global && dst->offset >= 0) {
      emit(&es_code, "    lda #$%02x\n", (unsigned)encoded[0]);
      emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst->offset);
      return true;
   }

   if (!emit_prepare_lvalue_ptr(ctx, dst, LVALUE_ACCESS_WRITE)) {
      return false;
   }
   emit(&es_code, "    lda #$%02x\n", (unsigned)encoded[0]);
   emit(&es_code, "    ldy #0\n");
   emit(&es_code, "    sta (ptr0),y\n");
   return true;
}

//! @brief Copy an equal-width binary address into an ordinary direct pointer object.
static bool compile_direct_pointer_integer_assignment(Context *ctx,
                                                       const LValueRef *dst,
                                                       ASTNode *rhs) {
   LValueRef src;
   char dst_symbol[256];
   char src_symbol[256];

   if (!ctx || !dst || declarator_pointer_depth(dst->declarator) == 0 ||
       dst->size < 1 || dst->size > 4 || dst->is_ref || dst->is_absolute_ref ||
       dst->is_swapram || dst->is_bitfield || dst->indirect ||
       dst->needs_runtime_address || dst->offset < 0 ||
       (!dst->is_static && !dst->is_global && !dst->is_zeropage) ||
       classify_incdec_lvalue_expr(rhs, NULL, NULL) ||
       !resolve_ref_argument_lvalue(ctx, rhs, &src) || src.size != dst->size ||
       declarator_pointer_depth(src.declarator) != 0 ||
       declarator_array_count(src.declarator) != 0 ||
       !type_is_unsigned_integer(src.type) || type_is_bcd_integer(src.type) ||
       src.is_ref || src.is_absolute_ref || src.is_swapram || src.is_bitfield ||
       src.indirect || src.needs_runtime_address || src.offset < 0 ||
       (!src.is_static && !src.is_global && !src.is_zeropage) ||
       !lvalue_fixed_symbol_name(ctx, dst, dst_symbol, sizeof(dst_symbol)) ||
       !lvalue_fixed_symbol_name(ctx, &src, src_symbol, sizeof(src_symbol))) {
      return false;
   }

   /* Direct stores run low byte first. Preserve the generic snapshot when a
      shifted destination would overwrite a source byte not yet loaded. */
   if (!strcmp(dst_symbol, src_symbol) && dst->offset > src.offset &&
       (long long)dst->offset - src.offset < src.size) {
      return false;
   }
   require_lvalue_readable(&src);
   return emit_copy_lvalue_to_symbol(ctx, dst_symbol, dst->offset, &src, dst->size);
}

//! @brief Lower packed-BCD +=/-= from a runtime-indexed direct array element.
//!
//! This keeps ordinary score-digit editing out of the generic pointer/multiply
//! machinery. The source array and destination must have the same packed-BCD
//! width; the runtime index is an ordinary direct uint8_t expression.
static bool compile_direct_bcd_array_compound(Context *ctx, const LValueRef *dst,
                                               const char *op, ASTNode *rhs) {
   ASTNode *index;
   LValueRef src;
   char dst_symbol[256];
   char src_symbol[256];
   char dst_buf[256];
   char src_buf[256];
   const char *dst_fmt;
   const char *src_fmt;
   int size;

   if (!dst || !op || (strcmp(op, "+=") && strcmp(op, "-=")) ||
       !type_is_bcd_integer(dst->type) || dst->is_bitfield || dst->is_absolute_ref ||
       dst->indirect || dst->needs_runtime_address ||
       (!dst->is_static && !dst->is_zeropage && !dst->is_global) ||
       !(index = direct_single_subscript_expr(rhs)) ||
       !direct_u8_expr_supported(ctx, index) ||
       !resolve_ref_argument_lvalue(ctx, rhs, &src) || src.is_bitfield ||
       src.is_absolute_ref || src.indirect || src.is_ref ||
       !src.needs_runtime_address || !src.name ||
       declarator_pointer_depth(src.base_declarator) > 0 ||
       declarator_array_count(src.base_declarator) <= 0 ||
       !type_is_bcd_integer(src.type) ||
       strcmp(type_name_from_node(src.type), type_name_from_node(dst->type))) {
      return false;
   }

   size = dst->size;
   if (size < 1 || size > 4 || src.size != size ||
       declarator_first_element_size(src.base_type, src.base_declarator) != size ||
       !direct_lvalue_base_symbol(ctx, dst, dst_symbol, sizeof(dst_symbol)) ||
       !direct_lvalue_base_symbol(ctx, &src, src_symbol, sizeof(src_symbol))) {
      return false;
   }
   /* Y holds the scaled byte offset. For multi-byte elements, a table larger
      than one page can have valid indices whose offset exceeds 255; let the
      generic 16-bit address path handle those instead of truncating it. */
   if (size > 1 &&
       declarator_storage_size(src.base_type, src.base_declarator) > 256) {
      return false;
   }

   if (!compile_direct_u8_expr_to_a(ctx, index)) {
      return false;
   }
   if (size == 2) {
      emit(&es_code, "    asl\n");
   }
   else if (size == 3) {
      DirectByteOperand index_operand;

      /* For a directly addressable byte index, form 3*index as 2*index+index
         straight from the original storage.  The old lowering parked index in
         runtime arg0 solely to recover it after ASL; that cost one persistent
         zero-page byte even though the source value is still directly readable. */
      if (classify_direct_u8_value_operand(ctx, index, &index_operand) &&
          direct_byte_operand_is_alu_memory(&index_operand)) {
         emit(&es_code, "    asl\n");
         emit(&es_code, "    clc\n");
         if (!emit_alu_direct_byte_operand(ctx, "adc", &index_operand)) {
            return false;
         }
      }
      else {
         emit(&es_code, "    sta arg0\n");
         emit(&es_code, "    asl\n");
         emit(&es_code, "    clc\n");
         emit(&es_code, "    adc arg0\n");
      }
   }
   else if (size == 4) {
      emit(&es_code, "    asl\n    asl\n");
   }
   emit(&es_code, "    tay\n");

   dst_fmt = assembler_address_expr(dst_symbol, dst_buf, sizeof(dst_buf));
   src_fmt = assembler_address_expr(src_symbol, src_buf, sizeof(src_buf));
   emit_lvalue_semantic_use(ctx, dst, "read");
   emit_lvalue_semantic_use(ctx, dst, "write");
   emit_lvalue_semantic_use(ctx, &src, "read");
   emit(&es_code, "    sed\n");
   emit(&es_code, !strcmp(op, "+=") ? "    clc\n" : "    sec\n");
   for (int i = 0; i < size; i++) {
      if (dst->offset + i == 0)
         emit(&es_code, "    lda %s\n", dst_fmt);
      else
         emit(&es_code, "    lda %s + %d\n", dst_fmt, dst->offset + i);
      if (src.base_offset == 0)
         emit(&es_code, !strcmp(op, "+=") ? "    adc %s,y\n" : "    sbc %s,y\n", src_fmt);
      else
         emit(&es_code, !strcmp(op, "+=") ? "    adc %s + %d,y\n" : "    sbc %s + %d,y\n",
              src_fmt, src.base_offset);
      if (dst->offset + i == 0)
         emit(&es_code, "    sta %s\n", dst_fmt);
      else
         emit(&es_code, "    sta %s + %d\n", dst_fmt, dst->offset + i);
      if (i + 1 < size) emit(&es_code, "    iny\n");
   }
   emit(&es_code, "    cld\n");
   return true;
}

//! @brief Lower one ordinary unsigned-byte compound update by a constant.
static bool compile_direct_u8_constant_update(Context *ctx, ASTNode *target,
                                              const char *op, ASTNode *rhs) {
   DirectByteOperand dst;
   unsigned char value;

   if (!op || (strcmp(op, "+=") && strcmp(op, "-=") && strcmp(op, "&=") &&
               strcmp(op, "|=") && strcmp(op, "^=") && strcmp(op, "<<=") &&
               strcmp(op, ">>="))) {
      return false;
   }
   dst = classify_direct_byte_operand(ctx, target, false);
   if (!direct_byte_operand_is_plain_uint8(&dst) ||
       !eval_direct_byte_constant(rhs, dst.lv.type, &value)) {
      return false;
   }

   if ((!strcmp(op, "+=") || !strcmp(op, "-=")) && value == 1 &&
       emit_modify_direct_byte_operand(&dst, !strcmp(op, "+="))) {
      return true;
   }

   if (!strcmp(op, "+=") || !strcmp(op, "-=")) {
      if (value == 0 && !dst.lv.is_absolute_ref) {
         return true;
      }
      if (!emit_load_direct_byte_operand_impl(ctx, &dst, false)) {
         return false;
      }
      emit(&es_code, !strcmp(op, "+=") ? "    clc\n    adc #$%02x\n" :
                                         "    sec\n    sbc #$%02x\n",
           (unsigned int) value);
   }
   else if (!strcmp(op, "&=")) {
      if (value == 0xff && !dst.lv.is_absolute_ref) {
         return true;
      }
      if (value == 0) {
         if (dst.lv.is_absolute_ref &&
             !emit_load_direct_byte_operand_impl(ctx, &dst, false)) {
            return false;
         }
         emit(&es_code, "    lda #0\n");
      }
      else {
         if (!emit_load_direct_byte_operand_impl(ctx, &dst, false)) {
            return false;
         }
         emit(&es_code, "    and #$%02x\n", (unsigned int) value);
      }
   }
   else if (!strcmp(op, "<<=") || !strcmp(op, ">>=")) {
      if (value >= 8) return false;
      if (value == 0 && !dst.lv.is_absolute_ref) return true;
      if (!emit_load_direct_byte_operand_impl(ctx, &dst, false)) return false;
      for (unsigned int i = 0; i < value; i++) {
         emit(&es_code, !strcmp(op, "<<=") ? "    asl\n" : "    lsr\n");
      }
   }
   else if (!strcmp(op, "|=")) {
      if (value == 0 && !dst.lv.is_absolute_ref) {
         return true;
      }
      if (value == 0xff) {
         if (dst.lv.is_absolute_ref &&
             !emit_load_direct_byte_operand_impl(ctx, &dst, false)) {
            return false;
         }
         emit(&es_code, "    lda #$ff\n");
      }
      else {
         if (!emit_load_direct_byte_operand_impl(ctx, &dst, false)) {
            return false;
         }
         emit(&es_code, "    ora #$%02x\n", (unsigned int) value);
      }
   }
   else {
      if (value == 0 && !dst.lv.is_absolute_ref) {
         return true;
      }
      if (!emit_load_direct_byte_operand_impl(ctx, &dst, false)) {
         return false;
      }
      emit(&es_code, "    eor #$%02x\n", (unsigned int) value);
   }

   return emit_store_a_to_direct_byte_operand(&dst);
}

//! @brief Lower a direct unsigned-byte scalar compound update from another direct byte.
static bool compile_direct_u8_scalar_update(Context *ctx, ASTNode *target,
                                             const char *op, ASTNode *rhs) {
   DirectByteOperand dst;
   DirectByteOperand src;
   const char *alu;

   if (!op || (strcmp(op, "+=") && strcmp(op, "-=") && strcmp(op, "&=") &&
               strcmp(op, "|=") && strcmp(op, "^="))) {
      return false;
   }
   dst = classify_direct_byte_operand(ctx, target, false);
   if (!direct_byte_operand_is_plain_uint8(&dst) || dst.lv.object_is_const ||
       dst.lv.is_absolute_ref || !classify_direct_u8_value_operand(ctx, rhs, &src) ||
       !direct_byte_operand_is_alu_memory(&src)) {
      return false;
   }

   require_lvalue_readable(&dst.lv);
   require_lvalue_writable(&dst.lv);
   if (!emit_load_direct_byte_operand(ctx, &dst)) {
      return false;
   }
   if (!strcmp(op, "+=")) {
      emit(&es_code, "    clc\n");
      alu = "adc";
   }
   else if (!strcmp(op, "-=")) {
      emit(&es_code, "    sec\n");
      alu = "sbc";
   }
   else if (!strcmp(op, "&=")) alu = "and";
   else if (!strcmp(op, "|=")) alu = "ora";
   else alu = "eor";
   if (!emit_alu_direct_byte_operand(ctx, alu, &src)) {
      return false;
   }
   emit_lvalue_semantic_use(ctx, &dst.lv, "write");
   return emit_store_a_to_direct_byte_operand(&dst);
}

//! @brief Lower one X-indexed direct byte-array +=/-= from a direct byte value.
static bool compile_direct_u8_array_scalar_update(Context *ctx, ASTNode *target,
                                                  const char *op, ASTNode *rhs) {
   DirectByteOperand dst;
   DirectByteOperand src;

   if (!op || (strcmp(op, "+=") && strcmp(op, "-=")) ||
       !classify_direct_u8_indexed_x_operand(ctx, target, &dst) ||
       !direct_byte_operand_is_plain_uint8(&dst) || dst.lv.object_is_const ||
       !classify_direct_u8_value_operand(ctx, rhs, &src) ||
       !direct_byte_operand_is_alu_memory(&src)) {
      return false;
   }

   require_lvalue_readable(&dst.lv);
   require_lvalue_writable(&dst.lv);
   if (!emit_load_direct_byte_operand(ctx, &dst)) {
      return false;
   }
   emit(&es_code, !strcmp(op, "+=") ? "    clc\n" : "    sec\n");
   if (!emit_alu_direct_byte_operand(ctx, !strcmp(op, "+=") ? "adc" : "sbc", &src)) {
      return false;
   }
   emit_lvalue_semantic_use(ctx, &dst.lv, "write");
   return emit_store_a_to_direct_byte_operand(&dst);
}

//! @brief Lower scalar-byte +=/-= from one runtime-indexed direct byte array.
static bool compile_direct_u8_scalar_array_update(Context *ctx, ASTNode *target,
                                                  const char *op, ASTNode *rhs) {
   DirectByteOperand dst;
   LValueRef src;
   ASTNode *index;
   char symbol[256];
   char expr_buf[256];
   const char *formatted;
   char reg;

   if (!op || (strcmp(op, "+=") && strcmp(op, "-=")) ||
       !(index = direct_single_subscript_expr(rhs))) {
      return false;
   }
   dst = classify_direct_byte_operand(ctx, target, false);
   if (!direct_byte_operand_is_plain_uint8(&dst) || dst.lv.is_absolute_ref ||
       !resolve_ref_argument_lvalue(ctx, rhs, &src) || src.size != 1 ||
       src.is_bitfield || src.is_absolute_ref || src.is_ref ||
       declarator_array_count(src.base_declarator) <= 0 ||
       declarator_first_element_size(src.base_type, src.base_declarator) != 1 ||
       type_is_signed_integer(src.type) || type_is_bcd_integer(src.type) ||
       !direct_lvalue_base_symbol(ctx, &src, symbol, sizeof(symbol)) ||
       !direct_u8_expr_supported(ctx, index)) {
      return false;
   }

   /* Keep an active X-backed loop counter intact when the table uses another
      runtime index.  If the table index is the counter itself, X is already
      exactly the register we want. */
   reg = direct_u8_array_index_register(ctx, index);
   if (!compile_direct_u8_expr_to_index_register(ctx, index, reg)) {
      return false;
   }
   if (!emit_load_direct_byte_operand_impl(ctx, &dst, false)) {
      return false;
   }
   formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));
   emit_lvalue_semantic_use(ctx, &dst.lv, "read");
   emit_lvalue_semantic_use(ctx, &dst.lv, "write");
   emit_lvalue_semantic_use(ctx, &src, "read");
   emit(&es_code, !strcmp(op, "+=") ? "    clc\n" : "    sec\n");
   if (src.base_offset == 0) {
      emit(&es_code, reg == 'x' ?
           (!strcmp(op, "+=") ? "    adc %s,x\n" : "    sbc %s,x\n") :
           (!strcmp(op, "+=") ? "    adc %s,y\n" : "    sbc %s,y\n"),
           formatted);
   }
   else {
      emit(&es_code, reg == 'x' ?
           (!strcmp(op, "+=") ? "    adc %s + %d,x\n" : "    sbc %s + %d,x\n") :
           (!strcmp(op, "+=") ? "    adc %s + %d,y\n" : "    sbc %s + %d,y\n"),
           formatted, src.base_offset);
   }
   return emit_store_a_to_direct_byte_operand(&dst);
}

//! @brief Lower dst := byte-lvalue (+|-) constant without generic expression scratch.
static bool compile_direct_u8_copy_constant_assignment(Context *ctx,
                                                       ASTNode *target,
                                                       ASTNode *rhs) {
   DirectByteOperand dst;
   DirectByteOperand src;
   ASTNode *constant_expr = NULL;
   const char *op;
   unsigned char value;

   rhs = (ASTNode *) unwrap_expr_node(rhs);
   if (!rhs || rhs->count != 2 || (strcmp(rhs->name, "+") && strcmp(rhs->name, "-"))) {
      return false;
   }
   op = rhs->name;
   dst = classify_direct_byte_operand(ctx, target, false);
   if (!direct_byte_operand_is_plain_uint8(&dst)) {
      return false;
   }

   src = classify_direct_byte_operand(ctx, rhs->children[0], false);
   if (direct_byte_operand_is_plain_uint8(&src)) {
      constant_expr = rhs->children[1];
   }
   else if (!strcmp(op, "+")) {
      src = classify_direct_byte_operand(ctx, rhs->children[1], false);
      if (!direct_byte_operand_is_plain_uint8(&src)) {
         return false;
      }
      constant_expr = rhs->children[0];
   }
   else {
      return false;
   }
   if (!eval_direct_byte_constant(constant_expr, src.lv.type, &value) ||
       !emit_load_direct_byte_operand(ctx, &src)) {
      return false;
   }
   if (value != 0) {
      emit(&es_code, !strcmp(op, "+") ? "    clc\n    adc #$%02x\n" :
                                        "    sec\n    sbc #$%02x\n",
           (unsigned int) value);
   }
   return emit_store_a_to_direct_byte_operand(&dst);
}

//! @brief Lower dst := !byte-lvalue without generic expression scratch.
static bool compile_direct_u8_not_assignment(Context *ctx, ASTNode *target,
                                             ASTNode *rhs) {
   DirectByteOperand dst;
   DirectByteOperand src;
   const char *zero_label;
   const char *end_label;

   rhs = (ASTNode *) unwrap_expr_node(rhs);
   if (!rhs || rhs->count != 1 || strcmp(rhs->name, "!")) {
      return false;
   }
   dst = classify_direct_byte_operand(ctx, target, false);
   src = classify_direct_byte_operand(ctx, rhs->children[0], false);
   if (!direct_byte_operand_is_plain_uint8(&dst) ||
       !direct_byte_operand_is_plain_uint8(&src) ||
       !emit_load_direct_byte_operand(ctx, &src)) {
      return false;
   }

   zero_label = next_label("u8_not_zero");
   end_label = next_label("u8_not_end");
   if (!zero_label || !end_label) {
      free((void *) zero_label);
      free((void *) end_label);
      return false;
   }
   emit(&es_code, "    beq %s\n", zero_label);
   emit(&es_code, "    lda #0\n");
   emit(&es_code, "    jmp %s\n", end_label);
   emit(&es_code, "%s:\n", zero_label);
   emit(&es_code, "    lda #1\n");
   emit(&es_code, "%s:\n", end_label);
   free((void *) zero_label);
   free((void *) end_label);
   return emit_store_a_to_direct_byte_operand(&dst);
}

//! @brief Evaluate a byte directly into a write-only/read-write absolute binding.
//!
//! This avoids allocating a one-byte BSS object merely to bridge an indexed
//! source and a memory-mapped VCS register.
static bool compile_direct_byte_lvalue_to_absolute_ref(Context *ctx,
                                                       const LValueRef *dst,
                                                       ASTNode *rhs) {
   LValueRef src;

   if (!dst || !dst->is_absolute_ref || dst->is_bitfield || dst->size != 1 ||
       dst->indirect || dst->needs_runtime_address ||
       !dst->write_expr || !*dst->write_expr) {
      return false;
   }

   /* Use the same byte-expression lowering as ordinary RAM assignments. In
      particular a ROM table lookup needs LDA table,X/Y, not a runtime pointer
      and shift helper. Its index lowering already preserves unrelated live X. */
   if (!type_is_signed_integer(dst->type) && !type_is_bcd_integer(dst->type) &&
       declarator_pointer_depth(dst->declarator) == 0 &&
       direct_u8_expr_supported(ctx, rhs)) {
      require_lvalue_writable(dst);
      if (!compile_direct_u8_expr_to_a(ctx, rhs)) return false;
      emit_lvalue_semantic_use(ctx, dst, "write");
      return emit_store_a_to_direct_byte_lvalue(ctx, dst);
   }
   if (!resolve_ref_argument_lvalue(ctx, rhs, &src) || src.is_bitfield || src.size != 1)
      return false;

   if (src.is_absolute_ref && src.read_expr && *src.read_expr &&
       !src.indirect && !src.needs_runtime_address) {
      emit_load_a_from_expr_address(src.read_expr, src.offset);
   }
   else {
      if (!emit_prepare_lvalue_ptr(ctx, &src, LVALUE_ACCESS_READ)) {
         return false;
      }
      emit(&es_code, "    ldy #0\n");
      emit(&es_code, "    lda (ptr0),y\n");
   }
   emit_store_a_to_expr_address(dst->write_expr, dst->offset);
   return true;
}

//! @brief Store a fixed assignment value into a simple absolute external binding without pointer setup.
static bool emit_fixed_assignment_value_to_lvalue(Context *ctx, const LValueRef *dst,
                                                  const char *symbol, int size) {
   return emit_copy_preserved_symbol_to_lvalue(ctx, dst, symbol, size);
}

//! @brief Increment a directly stored byte pointer whose expression result is unused.
//! Never use 6502 RMW on hardware/ref/swapram or runtime-addressed storage.
//! Valued prefix/postfix expressions and non-unit strides keep their normal path.
static bool compile_discarded_byte_pointer_increment(Context *ctx, ASTNode *expr) {
   LValueRef lv;
   ContextEntry entry;
   bool increment;
   char symbol[256];
   char expr_buf[256];
   const char *formatted;
   const char *done;

   if (!classify_incdec_lvalue_expr(expr, &increment, NULL) || !increment ||
       !resolve_lvalue(ctx, expr, &lv) || lv.size != 2 ||
       declarator_pointer_depth(lv.declarator) != 1 ||
       declarator_array_count(lv.declarator) != 0 ||
       declarator_first_element_size(lv.type, lv.declarator) != 1 ||
       lv.is_absolute_ref || lv.is_ref || lv.is_swapram || lv.is_bitfield ||
       lv.indirect || lv.needs_runtime_address || lv.offset < 0 || lv.offset == INT_MAX)
      return false;
   if (lv.is_static || lv.is_zeropage || lv.is_global) {
      entry = (ContextEntry){ .name = lv.name, .type = lv.type,
         .declarator = lv.declarator, .is_static = lv.is_static,
         .is_zeropage = lv.is_zeropage, .is_global = lv.is_global };
      if (!entry_symbol_name(ctx, &entry, symbol, sizeof(symbol))) return false;
   }
   else {
      snprintf(symbol, sizeof(symbol), "%s", compiler_scratch_active_symbol());
   }
   require_lvalue_readable(&lv);
   require_lvalue_writable(&lv);
   done = next_label("ptr_inc_done");
   if (!done) error_unreachable("unable to allocate pointer-increment label");
   formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));
   emit_lvalue_semantic_use(ctx, &lv, "read");
   emit_lvalue_semantic_use(ctx, &lv, "write");
   if (lv.offset) emit(&es_code, "    inc %s + %d\n", formatted, lv.offset);
   else emit(&es_code, "    inc %s\n", formatted);
   emit(&es_code, "    bne %s\n    inc %s + %d\n%s:\n",
        done, formatted, lv.offset + 1, done);
   free((void *)done);
   if (ctx && ctx->pointer_low_range_name && lv.name &&
       !strcmp(ctx->pointer_low_range_name, lv.name)) {
      ctx->pointer_low_range_known = false;
      ctx->pointer_low_range_name = NULL;
   }
   return true;
}

//! @brief Strip an explicit unsigned binary word cast, without accepting effects.
static ASTNode *split_address_word_cast(ASTNode *expr) {
   const ASTNode *type;
   const ASTNode *decl;
   expr = (ASTNode *)unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "cast") || expr->count != 2) return NULL;
   type = cast_expr_target_type(expr);
   decl = cast_expr_target_declarator(expr);
   if (!type || type_size_from_node(type) != 2 || !type_is_unsigned_integer(type) ||
       type_is_bcd_integer(type) || declarator_pointer_depth(decl) ||
       declarator_array_count(decl)) return NULL;
   return (ASTNode *)unwrap_expr_node(expr->children[1]);
}

//! @brief Assemble unsigned split-table words, optionally adding a byte for a pointer store.
//! Read-only ordinary tables and a fixed ordinary addend permit moving its read
//! before the high-table read. A distinct writable destination cannot alias ROM.
//! LDA/STA preserve the low ADC carry until ADC #0 computes the upper byte.
static void load_split_indexed_byte(Context *ctx, const DirectByteOperand *op, bool use_y) {
   if (use_y) {
      char buffer[256];
      const char *symbol = assembler_address_expr(op->expr, buffer, sizeof(buffer));
      emit_lvalue_semantic_use(ctx, &op->lv, "read");
      if (op->offset) emit(&es_code, "    lda %s + %d,y\n", symbol, op->offset);
      else emit(&es_code, "    lda %s,y\n", symbol);
   } else emit_load_direct_byte_operand(ctx, op);
}

static bool compile_split_address(Context *ctx, ASTNode *assignment, ASTNode *x_addend) {
   ASTNode *cast, *sum, *pair, *low_expr, *shift, *high_expr;
   const ASTNode *cast_type;
   const ASTNode *cast_decl;
   DirectByteOperand low, high, addend, bias;
   LValueRef dst;
   ContextEntry entry;
   long long bits;
   char symbol[256];
   bool pointer_store;
   if (!ctx || !ctx->register_x_active || !assignment ||
       strcmp(assignment->name, "assign_expr") || assignment->count != 3 ||
       !assignment->children[0]->strval || strcmp(assignment->children[0]->strval, ":="))
      return false;
   cast = (ASTNode *)unwrap_expr_node(assignment->children[2]);
   if (!cast) return false;
   pointer_store = !strcmp(cast->name, "cast") && cast->count == 2;
   cast_type = pointer_store ? cast_expr_target_type(cast) : NULL;
   cast_decl = pointer_store ? cast_expr_target_declarator(cast) : NULL;
   if (!resolve_ref_argument_lvalue(ctx, assignment->children[1], &dst) ||
       dst.size != 2 || declarator_array_count(dst.declarator) ||
       dst.is_absolute_ref || dst.is_ref || dst.is_swapram || dst.is_bitfield ||
       dst.indirect || dst.needs_runtime_address || dst.offset < 0 || dst.offset == INT_MAX)
      return false;
   if (pointer_store) {
      if (!cast_type || declarator_pointer_depth(cast_decl) != 1 ||
       declarator_array_count(cast_decl) ||
       declarator_first_element_size(cast_type, cast_decl) != 1 ||
       expr_pointer_access(cast, ctx) != POINTER_ACCESS_READWRITE ||
       declarator_pointer_depth(dst.declarator) != 1 ||
       !pointer_types_compatible(dst.type, dst.declarator, cast_type, cast_decl) ||
       dst.pointer_access != POINTER_ACCESS_READWRITE) return false;
      sum = (ASTNode *)unwrap_expr_node(cast->children[1]);
      if (!sum || strcmp(sum->name, "+") || sum->count != 2) return false;
      pair = (ASTNode *)unwrap_expr_node(sum->children[0]);
   }
   else {
      if (declarator_pointer_depth(dst.declarator) ||
          !type_is_unsigned_integer(dst.type) || type_is_bcd_integer(dst.type)) return false;
      sum = NULL;
      pair = cast;
   }
   if (!pair || pair->count != 2 || (strcmp(pair->name, "+") && strcmp(pair->name, "|")))
      return false;
   low_expr = split_address_word_cast(pair->children[0]);
   shift = (ASTNode *)unwrap_expr_node(pair->children[1]);
   if (!low_expr || !shift || strcmp(shift->name, "<<") || shift->count != 2 ||
       !expr_is_integer_constant_expr(shift->children[1], &bits) || bits != 8 ||
       type_is_bcd_integer(expr_value_type(shift->children[1], ctx)) ||
       !(high_expr = split_address_word_cast(shift->children[0])) ||
       !classify_direct_u8_indexed_x_operand(ctx, low_expr, &low) ||
       !classify_direct_u8_indexed_x_operand(ctx, high_expr, &high) ||
       !low.lv.object_is_const || !high.lv.object_is_const ||
       !low.lv.name || !high.lv.name || !dst.name ||
       !strcmp(dst.name, low.lv.name) || !strcmp(dst.name, high.lv.name)) return false;
   if (pointer_store &&
       (!classify_direct_u8_value_operand(ctx, sum->children[1], &addend) ||
       !direct_byte_operand_is_plain_uint8(&addend) || addend.indexed_x || addend.register_x ||
       (!addend.immediate && !addend.direct_memory && !addend.local_scratch) ||
       addend.lv.is_absolute_ref || addend.lv.is_ref || addend.lv.is_swapram ||
        addend.lv.indirect || addend.lv.needs_runtime_address)) return false;
   if (x_addend &&
       (!classify_direct_u8_value_operand(ctx, x_addend, &bias) ||
        !direct_byte_operand_is_plain_uint8(&bias) || bias.indexed_x || bias.register_x ||
        (!bias.immediate && !bias.direct_memory && !bias.local_scratch) ||
        bias.lv.is_ref || bias.lv.is_absolute_ref || bias.lv.is_swapram ||
        bias.lv.is_address_view || bias.lv.indirect || bias.lv.needs_runtime_address)) return false;
   if (dst.is_static || dst.is_zeropage || dst.is_global) {
      entry = (ContextEntry){ .name = dst.name, .type = dst.type,
         .declarator = dst.declarator, .is_static = dst.is_static,
         .is_zeropage = dst.is_zeropage, .is_global = dst.is_global };
      if (!entry_symbol_name(ctx, &entry, symbol, sizeof(symbol))) return false;
   }
   else snprintf(symbol, sizeof(symbol), "%s", compiler_scratch_active_symbol());
   require_lvalue_writable(&dst);
   require_lvalue_readable(&low.lv);
   require_lvalue_readable(&high.lv);
   if (pointer_store && !addend.immediate) require_lvalue_readable(&addend.lv);
   if (x_addend) {
      if (!bias.immediate) require_lvalue_readable(&bias.lv);
      emit(&es_code, "    txa\n    clc\n");
      emit_alu_direct_byte_operand(ctx, "adc", &bias);
      emit(&es_code, "    tay\n");
   }
   emit_lvalue_semantic_use(ctx, &dst, "write");
   if (pointer_store) emit(&es_code, "    clc\n");
   load_split_indexed_byte(ctx, &low, x_addend != NULL);
   if (pointer_store) emit_alu_direct_byte_operand(ctx, "adc", &addend);
   emit_store_a_to_expr_address(symbol, dst.offset);
   load_split_indexed_byte(ctx, &high, x_addend != NULL);
   if (pointer_store) emit(&es_code, "    adc #0\n");
   emit_store_a_to_expr_address(symbol, dst.offset + 1);
   if (ctx->pointer_low_range_name && !strcmp(ctx->pointer_low_range_name, dst.name)) {
      ctx->pointer_low_range_known = false;
      ctx->pointer_low_range_name = NULL;
   }
   return true;
}

bool compile_direct_indexed_split_address(Context *ctx, ASTNode *assignment) {
   return compile_split_address(ctx, assignment, NULL);
}

bool compile_y_split_address(Context *ctx, ASTNode *assignment, ASTNode *x_addend) {
   return compile_split_address(ctx, assignment, x_addend);
}

//! @brief Lower a discarded one-byte increment/decrement without result scratch.
static bool compile_discarded_byte_incdec(Context *ctx, ASTNode *expr) {
   LValueRef lv;
   ContextEntry entry;
   const char *op;
   bool increment;
   char symbol[256];
   bool bcd;

   expr = (ASTNode *) unwrap_expr_node(expr);
   if (!expr || strcmp(expr->name, "lvalue") || expr->count < 3 ||
       !expr->children[2] || expr->children[2]->kind != AST_IDENTIFIER) {
      return false;
   }
   op = expr->children[2]->strval;
   if (!op || (strcmp(op, "pre++") && strcmp(op, "post++") &&
               strcmp(op, "pre--") && strcmp(op, "post--"))) {
      return false;
   }
   increment = !strcmp(op, "pre++") || !strcmp(op, "post++");
   if (compile_direct_u8_array_incdec(ctx, expr, increment)) {
      return true;
   }
   if (!resolve_lvalue(ctx, expr, &lv) || lv.is_swapram || lv.size != 1 || lv.is_bitfield) {
      return false;
   }
   require_lvalue_readable(&lv);
   require_lvalue_writable(&lv);
   emit_lvalue_semantic_use(ctx, &lv, "read");
   emit_lvalue_semantic_use(ctx, &lv, "write");
   bcd = type_is_bcd_integer(lv.type);

   if (lv.is_absolute_ref) {
      if (!lv.read_expr || !lv.write_expr || lv.indirect || lv.needs_runtime_address) {
         return false;
      }
      /* A fixed split-address lvalue is still safe for this one-byte fast path:
         read through its read alias and write the result through its write alias.
         There is no need to materialize a pointer merely because the aliases differ. */
      emit_load_a_from_expr_address(lv.read_expr, lv.offset);
      if (bcd) emit(&es_code, "    sed\n");
      emit(&es_code, increment ? "    clc\n    adc #1\n" : "    sec\n    sbc #1\n");
      if (bcd) emit(&es_code, "    cld\n");
      emit_store_a_to_expr_address(lv.write_expr, lv.offset);
      return true;
   }

   if (!lv.indirect && !lv.needs_runtime_address &&
       (lv.is_static || lv.is_zeropage || lv.is_global)) {
      entry = (ContextEntry){ .name = lv.name, .type = lv.type,
         .declarator = lv.declarator, .is_static = lv.is_static,
         .is_zeropage = lv.is_zeropage, .is_global = lv.is_global,
         .offset = lv.offset, .size = lv.size };
      if (!entry_symbol_name(ctx, &entry, symbol, sizeof(symbol))) {
         return false;
      }
      {
         char expr_buf[256];
         const char *formatted = assembler_address_expr(symbol, expr_buf, sizeof(expr_buf));
         if (!bcd) {
            if (lv.offset == 0)
               emit(&es_code, increment ? "    inc %s\n" : "    dec %s\n", formatted);
            else
               emit(&es_code, increment ? "    inc %s + %d\n" : "    dec %s + %d\n",
                    formatted, lv.offset);
            return true;
         }
         if (lv.offset == 0)
            emit(&es_code, "    lda %s\n", formatted);
         else
            emit(&es_code, "    lda %s + %d\n", formatted, lv.offset);
         if (bcd) emit(&es_code, "    sed\n");
         emit(&es_code, increment ? "    clc\n    adc #1\n" : "    sec\n    sbc #1\n");
         if (bcd) emit(&es_code, "    cld\n");
         if (lv.offset == 0)
            emit(&es_code, "    sta %s\n", formatted);
         else
            emit(&es_code, "    sta %s + %d\n", formatted, lv.offset);
      }
      return true;
   }

   if (!lv.indirect && !lv.needs_runtime_address && !lv.is_static &&
       !lv.is_zeropage && !lv.is_global && lv.offset >= 0) {
      if (!bcd) {
         char expr_buf[256];
         const char *formatted = assembler_address_expr(compiler_scratch_active_symbol(),
                                                        expr_buf, sizeof(expr_buf));
         if (lv.offset == 0)
            emit(&es_code, increment ? "    inc %s\n" : "    dec %s\n", formatted);
         else
            emit(&es_code, increment ? "    inc %s + %d\n" : "    dec %s + %d\n",
                 formatted, lv.offset);
         return true;
      }
      emit_load_a_from_expr_address(compiler_scratch_active_symbol(), lv.offset);
      if (bcd) emit(&es_code, "    sed\n");
      emit(&es_code, increment ? "    clc\n    adc #1\n" : "    sec\n    sbc #1\n");
      if (bcd) emit(&es_code, "    cld\n");
      emit_store_a_to_expr_address(compiler_scratch_active_symbol(), lv.offset);
      return true;
   }

   if (!emit_prepare_lvalue_ptr(ctx, &lv, LVALUE_ACCESS_READ)) {
      return false;
   }
   emit(&es_code, "    ldy #0\n");
   emit(&es_code, "    lda (ptr0),y\n");
   if (bcd) emit(&es_code, "    sed\n");
   emit(&es_code, increment ? "    clc\n    adc #1\n" : "    sec\n    sbc #1\n");
   if (bcd) emit(&es_code, "    cld\n");
   emit(&es_code, "    sta (ptr0),y\n");
   return true;
}

#define DIRECT_BYTE_ASSIGN_CHAIN_MAX 64

//! @brief Return whether one assignment in a direct byte chain preserves A unchanged.
static bool direct_byte_assignment_preserves_a(const LValueRef *dst,
                                               const ASTNode *src_type,
                                               const ASTNode *src_declarator,
                                               ASTNode *rhs) {
   if (!dst || dst->is_swapram || dst->size != 1 || dst->is_bitfield || dst->indirect ||
       dst->needs_runtime_address || declarator_pointer_depth(dst->declarator) > 0) {
      return false;
   }
   if (!(dst->is_absolute_ref || dst->is_static || dst->is_zeropage || dst->is_global)) {
      return false;
   }
   if (dst->is_absolute_ref && (!dst->write_expr || !*dst->write_expr)) {
      return false;
   }
   return bcd_implicit_conversion_allowed(dst->type, dst->declarator,
                                          src_type, src_declarator, rhs);
}

//! @brief Lower a discarded right-associated byte assignment chain through A.
//!
//! Stores run from the innermost target outward, and every accepted conversion
//! is a one-byte representation-preserving conversion.  STA therefore forwards
//! the assigned value for the next target without any compiler scratch or Y
//! traffic.
static bool dra_direct_byte_lvalue(const LValueRef *lv);

//! @brief Store a swapram bank selector directly into a byte destination.
static bool compile_direct_swapram_bank_store(Context *ctx, ASTNode *node) {
   ASTNode *store = (ASTNode *) unwrap_expr_node(node);
   ASTNode *lhs;
   ASTNode *rhs;
   ASTNode *args;
   const char *callee;
   LValueRef dst;
   LValueRef src;

   if (!ctx || !store || strcmp(store->name, "assign_expr") || store->count != 3 ||
       !store->children[0] || !store->children[0]->strval ||
       strcmp(store->children[0]->strval, ":=") ||
       !(lhs = (ASTNode *) unwrap_expr_node(store->children[1])) ||
       !(rhs = (ASTNode *) unwrap_expr_node(store->children[2])) ||
       strcmp(rhs->name, "()") || rhs->count < 2 ||
       !(callee = expr_bare_identifier_name(rhs->children[0])) ||
       strcmp(callee, "swapram_bank")) {
      return false;
   }
   args = rhs->count > 1 ? rhs->children[1] : NULL;
   if (!args || is_empty(args) || args->count != 1 ||
       !expr_bare_identifier_name(args->children[0]) ||
       !resolve_lvalue(ctx, lhs, &dst) || !dra_direct_byte_lvalue(&dst) ||
       !resolve_lvalue(ctx, (ASTNode *) unwrap_expr_node(args->children[0]), &src) ||
       !src.is_swapram) {
      return false;
   }
   require_lvalue_writable(&dst);
   return emit_swapram_bank_selector(ctx, &src) &&
      emit_store_a_to_direct_byte_lvalue(ctx, &dst);
}

static bool compile_discarded_direct_byte_assignment_chain(Context *ctx,
                                                            ASTNode *node) {
   LValueRef targets[DIRECT_BYTE_ASSIGN_CHAIN_MAX];
   ASTNode *assignments[DIRECT_BYTE_ASSIGN_CHAIN_MAX];
   ASTNode *cursor = (ASTNode *) unwrap_expr_node(node);
   ASTNode *rhs;
   LValueRef source;
   InitConstValue constant = {0};
   unsigned char encoded = 0;
   const ASTNode *src_type = NULL;
   const ASTNode *src_declarator = NULL;
   int count = 0;
   bool source_is_lvalue = false;

   while (cursor && !strcmp(cursor->name, "assign_expr") && cursor->count == 3) {
      const char *op = cursor->children[0] ? cursor->children[0]->strval : NULL;
      ASTNode *next_rhs = cursor->children[2];

      if ((op && strcmp(op, ":=")) || initializer_is_list(unwrap_expr_node(next_rhs)) ||
          count >= DIRECT_BYTE_ASSIGN_CHAIN_MAX ||
          !resolve_lvalue(ctx, cursor->children[1], &targets[count])) {
         return false;
      }
      assignments[count++] = cursor;
      cursor = (ASTNode *) unwrap_expr_node(next_rhs);
   }

   if (count < 2 || !cursor) {
      return false;
   }
   rhs = cursor;

   if (eval_constant_initializer_expr(rhs, &constant) && constant.kind == INIT_CONST_INT &&
       integer_value_fits_type(constant.i, targets[count - 1].type) &&
       encode_integer_initializer_value(constant.i, &encoded, 1,
                                        targets[count - 1].type)) {
      src_type = literal_annotation_type(rhs);
      src_declarator = NULL;
   }
   else if (resolve_ref_argument_lvalue(ctx, rhs, &source) && source.size == 1 &&
            !source.is_bitfield && !source.indirect && !source.needs_runtime_address &&
            (source.is_absolute_ref || source.is_static || source.is_zeropage ||
             source.is_global) &&
            (!source.is_absolute_ref || (source.read_expr && *source.read_expr))) {
      source_is_lvalue = true;
      src_type = source.type;
      src_declarator = source.declarator;
   }
   else {
      return false;
   }

   for (int i = count - 1; i >= 0; i--) {
      if (!direct_byte_assignment_preserves_a(&targets[i], src_type, src_declarator,
                                              i == count - 1 ? rhs : assignments[i + 1])) {
         return false;
      }
      src_type = targets[i].type;
      src_declarator = targets[i].declarator;
   }

   if (source_is_lvalue) {
      emit_lvalue_semantic_use(ctx, &source, "read");
      if (!emit_load_direct_byte_lvalue_to_a(ctx, &source)) {
         return false;
      }
   }
   else {
      emit(&es_code, "    lda #$%02x\n", encoded);
   }

   for (int i = count - 1; i >= 0; i--) {
      emit_lvalue_semantic_use(ctx, &targets[i], "write");
      if (!emit_store_a_to_direct_byte_lvalue(ctx, &targets[i])) {
         return false;
      }
   }
   return true;
}

//! @brief Lower a discarded simple assignment chain through one shared scratch value.
static bool compile_discarded_simple_assignment_chain(Context *ctx, ASTNode *node) {
   LValueRef targets[DIRECT_BYTE_ASSIGN_CHAIN_MAX];
   ASTNode *assignments[DIRECT_BYTE_ASSIGN_CHAIN_MAX];
   ASTNode *cursor = (ASTNode *) unwrap_expr_node(node);
   ASTNode *rhs;
   int sizes[DIRECT_BYTE_ASSIGN_CHAIN_MAX];
   int count = 0;
   int max_size = 0;
   int current_size;
   const ASTNode *current_type;
   FlowFixedScratch scratch;
   ContextEntry value;

   while (cursor && !strcmp(cursor->name, "assign_expr") && cursor->count == 3) {
      const char *op = cursor->children[0] ? cursor->children[0]->strval : NULL;
      ASTNode *next_rhs = cursor->children[2];
      int value_size;

      if ((op && strcmp(op, ":=")) || initializer_is_list(unwrap_expr_node(next_rhs)) ||
          count >= DIRECT_BYTE_ASSIGN_CHAIN_MAX ||
          !resolve_lvalue(ctx, cursor->children[1], &targets[count]) ||
          targets[count].is_bitfield) {
         return false;
      }
      if (targets[count].is_absolute_ref &&
          (!targets[count].write_expr || !*targets[count].write_expr)) {
         error_user("[%s:%d.%d] absolute external binding '%s' is read-only",
                    cursor->file ? cursor->file : "<unknown>", cursor->line,
                    cursor->column,
                    targets[count].name ? targets[count].name : "<unnamed>");
      }
      value_size = targets[count].size;
      if (value_size <= 0) {
         value_size = declarator_storage_size(targets[count].type,
                                               targets[count].declarator);
      }
      if (value_size <= 0) {
         value_size = type_size_from_node(targets[count].type);
      }
      if (value_size <= 0) {
         return false;
      }
      sizes[count] = value_size;
      if (value_size > max_size) {
         max_size = value_size;
      }
      assignments[count++] = cursor;
      cursor = (ASTNode *) unwrap_expr_node(next_rhs);
   }

   if (count < 2 || !cursor) {
      return false;
   }
   rhs = cursor;

   for (int i = count - 2; i >= 0; i--) {
      if (!bcd_implicit_conversion_allowed(targets[i].type,
                                           targets[i].declarator,
                                           targets[i + 1].type,
                                           targets[i + 1].declarator,
                                           assignments[i + 1])) {
         error_user("[%s:%d.%d] packed-BCD and binary integer values cannot be mixed implicitly",
                    assignments[i]->file ? assignments[i]->file : "<unknown>",
                    assignments[i]->line, assignments[i]->column);
      }
   }

   flow_fixed_scratch_prepare(ctx, max_size, &scratch);
   flow_fixed_scratch_activate(ctx, &scratch);
   value = (ContextEntry){ .name = "$assign_chain", .type = targets[count - 1].type,
                           .declarator = targets[count - 1].declarator,
                           .is_static = false, .is_zeropage = false,
                           .is_global = false, .target_typed = true,
                           .offset = 0, .size = sizes[count - 1] };
   if (!compile_expr_to_slot(rhs, ctx, &value)) {
      flow_fixed_scratch_abort(ctx, &scratch);
      return false;
   }
   flow_fixed_scratch_deactivate(ctx, &scratch);

   current_size = sizes[count - 1];
   current_type = targets[count - 1].type;
   for (int i = count - 1; i >= 0; i--) {
      if (i != count - 1) {
         flow_fixed_scratch_activate(ctx, &scratch);
         emit_copy_scratch_to_scratch_convert(0, sizes[i], targets[i].type,
                                              0, current_size, current_type);
         flow_fixed_scratch_deactivate(ctx, &scratch);
         current_size = sizes[i];
         current_type = targets[i].type;
      }
      emit_lvalue_semantic_use(ctx, &targets[i], "write");
      if (!emit_fixed_assignment_value_to_lvalue(ctx, &targets[i], scratch.symbol,
                                                 current_size)) {
         flow_fixed_scratch_finish(&scratch);
         return false;
      }
   }

   flow_fixed_scratch_finish(&scratch);
   return true;
}

//! @brief Return whether an lvalue can be named by one exact 6502 byte load/store.
static bool dra_direct_byte_lvalue(const LValueRef *lv) {
   if (!lv || lv->size != 1 || lv->is_bitfield || lv->is_swapram ||
       lv->indirect || lv->needs_runtime_address) {
      return false;
   }
   if (lv->is_ref && !lv->is_absolute_ref) {
      return false;
   }
   return lv->is_absolute_ref || lv->is_static || lv->is_zeropage || lv->is_global;
}

//! @brief Bracket one explicit DRA instruction so peephole tracks but never rewrites it.
static void emit_dra_begin(void) {
   emit(&es_code, "%s\n", EMIT_DRA_BEGIN_MARKER);
}

static void emit_dra_end(void) {
   emit(&es_code, "%s\n", EMIT_DRA_END_MARKER);
}

//! @brief Find the X/Y register used by an indexed array lvalue, if any.
static const char *dra_index_register(const ASTNode *node) {
   if (!node) return NULL;
   if (!strcmp(node->name, "[") && node->count == 2) {
      const ASTNode *index = (const ASTNode *) unwrap_expr_node(node->children[1]);
      if (index && index->kind == AST_DRA && index->strval) return index->strval;
   }
   for (int i = 0; i < node->count; ++i) {
      const char *found = dra_index_register(node->children[i]);
      if (found) return found;
   }
   return NULL;
}

//! @brief Lower DRA2/DRA3 direct register loads exactly to LDA/LDX/LDY.
static bool compile_dra_register_load(ASTNode *node, Context *ctx) {
   ASTNode *src;
   const char *reg;
   const char *mnemonic;
   long long value;
   LValueRef lv;
   bool emitted = false;

   if (!node || strcmp(node->name, "dra_assign") || node->count != 2 ||
       !node->children[0] || node->children[0]->kind != AST_DRA ||
       !(reg = node->children[0]->strval) ||
       (strcmp(reg, "$A") && strcmp(reg, "$X") && strcmp(reg, "$Y"))) {
      return false;
   }
   mnemonic = !strcmp(reg, "$A") ? "lda" : (!strcmp(reg, "$X") ? "ldx" : "ldy");

   src = (ASTNode *) unwrap_expr_node(node->children[1]);
   if (src && src->kind == AST_INTEGER) {
      if (!expr_is_integer_constant_expr(src, &value) || value < 0 || value > 0xff) {
         error_user("[%s:%d.%d] %s immediate Direct Register Access load requires a byte value in 0..255",
                    src->file, src->line, src->column, reg);
      }
      emit_dra_begin();
      emit(&es_code, "    %s #$%02llx\n", mnemonic, value & 0xff);
      emit_dra_end();
      return true;
   }

   if (!strcmp(reg, "$A") && src && !strcmp(src->name, "&") && src->count == 2) {
      ASTNode *left = (ASTNode *) unwrap_expr_node(src->children[0]);
      ASTNode *right = (ASTNode *) unwrap_expr_node(src->children[1]);
      InitConstValue immediate = {0};
      if (resolve_ref_argument_lvalue(ctx, left, &lv) && dra_direct_byte_lvalue(&lv) &&
          eval_constant_initializer_expr(right, &immediate) &&
          immediate.kind == INIT_CONST_INT && immediate.i >= 0 && immediate.i <= 0xff) {
         require_lvalue_readable(&lv);
         emit_lvalue_semantic_use(ctx, &lv, "read");
         emit_dra_begin();
         if (!emit_load_direct_byte_lvalue_to_a(ctx, &lv)) {
            error_user("internal error: validated DRA $A mask load could not be emitted directly");
         }
         emit(&es_code, "    and #$%02llx\n", immediate.i & 0xff);
         emit_dra_end();
         return true;
      }
   }

   if ((!strcmp(reg, "$X") || !strcmp(reg, "$Y")) && src && src->count == 2) {
      ASTNode *left = (ASTNode *) unwrap_expr_node(src->children[0]);
      ASTNode *right = (ASTNode *) unwrap_expr_node(src->children[1]);
      long long one;
      if (left && left->kind == AST_DRA && left->strval && !strcmp(left->strval, reg) &&
          expr_is_integer_constant_expr(right, &one) && one == 1 &&
          (!strcmp(src->name, "+") || !strcmp(src->name, "-"))) {
         bool add = !strcmp(src->name, "+");
         const char *mnemonic = !strcmp(reg, "$X") ? (add ? "inx" : "dex") : (add ? "iny" : "dey");
         emit_dra_begin();
         emit(&es_code, "    %s\n", mnemonic);
         emit_dra_end();
         return true;
      }
   }

   if (!strcmp(reg, "$A") && src && src->count == 2) {
      ASTNode *left = (ASTNode *) unwrap_expr_node(src->children[0]);
      ASTNode *right = (ASTNode *) unwrap_expr_node(src->children[1]);
      const char *op = src->name;
      if (left && left->kind == AST_DRA && left->strval && !strcmp(left->strval, "$A")) {
         if ((!strcmp(op, ">>") || !strcmp(op, "<<")) &&
             expr_is_integer_constant_expr(right, &value) && value >= 1 && value <= 7) {
            bool left_shift = !strcmp(op, "<<");
            emit_dra_begin();
            for (int i = 0; i < value; ++i) emit(&es_code, left_shift ? "    asl\n" : "    lsr\n");
            emit_dra_end();
            return true;
         }
         if ((!strcmp(op, "&") || !strcmp(op, "|") || !strcmp(op, "^") ||
              !strcmp(op, "+") || !strcmp(op, "-"))) {
            DirectByteOperand operand = {0};
            const char *mnemonic = !strcmp(op, "&") ? "and" : !strcmp(op, "|") ? "ora" :
               !strcmp(op, "^") ? "eor" : !strcmp(op, "+") ? "adc" : "sbc";
            bool immediate = expr_is_integer_constant_expr(right, &value) && value >= 0 && value <= 0xff;
            if (!immediate) {
               operand = classify_direct_byte_operand(ctx, right, false);
               if (!direct_byte_operand_is_plain_uint8(&operand) || !operand.direct_memory) return false;
            }
            emit_dra_begin();
            if (!strcmp(op, "+")) emit(&es_code, "    clc\n");
            else if (!strcmp(op, "-")) emit(&es_code, "    sec\n");
            if (immediate) emit(&es_code, "    %s #$%02llx\n", mnemonic, value & 0xff);
            else {
               char buffer[256];
               emit_lvalue_semantic_use(ctx, &operand.lv, "read");
               emit_fixed_address_op(mnemonic, assembler_address_expr(operand.expr, buffer, sizeof(buffer)), operand.offset);
            }
            emit_dra_end();
            return true;
         }
      }
   }

   if (!resolve_ref_argument_lvalue(ctx, src, &lv)) {
      error_user("[%s:%d.%d] %s direct load requires a directly addressable one-byte non-bitfield object or absolute ref",
                 node->file, node->line, node->column, reg);
   }
   if (!strcmp(reg, "$A") && lv.needs_runtime_address && !lv.indirect &&
       !lv.pointer_expr && lv.deref_depth == 0 && lv.size == 1) {
      ContextEntry entry = { .name = lv.name, .type = lv.type, .declarator = lv.declarator,
         .is_static = lv.is_static, .is_zeropage = lv.is_zeropage, .is_global = lv.is_global };
      char symbol[256];
      if (!entry_symbol_name(ctx, &entry, symbol, sizeof(symbol))) {
         error_user("internal error: X-indexed DRA load lost its array symbol");
      }
      require_lvalue_readable(&lv);
      emit_lvalue_semantic_use(ctx, &lv, "read");
      const char *index = dra_index_register(src);
      if (!index || (strcmp(index, "$X") && strcmp(index, "$Y"))) {
         error_user("internal error: X/Y-indexed DRA load lost its index register");
      }
      char suffix = index[1] == 'Y' ? 'y' : 'x';
      emit_dra_begin();
      if (lv.offset) emit(&es_code, "    lda %s + %d,%c\n", symbol, lv.offset, suffix);
      else emit(&es_code, "    lda %s,%c\n", symbol, suffix);
      emit_dra_end();
      return true;
   }
   if (!dra_direct_byte_lvalue(&lv)) {
      error_user("[%s:%d.%d] %s direct load requires a directly addressable one-byte non-bitfield object or absolute ref",
                 node->file, node->line, node->column, reg);
   }
   if (lv.is_absolute_ref && (!lv.read_expr || !*lv.read_expr)) {
      error_user("[%s:%d.%d] absolute external binding '%s' is write-only",
                 node->file, node->line, node->column,
                 lv.name ? lv.name : "<unnamed>");
   }

   require_lvalue_readable(&lv);
   emit_lvalue_semantic_use(ctx, &lv, "read");
   emit_dra_begin();
   if (!strcmp(reg, "$A")) emitted = emit_load_direct_byte_lvalue_to_a(ctx, &lv);
   else if (!strcmp(reg, "$X")) emitted = emit_load_direct_byte_lvalue_to_x(ctx, &lv);
   else emitted = emit_load_direct_byte_lvalue_to_y(ctx, &lv);
   if (!emitted) {
      error_user("internal error: validated DRA %s load could not be emitted directly", reg);
   }
   emit_dra_end();
   return true;
}

//! @brief Emit one exact direct-register store to a validated direct-byte lvalue.
static bool emit_dra_register_store_lvalue(Context *ctx, const LValueRef *lv,
                                            const char *reg) {
   bool emitted;

   if (!ctx || !lv || !reg) return false;
   emit_lvalue_semantic_use(ctx, lv, "write");
   emit_dra_begin();
   if (!strcmp(reg, "$A")) emitted = emit_store_a_to_direct_byte_lvalue(ctx, lv);
   else if (!strcmp(reg, "$X")) emitted = emit_store_x_to_direct_byte_lvalue(ctx, lv);
   else if (!strcmp(reg, "$Y")) emitted = emit_store_y_to_direct_byte_lvalue(ctx, lv);
   else emitted = false;
   emit_dra_end();
   return emitted;
}

//! @brief Lower a discarded right-associated assignment chain from physical A/X/Y.
//!
//! The terminal DRA source is observed once, with no materialization. Stores run
//! from the innermost target outward, exactly matching ordinary assignment-chain
//! order while each native STA/STX/STY preserves its source register.
static bool compile_dra_register_store_chain(ASTNode *node, Context *ctx) {
   LValueRef targets[DIRECT_BYTE_ASSIGN_CHAIN_MAX];
   ASTNode *sites[DIRECT_BYTE_ASSIGN_CHAIN_MAX];
   ASTNode *cursor = (ASTNode *) unwrap_expr_node(node);
   const char *reg;
   int count = 0;

   while (cursor && !strcmp(cursor->name, "assign_expr") && cursor->count == 3) {
      const char *op = cursor->children[0] ? cursor->children[0]->strval : NULL;
      ASTNode *next_rhs = cursor->children[2];

      if (!op || strcmp(op, ":=") || initializer_is_list(unwrap_expr_node(next_rhs)) ||
          count >= DIRECT_BYTE_ASSIGN_CHAIN_MAX ||
          !resolve_lvalue(ctx, cursor->children[1], &targets[count])) {
         return false;
      }
      sites[count] = cursor;
      count++;
      cursor = (ASTNode *) unwrap_expr_node(next_rhs);
   }

   if (count < 2 || !cursor || cursor->kind != AST_DRA || !(reg = cursor->strval) ||
       (strcmp(reg, "$A") && strcmp(reg, "$X") && strcmp(reg, "$Y"))) {
      return false;
   }

   for (int i = 0; i < count; i++) {
      if (!dra_direct_byte_lvalue(&targets[i])) {
         error_user("[%s:%d.%d] direct store chain from %s requires directly addressable one-byte non-bitfield targets",
                    sites[i]->file, sites[i]->line, sites[i]->column, reg);
      }
      if (targets[i].is_absolute_ref &&
          (!targets[i].write_expr || !*targets[i].write_expr)) {
         error_user("[%s:%d.%d] absolute external binding '%s' is read-only",
                    sites[i]->file, sites[i]->line, sites[i]->column,
                    targets[i].name ? targets[i].name : "<unnamed>");
      }
   }

   for (int i = count - 1; i >= 0; i--) {
      require_lvalue_writable(&targets[i]);
      if (!emit_dra_register_store_lvalue(ctx, &targets[i], reg)) {
         error_user("internal error: validated DRA %s store chain could not be emitted directly",
                    reg);
      }
   }
   return true;
}

//! @brief Lower DRA2/DRA3 direct register stores exactly to STA/STX/STY.
static bool compile_dra_register_store(ASTNode *node, Context *ctx) {
   const char *op;
   const char *reg;
   ASTNode *src;
   LValueRef lv;
   bool emitted = false;

   if (!node || strcmp(node->name, "assign_expr") || node->count != 3) {
      return false;
   }
   op = node->children[0] ? node->children[0]->strval : NULL;
   src = (ASTNode *) unwrap_expr_node(node->children[2]);
   if (!op || strcmp(op, ":=") || !src || src->kind != AST_DRA ||
       !(reg = src->strval) ||
       (strcmp(reg, "$A") && strcmp(reg, "$X") && strcmp(reg, "$Y"))) {
      return false;
   }

   if (!resolve_lvalue(ctx, node->children[1], &lv) || !dra_direct_byte_lvalue(&lv)) {
      error_user("[%s:%d.%d] direct store from %s requires a directly addressable one-byte non-bitfield object or absolute ref",
                 node->file, node->line, node->column, reg);
   }
   if (lv.is_absolute_ref && (!lv.write_expr || !*lv.write_expr)) {
      error_user("[%s:%d.%d] absolute external binding '%s' is read-only",
                 node->file, node->line, node->column,
                 lv.name ? lv.name : "<unnamed>");
   }

   require_lvalue_writable(&lv);
   emitted = emit_dra_register_store_lvalue(ctx, &lv, reg);
   if (!emitted) {
      error_user("internal error: validated DRA %s store could not be emitted directly", reg);
   }
   return true;
}

//! @brief Lower DRA4 register transfers that map to one native 6502 opcode.
static bool compile_dra_transfer(ASTNode *node) {
   ASTNode *src;
   const char *dst_name;
   const char *src_name;
   const char *mnemonic = NULL;

   if (!node || strcmp(node->name, "dra_assign") || node->count != 2 ||
       !node->children[0] || node->children[0]->kind != AST_DRA ||
       !(dst_name = node->children[0]->strval)) {
      return false;
   }
   src = (ASTNode *) unwrap_expr_node(node->children[1]);
   if (!src || src->kind != AST_DRA || !(src_name = src->strval)) return false;

   if (!strcmp(dst_name, "$X") && !strcmp(src_name, "$A")) mnemonic = "tax";
   else if (!strcmp(dst_name, "$Y") && !strcmp(src_name, "$A")) mnemonic = "tay";
   else if (!strcmp(dst_name, "$A") && !strcmp(src_name, "$X")) mnemonic = "txa";
   else if (!strcmp(dst_name, "$A") && !strcmp(src_name, "$Y")) mnemonic = "tya";
   else if (!strcmp(dst_name, "$X") && !strcmp(src_name, "$S")) mnemonic = "tsx";
   else if (!strcmp(dst_name, "$S") && !strcmp(src_name, "$X")) mnemonic = "txs";
   else return false;

   emit_dra_begin();
   emit(&es_code, "    %s\n", mnemonic);
   emit_dra_end();
   return true;
}

//! @brief Lower DRA6 constant flag writes to their one exact status opcode.
static bool compile_dra_flag_write(ASTNode *node) {
   ASTNode *src;
   const char *dst_name;
   const char *mnemonic = NULL;
   long long value;

   if (!node || strcmp(node->name, "dra_assign") || node->count != 2 ||
       !node->children[0] || node->children[0]->kind != AST_DRA ||
       !(dst_name = node->children[0]->strval)) {
      return false;
   }
   src = (ASTNode *) unwrap_expr_node(node->children[1]);
   if (!expr_is_integer_constant_expr(src, &value)) return false;

   if (!strcmp(dst_name, "$C")) mnemonic = value ? "sec" : "clc";
   else if (!strcmp(dst_name, "$I")) mnemonic = value ? "sei" : "cli";
   else if (!strcmp(dst_name, "$D")) mnemonic = value ? "sed" : "cld";
   else if (!strcmp(dst_name, "$V") && value == 0) mnemonic = "clv";
   else return false;

   emit_dra_begin();
   emit(&es_code, "    %s\n", mnemonic);
   emit_dra_end();
   return true;
}

//! @brief Lower expr from AST/semantic state into generated assembly or linker-visible metadata.
void compile_expr(ASTNode *node, Context *ctx) {
   if (!node || is_empty(node)) {
      return;
   }

   node = (ASTNode *) unwrap_expr_node(node);

   if (expr_is_plain_void_cast(node)) {
      if (node->count > 1) {
         compile_expr(node->children[1], ctx);
      }
      return;
   }

   if (!strcmp(node->name, "()")) {
      if (!compile_call_expr_to_slot(node, ctx, NULL)) {
         error_user("[%s:%d.%d] invalid call expression", node->file, node->line, node->column);
      }
      return;
   }

   if (!strcmp(node->name, "dra_assign")) {
      if (!compile_dra_flag_write(node) && !compile_dra_transfer(node) &&
          !compile_dra_register_load(node, ctx)) {
         error_user("[%s:%d.%d] unsupported Direct Register Access lowering",
                    node->file, node->line, node->column);
      }
      return;
   }

   if (compile_dra_register_store(node, ctx)) {
      return;
   }

   if (compile_dra_register_store_chain(node, ctx)) {
      return;
   }

   if (!node || strcmp(node->name, "assign_expr") || node->count != 3) {
      if (compile_discarded_byte_pointer_increment(ctx, node)) {
         return;
      }
      if (compile_discarded_byte_incdec(ctx, node)) {
         return;
      }
      const ASTNode *type = expr_value_type(node, ctx);
      int size = expr_value_size(node, ctx);
      char scratch_sym[96];
      CompilerScratchLease scratch;
      if (size <= 0) {
         size = 1;
      }
      if (!compile_expr_to_fixed_scratch(node, ctx, type, NULL, size,
                                         false, POINTER_ACCESS_READWRITE, scratch_sym,
                                         sizeof(scratch_sym), NULL, &scratch)) {
         error_user("[%s:%d.%d] invalid expression", node->file, node->line, node->column);
         return;
      }
      compiler_scratch_release(&scratch);
      return;
   }

   if (compile_direct_swapram_bank_store(ctx, node)) {
      return;
   }
   if (compile_mapped_u8_store(ctx, node, -1, true) || compile_mapped_u8_load(ctx, node, -1, true)) return;
   if (compile_discarded_direct_byte_assignment_chain(ctx, node)) {
      return;
   }
   if (compile_discarded_simple_assignment_chain(ctx, node)) {
      return;
   }
   if (compile_direct_indexed_split_address(ctx, node)) {
      return;
   }

   LValueRef lv;
   if (!resolve_lvalue(ctx, node->children[1], &lv)) {
      error_unresolved_assignment_target(ctx, node->children[1], node);
      return;
   }
   compile_assignment_lvalue(node, ctx, lv, NULL);
}

static void compile_generic_compound_assignment(ASTNode *node, Context *ctx,
                                                LValueRef lv, ContextEntry *dst,
                                                const char *op, ASTNode *rhs, ContextEntry *result);

//! @brief Lower assignment using a resolved, optionally snapshotted target.
void compile_assignment_lvalue(ASTNode *node, Context *ctx, LValueRef lv, ContextEntry *result) {
   ContextEntry dst_store;
   ContextEntry *dst;
   const char *op = node->children[0] ? node->children[0]->strval : NULL;
   ASTNode *rhs = node->children[2];
   ASTNode *urhs = (ASTNode *) unwrap_expr_node(rhs);
   dst_store = (ContextEntry){ .name = lv.name, .type = lv.type, .declarator = lv.declarator, .is_static = lv.is_static, .is_zeropage = lv.is_zeropage, .is_global = lv.is_global, .is_ref = lv.is_ref, .is_absolute_ref = lv.is_absolute_ref, .read_expr = lv.read_expr, .write_expr = lv.write_expr, .target_typed = true,
      .pointer_access = lv.pointer_access, .offset = lv.offset, .size = lv.size };
   dst = &dst_store;

   if (!op || !strcmp(op, ":=")) {
      emit_lvalue_semantic_use(ctx, &lv, "write");
   }
   else {
      emit_lvalue_semantic_use(ctx, &lv, "read");
      emit_lvalue_semantic_use(ctx, &lv, "write");
   }

   if (lv.is_absolute_ref && (!op || !strcmp(op, ":="))) {
      if (!entry_has_write_address(dst)) {
         error_user("[%s:%d.%d] absolute external binding '%s' is read-only", node->file, node->line, node->column, lv.name ? lv.name : "<unnamed>");
      }
   }
   else if (lv.is_absolute_ref) {
      if (!entry_has_read_address(dst)) {
         error_user("[%s:%d.%d] absolute external binding '%s' is write-only", node->file, node->line, node->column, lv.name ? lv.name : "<unnamed>");
      }
      if (!entry_has_write_address(dst)) {
         error_user("[%s:%d.%d] absolute external binding '%s' is read-only", node->file, node->line, node->column, lv.name ? lv.name : "<unnamed>");
      }
   }

   require_lvalue_writable(&lv);
   if (op && strcmp(op, ":=")) {
      require_lvalue_readable(&lv);
   }

   if ((!op || !strcmp(op, ":=")) && dst->declarator &&
       declarator_pointer_depth(dst->declarator) > 0 &&
       !integer_literal_is_zero_expr(rhs)) {
      const ASTNode *src_type = NULL;
      const ASTNode *src_decl = NULL;
      expr_match_signature(rhs, ctx, &src_type, &src_decl);
      if (src_type && src_decl && declarator_pointer_depth(src_decl) > 0) {
         validate_pointer_access_conversion(rhs, dst->pointer_access,
                                            expr_pointer_access(rhs, ctx),
                                            "assignment");
      }
   }

   if (initializer_is_list(urhs)) {
      if (op && strcmp(op, ":=")) {
         error_user("[%s:%d.%d] braced initializer not valid in compound assignment", urhs->file, urhs->line, urhs->column);
         return;
      }
      compile_braced_assignment_to_lvalue(node, ctx, &lv, dst, rhs);
      return;
   }

   {
      const ASTNode *literal_type = literal_annotation_type(rhs);
      bool constant_without_bcd_type = expr_is_integer_constant_expr(rhs, NULL) &&
                                       (!literal_type || !type_is_bcd_integer(literal_type));
      bool bcd_special_compound = false;
      const ASTNode *rhs_type = NULL;
      const ASTNode *rhs_decl = NULL;

      if (op && type_is_bcd_integer(dst->type) &&
          (!strcmp(op, "*=") || !strcmp(op, "/=") || !strcmp(op, "%="))) {
         bool copy_value;
         long long multiplier;
         bool cheap_multiplier =
            !strcmp(op, "*=") &&
            bcd_cheap_multiplier_constant_expr(rhs, NULL, NULL, NULL) &&
            expr_is_integer_constant_expr(rhs, &multiplier) &&
            integer_value_fits_type(multiplier, dst->type);

         bcd_special_compound =
            classify_trivial_integer_compound(op, dst->type, dst->declarator,
                                              rhs, &copy_value) ||
            bcd_power_of_ten_constant_expr(rhs, NULL) ||
            (!strcmp(op, "%=") && bcd_small_remainder_constant_expr(rhs, NULL)) ||
            cheap_multiplier;
      }

      if (type_is_bcd_integer(dst->type) || !constant_without_bcd_type) {
         rhs_type = expr_value_type(rhs, ctx);
         rhs_decl = expr_value_declarator(rhs, ctx);
      }

      if (type_is_bcd_integer(dst->type) && lv.is_bitfield) {
         error_user("[%s:%d.%d] packed-BCD bitfields are not supported",
                    node->file, node->line, node->column);
      }
      if (!bcd_special_compound &&
          (type_is_bcd_integer(dst->type) || rhs_type) &&
          !bcd_implicit_conversion_allowed(dst->type, dst->declarator,
                                           rhs_type, rhs_decl, rhs)) {
         error_user("[%s:%d.%d] packed-BCD and binary integer values cannot be mixed implicitly",
                    node->file, node->line, node->column);
      }
      if (op && strcmp(op, ":=") &&
          (type_is_bcd_integer(dst->type) || type_is_bcd_integer(rhs_type)) &&
          strcmp(op, "+=") && strcmp(op, "-=") && !bcd_special_compound) {
         error_user("[%s:%d.%d] compound operator '%s' is not supported for packed-BCD values",
                    node->file, node->line, node->column, op);
      }
   }

   if (!op || !strcmp(op, ":=")) {
      if (lv.size == 1 && !type_is_signed_integer(lv.type) &&
          !type_is_bcd_integer(lv.type) && !lv.is_bitfield && !lv.is_swapram &&
          !lv.indirect && !lv.needs_runtime_address &&
          declarator_pointer_depth(lv.declarator) == 0 &&
          (lv.is_static || lv.is_global || lv.is_zeropage ||
           (lv.is_absolute_ref && lv.write_expr && *lv.write_expr)) &&
          expr_is_ternary_node(rhs) && direct_u8_expr_supported(ctx, rhs)) {
         require_lvalue_writable(&lv);
         if (!compile_direct_u8_expr_to_a(ctx, rhs)) {
            error_user("unable to lower byte ternary expression");
            return;
         }
         emit_lvalue_semantic_use(ctx, &lv, "write");
         if (emit_store_a_to_direct_byte_lvalue(ctx, &lv)) return;
         error_user("direct ternary destination could not be stored");
      }
      if (compile_direct_pointer_array_assignment(ctx, node->children[1], rhs)) {
         return;
      }
      if (compile_direct_u16_address_assignment(ctx, node->children[1], rhs)) {
         return;
      }
      /* A runtime-indexed direct byte array must reach the compact indexed
         assignment path before scalar-constant lowering.  The latter can write
         any lvalue through ptr0, but doing that for `array[index] := constant`
         turns a two-instruction 6502 store into generic pointer arithmetic.
         Constant subscripts still keep the older direct-address path below. */
      {
         ASTNode *direct_index = direct_single_subscript_expr(node->children[1]);
         long long direct_index_value = 0;
         bool constant_index = direct_index &&
            expr_is_integer_constant_expr_in_scope(direct_index, ctx, &direct_index_value);
         if (direct_index && !constant_index &&
             compile_direct_u8_array_assignment(ctx, node->children[1], rhs)) {
            return;
         }
      }
      if (compile_direct_scalar_constant_assignment(ctx, &lv, rhs)) {
         return;
      }
      if (compile_direct_pointer_integer_assignment(ctx, &lv, rhs)) {
         return;
      }
      if (compile_direct_u8_copy_constant_assignment(ctx, node->children[1], rhs)) {
         return;
      }
      if (compile_direct_u8_not_assignment(ctx, node->children[1], rhs)) {
         return;
      }
      if (compile_direct_u8_array_assignment(ctx, node->children[1], rhs)) {
         return;
      }
      if (compile_direct_u8_expression_assignment(ctx, node->children[1], rhs)) {
         return;
      }
      if (compile_direct_byte_lvalue_to_absolute_ref(ctx, &lv, rhs)) {
         return;
      }
      if (!lv.is_swapram && !lv.is_bitfield && !lv.is_absolute_ref && !lv.indirect && !lv.needs_runtime_address && (dst->is_static || dst->is_zeropage || dst->is_global)) {
         char sym[256];
         LValueRef rhs_lv;
         if (!entry_symbol_name(ctx, dst, sym, sizeof(sym))) {
            error_user("[%s:%d.%d] invalid assignment target", node->file, node->line, node->column);
            return;
         }
         if (!assignment_requires_array_decay(ctx, dst, rhs) &&
             !classify_incdec_lvalue_expr(rhs, NULL, NULL) &&
             resolve_ref_argument_lvalue(ctx, rhs, &rhs_lv) && rhs_lv.size == dst->size &&
             !strcmp(type_name_from_node(rhs_lv.type), type_name_from_node(dst->type)) && !rhs_lv.is_bitfield) {
            if (!emit_copy_lvalue_to_symbol(ctx, sym, lv.offset, &rhs_lv, dst->size)) {
               error_user("[%s:%d.%d] invalid assignment value", node->file, node->line, node->column);
            }
            return;
         }
         char scratch_sym[96];
         CompilerScratchLease scratch;
         if (!compile_expr_to_fixed_scratch(rhs, ctx, dst->type, dst->declarator,
                                            dst->size, true, dst->pointer_access,
                                            scratch_sym,
                                            sizeof(scratch_sym), NULL, &scratch)) {
            error_user("[%s:%d.%d] invalid assignment value", node->file, node->line, node->column);
            return;
         }
         emit_copy_symbol_to_symbol_convert_offset(sym, lv.offset, dst->size, dst->type,
                                                   scratch_sym, 0, dst->size, dst->type);
         compiler_scratch_release(&scratch);
         return;
      }
      if (lv.is_swapram) {
         char scratch_sym[96];
         CompilerScratchLease scratch;
         if (!compile_expr_to_fixed_scratch(rhs, ctx, dst->type, dst->declarator,
                                            dst->size, true, dst->pointer_access,
                                            scratch_sym, sizeof(scratch_sym), NULL, &scratch)) {
            error_user("[%s:%d.%d] invalid assignment value", node->file, node->line, node->column);
            return;
         }
         if (!emit_fixed_assignment_value_to_lvalue(ctx, &lv, scratch_sym, dst->size)) {
            compiler_scratch_release(&scratch);
            error_user("[%s:%d.%d] invalid swapram assignment target", node->file, node->line, node->column);
            return;
         }
         compiler_scratch_release(&scratch);
         return;
      }
      if (lv.is_bitfield || lv.indirect || lv.needs_runtime_address || lv.is_absolute_ref) {
         int tmp_size = dst->size > 0 ? dst->size : expr_value_size(rhs, ctx);
         char scratch_sym[96];
         CompilerScratchLease scratch;
         if (tmp_size <= 0) {
            tmp_size = 1;
         }
         if (!compile_expr_to_fixed_scratch(rhs, ctx, dst->type, dst->declarator,
                                            tmp_size, true, dst->pointer_access,
                                            scratch_sym,
                                            sizeof(scratch_sym), NULL, &scratch)) {
            error_user("[%s:%d.%d] invalid assignment value", node->file, node->line, node->column);
            return;
         }
         if (!emit_fixed_assignment_value_to_lvalue(ctx, &lv, scratch_sym, tmp_size)) {
            compiler_scratch_release(&scratch);
            error_user("[%s:%d.%d] invalid assignment target", node->file, node->line, node->column);
            return;
         }
         compiler_scratch_release(&scratch);
      }
      else if (!compile_expr_to_slot(rhs, ctx, dst)) {
         error_user("[%s:%d.%d] invalid assignment value", node->file, node->line, node->column);
      }
      return;
   }

   rhs = (ASTNode *) unwrap_expr_node(rhs);
   if (!rhs) {
      error_user("[%s:%d.%d] invalid assignment value", node->file, node->line, node->column);
      return;
   }

   if (!lv.saved_address_symbol &&
       (compile_direct_bcd_array_compound(ctx, &lv, op, rhs) ||
        compile_direct_u8_array_constant_update(ctx, node->children[1], op, rhs) ||
        compile_direct_u8_array_scalar_update(ctx, node->children[1], op, rhs) ||
        compile_direct_u8_scalar_update(ctx, node->children[1], op, rhs) ||
        compile_direct_u8_constant_update(ctx, node->children[1], op, rhs) ||
        compile_direct_u8_scalar_array_update(ctx, node->children[1], op, rhs) ||
        compile_direct_pointer_u8_update(ctx, node->children[1], op, rhs))) {
      return;
   }

   if (lvalue_needs_update_snapshot(&lv, rhs->kind != AST_INTEGER)) {
      CompilerScratchLease address;
      compiler_scratch_acquire(ctx, get_size("*"), &address);
      if (!emit_save_lvalue_address(ctx, &lv, address.symbol, 0)) {
         compiler_scratch_release(&address);
         error_user("[%s:%d.%d] invalid computed assignment address", node->file, node->line, node->column);
         return;
      }
      compile_generic_compound_assignment(node, ctx, lv, dst, op, rhs, result);
      compiler_scratch_release(&address);
   }
   else {
      compile_generic_compound_assignment(node, ctx, lv, dst, op, rhs, result);
   }
}

//! @brief Return the converted value just stored, without a second memory read.
static void emit_compound_assignment_result(const ContextEntry *result, const char *symbol,
                                            int offset, int size, const ASTNode *type) {
   if (result) {
      emit_copy_symbol_to_symbol_convert_offset(compiler_scratch_active_symbol(), result->offset,
                                                 result->size, result->type, symbol, offset, size, type);
   }
}

//! @brief Apply a compound operator without recomputing a saved lvalue.
static void compile_generic_compound_assignment(ASTNode *node, Context *ctx,
                                                LValueRef lv, ContextEntry *dst,
                                                const char *op, ASTNode *rhs, ContextEntry *result) {
   {
      bool copy_value = false;

      if (classify_trivial_integer_compound(op, dst->type, dst->declarator,
                                              rhs, &copy_value)) {
         int value_size = dst->size;
         int result_offset = value_size;
         FlowFixedScratch scratch;

         if (value_size <= 0) {
            error_user("[%s:%d.%d] invalid compound assignment width",
                       node->file, node->line, node->column);
            return;
         }
         flow_fixed_scratch_prepare(ctx, value_size * 2, &scratch);
         if (!emit_copy_lvalue_to_symbol(ctx, scratch.symbol, 0, &lv, value_size)) {
            flow_fixed_scratch_finish(&scratch);
            error_user("[%s:%d.%d] invalid compound assignment target",
                       node->file, node->line, node->column);
            return;
         }
         flow_fixed_scratch_activate(ctx, &scratch);
         if (copy_value) {
            emit_copy_scratch_to_scratch(result_offset, 0, value_size);
         }
         else {
            unsigned char *zeroes = (unsigned char *) calloc(value_size, 1);
            if (!zeroes) {
               error_unreachable("out of memory");
            }
            emit_store_immediate_to_scratch(result_offset, zeroes, value_size);
            free(zeroes);
         }
         flow_fixed_scratch_deactivate(ctx, &scratch);
         if (!emit_copy_symbol_to_lvalue(ctx, &lv, scratch.symbol,
                                          result_offset, value_size)) {
            flow_fixed_scratch_finish(&scratch);
            error_user("[%s:%d.%d] invalid compound assignment target",
                       node->file, node->line, node->column);
            return;
         }
         emit_compound_assignment_result(result, scratch.symbol, result_offset, value_size, dst->type);
         flow_fixed_scratch_finish(&scratch);
         return;
      }
   }

   if (type_is_bcd_integer(dst->type) &&
       (!strcmp(op, "*=") || !strcmp(op, "/=") || !strcmp(op, "%="))) {
      int decimal_digits;

      if (bcd_power_of_ten_constant_expr(rhs, &decimal_digits)) {
         int value_size = dst->size;
         int result_offset = value_size;
         FlowFixedScratch scratch;

         if (value_size <= 0) {
            error_user("[%s:%d.%d] invalid packed-BCD compound assignment width",
                       node->file, node->line, node->column);
            return;
         }

         flow_fixed_scratch_prepare(ctx, value_size * 2, &scratch);
         if (!emit_copy_lvalue_to_symbol(ctx, scratch.symbol, 0, &lv, value_size)) {
            flow_fixed_scratch_finish(&scratch);
            error_user("[%s:%d.%d] invalid compound assignment target",
                       node->file, node->line, node->column);
            return;
         }
         flow_fixed_scratch_activate(ctx, &scratch);
         emit_bcd_power_of_ten_scratch(op, result_offset, 0, value_size,
                                       decimal_digits);
         flow_fixed_scratch_deactivate(ctx, &scratch);
         if (!emit_copy_symbol_to_lvalue(ctx, &lv, scratch.symbol,
                                          result_offset, value_size)) {
            flow_fixed_scratch_finish(&scratch);
            error_user("[%s:%d.%d] invalid compound assignment target",
                       node->file, node->line, node->column);
            return;
         }
         emit_compound_assignment_result(result, scratch.symbol, result_offset, value_size, dst->type);
         flow_fixed_scratch_finish(&scratch);
         return;
      }
   }


   if (type_is_bcd_integer(dst->type) && !strcmp(op, "%=")) {
      int divisor;

      if (bcd_small_remainder_constant_expr(rhs, &divisor)) {
         int value_size = dst->size;
         int result_offset = value_size;
         FlowFixedScratch scratch;

         flow_fixed_scratch_prepare(ctx, value_size * 2, &scratch);
         if (!emit_copy_lvalue_to_symbol(ctx, scratch.symbol, 0, &lv, value_size)) {
            flow_fixed_scratch_finish(&scratch);
            error_user("[%s:%d.%d] invalid compound assignment target",
                       node->file, node->line, node->column);
            return;
         }
         flow_fixed_scratch_activate(ctx, &scratch);
         emit_bcd_small_remainder_scratch(result_offset, 0, value_size, divisor);
         flow_fixed_scratch_deactivate(ctx, &scratch);
         if (!emit_copy_symbol_to_lvalue(ctx, &lv, scratch.symbol,
                                          result_offset, value_size)) {
            flow_fixed_scratch_finish(&scratch);
            error_user("[%s:%d.%d] invalid compound assignment target",
                       node->file, node->line, node->column);
            return;
         }
         emit_compound_assignment_result(result, scratch.symbol, result_offset, value_size, dst->type);
         flow_fixed_scratch_finish(&scratch);
         return;
      }
   }

   if (type_is_bcd_integer(dst->type) && !strcmp(op, "*=")) {
      int power_a;
      int power_b;
      bool subtract;
      long long multiplier;

      if (bcd_cheap_multiplier_constant_expr(rhs, &power_a, &power_b,
                                             &subtract) &&
          expr_is_integer_constant_expr(rhs, &multiplier) &&
          integer_value_fits_type(multiplier, dst->type)) {
         int value_size = dst->size;
         int term_a_offset = value_size;
         int term_b_offset = value_size * 2;
         FlowFixedScratch scratch;

         flow_fixed_scratch_prepare(ctx, value_size * 3, &scratch);
         if (!emit_copy_lvalue_to_symbol(ctx, scratch.symbol, 0, &lv, value_size)) {
            flow_fixed_scratch_finish(&scratch);
            error_user("[%s:%d.%d] invalid compound assignment target",
                       node->file, node->line, node->column);
            return;
         }
         flow_fixed_scratch_activate(ctx, &scratch);
         emit_bcd_power_of_ten_scratch("*", term_a_offset, 0,
                                       value_size, power_a);
         emit_bcd_power_of_ten_scratch("*", term_b_offset, 0,
                                       value_size, power_b);
         if (subtract) {
            emit_sub_scratch_from_scratch(dst->type, term_a_offset,
                                          term_b_offset, value_size);
         }
         else {
            emit_add_scratch_to_scratch(dst->type, term_a_offset,
                                        term_b_offset, value_size);
         }
         flow_fixed_scratch_deactivate(ctx, &scratch);
         if (!emit_copy_symbol_to_lvalue(ctx, &lv, scratch.symbol,
                                          term_a_offset, value_size)) {
            flow_fixed_scratch_finish(&scratch);
            error_user("[%s:%d.%d] invalid compound assignment target",
                       node->file, node->line, node->column);
            return;
         }
         emit_compound_assignment_result(result, scratch.symbol, term_a_offset, value_size, dst->type);
         flow_fixed_scratch_finish(&scratch);
         return;
      }
   }

   if (!strcmp(op, "+=") || !strcmp(op, "-=") || !strcmp(op, "&=") || !strcmp(op, "|=") ||
       !strcmp(op, "^=") || !strcmp(op, "*=") || !strcmp(op, "/=") || !strcmp(op, "%=") ||
       !strcmp(op, "<<=") || !strcmp(op, ">>=")) {
      char dst_sym[256];
      bool dst_symbol = !lv.is_swapram && !lv.is_bitfield && !lv.indirect && !lv.needs_runtime_address && (dst->is_static || dst->is_zeropage || dst->is_global) && entry_symbol_name(ctx, dst, dst_sym, sizeof(dst_sym));
      bool scaled_pointer_assign = dst->declarator && declarator_pointer_depth(dst->declarator) > 0 && (!strcmp(op, "+=") || !strcmp(op, "-="));
      const ASTNode *rhs_type = expr_value_type(rhs, ctx);
      const ASTNode *work_type = NULL;
      const ASTNode *rhs_slot_type = NULL;
      int work_size = 0;
      int rhs_work_size = 0;
      int tmp_total;
      int lhs_tmp_offset;
      int rhs_tmp_offset;
      int aux_offset;
      int factor_offset = 0;
      int scaled_rhs_offset = 0;
      int rhs_value_offset;
      int store_offset = 0;
      bool need_store_tmp = false;
      int pointer_scale = 1;
      ContextEntry rhs_tmp;
      const char *helper = NULL;
      FlowFixedScratch scratch;

      if (scaled_pointer_assign) {
         work_type = required_typename_node("*");
         rhs_slot_type = work_type;
         work_size = dst->size;
         rhs_work_size = work_size;
         pointer_scale = declarator_first_element_size(dst->type, dst->declarator);
         if (pointer_scale <= 0) {
            pointer_scale = 1;
         }
      }
      else if (!strcmp(op, "<<=") || !strcmp(op, ">>=")) {
         work_type = dst->type ? dst->type : rhs_type;
         rhs_slot_type = expr_is_literal_node(rhs) ? work_type : (rhs_type ? rhs_type : work_type);
         work_size = work_type ? type_size_from_node(work_type) : 0;
         rhs_work_size = rhs_slot_type ? type_size_from_node(rhs_slot_type) : 0;
      }
      else {
         if (dst->type && rhs_type && type_is_promotable_integer(dst->type) && type_is_promotable_integer(rhs_type) &&
             !expr_is_literal_node(rhs) && type_is_signed_integer(dst->type) != type_is_signed_integer(rhs_type)) {
            error_user("[%s:%d.%d] mixed signed/unsigned ordinary integer operator '%c' requires an explicit cast",
                       node->file, node->line, node->column, op ? op[0] : '?');
         }
         work_type = compound_integer_work_type(dst->type, dst->declarator, rhs, ctx, node);
         if (!work_type) {
            work_type = dst->type ? dst->type : rhs_type;
         }
         rhs_slot_type = work_type;
         work_size = work_type ? type_size_from_node(work_type) : 0;
      }

      if (work_size <= 0) {
         work_size = dst->size;
      }
      if (work_size <= 0) {
         work_size = expr_value_size(rhs, ctx);
      }
      if (work_size <= 0) {
         work_size = 1;
      }
      if (!work_type) {
         work_type = dst->type;
      }
      if (!rhs_slot_type) {
         rhs_slot_type = work_type;
      }
      if (rhs_work_size <= 0) {
         rhs_work_size = rhs_slot_type ? type_size_from_node(rhs_slot_type) : 0;
      }
      if (rhs_work_size <= 0) {
         rhs_work_size = expr_value_size(rhs, ctx);
      }
      if (rhs_work_size <= 0) {
         rhs_work_size = work_size;
      }
      if (rhs_work_size <= 0) {
         rhs_work_size = 1;
      }

      if (!strcmp(op, "<<=") || !strcmp(op, ">>=")) {
         diagnose_constant_shift_count(rhs, work_size * 8);
      }

      tmp_total = work_size + rhs_work_size;
      lhs_tmp_offset = 0;
      rhs_tmp_offset = work_size;
      aux_offset = rhs_tmp_offset + rhs_work_size;
      rhs_value_offset = rhs_tmp_offset;

      if (!strcmp(op, "*=")) {
         tmp_total += work_size;
      }
      else if (!strcmp(op, "/=") || !strcmp(op, "%=")) {
         tmp_total += work_size * 2;
      }
      else if (!strcmp(op, "<<=") || !strcmp(op, ">>=")) {
         tmp_total += work_size;
      }

      if (scaled_pointer_assign && pointer_scale != 1) {
         factor_offset = aux_offset;
         scaled_rhs_offset = factor_offset + work_size;
         rhs_value_offset = scaled_rhs_offset;
         tmp_total += work_size * 2;
      }

      need_store_tmp = true;
      store_offset = tmp_total;
      tmp_total += dst->size;

      rhs_tmp = (ContextEntry){ .name = "$rhs_tmp", .type = rhs_slot_type, .declarator = NULL, .is_static = false, .is_zeropage = false, .is_global = false, .target_typed = true, .offset = rhs_tmp_offset, .size = rhs_work_size };

      flow_fixed_scratch_prepare(ctx, tmp_total, &scratch);
      if (dst_symbol) {
         emit_copy_symbol_to_symbol_convert_offset(scratch.symbol, lhs_tmp_offset, work_size, work_type,
                                                   dst_sym, lv.offset, dst->size, dst->type);
      }
      else {
         int lhs_src_size = dst->size < work_size ? dst->size : work_size;
         if (!emit_copy_lvalue_to_symbol(ctx, scratch.symbol, lhs_tmp_offset, &lv, lhs_src_size)) {
            flow_fixed_scratch_finish(&scratch);
            error_user("[%s:%d.%d] invalid compound assignment target", node->file, node->line, node->column);
            return;
         }
      }

      flow_fixed_scratch_activate(ctx, &scratch);
      if (!dst_symbol) {
         int lhs_src_size = dst->size < work_size ? dst->size : work_size;
         emit_copy_scratch_to_scratch_convert(lhs_tmp_offset, work_size, work_type, lhs_tmp_offset, lhs_src_size, dst->type);
      }
      if (!compile_expr_to_slot(rhs, ctx, &rhs_tmp)) {
         flow_fixed_scratch_abort(ctx, &scratch);
         error_user("[%s:%d.%d] invalid assignment value", node->file, node->line, node->column);
         return;
      }

      if (scaled_pointer_assign && pointer_scale != 1) {
         emit_scale_pointer_index(rhs_tmp_offset, factor_offset, scaled_rhs_offset, pointer_scale);
      }

      if (!strcmp(op, "+=")) {
         emit_add_scratch_to_scratch(work_type, lhs_tmp_offset, rhs_value_offset, work_size);
      }
      else if (!strcmp(op, "-=")) {
         emit_sub_scratch_from_scratch(work_type, lhs_tmp_offset, rhs_value_offset, work_size);
      }
      else if (!strcmp(op, "&=")) {
         emit_fixed_bitwise_scratch("and", lhs_tmp_offset, lhs_tmp_offset, rhs_tmp_offset, work_size);
      }
      else if (!strcmp(op, "|=")) {
         emit_fixed_bitwise_scratch("ora", lhs_tmp_offset, lhs_tmp_offset, rhs_tmp_offset, work_size);
      }
      else if (!strcmp(op, "^=")) {
         emit_fixed_bitwise_scratch("eor", lhs_tmp_offset, lhs_tmp_offset, rhs_tmp_offset, work_size);
      }
      else if (!strcmp(op, "*=")) {
         emit_runtime_binary_scratch(int_mul_helper_name(work_type), aux_offset, lhs_tmp_offset, rhs_tmp_offset, work_size);
         emit_copy_scratch_to_scratch(lhs_tmp_offset, int_mul_result_offset(work_type, aux_offset, work_size), work_size);
      }
      else if (!strcmp(op, "/=") || !strcmp(op, "%=")) {
          diagnose_runtime_power_of_two_divisor(node, rhs, op);
          emit_fixed_divide_scratch(work_type, lhs_tmp_offset, rhs_tmp_offset, aux_offset,
                                    work_size, !strcmp(op, "%="), store_offset);
      }
      else if (!strcmp(op, "<<=") || !strcmp(op, ">>=")) {
         helper = int_shift_helper_name(work_type, !strcmp(op, "<<="));
         emit_fixed_shift_scratch(helper, lhs_tmp_offset, aux_offset, rhs_tmp_offset, rhs_slot_type, rhs_work_size, work_size);
         emit_copy_scratch_to_scratch(lhs_tmp_offset, aux_offset, work_size);
      }
      else {
         flow_fixed_scratch_abort(ctx, &scratch);
         error_user("[%s:%d.%d] unsupported compound assignment operator '%s'", node->file, node->line, node->column, op);
         return;
      }

      if (need_store_tmp) {
         emit_copy_scratch_to_scratch_convert(store_offset, dst->size, dst->type, lhs_tmp_offset, work_size, work_type);
      }
      flow_fixed_scratch_deactivate(ctx, &scratch);
      if (dst_symbol) {
         emit_copy_symbol_to_symbol_convert_offset(dst_sym, lv.offset, dst->size, dst->type,
                                                   scratch.symbol, store_offset, dst->size, dst->type);
      }
      else if (!emit_copy_symbol_to_lvalue(ctx, &lv, scratch.symbol, store_offset, dst->size)) {
         flow_fixed_scratch_finish(&scratch);
         error_user("[%s:%d.%d] invalid compound assignment target", node->file, node->line, node->column);
         return;
      }
      emit_compound_assignment_result(result, scratch.symbol, store_offset, dst->size, dst->type);
      flow_fixed_scratch_finish(&scratch);
      return;
   }

   error_user("[%s:%d.%d] unsupported assignment operator '%s'", node->file, node->line, node->column, op ? op : "?");
}
