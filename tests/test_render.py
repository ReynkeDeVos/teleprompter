import json
import re
import subprocess
import tempfile
import unittest
from html import unescape
from pathlib import Path

RENDERER = Path.cwd() / "renderer_tests"


def invoke(request, **kwargs):
    output = subprocess.check_output(
        [RENDERER],
        input=json.dumps(request) + "\n",
        encoding="utf-8",
        timeout=10,
        **kwargs,
    )
    return list(map(json.loads, output.splitlines()))


def render(source, ext, formatting=False, **kwargs):
    return invoke({"source": source, "ext": ext, "format": formatting}, **kwargs)[0][0]


def ranges(source, lang):
    # Use the same chunk boundaries as the reader.
    chunks = 0
    start = 0
    while start < len(source):
        end = start + 4096
        if end < len(source):
            end = source.rfind("\n", start + 2048, end) + 1 or end
        start = end
        chunks += 1
    request = {
        "page": 1,
        "window": [0, chunks],
        "blocks": [[0, lang, source]],
        "sections": [[0, 0, chunks]],
    }
    return iter(invoke(request)[-1][3])


def text(html):
    return unescape(re.sub(r"<[^>]*>", "", html))


class RendererTests(unittest.TestCase):
    def test_http_headers_with_and_without_request_line(self):
        for request in ("", "OPTIONS /posts\n", "GET /posts HTTP/1.1\n"):
            source = (
                request
                + "Origin: https://example.com\nAccess-Control-Request-Method: POST"
            )
            html = render(source, "http")
            self.assertEqual(text(html), source)
            self.assertIn('<span class="na">Origin</span>', html)
            self.assertIn('<span class="na">Access-Control-Request-Method</span>', html)
            self.assertIn("na", next(ranges(source, "http")))
            if request:
                self.assertIn(f'class="nf">{request.split()[0]}</span>', html)
                self.assertIn('class="nn">/posts</span>', html)

    def test_shell_commands_keep_arguments_and_tagged_comments_distinct(self):
        for lang in ("bash", "zsh", "csh", "console"):
            prefix = "$ " if lang == "console" else "# ! Demo\n  "
            source = prefix + 'curl -s "$HOST" | jq . && echo curl\n'
            html = render(source, lang)
            self.assertEqual(text(html), source)
            self.assertEqual(
                re.findall(r'class="nf command">([^<]+)', html), ["curl", "jq"]
            )
            self.assertIn('class="kc">-s</span>', html)
            self.assertEqual(next(ranges(source, lang)).count("nf command"), 2)
        self.assertIn('class="bc-alert"', render("# ! Demo", "bash"))

    def test_console_output_and_prompts_stay_on_their_lines(self):
        source = "output\n\n$ echo ok\nok\n"
        html = render(source, "console")
        self.assertIn(
            '<span class="go">output\n</span><span class="go">\n</span>', html
        )
        self.assertIn('<span class="gp">$ </span>', html)
        self.assertEqual(next(ranges(source, "console"))[:6], ["go", 0, 8, "gp", 8, 10])
        continued = "$ curl \\\n  --version\n"
        self.assertIn('class="kc">--version</span>', render(continued, "console"))
        self.assertIn("kc", next(ranges(continued, "console")))

    def test_shell_command_positions(self):
        source = 'if test -f x; then ls; fi\nfor x in a b; do cat "$x"; done\necho "$(curl -s x)"\nFOO=1 make build'
        html = render(source, "bash")
        self.assertEqual(
            re.findall(r'class="nf command">([^<]+)', html),
            ["ls", "cat", "curl", "make"],
        )

    def test_constructors_and_methods(self):
        for lang in ("cs", "ts", "js", "py"):
            source = ("" if lang == "py" else "new ") + "HttpClient().send()"
            html = render(source, lang)
            self.assertIn('class="nc">HttpClient</span>', html)
            self.assertIn('class="nf">send</span>', html)

    def test_snippets_and_files_share_call_and_comment_styles(self):
        for lang, ext, mark in (
            ("csharp", "cs", "//"),
            ("python", "py", "#"),
            ("typescript", "ts", "//"),
        ):
            source = f'{mark} Comment\n{mark} ? Why\napp.run("test")\n'
            standalone = render(source, ext)
            snippet = render(f"```{lang}\n{source}```", "md")
            self.assertIn(
                standalone, snippet.replace(f'data-lang="{lang}"', f'data-lang="{ext}"')
            )
            self.assertIn('class="nf">run</span>', snippet)
            self.assertIn('class="bc-question"', snippet)
            self.assertIn('class="c"', snippet)
            self.assertIn("nf", next(ranges(source, ext)))

    def test_vscode_roles_in_files_fences_and_viewport_ranges(self):
        cases = [
            (
                "py",
                r'print("apple" not in fruits, len(fruits), 3.14, True, "\n")',
                {
                    "print": "function-name",
                    "not": "literal",
                    "in": "literal",
                    "fruits": "n",
                    "len": "function-name",
                    "3.14": "mi",
                    "True": "constant",
                    r"\n": "se",
                },
            ),
            (
                "py",
                (
                    "class A: pass\nclass Point(A): pass\ndef first(points: list[Point]) -> Point:\n"
                    "    return sorted(points, key=lambda p: p.x)[0]"
                ),
                {
                    "A": "type-name",
                    "Point": "type-name",
                    "key": "parameter",
                    "p": "parameter",
                    "x": "n",
                },
            ),
            (
                "py",
                (
                    "from datetime import datetime\nfrom math import pi\n"
                    "from collections import deque\nprint(datetime.now(), deque([pi]))"
                ),
                {"datetime": "type-name", "pi": "constant", "deque": "type-name"},
            ),
            (
                "py",
                'from math import sqrt\ndef show(x: int) -> str:\n    return f"{sqrt(x)}"',
                {
                    "math": "nn",
                    "sqrt": "nf",
                    "x": "parameter",
                    "int": "type-name",
                    "->": "plain",
                    "{": "bracket0",
                    "}": "bracket0",
                },
            ),
            (
                "cs",
                (
                    "using BlogApi.Dtos.Posts;\nnamespace BlogApi.Tests;\n"
                    "class Tests {\n    [Fact]\n    void Check() {\n"
                    "        var results = new List<ValidationResult>();\n"
                    "        Validator.Check(validateAllProperties: true);\n    }\n}"
                ),
                {
                    "using": "k",
                    "BlogApi": "nn",
                    "Dtos": "nn",
                    "Tests": "nc",
                    ".": "operator",
                    "[": "bracket1",
                    "Fact": "type-name",
                    "]": "bracket1",
                    "results": "n",
                    "List": "type-name",
                    "<": "bracket2",
                    "validateAllProperties": "parameter",
                    "true": "k",
                },
            ),
            (
                "cs",
                (
                    'using System;\n\n[Route("api/[controller]")]\n[HttpGet("{id}")]\n'
                    "[Required, MaxLength(5)]\npublic string Title { get; set; }"
                ),
                {
                    "Route": "type-name",
                    "[controller]": "route",
                    "HttpGet": "type-name",
                    "id": "argument",
                    "MaxLength": "type-name",
                    "5": "number",
                    "public": "k",
                },
            ),
            (
                "cs",
                "public IActionResult Post([FromBody] TodoItem item) => Ok(item);",
                {"FromBody": "type-name", "TodoItem": "type-name", "item": "parameter"},
            ),
            (
                "cs",
                "using (var file = Open()) { if (file != null) return false; }",
                {"using": "flow", "if": "flow", "null": "k", "false": "k"},
            ),
            (
                "cs",
                'var group = app.MapGroup("/posts").AddEndpointFilter<Filter>();',
                {
                    "group": "variable",
                    "MapGroup": "nf",
                    "AddEndpointFilter": "function-name",
                    "Filter": "type-name",
                    "=": "o",
                },
            ),
            (
                "cs",
                'options.AddPolicy("name", ctx => Partition.Get(key: ctx.User ?? "guest"));',
                {
                    "ctx": "parameter",
                    "key": "parameter",
                    "Partition": "type-name",
                    "User": "n",
                    "??": "o",
                    "=>": "o",
                },
            ),
            (
                "js",
                'const title = document.querySelector("h1"); title.textContent = window.name;',
                {
                    "document": "constant",
                    "window": "constant",
                    "textContent": "constant",
                },
            ),
            (
                "js",
                "const values = [1]; for (const n of values) { console.log(n); }",
                {
                    "values": "constant",
                    "of": "literal",
                    "console": "constant",
                    "n": "constant",
                },
            ),
            (
                "ts",
                "const item = { price: 20 }; console.log(item.price);",
                {"item": "constant", ":": "object-key", "20": "number", "price": "n"},
            ),
            (
                "js",
                "const square = x => x * 2;",
                {
                    "square": "function-name",
                    "x": "parameter",
                    "=>": "storage",
                    "2": "mi",
                },
            ),
            (
                "ts",
                "function greet(user: User): string { return user.name; }",
                {
                    "greet": "nf",
                    "user": "parameter",
                    "User": "type-name",
                    "string": "type-name",
                    "return": "flow",
                },
            ),
            (
                "html",
                '<div id="a">&amp;</div>',
                {"div": "nt", "id": "na", '"a"': "html-string", "<": "tag-mark"},
            ),
            (
                "html",
                (
                    '<script src="a.js"></script><p>x</p><script>go()</script>'
                    "<style></style><b>y</b><style>body { color: red }</style>"
                ),
                {"p": "nt", "go": "nf", "b": "nt", "color": "attribute"},
            ),
            (
                "html",
                "<style>p { color: red }</style><script>const x = 1;</script>",
                {
                    "p": "css-tag",
                    "color": "attribute",
                    "red": "css-value",
                    "x": "constant",
                },
            ),
            (
                "css",
                "body {} :root {} *:focus {}",
                {":": "selector", "*": "html-tag"},
            ),
            (
                "css",
                ":root { font: 20px/1.6 system-ui, sans-serif; }",
                {"root": "selector", "/": "plain", "system-ui": "css-value"},
            ),
            (
                "css",
                ".card { width: 10px; color: #fff; }",
                {
                    "card": "selector",
                    "width": "attribute",
                    "px": "number",
                    "#fff": "css-value",
                },
            ),
            (
                "bash",
                'curl -s "$HOST" | echo ok',
                {"curl": "command", "-s": "kc", "$HOST": "shell-var", "echo": "nb"},
            ),
            (
                "json",
                r'{"key":"hi\n","values":[true, null, 2]}',
                {'"key"': "nt", r"\n": "escape", "true": "kc", "null": "kc", "2": "mi"},
            ),
        ]
        for lang, source, expected in cases:
            with self.subTest(lang=lang, source=source):
                html = render(source + "\n", lang)
                self.assertEqual(text(html), source + "\n")
                self.assertIn(html, render(f"```{lang}\n{source}\n```", "md"))
                runs = next(ranges(source, lang))
                roles = {
                    source[a:b]: style.split()[-1]
                    for style, a, b in zip(
                        runs[::3], runs[1::3], runs[2::3], strict=True
                    )
                }
                for token, role in expected.items():
                    self.assertEqual(roles.get(token), role, token)

    def test_bracket_depth_across_chunks_ignores_strings_and_comments(self):
        source = 'print("]", # )\n' + " " * 4200 + "[[0]])"
        first, last = ranges(source, "py")
        self.assertIn("p bracket0", first)
        self.assertEqual(
            last[::3],
            [
                "p bracket1",
                "p bracket2",
                "mi",
                "p bracket2",
                "p bracket1",
                "p bracket0",
            ],
        )
        html = render('{"x":[{},[]]}', "json")
        self.assertEqual(re.findall(r"bracket(\d)", html), list("01222210"))

    def test_method_parameters_do_not_leak_into_the_next_method(self):
        source = "void Map(App app) { app.Run(); }\nvoid Next() { app.Run(); }"
        html = render(source, "cs")
        self.assertEqual(html.count('class="n parameter">app'), 2)
        self.assertEqual(html.count('class="n">app'), 1)

    def test_scoped_names_and_f_string_brackets(self):
        source = "from settings import DEBUG\nclass A: pass\nif DEBUG: print(A)"
        html = render(source, "py")
        self.assertEqual(html.count('class="n constant">DEBUG'), 2)
        self.assertIn('class="n type-name">A', html)
        source = 'def show(x):\n    return f"{x!r}"\nx = 1\nprint(x)'
        html = render(source, "py")
        self.assertEqual(html.count('class="n parameter">x'), 2)
        self.assertEqual(html.count('class="n">x'), 2)
        self.assertIn('class="s bracket0">}', html)
        self.assertIn('class="p bracket0">(', html)
        for lang in ("js", "ts"):
            source = "const x = 1; { let x = 2; f(x); } f(x);"
            html = render(source, lang)
            self.assertEqual(html.count('class="n constant">x'), 2)
            self.assertEqual(html.count('class="n">x'), 2)

    def test_dense_json_keeps_every_record_with_bounded_markup(self):
        source = '[{"price":20},' + '{"price":30},' * 160000 + '"<last>&"]'
        html = render(source, "json")
        self.assertIn('data-lazy="json"', html)
        self.assertLess(html.count("<span"), 600)
        self.assertIn("nt", next(ranges(source, "json")))
        self.assertIn("&lt;last&gt;&amp;", html)
        self.assertEqual(text(html), source)
        self.assertLess(len(source) + 2 * len(html), 16 * 1024 * 1024)

    def test_lazy_markdown_keeps_fences_and_escapes_content(self):
        source = "```ts\nconst x = '<script>'\n```\n\n" * 800
        html = render(source + "```unknown\n<img>\n```", "md")
        self.assertEqual(html.count('data-lazy="ts"'), 800)
        self.assertEqual(html.count("<pre"), 801)
        self.assertNotRegex(html, r"<script|<img")
        self.assertIn("&lt;img&gt;", html)

    def test_long_tokens_do_not_swallow_following_code(self):
        for lang, token, style in [
            ("js", '"' + "a" * 2000 + '"', "s"),
            ("cs", '@"' + "a" * 2000 + '"', "s"),
            ("c", "/*" + "long comment content\n" * 100 + "*/", "c"),
            ("cpp", "/*" + "long comment content\n" * 100 + "*/", "c"),
        ]:
            with self.subTest(lang=lang):
                source = token + ";\nint x = 42;"
                html = render(source, lang)
                self.assertEqual(text(html), source)
                self.assertNotIn('class="err"', html)
                self.assertIn('class="mi">42</span>', html)
                runs = next(ranges(source, lang))
                self.assertEqual(runs[:3], [style, 0, len(token)])
                self.assertIn("mi", runs)
        first, last = ranges('"' + "a" * 6000 + '"; let x = 42;', "js")
        self.assertEqual(first, ["s", 0, 4096])
        self.assertEqual(last[:3], ["s", 0, 1906])
        self.assertIn("mi", last)

    def test_fenced_tabs_survive_copy_and_formatting(self):
        snippet = "\t\n\tif ready:\n\t\tprint(1)\n\t  \n"
        source = "```py\n" + snippet + "```"
        self.assertEqual(text(render(source, "md")), snippet + "\n")
        with tempfile.TemporaryDirectory() as folder:
            tool = Path(folder) / "ruff"
            tool.write_text('#!/bin/sh\n/bin/cat > "$PATH/input"\n')
            tool.chmod(0o700)
            render(source, "md", True, env={"PATH": folder})
            self.assertEqual((Path(folder) / "input").read_text(), snippet)

    def test_escaped_pipes_in_table_code(self):
        html = render("outside `a\\|b`\n\n| title |\n|---|\n| `a\\|b` |", "md")
        self.assertIn("<code>a\\|b</code>", html)
        self.assertIn("<td><code>a|b</code></td>", html)

    def test_table_after_paragraph_keeps_code_blocks_literal(self):
        table = "| A | B |\n|:---|---:|\n| 1 | 2 |\n"
        source = f"Intro\n{table}\n```text\nIntro\n{table}```\n\nNext\n{table}"
        html = render(source, "md")
        self.assertEqual(html.count("<table>"), 2)
        self.assertIn("<p>Intro</p>\n<table>", html)
        self.assertIn('<td style="text-align:right">2</td>', html)
        self.assertIn(f"<pre><code>Intro\n{table}</code></pre>", html)
        self.assertNotIn("<table>", render("Intro\n| A | B |\n|---|\n", "md"))
        self.assertNotIn("<table>", render("Intro\nA | B\n---|---**text**", "md"))
        self.assertIn("<td>---</td>", render("Intro\nA | B\n---|---\n---|---", "md"))

    def test_multiline_code_in_chapter_title(self):
        html = render("Run `cmd\n  --help`\n---\n", "md")
        self.assertIn("<h2>Run <code>cmd   --help</code></h2>", html)

    def test_code_after_tight_list_text(self):
        html = render("- Demo\n  ```text\n  value\n  ```", "md")
        self.assertIn("<li>Demo<pre><code>value\n</code></pre>", html)

    def test_standard_types_and_builtins_match_whole_names(self):
        for lang in ("c", "cpp"):
            html = render("size_t n; wchar_t a; uint64_t b; size_t_extra = 1;", lang)
            for name in ("size_t", "wchar_t", "uint64_t"):
                self.assertIn(f'class="kt">{name}</span>', html)
            self.assertIn('class="n">size_t_extra</span>', html)
        self.assertIn('class="nb">strlen</span>', render("<?php strlen($x);", "php"))

    def test_yaml_indent_ends_scalars_and_resumes_mapping_keys(self):
        source = (
            "name: demo\non: push\njobs:\n  - name: test\n    run: |\n"
            "      example: inside\n    next: value\nlast: ok\n"
        )
        for lang in ("yaml", "yml"):
            html = render(source, lang)
            self.assertEqual(text(html), source)
            self.assertEqual(
                re.findall(r'class="nt">([^<]+)', html),
                ["name", "on", "jobs", "name", "run", "next", "last"],
            )
            self.assertIn('class="nc">example: inside</span>', html)
            self.assertEqual(next(ranges(source, lang)).count("nt"), 7)

    def test_multiline_ranges_and_utf16_offsets(self):
        source = "/* ! " + "x" * 9000 + ' */\nlet x = "😀";'
        first, middle, last = ranges(source, "js")
        self.assertEqual(first, ["c", 0, 3, "bc-alert", 3, 4096])
        self.assertEqual(middle, ["bc-alert", 0, 4096])
        self.assertEqual(last[:6], ["bc-alert", 0, 814, "c", 814, 816])
        self.assertEqual(last[-6:], ["s", 825, 829, "p", 829, 830])
        source = '{"' + "k" * 6000 + '":42}'
        first, last = ranges(source, "json")
        self.assertEqual(first[-3:], ["nt", 1, 4096])
        self.assertEqual(last[:3], ["nt", 0, 1907])
        self.assertIn("mi", last)

    def test_csharp_fences_share_one_process_and_fallback_per_snippet(self):
        source = "```cs\nx\n```\n```csharp\ny\n```\n```cs\na\x03b\n```"
        with tempfile.TemporaryDirectory() as folder:
            tool = Path(folder) / "csharpier"
            tool.write_text(
                "#!/bin/sh\n"
                'echo "$@" >> "$PATH/args"\n'
                '/bin/cat >> "$PATH/input"\n'
                "printf 'formatted\\n\\003\\003'\nexit 1\n"
            )
            tool.chmod(0o700)
            html = render(source, "mdx", True, env={"PATH": folder})
            self.assertEqual((Path(folder) / "args").read_text(), "pipe-files\n")
            self.assertEqual(
                (Path(folder) / "input").read_text(),
                "/s0.cs\x03x\n\x03/s1.cs\x03y\n\x03",
            )
        self.assertIn("formatted", text(html))
        self.assertIn("y", text(html))
        self.assertIn("a\x03b", text(html))

    def test_viewport_corrects_distant_jump_using_full_lexer_state(self):
        source = "/* ! start\n" + "let x = 1;\n" * 1400 + "*/"
        request = {
            "page": 7,
            "window": [2, 3],
            "blocks": [[0, "js", source]],
            "sections": [[0, 2, 3]],
        }
        local, exact = invoke(request)
        self.assertEqual(local[:3], [7, 2, 3])
        self.assertIn("mi", local[3][0])
        self.assertEqual(exact, [7, 2, 3, [list(ranges(source, "js"))[2]]])
        self.assertEqual(exact[3][0][0], "bc-alert")

    def test_isolated_stdin_to_fragment(self):
        html = render('{"Hello 👋":"<b>"}', "json")
        self.assertTrue(html.startswith('<pre data-lang="json"><code>'))
        self.assertIn('class="nt"', html)
        self.assertNotIn("<b>", html)
        self.assertEqual(text(html), '{"Hello 👋":"<b>"}')

    def test_markdown_preserves_literal_text_and_incomplete_examples(self):
        html = render("~keep~ ~~remove~~ ![**alt**](file:///img) [x](file:///a)", "md")
        self.assertEqual(html, "<p>~keep~ <s>remove</s> **alt** [x](file:///a)</p>\n")
        self.assertEqual(text(render("```py\nprint(42)", "md")), "print(42)\n")
        self.assertEqual(text(render("```py\nprint(42)\n```", "md")), "print(42)\n\n")
        nested = render("````markdown\n```python\n# ? why\n```\n````", "md")
        self.assertIn('class="bc-question"', nested)

    def test_nested_markdown_resolves_inner_lexers_before_styling(self):
        for snippet, style, value in [
            ("```python title\nprint(1)\n```", "nb", "print"),
            ("```cs\nvoid Run() {}\n```", "k", "void"),
            ("```html\n<script>const x = 1;</script>\n```", "k", "const"),
            (
                '```http\nPOST /api HTTP/1.1\nContent-Type: application/json\n\n{"a": 42}\n```',
                "mi",
                "42",
            ),
            (
                "```http\nHTTP/1.1 200 OK\ncontent-type: text/html; charset=utf-8\n\n<b>Hi</b>\n```",
                "nt",
                "b",
            ),
            ("```console\n$ echo hi\n```", "nb", "echo"),
            ("- - **nested**", "gs", "**nested**"),
        ]:
            with self.subTest(snippet=snippet):
                html = render(f"````markdown\n{snippet}\n````", "md")
                self.assertIn(f'<span class="{style}">{value}</span>', html)
                runs = next(ranges(snippet + "\n", "md"))
                start = snippet.index(value)
                self.assertIn(
                    (style, start, start + len(value)),
                    zip(runs[::3], runs[1::3], runs[2::3]),
                )

    def test_clipped_attribute_resumes_without_empty_highlights(self):
        source = '[Route("api/[controller]"\nint x = 1;\n'
        html = render(source, "cs")
        self.assertNotIn('class=""', html)
        self.assertIn('\n<span class="kt">int</span>', html)
        self.assertNotIn("", next(ranges(source, "cs")))

    def test_viewport_merges_adjacent_tokens_across_unicode_offsets(self):
        source = 'def f(x: str) -> str: return "😀"'
        runs = next(ranges(source, "py"))
        index = runs.index("o plain")
        self.assertEqual(runs[index + 1 : index + 3], [14, 16])
        self.assertEqual(runs[-1], len(source) + 1)

    def test_offline_markdown(self):
        html = render(
            "# ~~Old~~\n\n|A|B|\n|---|---|\n|1|2|\n\n"
            "<script>alert(1)</script>\n\n"
            "![Image](https://example.com/a) [File](file:///etc/passwd) [Text](https://example.com/)\n\n"
            '```x"><img\n<unsafe>\n```\n',
            "md",
        )
        self.assertIn("<h1><s>Old</s></h1>", html)
        self.assertIn("<table>", html)
        self.assertIn("Image", html)
        self.assertIn('href="https://example.com/"', html)
        self.assertIn('target="_blank" rel="noopener noreferrer">Text</a>', html)
        self.assertIn("&lt;unsafe&gt;", html)
        self.assertNotRegex(html, r"<script|<img|src=|https://example.com/a")
        self.assertEqual(html.count("href="), 1)
        self.assertIn("&lt;Widget", render("# Demo\n\n<Widget />", "mdx"))

    def test_only_web_links_are_actionable(self):
        html = render(
            "[**Demo**](http://localhost:5000/a?b=1&c=2#x) <https://example.com> "
            "[local](./a.md) [mail](mailto:a@example.com) [file](file:///a) "
            "[blocked](javascript:alert(1)) `<https://example.org>`",
            "md",
        )
        self.assertEqual(html.count("href="), 2)
        self.assertIn('href="http://localhost:5000/a?b=1&amp;c=2#x"', html)
        self.assertIn("<strong>Demo</strong></a>", html)
        self.assertIn('href="https://example.com"', html)
        quoted = render('[query](https://example.com/?q=%3A"one")', "md")
        self.assertIn('href="https://example.com/?q=%3A%22one%22"', quoted)

    def test_only_real_comments_get_tags(self):
        for lang, mark in [
            ("python", "#"),
            ("js", "//"),
            ("typescript", "//"),
            ("cs", "//"),
        ]:
            with self.subTest(lang=lang):
                source = f'"{mark} ! string"\n{mark} TODOish: no\n{mark} ! yes'
                html = render(source, lang)
                self.assertEqual(html.count("bc-"), 1)
                self.assertIn(
                    f'class="c">{mark} </span><span class="bc-alert">! yes', html
                )
                self.assertEqual(text(html), source)

    def test_double_comment_needs_a_space_after_each_slash_pair(self):
        for lang in ("cs", "js", "ts"):
            source = "// // dsf"
            self.assertEqual(next(ranges(source, lang)), ["c", 0, 3, "bc-strike", 3, 9])
            self.assertIn('class="bc-strike">// dsf</span>', render(source, lang))
            for plain in (
                "//// dsf",
                "// //",
                "// //dsf",
                "// //:dsf",
                "//\t// dsf",
                '"// // dsf"',
            ):
                self.assertNotIn("bc-strike", render(plain, lang), plain)

    def test_fenced_tags_and_aliases(self):
        html = render(
            "```ts title\n// # Title\n// ? Why\n// // old\n// * Good\n"
            "// To-Do: later\n// BUG: error\n// hack: temp\n// FIX-ME: now\n```",
            "md",
        )
        self.assertIn('<pre data-lang="ts"><code>', html)
        self.assertEqual(html.count('<span class="c">// </span>'), 8)
        self.assertIn('<span class="bc-strike">// old', html)
        self.assertEqual(
            re.findall(r'class="bc-(\w+)"', html),
            [
                "heading",
                "question",
                "strike",
                "highlight",
                "todo",
                "bug",
                "hack",
                "fix",
            ],
        )

    def test_only_recognized_snippets_get_the_code_font(self):
        for lang in (
            "CS",
            "Csharp",
            "C#",
            "js",
            "JavaScript",
            "ts",
            "TypeScript",
            "Python",
            "py",
            "rust",
        ):
            with self.subTest(lang=lang):
                self.assertIn("data-lang=", render(f"```{lang}\nx\n```", "md"))
                self.assertIn("data-lang=", render("x", lang))
        for lang in ("", "text", "txt", "md", "Markdown", "mdx", "unknown-language"):
            with self.subTest(lang=lang):
                self.assertNotIn(
                    "data-lang=",
                    render(f"`inline`\n\n    indented\n\n```{lang}\nx\n```", "md"),
                )
        self.assertNotIn("data-lang=", render("plain", "txt"))

    def test_html_and_css_examples_stay_source_inside_markdown(self):
        html = render(
            "```html\n<!-- ! note -->\n<h1>Title</h1>\n```\n\n"
            "```css\n/* ? question */\np { color: red }\n```",
            "md",
        )
        self.assertIn("bc-alert", html)
        self.assertIn("bc-question", html)
        self.assertNotIn("<h1>", html)

    def test_formatting_opt_in_and_fallback(self):
        source = "x=1"
        with tempfile.TemporaryDirectory() as folder:
            env = {"PATH": folder}
            tool = Path(folder) / "ruff"
            self.assertEqual(text(render(source, "py", True, env=env)), source)
            for action in ["echo bad; exit 1", "exec /bin/sleep 6", "echo 'x = 1'"]:
                tool.write_text(
                    '#!/bin/sh\necho "$PWD $@" > "$PATH/args"\n' + action + "\n"
                )
                tool.chmod(0o700)
                if action.startswith("echo 'x"):
                    expected = "x = 1\n"
                else:
                    expected = source
                self.assertEqual(text(render(source, "py", True, env=env)), expected)
                self.assertEqual(
                    (Path(folder) / "args").read_text(), "/ format --isolated -\n"
                )
            (Path(folder) / "args").unlink()
            self.assertEqual(text(render(source, "py", env=env)), source)
            self.assertFalse((Path(folder) / "args").exists())


if __name__ == "__main__":
    unittest.main()
