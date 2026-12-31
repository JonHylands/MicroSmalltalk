/* The compiler: a tokenizer and a recursive-descent parser that
 * emits bytecodes as it goes. There is no syntax tree.
 *
 * It reads the source twice. The first pass only finds out which variables
 * are captured by blocks, because code that uses a variable can come before
 * the block that captures it. The second pass generates the code.
 *
 * thisContext and floats are reported as not supported yet.
 */
#include "vm.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define MAX_CODE 2048
#define MAX_LITS 200
#define MAX_VARS 64      /* visible at one point */
#define MAX_DECLARED 256 /* in one method, blocks included */
#define MAX_SCOPES 42    /* more than MAX_NESTING */
#define MAX_ARGS 15
#define MAX_NESTING 40
#define MAX_SELECTOR 128

/* ---- Tokenizer --------------------------------------------------------- */

typedef enum {
    T_END, T_IDENT, T_KEYWORD, T_BINARY, T_INT, T_FLOAT, T_STRING, T_CHAR,
    T_SYMBOL,        /* #foo #foo:bar: #+ */
    T_QUOTED_SYMBOL, /* #'foo' */
    T_LIT_ARRAY,     /* #( */
    T_BYTE_ARRAY,    /* #[ */
    T_ASSIGN, T_CARET, T_PERIOD, T_SEMICOLON,
    T_LPAREN, T_RPAREN, T_LBRACKET, T_RBRACKET, T_LBRACE, T_RBRACE, T_COLON
} TokenType;

typedef struct {
    const char *src, *p, *end;
    TokenType type;
    const char *start, *text; /* text skips # and opening quotes */
    uint32_t len;
    int32_t value;
    oop number;      /* a Float */
    bool operand;    /* the previous token could end an operand */
    bool unclosed;   /* ran into the end inside a string or comment */
    bool in_literal; /* inside #( ), where -3 and at:put: read differently */
} Lexer;

/* What becomes one frame at run time: the method, or a real block. Blocks
 * compiled inline (ifTrue: and friends) belong to the function around them. */
typedef struct {
    uint32_t depth, maxdepth; /* evaluation stack */
    uint32_t slots, maxslots; /* args and temps */
} Function;

/* The variables of a method or of any block, inlined or not. */
typedef struct {
    uint32_t first_var, first_slot;
    uint32_t env_size; /* captured variables; 0 means no environment */
    uint32_t trace;    /* number in the Trace */
} Scope;

typedef struct {
    const char *s;
    uint32_t n;
    uint32_t slot, number;
    uint32_t env_index; /* 0 if not captured */
    uint32_t level;     /* nesting of the function that declares it */
    bool is_arg;
    uint32_t trace;
} Variable;

typedef struct {
    VM *vm;
    Lexer lx;
    oop cls;        /* class of the method, or nil for a do-it */
    bool doit;      /* assigning to an unknown name defines a global */
    bool first_pass;
    Trace *trace;   /* wanted from the second pass, or NULL */
    const ExtraVars *extra; /* or NULL */
    uint8_t captured[MAX_DECLARED]; /* by Variable.number */

    /* Everything from here on is reset between the passes */
    uint8_t code[MAX_CODE];
    uint32_t ncode;
    oop lits[MAX_LITS];
    uint32_t nlits;
    Variable vars[MAX_VARS];
    uint32_t nvars, ndeclared;
    Scope scopes[MAX_SCOPES];
    uint32_t nscopes;
    Function fn;
    uint32_t level, nesting;
    bool super_pending; /* super was just pushed; the next send must use it */
    bool last_super;    /* the last send went to super */
} Compiler;

