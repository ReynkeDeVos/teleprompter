---
name: Teleprompter
description: A private reading window for live coding lectures.
colors:
  fallback-accent: "#FFD60A"
  fallback-page: "#0e0e10"
  fallback-text: "#e6e6e9"
  dark-accent: "#48A0C7"
  dark-page: "#121314"
  dark-text: "#BBBEBF"
  dark-controls: "#bfbfbf"
  dark-sidebar: "#191a1b"
  dark-code: "#242526"
  light-accent: "#0069cc"
  light-page: "#ffffff"
  light-text: "#202020"
  light-sidebar: "#fafafd"
  light-code: "#ececec"
typography:
  body:
    fontFamily: '-apple-system, BlinkMacSystemFont, "Segoe WPC", "Segoe UI", system-ui, Ubuntu, "Droid Sans", sans-serif'
    fontSize: "14px"
    lineHeight: 1.6
  title: {fontSize: "2em", fontWeight: 600, lineHeight: 1.25}
  section: {fontSize: "1.5em", fontWeight: 600, lineHeight: 1.25}
  code:
    fontFamily: '"JetBrainsMono NF", "JetBrainsMono Nerd Font", "GeistMono NF", "Droid Sans Mono", monospace'
    fontSize: "1em"
    lineHeight: 1.357
  label: {fontFamily: Inter, fontSize: "14px"}
  tab: {fontFamily: Inter, fontSize: "13px"}
rounded:
  code: "3px"
  tab: "4px"
spacing:
  toolbar: "8px"
  popup: "10px"
  help: "18px"
components:
  tool: {size: "34px"}
  tab: {height: "34px", typography: "{typography.tab}", rounded: "{rounded.tab}"}
  file-row: {height: "34px", typography: "{typography.label}"}
  find: {padding: "{spacing.toolbar}"}
  code-block: {typography: "{typography.code}", rounded: "{rounded.code}"}
  quote: {typography: "{typography.body}", padding: ".6em 1em"}
---

# Design System: Teleprompter

## Overview

**Creative North Star: "The lecturer’s script"**

Keep the reading view quiet and text-led. Follow the Markdown previews in VS Code and Zed, with the minimal controls of Omawrite. The lecturer should be able to glance from a spoken passage to a formatted example and back without losing the line.

The toolbar and tabs recede together. Moving the pointer into the top 14px reveals them in 150ms. After the pointer leaves, wait 1.8 seconds and fade them out over 320ms. Use Qt’s InOutQuad easing in both directions. Keep the tree and document stationary. Z toggles automatic hiding independently of the sidebar. F11 leaves only the script in full screen, where the tree opens over the page to preserve line breaks.

**Key Characteristics:**

- Flat, compact controls around a flowing document.
- The same filename in the title or active tab and the selected tree row.
- One zoom level per document, with separate font choices for prose and code.
- Teaching cues that remain distinct from syntax.

## Colors

The system accent marks focus and selection. Keep the reading background neutral and reserve the wider palette for the material being taught.

### Primary

Follow the active Omarchy theme by default. Use the accent for keyboard focus, active tools, links and the leading edge of a quotation. A missing theme falls back to the colors in [theme.cpp](src/theme.cpp). The two VS Code 2026 choices stay fixed when the desktop changes.

### Neutral

Use the page and text pair for reading. The sidebar color carries the file tree and popups. In the VS Code themes it also fills the toolbar. Dark mode uses slightly different text colors for controls and prose. The frontmatter records the fixed palettes and Omarchy fallbacks. [Main.qml](src/Main.qml) resolves the active colors.

### Teaching cues

**The Teaching Cue Rule.** Keep the tag visible so the lecturer can recognize a question or warning even when syntax uses a similar color.

[The renderer](src/highlight.cpp) recognizes nine groups inside comments. [The reader stylesheet](src/reader.html) gives questions, alerts and reminders their own light and dark colors. For example, `# ?` introduces a question and `# !` flags a warning. A Markdown fence and a standalone file can use different syntax colors while keeping the same cues.

## Typography

- **Script.** At 100% zoom the body uses the system sans-serif stack. Paragraphs leave 1em below. Headings balance across lines and use semibold type. Only H1 gets a divider. H3 through H6 step down through 1.25em, 1em, .875em and .85em.
- **Code.** Inline code and fences follow the surrounding size. Standalone source uses roughly 17px at 100% with 1.6 line height. One zoom setting scales the entire document from 60% to 300%.
- **Controls.** Use Inter for the window. File rows and menu items use the label size. Tabs and zoom use the smaller tab size. Set selected names in semibold and the help title at 18px semibold.

## Layout

Start at 1120 × 800 with a minimum of 380 × 280. The docked tree takes 22.5% of the window, bounded to 222–310px. Below 720px the tree overlays the document and multiple tabs move to a second row. Below 520px a single filename also gets its own row.

Let Markdown flow across the available width with equal side padding of `clamp(18px, 6vw, 52px)`. Standalone source uses `clamp(18px, 4.5vw, 76px)`. Both leave 40vh below the last line so the lecturer can scroll it up into view.

**The Reading Position Rule.** Revealing the toolbar must leave the folder name and first line clear without shifting the tree or the document.

## Elevation & Depth

Separate adjacent areas with a 1px divider. Give popups an opaque sidebar fill and a 1px border at 22% foreground opacity. Search, fonts and help leave the script undimmed. An overlay tree shades the page with black at 27% opacity.

## Shapes

Follow Hyprland rounding on popups. Cap tool corners at 5px and file rows at 4px. Tabs and inline code use a fixed 4px radius. Keep quotations square with a 3px accent edge.

## Components

- **Toolbar.** Place 20px line icons in square tool buttons with 2px gaps. Hover and press add an 8% foreground tint. Keyboard focus adds a 1px accent outline. Disabled tools use 35% opacity. Show hints after 550ms on hover or keyboard focus.
- **Tabs and tree.** Keep tabs 150–230px wide and scroll overflow. Elide long names in the middle to retain extensions. Use 20% accent for the active tab and 26% for the open file row, rising to 34% on hover. Focus can move separately. Indent each folder level by 17px.
- **Search.** Place the field at the upper right, up to 370px wide. Show the current match and total. With no matches, show “No matches” and disable both arrows.
- **Settings and fonts.** Keep the menu within 304px and [the font picker](src/FontPicker.qml) within 320px. Both use 36px rows. Hover or arrow keys preview a family in the document. Click or Enter saves it. Escape cancels.
- **Help.** Center a scrollable dialog up to 560px wide. Pair each command with its keys and separate groups by 18px.
- **Code and notes.** Wrap long lines, preserve indentation and use four-column tab stops. Give fences a 1px border and responsive padding of `clamp(10px, 3vw, 16px)`. Show standalone code directly on the page. Use blockquotes for directions such as switching to a live demo.
- **Empty and error states.** Center a short explanation. Offer **Open file** when idle and keep it hidden while preparing a preview.

## Do's and Don'ts

### Do:

- **Do** check the first heading and folder name with the toolbar both visible and hidden.
- **Do** check teaching cues in both a Markdown fence and the corresponding source file.

### Don't:

- **Don't** reveal the toolbar on scroll or tab changes.
- **Don't** rewrap the script when opening the full-screen file tree.
