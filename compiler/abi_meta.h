//! @file compiler/abi_meta.h
//! @brief Declares ABI metadata emission for the VCSC compiler.
//! @ingroup compiler

#ifndef _INCLUDE_ABI_META_H_
#define _INCLUDE_ABI_META_H_

#include <stdbool.h>
#include <stdint.h>
#include "ast.h"

//! Prefix used for linker-visible ABI metadata symbols.
#define ABI_META_PREFIX "__abimeta$V1$"
#define CONTRACT_META_PREFIX "__contractmeta$V1$"
#define SEMANTIC_USE_META_PREFIX "__usemeta$V1$"
#define PHASE_USE_META_PREFIX "__phaseuse$V1$"
#define PHASE_WORKSPACE_META_PREFIX "__phaseworkspace$V1$"
#define REPLICA_META_PREFIX "__replicameta$V1$"
#define RETURN_COALESCE_META_PREFIX "__coalescemeta$V1$"
#define VOID_TAIL_META_PREFIX "__voidtail$V1$"

void emit_replica_metadata(char kind, const char *symbol, const char *region);
char *emit_return_coalesce_metadata(const char *function_symbol,
                                     const char *local_name,
                                     const char *return_symbol,
                                     const char *region_name, int size);
void emit_function_abi_metadata(const ASTNode *fn, const char *sym, bool is_definition);
void emit_global_abi_metadata(const ASTNode *node, const char *symname, bool is_definition, bool is_zeropage);
void emit_absolute_binding_region_guard_metadata(const ASTNode *node,
                                                 const char *name,
                                                 const char *read_expr,
                                                 const char *write_expr,
                                                 int size);
void emit_function_contract_metadata(const ASTNode *fn, const char *sym);
void emit_global_contract_metadata(const ASTNode *node, const char *symname, bool is_zeropage);
void emit_semantic_use_metadata(const char *kind, const char *symbol,
                                const char *containing_function,
                                const ASTNode *use_site);
void emit_phase_use_metadata(const char *symbol, uint8_t phase_mask);
void emit_phase_workspace_metadata(const char *symbol);

#endif
