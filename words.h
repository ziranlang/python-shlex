#ifndef ZIRAN_SHLEX_WORDS_H
#define ZIRAN_SHLEX_WORDS_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline int zx_shlex_space(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\n';
}

/* Read one word, removing quotes in place. Start with cursor zero. Return 1
 * for a word (possibly empty), 0 for EOF, -1 for an unfinished escape or
 * quote. Previously returned spans remain valid. No expansions or execution. */
static inline int zx_shlex_next(char *text, size_t length, size_t *cursor,
                                size_t *start, size_t *size) {
  size_t pos = *cursor;
  while (pos < length) {
    if (text[pos] == '#') {
      while (pos < length && text[pos] != '\n') {
        ++pos;
      }
    } else if (zx_shlex_space(text[pos])) {
      ++pos;
    } else {
      break;
    }
  }
  *start = pos;
  size_t out = pos;
  char quote = 0;
  while (pos < length) {
    char c = text[pos++];
    if (!quote && zx_shlex_space(c)) {
      break;
    }
    if (quote && c == quote) {
      quote = 0;
    } else if (!quote && (c == '\'' || c == '"')) {
      quote = c;
    } else if (quote != '\'' && c == '\\') {
      if (pos == length) {
        *cursor = length;
        return -1;
      }
      c = text[pos++];
      if (c == '\n') {
        continue;
      }
      if (quote && c != '"' && c != '\\' && c != '$' && c != '`') {
        text[out++] = '\\';
      }
      text[out++] = c;
    } else {
      text[out++] = c;
    }
  }
  *cursor = pos;
  *size = out - *start;
  return quote ? -1 : *start < length;
}

static inline int zx_shlex_plain(unsigned c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
         c == '_' || c == '@' || c == '+' || c == ':' || c == '.' || c == '/' ||
         c == '-';
}

/* Quote one argument for a non-interactive command. Use the longest run
 * representable in one style, preferring bare, then single, then double.
 * A caret starts its own single-quoted run. Reject embedded NUL. Pass NULL
 * to measure, or supply a separate output buffer of the measured size.
 * SIZE_MAX means invalid input, overflow or insufficient space. */
static inline size_t zx_shlex_quote(const char *s, size_t n, char *out,
                                    size_t capacity) {
  if (!n) {
    if (out && capacity < 2) {
      return SIZE_MAX;
    }
    if (out) {
      memcpy(out, "''", 2);
    }
    return 2;
  }
  if (n > SIZE_MAX / 4 || memchr(s, 0, n)) {
    return SIZE_MAX;
  }
  size_t used = 0;
  for (size_t i = 0; i < n;) {
    size_t end = i, escapes = 0;
    int bare = 1, single = 1, dual = 1;
    while (end < n) {
      unsigned char c = (unsigned char)s[end];
      int allow_single = single && c != '\'' && c != '\\' && (c != '^' || end == i);
      int allow_dual = dual && c != '$' && c != '`' && c != '!' && c != '^';
      if (!allow_single && !allow_dual) {
        break;
      }
      single = allow_single;
      dual = allow_dual;
      bare = bare && (zx_shlex_plain(c) || c == ']');
      if (c == '"' || c == '\\') {
        ++escapes;
      }
      ++end;
    }
    char delimiter = bare ? 0 : single ? '\'' : '"';
    size_t width = end - i + (bare ? 0 : 2) + (single ? 0 : escapes);
    if (out) {
      if (width > capacity - used) {
        return SIZE_MAX;
      }
      char *p = out + used;
      if (delimiter) {
        *p++ = delimiter;
      }
      if (single || !escapes) {
        memcpy(p, s + i, end - i);
        p += end - i;
      } else {
        for (size_t j = i; j < end; ++j) {
          if (s[j] == '"' || s[j] == '\\') {
            *p++ = '\\';
          }
          *p++ = s[j];
        }
      }
      if (delimiter) {
        *p = delimiter;
      }
    }
    used += width;
    i = end;
  }
  return used;
}
#endif
