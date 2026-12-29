//! @file compiler/compile_internal.h
//! @brief Declares internal compiler interfaces for the VCSC compiler.
//! @ingroup compiler

#ifndef _INCLUDE_COMPILE_INTERNAL_H_
#define _INCLUDE_COMPILE_INTERNAL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../common/bankaddr.h"
#include "ast.h"
#include "pair.h"
#include "set.h"

#include "emit.h"
#include "compile_literal.h"

typedef enum InitConstKind {
   INIT_CONST_NONE = 0,
   INIT_CONST_INT,
   INIT_CONST_ADDRESS
} InitConstKind;

typedef struct InitConstValue {
   InitConstKind kind;
   long long i;
   const ASTNode *int_type; /* Fixed-width binary integer; NULL for contextual literals. */
   const char *symbol;
   long long addend;
   int pointer_stride; /* Bytes per element for a symbolic address. */
   const char *int_text;
} InitConstValue;

typedef enum PointerAccessQualifier {
   POINTER_ACCESS_READWRITE = 0,
   POINTER_ACCESS_READONLY,
   POINTER_ACCESS_WRITEONLY
} PointerAccessQualifier;

typedef struct ContextEntry {
   const char *name;
   const ASTNode *type;
   const ASTNode *declarator;
   bool is_static;
   bool is_zeropage;
   bool is_global;
   bool is_ref;
   bool is_absolute_ref;
   bool is_swapram;
   const char *mem_region_name;
   const char *read_expr;
   const char *write_expr;
   bool has_split_alias_delta;
   int split_alias_delta;
   bool target_typed;
   bool explicit_cast_operand;
   bool object_is_const;
   /* Optimizer-only readonly by-value binding.  A specialized integer value
      can be materialized directly without a callee-owned parameter object. */
   bool has_const_value;
   long long const_value;
   /* Compiler-owned register-only local used by a proven small counted loop.
      It has source-local type/scope semantics but no memory allocation. */
   bool is_register_x;
   PointerAccessQualifier pointer_access;
   int offset;
   int size;
} ContextEntry;

typedef struct Context {
   const char *name;
   /* Function symbol whose live activation owns this context's automatic
      parameters, locals, return object, and compiler scratch. Inline
      expansions inherit their caller's owner; translation-unit initializers
      leave this NULL and retain ordinary non-overlaid storage. */
   const char *activation_owner;
   int locals;
   int locals_high_water;
   int params;
   Set *vars;
   /* True only while lowering a counted loop whose source induction variable
      lives in X.  Other expression fast paths must preserve X in that scope. */
   bool register_x_active;
   const char *break_label;
   const char *continue_label;
   const char *return_label;
   /* Root body of this function/inline expansion, not a nested lexical block. */
   const ASTNode *statement_root;
   const char *inline_label_prefix;
   /* Narrow straight-line pointer-low fact used by page-aware pointer setup.
      This is code-generation state only: compile_statement_list establishes it
      when a page-aligned base assignment is immediately followed by compatible
      byte-pointer updates, and clears it at control-flow/side-effect boundaries. */
   const char *suppress_page_pointer_low_name;
   const char *pointer_low_range_name;
   int pointer_low_range_min;
   int pointer_low_range_max;
   bool pointer_low_range_known;
   /* Optional item-22 plan: one automatic source local aliases the hidden
      return object. The declaration pointer identifies the exact local whose
      separate storage emission must be suppressed. */
   const char *coalesced_return_local;
   const ASTNode *coalesced_return_decl;
   /* Frame-phase lifetime known from VCS lifecycle callback context.
      Bit 0=VSYNC, 1=VBLANK, 2=visible draw, 3=overscan. Zero is unscoped. */
   uint8_t phase_mask;
} Context;

typedef struct LValueRef {
   const char *name;
   const ASTNode *type;
   const ASTNode *declarator;
   const ASTNode *base_type;
   const ASTNode *base_declarator;
   const ASTNode *suffixes;
   /* A pointer expression whose value supplies the lvalue address. */
   const ASTNode *pointer_expr;
   bool is_address_view;
   const char *saved_address_symbol;
   int saved_address_offset;
   bool is_static;
   bool is_zeropage;
   bool is_global;
   bool is_ref;
   bool is_absolute_ref;
   bool is_swapram;
   const char *mem_region_name;
   const char *read_expr;
   const char *write_expr;
   bool has_split_alias_delta;
   int split_alias_delta;
   bool indirect;
   int deref_depth;
   bool needs_runtime_address;
   int base_offset;
   int offset;
   int size;
   int ptr_adjust;
   bool is_bitfield;
   PointerAccessQualifier pointer_access;
   int pointer_access_depth;
   int pointer_access_dereferences;
   bool pointer_path_read_forbidden;
   bool pointer_path_write_forbidden;
   bool object_is_const;
   const ASTNode *use_site;
   int bit_offset;
   int bit_width;
   int bit_storage_size;
} LValueRef;

