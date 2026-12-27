/*
 * Anion OS Self-Hosting C Compiler & Static EF+ef_ (.ef) Linker
 * Compiles C -> i386 machine code, links crt0.o + libef.o + libc.a (ar/ELF32),
 * and emits native EF+ef_ (.ef) executables inside Anion OS.
 */
#include "efos.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BASE_VADDR      0x00400000u
#define MAX_CODE        (512u * 1024u)
#define MAX_RODATA      (256u * 1024u)
#define MAX_DATA        (256u * 1024u)
#define MAX_BSS         (512u * 1024u)
#define MAX_SYMS        8192
#define MAX_RELS        16384
#define MAX_MACROS      512
#define MAX_LOCALS      128
#define MAX_LOOPS       32

static void die(const char *fmt, ...)
{
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    printf("cc: error: %s\n", msg);
    exit(1);
}

static bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static bool is_alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool is_alnum(char c)
{
    return is_alpha(c) || is_digit(c);
}

static bool is_hex(char c)
{
    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/* ---------------- Section Buffers ---------------- */
enum {
    SEC_NONE = 0,
    SEC_TEXT = 1,
    SEC_RODATA = 2,
    SEC_DATA = 3,
    SEC_BSS = 4,
    SEC_TDATA = 5,
    SEC_TBSS = 6
};

static uint8_t  sec_text[MAX_CODE];
static uint32_t text_len = 0;

static uint8_t  sec_rodata[MAX_RODATA];
static uint32_t rodata_len = 0;

static uint8_t  sec_data[MAX_DATA];
static uint32_t data_len = 0;

static uint32_t bss_len = 0;

static uint8_t  sec_tdata[4096];
static uint32_t tdata_len = 0;
static uint32_t tbss_len = 0;

static uint32_t align_up(uint32_t v, uint32_t a)
{
    return (a <= 1u) ? v : ((v + a - 1u) & ~(a - 1u));
}

static uint32_t emit_rodata(const void *p, uint32_t n, uint32_t align)
{
    rodata_len = align_up(rodata_len, align);
    if (rodata_len + n > MAX_RODATA)
        die(".rodata overflow");
    uint32_t off = rodata_len;
    memcpy(sec_rodata + off, p, n);
    rodata_len += n;
    return off;
}

static uint32_t emit_data(const void *p, uint32_t n, uint32_t align)
{
    data_len = align_up(data_len, align);
    if (data_len + n > MAX_DATA)
        die(".data overflow");
    uint32_t off = data_len;
    if (p)
        memcpy(sec_data + off, p, n);
    else
        memset(sec_data + off, 0, n);
    data_len += n;
    return off;
}

static uint32_t alloc_bss(uint32_t n, uint32_t align)
{
    bss_len = align_up(bss_len, align);
    if (bss_len + n > MAX_BSS)
        die(".bss overflow");
    uint32_t off = bss_len;
    bss_len += n;
    return off;
}

/* ---------------- Symbol & Relocation Tables ---------------- */
typedef struct {
    char     name[96];
    uint8_t  sec;
    uint8_t  bind;      /* 0=local, 1=global, 2=weak */
    uint32_t offset;
    uint32_t size;
    uint32_t vaddr;
} sym_t;

typedef struct {
    uint8_t  sec;
    uint32_t offset;
    int      sym_idx;
    uint8_t  type;
    int32_t  addend;
} reloc_t;

static sym_t    syms[MAX_SYMS];
static int      num_syms = 0;
static reloc_t  rels[MAX_RELS];
static int      num_rels = 0;

static int find_global_sym(const char *name)
{
    for (int i = 0; i < num_syms; i++) {
        if (syms[i].bind != 0 && strcmp(syms[i].name, name) == 0)
            return i;
    }
    return -1;
}

static int add_sym(const char *name, uint8_t sec, uint8_t bind,
                   uint32_t offset, uint32_t size)
{
    if (bind != 0) {
        int idx = find_global_sym(name);
        if (idx >= 0) {
            if (sec != SEC_NONE) {
                if (syms[idx].sec == SEC_NONE ||
                    (syms[idx].bind == 2 && bind == 1)) {
                    syms[idx].sec = sec;
                    syms[idx].bind = bind;
                    syms[idx].offset = offset;
                    syms[idx].size = size;
                }
            }
            return idx;
        }
    }
    if (num_syms >= MAX_SYMS)
        die("symbol table full");
    int idx = num_syms++;
    strncpy(syms[idx].name, name, sizeof(syms[idx].name) - 1);
    syms[idx].name[sizeof(syms[idx].name) - 1] = '\0';
    syms[idx].sec = sec;
    syms[idx].bind = bind;
    syms[idx].offset = offset;
    syms[idx].size = size;
    syms[idx].vaddr = 0;
    return idx;
}

static void add_reloc(uint8_t sec, uint32_t offset, int sym_idx,
                      uint8_t type, int32_t addend)
{
    if (num_rels >= MAX_RELS)
        die("relocation table full");
    rels[num_rels].sec = sec;
    rels[num_rels].offset = offset;
    rels[num_rels].sym_idx = sym_idx;
    rels[num_rels].type = type;
    rels[num_rels].addend = addend;
    num_rels++;
}

/* ---------------- File I/O via Anion VFS Syscalls ---------------- */


static char *read_entire_file(const char *path, size_t *out_sz)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        printf("cc: cannot open '%s' (fd=%d)\n", path, fd);
        return NULL;
    }

    size_t cap = 65536;
    size_t len = 0;
    char *buf = malloc(cap + 2);
    if (!buf) {
        close(fd);
        return NULL;
    }

    for (;;) {
        if (len == cap) {
            size_t ncap = cap * 2;
            char *nb = realloc(buf, ncap + 2);
            if (!nb) {
                free(buf);
                close(fd);
                return NULL;
            }
            buf = nb;
            cap = ncap;
        }
        int rd = read(fd, buf + len, cap - len);
        if (rd < 0) {
            free(buf);
            close(fd);
            return NULL;
        }
        if (rd == 0)
            break;
        len += (size_t)rd;
    }

    close(fd);
    buf[len] = '\0';
    if (out_sz)
        *out_sz = len;
    return buf;
}

static bool file_exists(const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return false;
    close(fd);
    return true;
}

/* ---------------- Preprocessor ---------------- */
typedef struct {
    char name[64];
    char val[256];
} macro_t;

static macro_t macros[MAX_MACROS];
static int num_macros = 0;
static const char *inc_dirs[8] = { "/usr/include", "/include", "." };
static int num_inc_dirs = 3;

static void define_macro(const char *name, const char *val)
{
    for (int i = 0; i < num_macros; i++) {
        if (strcmp(macros[i].name, name) == 0) {
            strncpy(macros[i].val, val, sizeof(macros[i].val) - 1);
            return;
        }
    }
    if (num_macros >= MAX_MACROS)
        return;
    strncpy(macros[num_macros].name, name, 63);
    strncpy(macros[num_macros].val, val, 255);
    num_macros++;
}

static const char *lookup_macro(const char *name)
{
    for (int i = 0; i < num_macros; i++) {
        if (strcmp(macros[i].name, name) == 0)
            return macros[i].val;
    }
    return NULL;
}

static char  *pp_buf = NULL;
static size_t pp_cap = 0, pp_len = 0;

static void pp_append(const char *s, size_t n)
{
    if (pp_len + n + 2 > pp_cap) {
        pp_cap = (pp_cap ? pp_cap * 2 : 65536) + n;
        pp_buf = realloc(pp_buf, pp_cap);
        if (!pp_buf)
            die("out of memory in preprocessor");
    }
    memcpy(pp_buf + pp_len, s, n);
    pp_len += n;
    pp_buf[pp_len] = '\0';
}

