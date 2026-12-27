#include "kernel.h"
#include "ef.h"
#include "task.h"
#include "vfs.h"

#define MAX_CMD_LEN 256
#define MAX_ARGS    16

static uint32_t k_atou(const char *s) {
    uint32_t v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
    }
    return v;
}

static void cmd_help(int argc, char **argv) {
    (void)argc; (void)argv;
    console_puts("Built-in commands:\n");
    console_puts("  help, clear, ver, uname, echo, ticks, uptime, mem, sleep <ms>\n");
    console_puts("  ls [path], cd [path], pwd, cat <file>, mkdir <dir>, rm <file>\n");
    console_puts("  touch <file>, write <file> <text...>, efinfo <file>\n");
    console_puts("  run <prog.ef> [args...] [&], ps, kill <pid>, wait <pid>\n");
    console_puts("  panic, reboot, halt\n");

    vfs_node_t *bin = vfs_resolve(vfs_root(), "/bin");
    if (bin && bin->type == VFS_DIR) {
        console_puts("Installed .ef programs (/bin):\n  ");
        struct vfs_dirent de;
        bool any = false;
        for (uint32_t i = 0; vfs_readdir(bin, i, &de); i++) {
            if (de.type == VFS_FILE) {
                kprintf("%s  ", de.name);
                any = true;
            }
        }
        if (!any) console_puts("(none)");
        console_putc('\n');
    }
}

static void cmd_clear(int argc, char **argv) {
    (void)argc; (void)argv;
    console_clear();
}

static void cmd_ver(int argc, char **argv) {
    (void)argc; (void)argv;
    kprintf("%s OS %s (i386, Ring 3, 4K Paging, EF+ef_ .ef/.efl)\n",
            KERNEL_NAME, KERNEL_VERSION);
}

static void cmd_echo(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        console_puts(argv[i]);
        if (i + 1 < argc) console_putc(' ');
    }
    console_putc('\n');
}

static void cmd_ticks(int argc, char **argv) {
    (void)argc; (void)argv;
    kprintf("Ticks: %u\n", timer_ticks());
}

static void cmd_uptime(int argc, char **argv) {
    (void)argc; (void)argv;
    uint32_t sec = timer_ticks() / 100u;
    kprintf("Uptime: %u s (%u ticks)\n", sec, timer_ticks());
}

static void cmd_mem(int argc, char **argv) {
    (void)argc; (void)argv;
    mem_report();
}

static void cmd_sleep(int argc, char **argv) {
    if (argc < 2) {
        console_puts("Usage: sleep <ms>\n");
        return;
    }
    task_sleep_ms(k_atou(argv[1]));
}

static void cmd_ls(int argc, char **argv) {
    const char *path = (argc >= 2) ? argv[1] : ".";
    vfs_node_t *dir = vfs_resolve(task_current()->cwd, path);
    if (!dir) {
        kprintf("ls: cannot access '%s'\n", path);
        return;
    }
    if (dir->type == VFS_FILE) {
        kprintf("FILE  %8u  %s\n", dir->size, dir->name);
        return;
    }
    struct vfs_dirent de;
    for (uint32_t i = 0; vfs_readdir(dir, i, &de); i++) {
        kprintf("%s  %8u  %s\n",
                de.type == VFS_DIR ? "DIR " : "FILE",
                de.size, de.name);
    }
}

static void cmd_cd(int argc, char **argv) {
    const char *path = (argc >= 2) ? argv[1] : "/";
    vfs_node_t *dir = vfs_resolve(task_current()->cwd, path);
    if (!dir || dir->type != VFS_DIR) {
        kprintf("cd: '%s': not a directory\n", path);
        return;
    }
    task_current()->cwd = dir;
}

static void cmd_pwd(int argc, char **argv) {
    (void)argc; (void)argv;
    char buf[VFS_PATH_MAX];
    vfs_get_path(task_current()->cwd, buf, sizeof(buf));
    kprintf("%s\n", buf);
}

static void cmd_cat(int argc, char **argv) {
    if (argc < 2) {
        console_puts("Usage: cat <file>\n");
        return;
    }
    vfs_node_t *n = vfs_resolve(task_current()->cwd, argv[1]);
    if (!n || n->type != VFS_FILE) {
        kprintf("cat: '%s': no such file\n", argv[1]);
        return;
    }
    for (uint32_t i = 0; i < n->size; i++)
        console_putc((char)n->data[i]);
    if (n->size > 0 && n->data[n->size - 1u] != '\n')
        console_putc('\n');
}