/* Report a compile error at a source position. */
static _Noreturn void error_at(Compiler *c, const char *where, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
static _Noreturn void error_at(Compiler *c, const char *where, const char *fmt, ...)
{
    char text[160], place[40];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    int line = 1 + c->vm->line_offset, column = 1;
    for (const char *p = c->lx.src; p < where; p++) {
        column++;
        if (*p == '\n') { line++; column = 1; }
    }
    if (line == 1) snprintf(place, sizeof place, "column %d", column);
    else snprintf(place, sizeof place, "line %d, column %d", line, column);
    /* At the prompt, code that stops too early may just need another line. */
    c->vm->incomplete = c->vm->nframes == 0 && (c->lx.type == T_END || c->lx.unclosed);
    c->vm->in_string = c->vm->incomplete && c->lx.unclosed;
    vm_error(c->vm, "%s: %s", place, text);
}
#define ERROR_AT error_at
#define ERROR(c, ...) error_at(c, (c)->lx.start, __VA_ARGS__)

static bool is_letter(char ch) { return isalpha((unsigned char)ch) || ch == '_'; }
static bool is_digit(char ch) { return ch >= '0' && ch <= '9'; }
static bool is_binary(char ch) { return ch && strchr("+-*/\\~<>=@%&?,", ch); }
static char peek(const Lexer *lx, int ahead) { return lx->end - lx->p > ahead ? lx->p[ahead] : '\0'; }

static void lex_name(Lexer *lx) { while (is_letter(peek(lx, 0)) || is_digit(peek(lx, 0))) lx->p++; }

/* foo, foo:, or (if multi) foo:bar: */
static TokenType lex_word(Lexer *lx, bool multi)
{
    lex_name(lx);
    if (peek(lx, 0) != ':' || peek(lx, 1) == '=') return T_IDENT;
    lx->p++;
    while (multi && is_letter(peek(lx, 0))) {
        const char *mark = lx->p;
        lex_name(lx);
        if (peek(lx, 0) != ':' || peek(lx, 1) == '=') { lx->p = mark; break; }
        lx->p++;
    }
    return T_KEYWORD;
}

static void lex_binary(Lexer *lx)
{
    if (*lx->p == '|') { lx->p++; return; } /* always alone, so || declares no temps */
    lx->p++;
    while (is_binary(peek(lx, 0))) {
        if (peek(lx, 0) == '-' && is_digit(peek(lx, 1))) break; /* 3--4 */
        lx->p++;
    }
}

static int digit_value(char ch)
{
    if (is_digit(ch)) return ch - '0';
    if (ch >= 'A' && ch <= 'Z') return ch - 'A' + 10;
    return 99;
}

#define BIG ((int64_t)1 << 40)
static int64_t lex_digits(Compiler *c, int radix)
{
    Lexer *lx = &c->lx;
    int64_t v = 0;
    if (digit_value(peek(lx, 0)) >= radix) ERROR(c, "digits expected in number");
    while (digit_value(peek(lx, 0)) < radix) {
        v = v * radix + digit_value(*lx->p++);
        if (v > BIG) v = BIG;
    }
    return v;
}

static TokenType lex_number(Compiler *c)
{
    Lexer *lx = &c->lx;
    bool negative = *lx->p == '-';
    if (negative) lx->p++;
    const char *start = lx->p;
    int64_t v = lex_digits(c, 10);
    bool e_minus = peek(lx, 0) == 'e' && peek(lx, 1) == '-' && is_digit(peek(lx, 2));
    if (e_minus || (peek(lx, 0) == '.' && is_digit(peek(lx, 1)))) {
        lx->p = start + float_read(start, (size_t)(lx->end - start), negative, &lx->number);
        if (lx->number == OOP_NONE) ERROR(c, "number too large for a Float");
        return T_FLOAT;
    }
    if (peek(lx, 0) == 'r') {
        if (v < 2 || v > 36) ERROR(c, "radix must be 2 to 36");
        lx->p++;
        v = lex_digits(c, (int)v);
    } else if (peek(lx, 0) == 'e' && is_digit(peek(lx, 1))) {
        lx->p++;
        int64_t e = lex_digits(c, 10);
        for (; e > 0 && v != 0 && v < BIG; e--) v *= 10;
    }
    if (negative) v = -v;
    if (!int_fits(v)) ERROR(c, "integer too large (no LargeIntegers yet)");
    lx->value = (int32_t)v;
    return T_INT;
}

/* Leaves text/len covering the contents, with quotes still doubled. */
static void lex_quoted(Compiler *c)
{
    Lexer *lx = &c->lx;
    lx->text = ++lx->p;
    for (;; lx->p++) {
        if (lx->p >= lx->end) { lx->unclosed = true; ERROR(c, "string has no closing quote"); }
        if (*lx->p != '\'') continue;
        if (peek(lx, 1) != '\'') break;
        lx->p++;
    }
    lx->len = (uint32_t)(lx->p++ - lx->text);
}

static TokenType lex_hash(Compiler *c)
{
    Lexer *lx = &c->lx;
    lx->text = ++lx->p;
    char ch = peek(lx, 0);
    if (ch == '(') { lx->p++; return T_LIT_ARRAY; }
    if (ch == '[') { lx->p++; return T_BYTE_ARRAY; }
    if (ch == '\'') { lex_quoted(c); return T_QUOTED_SYMBOL; }
    if (is_letter(ch)) lex_word(lx, true);
    else if (is_binary(ch) || ch == '|') lex_binary(lx);
    else ERROR(c, "expected a symbol, ( or [ after #");
    lx->len = (uint32_t)(lx->p - lx->text);
    return T_SYMBOL;
}

static TokenType lex_token(Compiler *c)
{
    Lexer *lx = &c->lx;
    char ch = *lx->p;
    if (is_letter(ch)) return lex_word(lx, lx->in_literal);
    if (is_digit(ch) || (ch == '-' && is_digit(peek(lx, 1)) && (lx->in_literal || !lx->operand))) {
        return lex_number(c);
    }
    if (is_binary(ch) || ch == '|') { lex_binary(lx); return T_BINARY; }
    switch (ch) {
    case '\'': lex_quoted(c); return T_STRING;
    case '#': return lex_hash(c);
    case '$': {
        if (lx->end - lx->p < 2) ERROR(c, "character expected after $");
        uint8_t b = (uint8_t)lx->p[1];
        if (b >= 128) ERROR(c, "only ASCII characters are supported after $ so far");
        lx->value = b;
        lx->p += 2;
        return T_CHAR;
    }
    case ':':
        lx->p++;
        if (peek(lx, 0) != '=') return T_COLON;
        lx->p++;
        return T_ASSIGN;
    }
    static const char single[] = "^.;()[]{}";
    static const TokenType types[] = {T_CARET, T_PERIOD, T_SEMICOLON, T_LPAREN, T_RPAREN,
                                      T_LBRACKET, T_RBRACKET, T_LBRACE, T_RBRACE};
    const char *s = ch ? strchr(single, ch) : NULL;
    if (!s) ERROR(c, "unexpected character (code %d)", (uint8_t)ch);
    lx->p++;
    return types[s - single];
}

static void advance(Compiler *c)
{
    Lexer *lx = &c->lx;
    for (;;) {
        while (lx->p < lx->end && isspace((unsigned char)*lx->p)) lx->p++;
        if (peek(lx, 0) != '"') break;
        lx->start = lx->p++;
        while (lx->p < lx->end && *lx->p != '"') lx->p++;
        if (lx->p >= lx->end) { lx->unclosed = true; ERROR(c, "comment has no closing quote"); }
        lx->p++;
    }
    lx->start = lx->text = lx->p;
    lx->len = 0;
    if (lx->p >= lx->end) { lx->type = T_END; return; }
    lx->type = lex_token(c);
    if (lx->text == lx->start) lx->len = (uint32_t)(lx->p - lx->start);
    switch (lx->type) {
    case T_IDENT: case T_INT: case T_FLOAT: case T_STRING: case T_CHAR: case T_SYMBOL:
    case T_QUOTED_SYMBOL: case T_RPAREN: case T_RBRACKET: case T_RBRACE:
        lx->operand = true; break;
    default: lx->operand = false;
    }
}

static bool at_word(const Compiler *c, const char *word)
{
    return c->lx.type == T_IDENT && strlen(word) == c->lx.len && memcmp(c->lx.text, word, c->lx.len) == 0;
}
static bool at_binary(const Compiler *c, char ch)
{
    return c->lx.type == T_BINARY && c->lx.len == 1 && *c->lx.text == ch;
}

/* ---- Emitting code ----------------------------------------------------- */

static void emit(Compiler *c, uint32_t byte)
{
    if (c->ncode >= MAX_CODE) vm_error(c->vm, "code is too long");
    c->code[c->ncode++] = (uint8_t)byte;
}

static void grew(Compiler *c) /* the code just emitted pushes a value */
{
    if (++c->fn.depth > c->fn.maxdepth) c->fn.maxdepth = c->fn.depth;
    if (c->fn.maxdepth > 250) vm_error(c->vm, "expression is too complicated");
}
static void shrank(Compiler *c) { c->fn.depth--; }

static void emit_pop(Compiler *c) { emit(c, OP_POP); shrank(c); }

/* Forward jumps return the place to patch once the target is known. */
static uint32_t emit_jump(Compiler *c, Opcode op)
{
    emit(c, op);
    emit(c, 0);
    emit(c, 0);
    if (op != OP_JUMP) shrank(c);
    return c->ncode;
}
static void set_distance(Compiler *c, uint32_t from, uint32_t to)
{
    int distance = (int)to - (int)from;
    c->code[from - 2] = (uint8_t)distance;
    c->code[from - 1] = (uint8_t)(distance >> 8);
}
static void land(Compiler *c, uint32_t jump) { set_distance(c, jump, c->ncode); }
static void emit_loop(Compiler *c, Opcode op, uint32_t target) { set_distance(c, emit_jump(c, op), target); }

static uint32_t literal(Compiler *c, oop o)
{
    for (uint32_t i = 0; i < c->nlits; i++) if (c->lits[i] == o) return i;
    if (c->nlits >= MAX_LITS) vm_error(c->vm, "too many literals");
    c->lits[c->nlits] = o;
    return c->nlits++;
}

static void emit_push(Compiler *c, oop o)
{
    if (o == OOP_NIL) emit(c, OP_PUSH_NIL);
    else if (o == OOP_TRUE) emit(c, OP_PUSH_TRUE);
    else if (o == OOP_FALSE) emit(c, OP_PUSH_FALSE);
    else if (is_int(o) && oop_int(o) >= -128 && oop_int(o) <= 127) {
        emit(c, OP_PUSH_INT8);
        emit(c, (uint8_t)oop_int(o));
    } else {
        uint32_t i = literal(c, o);
        emit(c, OP_PUSH_LIT);
        emit(c, i);
    }
    grew(c);
}

/* Was the receiver just pushed super? Ask before compiling arguments. */
static bool take_super(Compiler *c)
{
    bool is_super = c->super_pending;
    c->super_pending = false;
    return is_super;
}

static void emit_send(Compiler *c, const char *sel, uint32_t n, uint32_t argc, bool to_super)
{
    if (c->super_pending) ERROR(c, "super must be sent a message");
    c->last_super = to_super;
    oop s = intern(c->vm, sel, n);
    c->fn.depth -= argc;
    for (uint32_t i = 0; !to_super && i < SP_COUNT; i++) {
        if (c->vm->special[i] != s) continue;
        emit(c, OP_SEND_SPECIAL);
        emit(c, i);
        return;
    }
    uint32_t i = literal(c, s);
    emit(c, to_super ? OP_SEND_SUPER : OP_SEND);
    emit(c, i);
    emit(c, argc);
}

/* A cascade is only discovered after its first message has been compiled,
 * so the DUP that saves the receiver is slipped in afterwards. */
static void insert_dup(Compiler *c, uint32_t at)
{
    emit(c, 0);
    memmove(c->code + at + 1, c->code + at, c->ncode - at - 1);
    c->code[at] = OP_DUP;
    if (c->trace && !c->first_pass) {
        Trace *t = c->trace;
#define SHIFT(x) ((x) += (x) > at)
        for (uint32_t i = 0; i < t->nstatements; i++) { SHIFT(t->statements[i].from); SHIFT(t->statements[i].to); }
        for (uint32_t i = 0; i < t->nscopes; i++) { SHIFT(t->scopes[i].from); SHIFT(t->scopes[i].env_from); if (t->scopes[i].to != UINT16_MAX) SHIFT(t->scopes[i].to); }
    }
    grew(c);
    /* The arguments compiled after this point sat one deeper than counted. */
    if (++c->fn.maxdepth > 250) vm_error(c->vm, "expression is too complicated");
}

/* ---- Literals ---------------------------------------------------------- */

static void enter(Compiler *c)
{
    if (++c->nesting > MAX_NESTING) ERROR(c, "nested too deeply");
}

/* String contents, un-doubling quotes. */
static oop string_literal(Compiler *c)
{
    if (c->first_pass) return OOP_NIL; /* allocate only once */
    const char *s = c->lx.text;
    uint32_t n = c->lx.len, out = 0;
    for (uint32_t i = 0; i < n; i++, out++) if (s[i] == '\'') i++;
    oop o = om_alloc(c->vm, c->vm->cls[C_String], FMT_BYTES, out);
    uint8_t *d = om_bytes(c->vm, o);
    for (uint32_t i = 0; i < n; i++) {
        *d++ = (uint8_t)s[i];
        if (s[i] == '\'') i++;
    }
    return o;
}

static oop symbol_literal(Compiler *c)
{
    if (c->lx.type != T_QUOTED_SYMBOL) return intern(c->vm, c->lx.text, c->lx.len);
    char buf[MAX_SELECTOR];
    uint32_t n = 0;
    for (uint32_t i = 0; i < c->lx.len; i++) {
        if (n >= sizeof buf) ERROR(c, "symbol is too long");
        buf[n++] = c->lx.text[i];
        if (c->lx.text[i] == '\'') i++;
    }
    return intern(c->vm, buf, n);
}

/* Counted first and then filled in, since fonts and pictures are too long for the stack. */
static oop byte_array(Compiler *c)
{
    VM *vm = c->vm;
    Lexer start = c->lx;
    uint32_t n = 0;
    for (advance(c); c->lx.type != T_RBRACKET; advance(c), n++)
        if (c->lx.type != T_INT || c->lx.value < 0 || c->lx.value > 255)
            ERROR(c, "a ByteArray holds integers from 0 to 255");
    if (c->first_pass) return OOP_NIL;
    oop o = om_alloc(vm, vm->cls[C_ByteArray], FMT_BYTES, n);
    c->lx = start;
    for (uint32_t i = 0; i < n; i++) {
        advance(c);
        om_bytes(vm, o)[i] = (uint8_t)c->lx.value;
    }
    advance(c);
    return o;
}

/* On entry the current token is the opening #( or (; on exit, the ).
 * Elements collect on the VM stack, which is idle during compilation. */
static oop literal_array(Compiler *c)
{
    VM *vm = c->vm;
    enter(c);
    bool outer = c->lx.in_literal;
    c->lx.in_literal = true;
    uint32_t base = vm->sp;
    for (;;) {
        advance(c);
        oop o;
        switch (c->lx.type) {
        case T_RPAREN: goto done;
        case T_END: ERROR(c, "literal array has no closing )");
        case T_INT: o = int_oop(c->lx.value); break;
        case T_FLOAT: o = c->lx.number; break;
        case T_CHAR: o = char_oop((uint32_t)c->lx.value); break;
        case T_STRING: o = string_literal(c); break;
        case T_LIT_ARRAY: case T_LPAREN: o = literal_array(c); break;
        case T_BYTE_ARRAY: o = byte_array(c); break;
        case T_IDENT: case T_KEYWORD: case T_BINARY: case T_SYMBOL: case T_QUOTED_SYMBOL:
            if (at_word(c, "nil")) o = OOP_NIL;
            else if (at_word(c, "true")) o = OOP_TRUE;
            else if (at_word(c, "false")) o = OOP_FALSE;
            else o = symbol_literal(c);
            break;
        default: ERROR(c, "not allowed in a literal array");
        }
        push(vm, o);
    }
done:;
    uint32_t n = vm->sp - base;
    oop a = OOP_NIL;
    if (!c->first_pass) {
        a = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, n);
        for (uint32_t i = 0; i < n; i++) om_store(vm, a, i, vm->stack[base + i]);
    }
    vm->sp = base;
    c->lx.in_literal = outer;
    c->nesting--;
    return a;
}

