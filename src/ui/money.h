#ifndef UI_MONEY_H
#define UI_MONEY_H

#include <stddef.h>

// Formats a prize value as a display string, e.g. 1000000 -> "$$1,000,000".
//
// The dollar sign is doubled because rdpq's text renderer treats a single '$'
// as a font-selection escape and would swallow the following character. That
// escaping is the reason this lives in the presentation layer and not in the
// rules: the logic layer stores prize values as plain integers.
void money_format(char *buffer, size_t size, int prizeValue);

#endif // UI_MONEY_H
