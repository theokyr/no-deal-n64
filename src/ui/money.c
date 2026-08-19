#include "money.h"

#include <stdio.h>

void money_format(char *buffer, size_t size, int prizeValue)
{
    if (!buffer || size == 0) return;

    if (prizeValue < 1000)
    {
        snprintf(buffer, size, "$$%d", prizeValue);
    }
    else if (prizeValue < 1000000)
    {
        snprintf(buffer, size, "$$%d,%03d", prizeValue / 1000, prizeValue % 1000);
    }
    else
    {
        snprintf(buffer, size, "$$%d,%03d,%03d", prizeValue / 1000000,
                 (prizeValue / 1000) % 1000, prizeValue % 1000);
    }
}
