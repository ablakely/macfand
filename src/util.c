/*
 * macfand - Fan control for Apple Computers
 *
 * Copyright (C) 2022 Aaron Blakely <aaron@ephasic.org>
*/

#include <stdio.h>
#include <errno.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>

#include "util.h"

#ifdef __GLIBC__
#if __GLIBC__ < 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ < 38)
size_t strlcpy(char *to, const char *from, size_t len)
{
    size_t from_len = strlen(from);
    if (len) {
        size_t copied = from_len < len - 1 ? from_len : len - 1;
        memcpy(to, from, copied);
        to[copied] = '\0';
    }
    return from_len;
}
#endif
#endif

int numPlaces(int n)
{
	if (n == 0) return 1;
	return floor(log10(abs(n))) + 1;
}

float ctof(float c)
{
    return (c * 9/5)+32;
}

int ctofi(int c)
{
    return (c * 9/5)+32;
}
