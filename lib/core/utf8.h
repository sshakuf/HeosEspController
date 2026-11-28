#pragma once

#include <stddef.h>
#include <string.h>

// Copies src into dst (n bytes including the terminator), cutting only between
// UTF-8 characters so a truncated name never ends in half a letter.
inline void utf8Copy(char* dst, size_t n, const char* src) {
  if (n == 0) return;
  size_t len = strlen(src);
  if (len >= n) {
    len = n - 1;
    while (len > 0 && (static_cast<unsigned char>(src[len]) & 0xC0) == 0x80) --len;
  }
  memcpy(dst, src, len);
  dst[len] = '\0';
}
