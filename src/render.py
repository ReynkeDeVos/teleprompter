"""Read-only UTF-8 preview helper, isolated worker or one-shot CLI."""

import json
import re
import subprocess
import sys
import zlib
from concurrent.futures import ThreadPoolExecutor
from functools import lru_cache
from html import escape
from threading import Lock
from time import monotonic
from typing import ClassVar

from pygments.lexer import bygroups, inherit
from pygments.lexers import get_all_lexers, get_lexer_by_name
from pygments.lexers.shell import BashLexer, BashSessionLexer, TcshLexer
from pygments.lexers.textfmts import HttpLexer
from pygments.token import STANDARD_TYPES, Comment, Name, Text, Whitespace

ALIASES = {
    "htm": "html",
    "markdown": "md",
    "mdown": "md",
    "mkd": "md",
    "javascript": "js",
    "mjs": "js",
    "cjs": "js",
    "typescript": "ts",
    "mts": "ts",
    "cts": "ts",
    "python": "py",
    "python3": "py",
    "py3": "py",
    "csharp": "cs",
    "c#": "cs",
}
# Better Comments Next defaults, with strict spacing around line tags.
TAG = re.compile(r"(?:#|//|--|<!--|/\*)[ \t]([^\s:：]+)[ \t:：]")
TAGS = {
    "#": "heading",
    "!": "alert",
    "?": "question",
    "//": "strike",
    "todo": "todo",
    "to-do": "todo",
    "*": "highlight",
    "bug": "bug",
    "hack": "hack",
    "fixme": "fix",
    "fix-me": "fix",
    "fix": "fix",
}


def run_formatter(command, source, deadline, check=True):
    remaining = deadline - monotonic()
    if remaining <= 0 or not source.strip():
        return source
    try:
        # Never discover a project's executable formatter config.
        result = subprocess.run(
            command,
            cwd="/",
            input=source,
            encoding="utf-8",
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            timeout=remaining,
            check=check,
        )
    except (OSError, subprocess.SubprocessError, UnicodeError):
        return source
    return result.stdout if result.stdout.strip() else source


def format_source(source, ext, deadline):
    if ext == "py":
        command = ["ruff", "format", "--isolated", "-"]
    elif ext == "cs":
        command = [
            "csharpier",
            "format",
            "--no-cache",
            "--no-msbuild-check",
            "--write-stdout",
            "--stdin-path",
            "/snippet.cs",
        ]
    elif ext in {
        "md",
        "mdx",
        "js",
        "jsx",
        "ts",
        "tsx",
        "json",
        "jsonc",
        "json5",
        "html",
        "css",
    }:
        command = ["oxfmt", "--stdin-filepath", f"/snippet.{ext}"]
    else:
        return source
    return run_formatter(command, source, deadline)


def language_key(name):
    key = name.lower()
    return ALIASES.get(key, key)


def format_fences(tokens, deadline):
    # Oxfmt handles JS, TS and JSON. CSharpier separates paths and sources with ETX.
    snippets = []
    python = []
    for token in tokens:
        if token.type != "fence" or not token.info.strip():
            continue
        key = language_key(token.info.split()[0])
        if key == "cs" and "\x03" not in token.content:
            snippets.append(token)
        elif key == "py":
            python.append(token)

    def format_csharp():
        if not snippets:
            return
        payload = "".join(
            f"/s{i}.cs\x03{t.content}\x03" for i, t in enumerate(snippets)
        )
        output = run_formatter(
            ["csharpier", "pipe-files"], payload, deadline, check=False
        )
        parts = output.split("\x03")
        if len(parts) == len(snippets) + 1 and not parts[-1]:
            for token, formatted in zip(snippets, parts):
                if formatted.strip():
                    token.content = formatted

    with ThreadPoolExecutor(1) as pool:
        batch = pool.submit(format_csharp)
        formatted_python = {}
        for token in python:
            if token.content not in formatted_python:
                formatted_python[token.content] = format_source(
                    token.content, "py", deadline
                )
            token.content = formatted_python[token.content]
        batch.result()


