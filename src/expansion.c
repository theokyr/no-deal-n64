#include "expansion.h"

#include <libdragon.h>

bool expansion_present(void)
{
    return is_memory_expanded();
}

int expansion_ram_kib(void)
{
    return get_memory_size() / 1024;
}

int expansion_heap_used_kib(void)
{
    heap_stats_t heap;
    sys_get_heap_stats(&heap);
    return heap.used / 1024;
}

void expansion_report(const char *stage)
{
    debugf("expansion: %-6s %d KiB RDRAM (%s), heap %d KiB used, sound %s\n",
           stage ? stage : "",
           expansion_ram_kib(),
           expansion_present() ? "Expansion Pak" : "stock 4 MiB",
           expansion_heap_used_kib(),
           expansion_present() ? "in RDRAM" : "streamed from ROM");
}
