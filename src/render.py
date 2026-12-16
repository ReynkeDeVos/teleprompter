"""Read-only UTF-8 preview helper, isolated worker or one-shot CLI."""

import builtins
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
from pygments.lexers.dotnet import CSharpLexer
from pygments.lexers.html import HtmlLexer
from pygments.lexers.shell import BashLexer, BashSessionLexer, TcshLexer
from pygments.lexers.textfmts import HttpLexer
from pygments.token import STANDARD_TYPES, Comment, Name, Other, Text, Whitespace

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


class SourceHtmlLexer(HtmlLexer):
    # Route embedded code through the same language rules as standalone files.
    tokens: ClassVar = {
        "script-content": [
            (r"(?!<\s*/\s*script\s*>).+?(?=<\s*/\s*script\s*>)", Other.Script),
            inherit,
        ],
        "style-content": [
            (r"(?!<\s*/\s*style\s*>).+?(?=<\s*/\s*style\s*>)", Other.Style),
            inherit,
        ],
    }


class SourceCSharpLexer(CSharpLexer):
    # Let the normal lexer read attribute arguments, including ']' inside route strings.
    tokens: ClassVar = {
        level: {
            **states,
            "root": [
                (
                    r"^(\s*)(\[)(?=[A-Z][^\n]*\])",
                    bygroups(Whitespace, Name.Attribute),
                ),
                *states["root"],
            ],
        }
        for level, states in CSharpLexer.tokens.items()
    }


@lru_cache(maxsize=32)
def lexer_for(key):
    if key == "cs":
        return SourceCSharpLexer()
    if key == "html":
        return SourceHtmlLexer()
    return SnippetHttpLexer() if key == "http" else get_lexer_by_name(key)


def base_tokens(source, key, lexer, shell):
    # Some lexers need a final newline to recognize the last line comment.
    text = source if source.endswith("\n") else source + "\n"
    calls = key in {"cs", "py", "js", "jsx", "ts", "tsx"}
    command = True
    assignment = constructor = False
    for offset, kind, value in lexer.get_tokens_unprocessed(text):
        if offset + len(value) > len(source):
            value = value[:-1]
        if not value:
            continue
        if key == "html" and kind in (Other.Script, Other.Style):
            yield offset, "js" if kind is Other.Script else "css", value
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
            if (
                tag == "strike"
                and value.startswith("//")
                and not value.startswith("// // ")
            ):
                tag = None
            if tag:
                # Better Comments Next leaves the comment delimiters in the theme color.
                start = match.start(1)
                end = len(value)
                if value.startswith("/*") and value.endswith("*/"):
                    end -= 2
                elif value.startswith("<!--") and value.endswith("-->"):
                    end -= 3
                yield offset, "c", value[:start]
                yield offset + start, "bc-" + tag, value[start:end]
                if end < len(value):
                    yield offset + end, "c", value[end:]
                continue
        if key == "py" and css == "si" and value.endswith(("}", "{")):
            if len(value) > 1:
                yield offset, "s storage", value[:-1]
            yield offset + len(value) - 1, "s interpolation", value[-1]
            continue
        if key == "py" and css in ("sa", "si"):
            css = "s storage"
        elif key == "css" and css == "cp" and value == "!important":
            css = "c storage"
        elif key == "html" and css == "cp" and (doctype := DOCTYPE.fullmatch(value)):
            for i, role in enumerate(
                ("tag-mark", "html-tag", "attribute", "tag-mark"), 1
            ):
                yield offset + doctype.start(i), "c " + role, doctype[i]
            continue
        elif key in ("js", "ts") and css == "si":
            css = "s literal"
        yield offset, STYLES.get(css, css), value


