/* ---------- lexer.l ---------- */
%{
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "windows_compat.h" // treat this like a <> include

#include "ast.h"
#include "builtin.h"
#include "enumname.h"
#include "integer.h"
#include "lextern.h"
#include "main.h"
#include "md5seen.h"
#include "memname.h"
#include "messages.h"
#include "typename.h"
#include "xform.h"
#include "xray.h"

#include "parser.tab.h"

static int input(void);
static void yyunput(int c, char *buf_ptr);
static int alias_read_char(void);
static void alias_append_char(char **buf, size_t *len, size_t *cap, int c);

/* Assembly expression braces nest inside the compiler-owned outer block. */
static size_t asm_block_depth;
static int asm_block_line, asm_block_column;
static const char *asm_block_filename;

static char *canonicalize_filename(const char *filename)
{
#ifdef _WIN32
   char full[4096];
   if (_fullpath(full, filename, sizeof(full)))
      return strdup(full);
   return strdup(filename);
#else
   char *full = realpath(filename, NULL);
   return full ? full : strdup(filename);
#endif
}

#define MAX_INCLUDE_DEPTH 32
#define MAX_ALIAS_DEPTH 128

char *root_filename = "<stdin>";
char *current_filename = "<stdin>";
char *yyfilename = "<stdin>";
int yycolumn = 1;

typedef struct FileContext {
   FILE *file;
   char *filename;
   char *canonical_filename;
   char *saved_filename;
   int lineno;
   int column;
   int start;
   int cond_depth;
   YY_BUFFER_STATE buffer;
   int is_template;
   int owns_template_context;
   char *saved_template_instance;
   char *saved_template_invoke_file;
   int saved_template_invoke_line;
   int saved_template_invoke_column;
   struct InstantiationContext *saved_instantiation_context;
} FileContext;

#define MAX_INSTANTIATION_ARGUMENTS 64
#define MAX_INSTANTIATION_PARAMETERS 64

typedef struct InstantiationArgument {
   char *name;
   char *value;
   int declared;
} InstantiationArgument;

typedef struct InstantiationParameter {
   char *name;
   char *value;
   int required;
   int supplied;
   int used;
} InstantiationParameter;

typedef struct InstantiationContext {
   InstantiationArgument arguments[MAX_INSTANTIATION_ARGUMENTS];
   int argument_count;
   InstantiationParameter parameters[MAX_INSTANTIATION_PARAMETERS];
   int parameter_count;
} InstantiationContext;

typedef struct AliasContext {
   int alias_index;
   int local_owner_depth;
   int local_param_index;
   char *virtual_filename;
   char *saved_filename;
   int lineno;
   int column;
   int start;
   int cond_depth;
   YY_BUFFER_STATE buffer;
   const char **local_names;
   char **local_values;
   int local_count;
} AliasContext;

static FileContext file_stack[MAX_INCLUDE_DEPTH];
static int file_stack_top = -1;
static char *current_template_instance = NULL;
static char *current_template_invoke_file = NULL;
static InstantiationContext *current_instantiation_context = NULL;
static int expect_instantiation_instance = 0;
static int expect_instantiation_parameter_name = 0;
static char *pending_instantiation_arg_names[MAX_INSTANTIATION_ARGUMENTS];
static char *pending_instantiation_arg_values[MAX_INSTANTIATION_ARGUMENTS];
static int pending_instantiation_arg_count = 0;
static int current_template_invoke_line = 0;
static int current_template_invoke_column = 0;
static AliasContext alias_stack[MAX_ALIAS_DEPTH];
static int alias_stack_top = -1;
static int cond_stack_top = -1;
static void pp_require_balanced_at_eof(int saved_depth, const char *context_name);
static int lexer_column_width(const char *text, int len);

static const char *pp_error_filename = NULL;
static const char *pp_error_text = NULL;
static int pp_error_line = 0;
static int pp_error_column = 0;

typedef struct LexerTokenLocation {
   const char *token;
   char *source_spelling;
   char *original_spelling;
   char *filename;
   int line;
   int column;
   char *template_instance;
   char *template_invoke_file;
   int template_invoke_line;
   int template_invoke_column;
   bool direct_template_source;
} LexerTokenLocation;

static LexerTokenLocation *lexer_token_locations = NULL;
static size_t lexer_token_location_count = 0;
static size_t lexer_token_location_cap = 0;

static void lexer_register_token_location(const char *token, const char *source_spelling,
                                          const char *original_spelling) {
   if (!token) {
      return;
   }
   if (lexer_token_location_count == lexer_token_location_cap) {
      lexer_token_location_cap = lexer_token_location_cap ? lexer_token_location_cap * 2 : 128;
      lexer_token_locations = realloc(lexer_token_locations, lexer_token_location_cap * sizeof(*lexer_token_locations));
      if (!lexer_token_locations) {
         fprintf(stderr, "out of memory\n");
         exit(1);
      }
   }
   lexer_token_locations[lexer_token_location_count].token = token;
   lexer_token_locations[lexer_token_location_count].source_spelling =
      strdup(source_spelling ? source_spelling : token);
   lexer_token_locations[lexer_token_location_count].original_spelling =
      strdup(original_spelling ? original_spelling :
             (source_spelling ? source_spelling : token));
   lexer_token_locations[lexer_token_location_count].filename = strdup(current_filename ? current_filename : "<stdin>");
   lexer_token_locations[lexer_token_location_count].line = yylloc.first_line;
   lexer_token_locations[lexer_token_location_count].column = yylloc.first_column;
   lexer_token_locations[lexer_token_location_count].template_instance =
      current_template_instance ? strdup(current_template_instance) : NULL;
   lexer_token_locations[lexer_token_location_count].template_invoke_file =
      current_template_invoke_file ? strdup(current_template_invoke_file) : NULL;
   lexer_token_locations[lexer_token_location_count].template_invoke_line = current_template_invoke_line;
   lexer_token_locations[lexer_token_location_count].template_invoke_column = current_template_invoke_column;
   lexer_token_locations[lexer_token_location_count].direct_template_source =
      file_stack_top >= 0 && file_stack[file_stack_top].is_template;
   lexer_token_location_count++;
}

int lexer_lookup_token_location(const char *token, const char **filename, int *line, int *column,
                                const char **template_instance,
                                const char **template_invoke_file,
                                int *template_invoke_line,
                                int *template_invoke_column) {
   if (!token) {
      return 0;
   }
   for (size_t i = lexer_token_location_count; i > 0; i--) {
      LexerTokenLocation *loc = &lexer_token_locations[i - 1];
      if (loc->token == token) {
         if (filename) *filename = loc->filename;
         if (line) *line = loc->line;
         if (column) *column = loc->column;
         if (template_instance) *template_instance = loc->template_instance;
         if (template_invoke_file) *template_invoke_file = loc->template_invoke_file;
         if (template_invoke_line) *template_invoke_line = loc->template_invoke_line;
         if (template_invoke_column) *template_invoke_column = loc->template_invoke_column;
         return 1;
      }
   }
   return 0;
}

const char *lexer_token_source_spelling(const char *token) {
   if (!token)
      return NULL;
   for (size_t i = lexer_token_location_count; i > 0; i--) {
      LexerTokenLocation *loc = &lexer_token_locations[i - 1];
      if (loc->token == token)
         return loc->source_spelling;
   }
   return NULL;
}

const char *lexer_token_original_spelling(const char *token) {
   if (!token)
      return NULL;
   for (size_t i = lexer_token_location_count; i > 0; i--) {
      LexerTokenLocation *loc = &lexer_token_locations[i - 1];
      if (loc->token == token)
         return loc->original_spelling;
   }
   return NULL;
}

bool lexer_token_is_direct_template_source(const char *token) {
   if (!token)
      return false;
   for (size_t i = lexer_token_location_count; i > 0; i--) {
      LexerTokenLocation *loc = &lexer_token_locations[i - 1];
      if (loc->token == token)
         return loc->direct_template_source;
   }
   return false;
}

static void lexer_set_error_location(const char *filename, int line, int column, const char *near) {
   message_set_location(filename ? filename : current_filename, line, column < 1 ? 1 : column, near);
}

static void lexer_set_error_here(void) {
   lexer_set_error_location(current_filename, yylloc.first_line, yylloc.first_column, yytext);
}

static void lexer_set_runtime_error_location(const char *near) {
   lexer_set_error_location(current_filename, yylineno, yycolumn, near);
}

static void pp_set_error_base(const char *text) {
   pp_error_filename = current_filename;
   pp_error_text = text;
   pp_error_line = yylloc.first_line;
   pp_error_column = yylloc.first_column;
}

static void pp_set_error_location(const char *p) {
   const char *near;
   uintptr_t base;
   uintptr_t end;
   uintptr_t at;

   if (!pp_error_text) {
      lexer_set_runtime_error_location(p);
      return;
   }

   near = p ? p : pp_error_text;
   while (*near && *near != '\n' && isspace((unsigned char)*near)) {
      near++;
   }

   /* Conditional aliases are evaluated from their own rhs buffers.  Only
      apply a pointer offset when the error really points into the directive
      text; unrelated buffers would produce garbage columns. */
   base = (uintptr_t)pp_error_text;
   end = base + strlen(pp_error_text);
   at = (uintptr_t)near;
   if (at < base || at > end) {
      lexer_set_error_location(pp_error_filename, pp_error_line, pp_error_column, near);
      return;
   }

   lexer_set_error_location(pp_error_filename,
                            pp_error_line,
                            pp_error_column + (int) (near - pp_error_text),
                            near);
}

#define LEX_ERROR_HERE(...) do { lexer_set_error_here(); error_user(__VA_ARGS__); } while (0)
#define LEX_RUNTIME_ERROR(near, ...) do { lexer_set_runtime_error_location(near); error_user(__VA_ARGS__); } while (0)
#define PP_ERROR_AT(ptr, ...) do { pp_set_error_location(ptr); error_user(__VA_ARGS__); } while (0)

#define YY_USER_ACTION \
   yyfilename = current_filename; \
   yylloc.first_line = yylineno; \
   yylloc.first_column = yycolumn; \
   yylloc.last_line = yylineno; \
   yycolumn += lexer_column_width(yytext, yyleng); \
   yylloc.last_column = yycolumn;

static int push_file_internal(const char *filename,
                              const char *template_instance,
                              const char *invoke_file,
                              int invoke_line,
                              int invoke_column,
                              int arg_count,
                              const char **arg_names,
                              const char **arg_values) {
   int is_template = template_instance && *template_instance;

   if (file_stack_top + 1 >= MAX_INCLUDE_DEPTH) {
      lexer_set_error_location(current_filename, yylloc.first_line, yylloc.first_column, filename);
      error_user("source nesting too deep");
      return -1;
   }

   filename = search_includes(filename);
   char *canonical_filename = canonicalize_filename(filename);

   if (is_template) {
      for (int i = 0; i <= file_stack_top; i++) {
         if (file_stack[i].is_template &&
             !strcmp(file_stack[i].canonical_filename, canonical_filename)) {
            lexer_set_error_location(invoke_file ? invoke_file : current_filename,
                                     invoke_line, invoke_column, filename);
            free(canonical_filename);
            error_user("recursive instantiation of '%s'", filename);
            return -1;
         }
      }
   }

   FILE *f = fopen(filename, "r");
   if (!f) {
      lexer_set_error_location(current_filename, yylloc.first_line, yylloc.first_column, filename);
      free(canonical_filename);
      error_user("cannot open %s file: %s", is_template ? "instantiated source" : "include", filename);
      return -1;
   }

   if (!is_template && md5seen(filename, f)) {
      fclose(f);
      free(canonical_filename);
      return 0;
   }

   file_stack_top++;
   file_stack[file_stack_top].file = f;
   file_stack[file_stack_top].filename = strdup(filename);
   file_stack[file_stack_top].canonical_filename = canonical_filename;
   file_stack[file_stack_top].saved_filename = current_filename;
   file_stack[file_stack_top].lineno = yylineno;
   file_stack[file_stack_top].column = yycolumn;
   file_stack[file_stack_top].start = YY_START;
   file_stack[file_stack_top].cond_depth = cond_stack_top;
   file_stack[file_stack_top].buffer = YY_CURRENT_BUFFER;
   file_stack[file_stack_top].is_template = is_template;
   file_stack[file_stack_top].owns_template_context = is_template;
   file_stack[file_stack_top].saved_template_instance = current_template_instance;
   file_stack[file_stack_top].saved_template_invoke_file = current_template_invoke_file;
   file_stack[file_stack_top].saved_template_invoke_line = current_template_invoke_line;
   file_stack[file_stack_top].saved_template_invoke_column = current_template_invoke_column;
   file_stack[file_stack_top].saved_instantiation_context = current_instantiation_context;

   if (is_template) {
      if (arg_count < 0 || arg_count > MAX_INSTANTIATION_ARGUMENTS) {
         lexer_set_error_location(invoke_file ? invoke_file : current_filename,
                                  invoke_line, invoke_column, template_instance);
         error_user("too many instantiation arguments (maximum %d)", MAX_INSTANTIATION_ARGUMENTS);
         return -1;
      }
      current_template_instance = strdup(template_instance);
      current_template_invoke_file = strdup(invoke_file ? invoke_file : current_filename);
      current_template_invoke_line = invoke_line;
      current_template_invoke_column = invoke_column;
      current_instantiation_context = calloc(1, sizeof(*current_instantiation_context));
      if (!current_instantiation_context)
         error_unreachable("out of memory creating instantiation context");
      current_instantiation_context->argument_count = arg_count;
      for (int i = 0; i < arg_count; i++) {
         for (int j = 0; j < i; j++) {
            if (!strcmp(arg_names[i], arg_names[j])) {
               lexer_set_error_location(current_template_invoke_file, invoke_line, invoke_column, arg_names[i]);
               error_user("duplicate instantiation argument '%s'", arg_names[i]);
               return -1;
            }
         }
         current_instantiation_context->arguments[i].name = strdup(arg_names[i]);
         current_instantiation_context->arguments[i].value = strdup(arg_values[i]);
         if (!current_instantiation_context->arguments[i].name || !current_instantiation_context->arguments[i].value)
            error_unreachable("out of memory copying instantiation argument");
      }
   }

   YY_BUFFER_STATE new_buffer = yy_create_buffer(f, YY_BUF_SIZE);
   yy_switch_to_buffer(new_buffer);

   BEGIN(0);
   yylineno = 1;
   yycolumn = 1;
   current_filename = file_stack[file_stack_top].filename;
   return 0;
}

int push_file(const char *filename) {
   return push_file_internal(filename, NULL, NULL, 0, 0, 0, NULL, NULL);
}

static void clear_pending_instantiation_arguments(void) {
   for (int i = 0; i < pending_instantiation_arg_count; i++) {
      free(pending_instantiation_arg_names[i]);
      free(pending_instantiation_arg_values[i]);
      pending_instantiation_arg_names[i] = NULL;
      pending_instantiation_arg_values[i] = NULL;
   }
   pending_instantiation_arg_count = 0;
}

int push_instantiated_file(const char *filename, const char *instance,
                           const char *invoke_file, int invoke_line, int invoke_column) {
   const char *names[MAX_INSTANTIATION_ARGUMENTS];
   const char *values[MAX_INSTANTIATION_ARGUMENTS];
   int count = pending_instantiation_arg_count;
   int rc;
   for (int i = 0; i < count; i++) {
      names[i] = pending_instantiation_arg_names[i];
      values[i] = pending_instantiation_arg_values[i];
   }
   rc = push_file_internal(filename, instance, invoke_file, invoke_line, invoke_column,
                           count, names, values);
   clear_pending_instantiation_arguments();
   return rc;
}

static InstantiationArgument *find_instantiation_argument(const char *name) {
   if (!current_instantiation_context || !name)
      return NULL;
   for (int i = 0; i < current_instantiation_context->argument_count; i++) {
      if (!strcmp(current_instantiation_context->arguments[i].name, name))
         return &current_instantiation_context->arguments[i];
   }
   return NULL;
}

static InstantiationParameter *find_instantiation_parameter(const char *name) {
   if (!current_instantiation_context || !name)
      return NULL;
   for (int i = 0; i < current_instantiation_context->parameter_count; i++) {
      if (!strcmp(current_instantiation_context->parameters[i].name, name))
         return &current_instantiation_context->parameters[i];
   }
   return NULL;
}

int lexer_declare_instantiation_parameter(const char *name, const char *default_value,
                                          const char *decl_file, int decl_line, int decl_column) {
   InstantiationArgument *arg;
   InstantiationParameter *param;

   if (!current_instantiation_context || file_stack_top < 0 || !file_stack[file_stack_top].is_template) {
      lexer_set_error_location(decl_file ? decl_file : current_filename, decl_line, decl_column, name);
      error_user("'parameter' declarations are only allowed directly in an instantiated source file");
      return -1;
   }
   if (find_instantiation_parameter(name)) {
      lexer_set_error_location(decl_file ? decl_file : current_filename, decl_line, decl_column, name);
      error_user("duplicate instantiation parameter '%s'", name);
      return -1;
   }
   if (current_instantiation_context->parameter_count >= MAX_INSTANTIATION_PARAMETERS) {
      lexer_set_error_location(decl_file ? decl_file : current_filename, decl_line, decl_column, name);
      error_user("too many instantiation parameters (maximum %d)", MAX_INSTANTIATION_PARAMETERS);
      return -1;
   }

   arg = find_instantiation_argument(name);
   param = &current_instantiation_context->parameters[current_instantiation_context->parameter_count++];
   memset(param, 0, sizeof(*param));
   param->name = strdup(name);
   param->required = default_value == NULL;
   param->supplied = arg != NULL;
   param->value = strdup(arg ? arg->value : (default_value ? default_value : ""));
   if (!param->name || !param->value)
      error_unreachable("out of memory declaring instantiation parameter");
   if (arg)
      arg->declared = 1;

   if (param->required && !param->supplied) {
      lexer_set_error_location(current_template_invoke_file, current_template_invoke_line,
                               current_template_invoke_column, name);
      error_user("missing required instantiation argument '%s'", name);
      return -1;
   }
   return 0;
}

static const char *instantiation_parameter_value_for_source(const char *source) {
   InstantiationParameter *param;
   const char *name;
   if (!source || !current_instantiation_context)
      return NULL;
   name = !strncmp(source, "TEMPLATE_", 9) ? source + 9 : source;
   param = find_instantiation_parameter(name);
   if (!param)
      return NULL;
   param->used = 1;
   return param->value;
}

static void validate_instantiation_arguments(void) {
   if (!current_instantiation_context)
      return;
   for (int i = 0; i < current_instantiation_context->argument_count; i++) {
      InstantiationArgument *arg = &current_instantiation_context->arguments[i];
      if (!arg->declared) {
         lexer_set_error_location(current_template_invoke_file, current_template_invoke_line,
                                  current_template_invoke_column, arg->name);
         error_user("unrecognized instantiation argument '%s'", arg->name);
      }
   }
}

static void free_instantiation_context(InstantiationContext *ctx) {
   if (!ctx) return;
   for (int i = 0; i < ctx->argument_count; i++) {
      free(ctx->arguments[i].name);
      free(ctx->arguments[i].value);
   }
   for (int i = 0; i < ctx->parameter_count; i++) {
      free(ctx->parameters[i].name);
      free(ctx->parameters[i].value);
   }
   free(ctx);
}

const char *lexer_current_template_instance(void) {
   return current_template_instance;
}

const char *lexer_current_template_invoke_file(void) {
   return current_template_invoke_file;
}

int lexer_current_template_invoke_line(void) {
   return current_template_invoke_line;
}

int lexer_current_template_invoke_column(void) {
   return current_template_invoke_column;
}

void pop_file() {
   FileContext *ctx;

   if (file_stack_top < 0) return;
   ctx = &file_stack[file_stack_top];
   pp_require_balanced_at_eof(ctx->cond_depth,
                              current_filename ? current_filename : "file");
   fclose(ctx->file);
   free(ctx->filename);
   free(ctx->canonical_filename);
   yy_delete_buffer(YY_CURRENT_BUFFER);
   yy_switch_to_buffer(ctx->buffer);
   yylineno = ctx->lineno;
   yycolumn = ctx->column;
   current_filename = ctx->saved_filename;
   BEGIN(ctx->start);

   if (ctx->owns_template_context) {
      validate_instantiation_arguments();
      free(current_template_instance);
      free(current_template_invoke_file);
      free_instantiation_context(current_instantiation_context);
   }
   current_template_instance = ctx->saved_template_instance;
   current_template_invoke_file = ctx->saved_template_invoke_file;
   current_template_invoke_line = ctx->saved_template_invoke_line;
   current_template_invoke_column = ctx->saved_template_invoke_column;
   current_instantiation_context = ctx->saved_instantiation_context;
   file_stack_top--;
}

static char *strip_underscores(const char *p) {
   if (!p) {
      return NULL;
   }

   char *ret = (char *) malloc (strlen(p) + 1);
   char *q = ret;

   while (*p) {
      if (*p != '_') {
         *q++ = *p++;
      }
      else {
         p++;
      }
   }
   *q = 0;

   return ret;
}

//! @brief Normalize visual binary digits before the parser sees an integer.
static char *normalize_integer_literal(const char *p) {
   char *ret = strip_underscores(p);

   if (ret && ret[0] == '0' && (ret[1] == 'b' || ret[1] == 'B')) {
      for (char *q = ret + 2; *q; q++) {
         if (*q == '.') {
            *q = '0';
         }
         else if (*q == 'x' || *q == 'X') {
            *q = '1';
         }
      }
   }

   return ret;
}

static int instantiation_name_start(unsigned char c) {
   return c == '_' || isalpha(c) || c >= 0x80;
}

static int instantiation_name_char(unsigned char c) {
   return c == '_' || isalnum(c) || c >= 0x80;
}

static int instantiation_digits_valid(const char *p, int (*digit_ok)(int)) {
   int saw_digit = 0;
   int previous_underscore = 0;
   if (!p || !*p) return 0;
   for (; *p; p++) {
      unsigned char c = (unsigned char)*p;
      if (c == '_') {
         if (!saw_digit || previous_underscore || p[1] == 0) return 0;
         previous_underscore = 1;
         continue;
      }
      if (!digit_ok(c)) return 0;
      saw_digit = 1;
      previous_underscore = 0;
   }
   return saw_digit && !previous_underscore;
}

static int digit_hex(int c) { return isxdigit((unsigned char)c) != 0; }
static int digit_dec(int c) { return c >= '0' && c <= '9'; }
static int digit_oct(int c) { return c >= '0' && c <= '7'; }
static int digit_bin_visual(int c) {
   return c == '0' || c == '1' || c == '.' || c == 'x' || c == 'X';
}

static int instantiation_integer_literal_valid(const char *text) {
   if (!text || !*text) return 0;
   if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
      return instantiation_digits_valid(text + 2, digit_hex);
   if (text[0] == '0' && (text[1] == 'b' || text[1] == 'B'))
      return instantiation_digits_valid(text + 2, digit_bin_visual);
   if (text[0] == '0') {
      if (text[1] == 0) return 1;
      return instantiation_digits_valid(text + 1, digit_oct);
   }
   if (text[0] < '1' || text[0] > '9') return 0;
   return instantiation_digits_valid(text, digit_dec);
}

static char *trim_instantiation_field(char *text) {
   char *end;
   while (*text && isspace((unsigned char)*text)) text++;
   end = text + strlen(text);
   while (end > text && isspace((unsigned char)end[-1])) end--;
   *end = 0;
   return text;
}

static void parse_instantiation_argument_text(char *text) {
   char *cursor = text;
   clear_pending_instantiation_arguments();
   for (;;) {
      char *segment;
      char *comma;
      char *assign;
      char *name;
      char *value;
      char *normalized;
      size_t name_len;

      while (*cursor && isspace((unsigned char)*cursor)) cursor++;
      if (!*cursor) return;
      segment = cursor;
      comma = strchr(cursor, ',');
      if (comma) {
         *comma = 0;
         cursor = comma + 1;
      }
      else {
         cursor += strlen(cursor);
      }
      segment = trim_instantiation_field(segment);
      if (!*segment)
         LEX_RUNTIME_ERROR(NULL, "empty instantiation argument");
      assign = strstr(segment, ":=");
      if (!assign || strstr(assign + 2, ":=") || strchr(segment, '=') != assign + 1)
         LEX_RUNTIME_ERROR(NULL, "instantiation argument must be written name:=integer");
      *assign = 0;
      name = trim_instantiation_field(segment);
      value = trim_instantiation_field(assign + 2);
      name_len = strlen(name);
      if (!name_len || !instantiation_name_start((unsigned char)name[0]))
         LEX_RUNTIME_ERROR(NULL, "invalid instantiation argument name '%s'", name);
      for (size_t i = 1; i < name_len; i++) {
         if (!instantiation_name_char((unsigned char)name[i]))
            LEX_RUNTIME_ERROR(NULL, "invalid instantiation argument name '%s'", name);
      }
      if (!instantiation_integer_literal_valid(value))
         LEX_RUNTIME_ERROR(NULL, "instantiation argument '%s' requires an integer literal", name);
      if (pending_instantiation_arg_count >= MAX_INSTANTIATION_ARGUMENTS)
         LEX_RUNTIME_ERROR(NULL, "too many instantiation arguments (maximum %d)", MAX_INSTANTIATION_ARGUMENTS);
      normalized = normalize_integer_literal(value);
      if (!normalized)
         error_unreachable("out of memory normalizing instantiation argument");
      pending_instantiation_arg_names[pending_instantiation_arg_count] = strdup(name);
      pending_instantiation_arg_values[pending_instantiation_arg_count] = normalized;
      if (!pending_instantiation_arg_names[pending_instantiation_arg_count])
         error_unreachable("out of memory copying instantiation argument name");
      pending_instantiation_arg_count++;
   }
}

static void collect_optional_instantiation_arguments(void) {
   char *text = NULL;
   size_t len = 0;
   size_t cap = 0;
   int c;

   clear_pending_instantiation_arguments();
   do {
      c = alias_read_char();
   } while (c != EOF && c != '\n' && isspace((unsigned char)c));

   if (c != '(') {
      if (c != EOF) {
         unput(c);
         if (c == '\n') {
            yylineno--;
            yycolumn = 1;
         }
         else {
            yycolumn--;
         }
      }
      return;
   }

   for (;;) {
      c = alias_read_char();
      if (c == EOF)
         LEX_RUNTIME_ERROR(NULL, "unterminated instantiation argument list");
      if (c == ')')
         break;
      alias_append_char(&text, &len, &cap, c);
   }
   if (!text) text = strdup("");
   parse_instantiation_argument_text(text);
   free(text);
}

//! @brief Issue a useful diagnostic for a malformed visual binary literal.
static void reject_bad_binary_literal(const char *p) {
   const char *q = p + 2;
   int previous_underscore = 0;

   if (!*q) {
      LEX_ERROR_HERE("binary literal '%s' has no digits", p);
      return;
   }

   for (; *q; q++) {
      if (*q == '_') {
         if (q == p + 2 || previous_underscore || q[1] == 0) {
            LEX_ERROR_HERE("invalid underscore placement in binary literal '%s'", p);
            return;
         }
         previous_underscore = 1;
         continue;
      }

      previous_underscore = 0;
      if (*q != '0' && *q != '1' && *q != '.' && *q != 'x' && *q != 'X') {
         LEX_ERROR_HERE("character '%c' in binary literal '%s' is not a valid binary digit", *q, p);
         return;
      }
   }

   LEX_ERROR_HERE("invalid binary literal '%s'", p);
}

static int identifier_utf8_decode_one(const unsigned char *s, size_t len, size_t *advance, unsigned int *codepoint) {
   unsigned char c0;
   unsigned char c1;
   unsigned char c2;
   unsigned char c3;

   if (!s || len == 0 || !advance || !codepoint) {
      return 0;
   }

   c0 = s[0];
   if (c0 < 0x80) {
      *advance = 1;
      *codepoint = c0;
      return 1;
   }

   if (c0 >= 0xc2 && c0 <= 0xdf) {
      if (len < 2) return 0;
      c1 = s[1];
      if ((c1 & 0xc0) != 0x80) return 0;
      *advance = 2;
      *codepoint = ((unsigned int)(c0 & 0x1f) << 6) | (unsigned int)(c1 & 0x3f);
      return 1;
   }

   if (c0 >= 0xe0 && c0 <= 0xef) {
      if (len < 3) return 0;
      c1 = s[1];
      c2 = s[2];
      if ((c2 & 0xc0) != 0x80) return 0;
      if (c0 == 0xe0) {
         if (c1 < 0xa0 || c1 > 0xbf) return 0;
      }
      else if (c0 == 0xed) {
         if (c1 < 0x80 || c1 > 0x9f) return 0;
      }
      else if ((c1 & 0xc0) != 0x80) {
         return 0;
      }
      *advance = 3;
      *codepoint = ((unsigned int)(c0 & 0x0f) << 12) |
                   ((unsigned int)(c1 & 0x3f) << 6) |
                   (unsigned int)(c2 & 0x3f);
      return 1;
   }

   if (c0 >= 0xf0 && c0 <= 0xf4) {
      if (len < 4) return 0;
      c1 = s[1];
      c2 = s[2];
      c3 = s[3];
      if ((c2 & 0xc0) != 0x80 || (c3 & 0xc0) != 0x80) return 0;
      if (c0 == 0xf0) {
         if (c1 < 0x90 || c1 > 0xbf) return 0;
      }
      else if (c0 == 0xf4) {
         if (c1 < 0x80 || c1 > 0x8f) return 0;
      }
      else if ((c1 & 0xc0) != 0x80) {
         return 0;
      }
      *advance = 4;
      *codepoint = ((unsigned int)(c0 & 0x07) << 18) |
                   ((unsigned int)(c1 & 0x3f) << 12) |
                   ((unsigned int)(c2 & 0x3f) << 6) |
                   (unsigned int)(c3 & 0x3f);
      return 1;
   }

   return 0;
}

static int lexer_column_width(const char *text, int len) {
   int width = 0;

   for (int i = 0; i < len; ) {
      unsigned char c = (unsigned char) text[i];
      size_t advance = 0;
      unsigned int cp = 0;

      if (c < 0x80) {
         width++;
         i++;
         continue;
      }

      if (identifier_utf8_decode_one((const unsigned char *)text + i, (size_t)(len - i), &advance, &cp)) {
         (void)cp;
         width++;
         i += (int)advance;
      }
      else {
         width++;
         i++;
      }
   }

   return width;
}

static int identifier_utf8_column_offset(size_t byte_offset) {
   int col = 0;
   size_t len = strlen(yytext);

   for (size_t i = 0; i < len && i < byte_offset; ) {
      unsigned char c = (unsigned char) yytext[i];
      size_t advance = 0;
      unsigned int cp = 0;

      if (c < 0x80) {
         col++;
         i++;
      }
      else if (identifier_utf8_decode_one((const unsigned char *)yytext + i, len - i, &advance, &cp)) {
         (void)cp;
         col++;
         i += advance;
      }
      else {
         break;
      }
   }

   return col;
}

static void identifier_utf8_error_at(size_t offset) {
   lexer_set_error_location(current_filename,
                            yylloc.first_line,
                            yylloc.first_column + identifier_utf8_column_offset(offset),
                            yytext + offset);
   error_user("invalid UTF-8 in identifier");
}

static char *mangle_identifier_utf8_or_die(const char *text) {
   size_t len;
   size_t cap;
   size_t out_len = 0;
   char *out;

   if (!text) {
      return NULL;
   }

   len = strlen(text);
   cap = len * 12 + 1;
   out = (char *) malloc(cap);
   if (!out) {
      error_unreachable("out of memory");
   }

   for (size_t i = 0; i < len; ) {
      unsigned char c = (unsigned char) text[i];
      size_t advance = 0;
      unsigned int cp = 0;

      if (c < 0x80) {
         out[out_len++] = (char) c;
         i++;
         continue;
      }

      if (!identifier_utf8_decode_one((const unsigned char *)text + i, len - i, &advance, &cp)) {
         free(out);
         identifier_utf8_error_at(i);
      }

      if (cp <= 0xffff) {
         out_len += (size_t) snprintf(out + out_len, cap - out_len, "?u%04X?", cp);
      }
      else {
         out_len += (size_t) snprintf(out + out_len, cap - out_len, "?u%08X?", cp);
      }
      i += advance;
   }

   out[out_len] = 0;
   return out;
}



static int pp_is_ident_start(unsigned char c);
static int pp_is_ident_char(unsigned char c);

//! @brief Rewrite one complete source identifier under the active template instance.
static char *template_rewrite_identifier_source(const char *source) {
   size_t instance_len;
   const char *suffix;
   char *out;

   if (!source)
      return NULL;
   if (!current_template_instance ||
       (strcmp(source, "TEMPLATE") && strncmp(source, "TEMPLATE_", 9)))
      return strdup(source);
   {
      const char *parameter_value = instantiation_parameter_value_for_source(source);
      if (parameter_value)
         return strdup(parameter_value);
   }

   suffix = !strcmp(source, "TEMPLATE") ? "" : source + strlen("TEMPLATE");
   instance_len = strlen(current_template_instance);
   out = (char *)malloc(instance_len + strlen(suffix) + 1);
   if (!out)
      error_unreachable("out of memory rewriting template identifier");
   memcpy(out, current_template_instance, instance_len);
   strcpy(out + instance_len, suffix);
   return out;
}

//! @brief Append bytes to a dynamically grown template-rewrite buffer.
static void template_rewrite_append(char **buf, size_t *len, size_t *cap,
                                    const char *text, size_t text_len) {
   size_t needed = *len + text_len + 1;
   if (needed > *cap) {
      size_t grown_cap = *cap ? *cap : 128;
      while (grown_cap < needed) grown_cap *= 2;
      char *grown = realloc(*buf, grown_cap);
      if (!grown) {
         free(*buf);
         error_unreachable("out of memory rewriting template text");
      }
      *buf = grown;
      *cap = grown_cap;
   }
   memcpy(*buf + *len, text, text_len);
   *len += text_len;
   (*buf)[*len] = 0;
}

//! @brief Rewrite template-owned identifiers in inline assembly and mangle UTF-8 names.
static char *template_rewrite_inline_asm_text(const char *text) {
   const char *p = text;
   char *out = NULL;
   size_t out_len = 0;
   size_t out_cap = 0;
   char quote = 0;

   if (!text || !current_template_instance)
      return strdup(text ? text : "");

   while (*p) {
      if (quote) {
         template_rewrite_append(&out, &out_len, &out_cap, p, 1);
         if (*p == '\\' && p[1]) {
            p++;
            template_rewrite_append(&out, &out_len, &out_cap, p, 1);
         }
         else if (*p == quote) {
            quote = 0;
         }
         p++;
         continue;
      }
      if (*p == '\'' || *p == '"') {
         quote = *p;
         template_rewrite_append(&out, &out_len, &out_cap, p, 1);
         p++;
         continue;
      }
      if (pp_is_ident_start((unsigned char)*p)) {
         const char *start = p++;
         char *source;
         char *rewritten;
         char *mangled;
         while (*p && pp_is_ident_char((unsigned char)*p)) p++;
         source = strndup(start, (size_t)(p - start));
         if (!strcmp(source, "TEMPLATE") || !strncmp(source, "TEMPLATE_", 9)) {
            const char *parameter_value = instantiation_parameter_value_for_source(source);
            if (parameter_value) {
               template_rewrite_append(&out, &out_len, &out_cap, parameter_value, strlen(parameter_value));
            }
            else {
               rewritten = template_rewrite_identifier_source(source);
               mangled = mangle_identifier_utf8_or_die(rewritten);
               template_rewrite_append(&out, &out_len, &out_cap, mangled, strlen(mangled));
               free(mangled);
               free(rewritten);
            }
         }
         else {
            template_rewrite_append(&out, &out_len, &out_cap, source, strlen(source));
         }
         free(source);
         continue;
      }
      template_rewrite_append(&out, &out_len, &out_cap, p, 1);
      p++;
   }

   return out ? out : strdup(text);
}

//! @brief Rewrite template identifiers in source text while preserving quoted text.
static char *template_rewrite_identifier_text(const char *text) {
   size_t cap;
   size_t out_len = 0;
   size_t i = 0;
   char *out;
   char quote = 0;
   int escaped = 0;

   if (!text || !current_template_instance)
      return strdup(text ? text : "");
   cap = strlen(text) + strlen(current_template_instance) + 32;
   out = (char *)malloc(cap);
   if (!out)
      error_unreachable("out of memory rewriting template text");

   while (text[i]) {
      unsigned char ch = (unsigned char)text[i];
      if (quote) {
         if (out_len + 2 >= cap) {
            cap *= 2;
            out = (char *)realloc(out, cap);
            if (!out) error_unreachable("out of memory rewriting template text");
         }
         out[out_len++] = text[i++];
         if (escaped) escaped = 0;
         else if (ch == '\\') escaped = 1;
         else if (ch == (unsigned char)quote) quote = 0;
         continue;
      }
      if (ch == '\'' || ch == '"') {
         quote = (char)ch;
         if (out_len + 2 >= cap) {
            cap *= 2;
            out = (char *)realloc(out, cap);
            if (!out) error_unreachable("out of memory rewriting template text");
         }
         out[out_len++] = text[i++];
         continue;
      }
      if (pp_is_ident_start(ch)) {
         size_t begin = i++;
         char *source;
         char *rewritten;
         size_t n;
         while (text[i] && pp_is_ident_char((unsigned char)text[i])) i++;
         source = strndup(text + begin, i - begin);
         rewritten = template_rewrite_identifier_source(source);
         free(source);
         n = strlen(rewritten);
         while (out_len + n + 1 >= cap) {
            cap *= 2;
            out = (char *)realloc(out, cap);
            if (!out) error_unreachable("out of memory rewriting template text");
         }
         memcpy(out + out_len, rewritten, n);
         out_len += n;
         free(rewritten);
         continue;
      }
      if (out_len + 2 >= cap) {
         cap *= 2;
         out = (char *)realloc(out, cap);
         if (!out) error_unreachable("out of memory rewriting template text");
      }
      out[out_len++] = text[i++];
   }
   out[out_len] = 0;
   return out;
}

/////////////////////////////
///// conditional handling
/////////////////////////////

#define MAX_COND_DEPTH 128

typedef struct CondContext {
   int parent_active;
   int current_active;
   int branch_taken;
   int saw_else;
   char *sourcefile;
   int sourceline;
   int sourcecol;
} CondContext;

static CondContext cond_stack[MAX_COND_DEPTH];
typedef struct alias_entry {
   const char *name;
   const char *rhs;
   const char *sourcefile;
   const char **params;
   int param_count;
   int is_function_like;
   int sourceline;
   int sourcecol;
} alias_entry;

static alias_entry *alias_entries = NULL;
static int alias_count = 0;
static int alias_find(const char *key);

static int pp_is_active(void) {
   if (cond_stack_top < 0) {
      return 1;
   }
   return cond_stack[cond_stack_top].current_active;
}

static void pp_free_top(void) {
   if (cond_stack_top >= 0) {
      free(cond_stack[cond_stack_top].sourcefile);
      cond_stack[cond_stack_top].sourcefile = NULL;
   }
}

static void pp_push_cond(int cond) {
   int parent_active = pp_is_active();

   if (cond_stack_top + 1 >= MAX_COND_DEPTH) {
      PP_ERROR_AT(pp_error_text, "conditional nesting too deep");
   }

   cond_stack_top++;
   cond_stack[cond_stack_top].parent_active = parent_active;
   cond_stack[cond_stack_top].current_active = parent_active && cond;
   cond_stack[cond_stack_top].branch_taken = parent_active && cond;
   cond_stack[cond_stack_top].saw_else = 0;
   cond_stack[cond_stack_top].sourcefile = strdup(pp_error_filename ? pp_error_filename : (current_filename ? current_filename : "<stdin>"));
   cond_stack[cond_stack_top].sourceline = pp_error_line ? pp_error_line : yylineno;
   cond_stack[cond_stack_top].sourcecol = pp_error_column;
}

static void pp_pop_cond(void) {
   if (cond_stack_top < 0) {
      PP_ERROR_AT(pp_error_text, "unexpected #endif");
   }

   pp_free_top();
   cond_stack_top--;
}

static void pp_require_balanced_at_eof(int saved_depth, const char *context_name) {
   if (cond_stack_top > saved_depth) {
      error_user("[%s:%d.%d] unterminated conditional compilation block before end of %s",
                 cond_stack[cond_stack_top].sourcefile,
                 cond_stack[cond_stack_top].sourceline,
                 cond_stack[cond_stack_top].sourcecol,
                 context_name ? context_name : "input");
   }
}

//! @brief Return the conditional depth belonging to the enclosing source context.
//!
//! An included file or alias expansion begins a lexically separate conditional
//! region.  Branch directives inside it may only close or switch conditionals
//! opened within that region, never a conditional owned by the parent file or
//! expansion.
static int pp_current_cond_floor(void) {
   int floor = -1;

   if (file_stack_top >= 0 && file_stack[file_stack_top].cond_depth > floor) {
      floor = file_stack[file_stack_top].cond_depth;
   }
   if (alias_stack_top >= 0 && alias_stack[alias_stack_top].cond_depth > floor) {
      floor = alias_stack[alias_stack_top].cond_depth;
   }
   return floor;
}

static int pp_has_local_cond(void) {
   return cond_stack_top >= 0 && cond_stack_top > pp_current_cond_floor();
}

static const char *pp_skip_hspace(const char *p) {
   while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\f' || *p == '\v') {
      p++;
   }
   return p;
}

