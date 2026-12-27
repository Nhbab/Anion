#include "efos.h"

static const char *state_str(uint32_t s) {
    switch (s) {
    case 1: return "READY";
    case 2: return "RUNNING";
    case 3: return "SLEEPING";
    case 4: return "WAITING";
    case 5: return "ZOMBIE";
    default: return "?";
    }
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    char cwd[128];
    getcwd(cwd, sizeof(cwd));
    uint32_t t = ticks();
    printf("=== Anion OS System Info (.ef userspace) ===\n");
    printf("PID     : %d\n", getpid());
    printf("CWD     : %s\n", cwd);
    printf("Uptime  : %u s (%u ticks)\n", t / 100u, t);

    struct ef_task_info list[16];
    int n = ps(list, 16);
    printf("Tasks (%d):\n", n);
    for (int i = 0; i < n; i++) {
        printf("  pid=%2d ppid=%2d %-8s %s\n",
               list[i].pid, list[i].ppid, state_str(list[i].state), list[i].name);
    }
    return 0;
}
