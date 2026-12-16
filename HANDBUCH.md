# Teleprompter

![Markdown-Vorlesung im VS-Code-Theme Dark 2026](preview.png)

Schreibgeschützter Markdown- und Code-Viewer für Vorlesungen unter Omarchy. Im Launcher **Teleprompter** öffnen oder eine Datei bzw. einen Ordner direkt übergeben.

```sh
teleprompter
teleprompter ~/Vorlesungen
teleprompter "Woche 1/Grundlagen.md" Beispiele/filter.py "Woche 1/Übung.md"
```

Beim ersten Start öffnet sich die Beispielvorlesung. Beim Neustart stellt die App alle offenen Tabs in derselben Reihenfolge mit ihrem jeweiligen Vorlesungsordner wieder her. Der zuletzt aktive Tab ist ausgewählt. Fehlende Dateien werden übersprungen. Fehlt die aktive Datei, öffnet sich die erste noch vorhandene Datei. Ohne verbleibende Tabs bleibt der letzte verfügbare Ordner geöffnet. Beim Start übergebene Pfade haben Vorrang. Den Ordner mit den Skripten über das Ordnersymbol wählen oder aus dem Dateimanager ins Fenster ziehen. Jeder offene Tab behält seinen Zoom und seine Leseposition über den Neustart hinweg. Neue Tabs starten bei 100 %. Mit **Strg+0** setzt du nur den aktiven Tab zurück. Bei Markdown merkt sich die App den sichtbaren Textblock und den Abstand zu seinem Anfang. Änderungen am Dokument können die Stelle verschieben. Speichert man die geöffnete Datei in einem anderen Editor, lädt die Vorschau sie neu.

## Vortragen

Jede Datei öffnet sich in einem eigenen Tab. Ein erneuter Klick im Dateibaum wechselt zum vorhandenen Tab. Mit **Strg+O** oder per Drag-and-drop lassen sich mehrere Dateien gemeinsam öffnen. Ab zwei Tabs erscheinen die Dateinamen oben. Das × oder ein Mittelklick schließt einen Tab. Bei Platzmangel scrollen die Pfeile oder das Mausrad durch die Tabs.

Mit **Z** wechselst du zwischen einer dauerhaft sichtbaren Leiste und dem Zen-Modus. Die App merkt sich die Einstellung. Im Zen-Modus blendet sich die obere Leiste 1,8 Sekunden nach Verlassen aus. Bewege den Zeiger an den oberen Fensterrand, um sie einzublenden. Beim Scrollen bleibt sie verborgen. Der Dateibaum lässt sich unabhängig davon mit **Strg+B** umschalten. Beim Tabwechsel klappt er den Pfad zur aktiven Datei auf und scrollt sie ins Blickfeld.

Mit **Strg+Umschalt+B** oder dem Symbol links neben den Zoomtasten öffnest du rechts die Kapitel eines Markdown-Dokuments. Klicke auf eine Überschrift, um dorthin zu springen. In schmalen Fenstern und im Vollbild schließt sich die Liste danach. Die App merkt sich für jeden Tab auch nach einem Neustart, ob die Liste geöffnet war.

Ziehe mit der Maus über beliebig viele Zeilen und kopiere die Auswahl mit **Strg+C** oder **⌘C**. Für einen ganzen Markdown-Codeblock genügt ein Klick auf das Kopiersymbol, das beim Überfahren oben rechts erscheint. Ein Häkchen bestätigt, dass der angezeigte Code samt Einrückung in der Zwischenablage liegt.

