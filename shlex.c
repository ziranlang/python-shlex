#include "../python/py_common.h"
#include "../python/py_text.h"
#include "../python/py_members.h"
#include <zx.h>

extern Value shlex;
extern Value quote(const char *s);
extern Value join(Value split_command);
// clang-format off
extern Value split(Value s,
    ZX_OPTIONAL _Bool comments,
    ZX_OPTIONAL _Bool posix);
// clang-format on

static void push(Value list, Value item) {
  zx_set(list, zx_length(list), item);
}

static Value character(Value string, int index) {
  return zxv_units(string, index, 1);
}

static Value quote_value(Value text) {
  if (!zx_truth(text)) {
    return zx("''");
  }
  if (!zxv_is_string(text)) {
    py_throw("TypeError", "expected string or bytes-like object");
  }
  int safe = 1;
  for (int i = 0; i < zx_length(text); i++) {
    unsigned ch = (unsigned)zx_char_code(text, i);
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
          (ch >= '0' && ch <= '9') || ch == '_' || ch == '@' || ch == '%' ||
          ch == '+' || ch == '=' || ch == ':' || ch == ',' || ch == '.' || ch == '/' ||
          ch == '-')) {
      safe = 0;
      break;
    }
  }
  if (safe) {
    return text;
  }
  Value parts = zx_list("'");
  for (int i = 0; i < zx_length(text); i++) {
    push(parts, zx_char_code(text, i) == '\'' ? zx("'\"'\"'") : character(text, i));
  }
  push(parts, zx("'"));
  return py_join(zx(""), parts);
}

static Value quoted(Value context, Value args) {
  (void)context;
  Value kw;
  size_t n = py_split_args(args, &kw);
  const char *names[] = {"s"};
  py_validate_keywords(kw, n, names, 1);
  if (n > 1) {
    py_throw("TypeError", "quote expects one argument");
  }
  return quote_value(py_require_arg(args, n, 0, kw, "s"));
}

static Value joined(Value context, Value args) {
  (void)context;
  Value kw;
  size_t n = py_split_args(args, &kw);
  const char *names[] = {"split_command"};
  py_validate_keywords(kw, n, names, 1);
  if (n > 1) {
    py_throw("TypeError", "join expects one argument");
  }
  Value input = py_require_arg(args, n, 0, kw, "split_command");
  Value items = py_to_array(input), parts = zxv_array();
  for (int i = 0; i < zx_length(items); i++) {
    push(parts, quote_value(zx_get(items, i)));
  }
  return py_join(zx(" "), parts);
}

static Value input_stream(Value input) {
  return zxv_is_string(input)
             ? zx_call(zxv_import("ziran/python-io/io.c", "StringIO"), input)
             : input;
}

/* Standard input is read only when the current line has been consumed. Keep
 * the terminator so the lexer sees the same line boundaries as a file. */
static Value standard_read(Value state, Value args) {
  Value line = zx_get(state, "line");
  if (py_absent(line) || zx_truth(zx_get(state, "finished"))) {
    Value bytes = zx_array();
    int ch;
    while ((ch = getchar()) != EOF) {
      push(bytes, zx(ch));
      if (ch == '\n') {
        break;
      }
    }
    if (!zx_length(bytes)) {
      return zx("");
    }
    line = input_stream(zx_call(zxv_import("ziran/python-codecs/codecs.c", "decode"),
                                zxv_new_bytes(bytes), "utf-8", "surrogateescape"));
    zx_set(state, "line", line);
    zx_set(state, "finished", zx_bool(0));
  }
  Value result = zx_length(args) ? zx_method(line, "read", zx_get(args, 0))
                                 : zx_method(line, "readline");
  if (!zx_length(result) || zxv_ends_with(result, zx("\n"))) {
    zx_set(state, "finished", zx_bool(1));
  }
  return result;
}

static Value argument(Value args, const char *name, const char *second,
                      Value *optional) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  const char *names[] = {name, second};
  py_validate_keywords(kw, n, names, optional ? 2 : 1);
  if (n > (optional ? 2 : 1)) {
    py_throw("TypeError", "too many arguments");
  }
  if (optional) {
    *optional = py_arg(args, n, 1, kw, second, zx_null());
  }
  return py_require_arg(args, n, 0, kw, name);
}

static Value push_token(Value self, Value args) {
  return zx_method(zx_get(self, "pushback"), "appendleft",
                   argument(args, "tok", NULL, NULL));
}

