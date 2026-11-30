# Comment and indentation stripper of the embedded web page (Z-525), used by embed_web.py before gzip and by
# platform/scripts/web/web_preview.py --strip.  Pure text functions, line based, Python standard library only:
#   strip_js   - drops full-line `//` comments, block comments that start a trimmed line, leading whitespace and empty
#                lines; a line that starts inside a template literal stays byte-identical; comments after code stay.
#                A regex literal (a `/` where an operand may start, _regex_allowed) is skipped whole, so `/*` or a
#                backtick inside it starts no comment or template.
#   strip_css  - drops every `/* */` comment, leading and trailing whitespace and empty lines (no string of
#                web/style.css holds "/*").
#   strip_html - drops `<!-- -->` comments, leading whitespace and empty lines outside <script>; the content of every
#                inline <script> goes through strip_js (the page has no <pre>, its <textarea> is empty).
# Tests: python3 -I platform/scripts/build/test_web_strip.py
"""Comment and indentation stripping of the embedded web page files."""

import re

# Lexer states of strip_js between lines.
_CODE = "code"
_TEMPLATE = "template"
_BLOCK = "block"

_CSS_COMMENT = re.compile(r"/\*.*?\*/", re.S)
_HTML_COMMENT = re.compile(r"<!--.*?-->", re.S)
_SCRIPT = re.compile(r"(<script[^>]*>)(.*?)(</script>)", re.S)


def _skip_string(line, i, quote):
    """Index after the string literal that starts with `quote` at `line[i]` (the line end when it is not closed)."""
    i += 1
    while i < len(line):
        if line[i] == "\\":
            i += 2
            continue
        if line[i] == quote:
            return i + 1
        i += 1
    return i


# Characters and keywords after which a `/` starts a regular expression literal, not a division (an operand cannot end
# with them).  A `/` at the start of a line counts as a regex too.
_REGEX_AFTER_CHARS = set("(,=:[!&|?{};+-*%<>~^")
_REGEX_AFTER_WORDS = frozenset(["return", "typeof", "case", "do", "else", "in", "of", "new", "delete", "void", "throw",
                                "yield", "await", "instanceof"])


def _regex_allowed(prev):
    """True when a `/` after the token `prev` ("" = line start, else the last character or word) opens a regex."""
    return prev == "" or prev in _REGEX_AFTER_CHARS or prev in _REGEX_AFTER_WORDS


def _skip_regex(line, i):
    """Index after the regex literal whose opening `/` is at `line[i]`: escapes and `[...]` classes may hold `/`, `*`
    and backticks; the line end when it is not closed."""
    i += 1
    in_class = False
    while i < len(line):
        c = line[i]
        if c == "\\":
            i += 2
            continue
        if c == "[":
            in_class = True
        elif c == "]":
            in_class = False
        elif c == "/" and not in_class:
            return i + 1
        i += 1
    return i


def _word_end(line, i):
    """Index after the identifier or number that starts at `line[i]`."""
    while i < len(line) and (line[i].isalnum() or line[i] in "_$"):
        i += 1
    return i


def _scan(line, stack):
    """Walks one line from lexer state `stack` (list of states, last = current; a template literal inside `${}` pushes
    code with its brace depth) and returns the state stack at the line end.  A `//` comment ends the line; strings
    and regex literals never span lines."""
    stack = [list(s) for s in stack]
    i = 0
    prev = ""  # last token of code on this line: "" at the start, else a character or a word (_regex_allowed)
    while i < len(line):
        state = stack[-1]
        c = line[i]
        if state[0] == _BLOCK:
            end = line.find("*/", i)
            if end < 0:
                return stack
            stack.pop()
            i = end + 2
        elif state[0] == _TEMPLATE:
            if c == "\\":
                i += 2
            elif c == "`":
                stack.pop()
                i += 1
            elif line.startswith("${", i):
                stack.append([_CODE, 0])
                i += 2
                prev = "("
            else:
                i += 1
        else:
            if line.startswith("//", i):
                return stack
            if line.startswith("/*", i):
                stack.append([_BLOCK, 0])
                i += 2
                continue
            if c.isspace():
                i += 1
                continue
            if c == "/" and _regex_allowed(prev):
                i = _skip_regex(line, i)
                prev = "/"
                continue
            if c.isalnum() or c in "_$":
                end = _word_end(line, i)
                prev = line[i:end]
                i = end
                continue
            prev = c
            if c in "'\"":
                i = _skip_string(line, i, c)
                prev = ")"
            elif c == "`":
                stack.append([_TEMPLATE, 0])
                i += 1
                prev = ")"
            elif c == "{":
                state[1] += 1
                i += 1
            elif c == "}":
                if state[1] == 0 and len(stack) > 1:
                    stack.pop()
                else:
                    state[1] -= 1
                i += 1
            else:
                i += 1
    return stack


def _js_line(line, stack):
    """(text to emit or None, state stack after `line`) for one line of strip_js."""
    state = stack[-1][0]
    if state == _TEMPLATE:
        return line, _scan(line, stack)
    if state == _BLOCK:
        end = line.find("*/")
        if end < 0:
            return None, stack
        rest = line[end + 2:]
        stack = stack[:-1]
        if rest.strip() == "":
            return None, stack
        return _js_line(rest, stack)
    trimmed = line.lstrip()
    if trimmed == "" or trimmed.startswith("//"):
        return None, stack
    if trimmed.startswith("/*"):
        after = _scan(trimmed, stack)
        end = trimmed.find("*/", 2)
        if end < 0 or trimmed[end + 2:].strip() == "":
            return None, after
    return trimmed, _scan(trimmed, stack)


def strip_js(text):
    """`text` (JavaScript) without full-line comments, leading whitespace and empty lines (see the file header)."""
    out = []
    stack = [[_CODE, 0]]
    for line in text.split("\n"):
        emitted, stack = _js_line(line, stack)
        if emitted is not None:
            out.append(emitted)
    return _join(out, text)


def strip_css(text):
    """`text` (CSS) without comments, leading and trailing whitespace and empty lines."""
    lines = [line.strip() for line in _CSS_COMMENT.sub("", text).split("\n")]
    return _join([line for line in lines if line.strip() != ""], text)


def _strip_markup(text):
    """HTML text outside <script> without comments, leading whitespace and empty lines (no final newline)."""
    lines = [line.lstrip() for line in _HTML_COMMENT.sub("", text).split("\n")]
    return "\n".join(line for line in lines if line.strip() != "")


def strip_html(text):
    """`text` (HTML) without comments and indentation; inline scripts through strip_js."""
    parts = []
    pos = 0
    for m in _SCRIPT.finditer(text):
        parts.append(_strip_markup(text[pos:m.start()]))
        body = strip_js(m.group(2)).rstrip("\n")
        parts.append("\n" + m.group(1).lstrip() + ("\n" + body if body else "") + "\n" + m.group(3) + "\n")
        pos = m.end()
    parts.append(_strip_markup(text[pos:]))
    return _join(["".join(parts).lstrip("\n")], text)


def _join(lines, original):
    """`lines` joined with LF, with a final newline when `original` had one."""
    text = "\n".join(lines)
    return text + "\n" if original.endswith("\n") and text else text


# Stripper of a web file by its extension; None for a file that stays as it is (images).
STRIPPERS = {".js": strip_js, ".css": strip_css, ".html": strip_html}


def strip_file(name, raw):
    """`raw` bytes of web file `name` stripped by its type (UTF-8); other types unchanged."""
    for ext, fn in STRIPPERS.items():
        if name.lower().endswith(ext):
            return fn(raw.decode("utf-8")).encode("utf-8")
    return raw