# Keep the original class for Omarchy. The optional second class is a more
# specific VS Code scope, shared by ordinary spans and viewport highlights.
FLOW = {"if", "else", "for", "while", "break", "continue", "return", "yield"}
FLOW |= {"try", "finally", "case", "await"}
C_FLOW = FLOW | {"do", "switch", "default", "catch", "throw"}
CONTROL = {
    "py": FLOW | {"elif", "except", "raise", "assert", "with", "as", "pass", "match"},
    "cs": C_FLOW | {"foreach", "in"},
    "js": C_FLOW | {"import", "export", "from", "as"},
}
CS_CONTEXTUAL = {"group", "select", "where", "from", "by", "value"}
CS_RESOURCE = re.compile(r"\s*(?:\(|var\s+\w)")
PY_IMPORT_ROLES = {
    "datetime": dict.fromkeys(
        ("date", "datetime", "time", "timedelta", "timezone", "tzinfo"), "type-name"
    ),
    "collections": {"deque": "type-name", "defaultdict": "type-name"},
    "math": dict.fromkeys(("pi", "e", "tau", "inf", "nan"), "constant"),
    "os": {"path": "variable"},
}
KEYWORD_ARG = re.compile(r"[ \t]*=(?!=)")
JS_GLOBALS = {
    "console",
    "Math",
    "JSON",
    "document",
    "window",
    "localStorage",
    "sessionStorage",
}
JS_MODIFIERS = {
    "async",
    "new",
    "extends",
    "private",
    "public",
    "static",
    "implements",
    "of",
}
CS_TYPE_PREFIX = {
    "new",
    "<",
    "class",
    "interface",
    ":",
    "this",
    "static",
    "public",
    "private",
}
DOCTYPE = re.compile(r"(<!)(doctype)(\s+[^>]+)(>)", re.IGNORECASE)
TYPE_DECLARATION = re.compile(r"\s+\w")
GENERIC = re.compile(r"<[\w.][\w.,?\[\] \t<>]*>")
ARROW = re.compile(r"\s*(?:async\s+)?(?:\w+|\([^()]*\))\s*=>")
ARROW_ASSIGNMENT = re.compile(r"\s*=" + ARROW.pattern)
ARROW_PARAMETER = re.compile(r"\s*=>")
ESCAPE = re.compile(r"\\(?:u[\da-fA-F]{4}|x[\da-fA-F]{2}|.)")
PAIRS = {"(": ")", "[": "]", "{": "}", "<": ">"}


def css_role(css, value, previous, previous_css):
    if css == "nt":
        if previous == "(":
            return "attribute"
        return "number" if value[0].isdigit() else "css-tag"
    if css in ("nc", "nn", "nd") or value in (".", "#", "::"):
        return "selector"
    if value == ":" and css == "o":
        return "plain"
    if value == ":" and (
        previous_css in ("nt", "nc", "nn") or previous in ("", ",", "]", "}", "*")
    ):
        return "selector"
    if value == "*" and previous in ("", "}", ",", ">", "+", "~"):
        return "html-tag"
    if (css == "k" and previous == "@") or value == "@":
        return "flow"
    if css == "n" and value == "system-ui":
        return "css-value"
    if css in ("k", "n"):
        return "attribute"
    if css == "kc" or (css == "mi" and value.startswith("#")):
        return "css-value"
    if css == "kt":
        return "number"
    if css == "nf":
        return "builtin"
    if value in (",", "/"):
        return "plain"


def bracket_style(stack, char, css):
    if char in PAIRS:
        stack.append(PAIRS[char])
        depth = len(stack) - 1
    elif stack and char == stack[-1]:
        stack.pop()
        depth = len(stack)
    else:
        return css
    return f"{css} bracket{depth % 3}"


def escaped_string(offset, value):
    start = 0
    for match in ESCAPE.finditer(value):
        if start < match.start():
            yield offset + start, "s", value[start : match.start()]
        yield offset + match.start(), "s escape", match[0]
        start = match.end()
    if start < len(value):
        yield offset + start, "s", value[start:]


def shell_role(css, value, previous, source, end):
    if (css == "kc" and previous == "[") or value == "|":
        return "operator"
    if value in ("&&", "||"):
        return "plain"
    if css == "nf" and not CALL.match(source, end):
        return "command"
    if css == "nb" and value in ("local", "export", "declare", "readonly"):
        return "literal"
    if css == "" and previous != "for":
        return "argument"


