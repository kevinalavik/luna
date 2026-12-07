#include <uacpi/uacpi.h>
#include <printf.h>
#include <asm.h>
#include <limine.h>
#include <mem.h>
#include <pmm.h>
#include <page.h>
#include <align.h>

__attribute__((
    used, section(".limine_requests"))) static volatile struct limine_rsdp_request rsdp_request = {
    .id = LIMINE_RSDP_REQUEST_ID, .revision = 0};

uacpi_status uacpi_kernel_get_rsdp(uacpi_phys_addr* out_rsdp_address) {
    if (!out_rsdp_address)
        return UACPI_STATUS_INVALID_ARGUMENT;

    if (!rsdp_request.response || !rsdp_request.response->address)
        return UACPI_STATUS_NOT_FOUND;

    *out_rsdp_address = (uacpi_phys_addr)virt_to_phys(rsdp_request.response->address);
    return UACPI_STATUS_OK;
}

static const char* uacpi_log_level_to_str(uacpi_log_level lvl) {
    switch (lvl) {
    case UACPI_LOG_TRACE:
        return "trace";
    case UACPI_LOG_DEBUG:
        return "debug";
    case UACPI_LOG_WARN:
        return "warn";
    case UACPI_LOG_ERROR:
        return "error";
    case UACPI_LOG_INFO:
        return "info";
    default:
        return "unknown";
    }
}

void uacpi_kernel_log(uacpi_log_level lvl, const uacpi_char* msg) {
    printf("uacpi: %s: %s", uacpi_log_level_to_str(lvl), msg);
}

void acpi_init(void) {
    void* tmp = phys_to_virt((uint64_t)page_to_phys(alloc_pages(0)));
    uacpi_status ret = uacpi_setup_early_table_access(tmp, PAGE_SIZE);
    if (uacpi_unlikely_error(ret)) {
        printf("boot: Failed to setup uACPI early_table_access: %s\n", uacpi_status_to_string(ret));
        halt();
    }
    free_pages(phys_to_page(virt_to_phys(tmp)), 0);
}