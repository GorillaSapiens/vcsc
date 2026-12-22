//! @file compiler/expropt.c
//! @brief Implements expression optimization for the VCSC compiler.
//! @ingroup compiler

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "ast.h"
#include "compile_declarator.h"
#include "compile_expr_info.h"
#include "expropt.h"
#include "check_stack.h"
#include "integer.h"
#include "messages.h"
#include "xray.h"

//! @brief Return whether int applies in expropt.
static bool is_int(ASTNode *node) {
   if (node && node->kind == AST_INTEGER) {
      if (node->count == 0) { // backtick casting is done on the processor
         return true;
      }
   }
   return false;
}

//! @brief Return whether lone expr applies in expropt.
static bool is_lone_expr(ASTNode *node) {
   if (!strcmp(node->name, "expr")) {
      if (node->count == 1) {
         if (is_int(node->children[0])) {
            return true;
         }
      }
   }
   return false;
}

//! @brief Return whether binary op applies in expropt.
static bool is_binary_op(ASTNode *node) {
   if (node->name[1] == 0 && NULL != strchr("+-*/%", node->name[0])) {
      if (node->count == 2) {
         if (is_lone_expr(node->children[0])) {
            node->children[0] = node->children[0]->children[0];
         }

         if (is_lone_expr(node->children[1])) {
            node->children[1] = node->children[1]->children[0];
         }

         if (is_int(node->children[0]) &&
             is_int(node->children[1])) {
            return true;
         }
      }
   }
   return false;
}

//! @brief Return whether unary op applies in expropt.
static bool is_unary_op(ASTNode *node) {
   if (node->name[1] == 0 && NULL != strchr("+-", node->name[0])) {
      if (node->count == 1) {
         if (is_lone_expr(node->children[0])) {
            node->children[0] = node->children[0]->children[0];
         }

         if (is_int(node->children[0])) {
            return true;
         }
      }
   }
   return false;
}

//! @brief Handle node truthy logic for expropt.
static bool node_truthy(ASTNode *node, bool *truthy) {
   if (!truthy) {
      return false;
   }
   while (node && node->count == 1 &&
          (!strcmp(node->name, "expr") ||
           !strcmp(node->name, "assign_expr") ||
           !strcmp(node->name, "initializer") ||
           !strcmp(node->name, "opt_expr"))) {
      node = node->children[0];
   }
   if (node && node->kind == AST_INTEGER && node->count == 0) {
      *truthy = parse_int(node->strval) != 0;
      return true;
   }
   return false;
}

//! @brief Handle handle binary plus logic for expropt.
static void handle_binary_plus(ASTNode **noderef) {
   ASTNode *node = *noderef;
   char buf[256];
   long long left = parse_int(node->children[0]->strval);
   long long right = parse_int(node->children[1]->strval);
   snprintf(buf, sizeof(buf), "%lld", left + right);
   *noderef = make_integer_leaf(strdup(buf));
}

//! @brief Handle handle unary plus logic for expropt.
static void handle_unary_plus(ASTNode **noderef) {
   *noderef = (*noderef)->children[0];
}

//! @brief Handle handle binary minus logic for expropt.
static void handle_binary_minus(ASTNode **noderef) {
   ASTNode *node = *noderef;
   char buf[256];
   long long left = parse_int(node->children[0]->strval);
   long long right = parse_int(node->children[1]->strval);
   snprintf(buf, sizeof(buf), "%lld", left - right);
   *noderef = make_integer_leaf(strdup(buf));
}

//! @brief Handle handle unary minus logic for expropt.
static void handle_unary_minus(ASTNode **noderef) {
   ASTNode *node = *noderef;
   ASTNode *operand = node->children[0];
   char buf[256];
   long long value = parse_int(operand->strval);
   snprintf(buf, sizeof(buf), "%lld", -value);
   ASTNode *literal = make_integer_leaf(strdup(buf));
   if (operand->file) {
      free((void *) literal->file);
      literal->file = strdup(operand->file);
   }
   literal->line = operand->line;
   literal->column = operand->column;
   *noderef = literal;
}

//! @brief Handle handle binary times logic for expropt.
static void handle_binary_times(ASTNode **noderef) {
   ASTNode *node = *noderef;
   char buf[256];
   long long left = parse_int(node->children[0]->strval);
   long long right = parse_int(node->children[1]->strval);
   snprintf(buf, sizeof(buf), "%lld", left * right);
   *noderef = make_integer_leaf(strdup(buf));
}

//! @brief Handle handle binary divide logic for expropt.
static void handle_binary_divide(ASTNode **noderef) {
   ASTNode *node = *noderef;
   char buf[256];
   long long left = parse_int(node->children[0]->strval);
   long long right = parse_int(node->children[1]->strval);
   if (right == 0) {
      error_user("integer divide by zero at [%s:%d.%d]", node->file, node->line, node->column);
   }
   snprintf(buf, sizeof(buf), "%lld", left / right);
   *noderef = make_integer_leaf(strdup(buf));
}