/* ---- Variables and scopes ---------------------------------------------- */

static uint32_t new_slot(Compiler *c)
{
    if (c->fn.slots >= 250) ERROR(c, "too many variables");
    uint32_t slot = c->fn.slots++;
    if (c->fn.slots > c->fn.maxslots) c->fn.maxslots = c->fn.slots;
    return slot;
}

static bool reserved(const Compiler *c)
{
    static const char *const words[] = {"self", "super", "nil", "true", "false", "thisContext"};
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) if (at_word(c, words[i])) return true;
    return false;
}

static void open_scope(Compiler *c)
{
    if (c->nscopes >= MAX_SCOPES) ERROR(c, "nested too deeply");
    c->scopes[c->nscopes++] = (Scope){.first_var = c->nvars, .first_slot = c->fn.slots, .trace = TRACE_SCOPES};
    if (!c->trace || c->first_pass || c->trace->nscopes >= TRACE_SCOPES) return;
    c->scopes[c->nscopes - 1].trace = c->trace->nscopes;
    c->trace->scopes[c->trace->nscopes].from = c->trace->scopes[c->trace->nscopes].env_from = (uint16_t)c->ncode;
    c->trace->scopes[c->trace->nscopes].to = UINT16_MAX; /* so far */
    c->trace->scopes[c->trace->nscopes].env = false;
    c->trace->scopes[c->trace->nscopes++].level = (uint8_t)c->level;
}