static void preprocess_file(const char *path, int depth)
{
    if (depth > 16)
        die("#include nesting too deep");
    size_t sz = 0;
    char *src = read_entire_file(path, &sz);
    if (!src)
        die("cannot open '%s'", path);

    int skip_stack[32];
    int skip_sp = 0;
    bool skipping = false;

    const char *p = src;
    while (*p) {
        const char *line_start = p;
        while (*p && *p != '\n')
            p++;
        size_t llen = (size_t)(p - line_start);
        if (*p == '\n')
            p++;

        const char *s = line_start;
        while (s < line_start + llen && (*s == ' ' || *s == '\t' || *s == '\r'))
            s++;

        if (s < line_start + llen && *s == '#') {
            s++;
            while (s < line_start + llen && (*s == ' ' || *s == '\t'))
                s++;
            char dir[32] = {0};
            int di = 0;
            while (s < line_start + llen && is_alpha(*s) && di < 31)
                dir[di++] = *s++;
            while (s < line_start + llen && (*s == ' ' || *s == '\t'))
                s++;

            if (strcmp(dir, "ifdef") == 0 || strcmp(dir, "ifndef") == 0) {
                char sym[64] = {0};
                int si = 0;
                while (s < line_start + llen && is_alnum(*s) && si < 63)
                    sym[si++] = *s++;
                bool def = (lookup_macro(sym) != NULL);
                bool cond = (strcmp(dir, "ifdef") == 0) ? def : !def;
                skip_stack[skip_sp++] = skipping ? 1 : 0;
                if (!cond)
                    skipping = true;
            } else if (strcmp(dir, "if") == 0) {
                skip_stack[skip_sp++] = skipping ? 1 : 0;
                if (s[0] == '0' && !is_digit(s[1]))
                    skipping = true;
            } else if (strcmp(dir, "else") == 0) {
                if (skip_sp > 0 && skip_stack[skip_sp - 1] == 0)
                    skipping = !skipping;
            } else if (strcmp(dir, "endif") == 0) {
                if (skip_sp > 0)
                    skipping = (skip_stack[--skip_sp] != 0);
            } else if (!skipping && strcmp(dir, "define") == 0) {
                char mname[64] = {0}, mval[256] = {0};
                int mi = 0;
                while (s < line_start + llen && is_alnum(*s) && mi < 63)
                    mname[mi++] = *s++;
                if (s < line_start + llen && *s == '(')
                    continue;
                while (s < line_start + llen && (*s == ' ' || *s == '\t'))
                    s++;
                int vi = 0;
                while (s < line_start + llen && *s != '\r' && vi < 255) {
                    if (s + 1 < line_start + llen && s[0] == '/' && s[1] == '/')
                        break;
                    mval[vi++] = *s++;
                }
                while (vi > 0 && (mval[vi - 1] == ' ' || mval[vi - 1] == '\t'))
                    mval[--vi] = '\0';
                define_macro(mname, mval[0] ? mval : "1");
            } else if (!skipping && strcmp(dir, "undef") == 0) {
                char mname[64] = {0};
                int mi = 0;
                while (s < line_start + llen && is_alnum(*s) && mi < 63)
                    mname[mi++] = *s++;
                for (int i = 0; i < num_macros; i++) {
                    if (strcmp(macros[i].name, mname) == 0)
                        macros[i].name[0] = '\0';
                }
            } else if (!skipping && strcmp(dir, "include") == 0) {
                char delim = (*s == '"') ? '"' : ((*s == '<') ? '>' : 0);
                if (delim) {
                    s++;
                    char inc[256] = {0};
                    int ii = 0;
                    while (s < line_start + llen && *s != delim && ii < 255)
                        inc[ii++] = *s++;
                    char full[256] = {0};
                    bool found = false;
                    if (delim == '"' && file_exists(inc)) {
                        strcpy(full, inc);
                        found = true;
                    }
                    for (int d = 0; !found && d < num_inc_dirs; d++) {
                        snprintf(full, sizeof(full), "%s/%s", inc_dirs[d], inc);
                        if (file_exists(full))
                            found = true;
                    }
                    if (!found)
                        die("header '%s' not found", inc);
                    preprocess_file(full, depth + 1);
                }
            }
            pp_append("\n", 1);
            continue;
        }
        if (!skipping) {
            pp_append(line_start, llen);
            pp_append("\n", 1);
        }
    }
    free(src);
}

/* ---------------- Lexer ---------------- */
enum {
    TOK_EOF = 0, TOK_NUM, TOK_STR, TOK_IDENT,
    TOK_INT, TOK_CHAR, TOK_VOID, TOK_SHORT, TOK_LONG, TOK_UNSIGNED, TOK_SIGNED,
    TOK_CONST, TOK_STATIC, TOK_EXTERN, TOK_SIZEOF,
    TOK_IF, TOK_ELSE, TOK_WHILE, TOK_FOR, TOK_RETURN, TOK_BREAK, TOK_CONTINUE,
    TOK_EQ, TOK_NE, TOK_LE, TOK_GE, TOK_AND, TOK_OR, TOK_SHL, TOK_SHR,
    TOK_INC, TOK_DEC, TOK_PLUSEQ, TOK_MINUSEQ, TOK_ARROW, TOK_ELLIPSIS
};

typedef struct {
    int      kind;
    int32_t  num;
    char     str[512];
    uint32_t str_len;
} token_t;

static const char *lex_p;
static token_t cur_tok;

static int parse_escape(const char **pp)
{
    const char *p = *pp;
    if (*p != '\\') {
        (*pp)++;
        return (unsigned char)*p;
    }
    p++;
    int c = *p++;
    switch (c) {
    case 'n':  c = '\n'; break;
    case 'r':  c = '\r'; break;
    case 't':  c = '\t'; break;
    case '0':  c = '\0'; break;
    case '\\': c = '\\'; break;
    case '\'': c = '\''; break;
    case '"':  c = '"';  break;
    case 'x': {
        int v = 0;
        while (is_hex(*p)) {
            char h = *p++;
            v = v * 16 + (is_digit(h) ? (h - '0')
                                      : ((h >= 'a' ? h - 'a' : h - 'A') + 10));
        }
        c = v;
        break;
    }
    default:
        break;
    }
    *pp = p;
    return c;
}

static int32_t parse_int_literal(const char **pp)
{
    const char *p = *pp;
    int base = 10;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
    } else if (p[0] == '0' && is_digit(p[1])) {
        base = 8;
        p += 1;
    }
    uint32_t val = 0;
    while (*p) {
        int d = -1;
        if (is_digit(*p))
            d = *p - '0';
        else if (*p >= 'a' && *p <= 'f')
            d = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'F')
            d = *p - 'A' + 10;
        if (d < 0 || d >= base)
            break;
        val = val * (uint32_t)base + (uint32_t)d;
        p++;
    }
    while (*p == 'u' || *p == 'U' || *p == 'l' || *p == 'L')
        p++;
    *pp = p;
    return (int32_t)val;
}

