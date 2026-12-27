#include "devfs.h"
#include "task.h"
#include "ef.h"

extern void switch_context(uint32_t *old_esp_ptr, uint32_t new_esp);
extern void usermode_return(void);
bool exec_validate_any(const uint8_t *buf, size_t size);
bool exec_load_any(const uint8_t *buf, size_t size, uint32_t pd_phys, ef_exec_info_t *out);

static task_t  tasks[MAX_TASKS];
static task_t *curr_task;
static int     next_pid = 1;
static uint32_t slice_ticks;

#define TIME_SLICE_TICKS 5u /* 50 ms at 100 Hz */

static void wake_sleepers(void) {
    uint32_t now = timer_ticks();
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_SLEEPING &&
            (int32_t)(now - tasks[i].wake_tick) >= 0) {
            tasks[i].state = TASK_READY;
        }
    }
}

static void wake_waiters(int dead_pid, int ppid) {
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_WAITING && tasks[i].pid == ppid) {
            if (tasks[i].wait_pid == -1 || tasks[i].wait_pid == dead_pid)
                tasks[i].state = TASK_READY;
        }
    }
}

static void reap_task(task_t *t) {
    if (!t || t->state != TASK_ZOMBIE || t == curr_task)
        return;

    for (int i = 0; i < MAX_LIBS; i++) {
        if (t->libs[i].used) {
            if (t->libs[i].dynsym) kfree(t->libs[i].dynsym);
            if (t->libs[i].dynstr) kfree(t->libs[i].dynstr);
            t->libs[i].used = false;
        }
    }
    if (t->pd_phys && t->pd_phys != vmm_kernel_pd())
        vmm_destroy_user_pd(t->pd_phys);
    if (t->kstack)
        kfree(t->kstack);

    k_memset(t, 0, sizeof(*t));
    t->state = TASK_UNUSED;
}

static int find_curr_index(void) {
    for (int i = 0; i < MAX_TASKS; i++) {
        if (&tasks[i] == curr_task) return i;
    }
    return 0;
}

static bool task_schedule_locked(void) {
    wake_sleepers();

    int cur_i = find_curr_index();
    task_t *next = NULL;
    for (int off = 1; off <= MAX_TASKS; off++) {
        int idx = (cur_i + off) % MAX_TASKS;
        if (tasks[idx].state == TASK_READY) {
            next = &tasks[idx];
            break;
        }
    }

    if (!next) {
        return (curr_task->state == TASK_RUNNING);
    }

    if (next == curr_task) {
        curr_task->state = TASK_RUNNING;
        return true;
    }

    task_t *prev = curr_task;
    if (prev->state == TASK_RUNNING)
        prev->state = TASK_READY;

    next->state = TASK_RUNNING;
    curr_task = next;
    slice_ticks = 0;

    tss_set_kernel_stack(next->kstack_top);
    gdt_set_tls(next->tls_base, 0xFFFFFu);
    vmm_switch_pd(next->pd_phys);
    switch_context(&prev->esp, next->esp);
    return true;
}

void task_init(void) {
    k_memset(tasks, 0, sizeof(tasks));
    task_t *t = &tasks[0];
    t->pid = next_pid++;
    t->ppid = 0;
    k_strcpy(t->name, "kernel");
    t->state = TASK_RUNNING;
    t->is_user = false;
    t->pd_phys = vmm_kernel_pd();
    t->cwd = vfs_root();
    curr_task = t;
    slice_ticks = 0;
}

task_t *task_current(void) {
    return curr_task;
}

static vfs_node_t *resolve_program(vfs_node_t *cwd, const char *path) {
    if (!path || !*path) return NULL;
    vfs_node_t *n = vfs_resolve(cwd, path);
    if (n && n->type == VFS_FILE) return n;

    bool has_slash = false;
    for (const char *p = path; *p; p++) {
        if (*p == '/') { has_slash = true; break; }
    }

    char cand[VFS_PATH_MAX];
    if (!has_slash) {
        k_strcpy(cand, "/bin/");
        k_strncpy(cand + 5, path, VFS_PATH_MAX - 6u);
        n = vfs_resolve(vfs_root(), cand);
        if (n && n->type == VFS_FILE) return n;

        size_t len = k_strlen(cand);
        if (len + 3u < VFS_PATH_MAX) {
            k_strcpy(cand + len, ".ef");
            n = vfs_resolve(vfs_root(), cand);
            if (n && n->type == VFS_FILE) return n;
        }
    } else {
        size_t len = k_strlen(path);
        if (len + 3u < VFS_PATH_MAX) {
            k_strcpy(cand, path);
            k_strcpy(cand + len, ".ef");
            n = vfs_resolve(cwd, cand);
            if (n && n->type == VFS_FILE) return n;
        }
    }
    return NULL;
}

