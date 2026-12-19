# Teleprompter

<!-- impeccable:product-schema 1 -->

## Users

Lecturers who teach by writing code live. Only the lecturer sees Teleprompter. Students follow the code the lecturer writes in VS Code.

## Product Purpose

Keep a prepared script readable alongside the code being taught. The lecturer can read a formatted snippet in context, consult a complete example to see where the demonstration should go next, then resume at the same passage.

## Positioning

Teleprompter keeps spoken notes, teaching cues and reference implementations together in a separate read-only window. A lecturer can check the intended solution privately while students watch the demonstration unfold in the editor.

## Operating Context

The app runs on the lecturer’s own Omarchy desktop. Open a local Markdown file or lecture folder, move through the script manually, and use the file tree or tabs to consult examples. VS Code is the lecturer’s live coding tool. Teleprompter works independently of it.

## Capabilities and Constraints

- Preview UTF-8 text files up to 2 MiB. Render Markdown, highlight source code and distinguish tagged comments from ordinary syntax.
- Keep each tab’s folder, zoom and reading position across switches and restarts. Edits in another application reload the preview and can shift the saved passage.
- Leave teaching files untouched. Optional formatting works on an in-memory copy. Standalone HTML previews allow local assets within the opened folder and disable page scripts and network requests.

## Stack

Qt Quick provides the native desktop window and controls. Qt WebEngine displays the document. C++ worker threads render Markdown with MD4C and highlight code with PCRE2 and bundled Pygments rules.

## Evidence on Hand

- [Functions as values](examples/01-Functions.md) pairs a script with teaching cues, a live demonstration and examples in several languages.
- [Filtering with predicates](examples/02-Filter.md) and [the Python example](examples/Code/filter.py) exercise the switch from narration to reference code.
- [The HTML example](examples/Code/index.html) and [its stylesheet](examples/Code/style.css) demonstrate the local page preview.
- [The desktop screenshot](preview.png) shows a lecture with several open tabs.

## Product Principles

1. Keep the script and reference solutions on the lecturer’s display.
2. Let the lecturer set the pace and decide when to switch examples.
3. Preserve the reading position so the lecturer can resume mid-explanation.
4. Keep teaching cues legible alongside syntax and preserve the original files.

## Accessibility & Inclusion

Support mouse, keyboard and presenters that send arrow or page keys. Keep keyboard focus visible, allow separate text and code fonts, and let the lecturer adjust zoom for each file. Keep the interface in English regardless of the desktop language.