static int pp_is_ident_start(unsigned char c) {
   return isalpha(c) || c == '_' || c >= 0x80;
}

static int pp_is_ident_char(unsigned char c) {
   return isalnum(c) || c == '_' || c >= 0x80;
}

static char *pp_parse_identifier_dup(const char **pp) {
   const char *p = pp_skip_hspace(*pp);
   const char *start = p;

   if (!pp_is_ident_start((unsigned char)*p)) {
      return NULL;
   }

   p++;
   while (pp_is_ident_char((unsigned char)*p)) {
      p++;
   }

   *pp = p;
   return strndup(start, p - start);
}

static int pp_has_trailing_junk(const char *p) {
   p = pp_skip_hspace(p);
   return *p != 0;
}

static int pp_match_op(const char **pp, const char *op) {
   const char *p = pp_skip_hspace(*pp);
   size_t n = strlen(op);

   if (!strncmp(p, op, n)) {
      *pp = p + n;
      return 1;
   }

   return 0;
}

static long long pp_eval_expr(const char *text);
static int alias_find(const char *key);

typedef long long (*pp_parse_fn)(const char **pp);

static long long pp_eval_alias_rhs(int index) {
   static int eval_stack[MAX_ALIAS_DEPTH];
   static int eval_top = -1;

   if (index < 0 || index >= alias_count) {
      error_unreachable("bad alias index in conditional (%d)", index);
   }

   if (alias_entries[index].is_function_like) {
      return 0;
   }

   for (int i = 0; i <= eval_top; i++) {
      if (eval_stack[i] == index) {
         PP_ERROR_AT(pp_error_text, "recursive alias expansion for '%s' in conditional",
                     alias_entries[index].name);
      }
   }

   if (eval_top + 1 >= MAX_ALIAS_DEPTH) {
      PP_ERROR_AT(pp_error_text, "conditional alias expansion nesting too deep");
   }

   eval_stack[++eval_top] = index;
   long long value = pp_eval_expr(alias_entries[index].rhs);
   eval_top--;
   return value;
}

