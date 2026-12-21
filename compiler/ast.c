//! @file compiler/ast.c
//! @brief Implements abstract syntax tree support for the VCSC compiler.
//! @ingroup compiler

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

#include "ast.h"
#include "lextern.h"
#include "messages.h"
#include "xray.h"

ASTNode *root = NULL;

//! @brief Capture active source-template ownership on one AST node.
static void ast_capture_template_context(ASTNode *node) {
   const char *instance;
   const char *invoke_file;

   if (!node) return;
   instance = lexer_current_template_instance();
   invoke_file = lexer_current_template_invoke_file();
   node->template_instance = instance ? strdup(instance) : NULL;
   node->template_invoke_file = invoke_file ? strdup(invoke_file) : NULL;
   node->template_invoke_line = lexer_current_template_invoke_line();
   node->template_invoke_column = lexer_current_template_invoke_column();
}

//! @brief Preserve the original token spelling and whether it came directly from a template file.
static void ast_capture_token_provenance(ASTNode *node, const char *token) {
   const char *source;

   if (!node || !token)
      return;
   source = lexer_token_original_spelling(token);
   node->source_spelling = strdup(source ? source : token);
   node->direct_template_source = lexer_token_is_direct_template_source(token);
}

static int ast_string_has_unicode_escape(const char *s) {
   if (!s) {
      return 0;
   }
   return strstr(s, "?u") != NULL;
}

//! @brief Create node for compiler AST builder. The returned storage is owned by the caller or the object that immediately records it.
ASTNode *make_node(const char *name, ...) {
   ASTNode *ret = calloc(1, sizeof(struct ASTNode));
   ast_capture_template_context(ret);
   ret->name = name;
   ret->file = strdup(current_filename);
   ret->line = yylineno;
   ret->column = yycolumn;
   ret->handled = false;
   va_list ap;
   va_start(ap, name);
   ASTNode *child;
   while ((child = va_arg(ap, ASTNode *)) != NULL) {
      ret = append_child(ret, child);
   }
   va_end(ap);
   return ret;
}

//! @brief Record a child's nesting in its parent and reject trees too deep to walk recursively.
static void ast_note_child_depth(ASTNode *parent, const ASTNode *child) {
   if (child->depth < parent->depth) {
      return;
   }
   parent->depth = child->depth + 1;
   if (parent->depth > AST_MAX_DEPTH) {
      error_user("[%s:%d.%d] source is nested too deeply (limit is %d levels)",
                 parent->file, parent->line, parent->column, AST_MAX_DEPTH);
   }
}

//! @brief Add child to compiler AST builder state, growing storage or preserving uniqueness as needed.
ASTNode *append_child(ASTNode *parent, ASTNode *child) {
   size_t newsize = sizeof(ASTNode) + sizeof(ASTNode *) * (parent->count + 1);
   parent = realloc(parent, newsize);
   parent->children[parent->count++] = child;
   ast_note_child_depth(parent, child);
   return parent;
}

//! @brief Replace one existing child, keeping the parent's nesting depth current.
void replace_child(ASTNode *parent, int index, ASTNode *child) {
   parent->children[index] = child;
   ast_note_child_depth(parent, child);
}

//! @brief Append to a comma list, moving its reported position to the item just parsed.
ASTNode *append_list_item(ASTNode *list, ASTNode *item) {
   list = append_child(list, item);
   free((void *)list->file);
   free((void *)list->template_instance);
   free((void *)list->template_invoke_file);
   ast_capture_template_context(list);
   list->file = strdup(current_filename);
   list->line = yylineno;
   list->column = yycolumn;
   return list;
}

// NB: this is a shallow copy
//! @brief Add children from to compiler AST builder state, growing storage or preserving uniqueness as needed.
ASTNode *append_children_from(ASTNode *parent, ASTNode *other) {
   for (int i = 0; i < other->count; i++) {
      parent = append_child(parent, other->children[i]);
   }
   return parent;
}

//! @brief Return prepend child data used by compiler AST builder; returned pointers alias existing storage unless explicitly allocated by the function name.
ASTNode *prepend_child(ASTNode *parent, ASTNode *child) {
   size_t newsize = sizeof(ASTNode) + sizeof(ASTNode *) * (parent->count + 1);
   parent = realloc(parent, newsize);
   if (parent->count > 0) {
      for (int i = 0; i < parent->count; i++) {
         parent->children[parent->count - i] = parent->children[parent->count - i - 1];
      }
   }
   parent->children[0] = child;
   parent->count++;
   ast_note_child_depth(parent, child);
   return parent;
}

// NB: this is a shallow copy
//! @brief Return prepend children from data used by compiler AST builder; returned pointers alias existing storage unless explicitly allocated by the function name.
ASTNode *prepend_children_from(ASTNode *parent, ASTNode *other) {
   for (int i = 0; i < other->count; i++) {
      parent = prepend_child(parent, other->children[other->count - i - 1]);
   }
   return parent;
}

