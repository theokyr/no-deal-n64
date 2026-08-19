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

void money_format_short(char *buffer, size_t size, int prizeValue)
{
    if (!buffer || size == 0) return;

    // Only exact multiples are abbreviated. A value that would lose precision
    // is printed in full: five characters of "$1337" is worth more to a player
    // reading a board than four characters of a lie.
    if (prizeValue >= 1000000 && prizeValue % 1000000 == 0)
    {
        snprintf(buffer, size, "$%dM", prizeValue / 1000000);
    }
    else if (prizeValue >= 1000 && prizeValue % 1000 == 0)
    {
        snprintf(buffer, size, "$%dK", prizeValue / 1000);
    }
    else
    {
        snprintf(buffer, size, "$%d", prizeValue);
    }
}