static void pp_skip_invocation_text(const char **pp) {
   const char *p = pp_skip_hspace(*pp);
   int depth = 0;

   if (*p != '(') {
      *pp = p;
      return;
   }

   for (;;) {
      char c = *p++;

      if (!c) {
         PP_ERROR_AT(p - 1, "unterminated function-like alias invocation in conditional");
      }

      if (c == '\'' || c == '"') {
         char quote = c;
         while (*p) {
            c = *p++;
            if (c == '\\' && *p) {
               p++;
               continue;
            }
            if (c == quote) {
               break;
            }
         }
         if (!c) {
            PP_ERROR_AT(p - 1, "unterminated quoted text in conditional");
         }
         continue;
      }

      if (c == '(') {
         depth++;
         continue;
      }

      if (c == ')') {
         if (depth == 0) {
            *pp = p;
            return;
         }
         depth--;
      }
   }
}

static long long pp_parse_or(const char **pp);

static long long pp_parse_builtin_call(const char *name, const char **pp) {
   const char *p = pp_skip_hspace(*pp);
   long long arguments[16];
   int argument_count = 0;
   long long value = 0;
   BuiltinIntegerEvalDiagnostic diagnostic = {0};
   BuiltinIntegerEvalStatus status;

   if (*p != '(') {
      PP_ERROR_AT(p, "compiler builtin '%s' requires an argument list", name);
   }
   p++;
   p = pp_skip_hspace(p);
   if (*p != ')') {
      for (;;) {
         if (argument_count >= (int)(sizeof(arguments) / sizeof(arguments[0]))) {
            PP_ERROR_AT(p, "too many arguments to compiler builtin '%s'", name);
         }
         arguments[argument_count++] = pp_parse_or(&p);
         p = pp_skip_hspace(p);
         if (*p == ')') break;
         if (*p != ',') {
            PP_ERROR_AT(p, "expected ',' or ')' in compiler builtin '%s'", name);
         }
         p++;
      }
   }
   p++;

   status = builtin_eval_integer_arguments(name, arguments, argument_count,
                                           &value, &diagnostic);
   if (status == BUILTIN_INTEGER_EVAL_WRONG_ARITY) {
      PP_ERROR_AT(*pp, "compiler builtin '%s' expects %d arguments, got %d",
                  name, diagnostic.expected_arity, argument_count);
   }
   if (status == BUILTIN_INTEGER_EVAL_ARGUMENT_RANGE) {
      PP_ERROR_AT(*pp, "%s argument %d to compiler builtin '%s' is outside %lld..%lld: %lld",
                  diagnostic.argument_kind ? diagnostic.argument_kind : "integer",
                  diagnostic.argument_index, name, diagnostic.argument_minimum,
                  diagnostic.argument_maximum,
                  arguments[diagnostic.argument_index - 1]);
   }
   if (status != BUILTIN_INTEGER_EVAL_OK) {
      PP_ERROR_AT(*pp, "compiler builtin '%s' could not be evaluated", name);
   }

   *pp = p;
   return value;
}

