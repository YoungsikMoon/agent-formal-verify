// Copyright (c) 2026 Michael Denyer
// SPDX-License-Identifier: GPL-3.0-only
#include <stddef.h>
#include <stdint.h>

/* Each input and output array has count elements. The output does not overlap any input. */
void adjust_samples(const uint8_t *in, uint8_t *out, size_t count, int8_t delta)
{
#pragma omp parallel for
    for (size_t i = 0; i < count; ++i) {
        int adjusted = in[i] + delta;
        out[i] = (uint8_t)(adjusted < 0 ? 0 : adjusted > UINT8_MAX ? UINT8_MAX : adjusted);
    }
}

/* Same array assumptions. For every pair of input bytes, the low eight bits
 * of out[i] recover low[i] and the high eight bits recover high[i]. */
void pack_samples(const uint8_t *low, const uint8_t *high, uint16_t *out, size_t count)
{
#pragma omp parallel for
    for (size_t i = 0; i < count; ++i) {
        out[i] = (uint16_t)((uint16_t)high[i] << 8) | low[i];
    }
}