void compile_assignment_lvalue(ASTNode *node, Context *ctx, LValueRef lv, ContextEntry *result);

typedef struct AggregateMemberInfo {
   const ASTNode *type;
   const ASTNode *declarator;
   int byte_offset;
   int bit_offset;
   int bit_width;
   int storage_size;
   bool is_bitfield;
   bool object_is_const;
   PointerAccessQualifier pointer_access;
} AggregateMemberInfo;

extern EmitSink es_header;
extern EmitSink es_import;
extern EmitSink es_export;
extern EmitSink es_code;
extern EmitSink es_rodata;
extern EmitSink es_data;
extern EmitSink es_bss;
extern EmitSink es_zp;
extern EmitSink es_zpdata;
extern Pair *typesizes;
extern Pair *enumbackings;
extern Set *globals;
extern Set *functions;
extern Set *runtime_imports;
extern Set *imported_symbols;
extern Set *abi_metadata_symbols;
extern Set *string_literals;
extern int label_counter;
extern int current_call_graph_node;
extern const ASTNode *current_call_graph_function;
extern const ASTNode *current_activation_graph_function;

const ASTNode *global_decl_lookup(const char *name);
ContextEntry *ctx_lookup(Context *ctx, const char *name);
void ctx_set_locals(Context *ctx, int value);
void ctx_add_locals(Context *ctx, int value);
void ctx_push(Context *ctx, const ASTNode *type, const char *name);
void ctx_resize_last_push(Context *ctx, const ASTNode *type, const ASTNode *declarator, const char *name);
void ctx_static(Context *ctx, const ASTNode *type, const char *name);
void ctx_zeropage(Context *ctx, const ASTNode *type, const char *name);
void build_activation_storage_segment(char *buf, size_t bufsize,
                                      const Context *ctx,
                                      const ASTNode *modifiers,
                                      const char *base_segment);
uint8_t function_phase_mask_for_function(const ASTNode *fn, const char *name);
const char *next_label(const char *prefix);
void emit_copy_scratch_to_scratch(int dst_offset, int src_offset, int size);
void emit_bcd_power_of_ten_scratch(const char *op, int dst_offset, int src_offset,
                                   int size, int decimal_digits);
void emit_bcd_small_remainder_scratch(int dst_offset, int src_offset,
                                      int size, int divisor);
void emit_prepare_scratch_ptr(int ptrno, int offset);
void emit_add_scratch_to_ptr(int ptrno, int src_offset, int src_size);
void emit_load_address_to_ptr(int ptrno, const char *symbol, int addend);
const char *assembler_address_expr(const char *expr, char *buf, size_t buf_size);
void emit_load_expr_address_to_ptr(int ptrno, const char *expr, int addend);
void emit_load_ptr_from_symbol(int ptrno, const char *symbol, int addend);
void emit_deref_ptr(int ptrno);
void emit_load_a_from_expr_address(const char *expr, int addend);
void emit_store_a_to_expr_address(const char *expr, int addend);
void emit_runtime_fill_ptr1(int count, unsigned char value);
void emit_copy_ptr0_to_ptr1(int count);
void emit_copy_scratch_to_scratch_convert(int dst_offset, int dst_size, const ASTNode *dst_type, int src_offset, int src_size, const ASTNode *src_type);
void emit_runtime_binary_scratch(const char *helper, int dst_offset, int lhs_offset, int rhs_offset, int size);
void emit_scale_pointer_index(int index_offset, int factor_offset, int product_offset, int stride);
void emit_fixed_divide_scratch(const ASTNode *type, int lhs_offset, int rhs_offset,
                               int quotient_offset, int size, bool remainder, int sign_offset);
void emit_fixed_bitwise_scratch(const char *mnemonic, int dst_offset, int lhs_offset, int rhs_offset, int size);
void emit_fixed_twos_complement_scratch(int offset, int size);
void emit_fixed_compare_scratch(const ASTNode *type, const char *op, int lhs_offset,
                                int rhs_offset, int size, bool preserve_rhs);
