//! @file compiler/compile_lvalue.h
//! @brief Declares lvalue resolution and storage access for the VCSC compiler.
//! @ingroup compiler

#ifndef _INCLUDE_COMPILE_LVALUE_H_
#define _INCLUDE_COMPILE_LVALUE_H_

#include <stdbool.h>
#include "ast.h"
#include "compile_internal.h"

typedef enum LValueAccessMode {
   LVALUE_ACCESS_READ = 0,
   LVALUE_ACCESS_WRITE,
   LVALUE_ACCESS_ADDRESS,
   LVALUE_ACCESS_READ_ADDRESS,
   LVALUE_ACCESS_WRITE_ADDRESS,
   LVALUE_ACCESS_REF
} LValueAccessMode;

bool find_aggregate_member_info(const ASTNode *type, const char *member, AggregateMemberInfo *out);
void emit_load_ptr_from_scratch(int ptrno, int src_offset);
void emit_store_ptr_to_scratch(int dst_offset, int ptrno, int size);
bool lvalue_needs_update_snapshot(const LValueRef *lv, bool rhs_may_change_address);
bool emit_save_lvalue_address(Context *ctx, LValueRef *lv, const char *symbol, int offset);
bool validate_ref_argument_binding(ASTNode *expr, Context *ctx,
                                   PointerAccessQualifier formal_access,
                                   const char *parameter_name, bool allow_split,
                                   LValueRef *out);
bool compile_ref_argument_to_slot(ASTNode *expr, Context *ctx, int dst_offset, int dst_size,
                                  PointerAccessQualifier formal_access,
                                  const char *parameter_name);
void emit_lvalue_semantic_use(Context *ctx, const LValueRef *lv, const char *kind);
bool emit_prepare_lvalue_ptr(Context *ctx, const LValueRef *lv, LValueAccessMode mode);
void require_lvalue_readable(const LValueRef *lv);
void require_lvalue_writable(const LValueRef *lv);
bool emit_load_direct_byte_lvalue_to_a(Context *ctx, const LValueRef *src);
bool emit_store_a_to_direct_byte_lvalue(Context *ctx, const LValueRef *dst);
bool emit_load_direct_byte_lvalue_to_x(Context *ctx, const LValueRef *src);
bool emit_load_direct_byte_lvalue_to_y(Context *ctx, const LValueRef *src);
bool emit_store_x_to_direct_byte_lvalue(Context *ctx, const LValueRef *dst);
bool emit_store_y_to_direct_byte_lvalue(Context *ctx, const LValueRef *dst);
bool emit_swapram_read_to_ptr2(Context *ctx, const LValueRef *src, int size);
bool emit_swapram_bank_selector(Context *ctx, const LValueRef *src);
bool swapram_object_symbol(Context *ctx, const LValueRef *src, char *sym, size_t sym_size);
bool emit_swapram_write_from_ptr2(Context *ctx, const LValueRef *dst, int size);
bool emit_copy_preserved_symbol_to_lvalue(Context *ctx, const LValueRef *dst,
                                          const char *symbol, int size);
bool emit_copy_lvalue_to_scratch(Context *ctx, int dst_offset, const LValueRef *src, int size);
bool emit_copy_bitfield_lvalue_to_symbol(Context *ctx, const char *symbol, int symbol_offset, const LValueRef *src, int size);
bool emit_copy_symbol_to_lvalue(Context *ctx, const LValueRef *dst, const char *symbol, int symbol_offset, int size);

#endif
