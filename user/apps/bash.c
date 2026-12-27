/* GNU-style Bourne-Again Shell (bash.ef) ported to Anion OS + libc */
#include "efos.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "ctype.h"
#include "unistd.h"

#define BASH_LINE_MAX 512
#define BASH_ARGS_MAX 32
#define BASH_VARS_MAX 64

typedef struct {
    char *name;
    char *val;
    int   exported;
} bash_var_t;

static bash_var_t vars[BASH_VARS_MAX];
static int last_status = 0;
static int bash_running = 1;

static void var_set(const char *name, const char *val, int exported) {
    if (!name || !*name || !val) return;
    if (exported) setenv(name, val, 1);
    for (int i = 0; i < BASH_VARS_MAX; i++) {
        if (vars[i].name && strcmp(vars[i].name, name) == 0) {
            free(vars[i].val);
            vars[i].val = strdup(val);
            if (exported) vars[i].exported = 1;
            return;
        }
    }
    for (int i = 0; i < BASH_VARS_MAX; i++) {
        if (!vars[i].name) {
            vars[i].name = strdup(name);
            vars[i].val = strdup(val);
            vars[i].exported = exported;
            return;
        }
    }
}

static const char *var_get(const char *name) {
    if (!name || !*name) return "";
    for (int i = 0; i < BASH_VARS_MAX; i++) {
        if (vars[i].name && strcmp(vars[i].name, name) == 0)
            return vars[i].val ? vars[i].val : "";
    }
    const char *e = getenv(name);
    return e ? e : "";
}

static void var_unset(const char *name) {
    if (!name) return;
    unsetenv(name);
    for (int i = 0; i < BASH_VARS_MAX; i++) {
        if (vars[i].name && strcmp(vars[i].name, name) == 0) {
            free(vars[i].name);
            free(vars[i].val);
            vars[i].name = NULL;
            vars[i].val = NULL;
            vars[i].exported = 0;
            return;
        }
    }
}

static void expand_line(const char *in, char *out, size_t max_out) {
    size_t pos = 0;
    int in_sq = 0;

    while (*in && pos + 1u < max_out) {
        if (*in == '\'' && !in_sq) {
            in_sq = 1;
            out[pos++] = *in++;
        } else if (*in == '\'' && in_sq) {
            in_sq = 0;
            out[pos++] = *in++;
        } else if (*in == '$' && !in_sq) {
            in++;
            if (*in == '?') {
                char tmp[16];
                snprintf(tmp, sizeof(tmp), "%d", last_status);
                for (size_t i = 0; tmp[i] && pos + 1u < max_out; i++)
                    out[pos++] = tmp[i];
                in++;
            } else if (*in == '$') {
                char tmp[16];
                snprintf(tmp, sizeof(tmp), "%d", getpid());
                for (size_t i = 0; tmp[i] && pos + 1u < max_out; i++)
                    out[pos++] = tmp[i];
                in++;
            } else {
                char name[64];
                size_t nlen = 0;
                int braced = 0;
                if (*in == '{') { braced = 1; in++; }
                while (*in && (isalnum((unsigned char)*in) || *in == '_')) {
                    if (nlen + 1u < sizeof(name)) name[nlen++] = *in;
                    in++;
                }
                if (braced && *in == '}') in++;
                name[nlen] = '\0';
                if (nlen > 0) {
                    const char *v = var_get(name);
                    while (*v && pos + 1u < max_out) out[pos++] = *v++;
                } else {
                    out[pos++] = '$';
                }
            }
        } else {
            out[pos++] = *in++;
        }
    }
    out[pos] = '\0';
}