static long long pp_parse_primary(const char **pp) {
   const char *p = pp_skip_hspace(*pp);
   long long value;

   if (*p == '(') {
      p++;
      value = pp_parse_or(&p);
      p = pp_skip_hspace(p);
      if (*p != ')') {
         PP_ERROR_AT(p, "expected ')' in conditional expression");
      }
      p++;
      *pp = p;
      return value;
   }

   if (isdigit((unsigned char)*p)) {
      const char *start = p;
      int binary_prefix = p[0] == '0' && (p[1] == 'b' || p[1] == 'B');
      char *token;
      char *clean;

      while (isalnum((unsigned char)*p) || *p == '_' || (binary_prefix && *p == '.')) {
         p++;
      }

      token = strndup(start, p - start);
      clean = normalize_integer_literal(token);
      free(token);
      value = parse_int(clean);
      free(clean);
      *pp = p;
      return value;
   }

   if (pp_is_ident_start((unsigned char)*p)) {
      char *name = pp_parse_identifier_dup(&p);

      if (!strcmp(name, "defined")) {
         char *target;

         p = pp_skip_hspace(p);
         if (*p == '(') {
            p++;
            target = pp_parse_identifier_dup(&p);
            if (!target) {
               PP_ERROR_AT(p, "expected identifier after defined(");
            }
            p = pp_skip_hspace(p);
            if (*p != ')') {
               PP_ERROR_AT(p, "expected ')' after defined(identifier)");
            }
            p++;
         }
         else {
            target = pp_parse_identifier_dup(&p);
            if (!target) {
               PP_ERROR_AT(p, "expected identifier after defined");
            }
         }

         value = alias_find(target) != -1;
         free(target);
         free(name);
         *pp = p;
         return value;
      }

      if (!strcmp(name, "true")) {
         free(name);
         *pp = p;
         return 1;
      }
      if (!strcmp(name, "false")) {
         free(name);
         *pp = p;
         return 0;
      }

      if (builtin_name_is_registered(name)) {
         value = pp_parse_builtin_call(name, &p);
         free(name);
         *pp = p;
         return value;
      }

      {
         const char *parameter_value = instantiation_parameter_value_for_source(name);
         if (parameter_value) {
            value = parse_int(parameter_value);
            free(name);
            *pp = p;
            return value;
         }
      }

      int index = alias_find(name);
      if (index != -1) {
         if (alias_entries[index].is_function_like) {
            const char *q = pp_skip_hspace(p);
            if (*q == '(') {
               p = q;
               pp_skip_invocation_text(&p);
            }
            value = 0;
         }
         else {
            value = pp_eval_alias_rhs(index);
         }
      }
      else {
         value = 0;
      }

      free(name);
      *pp = p;
      return value;
   }

   PP_ERROR_AT(p, "unexpected text in conditional expression near '%s'", pp_skip_hspace(p));
   return 0;
}