static void next_tok(void)
{
    for (;;) {
        while (*lex_p && is_space(*lex_p))
            lex_p++;
        if (lex_p[0] == '/' && lex_p[1] == '/') {
            while (*lex_p && *lex_p != '\n')
                lex_p++;
            continue;
        }
        if (lex_p[0] == '/' && lex_p[1] == '*') {
            lex_p += 2;
            while (lex_p[0] && !(lex_p[0] == '*' && lex_p[1] == '/'))
                lex_p++;
            if (*lex_p)
                lex_p += 2;
            continue;
        }
        break;
    }

    if (!*lex_p) {
        cur_tok.kind = TOK_EOF;
        return;
    }

    if (is_digit(*lex_p)) {
        cur_tok.num = parse_int_literal(&lex_p);
        cur_tok.kind = TOK_NUM;
        return;
    }

    if (*lex_p == '\'') {
        lex_p++;
        cur_tok.num = parse_escape(&lex_p);
        if (*lex_p == '\'')
            lex_p++;
        cur_tok.kind = TOK_NUM;
        return;
    }

    if (*lex_p == '"') {
        uint32_t len = 0;
        while (*lex_p == '"') {
            lex_p++;
            while (*lex_p && *lex_p != '"') {
                int ch = parse_escape(&lex_p);
                if (len + 1 < sizeof(cur_tok.str))
                    cur_tok.str[len++] = (char)ch;
            }
            if (*lex_p == '"')
                lex_p++;
            while (*lex_p && is_space(*lex_p))
                lex_p++;
        }
        cur_tok.str[len] = '\0';
        cur_tok.str_len = len + 1;
        cur_tok.kind = TOK_STR;
        return;
    }

    if (is_alpha(*lex_p)) {
        int i = 0;
        while (is_alnum(*lex_p) && i < 63)
            cur_tok.str[i++] = *lex_p++;
        cur_tok.str[i] = '\0';

        const char *m = lookup_macro(cur_tok.str);
        if (m) {
            if (is_digit(m[0]) || (m[0] == '-' && is_digit(m[1]))) {
                const char *mp = m;
                bool neg = (*mp == '-');
                if (neg)
                    mp++;
                int32_t v = parse_int_literal(&mp);
                cur_tok.num = neg ? -v : v;
                cur_tok.kind = TOK_NUM;
                return;
            }
            strncpy(cur_tok.str, m, 63);
        }

        if (strcmp(cur_tok.str, "int") == 0)      { cur_tok.kind = TOK_INT;      return; }
        if (strcmp(cur_tok.str, "char") == 0)     { cur_tok.kind = TOK_CHAR;     return; }
        if (strcmp(cur_tok.str, "void") == 0)     { cur_tok.kind = TOK_VOID;     return; }
        if (strcmp(cur_tok.str, "short") == 0)    { cur_tok.kind = TOK_SHORT;    return; }
        if (strcmp(cur_tok.str, "long") == 0)     { cur_tok.kind = TOK_LONG;     return; }
        if (strcmp(cur_tok.str, "unsigned") == 0) { cur_tok.kind = TOK_UNSIGNED; return; }
        if (strcmp(cur_tok.str, "signed") == 0)   { cur_tok.kind = TOK_SIGNED;   return; }
        if (strcmp(cur_tok.str, "const") == 0)    { cur_tok.kind = TOK_CONST;    return; }
        if (strcmp(cur_tok.str, "static") == 0)   { cur_tok.kind = TOK_STATIC;   return; }
        if (strcmp(cur_tok.str, "extern") == 0)   { cur_tok.kind = TOK_EXTERN;   return; }
        if (strcmp(cur_tok.str, "sizeof") == 0)   { cur_tok.kind = TOK_SIZEOF;   return; }
        if (strcmp(cur_tok.str, "if") == 0)       { cur_tok.kind = TOK_IF;       return; }
        if (strcmp(cur_tok.str, "else") == 0)     { cur_tok.kind = TOK_ELSE;     return; }
        if (strcmp(cur_tok.str, "while") == 0)    { cur_tok.kind = TOK_WHILE;    return; }
        if (strcmp(cur_tok.str, "for") == 0)      { cur_tok.kind = TOK_FOR;      return; }
        if (strcmp(cur_tok.str, "return") == 0)   { cur_tok.kind = TOK_RETURN;   return; }
        if (strcmp(cur_tok.str, "break") == 0)    { cur_tok.kind = TOK_BREAK;    return; }
        if (strcmp(cur_tok.str, "continue") == 0) { cur_tok.kind = TOK_CONTINUE; return; }
        cur_tok.kind = TOK_IDENT;
        return;
    }

    if (lex_p[0] == '.' && lex_p[1] == '.' && lex_p[2] == '.') { lex_p += 3; cur_tok.kind = TOK_ELLIPSIS; return; }
    if (lex_p[0] == '=' && lex_p[1] == '=') { lex_p += 2; cur_tok.kind = TOK_EQ;      return; }
    if (lex_p[0] == '!' && lex_p[1] == '=') { lex_p += 2; cur_tok.kind = TOK_NE;      return; }
    if (lex_p[0] == '<' && lex_p[1] == '=') { lex_p += 2; cur_tok.kind = TOK_LE;      return; }
    if (lex_p[0] == '>' && lex_p[1] == '=') { lex_p += 2; cur_tok.kind = TOK_GE;      return; }
    if (lex_p[0] == '&' && lex_p[1] == '&') { lex_p += 2; cur_tok.kind = TOK_AND;     return; }
    if (lex_p[0] == '|' && lex_p[1] == '|') { lex_p += 2; cur_tok.kind = TOK_OR;      return; }
    if (lex_p[0] == '<' && lex_p[1] == '<') { lex_p += 2; cur_tok.kind = TOK_SHL;     return; }
    if (lex_p[0] == '>' && lex_p[1] == '>') { lex_p += 2; cur_tok.kind = TOK_SHR;     return; }
    if (lex_p[0] == '+' && lex_p[1] == '+') { lex_p += 2; cur_tok.kind = TOK_INC;     return; }
    if (lex_p[0] == '-' && lex_p[1] == '-') { lex_p += 2; cur_tok.kind = TOK_DEC;     return; }
    if (lex_p[0] == '+' && lex_p[1] == '=') { lex_p += 2; cur_tok.kind = TOK_PLUSEQ;  return; }
    if (lex_p[0] == '-' && lex_p[1] == '=') { lex_p += 2; cur_tok.kind = TOK_MINUSEQ; return; }
    if (lex_p[0] == '-' && lex_p[1] == '>') { lex_p += 2; cur_tok.kind = TOK_ARROW;   return; }

    cur_tok.kind = (unsigned char)*lex_p++;
}

static bool accept(int k)
{
    if (cur_tok.kind == k) {
        next_tok();
        return true;
    }
    return false;
}

static void expect(int k)
{
    if (!accept(k))
        die("expected token %d, got %d ('%s')", k, cur_tok.kind, cur_tok.str);
}

/* ---------------- i386 Machine Code Emitters ---------------- */
static void emit8(uint8_t b)
{
    if (text_len + 1 > MAX_CODE)
        die(".text overflow");
    sec_text[text_len++] = b;
}

static void emit32(uint32_t v)
{
    if (text_len + 4 > MAX_CODE)
        die(".text overflow");
    memcpy(sec_text + text_len, &v, 4);
    text_len += 4;
}

static void patch32(uint32_t at, uint32_t v)
{
    memcpy(sec_text + at, &v, 4);
}

/* ---------------- Type & Variable Environment ---------------- */
typedef struct {
    int base;
    int ptr;
} ctype_t;

static int type_elem_size(ctype_t t)
{
    if (t.ptr > 0)
        return 4;
    if (t.base == TOK_CHAR)
        return 1;
    if (t.base == TOK_SHORT)
        return 2;
    return 4;
}

static int type_deref_size(ctype_t t)
{
    if (t.ptr > 1)
        return 4;
    if (t.ptr == 1) {
        if (t.base == TOK_CHAR)
            return 1;
        if (t.base == TOK_SHORT)
            return 2;
        return 4;
    }
    return type_elem_size(t);
}

typedef struct {
    char    name[64];
    ctype_t type;
    int32_t ebp_off;
    bool    is_global;
    bool    is_array;
    int     sym_idx;
} var_t;

static var_t locals[MAX_LOCALS];
static int num_locals = 0;
static int32_t local_stack_sz = 0;

static var_t globals[256];
static int num_globals = 0;

static var_t *find_var(const char *name)
{
    for (int i = num_locals - 1; i >= 0; i--) {
        if (strcmp(locals[i].name, name) == 0)
            return &locals[i];
    }
    for (int i = num_globals - 1; i >= 0; i--) {
        if (strcmp(globals[i].name, name) == 0)
            return &globals[i];
    }
    return NULL;
}

static bool is_type_start(int k)
{
    return k == TOK_INT || k == TOK_CHAR || k == TOK_VOID || k == TOK_SHORT ||
           k == TOK_LONG || k == TOK_UNSIGNED || k == TOK_SIGNED || k == TOK_CONST;
}

static ctype_t parse_type(void)
{
    ctype_t t = { TOK_INT, 0 };
    while (is_type_start(cur_tok.kind)) {
        if (cur_tok.kind == TOK_VOID)
            t.base = TOK_VOID;
        else if (cur_tok.kind == TOK_CHAR)
            t.base = TOK_CHAR;
        else if (cur_tok.kind == TOK_SHORT)
            t.base = TOK_SHORT;
        else if (cur_tok.kind == TOK_INT || cur_tok.kind == TOK_LONG)
            t.base = TOK_INT;
        next_tok();
    }
    while (accept('*'))
        t.ptr++;
    return t;
}

/* ---------------- Recursive Descent Parser & Codegen ---------------- */
#define R_386_32   1
#define R_386_PC32 2

static uint32_t func_epilogue_patches[64];
static int num_epilogue_patches = 0;

typedef struct {
    uint32_t cont_target;
    uint32_t break_patches[32];
    int      num_breaks;
} loop_ctx_t;

static loop_ctx_t loop_stack[MAX_LOOPS];
static int loop_sp = 0;

static ctype_t parse_expr(void);
static ctype_t parse_assign(void);
static void parse_stmt(void);

static void emit_load(ctype_t t)
{
    int sz = type_elem_size(t);
    if (sz == 1) {
        emit8(0x0F); emit8(0xBE); emit8(0x00);  /* movsbl (%eax), %eax */
    } else if (sz == 2) {
        emit8(0x0F); emit8(0xBF); emit8(0x00);  /* movswl (%eax), %eax */
    } else {
        emit8(0x8B); emit8(0x00);               /* movl (%eax), %eax */
    }
}

static void emit_store(ctype_t t)
{
    int sz = type_elem_size(t);
    if (sz == 1) {
        emit8(0x88); emit8(0x01);               /* movb %al, (%ecx) */
    } else if (sz == 2) {
        emit8(0x66); emit8(0x89); emit8(0x01);  /* movw %ax, (%ecx) */
    } else {
        emit8(0x89); emit8(0x01);               /* movl %eax, (%ecx) */
    }
}

