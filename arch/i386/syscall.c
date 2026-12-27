#include "devfs.h"
#include "syscall.h"
#include "ef.h"
#include "task.h"
#include "vfs.h"

static int32_t sys_write(task_t *t, uint32_t fd, uint32_t buf_va, uint32_t len) {
    if (!vmm_validate_user_buf(t->pd_phys, buf_va, len, false))
        return -1;
    const char *buf = (const char *)buf_va;

    if (fd == 1u || fd == 2u) {
        for (uint32_t i = 0; i < len; i++)
            console_putc(buf[i]);
        return (int32_t)len;
    }

    if (fd < 3u || fd >= MAX_FDS || !t->fds[fd].used)
        return -1;
    fd_entry_t *fe = &t->fds[fd];
    if ((fe->flags & 3) == O_RDONLY)
        return -1;
    if (fe->flags & O_APPEND)
        fe->offset = fe->node->size;

    int written = vfs_write(fe->node, fe->offset, buf, len);
    if (written > 0) fe->offset += (uint32_t)written;
    return written;
}

static int32_t sys_read(task_t *t, uint32_t fd, uint32_t buf_va, uint32_t len) {
    if (!vmm_validate_user_buf(t->pd_phys, buf_va, len, true))
        return -1;
    if (len == 0) return 0;
    char *buf = (char *)buf_va;

    if (fd == 0u) {
        if (len == 1u) {
            buf[0] = (char)keyboard_getc();
            return 1;
        }
        uint32_t idx = 0;
        while (idx < len) {
            char c = (char)keyboard_getc();
            if (c == '\r' || c == '\n') {
                console_putc('\n');
                buf[idx++] = '\n';
                break;
            } else if (c == '\b') {
                if (idx > 0) {
                    idx--;
                    console_puts("\b \b");
                }
            } else if (c >= ' ' && c <= '~') {
                buf[idx++] = c;
                console_putc(c);
            }
        }
        return (int32_t)idx;
    }

    if (fd < 3u || fd >= MAX_FDS || !t->fds[fd].used)
        return -1;
    fd_entry_t *fe = &t->fds[fd];
    int rd = vfs_read(fe->node, fe->offset, buf, len);
    if (rd > 0) fe->offset += (uint32_t)rd;
    return rd;
}

static int32_t sys_open(task_t *t, uint32_t path_va, int flags) {
    if (!vmm_validate_user_str(t->pd_phys, path_va, VFS_PATH_MAX))
        return -1;
    const char *path = (const char *)path_va;
    vfs_node_t *n = vfs_open(t->cwd, path, flags);
    if (!n)
        return -1;

    for (int fd = 3; fd < MAX_FDS; fd++) {
        if (!t->fds[fd].used) {
            t->fds[fd].used = true;
            t->fds[fd].node = n;
            t->fds[fd].offset = (flags & O_APPEND) ? n->size : 0;
            t->fds[fd].flags = flags;
            return fd;
        }
    }
    return -1;
}

static int32_t sys_close(task_t *t, uint32_t fd) {
    if (fd < 3u || fd >= MAX_FDS || !t->fds[fd].used)
        return -1;
    k_memset(&t->fds[fd], 0, sizeof(t->fds[fd]));
    return 0;
}

static uint32_t sys_brk(task_t *t, uint32_t new_brk) {
    if (new_brk == 0)
        return t->brk_curr;
    if (new_brk < t->brk_start || new_brk >= USER_STACK_TOP - USER_STACK_PAGES * PAGE_SIZE)
        return t->brk_curr;

    uint32_t cur_end = PAGE_UP(t->brk_curr);
    uint32_t req_end = PAGE_UP(new_brk);

    if (req_end > cur_end) {
        for (uint32_t va = cur_end; va < req_end; va += PAGE_SIZE) {
            uint32_t pa = pmm_alloc_zero_frame();
            if (!pa) return t->brk_curr;
            if (!vmm_map_page(t->pd_phys, va, pa, PTE_PRESENT | PTE_WRITE | PTE_USER)) {
                pmm_free_frame(pa);
                return t->brk_curr;
            }
        }
    } else if (req_end < cur_end) {
        for (uint32_t va = req_end; va < cur_end; va += PAGE_SIZE) {
            vmm_unmap_page(t->pd_phys, va, true);
        }
    }
    t->brk_curr = new_brk;
    return t->brk_curr;
}