static int parse_tokens(char *line, char **argv, int max_args,
                        char **redir_out, int *redir_append, int *bg) {
    int argc = 0;
    char *p = line;
    *redir_out = NULL;
    *redir_append = 0;
    *bg = 0;

    while (*p && argc < max_args) {
        while (*p && isspace((unsigned char)*p)) *p++ = '\0';
        if (!*p || *p == '#') break;

        if (*p == '>') {
            *p++ = '\0';
            if (*p == '>') { *redir_append = 1; *p++ = '\0'; }
            while (*p && isspace((unsigned char)*p)) *p++ = '\0';
            if (*p) {
                *redir_out = p;
                while (*p && !isspace((unsigned char)*p)) p++;
                if (*p) *p++ = '\0';
            }
            continue;
        }

        if (*p == '"' || *p == '\'') {
            char q = *p++;
            argv[argc++] = p;
            while (*p && *p != q) p++;
            if (*p == q) *p++ = '\0';
        } else {
            argv[argc++] = p;
            while (*p && !isspace((unsigned char)*p) && *p != '>') p++;
            if (*p == '>') continue;
            if (*p) *p++ = '\0';
        }
    }

    if (argc > 0 && strcmp(argv[argc - 1], "&") == 0) {
        *bg = 1;
        argc--;
    }
    return argc;
}

static int run_script(const char *path);

