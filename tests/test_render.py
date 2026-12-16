import json
import re
import runpy
import subprocess
import unittest
from html import unescape
from pathlib import Path
from unittest.mock import patch

SCRIPT = Path(__file__).resolve().parents[1] / "src/render.py"
renderer = runpy.run_path(str(SCRIPT))
render = renderer["render"]
ranges = renderer["ranges"]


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
            self.assertEqual(re.findall(r'class="nf">([^<]+)', html), ["curl", "jq"])
            self.assertIn('class="kc">-s</span>', html)
            self.assertEqual(next(ranges(source, lang)).count("nf"), 2)
        self.assertIn('class="bc-alert"', render("# ! Demo", "bash"))

    def test_shell_command_positions(self):
        source = 'if test -f x; then ls; fi\nfor x in a b; do cat "$x"; done\necho "$(curl -s x)"\nFOO=1 make build'
        html = render(source, "bash")
        self.assertEqual(
            re.findall(r'class="nf">([^<]+)', html), ["ls", "cat", "curl", "make"]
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

    def test_multiline_ranges_and_utf16_offsets(self):
        source = "/* ! " + "x" * 9000 + ' */\nlet x = "😀";'
        first, middle, last = ranges(source, "js")
        self.assertEqual(first, ["bc-alert", 0, 4096])
        self.assertEqual(middle, first)
        self.assertEqual(last[:3], ["bc-alert", 0, 816])
        self.assertEqual(last[-6:], ["s", 825, 829, "p", 829, 830])
        source = '{"' + "k" * 6000 + '":42}'
        first, last = ranges(source, "json")
        self.assertEqual(first[-3:], ["nt", 1, 4096])
        self.assertEqual(last[:3], ["nt", 0, 1907])
        self.assertIn("mi", last)

    def test_csharp_fences_share_one_process_and_fallback_per_snippet(self):
        source = "```cs\nx\n```\n```csharp\ny\n```\n```cs\na\x03b\n```"
        with patch("subprocess.run") as run:
            run.side_effect = [
                FileNotFoundError(),
                subprocess.CompletedProcess([], 1, "formatted\n\x03\x03"),
            ]
            html = render(source, "mdx", True)
        self.assertEqual(run.call_count, 2)
        self.assertEqual(run.call_args.args[0], ["csharpier", "pipe-files"])
        self.assertEqual(
            run.call_args.kwargs["input"], "/s0.cs\x03x\n\x03/s1.cs\x03y\n\x03"
        )
        self.assertIn("formatted", text(html))
        self.assertIn("y", text(html))
        self.assertIn("a\x03b", text(html))

    def test_worker_corrects_distant_jump_using_full_lexer_state(self):
        source = "/* ! start\n" + "let x = 1;\n" * 1400 + "*/"
        request = {
            "page": 7,
            "window": [2, 3],
            "blocks": [[0, "js", source]],
            "sections": [[0, 2, 3]],
        }
        output = subprocess.check_output(
            ["/usr/bin/python", "-I", "-c", SCRIPT.read_text(), "--worker"],
            input=json.dumps(request) + "\n",
            encoding="utf-8",
            timeout=10,
        )
        local, exact = map(json.loads, output.splitlines())
        self.assertEqual(local[:3], [7, 2, 3])
        self.assertIn("mi", local[3][0])
        self.assertEqual(exact, [7, 2, 3, [list(ranges(source, "js"))[2]]])
        self.assertEqual(exact[3][0][0], "bc-alert")

    def test_isolated_stdin_to_fragment(self):
        html = subprocess.check_output(
            ["/usr/bin/python", "-I", "-c", SCRIPT.read_text(), "json"],
            input='{"Hello 👋":"<b>"}',
            encoding="utf-8",
        )
        self.assertTrue(html.startswith('<pre data-lang="json"><code>'))
        self.assertIn('class="nt"', html)
        self.assertNotIn("<b>", html)
        self.assertEqual(text(html), '{"Hello 👋":"<b>"}')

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
                self.assertIn('class="bc-alert"', html)
                self.assertEqual(text(html), source)

    def test_fenced_tags_and_aliases(self):
        html = render(
            "```ts title\n// # Title\n// ? Why\n// // old\n// * Good\n"
            "// To-Do: later\n// BUG: error\n// hack: temp\n// FIX-ME: now\n```",
            "md",
        )
        self.assertIn('<pre data-lang="ts"><code>', html)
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
        with patch("subprocess.run") as run:
            self.assertEqual(text(render(source, "py")), source)
            run.assert_not_called()
            for error in [
                FileNotFoundError(),
                subprocess.TimeoutExpired("ruff", 4),
                subprocess.CalledProcessError(1, "ruff"),
            ]:
                run.side_effect = error
                self.assertEqual(text(render(source, "py", True)), source)
                self.assertEqual(run.call_args.kwargs["cwd"], "/")
                self.assertIn("--isolated", run.call_args.args[0])


if __name__ == "__main__":
    unittest.main()
