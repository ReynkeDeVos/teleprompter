# Teleprompter handbook

Teleprompter is a read-only Markdown and source code viewer for live coding on Omarchy. Keep your notes on your own screen while you share your editor with the class.

## Installation

You need CMake 3.21 or later, a C++17 compiler, Qt 6.9 or later with Quick, SVG, WebEngine and D-Bus, a desktop portal, MD4C 0.6 or later and PCRE2. The renderer tests also use Python 3 with its standard library.

On Arch Linux, install the dependencies with pacman.

```sh
sudo pacman -S --needed base-devel cmake qt6-declarative qt6-webengine qt6-svg qt6-wayland xdg-desktop-portal md4c pcre2 python
```

From the repository root, build and test the app, try the sample lesson, then install it for your user account.

```sh
bin/test
./build/teleprompter examples/01-Functions.md
cmake --install build --prefix "$HOME/.local"
```

## Opening a lesson

Launch **Teleprompter** from the app launcher, drag a folder into the window, or pass files and folders on the command line.

```sh
teleprompter
teleprompter ~/Lectures
teleprompter "Week 1/Basics.md" Examples/filter.py "Week 1/Exercise.md"
```

The first launch opens a sample lesson. After that, Teleprompter restores your tabs in order, including each tab’s folder, zoom, reading position and chapter panel. Files passed on the command line open in new tabs next to the restored ones. If the active file is missing, the first available tab opens. If no tabs remain, the last available folder stays open.

Each file opens in its own tab. Select the file again in the tree to return to that tab. Use **Ctrl+O** or drag and drop to open several files at once. The tab strip appears when you have at least two files open. Scroll through it with the arrows or mouse wheel. Click × or middle-click a tab to close it.

New tabs start at 100% zoom. **Ctrl+0** resets only the active tab. When you save a file in another editor, Teleprompter reloads it. For Markdown, it remembers the visible block and your offset within it. Edits can shift that position.

## Reading and presenting

- When you resize the window, adjust a sidebar or zoom, Teleprompter keeps the passage at the top in view. In Markdown and source files, the same word can move along the top line as the text wraps.
- Press **Z** to switch between a pinned toolbar and Zen mode. In Zen mode, the toolbar hides 1.8 seconds after the pointer leaves it. Move the pointer to the top edge to reveal it. Scrolling keeps it hidden. Teleprompter remembers your choice.
- Press **Ctrl+Shift+B** or click the chapters button to the left of the zoom controls. Select a heading to jump there. In narrow windows and full screen, the panel closes after you pick a chapter.
- The chapter list highlights the current section and scrolls only when needed to keep it in view. Long titles end with an ellipsis so chapter and step numbers at the start stay visible.
- Press **Ctrl+B** to toggle the file tree independently. When you switch tabs, the tree expands and scrolls to the active file. In full screen, it overlays the document and closes when you select a file.
- Drag the inner edge of either sidebar to resize it. Teleprompter remembers the two widths separately.
- Hover over a toolbar icon for half a second to see its action and keyboard shortcut.
- Drag across any number of lines and press **Ctrl+C** or **⌘C** to copy them. To copy an entire Markdown code block, hover over it and click the copy icon in the top right. A check mark confirms that the clipboard contains the displayed code, including indentation.

## Syntax highlighting in Markdown

Add a language name after the opening backticks of a code block. For example, this Python snippet highlights the function and marks a question for the class.

````markdown
```python
# ? When does discount run?
print(list(map(discount, prices)))
```
````

Teleprompter recognizes all nine default **Better Comments Next** categories inside actual comments. Put a space between the comment delimiter and the tag, then another before the text. Examples include `# ! Warning`, `// ? Why?`, `// * Key idea`, `// TODO: Compare results`, `/* ! Color */` and `<!-- ? Which rule wins? -->`. Tag colors work locally without VS Code or extension settings.

In `// // text`, strikethrough starts at the second pair of slashes. Both pairs need a space after them. `//// text`, `// //text` and `// //` stay regular comments.

Try `python`, `csharp`, `javascript`, `typescript`, `bash`, `http`, `json`, `html` or `css`. You can also open source files directly. Teleprompter reads UTF-8 text files up to 2 MiB. Markdown supports headings, emphasis, tables, block quotes and code blocks.

In large documents, you can search the full text as soon as the preview opens. Teleprompter highlights code on screen and one screen above and below it. Colors may settle briefly after a long jump, especially inside multiline comments. Comments highlighted this way retain their colors but lose bold and italic styling. Markdown **bold** and *italics* work at any document size.

## Reading settings

Click the sliders in the top right. Hover over a theme or font, or use the arrow keys, to preview it in your document. Click or press Enter to save, or Esc to cancel. Theme and font choices apply to all tabs and persist across restarts.

### Themes

