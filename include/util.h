/*
 * macfand - Fan control for Apple Computers
 *
 * Copyright (C) 2022 Aaron Blakely <aaron@ephasic.org>
*/

#ifndef UTIL_H
#define UTIL_H

#include <stddef.h>

#ifdef __GLIBC__
#if __GLIBC__ < 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ < 38)
size_t strlcpy(char *to, const char *from, size_t len);
#endif
#endif

int numPlaces(int n);
float ctof(float c);
int ctofi(int c);

#endif