ASTNode *unwrap_fixed_binary_casts(ASTNode *expr, Context *ctx, int size);
const char *int_mul_helper_name(const ASTNode *type);
int int_mul_result_offset(const ASTNode *type, int dst_offset, int size);
const char *int_div_helper_name(const ASTNode *type);
const char *int_shift_helper_name(const ASTNode *type, bool left);
void emit_fixed_shift_scratch(const char *helper, int dst_offset, int lhs_offset, int rhs_offset, const ASTNode *rhs_type, int rhs_size, int value_size);
bool compile_constant_expr_to_slot(ASTNode *expr, Context *ctx, ContextEntry *dst);
void emit_sub_scratch_from_scratch(const ASTNode *type, int dst_offset, int src_offset, int size);
bool compile_condition_branch_false(ASTNode *expr, Context *ctx, const char *false_label);
bool compile_condition_branch_true(ASTNode *expr, Context *ctx, const char *label);
bool compile_void_tail_call(ASTNode *expr, Context *ctx, bool fallthrough);
bool compile_void_tail_branch_target(ASTNode *expr, Context *ctx, char *symbol, size_t symbol_size);
bool compile_direct_u8_guard_test(Context *ctx, ASTNode *expr,
                                    const char *label, bool branch_true);
bool compile_direct_u8_goto_test(Context *ctx, ASTNode *expr, const char *label);
bool compile_direct_u8_goto_pair(Context *ctx, ASTNode *first, const char *first_label,
                                  ASTNode *second, const char *second_label);
bool compile_direct_indexed_split_address(Context *ctx, ASTNode *assignment);
bool compile_y_split_address(Context *ctx, ASTNode *assignment, ASTNode *x_addend);
bool compile_direct_u8_compare_chain_copy(Context *ctx, ASTNode *cond,
                                            ASTNode *copy, const char *false_label);
void compile_expr(ASTNode *node, Context *ctx);
void build_function_context(const ASTNode *node, Context *ctx);
void emit_function_parameter_storage(const ASTNode *fn, Context *ctx);
void emit_function_parameter_exports(const ASTNode *fn);
int call_graph_node_index_for_function(const ASTNode *fn);
void remember_symbol_import(const char *name);
bool init_context_entry_from_global_decl(ContextEntry *entry, const char *name, const ASTNode *g);
const ASTNode *cast_expr_target_type(const ASTNode *expr);
const ASTNode *cast_expr_target_declarator(const ASTNode *expr);
bool function_parameter_uses_symbol_storage(const ASTNode *fn, const ASTNode *parameter);
bool function_has_static_parameters(const ASTNode *fn);
bool entry_symbol_name(Context *ctx, const ContextEntry *entry, char *buf, size_t bufsize);
bool resolve_lvalue(Context *ctx, ASTNode *node, LValueRef *out);
void emit_fill_scratch_bytes(int dst_offset, int start, int count, unsigned char value);
bool emit_copy_scratch_to_lvalue(Context *ctx, const LValueRef *dst, int src_offset, int size);
void emit_copy_scratch_to_symbol(const char *symbol, int src_offset, int size);
void emit_store_label_address_to_scratch(int dst_offset, int dst_size, const char *label);
const ASTNode *expr_value_type(ASTNode *expr, Context *ctx);
bool eval_constant_initializer_expr(ASTNode *expr, InitConstValue *out);
const ASTNode *expr_value_declarator(ASTNode *expr, Context *ctx);
bool resolve_ref_argument_lvalue(Context *ctx, ASTNode *expr, LValueRef *out);
bool classify_incdec_lvalue_expr(ASTNode *expr, bool *inc, bool *pre);
const char *expr_bare_identifier_name(ASTNode *expr);
void validate_nonreserved_implementation_name(const char *name, const ASTNode *node);
void validate_function_nonreserved_implementation_names(const ASTNode *fn);
void validate_function_parameter_storage_modifiers(const ASTNode *fn);
void remember_runtime_import(const char *name);
void emit_store_immediate_to_scratch(int dst_offset, const unsigned char *bytes, int size);
void emit_add_immediate_to_scratch(const ASTNode *type, int offset, const unsigned char *bytes, int size);
void emit_add_scratch_to_scratch(const ASTNode *type, int dst_offset, int src_offset, int size);
bool compile_expr_to_slot(ASTNode *expr, Context *ctx, ContextEntry *dst);
bool find_aggregate_member(const ASTNode *type, const char *member, const ASTNode **member_type, const ASTNode **member_declarator, int *member_offset);
void calculate_struct_union_sizes(ASTNode *program);

#endif
