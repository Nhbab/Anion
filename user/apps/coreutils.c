#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <unistd.h>

static const char *base(const char *p) {
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static int cmd_echo(int argc, char **argv) {
    int newline = 1;
    int i = 1;
    if (i < argc && strcmp(argv[i], "-n") == 0) {
        newline = 0;
        i++;
    }
    for (; i < argc; i++) {
        if (i > (newline ? 1 : 2))
            putchar(' ');
        fputs(argv[i], stdout);
    }
    if (newline)
        putchar('\n');
    return 0;
}

static int cmd_pwd(int argc, char **argv) {
    char buf[PATH_MAX];
    if (!getcwd(buf, sizeof(buf))) {
        perror("pwd");
        return 1;
    }
    puts(buf);
    return 0;
}

static int cmd_uname(int argc, char **argv) {
    struct utsname u;
    int all = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-a") == 0)
            all = 1;
    }
    if (uname(&u) != 0) {
        perror("uname");
        return 1;
    }
    if (all) {
        printf("%s %s %s %s %s\n", u.sysname, u.nodename, u.release, u.version, u.machine);
    } else {
        printf("%s\n", u.sysname);
    }
    return 0;
}

static int cat_fd(int fd, const char *name) {
    char buf[4096];
    for (;;) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            perror(name);
            return 1;
        }
        if (n == 0)
            break;
        size_t off = 0;
        while (off < (size_t)n) {
            ssize_t w = write(STDOUT_FILENO, buf + off, (size_t)n - off);
            if (w < 0) {
                if (errno == EINTR)
                    continue;
                perror("stdout");
                return 1;
            }
            off += (size_t)w;
        }
    }
    return 0;
}

static int cmd_cat(int argc, char **argv) {
    int rc = 0;
    if (argc == 1)
        return cat_fd(STDIN_FILENO, "stdin");
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-") == 0) {
            rc |= cat_fd(STDIN_FILENO, "stdin");
            continue;
        }
        int fd = open(argv[i], O_RDONLY);
        if (fd < 0) {
            perror(argv[i]);
            rc = 1;
            continue;
        }
        rc |= cat_fd(fd, argv[i]);
        close(fd);
    }
    return rc;
}

static int list_dir(const char *path, int show_all) {
    DIR *d = opendir(path);
    if (!d) {
        perror(path);
        return 1;
    }
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (!show_all && ent->d_name[0] == '.')
            continue;
        puts(ent->d_name);
    }
    closedir(d);
    return 0;
}

static int cmd_ls(int argc, char **argv) {
    int show_all = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        }
        for (const char *f = argv[i] + 1; *f; f++) {
            if (*f == 'a')
                show_all = 1;
        }
        i++;
    }
    if (i == argc)
        return list_dir(".", show_all);
    int rc = 0;
    int multi = (argc - i) > 1;
    for (; i < argc; i++) {
        if (multi)
            printf("%s:\n", argv[i]);
        struct stat st;
        if (lstat(argv[i], &st) != 0) {
            perror(argv[i]);
            rc = 1;
            continue;
        }
        if (S_ISDIR(st.st_mode))
            rc |= list_dir(argv[i], show_all);
        else
            puts(argv[i]);
    }
    return rc;
}

static int cmd_mkdir(int argc, char **argv) {
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        if (mkdir(argv[i], 0755) != 0) {
            perror(argv[i]);
            rc = 1;
        }
    }
    return rc;
}

static int cmd_touch(int argc, char **argv) {
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        int fd = open(argv[i], O_WRONLY | O_CREAT, 0644);
        if (fd < 0) {
            perror(argv[i]);
            rc = 1;
            continue;
        }
        close(fd);
    }
    return rc;
}

static int cmd_rm(int argc, char **argv) {
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "-rf") == 0)
            continue;
        if (unlink(argv[i]) != 0) {
            if (rmdir(argv[i]) != 0) {
                perror(argv[i]);
                rc = 1;
            }
        }
    }
    return rc;
}

static int cmd_cp(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: cp SRC DST\n");
        return 1;
    }
    const char *src = argv[argc - 2];
    const char *dst = argv[argc - 1];
    int in_fd = open(src, O_RDONLY);
    if (in_fd < 0) {
        perror(src);
        return 1;
    }
    int out_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out_fd < 0) {
        perror(dst);
        close(in_fd);
        return 1;
    }
    char buf[4096];
    int rc = 0;
    for (;;) {
        ssize_t n = read(in_fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            perror(src);
            rc = 1;
            break;
        }
        if (n == 0)
            break;
        size_t off = 0;
        while (off < (size_t)n) {
            ssize_t w = write(out_fd, buf + off, (size_t)n - off);
            if (w < 0) {
                if (errno == EINTR)
                    continue;
                perror(dst);
                rc = 1;
                break;
            }
            off += (size_t)w;
        }
        if (rc)
            break;
    }
    close(in_fd);
    close(out_fd);
    return rc;
}

static int cmd_mv(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: mv SRC DST\n");
        return 1;
    }
    if (rename(argv[argc - 2], argv[argc - 1]) != 0) {
        perror("mv");
        return 1;
    }
    return 0;
}

static int cmd_ln(int argc, char **argv) {
    int symbolic = 0;
    int force = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        }
        for (const char *f = argv[i] + 1; *f; f++) {
            if (*f == 's')
                symbolic = 1;
            else if (*f == 'f')
                force = 1;
        }
        i++;
    }
    if (argc - i < 2) {
        fprintf(stderr, "usage: ln [-sf] TARGET LINK_NAME\n");
        return 1;
    }
    const char *target = argv[i];
    const char *linkpath = argv[i + 1];
    if (force)
        unlink(linkpath);
    int rc = symbolic ? symlink(target, linkpath) : link(target, linkpath);
    if (rc != 0) {
        perror("ln");
        return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *name = (argc > 0 && argv[0]) ? base(argv[0]) : "coreutils";
    int arg_off = 0;
    if (strcmp(name, "coreutils") == 0 || strcmp(name, "coreutils.ef") == 0) {
        if (argc < 2) {
            fprintf(stderr, "usage: coreutils APPLET [ARGS...]\n");
            return 1;
        }
        name = argv[1];
        arg_off = 1;
    }

    int sub_argc = argc - arg_off;
    char **sub_argv = argv + arg_off;

    if (strcmp(name, "echo") == 0)   return cmd_echo(sub_argc, sub_argv);
    if (strcmp(name, "pwd") == 0)    return cmd_pwd(sub_argc, sub_argv);
    if (strcmp(name, "uname") == 0)  return cmd_uname(sub_argc, sub_argv);
    if (strcmp(name, "cat") == 0)    return cmd_cat(sub_argc, sub_argv);
    if (strcmp(name, "ls") == 0)     return cmd_ls(sub_argc, sub_argv);
    if (strcmp(name, "mkdir") == 0)  return cmd_mkdir(sub_argc, sub_argv);
    if (strcmp(name, "touch") == 0)  return cmd_touch(sub_argc, sub_argv);
    if (strcmp(name, "rm") == 0)     return cmd_rm(sub_argc, sub_argv);
    if (strcmp(name, "cp") == 0)     return cmd_cp(sub_argc, sub_argv);
    if (strcmp(name, "mv") == 0)     return cmd_mv(sub_argc, sub_argv);
    if (strcmp(name, "ln") == 0)     return cmd_ln(sub_argc, sub_argv);

    fprintf(stderr, "coreutils: unknown applet '%s'\n", name);
    return 127;
}