static void cmd_mkdir(int argc, char **argv) {
    if (argc < 2) {
        console_puts("Usage: mkdir <dir>\n");
        return;
    }
    if (!vfs_mkdir(task_current()->cwd, argv[1]))
        kprintf("mkdir: cannot create '%s'\n", argv[1]);
}

static void cmd_rm(int argc, char **argv) {
    if (argc < 2) {
        console_puts("Usage: rm <path>\n");
        return;
    }
    if (vfs_unlink(task_current()->cwd, argv[1]) != 0)
        kprintf("rm: cannot remove '%s'\n", argv[1]);
}

static void cmd_touch(int argc, char **argv) {
    if (argc < 2) {
        console_puts("Usage: touch <file>\n");
        return;
    }
    if (!vfs_open(task_current()->cwd, argv[1], O_CREAT | O_WRONLY))
        kprintf("touch: cannot create '%s'\n", argv[1]);
}

static void cmd_write(int argc, char **argv) {
    if (argc < 3) {
        console_puts("Usage: write <file> <text...>\n");
        return;
    }
    vfs_node_t *n = vfs_open(task_current()->cwd, argv[1], O_CREAT | O_WRONLY | O_TRUNC);
    if (!n || n->type != VFS_FILE) {
        kprintf("write: cannot open '%s'\n", argv[1]);
        return;
    }
    uint32_t off = 0;
    for (int i = 2; i < argc; i++) {
        int w = vfs_write(n, off, argv[i], k_strlen(argv[i]));
        if (w > 0) off += (uint32_t)w;
        if (i + 1 < argc) {
            vfs_write(n, off, " ", 1);
            off++;
        }
    }
    vfs_write(n, off, "\n", 1);
}

static void cmd_efinfo(int argc, char **argv) {
    if (argc < 2) {
        console_puts("Usage: efinfo <file.ef|file.efl>\n");
        return;
    }
    vfs_node_t *n = vfs_resolve(task_current()->cwd, argv[1]);
    if (!n || n->type != VFS_FILE) {
        kprintf("efinfo: '%s': no such file\n", argv[1]);
        return;
    }
    ef_inspect(n->data, n->size);
}

static void run_program(int argc, char **argv) {
    if (argc < 1) return;
    bool bg = false;
    if (argc > 1 && k_strcmp(argv[argc - 1], "&") == 0) {
        bg = true;
        argc--;
    }
    int status = 0;
    int pid = task_spawn_ef(argv[0], argc, argv, !bg, &status);
    if (pid > 0 && bg) {
        kprintf("[bg] started pid %d (%s)\n", pid, argv[0]);
    }
}

static void cmd_run(int argc, char **argv) {
    if (argc < 2) {
        console_puts("Usage: run <prog.ef> [args...] [&]\n");
        return;
    }
    run_program(argc - 1, argv + 1);
}

static void cmd_ps(int argc, char **argv) {
    (void)argc; (void)argv;
    task_print_ps();
}

static void cmd_kill(int argc, char **argv) {
    if (argc < 2) {
        console_puts("Usage: kill <pid>\n");
        return;
    }
    int pid = (int)k_atou(argv[1]);
    if (task_kill(pid) != 0)
        kprintf("kill: failed for pid %d\n", pid);
}

static void cmd_wait(int argc, char **argv) {
    int pid = (argc >= 2) ? (int)k_atou(argv[1]) : -1;
    int status = 0;
    int rpid = task_waitpid(pid, &status);
    if (rpid < 0)
        kprintf("wait: no matching child\n");
    else
        kprintf("wait: pid %d exited with status %d\n", rpid, status);
}

static void cmd_panic(int argc, char **argv) {
    (void)argc; (void)argv;
    kpanic("Manual panic triggered from shell");
}

static void cmd_reboot(int argc, char **argv) {
    (void)argc; (void)argv;
    console_puts("Rebooting...\n");
    cpu_cli();
    while (inb(0x64) & 0x02);
    outb(0x64, 0xFE);
    for (;;) cpu_hlt();
}

static void cmd_halt(int argc, char **argv) {
    (void)argc; (void)argv;
    console_puts("System halted.\n");
    cpu_cli();
    for (;;) cpu_hlt();
}