static ctype_t parse_primary(bool *is_lvalue)
{
    *is_lvalue = false;

    if (cur_tok.kind == TOK_NUM) {
        int32_t v = cur_tok.num;
        next_tok();
        emit8(0xB8); emit32((uint32_t)v);       /* movl $v, %eax */
        ctype_t t = { TOK_INT, 0 };
        return t;
    }

    if (cur_tok.kind == TOK_STR) {
        uint32_t off = emit_rodata(cur_tok.str, cur_tok.str_len, 1);
        next_tok();
        int sidx = add_sym(".Lstr", SEC_RODATA, 0, off, 0);
        emit8(0xB8);                            /* movl $addr, %eax */
        add_reloc(SEC_TEXT, text_len, sidx, R_386_32, 0);
        emit32(0);
        ctype_t t = { TOK_CHAR, 1 };
        return t;
    }

    if (accept('(')) {
        if (is_type_start(cur_tok.kind)) {
            ctype_t cast_t = parse_type();
            expect(')');
            bool dummy = false;
            (void)parse_primary(&dummy);
            return cast_t;
        }
        ctype_t t = parse_expr();
        expect(')');
        return t;
    }

    if (cur_tok.kind == TOK_IDENT) {
        char name[64];
        strcpy(name, cur_tok.str);
        next_tok();

        if (accept('(')) {
            int nargs = 0;
            if (cur_tok.kind != ')') {
                do {
                    if (nargs >= 16)
                        die("too many call arguments");
                    (void)parse_assign();
                    emit8(0x50);                /* pushl %eax */
                    nargs++;
                } while (accept(','));
            }
            expect(')');

            /* Reverse pushed arguments so arg0 is at (%esp) */
            for (int i = 0; i < nargs / 2; i++) {
                int j = nargs - 1 - i;
                emit8(0x8B); emit8(0x44); emit8(0x24); emit8((uint8_t)(i * 4));
                emit8(0x8B); emit8(0x4C); emit8(0x24); emit8((uint8_t)(j * 4));
                emit8(0x89); emit8(0x4C); emit8(0x24); emit8((uint8_t)(i * 4));
                emit8(0x89); emit8(0x44); emit8(0x24); emit8((uint8_t)(j * 4));
            }

            int fidx = add_sym(name, SEC_NONE, 1, 0, 0);
            emit8(0xE8);                        /* call rel32 */
            add_reloc(SEC_TEXT, text_len, fidx, R_386_PC32, -4);
            emit32(0);

            if (nargs > 0) {
                emit8(0x81); emit8(0xC4);
                emit32((uint32_t)(nargs * 4));  /* addl $(nargs*4), %esp */
            }
            ctype_t rt = { TOK_INT, 0 };
            return rt;
        }

        var_t *v = find_var(name);
        if (!v)
            die("undeclared identifier '%s'", name);

        if (v->is_global) {
            emit8(0xB8);                        /* movl $sym, %eax */
            add_reloc(SEC_TEXT, text_len, v->sym_idx, R_386_32, 0);
            emit32(0);
        } else {
            emit8(0x8D); emit8(0x85);
            emit32((uint32_t)v->ebp_off);       /* leal off(%ebp), %eax */
        }

        if (v->is_array) {
            *is_lvalue = false;
            return v->type;
        }
        *is_lvalue = true;
        return v->type;
    }

    die("unexpected token %d ('%s') in expression", cur_tok.kind, cur_tok.str);
    ctype_t dummy = { TOK_INT, 0 };
    return dummy;
}

static ctype_t parse_postfix(bool *is_lvalue)
{
    ctype_t t = parse_primary(is_lvalue);

    for (;;) {
        if (accept('[')) {
            if (*is_lvalue) {
                emit_load(t);
                *is_lvalue = false;
            }
            emit8(0x50);                        /* pushl %eax (base ptr) */
            ctype_t idx_t = parse_expr();
            if (idx_t.ptr == 0 && idx_t.base == TOK_VOID)
                die("invalid index");
            expect(']');

            int scale = type_deref_size(t);
            if (scale > 1) {
                emit8(0x69); emit8(0xC0);
                emit32((uint32_t)scale);        /* imull $scale, %eax, %eax */
            }
            emit8(0x59);                        /* popl %ecx */
            emit8(0x01); emit8(0xC8);           /* addl %ecx, %eax */

            if (t.ptr > 0)
                t.ptr--;
            *is_lvalue = true;
        } else if (cur_tok.kind == TOK_INC || cur_tok.kind == TOK_DEC) {
            int op = cur_tok.kind;
            next_tok();
            if (!*is_lvalue)
                die("lvalue required for ++/--");
            emit8(0x89); emit8(0xC1);           /* movl %eax, %ecx (addr) */
            emit_load(t);
            emit8(0x50);                        /* pushl %eax (old val) */
            int step = (t.ptr > 0) ? type_deref_size(t) : 1;
            if (op == TOK_INC) {
                emit8(0x05); emit32((uint32_t)step);
            } else {
                emit8(0x2D); emit32((uint32_t)step);
            }
            emit_store(t);
            emit8(0x58);                        /* popl %eax */
            *is_lvalue = false;
        } else {
            break;
        }
    }
    return t;
}

static ctype_t parse_unary(bool *is_lvalue)
{
    if (accept('&')) {
        bool lv = false;
        ctype_t t = parse_unary(&lv);
        if (!lv)
            die("lvalue required for '&'");
        *is_lvalue = false;
        t.ptr++;
        return t;
    }

    if (accept('*')) {
        bool lv = false;
        ctype_t t = parse_unary(&lv);
        if (lv)
            emit_load(t);
        if (t.ptr > 0)
            t.ptr--;
        *is_lvalue = true;
        return t;
    }

    if (accept('-')) {
        bool lv = false;
        ctype_t t = parse_unary(&lv);
        if (lv)
            emit_load(t);
        emit8(0xF7); emit8(0xD8);               /* negl %eax */
        *is_lvalue = false;
        return t;
    }

    if (accept('!')) {
        bool lv = false;
        (void)parse_unary(&lv);
        if (lv) {
            ctype_t it = { TOK_INT, 0 };
            emit_load(it);
        }
        emit8(0x85); emit8(0xC0);               /* testl %eax, %eax */
        emit8(0x0F); emit8(0x94); emit8(0xC0);  /* sete %al */
        emit8(0x0F); emit8(0xB6); emit8(0xC0);  /* movzbl %al, %eax */
        *is_lvalue = false;
        ctype_t rt = { TOK_INT, 0 };
        return rt;
    }

    if (accept('~')) {
        bool lv = false;
        ctype_t t = parse_unary(&lv);
        if (lv)
            emit_load(t);
        emit8(0xF7); emit8(0xD0);               /* notl %eax */
        *is_lvalue = false;
        return t;
    }

    if (accept(TOK_SIZEOF)) {
        expect('(');
        int sz = 4;
        if (is_type_start(cur_tok.kind)) {
            ctype_t st = parse_type();
            sz = type_elem_size(st);
        } else if (cur_tok.kind == TOK_IDENT) {
            var_t *v = find_var(cur_tok.str);
            if (v)
                sz = (v->sym_idx >= 0 && syms[v->sym_idx].size)
                       ? (int)syms[v->sym_idx].size
                       : type_elem_size(v->type);
            next_tok();
        }
        expect(')');
        emit8(0xB8); emit32((uint32_t)sz);
        *is_lvalue = false;
        ctype_t rt = { TOK_INT, 0 };
        return rt;
    }

    return parse_postfix(is_lvalue);
}

static ctype_t parse_mul(void)
{
    bool lv = false;
    ctype_t t = parse_unary(&lv);
    if (lv)
        emit_load(t);

    while (cur_tok.kind == '*' || cur_tok.kind == '/' || cur_tok.kind == '%') {
        int op = cur_tok.kind;
        next_tok();
        emit8(0x50);
        bool rlv = false;
        ctype_t rt = parse_unary(&rlv);
        if (rlv)
            emit_load(rt);
        emit8(0x89); emit8(0xC1);               /* movl %eax, %ecx */
        emit8(0x58);                            /* popl %eax */
        if (op == '*') {
            emit8(0x0F); emit8(0xAF); emit8(0xC1);  /* imull %ecx, %eax */
        } else {
            emit8(0x99);                        /* cdq */
            emit8(0xF7); emit8(0xF9);           /* idivl %ecx */
            if (op == '%') {
                emit8(0x89); emit8(0xD0);       /* movl %edx, %eax */
            }
        }
    }
    return t;
}

static ctype_t parse_add(void)
{
    ctype_t t = parse_mul();
    while (cur_tok.kind == '+' || cur_tok.kind == '-') {
        int op = cur_tok.kind;
        next_tok();
        emit8(0x50);
        ctype_t rt = parse_mul();
        if (t.ptr > 0 && rt.ptr == 0) {
            int scale = type_deref_size(t);
            if (scale > 1) {
                emit8(0x69); emit8(0xC0); emit32((uint32_t)scale);
            }
        }
        emit8(0x89); emit8(0xC1);
        emit8(0x58);
        if (op == '+') {
            emit8(0x01); emit8(0xC8);
        } else {
            emit8(0x29); emit8(0xC8);
        }
    }
    return t;
}

static ctype_t parse_shift(void)
{
    ctype_t t = parse_add();
    while (cur_tok.kind == TOK_SHL || cur_tok.kind == TOK_SHR) {
        int op = cur_tok.kind;
        next_tok();
        emit8(0x50);
        (void)parse_add();
        emit8(0x89); emit8(0xC1);
        emit8(0x58);
        if (op == TOK_SHL) {
            emit8(0xD3); emit8(0xE0);           /* shll %cl, %eax */
        } else {
            emit8(0xD3); emit8(0xF8);           /* sarl %cl, %eax */
        }
    }
    return t;
}