LANGUAGES = {
    alias for _, aliases, _, _ in get_all_lexers(plugins=False) for alias in aliases
}
CHUNK = 4096
CALL = re.compile(r"[ \t]*\(")
COMMAND_KEYWORDS = {"if", "then", "elif", "else", "while", "until", "do"}
# One style per group for both ordinary spans and viewport highlights.
STYLES = {
    name: group.split()[0]
    for group in (
        "k kd kr kp ow",
        "nf fm",
        "nb bp",
        "nc ne no",
        "n nx nv vc vg vi vm",
        "mi mf m mh mo mb il",
        "s s1 s2 sb sc si sd sh ss sa dl sx",
        "c c1 cm ch cp cs",
    )
    for name in group.split()
}


class SnippetHttpLexer(HttpLexer):
    # Lecture snippets often omit the HTTP version or start directly with headers.
    tokens: ClassVar = {
        "root": [
            inherit,
            (
                r"([A-Z]+)( +)(\S+)( *\r?\n)",
                bygroups(Name.Function, Text, Name.Namespace, Text),
                "headers",
            ),
            (r"(?=[A-Za-z][\w-]*:(?!//))", Text, "headers"),
        ]
    }


@lru_cache(maxsize=32)
def lexer_for(key):
    return SnippetHttpLexer() if key == "http" else get_lexer_by_name(key)


def tokens_for(source, key):
    # Some lexers need a final newline to recognize the last line comment.
    text = source if source.endswith("\n") else source + "\n"
    lexer = lexer_for(key)
    shell = isinstance(lexer, (BashLexer, BashSessionLexer, TcshLexer))
    calls = key in {"cs", "py", "js", "jsx", "ts", "tsx"}
    command = True
    assignment = constructor = False
    for offset, kind, value in lexer.get_tokens_unprocessed(text):
        if offset + len(value) > len(source):
            value = value[:-1]
        if not value:
            continue
        css = None if kind is Whitespace else STANDARD_TYPES.get(kind)
        # These lexers often return ordinary names for calls, including obj.method().
        if calls and not value.isspace() and kind not in Comment:
            if kind in (Name, Name.Other, Name.Function) and CALL.match(
                text, offset + len(value)
            ):
                python_type = key == "py" and kind is Name and value[0].isupper()
                css = "nc" if constructor or python_type else "nf"
            constructor = value == "new" and key != "py"
        if shell:
            # Shell lexers leave external commands and options as plain text.
            if kind in Name.Variable:
                css = "shell-var"
                if command:
                    assignment = text.startswith(("=", "+="), offset + len(value))
            elif kind is Text:
                if command and re.fullmatch(r"[\w./][\w./+-]*", value):
                    css = "nf"
                elif re.fullmatch(r"--?[a-zA-Z][\w-]*", value):
                    css = "kc"
            if (kind in Text and value.isspace()) or kind in Comment:
                command = command or assignment or "\n" in value
                assignment = False
            else:
                command = (
                    css == "gp"
                    or value in {"|", "||", "&&", ";", "$("}
                    or (css == "k" and value in COMMAND_KEYWORDS)
                )
        if kind in Comment and (match := TAG.match(value)):
            tag = TAGS.get(match[1].lower())
            if tag:
                css = "bc-" + tag
        yield offset, STYLES.get(css, css), value


def highlight(source, key):
    return "".join(
        f'<span class="{css}">{escape(value)}</span>' if css else escape(value)
        for _, css, value in tokens_for(source, key)
    )