static long long pp_parse_unary(const char **pp) {
   if (pp_match_op(pp, "!")) {
      return !pp_parse_unary(pp);
   }
   if (pp_match_op(pp, "-")) {
      return -pp_parse_unary(pp);
   }
   if (pp_match_op(pp, "+")) {
      return pp_parse_unary(pp);
   }

   return pp_parse_primary(pp);
}

static long long pp_parse_cmp(const char **pp) {
   long long lhs = pp_parse_unary(pp);

   for (;;) {
      if (pp_match_op(pp, "==")) {
         lhs = lhs == pp_parse_unary(pp);
      }
      else if (pp_match_op(pp, "!=")) {
         lhs = lhs != pp_parse_unary(pp);
      }
      else if (pp_match_op(pp, "<=")) {
         lhs = lhs <= pp_parse_unary(pp);
      }
      else if (pp_match_op(pp, ">=")) {
         lhs = lhs >= pp_parse_unary(pp);
      }
      else if (pp_match_op(pp, "<")) {
         lhs = lhs < pp_parse_unary(pp);
      }
      else if (pp_match_op(pp, ">")) {
         lhs = lhs > pp_parse_unary(pp);
      }
      else {
         return lhs;
      }
   }
}

static long long pp_parse_and(const char **pp) {
   long long lhs = pp_parse_cmp(pp);

   while (pp_match_op(pp, "&&")) {
      long long rhs = pp_parse_cmp(pp);
      lhs = lhs && rhs;
   }

   return lhs;
}

static long long pp_parse_or(const char **pp) {
   long long lhs = pp_parse_and(pp);

   while (pp_match_op(pp, "||")) {
      long long rhs = pp_parse_and(pp);
      lhs = lhs || rhs;
   }

   return lhs;
}

static long long pp_eval_expr(const char *text) {
   const char *p = text;
   long long value = pp_parse_or(&p);

   if (pp_has_trailing_junk(p)) {
      PP_ERROR_AT(p, "unexpected trailing text in conditional expression near '%s'", pp_skip_hspace(p));
   }

   return value;
}

static void pp_handle_directive(const char *text) {
   const char *p = pp_skip_hspace(text);
   char keyword[32];
   size_t klen = 0;

   pp_set_error_base(text);

   if (*p != '#') {
      return;
   }
   p++;
   p = pp_skip_hspace(p);

   while (isalpha((unsigned char)*p)) {
      if (klen + 1 >= sizeof(keyword)) {
         PP_ERROR_AT(p, "preprocessor directive too long");
      }
      keyword[klen++] = *p++;
   }
   keyword[klen] = 0;

   if (!strcmp(keyword, "if")) {
      int cond = 0;

      if (pp_is_active()) {
         cond = pp_eval_expr(pp_skip_hspace(p)) != 0;
      }
      pp_push_cond(cond);
   }
   else if (!strcmp(keyword, "ifdef")) {
      char *name = pp_parse_identifier_dup(&p);
      int cond = 0;

      if (!name || pp_has_trailing_junk(p)) {
         PP_ERROR_AT(p, "expected identifier after #ifdef");
      }
      if (pp_is_active()) {
         cond = alias_find(name) != -1;
      }
      pp_push_cond(cond);
      free(name);
   }
   else if (!strcmp(keyword, "ifndef")) {
      char *name = pp_parse_identifier_dup(&p);
      int cond = 0;

      if (!name || pp_has_trailing_junk(p)) {
         PP_ERROR_AT(p, "expected identifier after #ifndef");
      }
      if (pp_is_active()) {
         cond = alias_find(name) == -1;
      }
      pp_push_cond(cond);
      free(name);
   }
   else if (!strcmp(keyword, "elif")) {
      if (!pp_has_local_cond()) {
         PP_ERROR_AT(pp_error_text, "unexpected #elif");
      }
      if (cond_stack[cond_stack_top].saw_else) {
         PP_ERROR_AT(pp_error_text, "#elif after #else");
      }

      if (!cond_stack[cond_stack_top].parent_active || cond_stack[cond_stack_top].branch_taken) {
         cond_stack[cond_stack_top].current_active = 0;
      }
      else {
         int cond = pp_eval_expr(pp_skip_hspace(p)) != 0;
         cond_stack[cond_stack_top].current_active = cond;
         if (cond) {
            cond_stack[cond_stack_top].branch_taken = 1;
         }
      }
   }
   else if (!strcmp(keyword, "else")) {
      if (!pp_has_local_cond()) {
         PP_ERROR_AT(pp_error_text, "unexpected #else");
      }
      if (cond_stack[cond_stack_top].saw_else) {
         PP_ERROR_AT(pp_error_text, "duplicate #else");
      }
      if (pp_has_trailing_junk(p)) {
         PP_ERROR_AT(p, "unexpected trailing text after #else");
      }
      cond_stack[cond_stack_top].saw_else = 1;
      cond_stack[cond_stack_top].current_active = cond_stack[cond_stack_top].parent_active && !cond_stack[cond_stack_top].branch_taken;
      cond_stack[cond_stack_top].branch_taken = 1;
   }
   else if (!strcmp(keyword, "endif")) {
      if (pp_has_trailing_junk(p)) {
         PP_ERROR_AT(p, "unexpected trailing text after #endif");
      }
      if (!pp_has_local_cond()) {
         PP_ERROR_AT(pp_error_text, "unexpected #endif");
      }
      pp_pop_cond();
   }
   else {
      PP_ERROR_AT(text, "unknown preprocessor directive '#%s'", keyword);
   }
}

////////////////////
///// alias handling
////////////////////

static char *alias_build_virtual_filename(const alias_entry *entry) {
   char buf[1024];

   snprintf(buf, sizeof(buf),
            "<alias %s from %s:%d.%d>",
            entry->name ? entry->name : "?",
            entry->sourcefile ? entry->sourcefile : "?",
            entry->sourceline,
            entry->sourcecol);

   return strdup(buf);
}

static const char *alias_name = NULL;
static const char *alias_rhs = NULL;
static const char *alias_sourcefile = NULL;
static const char **alias_params = NULL;
static int alias_param_count = 0;
static int alias_is_function_like = 0;
static int alias_rhs_continues = 0;
static int alias_sourceline;
static int alias_sourcecol;
static const char *alias_invoke_filename = NULL;
static const char *alias_invoke_near = NULL;
static int alias_invoke_line = 0;
static int alias_invoke_column = 0;

static void alias_reset(void) {
   if (alias_name) {
      free((char *)alias_name);
      alias_name = NULL;
   }
   if (alias_rhs) {
      free((char *)alias_rhs);
      alias_rhs = NULL;
   }
   if (alias_sourcefile) {
      free((char *)alias_sourcefile);
      alias_sourcefile = NULL;
   }
   if (alias_params) {
      for (int i = 0; i < alias_param_count; i++) {
         free((char *)alias_params[i]);
      }
      free((char **)alias_params);
      alias_params = NULL;
   }
   alias_param_count = 0;
   alias_is_function_like = 0;
   alias_rhs_continues = 0;
}

static void alias_error(const char *msg) {
   lexer_set_error_here();
   error_user("%s", msg);
}

static void alias_set_name(const char *name) {
   int existing_index;

   if (!strcmp(name, "true") || !strcmp(name, "false")) {
      alias_error("alias 'true' and 'false' are not allowed.");
   }

   if (xform_exists(name)) {
      alias_error("alias name cannot override xform name.");
   }

   if (memname_exists(name)) {
      alias_error("alias name cannot override mem name.");
   }

   if (typename_exists(name)) {
      alias_error("alias name cannot override type name.");
   }

   if (enumname_exists(name)) {
      alias_error("alias name cannot override enum name.");
   }

   existing_index = alias_find(name);
   if (existing_index != -1) {
      error_user("[%s:%d.%d] vs [%s:%d.%d] multiple definitions for alias '%s'",
                 current_filename,
                 yylloc.first_line,
                 yylloc.first_column,
                 alias_entries[existing_index].sourcefile,
                 alias_entries[existing_index].sourceline,
                 alias_entries[existing_index].sourcecol,
                 name);
   }

   alias_name = strdup(name);
   alias_sourcefile = strdup(current_filename);
   alias_sourceline = yylloc.first_line;
   alias_sourcecol = yylloc.first_column;
}

static void alias_mark_function_like(void) {
   alias_is_function_like = 1;
}

static void alias_set_invoke_location(void) {
   alias_invoke_filename = current_filename;
   alias_invoke_near = yytext;
   alias_invoke_line = yylloc.first_line;
   alias_invoke_column = yylloc.first_column;
}

static void alias_set_invoke_error_location(void) {
   lexer_set_error_location(alias_invoke_filename,
                            alias_invoke_line,
                            alias_invoke_column,
                            alias_invoke_near);
}

static char *strip_trailing_comments_preserving_quotes(const char *text) {
   size_t len;
   char *ret;
   size_t i = 0;
   size_t j = 0;

   if (!text) {
      return NULL;
   }

   len = strlen(text);
   ret = malloc(len + 1);

   while (text[i]) {
      if (text[i] == '/' && text[i + 1] == '/') {
         break;
      }

      if (text[i] == '/' && text[i + 1] == '*') {
         i += 2;
         while (text[i] && !(text[i] == '*' && text[i + 1] == '/')) {
            i++;
         }
         if (text[i]) {
            i += 2;
         }
         continue;
      }

      if (text[i] == '\'' || text[i] == '"') {
         char quote = text[i++];
         ret[j++] = quote;
         while (text[i]) {
            ret[j++] = text[i];
            if (text[i] == '\\' && text[i + 1]) {
               i++;
               ret[j++] = text[i];
            }
            else if (text[i] == quote) {
               i++;
               break;
            }
            i++;
         }
         continue;
      }

      ret[j++] = text[i++];
   }

   while (j > 0 && (ret[j - 1] == ' ' || ret[j - 1] == '\t' || ret[j - 1] == '\r' || ret[j - 1] == '\f' || ret[j - 1] == '\v')) {
      j--;
   }

   ret[j] = 0;
   return ret;
}