/* Declare the current token in the innermost scope. */
static void declare(Compiler *c, uint32_t slot, bool is_arg)
{
    const char *s = c->lx.text;
    uint32_t n = c->lx.len;
    if (c->lx.type != T_IDENT) ERROR(c, "variable name expected");
    if (reserved(c)) ERROR(c, "%.*s is a reserved word", (int)n, s);
    for (uint32_t i = c->scopes[c->nscopes - 1].first_var; i < c->nvars; i++)
        if (c->vars[i].n == n && memcmp(c->vars[i].s, s, n) == 0)
            ERROR(c, "%.*s is already declared", (int)n, s);
    if (c->nvars >= MAX_VARS || c->ndeclared >= MAX_DECLARED) ERROR(c, "too many variables");
    c->vars[c->nvars++] = (Variable){.s = s, .n = n, .slot = slot, .number = c->ndeclared++,
                                     .level = c->level, .is_arg = is_arg, .trace = TRACE_VARS};
    uint32_t scope = c->scopes[c->nscopes - 1].trace;
    if (!c->trace || c->first_pass || c->trace->nvars >= TRACE_VARS || scope >= TRACE_SCOPES || n > 255) return;
    c->vars[c->nvars - 1].trace = c->trace->nvars;
    c->trace->vars[c->trace->nvars].src = (uint32_t)(s - c->lx.src);
    c->trace->vars[c->trace->nvars].len = (uint8_t)n;
    c->trace->vars[c->trace->nvars].slot = (uint8_t)slot;
    c->trace->vars[c->trace->nvars].env_index = 0;
    c->trace->vars[c->trace->nvars].is_arg = is_arg;
    c->trace->vars[c->trace->nvars++].scope = (uint8_t)scope;
}

/* Parse | a b |, if present, then set up storage for the whole scope.
 * Arguments are already in their slots. */
static void declare_temps(Compiler *c, bool inlined)
{
    Scope *scope = &c->scopes[c->nscopes - 1];
    if (at_binary(c, '|')) {
        for (advance(c); !at_binary(c, '|'); advance(c)) {
            if (c->lx.type != T_IDENT) ERROR(c, "variable name expected");
            declare(c, new_slot(c), false);
        }
        advance(c);
    }
    for (uint32_t i = scope->first_var; i < c->nvars; i++)
        if (c->captured[c->vars[i].number]) c->vars[i].env_index = ++scope->env_size;
    for (uint32_t i = scope->first_var; i < c->nvars; i++)
        if (c->trace && !c->first_pass && c->vars[i].trace < TRACE_VARS) c->trace->vars[c->vars[i].trace].env_index = (uint8_t)c->vars[i].env_index;
    if (scope->env_size) {
        emit(c, OP_NEW_ENV);
        emit(c, scope->env_size);
    }
    for (uint32_t i = scope->first_var; i < c->nvars; i++) {
        const Variable *v = &c->vars[i];
        if (v->env_index && v->is_arg) {
            emit(c, OP_PUSH_TEMP);
            emit(c, v->slot);
            grew(c);
            emit(c, OP_STORE_ENV);
            emit(c, 0);
            emit(c, v->env_index);
            emit_pop(c);
        } else if (inlined && !v->env_index && !v->is_arg) {
            /* In a loop, temps start as nil every time round. */
            emit_push(c, OOP_NIL);
            emit(c, OP_STORE_TEMP);
            emit(c, v->slot);
            emit_pop(c);
        }
    }
}

static void close_scope(Compiler *c, bool inlined)
{
    const Scope *scope = &c->scopes[--c->nscopes];
    if (c->trace && !c->first_pass && scope->trace < TRACE_SCOPES) c->trace->scopes[scope->trace].to = (uint16_t)c->ncode;
    if (inlined && scope->env_size) emit(c, OP_POP_ENV);
    c->nvars = scope->first_var;
    c->fn.slots = scope->first_slot;
}

/* Where a name leads: emit the push or store instruction and operands. */
typedef struct { Opcode push, store; int noperands; uint32_t a, b; bool is_arg; } Place;

static bool find_local(Compiler *c, const char *s, uint32_t n, Place *place)
{
    for (uint32_t i = c->nvars; i-- > 0;) {
        const Variable *v = &c->vars[i];
        if (v->n != n || memcmp(v->s, s, n) != 0) continue;
        if (v->level != c->level) c->captured[v->number] = 1;
        if (!v->env_index) {
            *place = (Place){OP_PUSH_TEMP, OP_STORE_TEMP, 1, v->slot, 0, v->is_arg};
            return true;
        }
        uint32_t out = 0; /* environments entered since the declaration */
        for (uint32_t k = c->nscopes; k-- > 0 && c->scopes[k].first_var > i;) out += c->scopes[k].env_size != 0;
        *place = (Place){OP_PUSH_ENV, OP_STORE_ENV, 2, out, v->env_index, v->is_arg};
        return true;
    }
    VM *vm = c->vm;
    for (oop cls = c->cls; cls != OOP_NIL; cls = om_get(vm, cls, CLASS_SUPER)) {
        oop names = om_get(vm, cls, CLASS_INSTVARS);
        if (names == OOP_NIL) continue;
        uint32_t count = om_size(vm, names);
        for (uint32_t i = 0; i < count; i++) {
            oop name = om_get(vm, names, i);
            if (om_size(vm, name) != n || memcmp(om_bytes(vm, name), s, n) != 0) continue;
            *place = (Place){OP_PUSH_FIELD, OP_STORE_FIELD, 1, class_fields(vm, cls) - count + i, 0, false};
            return true;
        }
    }
    return false;
}

static void emit_place(Compiler *c, Opcode op, const Place *place)
{
    emit(c, op);
    emit(c, place->a);
    if (place->noperands == 2) emit(c, place->b);
}

static void variable(Compiler *c)
{
    const char *s = c->lx.text;
    uint32_t n = c->lx.len;
    Place place;
    if (at_word(c, "thisContext")) ERROR(c, "thisContext is not supported yet");
    if (at_word(c, "nil")) { emit_push(c, OOP_NIL); return; }
    if (at_word(c, "true")) { emit_push(c, OOP_TRUE); return; }
    if (at_word(c, "false")) { emit_push(c, OOP_FALSE); return; }
    if (at_word(c, "super")) {
        if (c->cls == OOP_NIL) ERROR(c, "super only makes sense in a method");
        emit(c, OP_PUSH_SELF);
        c->super_pending = true;
    } else if (at_word(c, "self")) {
        emit(c, OP_PUSH_SELF);
    } else if (find_local(c, s, n, &place)) {
        emit_place(c, place.push, &place);
    } else {
        oop assoc = idict_get(c->vm, c->vm->globals, intern(c->vm, s, n));
        if (assoc == OOP_NONE) ERROR(c, "undeclared variable %.*s", (int)n, s);
        uint32_t i = literal(c, assoc);
        emit(c, OP_PUSH_GLOBAL);
        emit(c, i);
    }
    grew(c);
}

/* ---- Blocks ------------------------------------------------------------ */

