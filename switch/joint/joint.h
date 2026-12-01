#pragma once
#include <stdint.h>
#define JOINT_CHUNK (16u*1024u*1024u)
#define JOINT_TOTAL (128u*1024u*1024u)
int joint_guest_begin(void);
int joint_guest_verify(void);
int joint_guest_end(void);
const void* joint_guest_source(uint32_t off);
void* joint_guest_dest(uint32_t off);
