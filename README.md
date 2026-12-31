# Shell words

The ZX entry implements Python’s `shlex` interfaces. Native C99 programs can
include `words.h` for non-interactive command arguments. This interface does
no expansion, execution or authorization.

`zx_shlex_next` decodes one word at a time in a mutable byte span. Pass a
zero-initialized cursor and read each result at the returned offset and length.
Space, tab and newline delimit unquoted words. A `#` at a word boundary starts
a comment. Unclosed quotes and trailing escapes return an error. Callers that
require a complete command must discard earlier words on error.

`zx_shlex_quote` measures or writes one word. Join the encoded words with a
single space. It rejects NUL and uses adjacent single and double quoted runs
for shell portability. Python `quote` keeps Python’s quoting conventions.
