#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <page.h>
#include_next <vmemmap.h>

void vmemmap_init(void);
extern uintptr_t vmemmap_max_pfn;

bool pfn_valid(uintptr_t pfn);
