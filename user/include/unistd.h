#ifndef _UNISTD_H
#define _UNISTD_H

#include <stddef.h>
#include <stdint.h>

int   read(int fd, void *buf, size_t len);
int   write(int fd, const void *buf, size_t len);
int   open(const char *path, int flags);
int   close(int fd);
int   chdir(const char *path);
int   getcwd(char *buf, size_t size);
int   unlink(const char *path);
int   getpid(void);
unsigned int sleep(unsigned int seconds);
int   usleep(uint32_t usec);
int   isatty(int fd);

#endif
