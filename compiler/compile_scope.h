//! @file compiler/compile_scope.h
//! @brief Resolves block-local names before activation storage is planned.

#ifndef _INCLUDE_COMPILE_SCOPE_H_
#define _INCLUDE_COMPILE_SCOPE_H_

#include "ast.h"

void bind_function_local_scopes(ASTNode *program);
const char *asm_visible_local_name(const ASTNode *asm_stmt, const char *name);

#endif