static bool setup_user_stack(uint32_t pd_phys, int argc, char **argv, uint32_t *out_sp) {
    uint32_t stack_bottom = USER_STACK_TOP - USER_STACK_PAGES * PAGE_SIZE;
    for (uint32_t va = stack_bottom; va < USER_STACK_TOP; va += PAGE_SIZE) {
        uint32_t pa = pmm_alloc_zero_frame();
        if (!pa) return false;
        if (!vmm_map_page(pd_phys, va, pa, PTE_PRESENT | PTE_WRITE | PTE_USER)) {
            pmm_free_frame(pa);
            return false;
        }
    }

    uint32_t sp = USER_STACK_TOP;
    uint32_t u_ptrs[32];
    if (argc > 31) argc = 31;

    for (int i = argc - 1; i >= 0; i--) {
        const char *s = argv[i] ? argv[i] : "";
        size_t len = k_strlen(s) + 1u;
        sp -= (uint32_t)len;
        if (sp < stack_bottom + 256u) return false;
        if (!vmm_copy_to_user(pd_phys, sp, s, len)) return false;
        u_ptrs[i] = sp;
    }

    sp &= ~0x3u;
    uint32_t zero = 0;
    sp -= 4u;
    vmm_copy_to_user(pd_phys, sp, &zero, 4u); /* argv[argc] = NULL */
    for (int i = argc - 1; i >= 0; i--) {
        sp -= 4u;
        vmm_copy_to_user(pd_phys, sp, &u_ptrs[i], 4u);
    }
    uint32_t argv_va = sp;

    /* Align stack so _efl_start sees [esp+4]=argc, [esp+8]=argv */
    sp -= 4u;
    vmm_copy_to_user(pd_phys, sp, &argv_va, 4u);
    sp -= 4u;
    uint32_t u_argc = (uint32_t)argc;
    vmm_copy_to_user(pd_phys, sp, &u_argc, 4u);
    sp -= 4u;
    vmm_copy_to_user(pd_phys, sp, &zero, 4u); /* dummy return addr */

    *out_sp = sp;
    return true;
}

static bool setup_user_stack_linux(uint32_t pd_phys, int argc, char **argv,
                                   const ef_exec_info_t *info, uint32_t *out_sp) {
    uint32_t stack_bottom = USER_STACK_TOP - USER_STACK_PAGES * PAGE_SIZE;
    for (uint32_t va = stack_bottom; va < USER_STACK_TOP; va += PAGE_SIZE) {
        uint32_t pa = pmm_alloc_zero_frame();
        if (!pa) return false;
        if (!vmm_map_page(pd_phys, va, pa, PTE_PRESENT | PTE_WRITE | PTE_USER)) {
            pmm_free_frame(pa);
            return false;
        }
    }

    uint32_t sp = USER_STACK_TOP;
    uint32_t u_ptrs[32];
    if (argc > 31) argc = 31;

    /* 16 random bytes for AT_RANDOM */
    static const uint8_t rand_bytes[16] = {
        0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0,
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88
    };
    sp -= 16u;
    vmm_copy_to_user(pd_phys, sp, rand_bytes, 16u);
    uint32_t at_random_va = sp;

    /* Default minimal environment */
    static const char *default_env[] = { "PATH=/bin:/usr/bin", "HOME=/home", "TERM=vt100" };
    uint32_t env_ptrs[3];
    for (int i = 2; i >= 0; i--) {
        size_t len = k_strlen(default_env[i]) + 1u;
        sp -= (uint32_t)len;
        if (!vmm_copy_to_user(pd_phys, sp, default_env[i], len)) return false;
        env_ptrs[i] = sp;
    }

    for (int i = argc - 1; i >= 0; i--) {
        const char *s = argv[i] ? argv[i] : "";
        size_t len = k_strlen(s) + 1u;
        sp -= (uint32_t)len;
        if (sp < stack_bottom + 512u) return false;
        if (!vmm_copy_to_user(pd_phys, sp, s, len)) return false;
        u_ptrs[i] = sp;
    }

    sp &= ~0xFu;

    /* Auxiliary vector (pushed in reverse, AT_NULL last) */
    uint32_t auxv[] = {
        3,  info->phdr_vaddr, /* AT_PHDR */
        4,  info->phentsize,  /* AT_PHENT */
        5,  info->phnum,      /* AT_PHNUM */
        6,  PAGE_SIZE,        /* AT_PAGESZ */
        9,  info->entry,      /* AT_ENTRY */
        25, at_random_va,     /* AT_RANDOM */
        0,  0                 /* AT_NULL */
    };
    size_t auxv_n = sizeof(auxv) / sizeof(auxv[0]);
    for (int i = (int)auxv_n - 1; i >= 0; i--) {
        sp -= 4u;
        vmm_copy_to_user(pd_phys, sp, &auxv[i], 4u);
    }

    /* envp[] */
    uint32_t zero = 0;
    sp -= 4u;
    vmm_copy_to_user(pd_phys, sp, &zero, 4u);
    for (int i = 2; i >= 0; i--) {
        sp -= 4u;
        vmm_copy_to_user(pd_phys, sp, &env_ptrs[i], 4u);
    }

    /* argv[] */
    sp -= 4u;
    vmm_copy_to_user(pd_phys, sp, &zero, 4u);
    for (int i = argc - 1; i >= 0; i--) {
        sp -= 4u;
        vmm_copy_to_user(pd_phys, sp, &u_ptrs[i], 4u);
    }

    /* argc */
    uint32_t u_argc = (uint32_t)argc;
    sp -= 4u;
    vmm_copy_to_user(pd_phys, sp, &u_argc, 4u);

    *out_sp = sp;
    return true;
}

