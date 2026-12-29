#ifndef FHOS_BOOT32_H
#define FHOS_BOOT32_H

typedef unsigned long long u64;
typedef unsigned int       u32;

void longmode_launch(u32 pml4_phys);

#endif