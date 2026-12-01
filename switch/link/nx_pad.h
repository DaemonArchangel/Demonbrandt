#pragma once
#include <stdint.h>
// PS3-position button mask; raw axes have down-positive Y.
typedef struct nx_pad_sample {
    uint16_t buttons;
    int32_t lx,ly,rx,ry;
} nx_pad_sample;
int nx_pad_read(unsigned index,nx_pad_sample* out);
