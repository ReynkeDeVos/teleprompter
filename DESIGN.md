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

<!-- impeccable:design-map -->
Name: Teleprompter
Colors: primary: fallback-accent #FFD60A; neutral: fallback-page #0e0e10; primary: dark-accent #48A0C7; primary: light-accent #0069cc; neutral: fallback-text #e6e6e9; neutral: dark-page #121314 (+8 more in the sidecar)
Fonts: -apple-system (body); JetBrainsMono NF (code)
Type sizes: body 14px, code 1em
Spacing: toolbar 8px, popup 10px, help 18px
Radius: code 3px, tab 4px
North Star: "The lecturer’s script"
Rules:
- The Teaching Cue Rule. Keep the tag visible so the lecturer can recognize a question or warning even when syntax uses a similar color.
- The Reading Position Rule. Revealing the toolbar must leave the folder name and first line clear without shifting the tree or the document.
Don't:
- Don't reveal the toolbar on scroll or tab changes.
- Don't rewrap the script when opening the full-screen file tree.
Do:
- Do check the first heading and folder name with the toolbar both visible and hidden.
- Do check teaching cues in both a Markdown fence and the corresponding source file.
Components (11): Toolbar., Tabs and tree., Search., Settings and fonts., Help., Code and notes., Zoom controls, Active file tab, Selected file, Find in document, Lecture note
Map: src/theme.cpp
Map: src/Main.qml
Map: src/highlight.cpp
Map: src/reader.html
Map: src/FontPicker.qml
Full: .impeccable/design-full.md (read a section when you need its detail)
