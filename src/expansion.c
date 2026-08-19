#include "expansion.h"

#include <libdragon.h>

bool expansion_present(void)
{
    return is_memory_expanded();
}

int expansion_memory_bytes(void)
{
    return get_memory_size();
}

void expansion_report(const char *when)
{
    heap_stats_t heap;
    sys_get_heap_stats(&heap);

    debugf("memory: %s -- %d MiB RDRAM (%s), heap %d used / %d total\n",
           when ? when : "", expansion_memory_bytes() / (1024 * 1024),
           expansion_present() ? "Expansion Pak" : "stock",
           heap.used, heap.total);
}
