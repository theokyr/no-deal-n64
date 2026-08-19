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

// The same value in as few characters as possible: $750, $25K, $1M.
//
// For the value board, where each entry is about thirty texels wide and a
// comma-separated million does not fit in any font that would also be legible.
// Rounds towards the nearest whole unit, so $1,337 becomes $1337 rather than
// $1K -- an exact value that fits is always better than an abbreviated one.
// Unlike money_format this does NOT double the $, because it is drawn into a
// texture rather than passed through rdpq's text formatter.
void money_format_short(char *buffer, size_t size, int prizeValue);

#endif // UI_MONEY_H