def python_tokens(source, stream):
    # Infer local names without importing or executing the lecture's Python code.
    brackets = []
    parameters = {}
    names = {}
    imports = {}
    lambda_params = set()
    lambda_depth = None
    lambda_body = False
    previous = ""
    line_start = indent = 0
    signature = importing = loop = module = False
    for offset, css, value in stream:
        if not value.strip() or css == "c" or (css and css.startswith("bc-")):
            if "\n" in value and not brackets:
                line_start = offset + value.rindex("\n") + 1
                importing = loop = False
                imports = {}
                lambda_params.clear()
                lambda_depth = None
            yield offset, css, value
            continue
        if line_start is not None:
            indent = offset - line_start
            line_start = None
            if parameters:
                parameters = {k: v for k, v in parameters.items() if v < indent}
        role = None
        if css in ("p", "s interpolation"):
            if lambda_depth == len(brackets):
                if value == ":":
                    lambda_body = True
                elif value in (")", "]", "}", ";") or (value == "," and lambda_body):
                    lambda_params.clear()
                    lambda_depth = None
            module = False
            if value == ")" and len(brackets) == 1:
                signature = False
            yield offset, bracket_style(brackets, value, css.split()[0]), value
            previous = value
            continue
        if css == "kn":
            importing = value == "import"
        elif css == "k" and value == "lambda":
            lambda_depth = len(brackets)
            lambda_body = False
        elif css == "k" and value in CONTROL["py"]:
            loop = loop or value == "for"
            role = "flow"
        elif css == "k" and value in ("in", "not", "and", "or", "is"):
            role = "flow" if value == "in" and loop else "literal"
            loop = False
        elif css == "nf" and previous == "def":
            signature = True
            names[value] = "function-name"
            if value.startswith("__") and value.endswith("__"):
                role = "builtin"
        elif css == "kc":
            role = "constant"
        elif css == "nb":
            if isinstance(vars(builtins).get(value), type):
                role = "type-name"
            elif value in ("self", "cls"):
                role = "variable"
            else:
                role = "function-name"
        elif css in ("o", "nn") and (
            value == "."
            or (value == "-" and source.startswith("->", offset))
            or (value == ">" and previous == "-")
        ):
            role = "plain"
        elif css in ("nn", "nc"):
            names[value] = "type-name"
            if previous == "from":
                imports = PY_IMPORT_ROLES.get(value, {})
        elif css == "nf" and previous != "." and names.get(value) == "type-name":
            role = "type-name"
        elif css == "n":
            if signature and len(brackets) == 1 and previous in ("(", ",", "*", "**"):
                parameters[value] = indent
            if (
                lambda_depth == len(brackets)
                and not lambda_body
                and previous in ("lambda", ",")
            ):
                lambda_params.add(value)
            argument = brackets and brackets[-1] == ")" and previous in ("(", ",")
            if (
                previous != "." and (value in parameters or value in lambda_params)
            ) or (argument and KEYWORD_ARG.match(source, offset + len(value))):
                role = "parameter"
            elif importing:
                role = "type-name" if value[0].isupper() else "function-name"
                role = imports.get(value, "constant" if value.isupper() else role)
                names[value] = role
            elif (
                previous == "."
                and source.startswith(".", offset + len(value))
                and module
            ):
                role = "type-name"
            elif previous != "." and value in names:
                role = names[value]
            elif value.isupper() or (
                previous == "." and module and value in PY_IMPORT_ROLES["math"]
            ):
                role = "constant"
        yield offset, f"{css} {role}" if role else css, value
        if value != ".":
            module = role == "type-name"
        previous = value


CS_ROUTES = {"Route", "HttpGet", "HttpPost", "HttpPut", "HttpDelete", "HttpPatch"}
CS_ARGUMENTS = {"mi": "number", "s": "argument", "o": "operator", "k": "storage"}