static ctype_t parse_rel(void)
{
    ctype_t t = parse_shift();
    while (cur_tok.kind == '<' || cur_tok.kind == '>' ||
           cur_tok.kind == TOK_LE || cur_tok.kind == TOK_GE) {
        int op = cur_tok.kind;
        next_tok();
        emit8(0x50);
        (void)parse_shift();
        emit8(0x89); emit8(0xC1);
        emit8(0x58);
        emit8(0x39); emit8(0xC8);               /* cmpl %ecx, %eax */
        uint8_t cc = (op == '<')    ? 0x9C
                   : (op == '>')    ? 0x9F
                   : (op == TOK_LE) ? 0x9E
                   :                  0x9D;
        emit8(0x0F); emit8(cc); emit8(0xC0);
        emit8(0x0F); emit8(0xB6); emit8(0xC0);
        t.base = TOK_INT;
        t.ptr = 0;
    }
    return t;
}

static ctype_t parse_eq(void)
{
    ctype_t t = parse_rel();
    while (cur_tok.kind == TOK_EQ || cur_tok.kind == TOK_NE) {
        int op = cur_tok.kind;
        next_tok();
        emit8(0x50);
        (void)parse_rel();
        emit8(0x89); emit8(0xC1);
        emit8(0x58);
        emit8(0x39); emit8(0xC8);
        uint8_t cc = (op == TOK_EQ) ? 0x94 : 0x95;
        emit8(0x0F); emit8(cc); emit8(0xC0);
        emit8(0x0F); emit8(0xB6); emit8(0xC0);
        t.base = TOK_INT;
        t.ptr = 0;
    }
    return t;
}

static ctype_t parse_bitand(void)
{
    ctype_t t = parse_eq();
    while (accept('&')) {
        emit8(0x50);
        (void)parse_eq();
        emit8(0x89); emit8(0xC1); emit8(0x58);
        emit8(0x21); emit8(0xC8);               /* andl %ecx, %eax */
    }
    return t;
}

static ctype_t parse_bitxor(void)
{
    ctype_t t = parse_bitand();
    while (accept('^')) {
        emit8(0x50);
        (void)parse_bitand();
        emit8(0x89); emit8(0xC1); emit8(0x58);
        emit8(0x31); emit8(0xC8);               /* xorl %ecx, %eax */
    }
    return t;
}

static ctype_t parse_bitor(void)
{
    ctype_t t = parse_bitxor();
    while (accept('|')) {
        emit8(0x50);
        (void)parse_bitxor();
        emit8(0x89); emit8(0xC1); emit8(0x58);
        emit8(0x09); emit8(0xC8);               /* orl %ecx, %eax */
    }
    return t;
}

static ctype_t parse_logand(void)
{
    ctype_t t = parse_bitor();
    while (accept(TOK_AND)) {
        emit8(0x85); emit8(0xC0);               /* testl %eax, %eax */
        emit8(0x0F); emit8(0x84);
        uint32_t jz = text_len;
        emit32(0);
        (void)parse_bitor();
        emit8(0x85); emit8(0xC0);
        emit8(0x0F); emit8(0x95); emit8(0xC0);
        emit8(0x0F); emit8(0xB6); emit8(0xC0);
        emit8(0xE9);
        uint32_t jmp_end = text_len;
        emit32(0);
        patch32(jz, text_len - (jz + 4));
        emit8(0x31); emit8(0xC0);               /* xorl %eax, %eax */
        patch32(jmp_end, text_len - (jmp_end + 4));
        t.base = TOK_INT;
        t.ptr = 0;
    }
    return t;
}

static ctype_t parse_logor(void)
{
    ctype_t t = parse_logand();
    while (accept(TOK_OR)) {
        emit8(0x85); emit8(0xC0);
        emit8(0x0F); emit8(0x85);
        uint32_t jnz = text_len;
        emit32(0);
        (void)parse_logand();
        emit8(0x85); emit8(0xC0);
        emit8(0x0F); emit8(0x95); emit8(0xC0);
        emit8(0x0F); emit8(0xB6); emit8(0xC0);
        emit8(0xE9);
        uint32_t jmp_end = text_len;
        emit32(0);
        patch32(jnz, text_len - (jnz + 4));
        emit8(0xB8); emit32(1);
        patch32(jmp_end, text_len - (jmp_end + 4));
        t.base = TOK_INT;
        t.ptr = 0;
    }
    return t;
}

static ctype_t parse_assign(void)
{
    uint32_t saved_text = text_len;
    int saved_rels = num_rels;
    const char *saved_lex = lex_p;
    token_t saved_tok = cur_tok;

    bool lv = false;
    ctype_t lt = parse_unary(&lv);

    if (lv && (cur_tok.kind == '=' || cur_tok.kind == TOK_PLUSEQ ||
               cur_tok.kind == TOK_MINUSEQ)) {
        int op = cur_tok.kind;
        next_tok();
        emit8(0x50);                            /* pushl %eax (lvalue addr) */
        (void)parse_assign();
        if (op != '=') {
            emit8(0x89); emit8(0xC2);           /* movl %eax, %edx (rhs) */
            emit8(0x8B); emit8(0x04); emit8(0x24);  /* movl (%esp), %eax (addr) */
            emit_load(lt);
            if (op == TOK_PLUSEQ) {
                emit8(0x01); emit8(0xD0);
            } else {
                emit8(0x29); emit8(0xD0);
            }
        }
        emit8(0x59);                            /* popl %ecx (addr) */
        emit_store(lt);
        return lt;
    }

    /* Backtrack and parse as general binary/logical expression */
    text_len = saved_text;
    num_rels = saved_rels;
    lex_p = saved_lex;
    cur_tok = saved_tok;
    return parse_logor();
}

static ctype_t parse_expr(void)
{
    ctype_t t = parse_assign();
    while (accept(','))
        t = parse_assign();
    return t;
}

static void parse_stmt(void)
{
    if (accept('{')) {
        int saved_locals = num_locals;
        while (cur_tok.kind != '}' && cur_tok.kind != TOK_EOF)
            parse_stmt();
        expect('}');
        num_locals = saved_locals;
        return;
    }

    if (accept(';'))
        return;

    /* Local variable declaration */
    if (is_type_start(cur_tok.kind)) {
        ctype_t base_t = parse_type();
        do {
            ctype_t vt = base_t;
            while (accept('*'))
                vt.ptr++;
            if (cur_tok.kind != TOK_IDENT)
                die("expected variable name");
            char vname[64];
            strcpy(vname, cur_tok.str);
            next_tok();

            bool is_arr = false;
            int arr_len = 1;
            if (accept('[')) {
                is_arr = true;
                if (cur_tok.kind == TOK_NUM) {
                    arr_len = cur_tok.num;
                    next_tok();
                }
                expect(']');
                vt.ptr++;
            }

            int sz = (is_arr ? type_deref_size(vt) * arr_len
                             : type_elem_size(vt));
            sz = (sz + 3) & ~3;
            local_stack_sz += sz;

            var_t *v = &locals[num_locals++];
            strcpy(v->name, vname);
            v->type = vt;
            v->ebp_off = -local_stack_sz;
            v->is_global = false;
            v->is_array = is_arr;
            v->sym_idx = -1;

            if (accept('=')) {
                (void)parse_assign();
                emit8(0x8D); emit8(0x8D);       /* leal off(%ebp), %ecx */
                emit32((uint32_t)v->ebp_off);
                emit_store(vt);
            }
        } while (accept(','));
        expect(';');
        return;
    }

    if (accept(TOK_IF)) {
        expect('(');
        (void)parse_expr();
        expect(')');
        emit8(0x85); emit8(0xC0);               /* testl %eax, %eax */
        emit8(0x0F); emit8(0x84);
        uint32_t jz_else = text_len;
        emit32(0);
        parse_stmt();
        if (accept(TOK_ELSE)) {
            emit8(0xE9);
            uint32_t jmp_end = text_len;
            emit32(0);
            patch32(jz_else, text_len - (jz_else + 4));
            parse_stmt();
            patch32(jmp_end, text_len - (jmp_end + 4));
        } else {
            patch32(jz_else, text_len - (jz_else + 4));
        }
        return;
    }

    if (accept(TOK_WHILE)) {
        expect('(');
        uint32_t loop_top = text_len;
        (void)parse_expr();
        expect(')');
        emit8(0x85); emit8(0xC0);
        emit8(0x0F); emit8(0x84);
        uint32_t jz_exit = text_len;
        emit32(0);

        loop_ctx_t *lc = &loop_stack[loop_sp++];
        lc->cont_target = loop_top;
        lc->num_breaks = 0;
        parse_stmt();
        emit8(0xE9);
        emit32(loop_top - (text_len + 4));
        patch32(jz_exit, text_len - (jz_exit + 4));
        for (int i = 0; i < lc->num_breaks; i++)
            patch32(lc->break_patches[i],
                    text_len - (lc->break_patches[i] + 4));
        loop_sp--;
        return;
    }

    if (accept(TOK_FOR)) {
        expect('(');
        int saved_locals = num_locals;

        if (!accept(';')) {
            if (is_type_start(cur_tok.kind)) {
                parse_stmt();
            } else {
                (void)parse_expr();
                expect(';');
            }
        }

        uint32_t cond_top = text_len;
        uint32_t jz_exit = 0;
        bool has_cond = false;
        if (!accept(';')) {
            has_cond = true;
            (void)parse_expr();
            expect(';');
            emit8(0x85); emit8(0xC0);
            emit8(0x0F); emit8(0x84);
            jz_exit = text_len;
            emit32(0);
        }

        emit8(0xE9);
        uint32_t jmp_body = text_len;
        emit32(0);

        uint32_t step_top = text_len;
        if (!accept(')')) {
            (void)parse_expr();
            expect(')');
        }
        emit8(0xE9);
        emit32(cond_top - (text_len + 4));
        patch32(jmp_body, text_len - (jmp_body + 4));

        loop_ctx_t *lc = &loop_stack[loop_sp++];
        lc->cont_target = step_top;
        lc->num_breaks = 0;
        parse_stmt();
        emit8(0xE9);
        emit32(step_top - (text_len + 4));
        if (has_cond)
            patch32(jz_exit, text_len - (jz_exit + 4));
        for (int i = 0; i < lc->num_breaks; i++)
            patch32(lc->break_patches[i],
                    text_len - (lc->break_patches[i] + 4));
        loop_sp--;
        num_locals = saved_locals;
        return;
    }

    if (accept(TOK_BREAK)) {
        expect(';');
        if (loop_sp <= 0)
            die("break outside loop");
        loop_ctx_t *lc = &loop_stack[loop_sp - 1];
        emit8(0xE9);
        lc->break_patches[lc->num_breaks++] = text_len;
        emit32(0);
        return;
    }

    if (accept(TOK_CONTINUE)) {
        expect(';');
        if (loop_sp <= 0)
            die("continue outside loop");
        emit8(0xE9);
        emit32(loop_stack[loop_sp - 1].cont_target - (text_len + 4));
        return;
    }

    if (accept(TOK_RETURN)) {
        if (!accept(';')) {
            (void)parse_expr();
            expect(';');
        }
        emit8(0xE9);
        func_epilogue_patches[num_epilogue_patches++] = text_len;
        emit32(0);
        return;
    }

    (void)parse_expr();
    expect(';');
}

