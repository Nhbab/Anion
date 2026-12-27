#ifndef _STDLIB_H
#define _STDLIB_H

#include <stddef.h>

void *malloc(size_t size);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);
void  free(void *ptr);

int           atoi(const char *s);
long          atol(const char *s);
long          strtol(const char *nptr, char **endptr, int base);
unsigned long strtoul(const char *nptr, char **endptr, int base);

char *getenv(const char *name);
int   setenv(const char *name, const char *value, int overwrite);
int   unsetenv(const char *name);

__attribute__((noreturn)) void exit(int status);
__attribute__((noreturn)) void abort(void);

static inline int abs(int x) { return x < 0 ? -x : x; }

#endif
