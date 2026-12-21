//! @file compiler/compile_literal.c
//! @brief Implements literal lowering for the VCSC compiler.
//! @ingroup compiler

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

#include "ast.h"
#include "compile_init.h"
#include "compile_internal.h"
#include "compile_literal.h"
#include "compile_support.h"
#include "compile_function_registry.h"
#include "compile_type.h"
#include "emit.h"
#include "messages.h"
#include "set.h"

//! @brief Decode the single translated byte between a character's quotes.
bool decode_char_constant_value(const ASTNode *literal, long long *value_out) {
   if (!literal || !literal->is_char_literal || literal->string_length != 3 ||
       literal->strval[0] != '\'' || literal->strval[2] != '\'' || !value_out) return false;
   *value_out = (unsigned char)literal->strval[1];
   return true;
}

//! @brief Emit data literal object for compile literal diagnostics or output files.
static const char *emit_data_literal_object(const unsigned char *bytes, int size) {
   char *label;

   if (size < 0) {
      return NULL;
   }

   label = (char *) malloc(64);
   if (!label) {
      error_unreachable("out of memory");
   }
   snprintf(label, 64, "__data_%d", label_counter++);
   emit(&es_data, "%s:\n", label);
   if (size <= 0) {
      emit(&es_data, "\t.byte $00\n");
      return label;
   }
   emit_initializer_bytes_line(&es_data, bytes, size);
   return label;
}

//! @brief Add string literal to compile literal state, growing storage or preserving uniqueness as needed.
const char *remember_string_literal(const ASTNode *literal) {
   static const char hex[] = "0123456789abcdef";
   const unsigned char *bytes = (const unsigned char *)(literal->strval ? literal->strval : "");
   size_t length = literal->string_length;
   const char *existing;
   char *label;
   /* Set takes NUL-terminated keys. Encode every payload byte, including 0. */
   char *key = malloc(2 * length + 1);
   if (!key) error_unreachable("out of memory");
   for (size_t i = 0; i < length; ++i) {
      key[2 * i] = hex[bytes[i] >> 4];
      key[2 * i + 1] = hex[bytes[i] & 15];
   }
   key[2 * length] = '\0';
   if (!string_literals) {
      string_literals = new_set();
   }
   existing = (const char *) set_get(string_literals, key);
   if (existing) {
      free(key);
      return existing;
   }
   label = (char *) malloc(64);
   if (!label) {
      error_unreachable("out of memory");
   }
   snprintf(label, 64, "__str_%d", label_counter++);
   set_add(string_literals, key, label);
   emit(&es_rodata, "%s:\n", label);
   emit_initializer_bytes_line(&es_rodata, bytes, (int)length + 1);
   return label;
}

//! @brief Return whether pointer initializer uses backing object in compile literal.
bool pointer_initializer_uses_backing_object(const ASTNode *type, const ASTNode *declarator, const ASTNode *expr) {
   const ASTNode *uexpr = unwrap_expr_node((ASTNode *) expr);

   (void) type;
   if (!uexpr || is_empty(uexpr) || !declarator) {
      return false;
   }
   if (declarator_pointer_depth(declarator) <= 0 && (!type || strcmp(type_name_from_node(type), "*"))) {
      return false;
   }
   if (uexpr->kind == AST_STRING && !uexpr->is_char_literal) {
      return true;
   }
   if (uexpr->count == 1 && !strcmp(uexpr->name, "&")) {
      ASTNode *inner = (ASTNode *) unwrap_expr_node(uexpr->children[0]);
      InitConstValue value = {0};
      const char *ident = (inner && inner->kind == AST_IDENTIFIER) ? inner->strval : NULL;

      if (inner && !strcmp(inner->name, "lvalue")) {
         return false;
      }
      if (ident && resolve_function_designator_target(ident)) {
         error_user("[%s:%d.%d] function pointers are not supported; call '%s' directly",
                    inner->file, inner->line, inner->column, ident);
      }
      return eval_constant_initializer_expr(inner, &value) && value.kind == INIT_CONST_INT;
   }
   return false;
}

