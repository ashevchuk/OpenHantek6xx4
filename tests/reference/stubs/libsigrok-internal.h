/* The libsigrok internals the I/O-free part of the driver uses. */
#ifndef H6XX4_TEST_LIBSIGROK_INTERNAL_STUB_H
#define H6XX4_TEST_LIBSIGROK_INTERNAL_STUB_H

#include <stdint.h>

#define SR_PRIV

struct sr_dev_inst;

#define RL32(x) ((uint32_t)((const uint8_t *)(x))[0] \
	| ((uint32_t)((const uint8_t *)(x))[1] << 8) \
	| ((uint32_t)((const uint8_t *)(x))[2] << 16) \
	| ((uint32_t)((const uint8_t *)(x))[3] << 24))
static inline void write_u16le(uint8_t *p, uint16_t x)
{
	p[0] = (uint8_t)x;
	p[1] = (uint8_t)(x >> 8);
}

static inline void write_u32le(uint8_t *p, uint32_t x)
{
	p[0] = (uint8_t)x;
	p[1] = (uint8_t)(x >> 8);
	p[2] = (uint8_t)(x >> 16);
	p[3] = (uint8_t)(x >> 24);
}

/* As in libsigrok: the value is converted to the field width first. */
#define WL16(p, x) write_u16le((uint8_t *)(p), (uint16_t)(x))
#define WL32(p, x) write_u32le((uint8_t *)(p), (uint32_t)(x))

#endif
