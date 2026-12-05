/* The few glib definitions the I/O-free part of the driver uses. */
#ifndef H6XX4_TEST_GLIB_STUB_H
#define H6XX4_TEST_GLIB_STUB_H

#include <stddef.h>
#include <stdint.h>

typedef int gboolean;
#define TRUE 1
#define FALSE 0
#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#define MAX(a, b) (((a) > (b)) ? (a) : (b))
#define CLAMP(x, low, high) (((x) > (high)) ? (high) : (((x) < (low)) ? (low) : (x)))
#define G_N_ELEMENTS(arr) (sizeof(arr) / sizeof((arr)[0]))
#define G_MAXUINT32 ((uint32_t)0xffffffff)

#endif
