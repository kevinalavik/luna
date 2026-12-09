#include <paging.h>
#include <stddef.h>
#include <mem.h>
#include <align.h>
#include <printf.h>
#include <asm.h>
#include <string.h>
#include <ealloc.h>
#include <limine.h>
#include <pmm.h>
#include <lock.h>

ptable_t* kernel_ptable = NULL;
extern char __limine_requests_start[];
extern char __limine_requests_end[];
extern char __text_start[];
extern char __text_end[];
extern char __rodata_start[];
extern char __rodata_end[];
extern char __data_start[];
extern char __data_end[];

__attribute__((
    used, section(".limine_requests"))) static volatile struct limine_executable_address_request
    addr_request = {.id = LIMINE_EXECUTABLE_ADDRESS_REQUEST_ID, .revision = 0};

static spinlock_t paging_lock = {0};

uint64_t kernel_phys = 0;
uint64_t kernel_virt = 0;

#define PT_MASK 0x1FFULL
#define PML4_INDEX(va) (((va) >> 39) & PT_MASK)
#define PDPT_INDEX(va) (((va) >> 30) & PT_MASK)
#define PD_INDEX(va) (((va) >> 21) & PT_MASK)
#define PT_INDEX(va) (((va) >> 12) & PT_MASK)
#define PAGE_OFFSET(va) ((va) & 0xFFFULL)

#define HUGE_2M (1ULL << 21)
#define HUGE_1G (1ULL << 30)

static uint64_t table_alloc(void) {
    uint64_t phys = 0;

    void* virt = early_alloc_aligned(PAGE_SIZE, PAGE_SIZE);
    if (virt) {
        phys = virt_to_phys(virt);
    } else {
        struct page* pg = alloc_pages(0);
        if (pg)
            phys = page_to_phys(pg);
    }

    if (phys)
        memset(phys_to_virt(phys), 0, PAGE_SIZE);

    return phys;
}

static inline ptable_t* table_virt(uint64_t entry) {
    return (ptable_t*)phys_to_virt(entry & PTE_ADDR_MASK);
}

static uint64_t* pte_lookup(ptable_t* root, uint64_t va, bool create, bool user, const char** why) {
    ptable_t* t = (ptable_t*)phys_to_virt((uint64_t)root);
    const unsigned idx[3] = {PML4_INDEX(va), PDPT_INDEX(va), PD_INDEX(va)};

    for (int level = 0; level < 3; level++) {
        uint64_t* e = &t->entries[idx[level]];

        if (!(*e & PTE_PRESENT)) {
            if (!create) {
                *why = "not mapped";
                return NULL;
            }

            uint64_t phys = table_alloc();
            if (!phys) {
                *why = "out of memory for page table";
                return NULL;
            }

            *e = phys | PTE_PRESENT | PTE_RW | (user ? PTE_USER : 0);
        } else if (level > 0 && (*e & PTE_HUGE)) {
            *why = "huge page in the way";
            return NULL;
        } else if (user && !(*e & PTE_USER)) {
            *e |= PTE_USER;
        }

        t = table_virt(*e);
    }

    return &t->entries[PT_INDEX(va)];
}

uint64_t ptable_virt_to_phys(ptable_t* pml4, uint64_t vaddr) {
    ptable_t* t = (ptable_t*)phys_to_virt((uint64_t)pml4);
    uint64_t e = t->entries[PML4_INDEX(vaddr)];
    if (!(e & PTE_PRESENT))
        return 0;

    t = table_virt(e);
    e = t->entries[PDPT_INDEX(vaddr)];
    if (!(e & PTE_PRESENT))
        return 0;
    if (e & PTE_HUGE) // 1 GiB
        return (e & PTE_ADDR_MASK & ~(HUGE_1G - 1)) + (vaddr & (HUGE_1G - 1));

    t = table_virt(e);
    e = t->entries[PD_INDEX(vaddr)];
    if (!(e & PTE_PRESENT))
        return 0;
    if (e & PTE_HUGE) // 2 MiB
        return (e & PTE_ADDR_MASK & ~(HUGE_2M - 1)) + (vaddr & (HUGE_2M - 1));

    t = table_virt(e);
    e = t->entries[PT_INDEX(vaddr)];
    if (!(e & PTE_PRESENT))
        return 0;

    return (e & PTE_ADDR_MASK) + PAGE_OFFSET(vaddr);
}

int map_page(ptable_t* pml4, uint64_t vaddr, uint64_t paddr, uint64_t flags) {
    const char* why = NULL;

    if ((vaddr | paddr) & (PAGE_SIZE - 1)) {
        printf("arch: paging: map: unaligned VA=%p PA=%p\n", (void*)vaddr, (void*)paddr);
        return -1;
    }

    if (flags & PTE_HUGE) {
        printf("arch: paging: map_page: PTE_HUGE is not valid for 4 KiB pages\n");
        return -1;
    }

    uint64_t irq = spinlock_acquire_irqsave(&paging_lock);

    uint64_t* pte = pte_lookup(pml4, vaddr, true, flags & PTE_USER, &why);
    if (pte) {
        bool replacing = *pte & PTE_PRESENT;
        *pte = (paddr & PTE_ADDR_MASK) | flags | PTE_PRESENT;
        if (replacing)
            invlpg(vaddr);
    }

    spinlock_release_irqrestore(&paging_lock, irq);

    if (!pte) {
        printf("arch: paging: map: %s VA=%p\n", why, (void*)vaddr);
        return -1;
    }

    return 0;
}