int task_fork(struct regs *r) {
    uint32_t flags = cpu_save_flags_cli();
    int slot = -1;
    for (int i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) { slot = i; break; }
    }
    if (slot < 0) {
        for (int i = 1; i < MAX_TASKS; i++) {
            if (tasks[i].state == TASK_ZOMBIE) {
                reap_task(&tasks[i]);
                if (tasks[i].state == TASK_UNUSED) { slot = i; break; }
            }
        }
    }
    if (slot < 0) {
        cpu_restore_flags(flags);
        return -11; /* -EAGAIN */
    }

    task_t *parent = curr_task;
    task_t *child = &tasks[slot];
    k_memset(child, 0, sizeof(*child));
    child->pid = next_pid++;
    child->ppid = parent->pid;
    k_strncpy(child->name, parent->name, sizeof(child->name) - 1u);
    child->is_user = parent->is_user;
    child->is_elf32 = parent->is_elf32;
    child->cwd = parent->cwd ? parent->cwd : vfs_root();
    child->brk_start = parent->brk_start;
    child->brk_curr = parent->brk_curr;
    child->next_lib_va = parent->next_lib_va;
    child->tls_base = parent->tls_base;
    k_memcpy(child->fds, parent->fds, sizeof(child->fds));

    child->pd_phys = vmm_clone_user_pd(parent->pd_phys);
    child->kstack = (uint8_t *)kmalloc(TASK_KSTACK_SZ);
    if (!child->pd_phys || !child->kstack) {
        if (child->pd_phys) vmm_destroy_user_pd(child->pd_phys);
        if (child->kstack) kfree(child->kstack);
        k_memset(child, 0, sizeof(*child));
        cpu_restore_flags(flags);
        return -12; /* -ENOMEM */
    }
    child->kstack_top = (uint32_t)child->kstack + TASK_KSTACK_SZ;

    /* Copy parent's trap frame; child returns 0 from fork(). */
    uint32_t *ksp = (uint32_t *)child->kstack_top;
    *--ksp = r->ss;
    *--ksp = r->useresp;
    *--ksp = r->eflags;
    *--ksp = r->cs;
    *--ksp = r->eip;
    *--ksp = 0; /* err_code */
    *--ksp = 0; /* int_no */
    *--ksp = 0; /* eax = 0 in child */
    *--ksp = r->ecx;
    *--ksp = r->edx;
    *--ksp = r->ebx;
    *--ksp = 0; /* useless_esp */
    *--ksp = r->ebp;
    *--ksp = r->esi;
    *--ksp = r->edi;
    *--ksp = r->ds;
    *--ksp = r->es;
    *--ksp = r->fs;
    *--ksp = r->gs;

    /* switch_context frame */
    *--ksp = (uint32_t)usermode_return;
    *--ksp = 0; *--ksp = 0; *--ksp = 0; *--ksp = 0;
    child->esp = (uint32_t)ksp;

    child->state = TASK_READY;
    int child_pid = child->pid;
    cpu_restore_flags(flags);
    return child_pid;
}