static void parse_translation_unit(void)
{
    while (cur_tok.kind != TOK_EOF) {
        if (accept(';'))
            continue;

        uint8_t bind = accept(TOK_STATIC) ? 0 : 1;
        (void)accept(TOK_EXTERN);

        ctype_t base_t = parse_type();
        ctype_t t = base_t;
        while (accept('*'))
            t.ptr++;

        if (cur_tok.kind != TOK_IDENT)
            die("expected top-level identifier, got '%s'", cur_tok.str);
        char name[64];
        strcpy(name, cur_tok.str);
        next_tok();

        /* Function definition or prototype */
        if (accept('(')) {
            num_locals = 0;
            local_stack_sz = 0;
            int param_off = 8;

            if (!accept(')')) {
                if (cur_tok.kind == TOK_VOID && lex_p[0] == ')') {
                    next_tok();
                    expect(')');
                } else {
                    do {
                        if (accept(TOK_ELLIPSIS))
                            break;
                        ctype_t pt = parse_type();
                        while (accept('*'))
                            pt.ptr++;
                        if (cur_tok.kind == TOK_IDENT) {
                            var_t *pv = &locals[num_locals++];
                            strcpy(pv->name, cur_tok.str);
                            next_tok();
                            if (accept('[')) {
                                if (cur_tok.kind == TOK_NUM)
                                    next_tok();
                                expect(']');
                                pt.ptr++;
                            }
                            pv->type = pt;
                            pv->ebp_off = param_off;
                            pv->is_global = false;
                            pv->is_array = false;
                            pv->sym_idx = -1;
                        }
                        param_off += 4;
                    } while (accept(','));
                    expect(')');
                }
            }

            if (accept(';')) {
                (void)add_sym(name, SEC_NONE, 1, 0, 0);
                continue;
            }

            text_len = align_up(text_len, 16);
            uint32_t fn_start = text_len;
            (void)add_sym(name, SEC_TEXT, bind, fn_start, 0);

            /* Prologue: push %ebp; mov %esp, %ebp; sub $stack, %esp */
            emit8(0x55);
            emit8(0x89); emit8(0xE5);
            emit8(0x81); emit8(0xEC);
            uint32_t sub_patch = text_len;
            emit32(0);

            num_epilogue_patches = 0;
            parse_stmt();

            uint32_t epilogue = text_len;
            for (int i = 0; i < num_epilogue_patches; i++)
                patch32(func_epilogue_patches[i],
                        epilogue - (func_epilogue_patches[i] + 4));

            uint32_t frame = align_up((uint32_t)local_stack_sz + 16u, 16u);
            patch32(sub_patch, frame);

            /* Epilogue: leave; ret */
            emit8(0xC9);
            emit8(0xC3);
            continue;
        }

        /* Global variable declaration */
        bool is_arr = false;
        int arr_len = 1;
        if (accept('[')) {
            is_arr = true;
            if (cur_tok.kind == TOK_NUM) {
                arr_len = cur_tok.num;
                next_tok();
            }
            expect(']');
            t.ptr++;
        }

        uint32_t sz = (uint32_t)(is_arr ? type_deref_size(t) * arr_len
                                        : type_elem_size(t));
        uint32_t align = (sz >= 4) ? 4 : sz;
        int sidx = -1;

        if (accept('=')) {
            if (cur_tok.kind == TOK_NUM) {
                uint32_t v = (uint32_t)cur_tok.num;
                next_tok();
                uint32_t off = emit_data(&v, sz, align);
                sidx = add_sym(name, SEC_DATA, bind, off, sz);
            } else if (cur_tok.kind == TOK_STR) {
                uint32_t soff = emit_rodata(cur_tok.str, cur_tok.str_len, 1);
                next_tok();
                int str_sym = add_sym(".Lgstr", SEC_RODATA, 0, soff, 0);
                uint32_t off = emit_data(NULL, 4, 4);
                add_reloc(SEC_DATA, off, str_sym, R_386_32, 0);
                sidx = add_sym(name, SEC_DATA, bind, off, 4);
            } else {
                die("unsupported global initializer");
            }
        } else {
            uint32_t off = alloc_bss(sz, align);
            sidx = add_sym(name, SEC_BSS, bind, off, sz);
        }

        var_t *gv = &globals[num_globals++];
        strcpy(gv->name, name);
        gv->type = t;
        gv->is_global = true;
        gv->is_array = is_arr;
        gv->sym_idx = sidx;

        expect(';');
    }
}

/* ---------------- ELF32 ET_REL & AR Archive Static Linker ---------------- */
typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint32_t e_entry;
    uint32_t e_phoff;
    uint32_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} __attribute__((packed)) Elf32_Ehdr;

typedef struct {
    uint32_t sh_name;
    uint32_t sh_type;
    uint32_t sh_flags;
    uint32_t sh_addr;
    uint32_t sh_offset;
    uint32_t sh_size;
    uint32_t sh_link;
    uint32_t sh_info;
    uint32_t sh_addralign;
    uint32_t sh_entsize;
} __attribute__((packed)) Elf32_Shdr;

typedef struct {
    uint32_t st_name;
    uint32_t st_value;
    uint32_t st_size;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
} __attribute__((packed)) Elf32_Sym;

typedef struct {
    uint32_t r_offset;
    uint32_t r_info;
} __attribute__((packed)) Elf32_Rel;

#define SHT_PROGBITS   1
#define SHT_SYMTAB     2
#define SHT_STRTAB     3
#define SHT_NOBITS     8
#define SHT_REL        9

#define SHF_WRITE      0x1
#define SHF_ALLOC      0x2
#define SHF_EXECINSTR  0x4
#define SHF_TLS        0x400

#define STB_LOCAL  0
#define STB_GLOBAL 1
#define STB_WEAK   2

#define SHN_UNDEF  0
#define SHN_ABS    0xFFF1
#define SHN_COMMON 0xFFF2

#define R_386_GOT32    3
#define R_386_PLT32    4
#define R_386_GOTOFF   9
#define R_386_GOTPC    10
#define R_386_TLS_LE   17
#define R_386_GOT32X   43

