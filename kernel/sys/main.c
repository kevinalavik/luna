#include <arch.h>
#include <asm.h>
#include <cpu.h>
#include <smp.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <limine.h>
#include <console.h>
#include <kcon.h>
#include <printf.h>
#include <debugcon.h>
#include <ealloc.h>
#include <vmemmap.h>
#include <page.h>
#include <pmm.h>
#include <acpi.h>
#include <madt.h>

__attribute__((used, section(".limine_requests"))) static volatile uint64_t limine_base_revision[] =
    LIMINE_BASE_REVISION(6);

__attribute__((
    used,
    section(".limine_requests_start"))) static volatile uint64_t limine_requests_start_marker[] =
    LIMINE_REQUESTS_START_MARKER;

__attribute__((
    used, section(".limine_requests_end"))) static volatile uint64_t limine_requests_end_marker[] =
    LIMINE_REQUESTS_END_MARKER;

void kmain(void) {
    if (LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision) == false) {
        halt();
    }

    console_t* kcon = kcon_init();
    console_set_current(kcon);
    for (int i = 0; i < get_cpu_count(); i++)
        printf("\033[95m<3\033[0m ");
    printf("\nboot: Luna kernel v0.1.0\n");
    cpu_early_init();
    interrupt_init();

    ealloc_init();
    void* a = early_alloc(1); // waste a single page for testing :^)
    if (!a) {
        printf("boot: ealloc is broken :(\n");
        halt();
    }

    vmemmap_init();
    mp_init();
    pmm_init();

    acpi_init();
    madt_init();

    halt();
}