static int exec_command(const char *raw_line) {
    char expanded[BASH_LINE_MAX];
    expand_line(raw_line, expanded, sizeof(expanded));

    char *argv[BASH_ARGS_MAX];
    char *redir_file = NULL;
    int redir_append = 0;
    int bg = 0;
    int argc = parse_tokens(expanded, argv, BASH_ARGS_MAX, &redir_file, &redir_append, &bg);
    if (argc == 0) return 0;

    /* Handle VAR=VALUE assignment */
    if (argc == 1 && strchr(argv[0], '=') && argv[0][0] != '=') {
        char *eq = strchr(argv[0], '=');
        *eq = '\0';
        var_set(argv[0], eq + 1, 0);
        return 0;
    }

    FILE *out_fp = stdout;
    if (redir_file) {
        out_fp = fopen(redir_file, redir_append ? "a" : "w");
        if (!out_fp) {
            fprintf(stderr, "bash: %s: cannot open for writing\n", redir_file);
            return 1;
        }
    }

    const char *cmd = argv[0];
    int status = 0;

    if (strcmp(cmd, "exit") == 0) {
        bash_running = 0;
        status = (argc >= 2) ? atoi(argv[1]) : last_status;
    } else if (strcmp(cmd, "true") == 0) {
        status = 0;
    } else if (strcmp(cmd, "false") == 0) {
        status = 1;
    } else if (strcmp(cmd, "echo") == 0) {
        for (int i = 1; i < argc; i++) {
            fprintf(out_fp, "%s%s", argv[i], (i + 1 < argc) ? " " : "");
        }
        fprintf(out_fp, "\n");
    } else if (strcmp(cmd, "pwd") == 0) {
        char cwd[256];
        getcwd(cwd, sizeof(cwd));
        fprintf(out_fp, "%s\n", cwd);
    } else if (strcmp(cmd, "cd") == 0) {
        const char *target = (argc >= 2) ? argv[1] : var_get("HOME");
        if (!*target) target = "/";
        if (chdir(target) != 0) {
            fprintf(stderr, "bash: cd: %s: no such directory\n", target);
            status = 1;
        } else {
            char cwd[256];
            getcwd(cwd, sizeof(cwd));
            var_set("PWD", cwd, 1);
        }
    } else if (strcmp(cmd, "export") == 0) {
        if (argc < 2) {
            for (int i = 0; i < BASH_VARS_MAX; i++) {
                if (vars[i].name && vars[i].exported)
                    fprintf(out_fp, "export %s=%s\n", vars[i].name, vars[i].val);
            }
        } else {
            for (int i = 1; i < argc; i++) {
                char *eq = strchr(argv[i], '=');
                if (eq) {
                    *eq = '\0';
                    var_set(argv[i], eq + 1, 1);
                } else {
                    var_set(argv[i], var_get(argv[i]), 1);
                }
            }
        }
    } else if (strcmp(cmd, "unset") == 0) {
        for (int i = 1; i < argc; i++) var_unset(argv[i]);
    } else if (strcmp(cmd, "env") == 0) {
        for (int i = 0; i < BASH_VARS_MAX; i++) {
            if (vars[i].name && vars[i].exported)
                fprintf(out_fp, "%s=%s\n", vars[i].name, vars[i].val);
        }
    } else if (strcmp(cmd, "ls") == 0) {
        const char *path = (argc >= 2) ? argv[1] : ".";
        struct ef_dirent de;
        for (uint32_t i = 0; readdir(path, i, &de) > 0; i++) {
            fprintf(out_fp, "%s  %8u  %s\n",
                    de.type == VFS_DIR ? "DIR " : "FILE", de.size, de.name);
        }
    } else if (strcmp(cmd, "cat") == 0) {
        if (argc < 2) {
            fprintf(stderr, "usage: cat <file>\n");
            status = 1;
        } else {
            FILE *fp = fopen(argv[1], "r");
            if (!fp) {
                fprintf(stderr, "cat: %s: no such file\n", argv[1]);
                status = 1;
            } else {
                char buf[128];
                size_t n;
                while ((n = fread(buf, 1, sizeof(buf), fp)) > 0)
                    fwrite(buf, 1, n, out_fp);
                fclose(fp);
            }
        }
    } else if (strcmp(cmd, "mkdir") == 0) {
        if (argc < 2 || _syscall1(SYS_MKDIR, (uint32_t)argv[1]) != 0) {
            fprintf(stderr, "mkdir: failed\n");
            status = 1;
        }
    } else if (strcmp(cmd, "rm") == 0) {
        if (argc < 2 || unlink(argv[1]) != 0) {
            fprintf(stderr, "rm: failed\n");
            status = 1;
        }
    } else if (strcmp(cmd, "touch") == 0) {
        if (argc >= 2) {
            FILE *fp = fopen(argv[1], "a");
            if (fp) fclose(fp);
            else status = 1;
        }
    } else if (strcmp(cmd, "ps") == 0) {
        struct ef_task_info list[16];
        int n = ps(list, 16);
        fprintf(out_fp, "  PID  PPID  NAME\n");
        for (int i = 0; i < n; i++)
            fprintf(out_fp, "  %3d  %4d  %s\n", list[i].pid, list[i].ppid, list[i].name);
    } else if (strcmp(cmd, "kill") == 0) {
        if (argc < 2 || kill(atoi(argv[1])) != 0) status = 1;
    } else if (strcmp(cmd, "sleep") == 0) {
        if (argc >= 2) sleep((unsigned int)atoi(argv[1]));
    } else if (strcmp(cmd, "source") == 0 || strcmp(cmd, ".") == 0) {
        if (argc < 2) status = 1;
        else status = run_script(argv[1]);
    } else if (strcmp(cmd, "help") == 0) {
        fprintf(out_fp, "Anion Bash (bash.ef) - Ring 3 Bourne-Again Shell\n");
        fprintf(out_fp, "Builtins: cd pwd echo export unset env ls cat mkdir rm touch ps kill sleep source exit\n");
        fprintf(out_fp, "Features: $VAR $? $$ expansion, > / >> redirection, & background, .ef execution\n");
    } else {
        int pid = spawn(cmd, argc, argv);
        if (pid < 0) {
            fprintf(stderr, "bash: %s: command not found\n", cmd);
            status = 127;
        } else if (bg) {
            fprintf(out_fp, "[1] %d\n", pid);
            status = 0;
        } else {
            waitpid(pid, &status);
        }
    }

    if (out_fp != stdout) fclose(out_fp);
    last_status = status;
    return status;
}

static int run_script(const char *path) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        fprintf(stderr, "bash: %s: no such file\n", path);
        return 1;
    }
    char line[BASH_LINE_MAX];
    int st = 0;
    while (bash_running && fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (len > 0) st = exec_command(line);
    }
    fclose(fp);
    return st;
}

int main(int argc, char **argv) {
    char cwd[256];
    getcwd(cwd, sizeof(cwd));
    var_set("PATH", "/bin", 1);
    var_set("HOME", "/home", 1);
    var_set("SHELL", "/bin/bash.ef", 1);
    var_set("PWD", cwd, 1);

    if (argc >= 3 && strcmp(argv[1], "-c") == 0) {
        return exec_command(argv[2]);
    }
    if (argc >= 2) {
        return run_script(argv[1]);
    }

    printf("Anion GNU-style Bash (bash.ef, Ring 3) - type 'help' or 'exit'\n");
    char line[BASH_LINE_MAX];
    while (bash_running) {
        getcwd(cwd, sizeof(cwd));
        printf("bash-anion:%s$ ", cwd);
        if (!fgets(line, sizeof(line), stdin))
            break;
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (len > 0)
            exec_command(line);
    }
    return last_status;
}
