#include <madt.h>
#include <uacpi/uacpi.h>
#include <uacpi/tables.h>
#include <printf.h>
#include <asm.h>

void madt_init(void) {
    struct uacpi_table madt;
    uacpi_status ret = uacpi_table_find_by_signature("APIC", &madt);
    if (uacpi_unlikely_error(ret)) {
        printf("madt: Failed to find table: %s\n", uacpi_status_to_string(ret));
        halt();
    }
    printf("madt: found table @ %p\n", madt.virt_addr);
}