typedef struct {
    const char *name;
    void (*fn)(int argc, char **argv);
} shell_cmd_t;

static const shell_cmd_t cmd_table[] = {
    { "help",   cmd_help   },
    { "clear",  cmd_clear  },
    { "ver",    cmd_ver    },
    { "uname",  cmd_ver    },
    { "echo",   cmd_echo   },
    { "ticks",  cmd_ticks  },
    { "uptime", cmd_uptime },
    { "mem",    cmd_mem    },
    { "sleep",  cmd_sleep  },
    { "ls",     cmd_ls     },
    { "cd",     cmd_cd     },
    { "pwd",    cmd_pwd    },
    { "cat",    cmd_cat    },
    { "mkdir",  cmd_mkdir  },
    { "rm",     cmd_rm     },
    { "touch",  cmd_touch  },
    { "write",  cmd_write  },
    { "efinfo", cmd_efinfo },
    { "run",    cmd_run    },
    { "ps",     cmd_ps     },
    { "kill",   cmd_kill   },
    { "wait",   cmd_wait   },
    { "panic",  cmd_panic  },
    { "reboot", cmd_reboot },
    { "halt",   cmd_halt   },
};

#define NUM_CMDS (sizeof(cmd_table) / sizeof(cmd_table[0]))

static int parse_line(char *line, char **argv) {
    int argc = 0;
    char *p = line;
    while (*p && argc < MAX_ARGS) {
        while (*p == ' ' || *p == '\t') *p++ = '\0';
        if (!*p) break;
        if (*p == '"') {
            p++;
            argv[argc++] = p;
            while (*p && *p != '"') p++;
            if (*p == '"') *p++ = '\0';
        } else {
            argv[argc++] = p;
            while (*p && *p != ' ' && *p != '\t') p++;
        }
    }
    return argc;
}

static void read_line(char *buf, size_t max_len) {
    size_t idx = 0;
    for (;;) {
        char c = (char)keyboard_getc();
        if (c == '\n' || c == '\r') {
            console_putc('\n');
            buf[idx] = '\0';
            return;
        } else if (c == '\b') {
            if (idx > 0) {
                idx--;
                console_puts("\b \b");
            }
        } else if (c >= ' ' && c <= '~' && idx < max_len - 1u) {
            buf[idx++] = c;
            console_putc(c);
        }
    }
}

static void reap_zombies_nonblock(void) {
    struct task_info_user list[MAX_TASKS];
    int n = task_get_ps(list, MAX_TASKS);
    for (int i = 0; i < n; i++) {
        if (list[i].ppid == 1 && list[i].state == TASK_ZOMBIE) {
            int st = 0;
            int pid = task_waitpid(list[i].pid, &st);
            if (pid > 0)
                kprintf("[bg] pid %d (%s) exited (%d)\n", pid, list[i].name, st);
        }
    }
}

void shell_run(void) {
    char line[MAX_CMD_LEN];
    char *argv[MAX_ARGS];
    char cwd_buf[VFS_PATH_MAX];

    vfs_node_t *motd = vfs_resolve(vfs_root(), "/etc/motd");
    if (motd && motd->type == VFS_FILE && motd->size > 0) {
        console_putc('\n');
        for (uint32_t i = 0; i < motd->size; i++)
            console_putc((char)motd->data[i]);
    }
    console_puts("Type 'help' for commands and installed .ef programs.\n");

    for (;;) {
        reap_zombies_nonblock();
        vfs_get_path(task_current()->cwd, cwd_buf, sizeof(cwd_buf));
        console_set_color(VGA_COLOR(COLOR_LIGHT_CYAN, COLOR_BLACK));
        kprintf("anion:%s", cwd_buf);
        console_set_color(VGA_COLOR(COLOR_WHITE, COLOR_BLACK));
        console_puts("$ ");
        console_set_color(VGA_COLOR(COLOR_LIGHT_GREY, COLOR_BLACK));

        read_line(line, MAX_CMD_LEN);
        if (k_strlen(line) == 0) continue;

        int argc = parse_line(line, argv);
        if (argc == 0) continue;

        bool found = false;
        for (size_t i = 0; i < NUM_CMDS; i++) {
            if (k_strcmp(argv[0], cmd_table[i].name) == 0) {
                cmd_table[i].fn(argc, argv);
                found = true;
                break;
            }
        }
        if (!found) {
            run_program(argc, argv);
        }
    }
}