**Omarchy · Auto** follows the desktop theme. Under **Omarchy themes**, choose a theme for Teleprompter alone. Custom themes appear if they include or reference a VS Code theme. If your choice disappears, Teleprompter returns to the desktop theme.

Teleprompter looks for the color variant named in Omarchy’s `vscode.json` in locally installed VS Code, Insiders, VSCodium or Cursor extensions. It falls back to Omarchy’s generated VS Code theme or its template with the current palette. It adjusts low-contrast syntax colors toward the text color. It never installs or runs extensions.

**VS Code · Dark 2026** and **VS Code · Light 2026** use the editor colors from VS Code 1.151, including inherited syntax colors and three levels of bracket colors. The same rules apply to Markdown code blocks and standalone files. Dark themes use the default Better Comments Next tag colors. Light themes adjust them for contrast. Teleprompter uses bundled [Pygments syntax rules](src/lexers/LICENSE) and the surrounding code to identify names. Some session and template formats use the underlying language’s colors. Parameters, types and other symbols that VS Code resolves through a language server can look different, especially in short snippets.

File tree icons come from Material Icon Theme 5.41.0 ([license](src/material/LICENSE.txt)).

### Fonts

Open **Fonts…** to search installed fonts separately for **Text** and **Code**. The code font applies to source files and fenced blocks with a recognized language. Inline code, unlabeled blocks and plain text or Markdown examples keep their existing font. Choose **Default** to reset either font. At 100% zoom, Markdown uses a 14 px base size and 1.6 line spacing.

### Optional formatting

**Format preview** is off by default. To use it, put the tools you need on your `PATH`. Oxfmt handles Markdown, JavaScript, TypeScript, JSON, HTML and CSS. Ruff handles Python and CSharpier handles C#.

The preview appears immediately. Each formatter receives a copy through standard input. Your files stay untouched. Teleprompter waits for active searches and selections to end before replacing the preview. Incomplete examples, missing tools or the four-second limit per document can leave sections in their original format. No linters run.

## Links and HTML

Hover over a web link to see its destination in the bottom left. **Ctrl+click** or **⌘+click** opens HTTP and HTTPS links in your default browser. A plain click keeps you in the document.

Markdown displays embedded HTML as text and images as alt text. Standalone HTML files open as static pages with local stylesheets, images and fonts inside the open folder. Scripts and network requests are disabled. CSS files open as highlighted source code. Try the [CSS cascade example](examples/Code/index.html).

## Keyboard shortcuts

Standard and Vim shortcuts work side by side. Uppercase Vim letters mean Shift plus the letter. Presentation remotes that send page or arrow keys work like a keyboard.

| Keys | Action |
| --- | --- |
| Ctrl+O / Ctrl+Shift+O | Open files / a folder |
| Hold Alt | Show the numbers of the first nine tabs |
| Alt+1 through Alt+9 | Select a tab by position |
| Ctrl+Tab / Ctrl+Shift+Tab | Next / previous tab |
| Alt+PgUp / Alt+PgDn | Scroll the tab strip left or right |
| Ctrl+PgUp / Ctrl+PgDn, `H` / `L` or `[b` / `]b` | Previous / next tab |
| Ctrl+W | Close the active tab |
| Ctrl+B | Toggle the file tree |
| Ctrl+Shift+B | Toggle chapters |
| Alt+← / Alt+→ | Move the file tree edge left or right |
| Alt+Shift+← / Alt+Shift+→ | Move the chapter panel edge left or right |
| Ctrl+C or ⌘C | Copy the selection |
| F6 | Switch focus between the file tree and document |
| Ctrl+Shift+E or Ctrl+H | Focus the file tree |
| Ctrl+L | Focus the document |
| Arrow keys or `h j k l` in the tree | Navigate and expand or collapse folders. Press `l` or Enter to open a file |
| Ctrl+F or `/` | Find in the document |
| F3 / Shift+F3 or `n` / `N` | Next / previous match |
| Z | Toggle Zen mode |
| Ctrl+, | Open reading settings |
| F11 | Toggle full screen |
| Esc | Clear search highlights, close a panel or leave full screen |
| Ctrl+Plus / Ctrl+Minus / Ctrl+0 | Zoom in / out / reset |
| Ctrl+mouse wheel | Zoom. Over the zoom percentage, use the wheel alone |
| ↓ / ↑ or `j` / `k` | Scroll down / up |
| Ctrl+D / Ctrl+U | Half a page down / up |
| Space, PgDn or → | Next page |
| Shift+Space, PgUp or ← | Previous page |
| Home / End or `gg` / `G` | Start / end of document |
| Ctrl+Shift+V | Toggle HTML page and source |
| Ctrl+R | Reload |
| F1 | Show keyboard shortcuts |
| Q or Ctrl+Q | Quit |

When you search with `/`, Enter accepts the match and returns focus to the document. Use `n` and `N` to move between matches and Esc to clear highlights. With **Ctrl+F**, Enter goes to the next match and Shift+Enter goes to the previous one.
