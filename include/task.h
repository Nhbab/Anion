#ifndef ANION_TASK_H
#define ANION_TASK_H

#include "kernel.h"
#include "vfs.h"

#define MAX_TASKS      32
#define MAX_FDS        16
#define MAX_LIBS       8
#define TASK_KSTACK_SZ 8192u

typedef enum {
    TASK_UNUSED = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_SLEEPING,
    TASK_WAITING,
    TASK_ZOMBIE
} task_state_t;

typedef struct {
    bool        used;
    vfs_node_t *node;
    uint32_t    offset;
    int         flags;
} fd_entry_t;

typedef struct {
    bool     used;
    int      refcount;
    char     path[VFS_PATH_MAX];
    uint32_t base_vaddr;
    uint32_t mem_size;
    uint8_t *dynsym;
    uint32_t dynsym_size;
    char    *dynstr;
    uint32_t dynstr_size;
} ef_lib_t;

typedef struct task {
    int          pid;
    int          ppid;
    char         name[32];
    task_state_t state;
    bool         is_user;
    bool         is_elf32;
    int          exit_code;
    int          wait_pid;      /* PID we are waiting on (-1 = any) */
    uint32_t     wake_tick;

    uint32_t     pd_phys;
    uint32_t     esp;           /* saved kernel ESP during context switch */
    uint8_t     *kstack;
    uint32_t     kstack_top;

    uint32_t     brk_start;
    uint32_t     brk_curr;
    uint32_t     next_lib_va;
    uint32_t     tls_base;

    vfs_node_t  *cwd;
    fd_entry_t   fds[MAX_FDS];
    ef_lib_t     libs[MAX_LIBS];
} task_t;

struct task_info_user {
    int      pid;
    int      ppid;
    uint32_t state;
    char     name[32];
};

void    task_init(void);
task_t *task_current(void);
int     task_spawn_ef(const char *path, int argc, char **argv, bool wait_child, int *out_status);
int     task_fork(struct regs *r);
int     task_execve(struct regs *r, const char *path, int argc, char **argv);
__attribute__((noreturn)) void task_exit(int code);
int     task_waitpid(int pid, int *status);
int     task_kill(int pid);
void    task_fault_kill(uint32_t int_no, const char *name, uint32_t eip, uint32_t fault_addr);
void    task_sleep_ms(uint32_t ms);
void    task_yield(void);
void    task_on_timer_tick(void);
void    task_print_ps(void);
int     task_get_ps(struct task_info_user *out, int max_count);

#endif