static Value push_source(Value self, Value args) {
  Value file;
  Value stream = input_stream(argument(args, "newstream", "newfile", &file));
  Value saved = py_tuple_from_array(zx_list(
      zx_get(self, "infile"), zx_get(self, "instream"), zx_get(self, "lineno")));
  zx_method(zx_get(self, "filestack"), "appendleft", saved);
  zx_set(self, "infile", file);
  zx_set(self, "instream", stream);
  zx_set(self, "lineno", 1);
  return zx_null();
}

static Value pop_source(Value self, Value args) {
  if (zx_length(args)) {
    py_throw("TypeError", "pop_source takes no arguments");
  }
  zx_method(zx_get(self, "instream"), "close");
  Value saved = zx_method(zx_get(self, "filestack"), "popleft");
  zx_set(self, "infile", zx_get(saved, 0));
  zx_set(self, "instream", zx_get(saved, 1));
  zx_set(self, "lineno", zx_get(saved, 2));
  zx_set(self, "state", " ");
  return zx_null();
}

static Value sourcehook(Value self, Value args) {
  Value name = argument(args, "newfile", NULL, NULL);
  if (!zx_length(name)) {
    py_throw("IndexError", "string index out of range");
  }
  if (zxv_starts_with(name, zx("\""))) {
    name = zxv_units(name, 1, zx_length(name) > 2 ? zx_length(name) - 2 : 0);
  }
  Value file = zx_get(self, "infile");
  if (zxv_is_string(file) &&
      !zx_truth(zx_call(zxv_import("ziran/python-pathlib/os_path.c", "isabs"), name))) {
    Value parent =
        zx_call(zxv_import("ziran/python-pathlib/os_path.c", "dirname"), file);
    name = zx_call(zxv_import("ziran/python-pathlib/os_path.c", "join"), parent, name);
  }
  Value stream = zx_call(zxv_import("ziran/python/builtin_io.c", "open"), name, "r");
  return py_tuple_from_array(zx_list(name, stream));
}

static Value error_leader(Value self, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  const char *names[] = {"infile", "lineno"};
  py_validate_keywords(kw, n, names, 2);
  if (n > 2) {
    py_throw("TypeError", "error_leader takes at most two arguments");
  }
  Value file = py_arg(args, n, 0, kw, "infile", zx_null());
  Value line = py_arg(args, n, 1, kw, "lineno", zx_null());
  if (py_absent(file)) {
    file = zx_get(self, "infile");
  }
  if (py_absent(line)) {
    line = zx_get(self, "lineno");
  }
  return zx_join("\"", py_absent(file) ? zx("None") : zx_text(file), "\", line ",
                 py_digits(zx_number(line)), ": ");
}

static int member(Value self, const char *group, Value ch) {
  return zxv_find(zx_get(self, group), ch, 0) >= 0;
}

static void advance_line(Value self) {
  zx_set(self, "lineno", zx_number(zx_get(self, "lineno")) + 1);
}

/* Word and punctuation runs have different lookahead. With punctuation
 * enabled the next character must be scanned again, otherwise Python queues
 * it as a complete token that only get_token(), not read_token(), consumes. */
