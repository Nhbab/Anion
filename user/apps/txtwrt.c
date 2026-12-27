#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#ifndef errno
static int txtwrt_errno = 0;
#define errno txtwrt_errno
#endif

#ifndef STDIN_FILENO
#define STDIN_FILENO 0
#endif
#ifndef STDOUT_FILENO
#define STDOUT_FILENO 1
#endif

#if !defined(_POSIX_C_SOURCE) && !defined(__ssize_t_defined)
typedef long ssize_t;
#endif

#ifndef TIOCGWINSZ
#define TIOCGWINSZ 0x5413u
struct winsize {
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
};
#endif

#ifndef TCSAFLUSH
#define TCSAFLUSH 2
#endif

typedef struct {
    char *s;
    size_t len;
    size_t cap;
} Line;

typedef struct {
    Line *lines;
    size_t count;
    size_t cap;
    size_t cx, cy;
    size_t row_off;
    size_t col_off;
    int rows, cols;
    int dirty;
    char *filename;
    char status[128];
    struct termios orig_termios;
    int raw_enabled;
} Editor;

static Editor E;

static int k_iscntrl(int c) {
    return (c >= 0 && c < 32) || c == 127;
}

static char *k_strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static void disable_raw(void) {
    if (E.raw_enabled) {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &E.orig_termios);
        E.raw_enabled = 0;
    }
}

static void die(const char *msg) {
    disable_raw();
    write(STDOUT_FILENO, "\x1b[2J\x1b[H", 7);
    fprintf(stderr, "txtwrt: %s\n", msg);
    exit(1);
}

static void enable_raw(void) {
    if (tcgetattr(STDIN_FILENO, &E.orig_termios) == -1) die("tcgetattr");
    struct termios raw = E.orig_termios;
    raw.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    raw.c_oflag &= ~(OPOST);
    raw.c_cflag |= CS8;
    raw.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 1;
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == -1) die("tcsetattr");
    E.raw_enabled = 1;
}

static void update_size(void) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1 || ws.ws_col == 0) {
        E.rows = 24;
        E.cols = 80;
    } else {
        E.rows = ws.ws_row;
        E.cols = ws.ws_col;
    }
    if (E.rows < 3) E.rows = 3;
}

static void line_ensure(Line *l, size_t need) {
    if (need <= l->cap) return;
    size_t ncap = l->cap ? l->cap * 2 : 32;
    while (ncap < need) ncap *= 2;
    char *ns = realloc(l->s, ncap);
    if (!ns) die("realloc");
    l->s = ns;
    l->cap = ncap;
}

static void insert_line(size_t at, const char *txt, size_t len) {
    if (E.count == E.cap) {
        E.cap = E.cap ? E.cap * 2 : 64;
        E.lines = realloc(E.lines, E.cap * sizeof(Line));
        if (!E.lines) die("realloc");
    }
    memmove(&E.lines[at + 1], &E.lines[at], (E.count - at) * sizeof(Line));
    Line *l = &E.lines[at];
    l->len = len;
    l->cap = len + 16;
    l->s = malloc(l->cap);
    if (!l->s) die("malloc");
    if (len) memcpy(l->s, txt, len);
    l->s[len] = '\0';
    E.count++;
}

static void load_file(const char *path) {
    E.filename = k_strdup(path);
    FILE *fp = fopen(path, "r");
    if (!fp) {
        insert_line(0, "", 0);
        snprintf(E.status, sizeof(E.status), "[ New File ]");
        return;
    }

    size_t cap = 4096, len = 0;
    char *buf = malloc(cap);
    if (!buf) die("malloc");

    for (;;) {
        if (len + 1024 >= cap) {
            cap *= 2;
            char *nb = realloc(buf, cap);
            if (!nb) die("realloc");
            buf = nb;
        }
        size_t n = fread(buf + len, 1, 1024, fp);
        len += n;
        if (n < 1024) break;
    }
    fclose(fp);

    size_t start = 0;
    for (size_t i = 0; i < len; i++) {
        if (buf[i] == '\n') {
            size_t end = i;
            if (end > start && buf[end - 1] == '\r') end--;
            insert_line(E.count, buf + start, end - start);
            start = i + 1;
        }
    }
    if (start < len || E.count == 0) {
        size_t end = len;
        if (end > start && buf[end - 1] == '\r') end--;
        insert_line(E.count, buf + start, end - start);
    }

    free(buf);
    snprintf(E.status, sizeof(E.status), "Loaded %zu lines", E.count);
}

static void save_file(void) {
    if (!E.filename) E.filename = k_strdup("untitled.txt");
    FILE *fp = fopen(E.filename, "w");
    if (!fp) {
        snprintf(E.status, sizeof(E.status), "Save failed (errno %d)", errno);
        return;
    }
    size_t bytes = 0;
    for (size_t i = 0; i < E.count; i++) {
        fwrite(E.lines[i].s, 1, E.lines[i].len, fp);
        fputc('\n', fp);
        bytes += E.lines[i].len + 1;
    }
    fclose(fp);
    E.dirty = 0;
    snprintf(E.status, sizeof(E.status), "Wrote %zu lines (%zu bytes)", E.count, bytes);
}