static void alias_add_param(const char *name) {
   for (int i = 0; i < alias_param_count; i++) {
      if (!strcmp(alias_params[i], name)) {
         LEX_ERROR_HERE("duplicate alias parameter '%s'", name);
      }
   }

   alias_params = realloc((char **)alias_params, sizeof(const char *) * (alias_param_count + 1));
   alias_params[alias_param_count] = strdup(name);
   alias_param_count++;
}

static void alias_finish(void) {
   alias_entries = realloc(alias_entries, sizeof(alias_entry) * (alias_count + 1));

   alias_entries[alias_count].name = alias_name;
   alias_name = NULL;

   if (!alias_rhs) {
      alias_rhs = strdup("");
   }
   alias_entries[alias_count].rhs = alias_rhs;
   alias_rhs = NULL;

   alias_entries[alias_count].sourcefile = alias_sourcefile;
   alias_sourcefile = NULL;

   alias_entries[alias_count].params = alias_params;
   alias_params = NULL;
   alias_entries[alias_count].param_count = alias_param_count;
   alias_param_count = 0;
   alias_entries[alias_count].is_function_like = alias_is_function_like;
   alias_is_function_like = 0;

   alias_entries[alias_count].sourceline = alias_sourceline;

   alias_entries[alias_count].sourcecol = alias_sourcecol;

   alias_count++;
}

static void alias_finish_at_eof(void);

static int alias_find(const char *key) {
   for (int i = 0; i < alias_count; i++) {
      if (!strcmp(alias_entries[i].name, key)) {
         return i;
      }
   }
   return -1;
}

static int command_line_define_ident_valid(const char *name) {
   size_t i = 0;

   if (!name || !*name) {
      return 0;
   }

   while (name[i]) {
      unsigned char c = (unsigned char) name[i];
      size_t advance = 0;
      unsigned int cp = 0;

      if (c < 0x80) {
         if (i == 0) {
            if (!(isalpha(c) || c == '_')) {
               return 0;
            }
         }
         else if (!(isalnum(c) || c == '_')) {
            return 0;
         }
         i++;
         continue;
      }

      if (!identifier_utf8_decode_one((const unsigned char *)name + i, strlen(name + i), &advance, &cp)) {
         return 0;
      }
      (void)cp;
      i += advance;
   }

   return 1;
}

static void alias_add_object_like_definition(const char *name,
                                             const char *rhs,
                                             const char *sourcefile,
                                             int sourceline,
                                             int sourcecol) {
   int existing_index;

   if (!strcmp(name, "true") || !strcmp(name, "false")) {
      error_user("alias 'true' and 'false' are not allowed.");
   }

   if (xform_exists(name)) {
      error_user("alias name cannot override xform name.");
   }

   if (memname_exists(name)) {
      error_user("alias name cannot override mem name.");
   }

   if (typename_exists(name)) {
      error_user("alias name cannot override type name.");
   }

   if (enumname_exists(name)) {
      error_user("alias name cannot override enum name.");
   }

   existing_index = alias_find(name);
   if (existing_index != -1) {
      error_user("[%s:%d.%d] vs [%s:%d.%d] multiple definitions for alias '%s'",
                 sourcefile,
                 sourceline,
                 sourcecol,
                 alias_entries[existing_index].sourcefile,
                 alias_entries[existing_index].sourceline,
                 alias_entries[existing_index].sourcecol,
                 name);
   }

   alias_entries = realloc(alias_entries, sizeof(alias_entry) * (alias_count + 1));
   if (!alias_entries) {
      error_unreachable("out of memory");
   }

   alias_entries[alias_count].name = strdup(name);
   alias_entries[alias_count].rhs = strdup(rhs ? rhs : "1");
   alias_entries[alias_count].sourcefile = strdup(sourcefile ? sourcefile : "<command-line>");
   alias_entries[alias_count].params = NULL;
   alias_entries[alias_count].param_count = 0;
   alias_entries[alias_count].is_function_like = 0;
   alias_entries[alias_count].sourceline = sourceline;
   alias_entries[alias_count].sourcecol = sourcecol;
   alias_count++;
}

void lexer_define_alias_from_command_line(const char *spec) {
   char *copy;
   char *eq;
   char *name;
   char *mangled;
   const char *rhs;

   if (!spec || !*spec) {
      error_user("-D requires NAME or NAME=value");
   }

   if (strchr(spec, '\n') || strchr(spec, '\r')) {
      error_user("newline is not allowed in -D definition");
   }

   copy = strdup(spec);
   if (!copy) {
      error_unreachable("out of memory");
   }

   eq = strchr(copy, '=');
   if (eq) {
      *eq = '\0';
      rhs = eq + 1;
      if (!*rhs) {
         free(copy);
         error_user("-D%s= is missing a value", spec);
      }
   }
   else {
      rhs = "1";
   }

   name = copy;
   if (!command_line_define_ident_valid(name)) {
      free(copy);
      error_user("invalid -D name '%s'", spec);
   }

   mangled = mangle_identifier_utf8_or_die(name);
   alias_add_object_like_definition(mangled, rhs, "<command-line>", 1, 1);
   free(mangled);
   free(copy);
}

static int alias_find_local(const char *key, int *owner_depth, int *param_index) {
   int masked_owner_depth = -1;

   if (alias_stack_top >= 0 && alias_stack[alias_stack_top].local_owner_depth >= 0) {
      masked_owner_depth = alias_stack[alias_stack_top].local_owner_depth;
   }

   for (int depth = alias_stack_top; depth >= 0; depth--) {
      if (depth == masked_owner_depth) {
         continue;
      }

      for (int i = 0; i < alias_stack[depth].local_count; i++) {
         if (!strcmp(alias_stack[depth].local_names[i], key)) {
            if (owner_depth) {
               *owner_depth = depth;
            }
            if (param_index) {
               *param_index = i;
            }
            return 1;
         }
      }
   }

   return 0;
}

static char *alias_build_local_virtual_filename(int owner_depth, int param_index) {
   char buf[1024];
   const char *param_name = alias_stack[owner_depth].local_names[param_index];
   const char *base = current_filename ? current_filename : "?";

   snprintf(buf, sizeof(buf),
            "<alias-param %s from %s>",
            param_name ? param_name : "?",
            base);

   return strdup(buf);
}

static void alias_push_text(const char *text,
                            int alias_index,
                            int local_owner_depth,
                            int local_param_index,
                            char *virtual_filename,
                            const char **local_names,
                            char **local_values,
                            int local_count) {
   if (alias_stack_top + 1 >= MAX_ALIAS_DEPTH) {
      LEX_RUNTIME_ERROR(NULL, "alias nesting too deep");
   }

   alias_stack_top++;
   alias_stack[alias_stack_top].alias_index = alias_index;
   alias_stack[alias_stack_top].local_owner_depth = local_owner_depth;
   alias_stack[alias_stack_top].local_param_index = local_param_index;
   alias_stack[alias_stack_top].virtual_filename = virtual_filename;
   alias_stack[alias_stack_top].saved_filename = current_filename;
   alias_stack[alias_stack_top].lineno = yylineno;
   alias_stack[alias_stack_top].column = yycolumn;
   alias_stack[alias_stack_top].start = YY_START;
   alias_stack[alias_stack_top].cond_depth = cond_stack_top;
   alias_stack[alias_stack_top].buffer = YY_CURRENT_BUFFER;
   alias_stack[alias_stack_top].local_names = local_names;
   alias_stack[alias_stack_top].local_values = local_values;
   alias_stack[alias_stack_top].local_count = local_count;

   yy_scan_string(text);

   BEGIN(0);
   current_filename = alias_stack[alias_stack_top].virtual_filename;
   yylineno = 1;
   yycolumn = 1;
}

static void alias_scan_string(int index) {
   if (index < 0 || index >= alias_count) {
      error_unreachable("bad internal alias index (%d).", index);
   }

   for (int i = 0; i <= alias_stack_top; i++) {
      if (alias_stack[i].alias_index == index) {
         LEX_ERROR_HERE("recursive alias expansion for '%s'", alias_entries[index].name);
      }
   }

   alias_push_text(alias_entries[index].rhs,
                   index,
                   -1,
                   -1,
                   alias_build_virtual_filename(&alias_entries[index]),
                   alias_entries[index].params,
                   NULL,
                   0);
}

static void alias_scan_local_binding(int owner_depth, int param_index) {
   if (owner_depth < 0 || owner_depth > alias_stack_top) {
      error_unreachable("bad local alias owner depth (%d).", owner_depth);
   }

   if (param_index < 0 || param_index >= alias_stack[owner_depth].local_count) {
      error_unreachable("bad local alias parameter index (%d).", param_index);
   }

   for (int i = 0; i <= alias_stack_top; i++) {
      if (alias_stack[i].local_owner_depth == owner_depth &&
          alias_stack[i].local_param_index == param_index) {
         LEX_ERROR_HERE("recursive alias parameter expansion for '%s'",
                        alias_stack[owner_depth].local_names[param_index]);
      }
   }

   alias_push_text(alias_stack[owner_depth].local_values[param_index],
                   -1,
                   owner_depth,
                   param_index,
                   alias_build_local_virtual_filename(owner_depth, param_index),
                   NULL,
                   NULL,
                   0);
}

static void alias_append_char(char **buf, size_t *len, size_t *cap, int c) {
   if (*cap == 0) {
      *cap = 64;
      *buf = malloc(*cap);
   }

   if (*len + 2 > *cap) {
      *cap *= 2;
      *buf = realloc(*buf, *cap);
   }

   (*buf)[(*len)++] = (char) c;
   (*buf)[*len] = 0;
}

static int alias_buffer_is_blank(const char *buf) {
   if (!buf) {
      return 1;
   }

   while (*buf) {
      if (!isspace((unsigned char)*buf)) {
         return 0;
      }
      buf++;
   }

   return 1;
}

static void alias_add_invocation_arg(char ***argv, int *argc, char *arg) {
   *argv = realloc(*argv, sizeof(char *) * (*argc + 1));
   (*argv)[*argc] = arg ? arg : strdup("");
   (*argc)++;
}

static int alias_read_char(void) {
   int c = input();

   /* flex's input() reports end of buffer as zero, not EOF.  Alias and
      instantiation scanners loop until EOF, so normalize it here. */
   if (c == 0) {
      return EOF;
   }

   if (c == '\n') {
      yylineno++;
      yycolumn = 1;
   }
   else if (c != EOF) {
      yycolumn++;
   }

   return c;
}

static void alias_collect_quoted(char quote, char **buf, size_t *len, size_t *cap) {
   for (;;) {
      int c = alias_read_char();

      if (c == EOF) {
         LEX_RUNTIME_ERROR(NULL, "unterminated quoted text in alias invocation");
      }

      alias_append_char(buf, len, cap, c);

      if (c == '\\') {
         c = alias_read_char();
         if (c == EOF) {
            LEX_RUNTIME_ERROR(NULL, "unterminated quoted text in alias invocation");
         }
         alias_append_char(buf, len, cap, c);
         continue;
      }

      if (c == quote) {
         return;
      }
   }
}