static Value read_token(Value self, Value args) {
  if (zx_length(args)) {
    py_throw("TypeError", "read_token takes no arguments");
  }
  Value state = zx_get(self, "state"), stream = zx_get(self, "instream"),
        escaped = zx(" ");
  Value token = zx_array(), pending = zx_get(self, "_pushback_chars");
  int posix = zx_truth(zx_get(self, "posix")), quoted = 0;
  int punctuation = zx_truth(zx_get(self, "punctuation_chars"));
  if (zx_length(zx_get(self, "token"))) {
    push(token, zx_get(self, "token"));
  }
  for (;;) {
    Value ch = punctuation && zx_truth(zx_method(pending, "__len__"))
                   ? zx_method(pending, "pop")
                   : zx_method(stream, "read", 1);
    if (zx_equal(ch, "\n")) {
      advance_line(self);
    }
    if (py_absent(state)) {
      token = zx_array();
      break;
    }
    int eof = !zx_length(ch);
    if (member(self, "quotes", state)) {
      quoted = 1;
      if (eof) {
        zx_set(self, "token", py_join(zx(""), token));
        zx_set(self, "state", state);
        py_throw("ValueError", "No closing quotation");
      }
      if (zx_equal(state, ch)) {
        if (!posix) {
          push(token, ch);
          state = zx(" ");
          break;
        }
        state = zx("a");
      } else if (posix && member(self, "escape", ch) &&
                 member(self, "escapedquotes", state)) {
        escaped = state;
        state = ch;
      } else {
        push(token, ch);
      }
      continue;
    }
    if (member(self, "escape", state)) {
      if (eof) {
        zx_set(self, "token", py_join(zx(""), token));
        zx_set(self, "state", state);
        py_throw("ValueError", "No escaped character");
      }
      if (member(self, "quotes", escaped) && !zx_equal(ch, state) &&
          !zx_equal(ch, escaped)) {
        push(token, state);
      }
      push(token, ch);
      state = escaped;
      continue;
    }
    if (eof) {
      state = zx_null();
      break;
    }
    if (member(self, "whitespace", ch)) {
      state = zx(" ");
      if (zx_length(token) || (posix && quoted)) {
        break;
      }
      continue;
    }
    if (member(self, "commenters", ch)) {
      zx_method(stream, "readline");
      advance_line(self);
      if (posix && !zx_equal(state, " ")) {
        state = zx(" ");
        if (zx_length(token) || quoted) {
          break;
        }
      }
      continue;
    }
    if (zx_equal(state, "c")) {
      if (member(self, "punctuation_chars", ch)) {
        push(token, ch);
        continue;
      }
      zx_method(pending, "append", ch);
      state = zx(" ");
      break;
    }
    int first = zx_equal(state, " ");
    if (posix && member(self, "escape", ch)) {
      escaped = zx("a");
      state = ch;
    } else if (first && member(self, "wordchars", ch)) {
      push(token, ch);
      state = zx("a");
    } else if (first && member(self, "punctuation_chars", ch)) {
      push(token, ch);
      state = zx("c");
    } else if ((first || posix) && member(self, "quotes", ch)) {
      state = ch;
      if (!posix) {
        push(token, ch);
      }
    } else if (member(self, "wordchars", ch) || member(self, "quotes", ch) ||
               (zx_truth(zx_get(self, "whitespace_split")) &&
                !member(self, "punctuation_chars", ch))) {
      push(token, ch);
      state = zx("a");
    } else if (first) {
      push(token, ch);
      break;
    } else {
      if (punctuation) {
        zx_method(pending, "append", ch);
      } else {
        zx_method(zx_get(self, "pushback"), "appendleft", ch);
      }
      state = zx(" ");
      if (zx_length(token) || (posix && quoted)) {
        break;
      }
    }
  }
  zx_set(self, "token", "");
  zx_set(self, "state", state);
  return posix && !quoted && !zx_length(token) ? zx_null() : py_join(zx(""), token);
}

static Value get_token(Value self, Value args) {
  if (zx_length(args)) {
    py_throw("TypeError", "get_token takes no arguments");
  }
  Value queue = zx_get(self, "pushback");
  for (;;) {
    if (zx_truth(zx_method(queue, "__len__"))) {
      return zx_method(queue, "popleft");
    }
    Value token = zx_method(self, "read_token"), source = zx_get(self, "source");
    if (!py_absent(source) && zx_equal(token, source)) {
      Value pair = zx_method(self, "sourcehook", zx_method(self, "read_token"));
      if (py_truth(pair)) {
        zx_method(self, "push_source", zx_get(pair, 1), zx_get(pair, 0));
      }
      continue;
    }
    if (!zx_equal(token, zx_get(self, "eof")) ||
        !zx_truth(zx_method(zx_get(self, "filestack"), "__len__"))) {
      return token;
    }
    zx_method(self, "pop_source");
  }
}

static Value next_token(Value self, Value args) {
  (void)args;
  Value token = zx_method(self, "get_token");
  if (zx_equal(token, zx_get(self, "eof"))) {
    py_throw("StopIteration", "");
  }
  return token;
}