| Taste | Funktion |
| --- | --- |
| Strg+O / Strg+Umschalt+O | Datei / Ordner öffnen |
| Alt+1 bis Alt+9 | Tab 1 bis 9 von links auswählen |
| Strg+Tab / Strg+Umschalt+Tab | Nächster / vorheriger Tab |
| Strg+Bild auf / Bild ab, `H` / `L` oder `[b` / `]b` | Vorheriger / nächster Tab |
| Strg+W | Aktiven Tab schließen |
| Strg+B | Dateibaum ein- und ausblenden |
| Strg+Umschalt+B | Kapitel ein- und ausblenden |
| Strg+C / ⌘C | Auswahl kopieren |
| F6 | Fokus zwischen Dateibaum und Vorschau wechseln |
| Strg+Umschalt+E oder Strg+H / Strg+L | Dateibaum fokussieren / zum Dokument zurückkehren |
| Pfeile oder `h j k l` im Dateibaum | Navigieren, Ordner auf- und zuklappen, Datei mit `l` oder Eingabe öffnen |
| Strg+F oder `/` | Im Dokument suchen |
| F3 / Umschalt+F3 oder `n` / `N` | Nächster / vorheriger Treffer |
| Z | Automatisches Ausblenden der Leiste ein- und ausschalten |
| F11 | Vollbild ein- und ausschalten |
| Esc | Eingeblendeten Dateibaum schließen oder Vollbild verlassen |
| Strg+Plus / Minus / 0 | Vergrößern / verkleinern / zurücksetzen |
| Strg+Mausrad | Im Dokument zoomen. Direkt über der Prozentanzeige genügt das Mausrad. |
| ↓ / ↑ oder `j` / `k` | In kleinen Schritten scrollen |
| Strg+D / Strg+U | Eine halbe Bildschirmhöhe nach unten / oben scrollen |
| Leertaste, Bild ab oder → | Vorblättern |
| Umschalt+Leertaste, Bild auf oder ← | Zurückblättern |
| Pos1 / Ende oder `gg` / `G` | Anfang / Ende |
| Strg+Umschalt+V | Bei HTML zwischen Seite und Quelltext wechseln |
| Strg+R | Neu laden |
| F1 | Tastenkürzel anzeigen |
| Q | Beenden |

Klassische und Vim-Kürzel funktionieren gleichzeitig. Großbuchstaben bedeuten Umschalt plus Buchstabe. Bei der Suche mit `/` bestätigt Eingabe den Treffer und gibt dem Dokument den Fokus zurück. Mit `n` und `N` springst du weiter, mit Esc löschst du die Markierungen. Bei Strg+F wechselt Eingabe direkt zum nächsten Treffer, Umschalt+Eingabe zum vorherigen.

Im Vollbild bleibt nur das Skript sichtbar. **Strg+B** blendet den Dateibaum darüber ein. Nach der Dateiauswahl schließt er sich wieder.

Fernbedienungen, die Bild auf/ab oder Pfeiltasten senden, bedienen die Vorschau wie eine Tastatur.

## Darstellung

Das Reglersymbol oben rechts öffnet die Leseeinstellungen. **Omarchy · Auto** folgt dem aktiven Systemtheme. Unter **Omarchy-Themes** kannst du ein vorinstalliertes Theme nur für den Teleprompter wählen. Eigene Themes erscheinen dort, wenn sie ein VS-Code-Theme mitbringen oder darauf verweisen. Fehlt das gewählte Theme, folgt die App wieder dem Systemtheme. **VS Code · Dark 2026** und **VS Code · Light 2026** stehen ebenfalls zur Auswahl. Die Symbole im Dateibaum stammen aus dem Material Icon Theme 5.41.0 (siehe [Lizenz](src/material/LICENSE.txt)).

Fahre mit der Maus über ein Theme oder wähle es mit den Pfeiltasten aus, um die Farben direkt im geöffneten Dokument zu vergleichen. Klick oder Eingabe speichert das Theme. Esc verwirft die Vorschau.

Für Syntaxfarben liest der Teleprompter die in Omarchys `vscode.json` angegebene Farbvariante aus lokal installierten Erweiterungen von VS Code, Insiders, VSCodium oder Cursor. Andernfalls verwendet er Omarchys generiertes VS-Code-Theme oder dessen Vorlage mit der gewählten Palette. Bei geringem Kontrast gleicht die App die Syntaxfarben der Omarchy-Themes etwas an die Textfarbe an. Bei **Dark 2026** und **Light 2026** verwenden Codeblöcke in Markdown und einzeln geöffnete Quelltextdateien dieselben Editorfarben von VS Code. Die Markierungen von Better Comments Next behalten ihre eigenen Farben. Pygments erkennt die Codebestandteile ohne Sprachserver, daher können einzelne Namen in VS Code anders eingefärbt sein. Die App installiert und startet keine Erweiterungen.

Unter **Schriftarten…** lassen sich installierte Schriften getrennt für **Text** und **Code** wählen. Die Code-Schrift gilt für Quelltextdateien und Codeblöcke mit erkannter Sprache. Inline-Code, Blöcke ohne Sprachangabe und reine Text- oder Markdown-Beispiele behalten ihre bisherige Schrift.

