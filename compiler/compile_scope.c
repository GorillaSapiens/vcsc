//! @file compiler/compile_scope.c
//! @brief Separate lexical name binding from function-wide storage allocation.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compile_scope.h"

#include "compile_declarator.h"
#include "compile_function_registry.h"
#include "compile_internal.h"
#include "compile_support.h"
#include "messages.h"
#include "set.h"

typedef struct LocalBinding {
   const char *source;
   const char *bound;
   const struct LocalBinding *outer;
} LocalBinding;

typedef struct Scope {
   const LocalBinding *visible;
   const LocalBinding *boundary;
} Scope;

typedef struct ScopePass {
   Set *local_names;
   Set *claimed_names;
   unsigned number;
} ScopePass;

static bool is_node(const ASTNode *node, const char *name) {
   return node && !strcmp(node->name, name);
}

static ASTNode *local_name_node(const ASTNode *decl) {
   return (ASTNode *)declarator_name_node(decl);
}

static bool file_scope_name(const char *name) {
   return global_decl_lookup(name) || resolve_function_designator_target(name);
}

/* Keep existing storage symbols for unambiguous names. When two bindings
   would collide, use a spelling that cannot be written as a C26 identifier. */
static const char *unique_local_name(ScopePass *pass, const char *name) {
   size_t size = strlen(name) + 32;
   char *result = malloc(size);
   if (!result) error_unreachable("out of memory naming block local");
   snprintf(result, size, "__block$%u$%s", ++pass->number, name);
   return result;
}

static void declare_local(ScopePass *pass, Scope *scope, ASTNode *leaf, bool parameter) {
   const char *name;
   LocalBinding *binding;
   if (!leaf || is_empty(leaf) || !(name = leaf->strval)) return;
   validate_nonreserved_implementation_name(name, leaf);
   for (const LocalBinding *p = scope->visible; p != scope->boundary; p = p->outer) {
      if (!strcmp(p->source, name)) {
         error_user("[%s:%d.%d] redeclaration of '%s' in the same scope",
                    leaf->file, leaf->line, leaf->column, name);
      }
   }

   binding = malloc(sizeof(*binding));
   if (!binding) error_unreachable("out of memory binding block local");
   binding->source = name;
   binding->bound = !parameter && (set_get(pass->claimed_names, name) || file_scope_name(name))
      ? unique_local_name(pass, name) : name;
   binding->outer = scope->visible;
   scope->visible = binding;
   set_add(pass->claimed_names, name, binding);
   leaf->strval = binding->bound;
}

static const char *visible_name(const LocalBinding *visible, const char *name) {
   for (const LocalBinding *p = visible; p; p = p->outer) {
      if (!strcmp(p->source, name)) return p->bound;
   }
   return NULL;
}

const char *asm_visible_local_name(const ASTNode *asm_stmt, const char *name) {
   return asm_stmt ? visible_name(asm_stmt->asm_scope, name) : NULL;
}

static void collect_local_names(const ASTNode *node, Set *names) {
   if (!node) return;
   if (is_node(node, "defdecl_stmt") && node->count == 1) {
      const ASTNode *list = node->children[0];
      for (int i = 0; i < list->count; ++i) {
         const ASTNode *id = local_name_node(decl_node_declarator(list->children[i]));
         if (id && !is_empty(id) && id->strval) set_add(names, id->strval, id);
      }
      return;
   }
   for (int i = 0; i < node->count; ++i) collect_local_names(node->children[i], names);
}

static void bind_node(ASTNode *node, ScopePass *pass, Scope *scope);

static void bind_statements(ASTNode *list, ScopePass *pass, Scope *scope) {
   if (!list) return;
   for (int i = 0; i < list->count; ++i) bind_node(list->children[i], pass, scope);
}

static void bind_node(ASTNode *node, ScopePass *pass, Scope *scope) {
   if (!node) return;
   if (is_node(node, "lvalue_base") && node->count == 1) {
      ASTNode *id = node->children[0];
      if (id && id->kind == AST_IDENTIFIER && id->strval) {
         const char *name = id->strval;
         const char *bound = visible_name(scope->visible, name);
         if (bound) id->strval = bound;
         else if (set_get(pass->local_names, name) && !file_scope_name(name)) {
            error_user("[%s:%d.%d] unknown identifier '%s' (local declaration is out of scope)",
                       id->file, id->line, id->column, name);
         }
      }
      return;
   }
   if (is_node(node, "defdecl_stmt") && node->count == 1) {
      ASTNode *list = node->children[0];
      for (int i = 0; i < list->count; ++i) {
         ASTNode *item = list->children[i];
         /* An object is visible in its own initializer; declaration address
            annotations are raw assembler expressions, not C expressions. */
         declare_local(pass, scope, local_name_node(decl_node_declarator(item)), false);
         bind_node(item->children[item->count - 1], pass, scope);
      }
      return;
   }
   if (is_node(node, "asm_stmt")) {
      node->asm_scope = scope->visible;
      return;
   }
   if (is_node(node, "statement_list") || is_node(node, "for_stmt")) {
      Scope inner = {scope->visible, scope->visible};
      bind_statements(node, pass, &inner);
      return;
   }
   if (is_node(node, "switch_stmt") && node->count == 2) {
      Scope inner = {scope->visible, scope->visible};
      ASTNode *sections = node->children[1];
      bind_node(node->children[0], pass, scope);
      /* The switch braces make one scope; a case label does not open one. */
      for (int i = 0; i < sections->count; ++i) {
         ASTNode *section = sections->children[i];
         bind_node(section->children[0], pass, &inner);
         bind_statements(section->children[1], pass, &inner);
      }
      return;
   }
   if (!is_node(node, "cast_type")) bind_statements(node, pass, scope);
}

void bind_function_local_scopes(ASTNode *program) {
   for (int i = 0; i < program->count; ++i) {
      ASTNode *fn = program->children[i];
      if (!is_node(fn, "defdecl_stmt") || !function_has_body(fn)) continue;
      const ASTNode *params = declarator_parameter_list(function_declarator_node(fn));
      ASTNode *body = fn->children[2];
      ScopePass pass = {.local_names = new_set(), .claimed_names = new_set()};
      Scope root = {0};

      collect_local_names(body, pass.local_names);
      for (int p = 0; params && p < params->count; ++p) {
         const ASTNode *param = params->children[p];
         if (!parameter_is_void(param)) {
            declare_local(&pass, &root, local_name_node(parameter_declarator(param)), true);
         }
      }
      /* Parameters and the outermost body share the same scope. */
      bind_statements(body, &pass, &root);
      del_set(pass.local_names);
      del_set(pass.claimed_names);
   }
}