static void link_elf32_obj(const uint8_t *obj, size_t obj_sz)
{
    if (obj_sz < sizeof(Elf32_Ehdr))
        return;
    const Elf32_Ehdr *eh = (const Elf32_Ehdr *)obj;
    if (eh->e_ident[0] != 0x7F || eh->e_ident[1] != 'E' ||
        eh->e_ident[2] != 'L' || eh->e_ident[3] != 'F')
        return;
    if (eh->e_type != 1 || eh->e_machine != 3)
        return;

    const Elf32_Shdr *shdrs = (const Elf32_Shdr *)(obj + eh->e_shoff);
    uint16_t shnum = eh->e_shnum;
    const char *shstr = (eh->e_shstrndx < shnum)
        ? (const char *)(obj + shdrs[eh->e_shstrndx].sh_offset)
        : "";

    uint8_t  sec_map[256] = {0};
    uint32_t sec_base[256] = {0};

    /* 1. Copy ALLOC sections into merged buffers */
    for (uint16_t i = 1; i < shnum && i < 256; i++) {
        const Elf32_Shdr *sh = &shdrs[i];
        if (!(sh->sh_flags & SHF_ALLOC))
            continue;

        uint32_t al = sh->sh_addralign ? sh->sh_addralign : 1u;

        if (sh->sh_flags & SHF_TLS) {
            if (sh->sh_type == SHT_NOBITS) {
                tbss_len = align_up(tbss_len, al);
                sec_map[i] = SEC_TBSS;
                sec_base[i] = tbss_len;
                tbss_len += sh->sh_size;
            } else {
                tdata_len = align_up(tdata_len, al);
                sec_map[i] = SEC_TDATA;
                sec_base[i] = tdata_len;
                memcpy(sec_tdata + tdata_len, obj + sh->sh_offset, sh->sh_size);
                tdata_len += sh->sh_size;
            }
        } else if (sh->sh_type == SHT_NOBITS) {
            sec_map[i] = SEC_BSS;
            sec_base[i] = alloc_bss(sh->sh_size, al);
        } else if (sh->sh_flags & SHF_EXECINSTR) {
            text_len = align_up(text_len, al);
            sec_map[i] = SEC_TEXT;
            sec_base[i] = text_len;
            if (text_len + sh->sh_size > MAX_CODE)
                die(".text overflow linking libc");
            memcpy(sec_text + text_len, obj + sh->sh_offset, sh->sh_size);
            text_len += sh->sh_size;
        } else if (sh->sh_flags & SHF_WRITE) {
            sec_map[i] = SEC_DATA;
            sec_base[i] = emit_data(obj + sh->sh_offset, sh->sh_size, al);
        } else {
            sec_map[i] = SEC_RODATA;
            sec_base[i] = emit_rodata(obj + sh->sh_offset, sh->sh_size, al);
        }
    }

    /* 2. Import symbols */
    int sym_map[2048];
    for (int i = 0; i < 2048; i++)
        sym_map[i] = -1;

    for (uint16_t i = 1; i < shnum; i++) {
        if (shdrs[i].sh_type != SHT_SYMTAB)
            continue;
        const Elf32_Sym *esyms = (const Elf32_Sym *)(obj + shdrs[i].sh_offset);
        uint32_t scount = shdrs[i].sh_size / sizeof(Elf32_Sym);
        const char *strtab = (const char *)(obj + shdrs[shdrs[i].sh_link].sh_offset);

        for (uint32_t s = 1; s < scount && s < 2048; s++) {
            const Elf32_Sym *es = &esyms[s];
            const char *name = strtab + es->st_name;
            uint8_t bind = es->st_info >> 4;
            uint8_t stype = es->st_info & 0x0Fu;

            if (stype == 3 /* STT_SECTION */ && es->st_shndx < shnum) {
                sym_map[s] = add_sym(shstr + shdrs[es->st_shndx].sh_name,
                                     sec_map[es->st_shndx], 0,
                                     sec_base[es->st_shndx], 0);
                continue;
            }
            if (!name[0])
                continue;

            if (es->st_shndx == SHN_UNDEF) {
                sym_map[s] = add_sym(name, SEC_NONE,
                                     (bind == STB_WEAK) ? 2 : 1, 0, 0);
            } else if (es->st_shndx == SHN_COMMON) {
                uint32_t off = alloc_bss(es->st_size,
                                         es->st_value ? es->st_value : 4u);
                sym_map[s] = add_sym(name, SEC_BSS, 1, off, es->st_size);
            } else if (es->st_shndx < shnum &&
                       sec_map[es->st_shndx] != SEC_NONE) {
                uint8_t b = (bind == STB_LOCAL) ? 0
                          : ((bind == STB_WEAK) ? 2 : 1);
                sym_map[s] = add_sym(name, sec_map[es->st_shndx], b,
                                     sec_base[es->st_shndx] + es->st_value,
                                     es->st_size);
            }
        }
    }

    /* 3. Import relocations */
    for (uint16_t i = 1; i < shnum; i++) {
        if (shdrs[i].sh_type != SHT_REL)
            continue;
        uint32_t target_sh = shdrs[i].sh_info;
        if (target_sh >= shnum || sec_map[target_sh] == SEC_NONE)
            continue;

        const Elf32_Rel *erels = (const Elf32_Rel *)(obj + shdrs[i].sh_offset);
        uint32_t rcount = shdrs[i].sh_size / sizeof(Elf32_Rel);
        for (uint32_t r = 0; r < rcount; r++) {
            uint32_t sidx = erels[r].r_info >> 8;
            uint8_t rtype = (uint8_t)(erels[r].r_info & 0xFFu);
            if (sidx < 2048 && sym_map[sidx] >= 0) {
                add_reloc(sec_map[target_sh],
                          sec_base[target_sh] + erels[r].r_offset,
                          sym_map[sidx], rtype, 0);
            }
        }
    }
}

static bool obj_defines_needed_sym(const uint8_t *obj, size_t obj_sz)
{
    if (obj_sz < sizeof(Elf32_Ehdr))
        return false;
    const Elf32_Ehdr *eh = (const Elf32_Ehdr *)obj;
    if (eh->e_ident[0] != 0x7F || eh->e_ident[1] != 'E')
        return false;

    const Elf32_Shdr *shdrs = (const Elf32_Shdr *)(obj + eh->e_shoff);
    for (uint16_t i = 1; i < eh->e_shnum; i++) {
        if (shdrs[i].sh_type != SHT_SYMTAB)
            continue;
        const Elf32_Sym *esyms = (const Elf32_Sym *)(obj + shdrs[i].sh_offset);
        uint32_t scount = shdrs[i].sh_size / sizeof(Elf32_Sym);
        const char *strtab = (const char *)(obj + shdrs[shdrs[i].sh_link].sh_offset);

        for (uint32_t s = 1; s < scount; s++) {
            uint8_t bind = esyms[s].st_info >> 4;
            if (bind == STB_GLOBAL && esyms[s].st_shndx != SHN_UNDEF) {
                const char *name = strtab + esyms[s].st_name;
                int g = find_global_sym(name);
                if (g >= 0 && syms[g].sec == SEC_NONE)
                    return true;
            }
        }
    }
    return false;
}

static void link_archive(const char *ar_path)
{
    size_t sz = 0;
    uint8_t *ar = (uint8_t *)read_entire_file(ar_path, &sz);
    if (!ar)
        return;
    if (sz < 8 || memcmp(ar, "!<arch>\n", 8) != 0) {
        free(ar);
        return;
    }

    bool linked_member[2048] = {0};
    bool progress = true;
    while (progress) {
        progress = false;
        size_t off = 8;
        int midx = 0;
        while (off + 60 <= sz && midx < 2048) {
            char size_str[16] = {0};
            memcpy(size_str, ar + off + 48, 10);
            size_t msize = (size_t)strtoul(size_str, NULL, 10);
            const uint8_t *mdata = ar + off + 60;
            if (off + 60 + msize > sz)
                break;

            if (!linked_member[midx] && ar[off] != '/' &&
                msize >= sizeof(Elf32_Ehdr)) {
                if (obj_defines_needed_sym(mdata, msize)) {
                    linked_member[midx] = true;
                    link_elf32_obj(mdata, msize);
                    progress = true;
                }
            }
            off += 60 + ((msize + 1u) & ~(size_t)1u);
            midx++;
        }
    }
    free(ar);
}

/* ---------------- EF+ef_ (.ef) Executable Emitter ---------------- */
typedef struct {
    uint8_t  ef_ident[16];
    uint16_t ef_type;
    uint16_t ef_machine;
    uint32_t ef_version;
    uint64_t ef_entry;
    uint64_t ef_phoff;
    uint64_t ef_shoff;
    uint32_t ef_flags;
    uint16_t ef_ehsize;
    uint16_t ef_phentsize;
    uint16_t ef_phnum;
    uint16_t ef_shentsize;
    uint16_t ef_shnum;
    uint16_t ef_shstrndx;
} __attribute__((packed)) Ef64_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} __attribute__((packed)) Ef64_Phdr;