int task_execve(struct regs *r, const char *path, int argc, char **argv) {
    vfs_node_t *node = resolve_program(curr_task->cwd, path);
    if (!node) return -2; /* -ENOENT */
    if (node->type != VFS_FILE || devfs_has_ops(node) || !node->data || node->size == 0)
        return -8; /* -ENOEXEC */
    if (!exec_validate_any(node->data, node->size)) return -8; /* -ENOEXEC */

    uint32_t new_pd = vmm_create_user_pd();
    if (!new_pd) return -12; /* -ENOMEM */

    ef_exec_info_t info;
    uint32_t user_sp = 0;
    if (!exec_load_any(node->data, node->size, new_pd, &info)) {
        vmm_destroy_user_pd(new_pd);
        return -8;
    }
    bool stack_ok = info.is_elf32
        ? setup_user_stack_linux(new_pd, argc, argv, &info, &user_sp)
        : setup_user_stack(new_pd, argc, argv, &user_sp);
    if (!stack_ok) {
        vmm_destroy_user_pd(new_pd);
        return -12;
    }

    uint32_t flags = cpu_save_flags_cli();
    uint32_t old_pd = curr_task->pd_phys;
    curr_task->pd_phys = new_pd;
    curr_task->is_elf32 = info.is_elf32;
    curr_task->tls_base = info.tls_base;
    curr_task->brk_start = info.max_vaddr > USER_HEAP_BASE ? PAGE_UP(info.max_vaddr) : USER_HEAP_BASE;
    curr_task->brk_curr = curr_task->brk_start;
    curr_task->next_lib_va = USER_LIB_BASE;
    k_strncpy(curr_task->name, node->name, sizeof(curr_task->name) - 1u);

    vmm_switch_pd(new_pd);
    vmm_destroy_user_pd(old_pd);

    /* Redirect iret frame to the new executable entry point. */
    r->eip = info.entry;
    r->useresp = user_sp;
    r->eflags = 0x202u;
    r->cs = GDT_USER_CS;
    r->ss = GDT_USER_DS;
    r->ds = GDT_USER_DS;
    r->es = GDT_USER_DS;
    r->fs = GDT_USER_DS;
    r->gs = info.tls_base ? GDT_USER_TLS : GDT_USER_DS;
    r->eax = 0; r->ebx = 0; r->ecx = 0; r->edx = 0;
    r->esi = 0; r->edi = 0; r->ebp = 0;
    cpu_restore_flags(flags);
    return 0;
}