static void expression(Compiler *c);

/* Compile statements up to the closing token. Leaves exactly one value on
 * the stack: the last statement's, or nil if there are none. */
typedef enum { NO_STATEMENTS, HAS_VALUE, RETURNED } Ending;
static Ending statements(Compiler *c, TokenType close)
{
    Ending ending = NO_STATEMENTS;
    while (c->lx.type != close && c->lx.type != T_END) {
        if (ending == RETURNED) ERROR(c, "statement after ^ can never run");
        if (ending == HAS_VALUE) emit_pop(c);
        ending = HAS_VALUE;
        uint32_t from = c->ncode;
        const char *src = c->lx.start;
        if (c->lx.type == T_CARET) {
            advance(c);
            expression(c);
            emit(c, c->level ? OP_RETURN_HOME : OP_RETURN_TOP);
            ending = RETURNED;
        } else {
            expression(c);
        }
        if (c->trace && !c->first_pass && c->trace->nstatements < TRACE_STATEMENTS) {
            const char *end = c->lx.type == T_END ? c->lx.end : c->lx.start;
            while (end > src && isspace((unsigned char)end[-1])) end--;
            c->trace->statements[c->trace->nstatements].from = (uint16_t)from;
            c->trace->statements[c->trace->nstatements].to = (uint16_t)c->ncode;
            c->trace->statements[c->trace->nstatements].src_from = (uint32_t)(src - c->lx.src);
            c->trace->statements[c->trace->nstatements++].src_to = (uint32_t)(end - c->lx.src);
        }
        if (c->lx.type == T_PERIOD) advance(c);
        else if (c->lx.type != close && c->lx.type != T_END) ERROR(c, "end of statement expected");
    }
    if (c->lx.type != close) ERROR(c, "] expected, but the code ends here");
    if (ending == NO_STATEMENTS) emit_push(c, OOP_NIL);
    return ending;
}

/* A real block, which becomes a BlockClosure. Starts at [ and ends at ]. */
static void block(Compiler *c)
{
    enter(c);
    emit(c, OP_PUSH_BLOCK);
    uint32_t operands = c->ncode;
    for (int i = 0; i < 5; i++) emit(c, 0);

    Function outer = c->fn;
    c->fn = (Function){0};
    c->level++;
    open_scope(c);
    uint32_t nargs = 0;
    advance(c);
    for (; c->lx.type == T_COLON; nargs++) {
        advance(c);
        if (nargs >= MAX_ARGS) ERROR(c, "too many arguments");
        declare(c, new_slot(c), true);
        advance(c);
    }
    if (nargs && at_binary(c, '|')) advance(c);
    else if (nargs && c->lx.type != T_RBRACKET) ERROR(c, "| expected after the block arguments");
    declare_temps(c, false);
    statements(c, T_RBRACKET);
    emit(c, OP_RETURN_TOP);
    close_scope(c, false);
    c->level--;

    uint32_t len = c->ncode - operands - 5;
    c->code[operands] = (uint8_t)nargs;
    c->code[operands + 1] = (uint8_t)c->fn.maxslots;
    c->code[operands + 2] = (uint8_t)c->fn.maxdepth;
    c->code[operands + 3] = (uint8_t)len;
    c->code[operands + 4] = (uint8_t)(len >> 8);
    c->fn = outer;
    c->nesting--;
    grew(c);
}

/* A literal block compiled in place, leaving its value on the stack. */
typedef enum {
    ARG_NONE, /* the block takes no argument */
    ARG_SLOT, /* it takes one, already in the given slot */
    ARG_TOP   /* it may take one, on top of the stack; popped either way */
} ArgSource;
static void inline_block(Compiler *c, ArgSource source, uint32_t slot)
{
    enter(c);
    open_scope(c);
    if (source == ARG_TOP) slot = new_slot(c);
    advance(c);
    bool has_arg = c->lx.type == T_COLON;
    if (has_arg != (source == ARG_SLOT) && source != ARG_TOP)
        ERROR(c, "this block must take %s", has_arg ? "no arguments" : "one argument");
    if (has_arg) {
        advance(c);
        declare(c, slot, true);
        advance(c);
        if (at_binary(c, '|')) advance(c);
        else if (c->lx.type != T_RBRACKET) ERROR(c, "this block must take one argument, followed by |");
    }
    if (source == ARG_TOP) {
        if (has_arg) {
            emit(c, OP_STORE_TEMP);
            emit(c, slot);
        }
        emit_pop(c);
    }
    declare_temps(c, true);
    statements(c, T_RBRACKET);
    close_scope(c, true);
    c->nesting--;
    advance(c);
}

/* ---- Looking ahead for messages to inline ------------------------------ */

static bool ends_message(TokenType t)
{
    return t == T_END || t == T_PERIOD || t == T_SEMICOLON || t == T_RPAREN || t == T_RBRACKET || t == T_RBRACE;
}

/* Skip one token, or a whole bracketed group. */
static void skip(Compiler *c)
{
    int depth = 0;
    do {
        switch (c->lx.type) {
        case T_LPAREN: case T_LIT_ARRAY: case T_BYTE_ARRAY: case T_LBRACKET: case T_LBRACE: depth++; break;
        case T_RPAREN: case T_RBRACKET: case T_RBRACE: depth--; break;
        case T_END: return; /* unbalanced; the real parse will complain */
        default: break;
        }
        advance(c);
    } while (depth > 0);
}

typedef enum {
    M_NONE, M_ifTrue, M_ifFalse, M_ifTrue_ifFalse, M_ifFalse_ifTrue, M_and, M_or,
    M_ifNil, M_ifNotNil, M_ifNil_ifNotNil, M_ifNotNil_ifNil,
    M_to_do, M_to_by_do, M_timesRepeat, M_whileTrue, M_whileFalse
} Inlined;

/* args: b = literal block, i = nonzero integer literal, x = anything */
static const struct { const char *selector, *args; Inlined message; } inlinable[] = {
    {"ifTrue:", "b", M_ifTrue}, {"ifFalse:", "b", M_ifFalse},
    {"ifTrue:ifFalse:", "bb", M_ifTrue_ifFalse}, {"ifFalse:ifTrue:", "bb", M_ifFalse_ifTrue},
    {"and:", "b", M_and}, {"or:", "b", M_or},
    {"ifNil:", "b", M_ifNil}, {"ifNotNil:", "b", M_ifNotNil},
    {"ifNil:ifNotNil:", "bb", M_ifNil_ifNotNil}, {"ifNotNil:ifNil:", "bb", M_ifNotNil_ifNil},
    {"to:do:", "xb", M_to_do}, {"to:by:do:", "xib", M_to_by_do}, {"timesRepeat:", "b", M_timesRepeat},
    {"whileTrue:", "b", M_whileTrue}, {"whileFalse:", "b", M_whileFalse},
};

/* At the first keyword of a message: can the whole message be inlined?
 * Leaves the tokenizer where it was. */