static void insert_char(int ch) {
    Line *l = &E.lines[E.cy];
    if (E.cx > l->len) E.cx = l->len;
    line_ensure(l, l->len + 2);
    memmove(&l->s[E.cx + 1], &l->s[E.cx], l->len - E.cx + 1);
    l->s[E.cx++] = (char)ch;
    l->len++;
    E.dirty = 1;
}

static void insert_newline(void) {
    Line *l = &E.lines[E.cy];
    if (E.cx > l->len) E.cx = l->len;
    insert_line(E.cy + 1, l->s + E.cx, l->len - E.cx);
    l = &E.lines[E.cy];
    l->len = E.cx;
    l->s[l->len] = '\0';
    E.cy++;
    E.cx = 0;
    E.dirty = 1;
}

static void backspace_char(void) {
    if (E.cx > 0) {
        Line *l = &E.lines[E.cy];
        memmove(&l->s[E.cx - 1], &l->s[E.cx], l->len - E.cx + 1);
        l->len--;
        E.cx--;
        E.dirty = 1;
    } else if (E.cy > 0) {
        Line *prev = &E.lines[E.cy - 1];
        Line *cur = &E.lines[E.cy];
        size_t old_len = prev->len;
        line_ensure(prev, prev->len + cur->len + 1);
        memcpy(prev->s + prev->len, cur->s, cur->len + 1);
        prev->len += cur->len;
        free(cur->s);
        memmove(&E.lines[E.cy], &E.lines[E.cy + 1], (E.count - E.cy - 1) * sizeof(Line));
        E.count--;
        E.cy--;
        E.cx = old_len;
        E.dirty = 1;
    }
}

static void scroll_and_draw(void) {
    update_size();
    int view_rows = E.rows - 2;
    if (E.cy < E.row_off) E.row_off = E.cy;
    if (E.cy >= E.row_off + (size_t)view_rows) E.row_off = E.cy - view_rows + 1;
    if (E.cx < E.col_off) E.col_off = E.cx;
    if (E.cx >= E.col_off + (size_t)E.cols) E.col_off = E.cx - E.cols + 1;

    printf("\x1b[?25l\x1b[H");
    printf("\x1b[7m %-*.*s \x1b[m\r\n", E.cols - 2, E.cols - 2,
           E.filename ? E.filename : "New Buffer");

    for (int r = 0; r < view_rows; r++) {
        size_t idx = E.row_off + (size_t)r;
        printf("\x1b[K");
        if (idx < E.count) {
            Line *l = &E.lines[idx];
            if (E.col_off < l->len) {
                int n = (int)(l->len - E.col_off);
                if (n > E.cols) n = E.cols;
                fwrite(l->s + E.col_off, 1, (size_t)n, stdout);
            }
        } else {
            putchar('~');
        }
        printf("\r\n");
    }

    printf("\x1b[K\x1b[7m %-*.*s \x1b[m\r\n", E.cols - 2, E.cols - 2, E.status);
    printf("\x1b[K^O Write Out   ^X Exit   Arrows: Move   Backspace: Delete");
    printf("\x1b[%d;%dH\x1b[?25h", (int)(E.cy - E.row_off) + 2, (int)(E.cx - E.col_off) + 1);
    fflush(stdout);
}

static int read_key(void) {
    char c;
    ssize_t n;
    while ((n = read(STDIN_FILENO, &c, 1)) != 1) {
        if (n == -1 && errno != EAGAIN) die("read");
    }
    if (c != '\x1b') return (unsigned char)c;
    char seq[2];
    if (read(STDIN_FILENO, &seq[0], 1) != 1) return '\x1b';
    if (read(STDIN_FILENO, &seq[1], 1) != 1) return '\x1b';
    if (seq[0] == '[') {
        if (seq[1] == 'A') return 1000;
        if (seq[1] == 'B') return 1001;
        if (seq[1] == 'C') return 1002;
        if (seq[1] == 'D') return 1003;
    }
    return '\x1b';
}

int main(int argc, char **argv) {
    enable_raw();
    load_file(argc > 1 ? argv[1] : "untitled.txt");

    int quit_armed = 0;
    for (;;) {
        scroll_and_draw();
        int k = read_key();
        if (k == ('x' & 0x1f)) {
            if (E.dirty && !quit_armed) {
                snprintf(E.status, sizeof(E.status), "Unsaved changes! Press ^X again to discard");
                quit_armed = 1;
                continue;
            }
            break;
        }
        quit_armed = 0;

        if (k == ('o' & 0x1f)) save_file();
        else if (k == '\r' || k == '\n') insert_newline();
        else if (k == 127 || k == 8) backspace_char();
        else if (k == 1000 && E.cy > 0) { E.cy--; if (E.cx > E.lines[E.cy].len) E.cx = E.lines[E.cy].len; }
        else if (k == 1001 && E.cy + 1 < E.count) { E.cy++; if (E.cx > E.lines[E.cy].len) E.cx = E.lines[E.cy].len; }
        else if (k == 1002 && E.cx < E.lines[E.cy].len) E.cx++;
        else if (k == 1003 && E.cx > 0) E.cx--;
        else if (!k_iscntrl(k) && k < 128) insert_char(k);
    }

    disable_raw();
    write(STDOUT_FILENO, "\x1b[2J\x1b[H", 7);
    for (size_t i = 0; i < E.count; i++) free(E.lines[i].s);
    free(E.lines);
    free(E.filename);
    return 0;
}