//! @brief Create integer leaf for compiler AST builder. The returned storage is owned by the caller or the object that immediately records it.
ASTNode *make_integer_leaf(const char *intval) {
   ASTNode *ret = calloc(1, sizeof(struct ASTNode));
   ast_capture_template_context(ret);
   ret->name = "integer_literal";
   ret->file = strdup(current_filename);
   ret->line = yylineno;
   ret->column = yycolumn;
   ret->kind = AST_INTEGER;
   ret->strval = intval;
   ret->handled = false;
   return ret;
}

//! @brief Create integer leaf with type for compiler AST builder. The returned storage is owned by the caller or the object that immediately records it.
ASTNode *make_integer_leaf_with_type(const char *intval, ASTNode *typename) {
   ASTNode *ret = make_integer_leaf(intval);
   ret = append_child(ret, typename);
   return ret;
}

//! @brief Return increment integer leaf data used by compiler AST builder; returned pointers alias existing storage unless explicitly allocated by the function name.
ASTNode *increment_integer_leaf(ASTNode *node) {
   unsigned long n = strtoul(node->strval, NULL, 0);
   n++;
   free((void *)node->strval);
   node->strval = (char *) malloc(24);
   sprintf((char *)node->strval, "%lu", n);
   return node;
}

//! @brief Create string leaf for compiler AST builder. The returned storage is owned by the caller or the object that immediately records it.
ASTNode *make_string_leaf(const char *strval) {
   ASTNode *ret = calloc(1, sizeof(struct ASTNode));
   ast_capture_template_context(ret);
   ret->name = "str";
   ret->file = strdup(current_filename);
   ret->line = yylineno;
   ret->column = yycolumn;
   ret->kind = AST_STRING;
   ret->strval = strval ? strdup(strval) : NULL;
   ret->string_length = strval ? strlen(strval) : 0;
   ret->handled = false;
   return ret;
}

//! @brief Keep the lexer distinction between a quoted character and string.
ASTNode *make_char_leaf(const char *strval) {
   ASTNode *node = make_string_leaf(strval);
   node->is_char_literal = true;
   return node;
}

//! @brief Create asm leaf for compiler AST builder. The returned storage is owned by the caller or the object that immediately records it.
ASTNode *make_asm_leaf(const char *strval) {
   ASTNode *ret = calloc(1, sizeof(struct ASTNode));
   ast_capture_template_context(ret);
   ast_capture_token_provenance(ret, strval);
   ret->name = "asm";
   ret->file = strdup(current_filename);
   ret->line = yylineno;
   ret->column = yycolumn;
   ret->kind = AST_ASM;
   ret->strval = strval ? strdup(strval) : NULL;
   ret->handled = false;
   return ret;
}

//! @brief Create a Direct Register Access pseudo-object leaf.
ASTNode *make_dra_leaf(const char *strval) {
   ASTNode *ret = calloc(1, sizeof(struct ASTNode));
   ast_capture_template_context(ret);
   ret->name = "dra";
   ret->file = strdup(current_filename);
   ret->line = yylineno;
   ret->column = yycolumn;
   ret->kind = AST_DRA;
   ret->strval = strval ? strdup(strval) : NULL;
   ret->source_spelling = strval ? strdup(strval) : NULL;
   ret->handled = false;
   return ret;
}

//! @brief Create identifier leaf for compiler AST builder. The returned storage is owned by the caller or the object that immediately records it.
ASTNode *make_identifier_leaf(const char *strval) {
   ASTNode *ret = calloc(1, sizeof(struct ASTNode));
   ast_capture_template_context(ret);
   ast_capture_token_provenance(ret, strval);
   const char *tok_file = NULL;
   const char *tok_instance = NULL;
   const char *tok_invoke_file = NULL;
   int tok_line = 0;
   int tok_column = 0;
   int tok_invoke_line = 0;
   int tok_invoke_column = 0;

   ret->name = "identifier";
   if (lexer_lookup_token_location(strval, &tok_file, &tok_line, &tok_column,
                                   &tok_instance, &tok_invoke_file,
                                   &tok_invoke_line, &tok_invoke_column)) {
      free((void *)ret->template_instance);
      free((void *)ret->template_invoke_file);
      ret->template_instance = tok_instance ? strdup(tok_instance) : NULL;
      ret->template_invoke_file = tok_invoke_file ? strdup(tok_invoke_file) : NULL;
      ret->template_invoke_line = tok_invoke_line;
      ret->template_invoke_column = tok_invoke_column;
      if (ast_string_has_unicode_escape(strval)) {
         ret->file = strdup(tok_file ? tok_file : current_filename);
         ret->line = tok_line;
         ret->column = tok_column;
      }
      else {
         ret->file = strdup(current_filename);
         ret->line = yylineno;
         ret->column = yycolumn;
      }
   }
   else {
      ret->file = strdup(current_filename);
      ret->line = yylineno;
      ret->column = yycolumn;
   }
   ret->kind = AST_IDENTIFIER;
   ret->strval = strval ? strdup(strval) : NULL;
   ret->handled = false;
   return ret;
}