Suche nach einem Namen oder fahre mit der Maus über die Liste, um die Schrift im geöffneten Dokument zu sehen. Auch die Pfeiltasten zeigen eine Vorschau. Klick oder Eingabe speichert die Auswahl, Esc verwirft sie. **Standard** setzt die jeweilige Schrift zurück. Schriftarten und Theme gelten für alle Tabs und bleiben nach dem Neustart erhalten.

Die Markdown-Vorschau orientiert sich bei 100 % Zoom an VS Code mit 14 px Grundschrift und 1,6-fachem Zeilenabstand. Markdown unterstützt unter anderem Überschriften, Betonung, Tabellen, Zitate und Codeblöcke. Für Syntaxfarben die Sprache am Codeblock angeben, etwa `python`, `csharp`, `javascript`, `typescript`, `bash`, `http`, `json`, `html` oder `css`. Dieselben Sprachen lassen sich direkt als Dateien öffnen. Die Vorschau liest UTF-8-Textdateien bis 2 MiB.

Die neun Standardgruppen von Better Comments Next werden lokal in echten Kommentaren erkannt. Zwischen Kommentarzeichen, Markierung und Text steht jeweils ein Leerzeichen, zum Beispiel `# ! Achtung`, `// ? Frage`, `// * Merksatz`, `// TODO: Beispiel`, `/* ! Farbe */` oder `<!-- ? Frage -->`. Die App benötigt kein VS Code und lädt keine persönlichen Erweiterungseinstellungen.

Bei größeren Dokumenten ist der gesamte Text sofort nach dem Öffnen durchsuchbar. Die Vorschau färbt Code im sichtbaren Bereich und jeweils eine Bildschirmhöhe davor und danach ein. Nach weiten Sprüngen können sich die Farben noch kurz ändern, etwa bei mehrzeiligen Kommentaren. Bei nachträglich eingefärbtem Code bleiben Kommentare farbig, werden aber ohne Fett- und Kursivschrift angezeigt. Im Markdown-Text funktionieren **Fettdruck** und *Kursivschrift* unabhängig von der Dateigröße.

**Vorschau formatieren** ist optional und standardmäßig aus. Die Vorschau erscheint schon während der Formatierung. Solange eine Suche oder Textauswahl aktiv ist, wartet die App mit dem Austausch des Textes. Die Werkzeuge erhalten eine Kopie über die Standardeingabe. Oxfmt übernimmt Markdown, JS, TS, JSON, HTML und CSS, Ruff Python und CSharpier C#. Bei unvollständigen Beispielen, fehlenden Werkzeugen oder nach dem Zeitbudget von vier Sekunden pro Dokument bleiben die betroffenen Abschnitte im Ausgangsformat. Linter laufen keine.

Sobald die Maus über einem Weblink steht, erscheint die Zieladresse unten links. **Strg+Klick** oder **⌘+Klick** öffnet HTTP- und HTTPS-Links im Standardbrowser. Ein einfacher Klick lässt das Skript geöffnet.

Markdown zeigt eingebettetes HTML als Text und Bilder als Alternativtext. Eigenständige HTML-Dateien öffnen sich als statische Seiten mit lokalen Stylesheets, Bildern und Schriften innerhalb des geöffneten Ordners. Skripte und Netzwerkanfragen sind deaktiviert. CSS-Dateien öffnen sich als farbiger Quelltext. Ein Beispiel liegt unter [examples/Code/index.html](examples/Code/index.html).

## Lokal bauen und testen

Erforderlich sind CMake, ein C++17-Compiler, Qt ab 6.9 mit Quick, SVG, WebEngine und D-Bus, ein Desktop-Portal sowie System-Python mit markdown-it-py und Pygments. Unter Arch heißen die relevanten Pakete `base-devel cmake qt6-declarative qt6-webengine qt6-svg qt6-wayland xdg-desktop-portal python-markdown-it-py python-pygments`. Für die optionale Formatierung müssen `oxfmt`, `ruff` und `csharpier` im Suchpfad liegen.

```sh
bin/test
./build/teleprompter examples/01-Funktionen.md
cmake --install build --prefix "$HOME/.local"
```
