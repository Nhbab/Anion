# bash 5.2.37 linked against musl 1.2.5 (i386, static)

Result: a 32-bit static ELF that runs on a Linux host. It does NOT run on Meaty yet.

## Build steps

1. Build musl for i386 (static only; the shared lib needs 32-bit libgcc):
       cd musl-1.2.5
       ./configure --prefix=/tmp/musl-out --target=i386 CC="gcc -m32" CFLAGS="-O2 -fno-stack-protector"
       make -j8 AR=ar RANLIB=ranlib lib/libc.a
       make install-headers prefix=/tmp/musl-out
       cp lib/libc.a lib/crt1.o lib/crti.o lib/crtn.o /tmp/musl-out/lib/

2. Needs `gcc-13-multilib` and `libc6-dev-i386` for 32-bit libgcc.

3. Configure bash. Helper tools (mkbuiltins, mksyntax, man2html) must be built for the
   host, so they are excluded from the musl link:
       CC_FOR_BUILD=gcc LDFLAGS_FOR_BUILD= CFLAGS_FOR_BUILD= \
       CC="gcc -m32 -static -nostdinc -isystem /tmp/musl-out/include \
            -isystem musl/arch/i386 -isystem musl/include -isystem <gcc include>" \
       LDFLAGS="-static -nostdlib -L/tmp/musl-out/lib /tmp/musl-out/lib/crt1.o /tmp/musl-out/lib/crti.o" \
       LIBS="-lc /usr/lib/gcc/x86_64-linux-gnu/13/32/libgcc.a /tmp/musl-out/lib/crtn.o" \
       ./configure --without-bash-malloc --disable-nls --disable-readline --host=i386-linux-musl

4. Build. Generated host tools were copied from a native build (`configure` + `make`) to avoid
   relinking them against musl.

## Verified

    $ ./bash --version
    GNU bash, version 5.2.37(1)-release (i386-pc-linux-musl)
    $ ./bash -c 'echo hi; x=$((6*7)); echo $x; ls /etc | wc -l'

## What blocks running on Meaty

- The kernel does not implement the Linux i386 syscall ABI (musl uses Linux numbers, e.g. fork=2, execve=11).
- Missing: fork/clone, execve, wait4, pipe, dup2, openat, getdents64, newfstatat, brk/mmap, rt_sigaction, rt_sigprocmask, ioctl(TCGETS).
- The binary is 3.1 MB. Our user window is one 4 MiB page, and the loader only reads EF+ef_ files.
