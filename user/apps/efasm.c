#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>

#define MAX_CODE   65536
#define MAX_LABELS 512
#define MAX_FIXUPS 1024

typedef struct { char name[64]; uint32_t offset; } Label;
typedef struct { uint32_t offset; char name[64]; int is_rel; } Fixup;

static uint8_t code[MAX_CODE];
static uint32_t code_len = 0;
static Label labels[MAX_LABELS];
static int label_count = 0;
static Fixup fixups[MAX_FIXUPS];
static int fixup_count = 0;

static void emit8(uint8_t b) {
    if (code_len >= MAX_CODE) { fprintf(stderr, "Code buffer overflow\n"); exit(1); }
    code[code_len++] = b;
}

static void emit32(uint32_t v) {
    emit8(v & 0xFF); emit8((v >> 8) & 0xFF);
    emit8((v >> 16) & 0xFF); emit8((v >> 24) & 0xFF);
}

static void add_label(const char *name, uint32_t off) {
    if (label_count >= MAX_LABELS) { fprintf(stderr, "Too many labels\n"); exit(1); }
    strncpy(labels[label_count].name, name, 63);
    labels[label_count].name[63] = '\0';
    labels[label_count].offset = off;
    label_count++;
}

static void add_fixup(uint32_t off, const char *name, int is_rel) {
    if (fixup_count >= MAX_FIXUPS) { fprintf(stderr, "Too many fixups\n"); exit(1); }
    fixups[fixup_count].offset = off;
    strncpy(fixups[fixup_count].name, name, 63);
    fixups[fixup_count].name[63] = '\0';
    fixups[fixup_count].is_rel = is_rel;
    fixup_count++;
}

static int find_label(const char *name, uint32_t *out) {
    for (int i = 0; i < label_count; i++) {
        if (strcmp(labels[i].name, name) == 0) { *out = labels[i].offset; return 1; }
    }
    return 0;
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) *--end = '\0';
    return s;
}

static int parse_reg(const char *s) {
    const char *regs[8] = {"eax","ecx","edx","ebx","esp","ebp","esi","edi"};
    for (int i = 0; i < 8; i++) {
        if (strcasecmp(s, regs[i]) == 0) return i;
    }
    return -1;
}

static int parse_num(const char *s, uint32_t *out) {
    char *end;
    if (s[0] == '\'' && s[2] == '\'' && s[3] == '\0') { *out = (uint8_t)s[1]; return 1; }
    unsigned long v = strtoul(s, &end, 0);
    if (*s != '\0' && *end == '\0') { *out = (uint32_t)v; return 1; }
    return 0;
}

static void parse_db(const char *p) {
    while (*p) {
        while (isspace((unsigned char)*p) || *p == ',') p++;
        if (!*p) break;
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            while (*p && *p != q) {
                if (*p == '\\' && p[1]) {
                    p++;
                    if (*p == 'n') emit8('\n');
                    else if (*p == 'r') emit8('\r');
                    else if (*p == 't') emit8('\t');
                    else if (*p == '0') emit8('\0');
                    else emit8(*p);
                } else {
                    emit8((uint8_t)*p);
                }
                p++;
            }
            if (*p == q) p++;
        } else {
            char tok[64]; int k = 0;
            while (*p && *p != ',' && !isspace((unsigned char)*p) && k < 63) tok[k++] = *p++;
            tok[k] = '\0';
            uint32_t v;
            if (!parse_num(tok, &v)) { fprintf(stderr, "Bad db value: %s\n", tok); exit(1); }
            emit8(v & 0xFF);
        }
    }
}

