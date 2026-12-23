#ifndef FJ_LZ_H
#define FJ_LZ_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Packs n bytes into out: how many it took, or 0 if more than `room`. */
size_t lz_pack(const uint8_t *in, size_t n, uint8_t *out, size_t room);
/* Unpacks exactly `size` bytes. False if the packed bytes are not sound. */
bool lz_unpack(const uint8_t *in, size_t n, uint8_t *out, size_t size);

#endif