static Inlined scan_message(Compiler *c)
{
    Lexer saved = c->lx;
    char sel[24], args[4];
    uint32_t n = 0, nargs = 0;
    Inlined found = M_NONE;
    /* No keyword that starts an inlined message is longer than this. */
    if (c->lx.len > 12) return M_NONE;
    while (c->lx.type == T_KEYWORD) {
        if (n + c->lx.len >= sizeof sel || nargs >= 3) goto done;
        memcpy(sel + n, c->lx.text, c->lx.len);
        n += c->lx.len;
        advance(c);
        char kind = c->lx.type == T_LBRACKET ? 'b' : c->lx.type == T_INT && c->lx.value ? 'i' : 'x';
        skip(c);
        if (c->lx.type != T_KEYWORD && !ends_message(c->lx.type)) kind = 'x';
        args[nargs++] = kind;
        while (c->lx.type != T_KEYWORD && !ends_message(c->lx.type)) skip(c);
    }
    if (c->lx.type == T_SEMICOLON) goto done; /* cascades need a real receiver */
    sel[n] = 0;
    for (size_t i = 0; i < sizeof inlinable / sizeof inlinable[0]; i++) {
        if (strcmp(sel, inlinable[i].selector) != 0) continue;
        found = inlinable[i].message;
        for (uint32_t k = 0; k < nargs; k++)
            if (inlinable[i].args[k] != 'x' && inlinable[i].args[k] != args[k]) found = M_NONE;
    }
done:
    c->lx = saved;
    return found;
}

/* ---- Expressions ------------------------------------------------------- */

/* { a. b. c } evaluates each expression and collects the values. */
static void brace_array(Compiler *c)
{
    uint32_t n = 0;
    advance(c);
    while (c->lx.type != T_RBRACE) {
        expression(c);
        n++;
        if (c->lx.type == T_PERIOD) advance(c);
        else if (c->lx.type != T_RBRACE) ERROR(c, "} expected");
    }
    emit(c, OP_MAKE_ARRAY);
    emit(c, n); /* the limit on stack depth keeps n below 256 */
    c->fn.depth -= n;
    grew(c);
}

static void primary(Compiler *c)
{
    switch (c->lx.type) {
    case T_IDENT: variable(c); break;
    case T_INT: emit_push(c, int_oop(c->lx.value)); break;
    case T_FLOAT: emit_push(c, c->lx.number); break;
    case T_CHAR: emit_push(c, char_oop((uint32_t)c->lx.value)); break;
    case T_STRING: emit_push(c, string_literal(c)); break;
    case T_SYMBOL: case T_QUOTED_SYMBOL: emit_push(c, symbol_literal(c)); break;
    case T_LIT_ARRAY: emit_push(c, literal_array(c)); break;
    case T_BYTE_ARRAY: emit_push(c, byte_array(c)); break;
    case T_LPAREN:
        advance(c);
        expression(c);
        if (c->lx.type != T_RPAREN) ERROR(c, ") expected");
        break;
    case T_LBRACKET: block(c); break;
    case T_LBRACE: brace_array(c); break;
    case T_END: ERROR(c, "expression expected, but the code ends here");
    default: ERROR(c, "expression expected");
    }
    advance(c);
}

/* The message parsers return the code position just after the receiver of
 * the last message they compiled (where a cascade needs its DUP), or -1 if
 * they compiled no message. The receiver itself is already on the stack. */

static int unary_messages(Compiler *c)
{
    int at = -1;
    while (c->lx.type == T_IDENT) {
        at = (int)c->ncode;
        emit_send(c, c->lx.text, c->lx.len, 0, take_super(c));
        advance(c);
    }
    return at;
}

static void binary_message(Compiler *c)
{
    const char *s = c->lx.text;
    uint32_t n = c->lx.len;
    bool to_super = take_super(c);
    advance(c);
    primary(c);
    unary_messages(c);
    emit_send(c, s, n, 1, to_super);
}

static int binary_messages(Compiler *c)
{
    int at = -1;
    while (c->lx.type == T_BINARY) {
        at = (int)c->ncode;
        binary_message(c);
    }
    return at;
}

static void keyword_argument(Compiler *c)
{
    primary(c);
    unary_messages(c);
    binary_messages(c);
}

/* One arm of a conditional: a block, or nil where there is no block. */
static void arm(Compiler *c, bool present)
{
    if (present) inline_block(c, ARG_NONE, 0);
    else emit_push(c, OOP_NIL);
}

/* The receiver is on the stack; jump past the first arm on `skip_if`. */
static void conditional(Compiler *c, Opcode skip_if, bool two_arms)
{
    advance(c);
    uint32_t to_else = emit_jump(c, skip_if);
    arm(c, true);
    uint32_t to_end = emit_jump(c, OP_JUMP);
    shrank(c); /* only one of the arms leaves its value */
    land(c, to_else);
    if (two_arms) advance(c);
    arm(c, two_arms);
    land(c, to_end);
}

static void short_circuit(Compiler *c, Opcode skip_if, oop answer)
{
    advance(c);
    uint32_t to_else = emit_jump(c, skip_if);
    arm(c, true);
    uint32_t to_end = emit_jump(c, OP_JUMP);
    shrank(c);
    land(c, to_else);
    emit_push(c, answer);
    land(c, to_end);
}

/* The receiver stays on the stack during the test, as the value of the
 * missing arm or the argument of ifNotNil:. */
static void nil_test(Compiler *c, Inlined m)
{
    bool nil_first = m == M_ifNil || m == M_ifNil_ifNotNil;
    bool two_arms = m == M_ifNil_ifNotNil || m == M_ifNotNil_ifNil;
    advance(c);
    emit(c, OP_DUP);
    grew(c);
    uint32_t to_else = emit_jump(c, nil_first ? OP_JUMP_NOT_NIL : OP_JUMP_NIL);
    for (int i = 0; i < (two_arms ? 2 : 1); i++) {
        bool nil_arm = nil_first == (i == 0);
        if (nil_arm) {
            emit_pop(c);
            inline_block(c, ARG_NONE, 0);
        } else {
            inline_block(c, ARG_TOP, 0);
        }
        if (i == 0 && two_arms) {
            uint32_t to_end = emit_jump(c, OP_JUMP);
            land(c, to_else);
            to_else = to_end;
            advance(c); /* the depth is the same again: receiver on top */
        }
    }
    land(c, to_else);
}

static void store_slot(Compiler *c, uint32_t slot) { emit(c, OP_STORE_TEMP); emit(c, slot); }
static void push_slot(Compiler *c, uint32_t slot) { emit(c, OP_PUSH_TEMP); emit(c, slot); grew(c); }

/* to:do:, to:by:do: and timesRepeat:. The counter and limit live in two
 * extra slots. The receiver stays on the stack as the result. */
static void counted_loop(Compiler *c, Inlined m)
{
    uint32_t mark = c->fn.slots;
    uint32_t counter = new_slot(c), limit = new_slot(c);
    int32_t step = 1;
    advance(c);
    if (m == M_timesRepeat) {
        store_slot(c, limit);
        emit_push(c, int_oop(1));
        store_slot(c, counter);
        emit_pop(c);
    } else {
        store_slot(c, counter);
        keyword_argument(c);
        store_slot(c, limit);
        emit_pop(c);
        advance(c); /* by: or do: */
        if (m == M_to_by_do) {
            step = c->lx.value;
            advance(c);
            advance(c);
        }
    }
    uint32_t top = c->ncode;
    push_slot(c, counter);
    push_slot(c, limit);
    emit_send(c, step > 0 ? "<=" : ">=", 2, 1, false);
    uint32_t to_end = emit_jump(c, OP_JUMP_FALSE);
    inline_block(c, m == M_timesRepeat ? ARG_NONE : ARG_SLOT, counter);
    emit_pop(c);
    push_slot(c, counter);
    emit_push(c, int_oop(step));
    emit_send(c, "+", 1, 1, false);
    store_slot(c, counter);
    emit_pop(c);
    emit_loop(c, OP_JUMP, top);
    land(c, to_end);
    c->fn.slots = mark;
}

