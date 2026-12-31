#include "../words.h"
#include <assert.h>

static void round_trip(const char *word, size_t n) {
  char buf[32];
  size_t size = zx_shlex_quote(word, n, NULL, 0);
  assert(size && size < sizeof buf);
  assert(zx_shlex_quote(word, n, buf, size - 1) == SIZE_MAX);
  assert(zx_shlex_quote(word, n, buf, size) == size);
  size_t cursor = 0, start, len;
  assert(zx_shlex_next(buf, size, &cursor, &start, &len) == 1);
  assert(cursor == size && len == n && !memcmp(buf + start, word, n));
  assert(!zx_shlex_next(buf, size, &cursor, &start, &len));
}

int main(void) {
  round_trip("", 0);
  assert(zx_shlex_quote("a\0b", 3, NULL, 0) == SIZE_MAX);
  for (unsigned a = 1; a < 256; ++a) {
    for (unsigned b = 1; b < 256; ++b) {
      char input[] = {(char)a, (char)b};
      round_trip(input, 2);
    }
  }
  char text[] = " # ignored\n a\\ b '' \"unclosed";
  size_t cursor = 0, start, len;
  assert(zx_shlex_next(text, sizeof text - 1, &cursor, &start, &len) == 1);
  assert(len == 3 && !memcmp(text + start, "a b", len));
  assert(zx_shlex_next(text, sizeof text - 1, &cursor, &start, &len) == 1 && !len);
  assert(zx_shlex_next(text, sizeof text - 1, &cursor, &start, &len) == -1);
}
