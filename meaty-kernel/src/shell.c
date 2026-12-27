#include "kernel.h"

#define LINE_MAX 128
#define PATH_MAX_LEN 96

typedef void (*cmd_fn)(const char *args);

static void cmd_help(const char *a);
static void cmd_clear(const char *a);
static void cmd_ver(const char *a);
static void cmd_echo(const char *a);
static void cmd_ticks(const char *a);
static void cmd_uptime(const char *a);
static void cmd_mem(const char *a);
static void cmd_sleep(const char *a);
static void cmd_ls(const char *a);
static void cmd_cat(const char *a);
static void cmd_run(const char *a);
static void cmd_panic(const char *a);
static void cmd_reboot(const char *a);

typedef struct {
    const char *name;
    cmd_fn      fn;
    const char *help;
} command_t;

static const command_t commands[] = {
    { "help",   cmd_help,   "list commands" },
    { "clear",  cmd_clear,  "clear the screen" },
    { "ver",    cmd_ver,    "kernel version" },
    { "echo",   cmd_echo,   "echo the arguments" },
    { "ticks",  cmd_ticks,  "timer ticks since boot (100 Hz)" },
    { "uptime", cmd_uptime, "seconds since boot" },
    { "mem",    cmd_mem,    "memory statistics" },
    { "sleep",  cmd_sleep,  "sleep N seconds" },
    { "ls",     cmd_ls,     "list the embedded root filesystem" },
    { "cat",    cmd_cat,    "print a file: cat /etc/motd" },
    { "run",    cmd_run,    "run a program in ring 3: run hello" },
    { "panic",  cmd_panic,  "trigger a test kernel panic" },
    { "reboot", cmd_reboot, "reboot the machine" },
};
#define NUM_COMMANDS (sizeof(commands) / sizeof(commands[0]))

static uint32_t parse_uint(const char *s) {
    uint32_t v = 0;
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (uint32_t)(*s++ - '0');
    return v;
}

static void readline(char *buf, size_t max) {
    size_t n = 0;
    for (;;) {
        int c = keyboard_getc();
        if (c == '\n') {
            console_putc('\n');
            break;
        }
        if (c == '\b') {
            if (n > 0) {
                n--;
                console_puts("\b \b");
            }
            continue;
        }
        if (c >= 32 && c < 127 && n < max - 1) {
            buf[n++] = (char)c;
            console_putc((char)c);
        }
    }
    buf[n] = '\0';
}

/* Relative args are prefixed with dir; ".ef" is appended when add_ef is set and missing. */
static void build_path(const char *dir, const char *arg, int add_ef, char *out, size_t max) {
    size_t n = 0;
    if (arg[0] != '/')
        for (const char *d = dir; *d && n + 1 < max; d++)
            out[n++] = *d;
    for (const char *p = arg; *p && n + 1 < max; p++)
        out[n++] = *p;
    int has_ef = n >= 3 && out[n - 3] == '.' && out[n - 2] == 'e' && out[n - 1] == 'f';
    if (add_ef && arg[0] != '/' && !has_ef)
        for (const char *e = ".ef"; *e && n + 1 < max; e++)
            out[n++] = *e;
    out[n] = '\0';
}

static void cmd_help(const char *a) {
    (void)a;
    for (size_t i = 0; i < NUM_COMMANDS; i++)
        kprintf("  %-8s %s\n", commands[i].name, commands[i].help);
}

static void cmd_clear(const char *a)  { (void)a; console_clear(); }

static void cmd_ver(const char *a) {
    (void)a;
    kprintf("%s kernel %s (i386, ring 3 user mode, EF+ef_ loader)\n", KERNEL_NAME, KERNEL_VERSION);
}

static void cmd_echo(const char *a) { kprintf("%s\n", a); }

static void cmd_ticks(const char *a) {
    (void)a;
    kprintf("%u ticks\n", timer_ticks());
}

static void cmd_uptime(const char *a) {
    (void)a;
    kprintf("up %u s\n", timer_ticks() / 100);
}

static void cmd_mem(const char *a) {
    (void)a;
    mem_report();
}

static void cmd_sleep(const char *a) {
    uint32_t secs = parse_uint(a);
    kprintf("sleeping %u s...\n", secs);
    timer_sleep_ticks(secs * 100);
    kprintf("awake\n");
}

static void cmd_ls(const char *a) {
    (void)a;
    for (uint32_t i = 0; i < ramdisk_count; i++)
        kprintf("  %6u  %s\n", ramdisk_files[i].size, ramdisk_files[i].path);
}

static void cmd_cat(const char *a) {
    if (!*a) { kprintf("usage: cat <path>\n"); return; }
    char path[PATH_MAX_LEN];
    build_path("/", a, 0, path, sizeof path);
    const struct ramdisk_file *f = ramdisk_lookup(path);
    if (!f) { kprintf("cat: %s: no such file\n", path); return; }
    for (uint32_t i = 0; i < f->size; i++)
        console_putc((char)f->data[i]);
}

static void cmd_run(const char *a) {
    if (!*a) { kprintf("usage: run <program>\n"); return; }

    char path[PATH_MAX_LEN];
    build_path("/bin/", a, 1, path, sizeof path);

    const struct ramdisk_file *f = ramdisk_lookup(path);
    if (!f) { kprintf("run: %s: not found\n", path); return; }

    int code = 0;
    int rc = process_run(f->data, f->size, &code);
    if (rc != 0) {
        kprintf("run: %s: rejected by loader (code %d)\n", path, rc);
        return;
    }
    kprintf("[ef] %s exited with code %d\n", path, code);
}

static void cmd_panic(const char *a) {
    (void)a;
    kpanic("user requested test panic");
}

static void cmd_reboot(const char *a) {
    (void)a;
    kprintf("rebooting...\n");
    cpu_cli();
    while (inb(0x64) & 0x02)
        ;
    outb(0x64, 0xFE);
    for (;;) cpu_hlt();
}

static void dispatch(char *line) {
    char *args = line;
    while (*args && *args != ' ')
        args++;
    if (*args) {
        *args++ = '\0';
        while (*args == ' ')
            args++;
    }

    if (!*line)
        return;

    for (size_t i = 0; i < NUM_COMMANDS; i++) {
        if (strcmp(line, commands[i].name) == 0) {
            commands[i].fn(args);
            return;
        }
    }
    kprintf("unknown command: %s (try 'help')\n", line);
}

void shell_run(void) {
    static char line[LINE_MAX];

    kprintf("\nType 'help' for a list of commands.\n");
    for (;;) {
        console_set_color(VGA_COLOR(COLOR_LIGHT_GREEN, COLOR_BLACK));
        kprintf("meaty");
        console_set_color(VGA_COLOR(COLOR_LIGHT_GREY, COLOR_BLACK));
        kprintf("> ");
        readline(line, sizeof line);
        dispatch(line);
    }
}
