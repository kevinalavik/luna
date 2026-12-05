#include <uacpi/uacpi.h>
#include <uacpi/kernel_api.h>
#include <paging.h>
#include <align.h>
#include <stdatomic.h>

#define UACPI_VIRT_BASE 0xffffac0000000000UL
#define UACPI_VIRT_SIZE (1UL << 40)

static _Atomic uint64_t uacpi_virt_next = UACPI_VIRT_BASE;

void* uacpi_kernel_map(uacpi_phys_addr addr, uacpi_size len) {
    if (len == 0)
        return UACPI_MAP_FAILED;

    uint64_t end = addr + len;
    if (end < addr)
        return UACPI_MAP_FAILED;

    uint64_t phys_base = ALIGN_DOWN(addr, PAGE_SIZE);
    uint64_t offset = addr - phys_base;
    uint64_t map_len = ALIGN_UP(end, PAGE_SIZE) - phys_base;

    uint64_t virt_base = atomic_fetch_add(&uacpi_virt_next, map_len);
    if (virt_base + map_len > UACPI_VIRT_BASE + UACPI_VIRT_SIZE)
        return UACPI_MAP_FAILED;

    uint64_t flags = PTE_PRESENT | PTE_RW | PTE_NX;

    for (uint64_t off = 0; off < map_len; off += PAGE_SIZE) {
        if (map_page(kernel_ptable, virt_base + off, phys_base + off, flags) != 0) {
            for (uint64_t p = 0; p < off; p += PAGE_SIZE)
                unmap_page(kernel_ptable, virt_base + p);
            return UACPI_MAP_FAILED;
        }
    }

    return (void*)(virt_base + offset);
}

void uacpi_kernel_unmap(void* addr, uacpi_size len) {
    if (!addr || addr == UACPI_MAP_FAILED || len == 0)
        return;

    uintptr_t virt_base = ALIGN_DOWN((uintptr_t)addr, PAGE_SIZE);
    uintptr_t virt_end = ALIGN_UP((uintptr_t)addr + len, PAGE_SIZE);

    for (uintptr_t v = virt_base; v < virt_end; v += PAGE_SIZE)
        unmap_page(kernel_ptable, v);
}