static bool inline_message(Compiler *c)
{
    if (c->super_pending) return false;
    Inlined m = scan_message(c);
    switch (m) {
    case M_ifTrue: conditional(c, OP_JUMP_FALSE, false); return true;
    case M_ifFalse: conditional(c, OP_JUMP_TRUE, false); return true;
    case M_ifTrue_ifFalse: conditional(c, OP_JUMP_FALSE, true); return true;
    case M_ifFalse_ifTrue: conditional(c, OP_JUMP_TRUE, true); return true;
    case M_and: short_circuit(c, OP_JUMP_FALSE, OOP_FALSE); return true;
    case M_or: short_circuit(c, OP_JUMP_TRUE, OOP_TRUE); return true;
    case M_ifNil: case M_ifNotNil: case M_ifNil_ifNotNil: case M_ifNotNil_ifNil: nil_test(c, m); return true;
    case M_to_do: case M_to_by_do: case M_timesRepeat: counted_loop(c, m); return true;
    default: return false; /* whileTrue: needs a literal block as receiver */
    }
}

/* At [ starting an expression: compile [..] whileTrue: [..] and the like
 * as a loop. Returns false, having done nothing, if it is not one. */
static bool while_loop(Compiler *c)
{
    Lexer saved = c->lx;
    skip(c);
    bool unary = at_word(c, "whileTrue") || at_word(c, "whileFalse"), repeat = at_word(c, "repeat");
    bool until = at_word(c, "whileFalse");
    if (c->lx.type == T_KEYWORD) {
        Inlined m = scan_message(c);
        until = m == M_whileFalse;
        if (m != M_whileTrue && !until) { c->lx = saved; return false; }
    } else if (unary || repeat) {
        advance(c);
        if (c->lx.type == T_SEMICOLON) { c->lx = saved; return false; }
    } else {
        c->lx = saved;
        return false;
    }
    c->lx = saved;

    uint32_t top = c->ncode;
    inline_block(c, ARG_NONE, 0);
    advance(c);
    if (repeat) {
        emit_pop(c);
        emit_loop(c, OP_JUMP, top);
    } else if (unary) {
        emit_loop(c, until ? OP_JUMP_FALSE : OP_JUMP_TRUE, top);
    } else {
        uint32_t to_end = emit_jump(c, until ? OP_JUMP_TRUE : OP_JUMP_FALSE);
        inline_block(c, ARG_NONE, 0);
        emit_pop(c);
        emit_loop(c, OP_JUMP, top);
        land(c, to_end);
    }
    emit_push(c, OOP_NIL);
    return true;
}

static int keyword_message(Compiler *c)
{
    if (c->lx.type != T_KEYWORD) return -1;
    int at = (int)c->ncode;
    if (inline_message(c)) return at;
    bool to_super = take_super(c);
    char sel[MAX_SELECTOR];
    uint32_t n = 0, argc = 0;
    while (c->lx.type == T_KEYWORD) {
        if (n + c->lx.len > sizeof sel) ERROR(c, "selector is too long");
        if (argc >= MAX_ARGS) ERROR(c, "too many arguments");
        memcpy(sel + n, c->lx.text, c->lx.len);
        n += c->lx.len;
        argc++;
        advance(c);
        keyword_argument(c);
        if (c->super_pending) ERROR(c, "super must be sent a message");
    }
    emit_send(c, sel, n, argc, to_super);
    return at;
}

static void cascade(Compiler *c, int at)
{
    if (at < 0) ERROR(c, "a cascade (;) must follow a message");
    bool to_super = c->last_super;
    while (c->lx.type == T_SEMICOLON) {
        insert_dup(c, (uint32_t)at);
        advance(c);
        emit_pop(c);
        at = (int)c->ncode;
        c->super_pending = to_super;
        if (c->lx.type == T_IDENT) {
            emit_send(c, c->lx.text, c->lx.len, 0, take_super(c));
            advance(c);
        } else if (c->lx.type == T_BINARY) {
            binary_message(c);
        } else if (keyword_message(c) < 0) {
            ERROR(c, "message expected after ;");
        }
    }
}

/* If the current tokens are "name :=", consume them. */
static bool assignment_target(Compiler *c, const char **s, uint32_t *n)
{
    if (c->lx.type != T_IDENT) return false;
    const char *p = c->lx.p;
    while (p < c->lx.end && isspace((unsigned char)*p)) p++;
    if (c->lx.end - p < 2 || p[0] != ':' || p[1] != '=') return false;
    if (reserved(c)) ERROR(c, "cannot assign to %.*s", (int)c->lx.len, c->lx.text);
    *s = c->lx.text;
    *n = c->lx.len;
    advance(c);
    advance(c);
    return true;
}

static void assignment(Compiler *c, const char *s, uint32_t n)
{
    VM *vm = c->vm;
    Place place;
    if (find_local(c, s, n, &place)) {
        if (place.is_arg) ERROR_AT(c, s, "cannot assign to argument %.*s", (int)n, s);
        expression(c);
        emit_place(c, place.store, &place);
        return;
    }
    oop sym = intern(vm, s, n);
    oop assoc = idict_get(vm, vm->globals, sym);
    if (assoc != OOP_NONE) {
        oop v = om_get(vm, assoc, ASSOC_VALUE);
        if (is_class(vm, v) && om_get(vm, v, CLASS_NAME) == sym)
            ERROR_AT(c, s, "cannot assign to class %.*s", (int)n, s);
    } else if (!c->doit) {
        ERROR_AT(c, s, "undeclared variable %.*s", (int)n, s);
    }
    expression(c); /* before defining the name, so x := x + 1 needs an x */
    assoc = idict_get(vm, vm->globals, sym);
    if (assoc == OOP_NONE) {
        assoc = om_alloc(vm, vm->cls[C_Association], FMT_FIXED, ASSOC_SIZE);
        om_store(vm, assoc, ASSOC_KEY, sym);
        vm->globals = idict_put(vm, vm->globals, sym, assoc);
    }
    uint32_t i = literal(c, assoc);
    emit(c, OP_STORE_GLOBAL);
    emit(c, i);
}

static void expression(Compiler *c)
{
    const char *s;
    uint32_t n;
    enter(c);
    if (assignment_target(c, &s, &n)) {
        assignment(c, s, n);
    } else {
        if (c->lx.type != T_LBRACKET || !while_loop(c)) primary(c);
        int at = unary_messages(c);
        int b = binary_messages(c);
        if (b >= 0) at = b;
        int k = keyword_message(c);
        if (k >= 0) at = k;
        if (c->super_pending) ERROR(c, "super must be sent a message");
        if (c->lx.type == T_SEMICOLON) cascade(c, at);
    }
    c->nesting--;
}

