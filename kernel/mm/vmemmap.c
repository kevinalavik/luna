#include <vmemmap.h>
#include <paging.h>
#include <mem.h>
#include <printf.h>
#include <align.h>
#include <page.h>
#include <ealloc.h>
#include <string.h>

#define MAX_BLOCK_PAGES (1UL << 10)
#define PAGES_PER_ARRAY_PAGE (PAGE_SIZE / sizeof(struct page))

_Static_assert(PAGE_SIZE % sizeof(struct page) == 0,
               "struct page must divide PAGE_SIZE or the vmemmap init loop is wrong");

static uint64_t* section_bitmap;
static uintptr_t section_count;

static void section_mark(uintptr_t start_pfn, uintptr_t end_pfn) {
    for (uintptr_t s = start_pfn / MAX_BLOCK_PAGES; s < end_pfn / MAX_BLOCK_PAGES; s++)
        section_bitmap[s / 64] |= 1UL << (s % 64);
}

bool pfn_valid(uintptr_t pfn) {
    uintptr_t s = pfn / MAX_BLOCK_PAGES;

    if (!section_bitmap || s >= section_count)
        return false;

    return section_bitmap[s / 64] & (1UL << (s % 64));
}

uintptr_t vmemmap_max_pfn;

static uintptr_t mapped_end;
static uintptr_t mapped_pages;

static bool has_struct_page(uint64_t type) {
    switch (type) {
    case LIMINE_MEMMAP_USABLE:
    case LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE:
    case LIMINE_MEMMAP_EXECUTABLE_AND_MODULES:
    case LIMINE_MEMMAP_ACPI_RECLAIMABLE:
        return true;
    default:
        return false;
    }
}

static bool vmemmap_populate(uintptr_t start_pfn, uintptr_t end_pfn) {
    uintptr_t va = ALIGN_DOWN(VMEMMAP_BASE + start_pfn * sizeof(struct page), PAGE_SIZE);
    uintptr_t va_end = ALIGN_UP(VMEMMAP_BASE + end_pfn * sizeof(struct page), PAGE_SIZE);

    if (va < mapped_end)
        va = mapped_end;

    for (; va < va_end; va += PAGE_SIZE) {
        void* frame = early_alloc_aligned(PAGE_SIZE, PAGE_SIZE);
        if (!frame)
            return false;

        if (map_page(kernel_ptable, va, virt_to_phys(frame), PTE_RW | PTE_NX) != 0)
            return false;

        struct page* p = (struct page*)va;
        memset(p, 0, PAGE_SIZE);

        for (uintptr_t i = 0; i < PAGES_PER_ARRAY_PAGE; i++) {
            p[i].flags = PG_RESERVED;
            p[i].refcount = 1;
        }

        mapped_pages++;
    }

    if (va_end > mapped_end)
        mapped_end = va_end;

    return true;
}

void vmemmap_init(void) {
    paging_init();

    uintptr_t max_pfn = 0;

    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        struct limine_memmap_entry* e = memmap->entries[i];

        if (!has_struct_page(e->type))
            continue;

        uintptr_t end = ALIGN_UP(e->base + e->length, PAGE_SIZE) / PAGE_SIZE;
        if (end > max_pfn)
            max_pfn = end;
    }

    max_pfn = ALIGN_UP(max_pfn, MAX_BLOCK_PAGES);

    if (max_pfn * sizeof(struct page) > VMEMMAP_SIZE) {
        printf("vmemmap: physical memory exceeds vmemmap range\n");
        return;
    }

    section_count = max_pfn / MAX_BLOCK_PAGES;
    size_t bitmap_bytes = ALIGN_UP((section_count + 63) / 64 * sizeof(uint64_t), 8);
    section_bitmap = early_alloc(bitmap_bytes);
    if (!section_bitmap) {
        printf("vmemmap: bitmap allocation failed\n");
        return;
    }
    memset(section_bitmap, 0, bitmap_bytes);

    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        struct limine_memmap_entry* e = memmap->entries[i];

        if (!has_struct_page(e->type))
            continue;

        uintptr_t start = ALIGN_DOWN(e->base, PAGE_SIZE) / PAGE_SIZE;
        uintptr_t end = ALIGN_UP(e->base + e->length, PAGE_SIZE) / PAGE_SIZE;

        start = ALIGN_DOWN(start, MAX_BLOCK_PAGES);
        end = ALIGN_UP(end, MAX_BLOCK_PAGES);

        if (!vmemmap_populate(start, end)) {
            printf("vmemmap: allocation failed\n");
            return;
        }

        section_mark(start, end);
    }

    vmemmap_max_pfn = max_pfn;

    printf("vmemmap: %lu struct pages initialised, %lu KiB of metadata, max pfn %lu\n",
           mapped_pages * PAGES_PER_ARRAY_PAGE,
           mapped_pages * PAGE_SIZE / 1024,
           max_pfn);
}