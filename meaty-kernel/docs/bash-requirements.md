# bash 5.2.37 — measured syscall requirements

Source: bash-5.2.37 (patch level 37, from the uploaded tarball).
Method: built natively on x86_64 Linux (glibc), then traced with `strace -f -c`.

## What was measured

| Trace | Distinct syscalls | Notes |
|-------|-------------------|-------|
| Builtins only (`bash-builtins-trace.sh`) | 40 | bash's own needs, no external commands |
| Session incl. children (`bash-session-trace.sh`) | 48 | adds `ls`, `cat`, `tr`, `wc` and their glibc startup |

Raw data: `.bash-trace-builtins-summary.txt`, `.bash-trace-session.txt`.

## Syscalls bash itself needs (from the builtins trace)

**Process and exec:** `execve`, `clone`, `wait4`, `kill`, `getpid`, `getppid`, `getpgrp`
**File descriptors:** `openat`, `close`, `read`, `write`, `pread64`, `lseek`, `dup2`, `fcntl`, `ioctl`, `pselect6`
**Files and paths:** `newfstatat`, `fstat`, `access`, `chdir`
**Signals:** `rt_sigaction`, `rt_sigprocmask`, `rt_sigreturn`
**Memory:** `brk`, `mmap`, `munmap`, `mprotect`
**Identity:** `getuid`, `geteuid`, `getgid`, `getegid`, `uname`
**Limits and random:** `prlimit64`, `getrandom`

`clone`, `wait4`, `pipe2`, `getdents64` and `statfs` appear only once children are created. Bash needs them for any pipeline or external command.

## Glibc-only noise (a custom libc does not need these)

`arch_prctl`, `set_tid_address`, `set_robust_list`, `rseq`, and the `socket`/`connect` pair. The last is glibc's NSS lookup for `getpwuid`, which talks to nscd.

## Minimum set for the next milestone

About 37 syscalls: the 40 builtins-trace calls, minus the 6 glibc-only ones (`arch_prctl`, `set_tid_address`, `set_robust_list`, `rseq`, `socket`, `connect`), plus `clone`, `wait4`, and `pipe2` for children.

## Not verified yet

- This is a glibc build. A build against our own libc will differ.
- The trace covers the scripts in `docs/*.sh` only. Other features (job control with `tcsetpgrp`, `select` on `/dev/tty`, `setpgid`) need their own traces.
- `--without-bash-malloc --disable-nls` was used; defaults may add `sbrk`/`getdents64`.