static void assemble_line(char *line, int lineno) {
    /* Strip comments outside quotes */
    int in_q = 0; char qch = 0;
    for (char *p = line; *p; p++) {
        if (!in_q && (*p == '"' || *p == '\'')) { in_q = 1; qch = *p; }
        else if (in_q && *p == qch) { in_q = 0; }
        else if (!in_q && *p == ';') { *p = '\0'; break; }
    }
    line = trim(line);
    if (!*line) return;

    /* Check for label */
    char *colon = strchr(line, ':');
    if (colon && (!strchr(line, '"') || colon < strchr(line, '"'))) {
        *colon = '\0';
        add_label(trim(line), code_len);
        line = trim(colon + 1);
        if (!*line) return;
    }

    char op[32]; int i = 0;
    while (*line && !isspace((unsigned char)*line) && i < 31) op[i++] = *line++;
    op[i] = '\0';
    char *rest = trim(line);

    if (strcasecmp(op, "db") == 0) { parse_db(rest); return; }
    if (strcasecmp(op, "dd") == 0) {
        uint32_t v;
        if (parse_num(rest, &v)) emit32(v);
        else { add_fixup(code_len, rest, 0); emit32(0); }
        return;
    }
    if (strcasecmp(op, "nop") == 0) { emit8(0x90); return; }
    if (strcasecmp(op, "ret") == 0) { emit8(0xC3); return; }
    if (strcasecmp(op, "int") == 0) {
        uint32_t v;
        if (!parse_num(rest, &v)) { fprintf(stderr, "Line %d: bad int vector\n", lineno); exit(1); }
        emit8(0xCD); emit8(v & 0xFF); return;
    }
    if (strcasecmp(op, "push") == 0) {
        int r = parse_reg(rest);
        uint32_t v;
        if (r >= 0) emit8(0x50 + r);
        else if (parse_num(rest, &v)) { emit8(0x68); emit32(v); }
        else { emit8(0x68); add_fixup(code_len, rest, 0); emit32(0); }
        return;
    }
    if (strcasecmp(op, "pop") == 0) {
        int r = parse_reg(rest);
        if (r < 0) { fprintf(stderr, "Line %d: bad pop reg\n", lineno); exit(1); }
        emit8(0x58 + r); return;
    }
    if (strcasecmp(op, "inc") == 0 || strcasecmp(op, "dec") == 0) {
        int r = parse_reg(rest);
        if (r < 0) { fprintf(stderr, "Line %d: bad reg\n", lineno); exit(1); }
        emit8((strcasecmp(op, "inc") == 0 ? 0x40 : 0x48) + r); return;
    }

    /* Branches & calls */
    const char *jops[] = {"jmp","call","je","jne","jl","jge","jle","jg"};
    const uint8_t jop1[] = {0xE9, 0xE8, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F};
    const uint8_t jop2[] = {0x00, 0x00, 0x84, 0x85, 0x8C, 0x8D, 0x8E, 0x8F};
    for (int j = 0; j < 8; j++) {
        if (strcasecmp(op, jops[j]) == 0) {
            emit8(jop1[j]);
            if (jop2[j]) emit8(jop2[j]);
            add_fixup(code_len, rest, 1);
            emit32(0);
            return;
        }
    }

    /* Two-operand ALU: mov, add, sub, xor, cmp */
    char *comma = strchr(rest, ',');
    if (!comma) { fprintf(stderr, "Line %d: unknown instruction '%s'\n", lineno, op); exit(1); }
    *comma = '\0';
    char *dst = trim(rest), *src = trim(comma + 1);
    int rd = parse_reg(dst), rs = parse_reg(src);

    if (rd < 0) { fprintf(stderr, "Line %d: destination must be register\n", lineno); exit(1); }

    if (rs >= 0) {
        uint8_t opc = 0;
        if (strcasecmp(op, "mov") == 0) opc = 0x89;
        else if (strcasecmp(op, "add") == 0) opc = 0x01;
        else if (strcasecmp(op, "sub") == 0) opc = 0x29;
        else if (strcasecmp(op, "xor") == 0) opc = 0x31;
        else if (strcasecmp(op, "cmp") == 0) opc = 0x39;
        else { fprintf(stderr, "Line %d: bad op '%s'\n", lineno, op); exit(1); }
        emit8(opc); emit8(0xC0 | (rs << 3) | rd);
        return;
    }

    /* mov reg, [label] */
    size_t slen = strlen(src);
    if (strcasecmp(op, "mov") == 0 && slen > 2 && src[0] == '[' && src[slen-1] == ']') {
        src[slen-1] = '\0';
        emit8(0x8B); emit8((rd << 3) | 0x05);
        add_fixup(code_len, trim(src + 1), 0);
        emit32(0);
        return;
    }

    uint32_t imm;
    if (strcasecmp(op, "mov") == 0) {
        emit8(0xB8 + rd);
        if (parse_num(src, &imm)) emit32(imm);
        else { add_fixup(code_len, src, 0); emit32(0); }
        return;
    }

    if (!parse_num(src, &imm)) { fprintf(stderr, "Line %d: bad immediate '%s'\n", lineno, src); exit(1); }
    uint8_t ext = 0;
    if (strcasecmp(op, "add") == 0) ext = 0;
    else if (strcasecmp(op, "sub") == 0) ext = 5;
    else if (strcasecmp(op, "xor") == 0) ext = 6;
    else if (strcasecmp(op, "cmp") == 0) ext = 7;
    else { fprintf(stderr, "Line %d: bad op '%s'\n", lineno, op); exit(1); }
    emit8(0x81); emit8(0xC0 | (ext << 3) | rd); emit32(imm);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <input.asm> [-o out.ef] [--base 0x400000]\n", argv[0]);
        return 1;
    }
    const char *in_file = argv[1];
    const char *out_file = "out.ef";
    uint32_t base_vaddr = 0x400000;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out_file = argv[++i];
        else if (strcmp(argv[i], "--base") == 0 && i + 1 < argc) base_vaddr = strtoul(argv[++i], NULL, 0);
    }

    FILE *f = fopen(in_file, "r");
    if (!f) { perror("fopen input"); return 1; }

    char line[512]; int lineno = 0;
    while (fgets(line, sizeof(line), f)) assemble_line(line, ++lineno);
    fclose(f);

    /* Resolve labels */
    for (int i = 0; i < fixup_count; i++) {
        uint32_t target;
        if (!find_label(fixups[i].name, &target)) {
            fprintf(stderr, "Undefined label: '%s'\n", fixups[i].name);
            return 1;
        }
        uint32_t off = fixups[i].offset;
        uint32_t val = fixups[i].is_rel ? (target - (off + 4)) : (base_vaddr + target);
        code[off] = val & 0xFF; code[off+1] = (val >> 8) & 0xFF;
        code[off+2] = (val >> 16) & 0xFF; code[off+3] = (val >> 24) & 0xFF;
    }

    FILE *out = fopen(out_file, "wb");
    if (!out) { perror("fopen output"); return 1; }

    /* Placeholder .ef header (Magic + Entry + Code Size) - adjust to match ef_loader.h! */
    uint8_t magic[4] = {'E', 'F', 0, 0};
    fwrite(magic, 1, 4, out);
    fwrite(&base_vaddr, 4, 1, out);
    fwrite(&code_len, 4, 1, out);
    fwrite(code, 1, code_len, out);
    fclose(out);

    printf("Compiled %s -> %s (%u bytes)\n", in_file, out_file, code_len + 12);
    return 0;
}