def csharp_attribute(offset, stream, brackets):
    yield offset, bracket_style(brackets, "[", "na"), "["
    depth = len(brackets)
    route = False
    for pos, css, part in stream:
        # A clipped route can contain a quoted ']' but no closing attribute bracket.
        if "\n" in part:
            del brackets[depth - 1 :]
            yield pos, css, part
            return
        if css == "p" and part in ("(", ")", "[", "]", "{", "}"):
            yield pos, bracket_style(brackets, part, "na"), part
            if len(brackets) < depth:
                return
        elif css in ("n", "nf") and len(brackets) == depth:
            route = part in CS_ROUTES
            yield pos, "na type-name", part
        elif css == "s" and route:
            for match in re.finditer(r"\[\w+\]|[{}]|[^\[{}]+|\[", part):
                role = "route" if match[0][0] in "[{}" else "argument"
                yield pos + match.start(), "na " + role, match[0]
        else:
            role = CS_ARGUMENTS.get(css, "plain")
            yield pos, "na " + role, part


def tokens_for(source, key):
    lexer = lexer_for(key)
    shell = isinstance(lexer, (BashLexer, BashSessionLexer, TcshLexer))
    stream = base_tokens(source, key, lexer, shell)
    js = key in {"js", "ts", "jsx", "tsx"}
    if key == "py":
        yield from python_tokens(source, stream)
        return
    if not (js or shell or key in {"cs", "css", "html", "json"}):
        yield from stream
        return
    control = CONTROL.get("js" if js else key, ())
    previous = previous_css = ""
    brackets = []
    generic_end = 0
    blocks = []
    bindings = dict.fromkeys(JS_GLOBALS, "constant") if js else {}
    block_depth = 0
    type_declaration = False
    object_colon = -1
    # shortcut: infer bindings within a snippet, use a language server for project-wide resolution.
    parameters = {}
    signature = None
    declaration = False
    for offset, css, value in stream:
        if key == "html" and css in ("js", "css"):
            for pos, style, part in tokens_for(value, css):
                yield offset + pos, style, part
            continue
        if not value.strip() or css == "c" or (css and css.startswith("bc-")):
            yield offset, css, value
            continue
        end = offset + len(value)
        # Pygments bundles qualified namespaces into one token.
        if key == "cs" and css == "nn" and "." in value:
            for part in re.finditer(r"[^.]+|\.", value):
                style = "nn operator" if part[0] == "." else "nn"
                yield offset + part.start(), style, part[0]
            previous, previous_css = value, css
            continue
        if (
            key == "cs"
            and value == "["
            and (css == "na" or (signature == len(brackets) and previous in ("(", ",")))
        ):
            # A parameter's type still starts after '(' or ',' past its attributes.
            yield from csharp_attribute(offset, stream, brackets)
            continue
        if (
            css == "s"
            and (js or key in ("cs", "json"))
            and "\\" in value
            and not value.startswith('@"')
        ):
            yield from escaped_string(offset, value)
            previous, previous_css = value, css
            continue
        # Pygments can group JSON separators or nested generic closers together.
        if (key == "json" and css == "p") or (
            offset < generic_end and value in ("<", ">", ">>")
        ):
            for i, char in enumerate(value):
                yield offset + i, bracket_style(brackets, char, css), char
            previous, previous_css = value, css
            continue
        if parameters and css == "p" and value in (";", "}", ")"):
            # A method body ends at }, an expression lambda at ; or the enclosing ).
            limit = len(brackets) - (value == "}")
            parameters = {k: v for k, v in parameters.items() if v < limit}
        if (
            css in ("p", "o")
            and value in ("(", ")", "[", "]", "{", "}")
            and key != "html"
        ):
            if value == "(" and (declaration or (js and ARROW.match(source, offset))):
                signature = len(brackets) + 1
            if js and value == "{":
                if type_declaration:
                    kind = "type"
                elif previous == "const":
                    kind = "destructure"
                elif previous in ("=", "(", "[", ",", ":", "return"):
                    kind = "object"
                else:
                    kind = "block"
                    block_depth += 1
                blocks.append((kind, {}))
                type_declaration = False
            if js and value == "}" and blocks:
                kind, saved = blocks.pop()
                if kind == "block":
                    block_depth -= 1
                for name, old in saved.items():
                    if old:
                        bindings[name] = old
                    else:
                        bindings.pop(name, None)
            if value == ")" and signature == len(brackets):
                signature = None
            yield offset, bracket_style(brackets, value, css), value
            previous, previous_css = value, css
            declaration = False
            continue

        role = None
        declaration = False
        if css == "k" and (value in control or shell and value.isalpha()):
            role = "flow"
        elif key == "cs" or js:
            if js and previous in ("interface", "type") and css == "n":
                type_declaration = True
            if js and value == ";":
                type_declaration = False
            if key == "cs" and value == "using" and CS_RESOURCE.match(source, end):
                role = "flow"
            elif key == "cs" and previous == "using" and value in ("static", "var"):
                role = "storage"
            elif key == "cs" and css == "p" and value == ".":
                role = "operator"
            elif js and offset == object_colon:
                role = "object-key"
            elif js and css == "p" and value in (".", ",", ";") and block_depth:
                role = "variable"
            elif js and css == "k" and value == "void" and previous == ":":
                role = "type-name"
            elif js and css == "k" and value in ("true", "false", "null"):
                role = "literal"
            elif key == "cs" and css == "k" and value in CS_CONTEXTUAL:
                role = "variable"
            elif js and css == "k" and value in JS_MODIFIERS:
                role = "literal"
            elif js and css == "p" and value == "=>":
                role = "storage"
            elif js and (
                (css == "k" and value == "this")
                or (
                    previous in (".", "?.")
                    and value in ("textContent", "innerHTML", "innerText")
                )
            ):
                role = "constant"
            elif css == "nf":
                declaration = (
                    previous == "function"
                    or previous_css in ("kt", "nc")
                    or previous == "void"
                    or previous[:1].isupper()
                )
            elif css in ("n", "nb", "kt"):
                if key in ("cs", "ts", "tsx") and (
                    generic := GENERIC.match(source, end, end + 256)
                ):
                    generic_end = generic.end()
                    role = (
                        "function-name"
                        if CALL.match(source, generic_end) and previous != "new"
                        else "type-name"
                    )
                elif js and css == "kt" and value[0].isdigit():
                    role = "number"
                elif css == "kt":
                    role = "type-name" if js else None
                elif ARROW_PARAMETER.match(source, end):
                    role = "parameter"
                    parameters[value] = len(brackets)
                elif signature == len(brackets) and (
                    js
                    and previous in ("(", ",")
                    or key == "cs"
                    and previous not in ("(", ",", "this", "ref", "out", "in", "=")
                ):
                    role = "parameter"
                    parameters[value] = len(brackets) - 1
                elif (previous not in (".", "?.") and value in parameters) or (
                    key == "cs"
                    and previous in ("(", ",")
                    and source.startswith(":", end)
                ):
                    role = "parameter"
                elif js and (
                    previous in ("const", "var", "let")
                    or (
                        blocks
                        and blocks[-1][0] == "destructure"
                        and previous in ("{", ",")
                    )
                ):
                    if ARROW_ASSIGNMENT.match(source, end):
                        role = "function-name"
                    elif previous not in ("var", "let"):
                        role = "constant"
                    # Destructured names belong to the block outside the braces.
                    scope = len(blocks) - (2 if previous in ("{", ",") else 1)
                    if scope >= 0:
                        blocks[scope][1].setdefault(value, bindings.get(value))
                    bindings[value] = role
                elif js and previous in ("{", ",", ";") and source.startswith(":", end):
                    if blocks and blocks[-1][0] == "object":
                        object_colon = end
                    role = "variable"
                elif js and previous not in (".", "?.") and value in bindings:
                    role = bindings[value]
                elif (
                    value[0].isupper()
                    and previous not in (".", "?.")
                    and (
                        js
                        or previous in CS_TYPE_PREFIX
                        or source.startswith(".", end)
                        or TYPE_DECLARATION.match(source, end)
                    )
                ):
                    role = "type-name"
        elif key == "html":
            if css == "p" and value in ("<", "/", ">"):
                role = "tag-mark"
            elif css == "s":
                role = "html-string"
            elif css == "o" and value == "=":
                role = "plain"
            elif css == "ni":
                role = "storage"
        elif key == "css":
            role = css_role(css, value, previous, previous_css)
        elif shell:
            role = shell_role(css, value, previous, source, end)
        previous, previous_css = value, css
        yield offset, f"{css or 'text'} {role}" if role else css, value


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