static char **alias_parse_invocation_args(const alias_entry *entry, int *out_argc) {
   char **argv = NULL;
   int argc = 0;
   char *current = NULL;
   size_t cur_len = 0;
   size_t cur_cap = 0;
   int depth = 0;
   int c;

   c = alias_read_char();
   if (c != '(') {
      alias_set_invoke_error_location();
      error_user("function-like alias '%s' must be invoked as %s(...)",
                 entry->name,
                 entry->name);
   }

   for (;;) {
      c = alias_read_char();
      if (c == EOF) {
         LEX_RUNTIME_ERROR(NULL, "unterminated invocation of alias '%s'", entry->name);
      }

      if (c == '\'' || c == '"') {
         alias_append_char(&current, &cur_len, &cur_cap, c);
         alias_collect_quoted((char) c, &current, &cur_len, &cur_cap);
         continue;
      }

      if (c == '(') {
         depth++;
         alias_append_char(&current, &cur_len, &cur_cap, c);
         continue;
      }

      if (c == ')') {
         if (depth > 0) {
            depth--;
            alias_append_char(&current, &cur_len, &cur_cap, c);
            continue;
         }

         if (argc == 0 && alias_buffer_is_blank(current)) {
            free(current);
            current = NULL;
         }
         else {
            alias_add_invocation_arg(&argv, &argc, current ? current : strdup(""));
            current = NULL;
         }
         break;
      }

      if (c == ',' && depth == 0) {
         alias_add_invocation_arg(&argv, &argc, current ? current : strdup(""));
         current = NULL;
         cur_len = 0;
         cur_cap = 0;
         continue;
      }

      alias_append_char(&current, &cur_len, &cur_cap, c);
   }

   if (argc != entry->param_count) {
      alias_set_invoke_error_location();
      error_user("alias '%s' expects %d argument%s but got %d",
                 entry->name,
                 entry->param_count,
                 entry->param_count == 1 ? "" : "s",
                 argc);
   }

   *out_argc = argc;
   return argv;
}

static void alias_invoke(int index) {
   char **argv = NULL;
   int argc = 0;

   if (index < 0 || index >= alias_count) {
      error_unreachable("bad internal alias index (%d).", index);
   }

   if (!alias_entries[index].is_function_like) {
      alias_scan_string(index);
      return;
   }

   alias_set_invoke_location();
   argv = alias_parse_invocation_args(&alias_entries[index], &argc);

   alias_push_text(alias_entries[index].rhs,
                   index,
                   -1,
                   -1,
                   alias_build_virtual_filename(&alias_entries[index]),
                   alias_entries[index].params,
                   argv,
                   argc);
}

static void pop_alias(void) {
   if (alias_stack_top < 0) {
      return;
   }

   pp_require_balanced_at_eof(alias_stack[alias_stack_top].cond_depth,
                              current_filename ? current_filename : "alias expansion");

   yy_delete_buffer(YY_CURRENT_BUFFER);
   yy_switch_to_buffer(alias_stack[alias_stack_top].buffer);

   current_filename = alias_stack[alias_stack_top].saved_filename;
   yylineno = alias_stack[alias_stack_top].lineno;
   yycolumn = alias_stack[alias_stack_top].column;
   BEGIN(alias_stack[alias_stack_top].start);

   if (alias_stack[alias_stack_top].local_values) {
      for (int i = 0; i < alias_stack[alias_stack_top].local_count; i++) {
         free(alias_stack[alias_stack_top].local_values[i]);
      }
      free(alias_stack[alias_stack_top].local_values);
   }

   free(alias_stack[alias_stack_top].virtual_filename);
   alias_stack_top--;
}

static void alias_append_rhs(const char *rhs) {
   char *clean_rhs;
   size_t clean_len;
   size_t old_len;

   clean_rhs = strip_trailing_comments_preserving_quotes(rhs);
   {
      char *rewritten = template_rewrite_identifier_text(clean_rhs);
      free(clean_rhs);
      clean_rhs = rewritten;
   }
   clean_len = strlen(clean_rhs);

   while (clean_len > 0 &&
          (clean_rhs[clean_len - 1] == ' ' ||
           clean_rhs[clean_len - 1] == '\t' ||
           clean_rhs[clean_len - 1] == '\r' ||
           clean_rhs[clean_len - 1] == '\f' ||
           clean_rhs[clean_len - 1] == '\v')) {
      clean_len--;
   }

   alias_rhs_continues = 0;
   if (clean_len > 0 && clean_rhs[clean_len - 1] == '\\') {
      alias_rhs_continues = 1;
      clean_len--;
   }

   old_len = alias_rhs ? strlen(alias_rhs) : 0;
   alias_rhs = realloc((char *)alias_rhs, old_len + clean_len + 1);
   memcpy((char *)alias_rhs + old_len, clean_rhs, clean_len);
   ((char *)alias_rhs)[old_len + clean_len] = 0;

   free(clean_rhs);
}

%}

%option noyywrap

HEXINT    0[xX][0-9a-fA-F]((_)?[0-9a-fA-F])*
BINDIGIT  [01.xX]
BININT    0[bB]{BINDIGIT}((_)?{BINDIGIT})*
BADBININT 0[bB][A-Za-z0-9_.]*
OCTINT    0[1-7]((_)?[0-7])*
DECINT    [1-9]((_)?[0-9])*
ZERO      0
INT       {HEXINT}|{BININT}|{OCTINT}|{DECINT}|{ZERO}
BADOCT    0[1-9]((_)?[0-9])*

DECLEAD   ([1-9](_?[0-9])*)|0
DECDIGITS [0-9](_?[0-9])*
DECEXP    [eE][+-]?[0-9]+
DECFLOAT  {DECLEAD}(\.({DECDIGITS})?({DECEXP})?|{DECEXP})
DOTFLOAT  \.[0-9]((_)?[0-9])*([eE][+-]?[0-9]+)?
HEXFLOAT  0[xX][0-9a-fA-F]((_)?[0-9a-fA-F_])*(\.([0-9a-fA-F]((_)?[0-9a-fA-F])*)?)?[pP][+-]?[0-9_]+
HOTFLOAT  0[xX]\.[0-9a-fA-F]((_)?[0-9a-fA-F])*[pP][+-]?[0-9_]+
FLOAT     {DECFLOAT}|{DOTFLOAT}|{HEXFLOAT}|{HOTFLOAT}