def chunks(text):
    start = 0
    while start < len(text):
        end = start + CHUNK
        if end < len(text):
            end = text.rfind("\n", start + CHUNK // 2, end) + 1 or end
        yield text[start:end]
        start = end


def ranges(text, key):
    # Keep one lexer across chunks, even when a string or tagged comment spans many.
    stream = tokens_for(text, key)
    token = next(stream, None)
    start = 0
    for chunk in chunks(text):
        end = start + len(chunk)
        runs = []
        # JS measures offsets in UTF-16 code units.
        extra = [0]
        if not chunk.isascii():
            for char in chunk:
                extra.append(extra[-1] + (ord(char) > 0xFFFF))
        while token and token[0] < end:
            offset, css, value = token
            stop = offset + len(value)
            if css and stop > start:
                a, b = max(offset - start, 0), min(stop, end) - start
                if len(extra) > 1:
                    a, b = a + extra[a], b + extra[b]
                if runs and runs[-3] == css and runs[-1] == a:
                    runs[-1] = b
                else:
                    runs.extend((css, a, b))
            if stop > end:
                break
            token = next(stream, None)
        yield runs
        start = end


def render(source, language, formatting=False):
    ext = language_key(language)
    markdown = ext in {"md", "mdx"}
    # Share a time limit across all snippets in a Markdown document.
    deadline = monotonic() + 4 if formatting else 0
    if formatting:
        source = format_source(source, ext, deadline)

    lazy = len(source) > 16 * 1024

    def code(text, lang, attrs=""):
        key = language_key(lang)
        if key == "jsonc":
            key = "json"
        if key not in LANGUAGES or key == "text":
            return f"<pre><code>{escape(text, quote=False)}</code></pre>"
        label = "" if key in {"md", "mdx"} else f' data-lang="{escape(lang)}"'
        if lazy and text:
            text = text.replace("\r\n", "\n").replace("\r", "\n")
            body = "".join(
                f"<span>{escape(part, quote=False)}</span>" for part in chunks(text)
            )
            return f'<pre{label}><code data-lazy="{escape(key)}">{body}</code></pre>'
        return f"<pre{label}><code>{highlight(text, key)}</code></pre>"

    if not markdown:
        return code(source, language)

    from markdown_it import MarkdownIt

    md = MarkdownIt("commonmark", {"html": False, "highlight": code})
    md.enable(["table", "strikethrough"])
    md.renderer.rules["image"] = lambda tokens, i, *_: escape(tokens[i].content)

    def link_open(tokens, i, *_):
        url = tokens[i].attrGet("href") or ""
        if not re.match(r"https?://", url, re.IGNORECASE):
            return '<a class="link">'
        return (
            f'<a class="link" href="{escape(url)}" '
            'target="_blank" rel="noopener noreferrer">'
        )

    md.renderer.rules["link_open"] = link_open
    tokens = md.parse(source)
    if formatting:
        format_fences(tokens, deadline)
    return md.renderer.render(tokens, md.options, {})


def worker():
    # The reader sends each visible block's text once, including on a cached tab.
    paint = ThreadPoolExecutor(1)
    formatter = ThreadPoolExecutor(1)
    output = Lock()
    blocks = {}
    page = None
    latest = None

    def send(message):
        data = json.dumps(message, ensure_ascii=False, separators=(",", ":"))
        with output:
            sys.stdout.buffer.write(data.encode() + b"\n")
            sys.stdout.buffer.flush()

    def format_preview(request, original):
        if request is not current:
            return
        try:
            html = render(request["source"], request["ext"], True)
        except (ValueError, RecursionError):
            html = original
        if request is current:
            send({"id": request["id"], "formatted": html if html != original else ""})

    def color(request):
        nonlocal page
        if page != request["page"]:
            blocks.clear()
            page = request["page"]
        for index, key, text in request["blocks"]:
            blocks[index] = (key, text, ranges(text, key), [])
        if latest is not request:
            return
        first, last = request["window"]

        def reply(result):
            if latest is request:
                send([page, first, last, result])

        result = []
        for index, begin, end in request["sections"]:
            key, text, stream, cache = blocks[index]
            # After a long jump give immediate local colors, then correct multiline state.
            if begin > len(cache) + 1:
                parts = list(chunks(text))
                local = "".join(parts[begin:end])
                reply(result + list(ranges(local, key)))
            while len(cache) < end:
                if latest is not request:
                    return
                runs = next(stream, [])
                cache.append(zlib.compress(json.dumps(runs).encode(), 1))
            result.extend(
                json.loads(zlib.decompress(part)) for part in cache[begin:end]
            )
        reply(result)

    current = None
    for line in sys.stdin.buffer:
        request = json.loads(line)
        if request is None:
            current = latest = None
            continue
        if "window" in request:
            latest = request
            paint.submit(color, request)
            continue
        latest = None
        current = request
        html = render(request["source"], request["ext"])
        send({"id": request["id"], "html": html})
        if request["format"]:
            formatter.submit(format_preview, request, html)


if __name__ == "__main__":
    if sys.argv[1] == "--worker":
        worker()
    else:
        source = sys.stdin.buffer.read().decode("utf-8", errors="replace")
        html = render(source, sys.argv[1], sys.argv[2:] == ["--format"])
        sys.stdout.buffer.write(html.encode("utf-8"))