//! @brief Create typename leaf for compiler AST builder. The returned storage is owned by the caller or the object that immediately records it.
ASTNode *make_typename_leaf(const char *strval) {
   ASTNode *ret = calloc(1, sizeof(struct ASTNode));
   ast_capture_template_context(ret);
   ast_capture_token_provenance(ret, strval);
   const char *tok_file = NULL;
   const char *tok_instance = NULL;
   const char *tok_invoke_file = NULL;
   int tok_line = 0;
   int tok_column = 0;
   int tok_invoke_line = 0;
   int tok_invoke_column = 0;

   ret->name = "typename";
   if (lexer_lookup_token_location(strval, &tok_file, &tok_line, &tok_column,
                                   &tok_instance, &tok_invoke_file,
                                   &tok_invoke_line, &tok_invoke_column)) {
      free((void *)ret->template_instance);
      free((void *)ret->template_invoke_file);
      ret->template_instance = tok_instance ? strdup(tok_instance) : NULL;
      ret->template_invoke_file = tok_invoke_file ? strdup(tok_invoke_file) : NULL;
      ret->template_invoke_line = tok_invoke_line;
      ret->template_invoke_column = tok_invoke_column;
      if (ast_string_has_unicode_escape(strval)) {
         ret->file = strdup(tok_file ? tok_file : current_filename);
         ret->line = tok_line;
         ret->column = tok_column;
      }
      else {
         ret->file = strdup(current_filename);
         ret->line = yylineno;
         ret->column = yycolumn;
      }
   }
   else {
      ret->file = strdup(current_filename);
      ret->line = yylineno;
      ret->column = yycolumn;
   }
   ret->kind = AST_TYPENAME;
   ret->strval = strval ? strdup(strval) : NULL;
   ret->handled = false;
   return ret;
}

//! @brief Create empty leaf for compiler AST builder. The returned storage is owned by the caller or the object that immediately records it.
ASTNode *make_empty_leaf(void) {
   ASTNode *ret = calloc(1, sizeof(struct ASTNode));
   ast_capture_template_context(ret);
   ret->name = "empty";
   ret->file = strdup(current_filename);
   ret->line = yylineno;
   ret->column = yycolumn;
   ret->kind = AST_EMPTY;
   ret->handled = false;
   ret->strval = NULL;
   return ret;
}

//! @brief Create negative for compiler AST builder. The returned storage is owned by the caller or the object that immediately records it.
char *make_negative(const char *p) {
   char *q = (char *) malloc(sizeof(char) * (strlen(p) + 2));
   sprintf(q, "-%s", p);
   free((void *)p);
   return q;
}

//! @brief Emit AST flat for compiler AST builder diagnostics or output files.
void dump_ast_flat(const ASTNode *node,
                   const char *prefix,
                   int is_last,
                   const char *parent_name) {
    if (!node) return;

    // Print current node
    if (!parent_name ||
        strcmp(parent_name, node->name) ||
        !strcmp(node->name, "identifier")) {
       printf("%s%s%s", prefix,
             is_last ? "└── " : "├── ",
             node->name);

       switch (node->kind) {
          case AST_INTEGER:    printf(" %s", node->strval); break;
          case AST_STRING:     printf(" \"%s\"", node->strval); break;
          case AST_IDENTIFIER: printf(" %s", node->strval); break;
          case AST_TYPENAME:   printf(" %s", node->strval); break;
          case AST_DRA:        printf(" %s", node->strval); break;
          case AST_EMPTY:      printf(" <empty>"); break;
          default: break;
       }
       printf("\t\t(%s:%d)\n", node->file, node->line);
    }

    // Determine if we can flatten this node's children
    int can_flatten = 0;
    if (node->count > 1 &&
        node->name && parent_name &&
        strcmp(node->name, parent_name) == 0) {
        can_flatten = 1;
    }

    // Build next prefix
    char new_prefix[4096];
    snprintf(new_prefix, sizeof(new_prefix), "%s%s",
             prefix, is_last ? "    " : "│   ");

    for (int i = 0; i < node->count; ++i) {
        if (can_flatten) {
            dump_ast_flat(node->children[i],
                          prefix, i == node->count - 1, node->name);
        } else {
            dump_ast_flat(node->children[i],
                          new_prefix, i == node->count - 1, node->name);
        }
    }
}

//! @brief Parse dump node into the normalized representation used by compiler AST builder.
void parse_dump_node(const ASTNode *node) {
   if (node) {
      dump_ast_flat(node, "", 1, NULL);
   }
}

//! @brief Parse dump into the normalized representation used by compiler AST builder.
void parse_dump(void) {
   parse_dump_node(root);
}