static void emit_ef_executable(const char *out_path)
{
    /* Layout:
     *   0x0000: Ef64_Ehdr (64) + 2 * Ef64_Phdr (112) = 176 bytes
     *   0x0100: .text
     *   aligned 16:   .rodata
     *   aligned 4096: .data + .tdata
     *   aligned 4096: .bss
     */
    uint32_t text_off   = 0x100u;
    uint32_t rodata_off = align_up(text_off + text_len, 16u);
    uint32_t data_off   = align_up(rodata_off + rodata_len, 4096u);
    uint32_t tdata_off  = align_up(data_off + data_len, 16u);
    uint32_t file_end   = tdata_off + tdata_len;
    uint32_t bss_off    = align_up(file_end, 4096u);
    uint32_t mem_end    = bss_off + bss_len;

    uint32_t text_va   = BASE_VADDR + text_off;
    uint32_t rodata_va = BASE_VADDR + rodata_off;
    uint32_t data_va   = BASE_VADDR + data_off;
    uint32_t tdata_va  = BASE_VADDR + tdata_off;
    uint32_t bss_va    = BASE_VADDR + bss_off;

    /* Synthesize linker-provided symbols */
    uint32_t got_off = emit_data(NULL, 16, 4);
    add_sym("GLOBAL_OFFSET_TABLE", SEC_DATA, 1, got_off, 0);
    add_sym("__preinit_array_start", SEC_RODATA, 1, rodata_len, 0);
    add_sym("__preinit_array_end",   SEC_RODATA, 1, rodata_len, 0);
    add_sym("__init_array_start",    SEC_RODATA, 1, rodata_len, 0);
    add_sym("__init_array_end",      SEC_RODATA, 1, rodata_len, 0);
    add_sym("__fini_array_start",    SEC_RODATA, 1, rodata_len, 0);
    add_sym("__fini_array_end",      SEC_RODATA, 1, rodata_len, 0);
    add_sym("__ehdr_start",          SEC_TEXT,   1, 0, 0);
    syms[find_global_sym("__ehdr_start")].vaddr = BASE_VADDR;

    /* Resolve symbol virtual addresses */
    for (int i = 0; i < num_syms; i++) {
        if (strcmp(syms[i].name, "__ehdr_start") == 0) {
            syms[i].vaddr = BASE_VADDR;
            continue;
        }
        switch (syms[i].sec) {
        case SEC_TEXT:   syms[i].vaddr = text_va + syms[i].offset;   break;
        case SEC_RODATA: syms[i].vaddr = rodata_va + syms[i].offset; break;
        case SEC_DATA:   syms[i].vaddr = data_va + syms[i].offset;   break;
        case SEC_BSS:    syms[i].vaddr = bss_va + syms[i].offset;    break;
        case SEC_TDATA:  syms[i].vaddr = tdata_va + syms[i].offset;  break;
        case SEC_TBSS:   syms[i].vaddr = tdata_va + tdata_len + syms[i].offset; break;
        default:
            if (syms[i].bind == 2)
                syms[i].vaddr = 0;              /* weak undef -> 0 */
            else
                die("undefined reference to '%s'", syms[i].name);
            break;
        }
    }

    uint32_t got_va = find_global_sym("GLOBAL_OFFSET_TABLE") >= 0
        ? syms[find_global_sym("GLOBAL_OFFSET_TABLE")].vaddr
        : data_va;
    uint32_t tls_total = align_up(tdata_len + tbss_len, 16u);

    /* Apply all relocations */
    for (int i = 0; i < num_rels; i++) {
        reloc_t *r = &rels[i];
        uint8_t *buf = NULL;
        uint32_t base_va = 0;

        if (r->sec == SEC_TEXT)        { buf = sec_text;   base_va = text_va; }
        else if (r->sec == SEC_RODATA) { buf = sec_rodata; base_va = rodata_va; }
        else if (r->sec == SEC_DATA)   { buf = sec_data;   base_va = data_va; }
        else if (r->sec == SEC_TDATA)  { buf = sec_tdata;  base_va = tdata_va; }
        else
            continue;

        uint32_t P = base_va + r->offset;
        uint32_t S = syms[r->sym_idx].vaddr;
        int32_t  A = 0;
        memcpy(&A, buf + r->offset, 4);
        A += r->addend;

        uint32_t val = 0;
        if (r->type == R_386_32) {
            val = S + (uint32_t)A;
        } else if (r->type == R_386_PC32 || r->type == R_386_PLT32) {
            val = S + (uint32_t)A - P;
        } else if (r->type == R_386_GOTPC) {
            val = got_va + (uint32_t)A - P;
        } else if (r->type == R_386_GOTOFF) {
            val = S + (uint32_t)A - got_va;
        } else if (r->type == R_386_GOT32 || r->type == R_386_GOT32X) {
            uint32_t slot_off = emit_data(&S, 4, 4);
            val = (data_va + slot_off) - got_va;
        } else if (r->type == R_386_TLS_LE) {
            val = (S - tdata_va) - tls_total + (uint32_t)A;
        } else {
            continue;
        }
        memcpy(buf + r->offset, &val, 4);
    }

    int entry_idx = find_global_sym("_efl_start");
    if (entry_idx < 0)
        entry_idx = find_global_sym("main");
    if (entry_idx < 0)
        die("no entry point (_efl_start or main)");

    uint8_t *out = calloc(1, file_end);
    if (!out)
        die("out of memory writing executable");

    Ef64_Ehdr *eh = (Ef64_Ehdr *)out;
    eh->ef_ident[0] = 'E'; eh->ef_ident[1] = 'F'; eh->ef_ident[2] = '+';
    eh->ef_ident[3] = 'e'; eh->ef_ident[4] = 'f'; eh->ef_ident[5] = '_';
    eh->ef_ident[6] = 1;                        /* 32-bit */
    eh->ef_ident[7] = 1;                        /* LSB */
    eh->ef_ident[8] = 1;                        /* version */
    eh->ef_type      = 2;                       /* EF_ET_EXEC */
    eh->ef_machine   = 3;                       /* EM_386 */
    eh->ef_version   = 1;
    eh->ef_entry     = syms[entry_idx].vaddr;
    eh->ef_phoff     = sizeof(Ef64_Ehdr);
    eh->ef_shoff     = 0;
    eh->ef_ehsize    = sizeof(Ef64_Ehdr);
    eh->ef_phentsize = sizeof(Ef64_Phdr);
    eh->ef_phnum     = 2;
    eh->ef_shentsize = 64;
    eh->ef_shnum     = 1;

    Ef64_Phdr *ph = (Ef64_Phdr *)(out + sizeof(Ef64_Ehdr));

    /* Phdr[0]: PT_LOAD */
    ph[0].p_type   = 1;
    ph[0].p_flags  = 7;                         /* RWX */
    ph[0].p_offset = 0;
    ph[0].p_vaddr  = BASE_VADDR;
    ph[0].p_paddr  = BASE_VADDR;
    ph[0].p_filesz = file_end;
    ph[0].p_memsz  = mem_end;
    ph[0].p_align  = 0x1000;

    /* Phdr[1]: PT_TLS */
    ph[1].p_type   = 7;
    ph[1].p_flags  = 4;                         /* R */
    ph[1].p_offset = tdata_off;
    ph[1].p_vaddr  = tdata_va;
    ph[1].p_paddr  = tdata_va;
    ph[1].p_filesz = tdata_len;
    ph[1].p_memsz  = tls_total;
    ph[1].p_align  = 16;

    memcpy(out + text_off,   sec_text,   text_len);
    memcpy(out + rodata_off, sec_rodata, rodata_len);
    memcpy(out + data_off,   sec_data,   data_len);
    memcpy(out + tdata_off,  sec_tdata,  tdata_len);

    int fd = open(out_path, O_CREAT | O_WRONLY | O_TRUNC);
    if (fd < 0)
        die("cannot create output '%s'", out_path);
    size_t written = 0;
    while (written < file_end) {
        int wr = write(fd, out + written, file_end - written);
        if (wr <= 0)
            break;
        written += (size_t)wr;
    }
    close(fd);
    free(out);
}

int main(int argc, char **argv)
{
    const char *in_file = NULL;
    const char *out_file = "a.ef";

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_file = argv[++i];
        } else if (strncmp(argv[i], "-I", 2) == 0 && num_inc_dirs < 8) {
            inc_dirs[num_inc_dirs++] = argv[i] + 2;
        } else if (argv[i][0] != '-') {
            in_file = argv[i];
        }
    }

    if (!in_file) {
        printf("Usage: cc <source.c> [-I] [-o <out.ef>]\n");
        return 1;
    }

    define_macro("i386", "1");
    define_macro("ANION", "1");
    define_macro("NULL", "0");

    preprocess_file(in_file, 0);
    lex_p = pp_buf;
    next_tok();
    parse_translation_unit();

    size_t sz = 0;
    uint8_t *crt0 = (uint8_t *)read_entire_file("/usr/lib/crt0.o", &sz);
    if (crt0) {
        link_elf32_obj(crt0, sz);
        free(crt0);
    }
    uint8_t *libef = (uint8_t *)read_entire_file("/usr/lib/libef.o", &sz);
    if (libef) {
        link_elf32_obj(libef, sz);
        free(libef);
    }
    link_archive("/usr/lib/libc.a");
    link_archive("/usr/lib/libgcc.a");

    emit_ef_executable(out_file);
    return 0;
}