int unmap_page(ptable_t* pml4, uint64_t vaddr) {
    const char* why = NULL;

    uint64_t irq = spinlock_acquire_irqsave(&paging_lock);

    uint64_t* pte = pte_lookup(pml4, vaddr, false, false, &why);
    if (pte && !(*pte & PTE_PRESENT)) {
        pte = NULL;
        why = "page not mapped";
    }

    if (pte) {
        *pte = 0;
        invlpg(vaddr);
    }

    spinlock_release_irqrestore(&paging_lock, irq);

    if (!pte) {
        printf("arch: paging: unmap: %s VA=%p\n", why, (void*)vaddr);
        return -1;
    }

    return 0;
}

ptable_t* ptable_create() {
    uint64_t phys = table_alloc();
    if (!phys) {
        printf("arch: failed to create new ptable\n");
        return NULL;
    }

    if (kernel_ptable) {
        ptable_t* pml4 = (ptable_t*)phys_to_virt(phys);
        ptable_t* kpml4 = (ptable_t*)phys_to_virt((uint64_t)kernel_ptable);
        for (int i = 256; i < 512; i++)
            pml4->entries[i] = kpml4->entries[i];
    }

    return (ptable_t*)phys;
}

void ptable_load(ptable_t* pt) {
    __asm__ volatile("mov %0, %%cr3" ::"r"((uint64_t)pt) : "memory");
}

void paging_init() {
    kernel_ptable = ptable_create();
    if (!kernel_ptable) {
        printf("arch: cannot allocate the kernel PML4\n");
        halt();
    }

    if (!addr_request.response) {
        printf("arch: no information about where the kernel is located (paging is cooked)!\n");
        halt();
    }

    kernel_virt = addr_request.response->virtual_base;
    kernel_phys = addr_request.response->physical_base;

#define MAP_SECTION(vstart, vend, flags)                                                           \
    do {                                                                                           \
        uint64_t _v = ALIGN_DOWN((uint64_t)(vstart), PAGE_SIZE);                                   \
        uint64_t _e = ALIGN_UP((uint64_t)(vend), PAGE_SIZE);                                       \
        for (; _v < _e; _v += PAGE_SIZE) {                                                         \
            uint64_t _p = _v - kernel_virt + kernel_phys;                                          \
            map_page(kernel_ptable, _v, _p, (flags));                                              \
        }                                                                                          \
    } while (0)

    MAP_SECTION(__limine_requests_start, __limine_requests_end, PTE_NX);
    MAP_SECTION(__text_start, __text_end, 0);
    MAP_SECTION(__rodata_start, __rodata_end, PTE_NX);
    MAP_SECTION(__data_start, __data_end, PTE_RW | PTE_NX);

    ptable_t* new_pml4 = (ptable_t*)phys_to_virt((uint64_t)kernel_ptable);
    ptable_t* boot_pml4 = (ptable_t*)phys_to_virt(read_cr3() & PTE_ADDR_MASK);

    for (int i = 256; i < 512; i++) {
        if (!(new_pml4->entries[i] & PTE_PRESENT))
            new_pml4->entries[i] = boot_pml4->entries[i];
    }

    unsigned prefilled = 0;
    for (int i = 256; i < 512; i++) {
        if (new_pml4->entries[i] & PTE_PRESENT)
            continue;

        uint64_t phys = table_alloc();
        if (!phys) {
            printf("arch: out of memory pre-populating kernel PML4\n");
            halt();
        }

        new_pml4->entries[i] = phys | PTE_PRESENT | PTE_RW;
        prefilled++;
    }
    printf("arch: pre-populated %u kernel PML4 slots\n", prefilled);

    printf("arch: mappings:\n");
    printf("arch:     limine_requests: 0x%llx -> 0x%llx [RO NX]\n",
           (uint64_t)__limine_requests_start,
           (uint64_t)__limine_requests_end);
    printf("arch:     text:            0x%llx -> 0x%llx [RX]\n",
           (uint64_t)__text_start,
           (uint64_t)__text_end);
    printf("arch:     rodata:          0x%llx -> 0x%llx [RO NX]\n",
           (uint64_t)__rodata_start,
           (uint64_t)__rodata_end);
    printf("arch:     data/bss:        0x%llx -> 0x%llx [RW NX]\n",
           (uint64_t)__data_start,
           (uint64_t)__data_end);
    ptable_load(kernel_ptable);
    printf("arch: loaded kernel CR3: %p\n", (void*)read_cr3());
}