//! @brief Handle handle binary modulo logic for expropt.
static void handle_binary_modulo(ASTNode **noderef) {
   ASTNode *node = *noderef;
   char buf[256];
   long long left = parse_int(node->children[0]->strval);
   long long right = parse_int(node->children[1]->strval);
   if (right == 0) {
      error_user("integer modulo by zero at [%s:%d.%d]", node->file, node->line, node->column);
   }
   snprintf(buf, sizeof(buf), "%lld", left % right);
   *noderef = make_integer_leaf(strdup(buf));
}

//! @brief Handle expropt logic for expropt.
static void expropt(ASTNode **noderef) {
   check_stack();
   if (noderef == NULL) {
      return;
   }

   ASTNode *node = *noderef;

   if (*noderef == NULL) {
      return;
   }

   if (!strcmp(node->name, "&&") && node->count == 2) {
      bool truthy;

      expropt(&(node->children[0]));
      if (node_truthy(node->children[0], &truthy)) {
         if (!truthy) {
            *noderef = make_integer_leaf("0");
            return;
         }
         expropt(&(node->children[1]));
         if (node_truthy(node->children[1], &truthy)) {
            *noderef = make_integer_leaf(truthy ? "1" : "0");
         }
         return;
      }
      expropt(&(node->children[1]));
      return;
   }

   if (!strcmp(node->name, "||") && node->count == 2) {
      bool truthy;

      expropt(&(node->children[0]));
      if (node_truthy(node->children[0], &truthy)) {
         if (truthy) {
            *noderef = make_integer_leaf("1");
            return;
         }
         expropt(&(node->children[1]));
         if (node_truthy(node->children[1], &truthy)) {
            *noderef = make_integer_leaf(truthy ? "1" : "0");
         }
         return;
      }
      expropt(&(node->children[1]));
      return;
   }

   /* The shared detector and accessors own this shape.  This used to be a fourth
    * inline copy of the same test, including tolerance for a node named "?:" that
    * this grammar cannot produce. */
   /* The shared detector owns the shape, but collapsing a ternary is only valid when
    * the ternary IS this node.  The detector unwraps, and `case_choice` is one of the
    * wrappers unwrap_expr_node peels, so a `case choice' wrapper around a case-term
    * ternary also matches.  Replacing through that wrapper would put the selected
    * branch where the wrapper was, and the switch emitter identifies a case by
    * `strcmp(case_expr->name, "case_choice")' -- so the wrapper would stop looking like
    * a case choice and the direct dispatch path would be abandoned in favour of
    * runtime comparison.  That is a codegen regression, not a fold: the label was
    * still correct, just no longer constant.  The inline test this replaced did not
    * unwrap, which is why it never collapsed a wrapped ternary in the first place. */
   if (expr_is_ternary_node(node) && (ASTNode *) unwrap_expr_node(node) == node) {
      bool truthy;
      ASTNode *test = expr_ternary_test(node);
      ASTNode *iftrue = expr_ternary_true(node);
      ASTNode *iffalse = expr_ternary_false(node);

      expropt(&test);
      if (node_truthy(test, &truthy)) {
         ASTNode *selected = truthy ? iftrue : iffalse;
         expropt(&selected);
         if (is_int((ASTNode *) unwrap_expr_node(iftrue)) &&
             is_int((ASTNode *) unwrap_expr_node(iffalse))) {
            *noderef = selected;
            return;
         }
         /* A typed arm may set the result width even when it is dead.
            Defer selection to lowering, where both types are known. */
         node->children[1] = test;
         node->children[truthy ? 2 : 3] = selected;
         return;
      }
      expropt(&iftrue);
      expropt(&iffalse);
      return;
   }

   // binary operators
   if (is_binary_op(node)) {
      switch(node->name[0]) {
         case '+':
            handle_binary_plus(noderef);
            return;
         case '-':
            handle_binary_minus(noderef);
            return;
         case '*':
            handle_binary_times(noderef);
            return;
         case '/':
            handle_binary_divide(noderef);
            return;
         case '%':
            handle_binary_modulo(noderef);
            return;
      }
   }

   if (is_unary_op(node)) {
      switch(node->name[0]) {
         case '+':
            handle_unary_plus(noderef);
            return;
         case '-':
            handle_unary_minus(noderef);
            return;
      }
   }

   // everybody else
   for (int i = 0; i < node->count; i++) {
      expropt(&(node->children[i]));
   }
}

//! @brief Handle astcount logic for expropt.
static int astcount(ASTNode *node) {
   int ret = 0;

   if (node) {
      ret++; // for us

      for(int i = 0; i < node->count; i++) {
         ret += astcount(node->children[i]);
      }
   }

   return ret;
}

//! @brief Run the expropt stage of the compiler tool pipeline.
void do_expropt(void) {
   int before, after;
   int pre, post, passes = 0;

   if (get_xray(XRAY_EXPROPTONLY)) {
      before = astcount(root);
      parse_dump();
   }

   do {
      pre = astcount(root);
      passes++;
      expropt(&root);
      post = astcount(root);
   } while (pre != post);

   if (get_xray(XRAY_EXPROPTONLY)) {
      after = astcount(root);

      parse_dump();
      message("expropt: %d -> %d, %d passes\n", before, after, passes);
   }
}