int task_spawn_ef(const char *path, int argc, char **argv, bool wait_child, int *out_status) {
    vfs_node_t *node = resolve_program(curr_task->cwd, path);
    if (!node) {
        kprintf("exec: '%s' not found\n", path ? path : "");
        return -1;
    }
    if (node->type != VFS_FILE || devfs_has_ops(node) || !node->data || node->size == 0) {
        kprintf("exec: '%s' is not a regular executable file\n", node->name);
        return -1;
    }
    if (!exec_validate_any(node->data, node->size)) {
        kprintf("exec: '%s' is not a valid .ef or ELF32 executable\n", node->name);
        return -1;
    }

    uint32_t flags = cpu_save_flags_cli();
    /* Reap any completed zombie children of current task that weren't waited on if slots are tight */
    int slot = -1;
    for (int i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) { slot = i; break; }
    }
    if (slot < 0) {
        for (int i = 1; i < MAX_TASKS; i++) {
            if (tasks[i].state == TASK_ZOMBIE) {
                reap_task(&tasks[i]);
                if (tasks[i].state == TASK_UNUSED) { slot = i; break; }
            }
        }
    }
    if (slot < 0) {
        cpu_restore_flags(flags);
        kprintf("exec: task table full\n");
        return -1;
    }

    task_t *t = &tasks[slot];
    k_memset(t, 0, sizeof(*t));
    t->pid = next_pid++;
    t->ppid = curr_task->pid;
    k_strncpy(t->name, node->name, sizeof(t->name) - 1u);
    t->state = TASK_UNUSED;
    t->is_user = true;
    t->cwd = curr_task->cwd ? curr_task->cwd : vfs_root();
    t->brk_start = USER_HEAP_BASE;
    t->brk_curr = USER_HEAP_BASE;
    t->next_lib_va = USER_LIB_BASE;

    t->pd_phys = vmm_create_user_pd();
    t->kstack = (uint8_t *)kmalloc(TASK_KSTACK_SZ);
    if (!t->pd_phys || !t->kstack) {
        if (t->pd_phys) vmm_destroy_user_pd(t->pd_phys);
        if (t->kstack) kfree(t->kstack);
        k_memset(t, 0, sizeof(*t));
        cpu_restore_flags(flags);
        return -1;
    }
    t->kstack_top = (uint32_t)t->kstack + TASK_KSTACK_SZ;
    cpu_restore_flags(flags);

    ef_exec_info_t info;
    uint32_t user_sp = 0;
    if (!exec_load_any(node->data, node->size, t->pd_phys, &info)) {
        vmm_destroy_user_pd(t->pd_phys);
        kfree(t->kstack);
        k_memset(t, 0, sizeof(*t));
        kprintf("exec: failed to load '%s'\n", node->name);
        return -1;
    }
    bool stack_ok = info.is_elf32
        ? setup_user_stack_linux(t->pd_phys, argc, argv, &info, &user_sp)
        : setup_user_stack(t->pd_phys, argc, argv, &user_sp);
    if (!stack_ok) {
        vmm_destroy_user_pd(t->pd_phys);
        kfree(t->kstack);
        k_memset(t, 0, sizeof(*t));
        kprintf("exec: failed to setup stack for '%s'\n", node->name);
        return -1;
    }

    t->is_elf32 = info.is_elf32;
    t->tls_base = info.tls_base;
    if (info.max_vaddr > USER_HEAP_BASE) {
        t->brk_start = PAGE_UP(info.max_vaddr);
        t->brk_curr  = t->brk_start;
    }

    /* Build initial kernel stack frame for switch_context -> usermode_return -> iret */
    uint32_t *ksp = (uint32_t *)t->kstack_top;
    *--ksp = GDT_USER_DS;                                 /* ss */
    *--ksp = user_sp;                                     /* useresp */
    *--ksp = 0x202u;                                      /* eflags (IF=1) */
    *--ksp = GDT_USER_CS;                                 /* cs */
    *--ksp = info.entry;                                  /* eip */
    *--ksp = 0;                                           /* err_code */
    *--ksp = 0;                                           /* int_no */
    for (int i = 0; i < 8; i++) *--ksp = 0;               /* eax..edi */
    *--ksp = GDT_USER_DS;                                 /* ds */
    *--ksp = GDT_USER_DS;                                 /* es */
    *--ksp = GDT_USER_DS;                                 /* fs */
    *--ksp = info.tls_base ? GDT_USER_TLS : GDT_USER_DS;  /* gs */

    /* switch_context frame */
    *--ksp = (uint32_t)usermode_return;                   /* ret addr */
    *--ksp = 0; *--ksp = 0; *--ksp = 0; *--ksp = 0;       /* ebp, ebx, esi, edi */
    t->esp = (uint32_t)ksp;

    flags = cpu_save_flags_cli();
    t->state = TASK_READY;
    int child_pid = t->pid;
    cpu_restore_flags(flags);

    if (wait_child) {
        return task_waitpid(child_pid, out_status);
    }
    return child_pid;
}

__attribute__((noreturn)) void task_exit(int code) {
    cpu_cli();
    curr_task->exit_code = code;
    curr_task->state = TASK_ZOMBIE;

    /* Reparent any children to PID 1 */
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state != TASK_UNUSED && tasks[i].ppid == curr_task->pid)
            tasks[i].ppid = 1;
    }

    wake_waiters(curr_task->pid, curr_task->ppid);
    for (;;) {
        task_schedule_locked();
        cpu_sti();
        cpu_hlt();
        cpu_cli();
    }
}

