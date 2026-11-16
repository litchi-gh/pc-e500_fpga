/* FatFs が使う分だけ（実体は libc.c） */
#pragma once
#include <stddef.h>
void  *memset(void *d, int c, size_t n);
void  *memcpy(void *d, const void *s, size_t n);
void  *memmove(void *d, const void *s, size_t n);
int    memcmp(const void *a, const void *b, size_t n);
char  *strchr(const char *s, int c);
size_t strlen(const char *s);
char  *strcpy(char *d, const char *s);
char  *strcat(char *d, const char *s);
