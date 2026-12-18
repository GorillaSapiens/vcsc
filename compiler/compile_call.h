//! @file compiler/compile_call.h
//! @brief Declares function call lowering for the VCSC compiler.
//! @ingroup compiler

#ifndef _INCLUDE_COMPILE_CALL_H_
#define _INCLUDE_COMPILE_CALL_H_

#include "ast.h"
#include "compile_internal.h"

bool compile_call_expr_to_slot(ASTNode *expr, Context *ctx, ContextEntry *dst);
bool compile_void_tail_call(ASTNode *expr, Context *ctx, bool fallthrough);
bool compile_void_tail_branch_target(ASTNode *expr, Context *ctx, char *symbol, size_t symbol_size);

#endif