/* ---- Methods and do-its ------------------------------------------------ */

static void body(Compiler *c)
{
    declare_temps(c, false);
    Ending ending = statements(c, T_END);
    if (ending == RETURNED) return;
    if (!c->doit) {
        emit_pop(c);
        emit(c, OP_PUSH_SELF);
        grew(c);
    }
    emit(c, OP_RETURN_TOP);
}

static oop finish(Compiler *c, oop selector, uint32_t nargs)
{
    VM *vm = c->vm;
    bool keep = vm->keep_source && !c->extra, typed = keep && !c->doit && !vm->from_link; /* a do-it keeps it for the debugger */
    oop source = OOP_NIL;
    if (keep) source = new_string(vm, C_String, c->lx.src, (uint32_t)(c->lx.end - c->lx.src));
    push(vm, source);
    uint32_t fixed = (METHOD_FIXED + c->nlits) * 4;
    oop m = om_alloc(vm, vm->cls[C_CompiledMethod], FMT_METHOD, fixed + c->ncode);
    /* unwind() knows the variables of these two. */
    bool unwinds_ = !c->doit && c->cls == vm->cls[C_BlockClosure] && nargs == 1 && c->fn.maxslots == UNWIND_TEMPS &&
                    (selector_is(vm, selector, "ensure:") || selector_is(vm, selector, "ifCurtailed:"));
    /* Nor do these work without the VM, see exceptions.c. */
    bool handler = !c->doit && c->cls == vm->cls[C_BlockClosure] && nargs == 2 && c->fn.maxslots == HANDLER_TEMPS - 1 && selector_is(vm, selector, "on:do:");
    bool signals = !c->doit && c->cls == vm->cls[C_Exception] && nargs == 0 && c->fn.maxslots == 1 && selector_is(vm, selector, "signal");
    om_store(vm, m, METHOD_SHAPE, int_oop((int32_t)((unwinds_ ? METHOD_UNWIND : 0) | (handler ? METHOD_HANDLER : 0) | (signals ? METHOD_SIGNAL : 0) | (typed ? METHOD_TYPED : 0) | c->nlits << 12 | nargs << 8 | c->fn.maxslots)));
    om_store(vm, m, METHOD_LIMITS, int_oop((int32_t)c->fn.maxdepth));
    om_store(vm, m, METHOD_SELECTOR, selector);
    om_store(vm, m, METHOD_CLASS, c->cls);
    om_store(vm, m, METHOD_SOURCE, source);
    for (uint32_t i = 0; i < c->nlits; i++) om_store(vm, m, METHOD_FIXED + i, c->lits[i]);
    memcpy(om_bytes(vm, m) + fixed, c->code, c->ncode);
    vm->sp--;
    vm->compiler_lits = NULL;
    return m;
}

static void start_pass(Compiler *c, const char *src, size_t n)
{
    memset((char *)c + offsetof(Compiler, code), 0, sizeof *c - offsetof(Compiler, code));
    c->lx = (Lexer){.src = src, .p = src, .start = src, .end = src + n};
    open_scope(c);
    if (c->extra) {
        for (uint32_t i = 0; i < c->extra->n; i++)
            c->vars[c->nvars++] = (Variable){.s = c->extra->vars[i].s, .n = c->extra->vars[i].n, .number = c->ndeclared++,
                                             .env_index = i + 1, .is_arg = c->extra->vars[i].is_arg, .trace = TRACE_VARS};
        c->scopes[0].env_size = c->extra->n;
        open_scope(c);
    }
    advance(c);
}

static void init_compiler(Compiler *c, VM *vm, oop cls)
{
    c->vm = vm;
    c->cls = cls;
    c->doit = cls == OOP_NIL;
    c->trace = NULL;
    c->extra = NULL;
    memset(c->captured, 0, sizeof c->captured);
    c->nlits = 0;
    vm->compiler_lits = c->lits;
    vm->compiler_nlits = &c->nlits;
}

static oop doit(Compiler *cp, const char *src, size_t n)
{
    for (int pass = 1; pass <= 2; pass++) {
        cp->first_pass = pass == 1;
        start_pass(cp, src, n);
        body(cp);
    }
    return finish(cp, OOP_NIL, 0);
}

oop compile_doit(VM *vm, const char *src, size_t n)
{
    Compiler c;
    init_compiler(&c, vm, OOP_NIL);
    return doit(&c, src, n);
}

oop compile_in_frame(VM *vm, oop cls, const char *src, size_t n, const ExtraVars *extra)
{
    Compiler c;
    init_compiler(&c, vm, cls);
    c.doit = true;
    c.extra = extra->n ? extra : NULL;
    if (extra->n > MAX_VARS / 2) vm_error(vm, "too many variables");
    return doit(&c, src, n);
}

/* Parses the method's name and arguments; returns the argument count. */
static uint32_t method_pattern(Compiler *c, oop *selector)
{
    char sel[MAX_SELECTOR];
    uint32_t len = 0, nargs = 0;
    TokenType kind = c->lx.type;
    if (kind != T_IDENT && kind != T_BINARY && kind != T_KEYWORD) ERROR(c, "method name expected");
    do {
        if (len + c->lx.len > sizeof sel) ERROR(c, "selector is too long");
        if (nargs >= MAX_ARGS) ERROR(c, "too many arguments");
        memcpy(sel + len, c->lx.text, c->lx.len);
        len += c->lx.len;
        advance(c);
        if (kind == T_IDENT) break;
        declare(c, new_slot(c), true);
        nargs++;
        advance(c);
    } while (kind == T_KEYWORD && c->lx.type == T_KEYWORD);
    *selector = intern(c->vm, sel, len);
    return nargs;
}

oop compile_method(VM *vm, oop cls, const char *src, size_t n)
{
    Compiler c;
    oop selector = OOP_NIL;
    uint32_t nargs = 0;
    init_compiler(&c, vm, cls);
    for (int pass = 1; pass <= 2; pass++) {
        c.first_pass = pass == 1;
        start_pass(&c, src, n);
        nargs = method_pattern(&c, &selector);
        body(&c);
    }
    oop m = finish(&c, selector, nargs);
    install_method(vm, cls, selector, m);
    return m;
}

void compile_trace(VM *vm, oop method, oop source, Trace *trace)
{
    Compiler c;
    oop selector = om_get(vm, method, METHOD_SELECTOR);
    trace->nstatements = trace->nscopes = trace->nvars = 0;
    init_compiler(&c, vm, om_get(vm, method, METHOD_CLASS));
    c.doit = selector == OOP_NIL;
    c.trace = trace;
    vm->pinned = source;
    for (int pass = 1; pass <= 2; pass++) {
        c.first_pass = pass == 1;
        start_pass(&c, (const char *)om_bytes(vm, source), om_size(vm, source));
        if (!c.doit) method_pattern(&c, &selector);
        body(&c);
    }
    vm->pinned = OOP_NONE;
    vm->compiler_lits = NULL;
    trace->ncode = c.ncode;
    if (c.ncode != om_size(vm, method) - (METHOD_FIXED + method_info(vm, method).nlits) * 4) vm_error(vm, "the source does not fit the method");
}