static int32_t sys_sbrk(task_t *t, int32_t delta) {
    uint32_t old = t->brk_curr;
    if (delta == 0) return (int32_t)old;
    if (delta < 0 && (uint32_t)(-delta) > old - t->brk_start)
        return -1;
    uint32_t target = (uint32_t)((int32_t)old + delta);
    if (sys_brk(t, target) != target)
        return -1;
    return (int32_t)old;
}

struct linux_iovec {
    uint32_t iov_base;
    uint32_t iov_len;
};

struct linux_user_desc {
    uint32_t entry_number;
    uint32_t base_addr;
    uint32_t limit;
    uint32_t flags;
};

struct linux_timespec {
    int32_t tv_sec;
    int32_t tv_nsec;
};

static void linux_syscall_handler(task_t *t, struct regs *r) {
    uint32_t num = r->eax;
    uint32_t a1  = r->ebx;
    uint32_t a2  = r->ecx;
    uint32_t a3  = r->edx;

    switch (num) {
    case 1:   /* exit */
    case 252: /* exit_group */
        task_exit((int)a1);
        break;
    case 2:   /* fork */
    case 120: /* clone (fork-like) */
        r->eax = (uint32_t)task_fork(r);
        break;
    case 3:   /* read */
        r->eax = (uint32_t)sys_read(t, a1, a2, a3);
        break;
    case 4:   /* write */
        r->eax = (uint32_t)sys_write(t, a1, a2, a3);
        break;
    case 5:   /* open */
        {
            int fd = sys_open(t, a1, (int)a2);
            r->eax = (fd < 0) ? (uint32_t)-2 : (uint32_t)fd; /* -ENOENT */
        }
        break;
    case 6:   /* close */
        r->eax = (uint32_t)sys_close(t, a1);
        break;
    case 19:  /* lseek */
        if (a1 < 3u || a1 >= MAX_FDS || !t->fds[a1].used) {
            r->eax = (uint32_t)-9; /* -EBADF */
            break;
        }
        {
            fd_entry_t *fe = &t->fds[a1];
            int32_t off = (int32_t)a2;
            uint32_t whence = a3;
            int64_t next = (whence == 0) ? off :
                           (whence == 1) ? (int64_t)fe->offset + off :
                           (whence == 2) ? (int64_t)fe->node->size + off : -1;
            if (next < 0) { r->eax = (uint32_t)-22; break; } /* -EINVAL */
            fe->offset = (uint32_t)next;
            r->eax = fe->offset;
        }
        break;
    case 20:  /* getpid */
        r->eax = (uint32_t)t->pid;
        break;
    case 24:  /* getuid */
    case 47:  /* getgid */
    case 49:  /* geteuid */
    case 50:  /* getegid */
    case 199: /* getuid32 */
    case 200: /* getgid32 */
    case 201: /* geteuid32 */
    case 202: /* getegid32 */
        r->eax = 0;
        break;
    case 64:  /* getppid */
        r->eax = (uint32_t)t->ppid;
        break;
    case 65:  /* getpgrp */
    case 66:  /* setsid */
    case 132: /* getpgid */
        r->eax = (uint32_t)t->pid;
        break;
    case 57:  /* setpgid */
    case 60:  /* umask */
        r->eax = 0;
        break;
    case 7:   /* waitpid */
    case 114: /* wait4 */
        if (a2 != 0 && !vmm_validate_user_buf(t->pd_phys, a2, sizeof(int), true)) {
            r->eax = (uint32_t)-14; /* -EFAULT */
            break;
        }
        {
            int status = 0;
            int rpid = task_waitpid((int)a1, &status);
            if (rpid > 0 && a2 != 0)
                *(int *)a2 = (status & 0xFF) << 8;
            r->eax = (uint32_t)rpid;
        }
        break;
    case 10:  /* unlink */
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX)) {
            r->eax = (uint32_t)-14;
            break;
        }
        r->eax = (uint32_t)vfs_unlink(t->cwd, (const char *)a1);
        break;
    case 12:  /* chdir */
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX)) {
            r->eax = (uint32_t)-14;
            break;
        }
        {
            vfs_node_t *d = vfs_resolve(t->cwd, (const char *)a1);
            if (!d || d->type != VFS_DIR) { r->eax = (uint32_t)-2; break; } /* -ENOENT */
            t->cwd = d;
            r->eax = 0;
        }
        break;
    case 33:  /* access */
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX)) {
            r->eax = (uint32_t)-14;
            break;
        }
        r->eax = vfs_resolve(t->cwd, (const char *)a1) ? 0u : (uint32_t)-2;
        break;
    case 39:  /* mkdir */
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX)) {
            r->eax = (uint32_t)-14;
            break;
        }
        r->eax = vfs_mkdir(t->cwd, (const char *)a1) ? 0u : (uint32_t)-1;
        break;
    case 41:  /* dup */
        if (a1 >= MAX_FDS || (a1 >= 3u && !t->fds[a1].used)) {
            r->eax = (uint32_t)-9; /* -EBADF */
            break;
        }
        {
            int nfd = -1;
            for (int i = 3; i < MAX_FDS; i++) {
                if (!t->fds[i].used) { nfd = i; break; }
            }
            if (nfd < 0) { r->eax = (uint32_t)-24; break; } /* -EMFILE */
            if (a1 >= 3u)
                t->fds[nfd] = t->fds[a1];
            else
                t->fds[nfd].used = true;
            r->eax = (uint32_t)nfd;
        }
        break;
    case 63:  /* dup2 */
        if (a2 >= MAX_FDS) { r->eax = (uint32_t)-9; break; }
        if (a1 == a2) { r->eax = a2; break; }
        if (a1 >= 3u && a1 < MAX_FDS && t->fds[a1].used) {
            t->fds[a2] = t->fds[a1];
            r->eax = a2;
        } else if (a1 < 3u) {
            t->fds[a2].used = true;
            t->fds[a2].node = NULL;
            r->eax = a2;
        } else {
            r->eax = (uint32_t)-9; /* -EBADF */
        }
        break;
    case 55:  /* fcntl */
    case 221: /* fcntl64 */
        if (a2 == 1 /* F_GETFD */ || a2 == 2 /* F_SETFD */ || a2 == 4 /* F_SETFL */)
            r->eax = 0;
        else if (a2 == 3 /* F_GETFL */)
            r->eax = (a1 >= 3u && a1 < MAX_FDS && t->fds[a1].used) ? (uint32_t)t->fds[a1].flags : 0u;
        else
            r->eax = 0;
        break;
    case 174: /* rt_sigaction */
    case 175: /* rt_sigprocmask */
        r->eax = 0;
        break;
    case 183: /* getcwd */
        if (a2 < 2u || !vmm_validate_user_buf(t->pd_phys, a1, a2, true)) {
            r->eax = (uint32_t)-14;
            break;
        }
        vfs_get_path(t->cwd, (char *)a1, a2);
        r->eax = (uint32_t)k_strlen((const char *)a1) + 1u;
        break;
    case 45:  /* brk */
        r->eax = sys_brk(t, a1);
        break;
    case 11: { /* execve */
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX)) {
            r->eax = (uint32_t)-14;
            break;
        }
        char path_copy[VFS_PATH_MAX];
        k_strncpy(path_copy, (const char *)a1, VFS_PATH_MAX - 1u);
        path_copy[VFS_PATH_MAX - 1u] = '\0';

        char *kargv[16];
        char arg_bufs[16][64];
        int argc = 0;
        if (a2 != 0) {
            const uint32_t *uargv = (const uint32_t *)a2;
            while (argc < 16) {
                if (!vmm_validate_user_buf(t->pd_phys, (uint32_t)(uargv + argc), 4, false))
                    break;
                uint32_t sp = uargv[argc];
                if (sp == 0) break;
                if (!vmm_validate_user_str(t->pd_phys, sp, 64))
                    break;
                k_strncpy(arg_bufs[argc], (const char *)sp, 63);
                arg_bufs[argc][63] = '\0';
                kargv[argc] = arg_bufs[argc];
                argc++;
            }
        }
        int er = task_execve(r, path_copy, argc, kargv);
        if (er < 0)
            r->eax = (uint32_t)er;
        break;
    }
    case 54: { /* ioctl */
        if (a1 <= 2u && (a2 == 0x5401u || a2 == 0x5402u || a2 == 0x5403u || a2 == 0x5404u ||
                         a2 == 0x540Fu || a2 == 0x5410u || a2 == 0x5413u)) {
            if (a2 == 0x540Fu && vmm_validate_user_buf(t->pd_phys, a3, 4, true)) /* TIOCGPGRP */
                *(int32_t *)a3 = t->pid;
            else if (a2 == 0x5413u && vmm_validate_user_buf(t->pd_phys, a3, 8, true)) { /* TIOCGWINSZ */
                uint16_t *ws = (uint16_t *)a3;
                ws[0] = 25; ws[1] = 80; ws[2] = 0; ws[3] = 0;
            }
            r->eax = 0;
            break;
        }
        if (a1 >= 3u && a1 < MAX_FDS && t->fds[a1].used && t->fds[a1].node &&
            devfs_has_ops(t->fds[a1].node)) {
            if (a2 == ANION_FBIOGET_INFO) {
                if (!a3 || !vmm_validate_user_buf(t->pd_phys, a3, sizeof(anion_fb_info_t), true)) {
                    r->eax = (uint32_t)-14; /* -EFAULT */
                    break;
                }
            }
            int rc = devfs_ioctl(t->fds[a1].node, a2, (void *)(uintptr_t)a3);
            r->eax = (rc < 0) ? (uint32_t)-22 : (uint32_t)rc;
            break;
        }
        r->eax = (uint32_t)-25; /* -ENOTTY */
        break;
    }
    case 91:  /* munmap */
        r->eax = 0;
        break;
    case 122: /* uname */
        if (!vmm_validate_user_buf(t->pd_phys, a1, 65 * 5, true)) {
            r->eax = (uint32_t)-14; /* -EFAULT */
            break;
        }
        k_memset((void *)a1, 0, 65 * 5);
        k_strncpy((char *)a1 + 65 * 0, "Linux", 64);
        k_strncpy((char *)a1 + 65 * 1, "anion", 64);
        k_strncpy((char *)a1 + 65 * 2, "5.15.0-anion", 64);
        k_strncpy((char *)a1 + 65 * 3, "#1", 64);
        k_strncpy((char *)a1 + 65 * 4, "i686", 64);
        r->eax = 0;
        break;
    case 146: { /* writev */
        uint32_t fd = a1, iov_va = a2, iovcnt = a3;
        if (iovcnt > 1024u || !vmm_validate_user_buf(t->pd_phys, iov_va, iovcnt * sizeof(struct linux_iovec), false)) {
            r->eax = (uint32_t)-22;
            break;
        }
        const struct linux_iovec *iov = (const struct linux_iovec *)iov_va;
        int32_t total = 0;
        for (uint32_t i = 0; i < iovcnt; i++) {
            if (iov[i].iov_len == 0) continue;
            int32_t w = sys_write(t, fd, iov[i].iov_base, iov[i].iov_len);
            if (w < 0) { total = w; break; }
            total += w;
        }
        r->eax = (uint32_t)total;
        break;
    }
    case 192: { /* mmap2 (anonymous only for now) */
        uint32_t len = PAGE_UP(a2);
        if (len == 0) { r->eax = (uint32_t)-22; break; }
        uint32_t old = t->brk_curr;
        uint32_t target = old + len;
        if (sys_brk(t, target) != target) {
            r->eax = (uint32_t)-12; /* -ENOMEM */
            break;
        }
        r->eax = old;
        break;
    }
    case 243: { /* set_thread_area */
        if (!vmm_validate_user_buf(t->pd_phys, a1, sizeof(struct linux_user_desc), true)) {
            r->eax = (uint32_t)-14;
            break;
        }
        struct linux_user_desc *ud = (struct linux_user_desc *)a1;
        uint32_t limit = ud->limit ? ud->limit : 0xFFFFFu;
        gdt_set_tls(ud->base_addr, limit);
        t->tls_base = ud->base_addr;
        ud->entry_number = 6; /* GDT slot 6 -> selector 0x33 (GDT_USER_TLS) */
        r->gs = GDT_USER_TLS;
        r->eax = 0;
        break;
    }
    case 258: /* set_tid_address */
        r->eax = (uint32_t)t->pid;
        break;
    case 265: /* clock_gettime */
        if (!vmm_validate_user_buf(t->pd_phys, a2, sizeof(struct linux_timespec), true)) {
            r->eax = (uint32_t)-14;
            break;
        }
        {
            uint32_t ticks = timer_ticks();
            struct linux_timespec *ts = (struct linux_timespec *)a2;
            ts->tv_sec = (int32_t)(ticks / 100u);
            ts->tv_nsec = (int32_t)((ticks % 100u) * 10000000u);
            r->eax = 0;
        }
        break;
    case 220: { /* getdents64 */
        if (a1 < 3u || a1 >= MAX_FDS || !t->fds[a1].used || !t->fds[a1].node ||
            t->fds[a1].node->type != VFS_DIR) {
            r->eax = (uint32_t)-20; /* -ENOTDIR */
            break;
        }
        if (!vmm_validate_user_buf(t->pd_phys, a2, a3, true)) {
            r->eax = (uint32_t)-14;
            break;
        }
        fd_entry_t *fe = &t->fds[a1];
        uint8_t *out = (uint8_t *)a2;
        uint32_t pos = 0;
        struct vfs_dirent de;
        while (vfs_readdir(fe->node, fe->offset, &de)) {
            size_t nlen = k_strlen(de.name) + 1u;
            uint16_t reclen = (uint16_t)((19u + nlen + 7u) & ~7u);
            if (pos + reclen > a3) break;
            k_memset(out + pos, 0, reclen);
            *(uint64_t *)(out + pos + 0) = (uint64_t)(fe->offset + 1u); /* d_ino */
            *(int64_t *)(out + pos + 8) = (int64_t)(fe->offset + 1u);   /* d_off */
            *(uint16_t *)(out + pos + 16) = reclen;                     /* d_reclen */
            out[pos + 18] = (de.type == VFS_DIR) ? 4u : 8u;             /* DT_DIR : DT_REG */
            k_memcpy(out + pos + 19, de.name, nlen);
            pos += reclen;
            fe->offset++;
        }
        r->eax = pos;
        break;
    }
    case 295: /* openat */
        {
            int fd = sys_open(t, a2, (int)a3);
            r->eax = (fd < 0) ? (uint32_t)-2 : (uint32_t)fd; /* -ENOENT */
        }
        break;
    case 195: /* stat64 */
    case 196: /* lstat64 */
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX) ||
            !vmm_validate_user_buf(t->pd_phys, a2, 96, true)) {
            r->eax = (uint32_t)-14; /* -EFAULT */
            break;
        }
        {
            vfs_node_t *n = vfs_resolve(t->cwd, (const char *)a1);
            if (!n) { r->eax = (uint32_t)-2; break; } /* -ENOENT */
            k_memset((void *)a2, 0, 96);
            uint32_t mode = (n->type == VFS_DIR) ? 0040755u : 0100755u;
            *(uint32_t *)(a2 + 16) = mode;          /* st_mode */
            *(uint32_t *)(a2 + 20) = 1u;            /* st_nlink */
            *(uint64_t *)(a2 + 44) = n->size;       /* st_size */
            *(uint32_t *)(a2 + 52) = 4096u;         /* st_blksize */
            *(uint64_t *)(a2 + 88) = (uint32_t)n;   /* st_ino */
            r->eax = 0;
        }
        break;
    case 197: /* fstat64 */
        if (!vmm_validate_user_buf(t->pd_phys, a2, 96, true)) {
            r->eax = (uint32_t)-14;
            break;
        }
        k_memset((void *)a2, 0, 96);
        if (a1 < 3u) {
            *(uint32_t *)(a2 + 16) = 0020666u; /* S_IFCHR */
            *(uint32_t *)(a2 + 20) = 1u;
            *(uint32_t *)(a2 + 52) = 4096u;
            r->eax = 0;
        } else if (a1 < MAX_FDS && t->fds[a1].used && t->fds[a1].node) {
            vfs_node_t *n = t->fds[a1].node;
            *(uint32_t *)(a2 + 16) = (n->type == VFS_DIR) ? 0040755u : 0100755u;
            *(uint32_t *)(a2 + 20) = 1u;
            *(uint64_t *)(a2 + 44) = n->size;
            *(uint32_t *)(a2 + 52) = 4096u;
            *(uint64_t *)(a2 + 88) = (uint32_t)n;
            r->eax = 0;
        } else {
            r->eax = (uint32_t)-9; /* -EBADF */
        }
        break;
    case SYS_DLOPEN: /* 16: Anion .efl dynamic library loader */
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX)) {
            r->eax = (uint32_t)-1;
            break;
        }
        r->eax = (uint32_t)ef_load_library(t, (const char *)a1);
        break;
    case SYS_DLSYM: /* 17: Anion .efl symbol lookup */
        if (!vmm_validate_user_str(t->pd_phys, a2, 128)) {
            r->eax = 0;
            break;
        }
        r->eax = ef_lookup_symbol(t, (int)a1, (const char *)a2);
        break;
    case SYS_DLCLOSE: /* 18: Anion .efl unload */
        r->eax = (uint32_t)ef_unload_library(t, (int)a1);
        break;
    default:
        r->eax = (uint32_t)-38; /* -ENOSYS */
        break;
    }
}