int task_waitpid(int pid, int *status) {
    uint32_t flags = cpu_save_flags_cli();
    for (;;) {
        bool found = false;
        for (int i = 0; i < MAX_TASKS; i++) {
            task_t *t = &tasks[i];
            if (t->state == TASK_UNUSED || t->ppid != curr_task->pid)
                continue;
            if (pid != -1 && t->pid != pid)
                continue;
            found = true;
            if (t->state == TASK_ZOMBIE) {
                int rpid = t->pid;
                if (status) *status = t->exit_code;
                reap_task(t);
                cpu_restore_flags(flags);
                return rpid;
            }
        }
        if (!found) {
            cpu_restore_flags(flags);
            return -1;
        }
        curr_task->wait_pid = pid;
        curr_task->state = TASK_WAITING;
        while (!task_schedule_locked()) {
            cpu_sti();
            cpu_hlt();
            cpu_cli();
        }
        curr_task->wait_pid = 0;
    }
}

int task_kill(int pid) {
    if (pid <= 1) return -1;
    uint32_t flags = cpu_save_flags_cli();
    for (int i = 0; i < MAX_TASKS; i++) {
        task_t *t = &tasks[i];
        if (t->state != TASK_UNUSED && t->pid == pid) {
            if (t == curr_task) {
                cpu_restore_flags(flags);
                task_exit(-9);
            }
            t->exit_code = -9;
            t->state = TASK_ZOMBIE;
            wake_waiters(t->pid, t->ppid);
            cpu_restore_flags(flags);
            return 0;
        }
    }
    cpu_restore_flags(flags);
    return -1;
}

void task_fault_kill(uint32_t int_no, const char *name, uint32_t eip, uint32_t fault_addr) {
    console_set_color(VGA_COLOR(COLOR_LIGHT_RED, COLOR_BLACK));
    if (int_no == 14) {
        kprintf("\n[fault] pid %d (%s): %s at eip=0x%08x, cr2=0x%08x\n",
                curr_task->pid, curr_task->name, name, eip, fault_addr);
    } else {
        kprintf("\n[fault] pid %d (%s): %s (#%u) at eip=0x%08x\n",
                curr_task->pid, curr_task->name, name, int_no, eip);
    }
    console_set_color(VGA_COLOR(COLOR_LIGHT_GREY, COLOR_BLACK));
    task_exit(-(int)(128u + int_no));
}

void task_sleep_ms(uint32_t ms) {
    uint32_t ticks = (ms + 9u) / 10u;
    if (ticks == 0) ticks = 1u;
    uint32_t flags = cpu_save_flags_cli();
    curr_task->wake_tick = timer_ticks() + ticks;
    curr_task->state = TASK_SLEEPING;
    while (!task_schedule_locked()) {
        cpu_sti();
        cpu_hlt();
        cpu_cli();
    }
    cpu_restore_flags(flags);
}

void task_yield(void) {
    uint32_t flags = cpu_save_flags_cli();
    task_schedule_locked();
    cpu_restore_flags(flags);
}

void task_on_timer_tick(void) {
    wake_sleepers();
    slice_ticks++;
    if (slice_ticks >= TIME_SLICE_TICKS) {
        task_schedule_locked();
    }
}

static const char *state_name(task_state_t s) {
    switch (s) {
    case TASK_READY:    return "READY";
    case TASK_RUNNING:  return "RUNNING";
    case TASK_SLEEPING: return "SLEEPING";
    case TASK_WAITING:  return "WAITING";
    case TASK_ZOMBIE:   return "ZOMBIE";
    default:            return "UNUSED";
    }
}

void task_print_ps(void) {
    kprintf("  PID  PPID  STATE     TYPE    NAME\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) continue;
        kprintf("  %3d  %4d  %-8s  %-6s  %s\n",
                tasks[i].pid, tasks[i].ppid,
                state_name(tasks[i].state),
                tasks[i].is_user ? "USER" : "KERN",
                tasks[i].name);
    }
}

int task_get_ps(struct task_info_user *out, int max_count) {
    int n = 0;
    for (int i = 0; i < MAX_TASKS && n < max_count; i++) {
        if (tasks[i].state == TASK_UNUSED) continue;
        out[n].pid = tasks[i].pid;
        out[n].ppid = tasks[i].ppid;
        out[n].state = (uint32_t)tasks[i].state;
        k_strncpy(out[n].name, tasks[i].name, sizeof(out[n].name) - 1u);
        out[n].name[sizeof(out[n].name) - 1u] = '\0';
        n++;
    }
    return n;
}