//! @brief Emit pointer initializer backing object for compile literal diagnostics or output files.
const char *emit_pointer_initializer_backing_object(const ASTNode *type, const ASTNode *declarator, const ASTNode *expr) {
   const ASTNode *uexpr = unwrap_expr_node((ASTNode *) expr);

   if (!pointer_initializer_uses_backing_object(type, declarator, uexpr)) {
      return NULL;
   }

   if (uexpr->kind == AST_STRING) {
      return remember_string_literal(uexpr);
   }

   if (uexpr->count == 1 && !strcmp(uexpr->name, "&")) {
      ASTNode *inner = (ASTNode *) unwrap_expr_node(uexpr->children[0]);
      InitConstValue value = {0};
      const ASTNode *obj_type = NULL;
      const ASTNode *obj_decl = NULL;
      const ASTNode *annotated = NULL;
      const char *obj_name = NULL;
      unsigned char *bytes;
      int obj_size = 0;

      if (!eval_constant_initializer_expr(inner, &value) || value.kind != INIT_CONST_INT) {
         return NULL;
      }

      if (declarator && declarator_pointer_depth(declarator) > 0) {
         obj_decl = declarator_after_deref(declarator);
         obj_type = type;
         obj_name = type ? type_name_from_node(type) : NULL;
         if (!obj_name || !strcmp(obj_name, "void") || !strcmp(obj_name, "*")) {
            obj_type = NULL;
            obj_decl = NULL;
         }
      }
      if (!obj_type) {
         annotated = literal_annotation_type(inner);
         if (annotated && type_size_from_node(annotated) > 0) {
            obj_type = annotated;
         }
         else {
            obj_type = required_typename_node("int16_t");
         }
      }
      if (obj_decl) {
         obj_size = declarator_storage_size(obj_type, obj_decl);
      }
      else {
         obj_size = type_size_from_node(obj_type);
      }
      if (obj_size <= 0) {
         obj_type = required_typename_node("int16_t");
         obj_decl = NULL;
         obj_size = type_size_from_node(obj_type);
      }
      bytes = (unsigned char *) calloc((size_t) obj_size, 1);
      if (!bytes) {
         error_unreachable("out of memory");
      }
      if (!encode_init_const_int_value(&value, bytes, obj_size, obj_type)) {
         free(bytes);
         return NULL;
      }
      {
         const char *label = emit_data_literal_object(bytes, obj_size);
         free(bytes);
         return label;
      }
   }

   return NULL;
}

//! @brief Emit store label address to scratch for compile literal diagnostics or output files.
void emit_store_label_address_to_scratch(int dst_offset, int dst_size, const char *label) {
   if (!label || dst_size <= 0) {
      return;
   }
   emit(&es_code, "    lda #<%s\n", label);
   emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst_offset);
   if (dst_size > 1) {
      emit(&es_code, "    lda #>%s\n", label);
      emit_store_a_to_expr_address(compiler_scratch_active_symbol(), dst_offset + 1);
   }
   if (dst_size > 2) {
      emit_fill_scratch_bytes(dst_offset, 2, dst_size - 2, 0);
   }
}

//! @brief Size the transformed string payload and optional terminator for a byte array.
static int string_array_initializer_size(const ASTNode *type, const ASTNode *declarator,
                                         const ASTNode *literal) {
   if (declarator_array_count(declarator) <= 0 || declarator_pointer_depth(declarator) > 0 ||
       declarator_first_element_size(type, declarator) != 1) {
      return 0;
   }
   int extent = declarator_storage_size(type, declarator);
   if (extent <= 0) return 0;

   size_t length = literal->string_length;
   if (length > (size_t) extent) {
      error_user("[%s:%d.%d] string initializer has %zu bytes but the array holds only %d",
                 literal->file, literal->line, literal->column, length, extent);
   }
   return (int) length + (length < (size_t) extent);
}

//! @brief Emit a string initializer into compiler scratch.
bool emit_string_initializer_to_scratch(const ASTNode *type, const ASTNode *declarator,
                                        int base_offset, int total_size, const ASTNode *literal) {
   const char *text = literal->strval ? literal->strval : "";
   int copy_len = string_array_initializer_size(type, declarator, literal);
   if (copy_len > 0) {
      for (int i = 0; i < copy_len; i++) {
         emit(&es_code, "    lda #$%02x\n", (unsigned int) (unsigned char) text[i]);
         emit_store_a_to_expr_address(compiler_scratch_active_symbol(), base_offset + i);
      }
      return true;
   }
   if (declarator_pointer_depth(declarator) > 0 || (type && !strcmp(type_name_from_node(type), "*"))) {
       const char *label = remember_string_literal(literal);
      emit_store_label_address_to_scratch(base_offset, total_size > 0 ? total_size : declarator_storage_size(type, declarator), label);
      return true;
   }
   return false;
}

//! @brief Copy a string initializer into a zero-filled link-time buffer.
bool emit_string_initializer_bytes(unsigned char *buf, int buf_size, int base_offset,
                                   const ASTNode *type, const ASTNode *declarator,
                                   const ASTNode *literal) {
   const char *text = literal->strval ? literal->strval : "";
   int copy_len = string_array_initializer_size(type, declarator, literal);
   if (!buf || copy_len <= 0 || base_offset < 0 || base_offset > buf_size ||
       copy_len > buf_size - base_offset) {
      return false;
   }
   memcpy(buf + base_offset, text, (size_t) copy_len);
   return true;
}
