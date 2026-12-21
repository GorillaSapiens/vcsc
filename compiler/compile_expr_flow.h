//! @file compiler/compile_expr_flow.h
//! @brief Declares control-flow expression lowering for the VCSC compiler.
//! @ingroup compiler

#ifndef _INCLUDE_COMPILE_EXPR_FLOW_H_
#define _INCLUDE_COMPILE_EXPR_FLOW_H_

#include "ast.h"
#include "compile_internal.h"

bool compile_condition_branch_false(ASTNode *expr, Context *ctx, const char *false_label);
bool compile_direct_u8_if_else_gotos(Context *ctx, ASTNode *expr, const char *yes, const char *no);
bool compile_dra_flag_branch(ASTNode *expr, const char *label, bool branch_true);
bool compile_signed_comparison_pair(Context *ctx, ASTNode *first, ASTNode *second);
bool compile_direct_u8_incdec_branch_true(ASTNode *expr, Context *ctx, const char *label);
bool compile_direct_u8_guard_test(Context *ctx, ASTNode *expr,
                                   const char *label, bool branch_true);
bool compile_shared_bit_nv_guard_test(Context *ctx, ASTNode *expr, const char *label);
bool compile_direct_u8_compare_chain_copy(Context *ctx, ASTNode *cond,
                                            ASTNode *copy, const char *false_label);
bool direct_u8_expr_range(Context *ctx, ASTNode *expr, int *min_out, int *max_out);
bool compile_direct_u8_expr_to_a(Context *ctx, ASTNode *expr);
bool compile_direct_u8_expr_to_a_nz(Context *ctx, ASTNode *expr);
bool compile_mapped_u8_access_in_x(Context *ctx, ASTNode *expr, bool write, int max_x, bool generate);
bool compile_mapped_u8_store(Context *ctx, ASTNode *stmt, int max_x, bool generate);
bool compile_mapped_u8_load(Context *ctx, ASTNode *stmt, int max_x, bool generate);
bool compile_mapped_u8_exchange(Context *ctx, ASTNode *ordinary, ASTNode *read, ASTNode *write,
                                int max_x, bool generate);
bool compile_mapped_u8_compare(Context *ctx, ASTNode *test, int max_x, const char *label);
bool compile_mapped_u8_fill(Context *ctx, ASTNode *stmt, int first, const char *label);
bool can_compile_ordinary_direct_u8_expr(Context *ctx, ASTNode *expr);
bool compile_direct_u8_expr_to_index_register(Context *ctx, ASTNode *expr, char reg);
bool compile_direct_u8_array_incdec_conditional(Context *ctx, ASTNode *cond,
                                                   ASTNode *then_stmt, ASTNode *else_stmt);
bool compile_direct_u8_update_if_adjust(ASTNode *update_stmt, ASTNode *if_stmt, Context *ctx);
void compile_expr(ASTNode *node, Context *ctx);

#endif