ANY_CHAR  [^'\\]
ESC_CHAR  \\[^xu]
HEX_CHAR  \\x[0-9a-fA-F]{2}
UNI_CHAR  \\u[0-9a-fA-F]{4}
CHAR      \'({ANY_CHAR}|{ESC_CHAR}|{HEX_CHAR}|{UNI_CHAR})\'

FLAG      \$[A-Za-z0-9_]+(:[A-Za-z0-9_]+)?

ANY_STR   [^\n\"\\]
ESC_STR   \\.
STRING    \"({ANY_STR}|{ESC_STR})*\"

IDENT     [a-zA-Z_\x80-\xff][a-zA-Z0-9_\x80-\xff]*

CBLOCK    \/\*([^*]|\*+[^*/])*\*+\/ 

%x ALIAS_NAME ALIAS_AFTER_NAME ALIAS_PARAMS ALIAS_PARAM_TAIL ALIAS_AFTER_PARAMS ALIAS_RHS PP_SKIP
%x ASM_BLOCK

%%

<INITIAL,PP_SKIP>^[ \t]*#[^\n]*\n? {
   int has_newline = yyleng > 0 && yytext[yyleng - 1] == '\n';
   char *directive_text;

   if (has_newline) {
      yytext[yyleng - 1] = 0;
   }

   directive_text = strip_trailing_comments_preserving_quotes(yytext);
   pp_handle_directive(directive_text);
   free(directive_text);

   if (has_newline) {
      yylineno++;
      yycolumn = 1;
   }

   BEGIN(pp_is_active() ? INITIAL : PP_SKIP);
}

"alias"[[:space:]]+        { alias_reset(); BEGIN(ALIAS_NAME); }

<ALIAS_NAME>[[:space:]]+   ;
<ALIAS_NAME>{IDENT}        { char *source = template_rewrite_identifier_source(yytext); char *ident = mangle_identifier_utf8_or_die(source); alias_set_name(ident); free(ident); free(source); BEGIN(ALIAS_AFTER_NAME); }
<ALIAS_NAME>.|\n           { alias_error("expected alias name"); BEGIN(INITIAL); }

<ALIAS_AFTER_NAME>"("     { alias_mark_function_like(); BEGIN(ALIAS_PARAMS); }
<ALIAS_AFTER_NAME>\n      { alias_finish(); yylineno++; yycolumn = 1; BEGIN(INITIAL); }
<ALIAS_AFTER_NAME>[^\n]    { BEGIN(ALIAS_RHS); yyless(0); }

<ALIAS_PARAMS>[ \t\r\f\v]+ ;
<ALIAS_PARAMS>")"         { BEGIN(ALIAS_AFTER_PARAMS); }
<ALIAS_PARAMS>{IDENT}      { char *source = template_rewrite_identifier_source(yytext); char *ident = mangle_identifier_utf8_or_die(source); alias_add_param(ident); free(ident); free(source); BEGIN(ALIAS_PARAM_TAIL); }
<ALIAS_PARAMS>.|\n        { alias_error("expected alias parameter name or ')'"); BEGIN(INITIAL); }

<ALIAS_PARAM_TAIL>[ \t\r\f\v]+ ;
<ALIAS_PARAM_TAIL>","     { BEGIN(ALIAS_PARAMS); }
<ALIAS_PARAM_TAIL>")"     { BEGIN(ALIAS_AFTER_PARAMS); }
<ALIAS_PARAM_TAIL>.|\n     { alias_error("expected ',' or ')' in alias parameter list"); BEGIN(INITIAL); }

<ALIAS_AFTER_PARAMS>[ \t\r\f\v]+ ;
<ALIAS_AFTER_PARAMS>\n     { alias_finish(); yylineno++; yycolumn = 1; BEGIN(INITIAL); }
<ALIAS_AFTER_PARAMS>[^\n]  { BEGIN(ALIAS_RHS); yyless(0); }

<ALIAS_RHS>\n              {
                             yylineno++;
                             yycolumn = 1;
                             if (alias_rhs_continues) {
                                alias_rhs_continues = 0;
                             }
                             else {
                                alias_finish();
                                BEGIN(INITIAL);
                             }
                          }
<ALIAS_RHS>[^\n]+          { alias_append_rhs(yytext); }

"align"         return ALIGN;
"as"            { expect_instantiation_instance = 1; return AS; }
"bank"          return BANK;
"break"         return BREAK;
"case"          return CASE;
"cartridge"     return CARTRIDGE;
"const"         return CONST;
"continue"      return CONTINUE;
"default"       return DEFAULT;
"do"            return DO;
"else"          return ELSE;
"enum"          return ENUM;
"extern"        return EXTERN;
"for"           return FOR;
"goto"          return GOTO;
"if"            return IF;
"inline"        return INLINE;
"include"       return INCLUDE;
"instantiate"   { clear_pending_instantiation_arguments(); expect_instantiation_instance = 0; return INSTANTIATE; }
"mem"           return MEM;
"noinit"        return NOINIT;
"page"          return PAGE;
"parameter"     { expect_instantiation_parameter_name = 1; return PARAMETER; }
"recommend"     return RECOMMEND;
"ref"           return REF;
"require"       return REQUIRE;
"return"        return RETURN;
"sizeof"        return SIZEOF;
"static"        return STATIC;
"struct"        return STRUCT;
"switch"        return SWITCH;
"to"            return TO;
"type"          return TYPE;
"typedef"       return TYPEDEF;
"union"         return UNION;
"while"         return WHILE;
"writeonly"     return WRITEONLY;
"xform"         return XFORM;

operator(\{\}|==|!=|<=|>=|<<|>>|\+\+|--|[-+|^&<>\*/%~]) {
   LEX_ERROR_HERE("operator overloading is not supported");
}

"&<"            return READ_ADDRESS;
"&>"            return WRITE_ADDRESS;
"+="            return ADD_ASSIGN;
"&&"            return AND;
"&="            return AND_ASSIGN;
"->"            return ARROW;
":="            return ASSIGN;
"--"            return DEC;
"/="            return DIV_ASSIGN;
"=="            return EQ;
">="            return GE;
"++"            return INC;
"<="            return LE;
"<<"            return LSHIFT;
"<<="           return LSHIFT_ASSIGN;
"%="            return MOD_ASSIGN;
"*="            return MUL_ASSIGN;
"!="            return NE;
"||"            return OR;
"|="            return OR_ASSIGN;
">>"            return RSHIFT;
">>="           return RSHIFT_ASSIGN;
"-="            return SUB_ASSIGN;
"^="            return XOR_ASSIGN;
"..."           { LEX_ERROR_HERE("variadic declarations are not supported"); }
"$exactops"     { LEX_ERROR_HERE("$exactops is not supported"); }
"$A"            return DRA_A;
"$X"            return DRA_X;
"$Y"            return DRA_Y;
"$S"            return DRA_S;
"$C"            return DRA_C;
"$Z"            return DRA_Z;
"$I"            return DRA_I;
"$D"            return DRA_D;
"$V"            return DRA_V;
"$N"            return DRA_N;
"$P"            { LEX_ERROR_HERE("$P is reserved for a future Direct Register Access facility and is not supported"); }
"$_"            { LEX_ERROR_HERE("$_ is not supported; use (void) expression for explicit result discard"); }
"$$"            return DOLLAR_DOLLAR;
"_"             { LEX_ERROR_HERE("lone '_' is obsolete; use $A for accumulator stores or (void) expression for explicit result discard"); }

{FLAG} {
   yylval.str = strdup(yytext);
   return FLAG;
}

{CHAR} {
   yylval.str = strdup(yytext);
   return CHAR;
}

{STRING} {
   yylval.str = strdup(yytext + 1);
   yylval.str[strlen(yylval.str) - 1] = 0;
   // we do not process backslash escapes here.
   // that along with character set translation in xform.c
   return STRING;
}

{BININT} {
   yylval.str = normalize_integer_literal(yytext);
   return INTEGER;
}

{BADBININT} {
   reject_bad_binary_literal(yytext);
}

{INT} {
   yylval.str = strip_underscores(yytext);
   return INTEGER;
}

   /* Keep BADOCT after INT: equal-length matches such as 07 must be integers.
      A longer malformed match such as 078 still reaches this action. */
{BADOCT} {
   LEX_ERROR_HERE("invalid octal literal '%s'", yytext);
}

{FLOAT} {
   error_user("[%s:%d.%d] floating-point literals are not supported", current_filename, yylineno, yycolumn);
}

{IDENT} {
   int owner_depth;
   int param_index;
   int i;
   if (expect_instantiation_instance) {
      char *source;
      char *ident;
      expect_instantiation_instance = 0;
      source = template_rewrite_identifier_source(yytext);
      ident = mangle_identifier_utf8_or_die(source);
      yylval.str = ident;
      lexer_register_token_location(ident, source, yytext);
      free(source);
      collect_optional_instantiation_arguments();
      return IDENTIFIER;
   }
   if (expect_instantiation_parameter_name) {
      char *source;
      char *ident;
      expect_instantiation_parameter_name = 0;
      source = template_rewrite_identifier_source(yytext);
      ident = mangle_identifier_utf8_or_die(source);
      yylval.str = ident;
      lexer_register_token_location(ident, source, yytext);
      free(source);
      return IDENTIFIER;
   }
   const char *parameter_value = instantiation_parameter_value_for_source(yytext);
   if (parameter_value) {
      yylval.str = strdup(parameter_value);
      if (!yylval.str)
         error_unreachable("out of memory substituting instantiation parameter");
      lexer_register_token_location(yylval.str, parameter_value, yytext);
      return INTEGER;
   }
   char *source = template_rewrite_identifier_source(yytext);
   char *ident = mangle_identifier_utf8_or_die(source);

   if (alias_find_local(ident, &owner_depth, &param_index)) {
      free(ident);
      free(source);
      alias_scan_local_binding(owner_depth, param_index);
   }
   else {
      i = alias_find(ident);
      if (i != -1) {
         free(ident);
         free(source);
         alias_invoke(i);
      }
      else {
         yylval.str = ident;
         lexer_register_token_location(ident, source, yytext);
         free(source);
         if (!strcmp(ident, "true") || !strcmp(ident, "false")) return INTEGER;
         if (xform_exists(ident)) return XFORMNAME;
         if (memname_exists(ident)) return MEMNAME;
         if (typename_exists(ident)) return TYPENAME;
         if (enumname_exists(ident)) return ENUMNAME;
         return IDENTIFIER;
      }
   }
}

{CBLOCK} {   // C style block comments
   int line = yylloc.first_line;
   int col = yylloc.first_column;

   for (char *p = yytext; *p; ) {
      if (*p == '\n') {
         line++;
         col = 0;
         p++;
      }
      else {
         unsigned char c = (unsigned char)*p;
         size_t advance = 0;
         unsigned int cp = 0;
         if (c >= 0x80 && identifier_utf8_decode_one((const unsigned char *)p, strlen(p), &advance, &cp)) {
            (void)cp;
            p += advance;
         }
         else {
            p++;
         }
         col++;
      }
   }

   yylineno = line;
   yycolumn = col;
}

"asm"[ \t\r\n]*"{" {
   asm_block_depth = 1;
   asm_block_filename = current_filename;
   asm_block_line = yylloc.first_line;
   asm_block_column = yylloc.first_column;
   /* YY_USER_ACTION handles columns, but multiline tokens need line tracking. */
   for (int i = 0; i < yyleng; i++) {
      if (yytext[i] == '\n') {
         yylineno++;
         yycolumn = 1 + lexer_column_width(yytext + i + 1, yyleng - i - 1);
      }
   }
   yylloc.last_line = yylineno;
   yylloc.last_column = yycolumn;
   BEGIN(ASM_BLOCK);
   /* Keep assembly delimiters distinct from required control-flow blocks. */
   return ASM_BLOCK_BEGIN;
}

<ASM_BLOCK>[^\n]+ {
   size_t end = (size_t)yyleng;
   for (size_t i = 0; i < (size_t)yyleng; i++) {
      unsigned char c = (unsigned char)yytext[i];
      if (c == ';') {
         /* A semicolon normally starts an assembly comment.  On a one-line
            asm block whose remaining text ends with the closing brace, treat
            it as a statement separator instead so `asm { lda #7; sta r }`
            does not swallow the closing brace.  A leading semicolon remains
            an ordinary comment. */
         size_t next = i + 1;
         while (next < (size_t)yyleng && isspace((unsigned char)yytext[next])) next++;
         if (i > 0 && next < (size_t)yyleng && yytext[yyleng - 1] == '}' &&
             !alias_buffer_is_blank(yytext)) {
            end = i;
            yycolumn = yylloc.first_column + lexer_column_width(yytext, i + 1);
            yylloc.last_column = yycolumn;
            yyless((int)(i + 1));
            break;
         }
         end = i;
         break;
      }
      if (c == '"') {
         while (++i < (size_t)yyleng) {
            if (yytext[i] == '\\' && i + 1 < (size_t)yyleng) i++;
            else if (yytext[i] == '"') break;
         }
      }
      else if (c == '\'') {
         /* The assembler also accepts character constants without a closing quote. */
         if (i + 1 < (size_t)yyleng) {
            i++;
            if (yytext[i] == '\\' && i + 1 < (size_t)yyleng) i++;
            if (i + 1 < (size_t)yyleng && yytext[i + 1] == '\'') i++;
         }
      }
      else if (c == '{') asm_block_depth++;
      else if (c == '}' && asm_block_depth == 1) {
         if (i == 0) {
            yyless(1);
            yycolumn = yylloc.first_column + 1;
            yylloc.last_column = yycolumn;
            asm_block_depth = 0;
            BEGIN(INITIAL);
            return ASM_BLOCK_END;
         }
         end = i;
         /* Return a preceding instruction before the closing assembly token. */
         yyless((int)i);
         yycolumn = yylloc.first_column + lexer_column_width(yytext, yyleng);
         yylloc.last_column = yycolumn;
         break;
      }
      else if (c == '}') asm_block_depth--;
   }
   char *text = malloc(end + 1);
   if (!text) { fprintf(stderr, "out of memory\n"); exit(1); }
   memcpy(text, yytext, end);
   text[end] = 0;
   {
      /* Inside an asm block, C-style conditional spellings belong to the
         assembler's conditional language.  Keep the line in the assembly
         stream but spell the directive the assembler understands. */
      char *directive = text;
      while (isspace((unsigned char)*directive)) directive++;
      if (*directive == '#') {
         const char *name = directive + 1;
         size_t length = 0;
         while (name[length] && !isspace((unsigned char)name[length])) length++;
         if ((length == 5 && !strncmp(name, "ifdef", 5)) ||
             (length == 6 && !strncmp(name, "ifndef", 6)) ||
             (length == 4 && !strncmp(name, "else", 4)) ||
             (length == 5 && !strncmp(name, "endif", 5))) {
            *directive = '.';
         }
      }
   }
   if (!alias_buffer_is_blank(text)) {
      yylval.str = template_rewrite_inline_asm_text(text);
      lexer_register_token_location(yylval.str, yylval.str, text);
      free(text);
      return ASM;
   }
   free(text);
}

<ASM_BLOCK>\n { yylineno++; yycolumn = 1; }

<ASM_BLOCK><<EOF>> {
   lexer_set_error_location(asm_block_filename, asm_block_line, asm_block_column, "asm {");
   error_user("unterminated asm block");
}

"asm"[ \t]+([^ \t\r\n{;][^;\r\n]*)? {
   const char *text = yytext + 4;
   yylval.str = template_rewrite_inline_asm_text(text);
   lexer_register_token_location(yylval.str, yylval.str, text);
   return ASM;
}

<PP_SKIP>[^\n]+               ;
<PP_SKIP>\n                  {
                                yylineno++;
                                yycolumn = 1;
                                if (pp_is_active()) {
                                   BEGIN(INITIAL);
                                }
                             }

\/\/[^\n]*                ;   // skip line comments

[ \t\r]+                  ;   // skip whitespace

[\n]                      {
                             yylineno++;
                             yycolumn = 1;
                             if (YY_START == PP_SKIP && pp_is_active()) {
                                BEGIN(INITIAL);
                             }
                          }

.                         return yytext[0]; // return single-character tokens

<<EOF>> {
   alias_finish_at_eof();
   if (alias_stack_top >= 0) {
      pop_alias();
   }
   else if (file_stack_top >= 0) {
      pop_file();
   }
   else {
      pp_require_balanced_at_eof(-1, current_filename ? current_filename : "input");
      yyterminate();
   }
}

%%

//! @brief Commit or reject a pending alias declaration at physical end of input.
//!
//! A final line without a newline still reaches <<EOF>> in an alias start
//! condition.  Complete alias declarations there before an include pops its
//! buffer; incomplete parameter/name prefixes report the same diagnostic as
//! their newline paths.
static void alias_finish_at_eof(void) {
   switch (YY_START) {
      case ALIAS_AFTER_NAME:
      case ALIAS_AFTER_PARAMS:
      case ALIAS_RHS:
         alias_finish();
         break;
      case ALIAS_NAME:
         LEX_RUNTIME_ERROR(NULL, "expected alias name");
         break;
      case ALIAS_PARAMS:
         LEX_RUNTIME_ERROR(NULL, "expected alias parameter name or ')'");
         break;
      case ALIAS_PARAM_TAIL:
         LEX_RUNTIME_ERROR(NULL, "expected ',' or ')' in alias parameter list");
         break;
      default:
         return;
   }
   BEGIN(INITIAL);
}

/*
int yyparse_file(const char *filename) {
fprintf(stderr, "%s:%d\n", __FILE__, __LINE__);
   FILE *f = fopen(filename, "r");
   if (!f) {
      fprintf(stderr, "cannot open file: %s\n", filename);
      return 1;
   }

   YY_BUFFER_STATE buf = yy_create_buffer(f, YY_BUF_SIZE);
   yy_switch_to_buffer(buf);
   yylineno = 1;
   yycolumn = 1;
   current_filename = (char *)filename;

   int result = yyparse();

   yy_delete_buffer(buf);
   fclose(f);
   return result;
}
*/