static void syscall_handler(struct regs *r) {
    cpu_sti();
    task_t *t = task_current();
    if (t->is_elf32) {
        linux_syscall_handler(t, r);
        return;
    }
    uint32_t num = r->eax;
    uint32_t a1  = r->ebx;
    uint32_t a2  = r->ecx;
    uint32_t a3  = r->edx;

    switch (num) {
    case SYS_EXIT:
        task_exit((int)a1);
        break;
    case SYS_WRITE:
        r->eax = (uint32_t)sys_write(t, a1, a2, a3);
        break;
    case SYS_READ:
        r->eax = (uint32_t)sys_read(t, a1, a2, a3);
        break;
    case SYS_OPEN:
        r->eax = (uint32_t)sys_open(t, a1, (int)a2);
        break;
    case SYS_CLOSE:
        r->eax = (uint32_t)sys_close(t, a1);
        break;
    case SYS_STAT: {
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX) ||
            !vmm_validate_user_buf(t->pd_phys, a2, sizeof(struct vfs_stat), true)) {
            r->eax = (uint32_t)-1;
            break;
        }
        vfs_node_t *n = vfs_resolve(t->cwd, (const char *)a1);
        if (!n) { r->eax = (uint32_t)-1; break; }
        struct vfs_stat *st = (struct vfs_stat *)a2;
        st->type = n->type;
        st->size = n->size;
        r->eax = 0;
        break;
    }
    case SYS_READDIR: {
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX) ||
            !vmm_validate_user_buf(t->pd_phys, a3, sizeof(struct vfs_dirent), true)) {
            r->eax = (uint32_t)-1;
            break;
        }
        vfs_node_t *d = vfs_resolve(t->cwd, (const char *)a1);
        if (!d || d->type != VFS_DIR) { r->eax = (uint32_t)-1; break; }
        r->eax = vfs_readdir(d, a2, (struct vfs_dirent *)a3) ? 1u : 0u;
        break;
    }
    case SYS_BRK:
        r->eax = sys_brk(t, a1);
        break;
    case SYS_SBRK:
        r->eax = (uint32_t)sys_sbrk(t, (int32_t)a1);
        break;
    case SYS_GETPID:
        r->eax = (uint32_t)t->pid;
        break;
    case SYS_SLEEP:
        task_sleep_ms(a1);
        r->eax = 0;
        break;
    case SYS_TICKS:
        r->eax = timer_ticks();
        break;
    case SYS_YIELD:
        task_yield();
        r->eax = 0;
        break;
    case SYS_SPAWN: {
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX)) {
            r->eax = (uint32_t)-1;
            break;
        }
        int argc = (int)a2;
        if (argc < 0 || argc > 16) { r->eax = (uint32_t)-1; break; }
        char *kargv[16];
        char arg_bufs[16][64];
        if (argc > 0) {
            if (!vmm_validate_user_buf(t->pd_phys, a3, (size_t)argc * sizeof(uint32_t), false)) {
                r->eax = (uint32_t)-1;
                break;
            }
            const uint32_t *uargv = (const uint32_t *)a3;
            bool ok = true;
            for (int i = 0; i < argc; i++) {
                if (!vmm_validate_user_str(t->pd_phys, uargv[i], 64)) { ok = false; break; }
                k_strncpy(arg_bufs[i], (const char *)uargv[i], 63);
                arg_bufs[i][63] = '\0';
                kargv[i] = arg_bufs[i];
            }
            if (!ok) { r->eax = (uint32_t)-1; break; }
        }
        char path_copy[VFS_PATH_MAX];
        k_strncpy(path_copy, (const char *)a1, VFS_PATH_MAX - 1u);
        path_copy[VFS_PATH_MAX - 1u] = '\0';
        r->eax = (uint32_t)task_spawn_ef(path_copy, argc, kargv, false, NULL);
        break;
    }
    case SYS_WAIT: {
        int status = 0;
        if (a2 != 0 && !vmm_validate_user_buf(t->pd_phys, a2, sizeof(int), true)) {
            r->eax = (uint32_t)-1;
            break;
        }
        int rpid = task_waitpid((int)a1, &status);
        if (rpid > 0 && a2 != 0)
            *(int *)a2 = status;
        r->eax = (uint32_t)rpid;
        break;
    }
    case SYS_DLOPEN:
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX)) {
            r->eax = (uint32_t)-1;
            break;
        }
        r->eax = (uint32_t)ef_load_library(t, (const char *)a1);
        break;
    case SYS_DLSYM:
        if (!vmm_validate_user_str(t->pd_phys, a2, 128)) {
            r->eax = 0;
            break;
        }
        r->eax = ef_lookup_symbol(t, (int)a1, (const char *)a2);
        break;
    case SYS_DLCLOSE:
        r->eax = (uint32_t)ef_unload_library(t, (int)a1);
        break;
    case SYS_PS: {
        int max_n = (int)a2;
        if (max_n <= 0 || max_n > MAX_TASKS ||
            !vmm_validate_user_buf(t->pd_phys, a1, (size_t)max_n * sizeof(struct task_info_user), true)) {
            r->eax = (uint32_t)-1;
            break;
        }
        r->eax = (uint32_t)task_get_ps((struct task_info_user *)a1, max_n);
        break;
    }
    case SYS_MKDIR:
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX)) {
            r->eax = (uint32_t)-1;
            break;
        }
        r->eax = vfs_mkdir(t->cwd, (const char *)a1) ? 0u : (uint32_t)-1;
        break;
    case SYS_UNLINK:
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX)) {
            r->eax = (uint32_t)-1;
            break;
        }
        r->eax = (uint32_t)vfs_unlink(t->cwd, (const char *)a1);
        break;
    case SYS_CHDIR: {
        if (!vmm_validate_user_str(t->pd_phys, a1, VFS_PATH_MAX)) {
            r->eax = (uint32_t)-1;
            break;
        }
        vfs_node_t *d = vfs_resolve(t->cwd, (const char *)a1);
        if (!d || d->type != VFS_DIR) { r->eax = (uint32_t)-1; break; }
        t->cwd = d;
        r->eax = 0;
        break;
    }
    case SYS_GETCWD:
        if (a2 < 2u || !vmm_validate_user_buf(t->pd_phys, a1, a2, true)) {
            r->eax = (uint32_t)-1;
            break;
        }
        vfs_get_path(t->cwd, (char *)a1, a2);
        r->eax = 0;
        break;
    case SYS_KILL:
        r->eax = (uint32_t)task_kill((int)a1);
        break;
    default:
        r->eax = (uint32_t)-1;
        break;
    }
}

void syscall_init(void) {
    isr_register_handler(0x80, syscall_handler);
}
