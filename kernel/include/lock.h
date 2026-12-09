#pragma once

#include <stdatomic.h>
#include <stdint.h>

typedef struct spinlock {
    atomic_flag l;
} spinlock_t;

void spinlock_init(spinlock_t* lock);
void spinlock_acquire(spinlock_t* lock);
void spinlock_release(spinlock_t* lock);

uint64_t spinlock_acquire_irqsave(spinlock_t* lock);
void spinlock_release_irqrestore(spinlock_t* lock, uint64_t flags);