static Value lexer_new(Value context, Value args) {
  const char *names[] = {"instream", "infile", "posix", "punctuation_chars"};
  Value kw;
  size_t n = py_split_args(args, &kw);
  py_validate_keywords(kw, n, names, 4);
  if (n > 4) {
    py_throw("TypeError", "shlex takes at most four arguments");
  }
  Value input = py_arg(args, n, 0, kw, "instream", zx_null());
  Value file = py_arg(args, n, 1, kw, "infile", zx_null());
  if (py_absent(input)) {
    Value read = zxv_bind(standard_read, zx_object());
    input = zx_props("read", read, "readline", read);
    file = zx_null();
  }
  int posix = zx_truth(py_arg(args, n, 2, kw, "posix", zx_bool(0)));
  Value punct = py_arg(args, n, 3, kw, "punctuation_chars", zx_bool(0));
  if (!py_truth(punct)) {
    punct = zx("");
  } else if (zx_equal(punct, zx_bool(1))) {
    punct = zx("();<>|&");
  } else if (!zxv_is_string(punct)) {
    py_throw_val("TypeError",
                 zx_join("'", py_type_name(punct), "' object is not iterable"));
  }
  Value words = zx("abcdfeghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
  if (posix) {
    words = zx_join(words,
                    "ßàáâãäåæçèéêëìíîïðñòóôõöøùúûüýþÿÀÁÂÃÄÅÆÇÈÉÊËÌÍÎÏÐÑÒÓÔÕÖØÙÚÛÜÝÞ");
  }
  if (zx_length(punct)) {
    words = zx_join(words, "~-./*?=");
    Value filtered = zx_array();
    for (int i = 0; i < zx_length(words); i++) {
      Value ch = character(words, i);
      if (zxv_find(punct, ch, 0) < 0) {
        push(filtered, ch);
      }
    }
    words = py_join(zx(""), filtered);
  }
  Value deque = zxv_import("ziran/python-collections/collections.c", "deque");
  Value self =
      zx_props("$type", zx_get(context, 0), "instream", input_stream(input), "infile",
               file, "posix", zx_bool(posix), "eof", posix ? zx_null() : zx(""));
  zx_set(self, "commenters", "#");
  zx_set(self, "wordchars", words);
  zx_set(self, "whitespace", " \t\r\n");
  zx_set(self, "whitespace_split", zx_bool(0));
  zx_set(self, "quotes", "'\"");
  zx_set(self, "escape", "\\");
  zx_set(self, "escapedquotes", "\"");
  zx_set(self, "state", " ");
  zx_set(self, "lineno", 1);
  zx_set(self, "debug", 0);
  zx_set(self, "token", "");
  zx_set(self, "source", zx_null());
  zx_set(self, "punctuation_chars", punct);
  zx_set(self, "pushback", zx_call(deque));
  zx_set(self, "filestack", zx_call(deque));
  if (zx_length(punct)) {
    zx_set(self, "_pushback_chars", zx_call(deque));
  }
  zx_set(self, "push_token", zxv_bind(push_token, self));
  zx_set(self, "push_source", zxv_bind(push_source, self));
  zx_set(self, "pop_source", zxv_bind(pop_source, self));
  zx_set(self, "sourcehook", zxv_bind(sourcehook, self));
  zx_set(self, "error_leader", zxv_bind(error_leader, self));
  zx_set(self, "read_token", zxv_bind(read_token, self));
  zx_set(self, "get_token", zxv_bind(get_token, self));
  zx_set(self, "__iter__", zxv_bind(py_iterator_self, self));
  zx_set(self, "__next__", zxv_bind(next_token, self));
  return self;
}

static Value split_words(Value context, Value args) {
  Value kw;
  size_t n = py_split_args(args, &kw);
  const char *names[] = {"s", "comments", "posix"};
  py_validate_keywords(kw, n, names, 3);
  if (n > 3) {
    py_throw("TypeError", "split expects at most three arguments");
  }
  Value input = py_require_arg(args, n, 0, kw, "s");
  if (zx_equal(input, zx_null())) {
    py_throw("ValueError", "s argument must not be None");
  }
  Value posix = py_arg(args, n, 2, kw, "posix", zx_bool(1));
  Value self = lexer_new(context, zx_list(input, zx_null(), posix));
  zx_set(self, "whitespace_split", zx_bool(1));
  if (!zx_truth(py_arg(args, n, 1, kw, "comments", zx_bool(0)))) {
    zx_set(self, "commenters", "");
  }
  Value result = zx_array(), token;
  while (!zx_equal((token = get_token(self, zx_array())), zx_get(self, "eof"))) {
    push(result, token);
  }
  return result;
}

static void zx_module_init(void) {
  zxv_declared_public();
  Value context = zx_array(), type = zxv_bind(lexer_new, context);
  zx_set(context, 0, type);
  zx_set(type, "__name__", "shlex");
  zx_set(type, "__module__", "shlex");
  const char *methods[] = {"get_token",  "read_token", "push_token",   "push_source",
                           "pop_source", "sourcehook", "error_leader", NULL};
  const char *fields[] = {"punctuation_chars", NULL};
  py_class_members(type, methods, fields);
  zxv_export("shlex", type);
  zxv_export("split", zxv_bind(split_words, context));
  zxv_export("quote", zxv_bind(quoted, zx_null()));
  zxv_export("join", zxv_bind(joined, zx_null()));
}
