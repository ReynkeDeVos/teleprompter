#include <QQuickWebEngineProfile>
#include <QtWebEngineQuick/qtwebenginequickglobal.h>
#include <QClipboard>
#include <QSaveFile>
#include <QDir>
#include <QDesktopServices>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

// Inspect the document itself. Offscreen Chromium can leave Qt's cached
// contentsSize and scrollPosition unchanged until a compositor frame.
double measure(QQuickItem *view, const QString &script, uint world = 1) {
    auto &engine = *qmlEngine(view);
    auto result = engine.newObject();
    auto callback = engine.evaluate("(box => value => { box.result = value })").call({result});
    QMetaObject::invokeMethod(view, "runJavaScript", Q_ARG(QString, script),
                              Q_ARG(uint, world), Q_ARG(QJSValue, callback));
    if (!QTest::qWaitFor([&] { return result.hasProperty("result"); }, 1000)) return qQNaN();
    return result.property("result").toNumber();
}

} // namespace

class BrowserProbe : public QObject {
    Q_OBJECT
public:
    BrowserProbe() { QDesktopServices::setUrlHandler("https", this, "record"); }
    ~BrowserProbe() override { QDesktopServices::unsetUrlHandler("https"); }
    QList<QUrl> urls;
public slots:
    void record(const QUrl &url) { urls.append(url); }
};

class TeleprompterTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void rendersAndFollowsAtomicSaves() {
        QTemporaryDir dir;
        const auto path = dir.filePath("test.md");
        QVERIFY(write(path, "# Lecture\n\n```js\n// ! Stop\n```"));
        Backend backend;
        backend.open(path);
        QTRY_VERIFY(backend.html().contains("bc-alert"));
        QSaveFile save(path);
        QVERIFY(save.open(QIODevice::WriteOnly));
        QVERIFY(save.write("# Updated") > 0);
        QVERIFY(save.commit());
        QTRY_VERIFY(backend.html().contains("<h1>Updated</h1>"));
        QVERIFY(QFile::remove(path));
        QTRY_VERIFY(!backend.error().isEmpty());
        QVERIFY(write(path, "# Back"));
        QTRY_VERIFY(backend.html().contains("<h1>Back</h1>"));
    }

    void switchingFilesCancelsOldPreview() {
        QTemporaryDir dir;
        Backend backend;
        auto file = dir.filePath("demo.py");
        QVERIFY(write(file, "x=1 # ? Value"));
        backend.open(file);
        backend.setFormatted(true);
        backend.open(dir.path());
        QVERIFY(backend.html().isEmpty());
        QVERIFY(!backend.busy());
        backend.open(file);
        QTRY_VERIFY(backend.html().contains("bc-question"));
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), "x=1 # ? Value");
        QVERIFY(write(dir.filePath("binary"), QByteArray(20, 0)));
        backend.open(dir.filePath("binary"));
        QVERIFY(!backend.error().isEmpty());
    }

    void emptyFilesAndInvalidPagesSkipRendering() {
        QTemporaryDir dir;
        Backend backend;
        for (const auto &name : {"notes.md", "demo.py", "index.html"}) {
            const auto path = dir.filePath(name);
            QVERIFY(write(path, ""));
            backend.open(path);
            QVERIFY(!backend.busy() && backend.html().isEmpty() && backend.pageUrl().isEmpty());
            QVERIFY(backend.error().isEmpty());
        }
        for (const auto &bytes : {QByteArray(20, 0), QByteArray(2 * 1024 * 1024 + 1, 'a')}) {
            QVERIFY(write(backend.path(), bytes));
            backend.reload();
            QVERIFY(!backend.error().isEmpty());
            QVERIFY(backend.pageUrl().isEmpty());
        }
    }

    void tabsKeepTheirRootsAndCheckInactiveFiles() {
        QTemporaryDir library;
        QVERIFY(QDir(library.path()).mkdir("Week 1"));
        const auto first = library.filePath("Week 1/A.md");
        const auto second = library.filePath("B.md");
        const auto third = library.filePath("C.py");
        QVERIFY(write(first, "# One"));
        QVERIFY(write(second, "# Two"));
        QVERIFY(write(third, "print(3)"));
        Backend backend;
        backend.open(library.path());
        backend.open(first, true);
        QTRY_VERIFY(backend.html().contains("One"));
        backend.openUrls({QUrl::fromLocalFile(second), QUrl::fromLocalFile(third), QUrl::fromLocalFile(second)});
        QCOMPARE(backend.tabs(), QStringList({first, second, third}));
        QCOMPARE(backend.path(), second);
        QTRY_VERIFY(backend.html().contains("Two"));
        backend.selectTab(0);
        QCOMPARE(backend.folder(), library.path());
        QVERIFY(!backend.busy());
        QVERIFY(backend.html().contains("One"));
        QVERIFY(write(second, "# New"));
        backend.closeTab(2);
        QCOMPARE(backend.path(), first);
        backend.closeTab(0);
        QCOMPARE(backend.path(), second);
        QTRY_VERIFY(backend.html().contains("New"));
        backend.closeTab(0);
        QVERIFY(backend.tabs().isEmpty());
        QVERIFY(backend.path().isEmpty());
        QCOMPARE(backend.folder(), library.path());
    }

    void restoresTabsInOrderAndSkipsClosedAndMissingFiles() {
        QTemporaryDir library, examples;
        QVERIFY(QDir(library.path()).mkdir("Week 1"));
        const auto notes = library.filePath("Week 1/Exercise, π.md");
        const auto code = examples.filePath("demo.py");
        const auto more = library.filePath("More.md");
        const auto closed = examples.filePath("Closed.md");
        QVERIFY(write(notes, "# Notes"));
        QVERIFY(write(code, "print(42)"));
        QVERIFY(write(more, "# More"));
        QVERIFY(write(closed, "# Closed"));

        Backend first;
        first.open(library.path());
        first.open(notes, true);
        first.setChaptersOpen(true);
        first.openUrls({QUrl::fromLocalFile(code), QUrl::fromLocalFile(more), QUrl::fromLocalFile(closed),
                        QUrl::fromLocalFile(notes)});
        QTRY_VERIFY(!first.busy());
        first.closeTab(3);

        Backend next;
        QVERIFY(next.restore());
        QCOMPARE(next.tabs(), QStringList({notes, code, more}));
        QCOMPARE(next.path(), code);
        QVERIFY(!next.chaptersOpen());
        QCOMPARE(next.folder(), examples.path());
        QTRY_VERIFY(next.html().contains("42"));
        QVERIFY(QFile::remove(code));
        Backend missing;
        QVERIFY(missing.restore());
        QCOMPARE(missing.tabs(), QStringList({notes, more}));
        QCOMPARE(missing.path(), notes);
        QVERIFY(missing.chaptersOpen());
        QCOMPARE(missing.folder(), library.path());
        QTRY_VERIFY(missing.html().contains("Notes"));
        missing.closeTab(0);
        QTRY_VERIFY(!missing.busy());
        missing.closeTab(0);
        Backend empty;
        QVERIFY(empty.restore());
        QVERIFY(empty.tabs().isEmpty());
        QVERIFY(empty.path().isEmpty());
        QCOMPARE(empty.folder(), library.path());
    }

    void restoresLectureRootAndNestedFile() {
        QTemporaryDir library;
        QVERIFY(QDir(library.path()).mkdir("Week 1"));
        const auto notes = library.filePath("Week 1/Notes.md");
        QVERIFY(write(notes, "# Notes"));
        Backend first;
        first.open(library.path());
        Backend folderOnly;
        QVERIFY(folderOnly.restore());
        QCOMPARE(folderOnly.folder(), library.path());
        QVERIFY(folderOnly.path().isEmpty());
        first.open(notes, true);
        QTRY_VERIFY(!first.busy());
        QSettings().remove("tabs"); // Settings from before tab restoration.
        QSettings().setValue("zoom", 140);
        Backend next;
        QVERIFY(next.restore());
        QCOMPARE(next.zoom(), 140);
        QSettings().remove("zoom");
        QCOMPARE(next.folder(), library.path());
        QCOMPARE(next.path(), notes);
        QTRY_VERIFY(next.html().contains("<h1>Notes</h1>"));
        QVERIFY(QFile::remove(notes));
        Backend afterRemoval;
        QVERIFY(afterRemoval.restore());
        QCOMPARE(afterRemoval.folder(), library.path());
        QVERIFY(afterRemoval.path().isEmpty());
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.colors().value("accent").value<QColor>(), QColor("#FFD60A"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.colors().value("accent").value<QColor>(), QColor("#112233"));
        QCOMPARE(theme.colors().value("background").value<QColor>(), QColor("#fafafa"));
        QCOMPARE(theme.colors().value("foreground").value<QColor>(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void omarchyUsesLocalCodeExtensionsAndItsGeneratedPalette() {
        QTemporaryDir dir;
        const QDir root(dir.path());
        const auto custom = dir.filePath(".config/omarchy/themes/");
        const auto extensions = dir.filePath(".vscode/extensions/");
        QVERIFY(root.mkpath("themes/stock"));
        QVERIFY(root.mkpath(custom + "plain"));
        QVERIFY(root.mkpath(custom + "copper"));
        QVERIFY(root.mkpath("default/themed"));
        QVERIFY(root.mkpath(extensions + "publisher.demo-1/themes"));
        for (const auto &folder : {dir.filePath("themes/stock"), custom + "plain", custom + "copper"})
            QVERIFY(write(folder + "/colors.toml", "bright_magenta = \"#abcdef\""));
        QVERIFY(write(dir.filePath("default/themed/vscode-theme.json.tpl"),
                      "{\"semanticTokenColors\":{\"keyword\":\"{{ bright_magenta }}\"}}"));
        QVERIFY(write(custom + "copper/vscode.json", "{\"extension\":\"Publisher.demo\",\"name\":\"Copper\"}"));
        QVERIFY(write(extensions + "extensions.json",
                      "[{\"identifier\":{\"id\":\"publisher.demo\"},\"relativeLocation\":\"publisher.demo-1\"}]"));
        QVERIFY(write(extensions + "publisher.demo-1/package.json", "{\"contributes\":{\"themes\":["
                      "{\"label\":\"Other\",\"path\":\"./themes/other.json\"},{\"label\":\"Copper\",\"path\":\"./themes/copper.json\"}]}}"));
        QVERIFY(write(extensions + "publisher.demo-1/themes/copper.json", "{\n"
                      "\"$schema\":\"vscode://schemas/color-theme\", // JSONC\n"
                      "\"tokenColors\":[{\"scope\":[\"keyword\", \"storage\"],\"settings\":{\"foreground\":\"#112233\"}},\n"
                      "{\"scope\":\"string, comment\",\"settings\":{\"foreground\":\"#445566\"}},],\n"
                      "\"semanticTokenColors\":{\"function\":{\"foreground\":\"#778899\"}},\n"
                      "}\n"));
        Theme theme(dir.path());
        QCOMPARE(theme.installed(), QStringList({"copper", "stock"}));
        theme.select("copper");
        QCOMPARE(theme.colors().value("syntax-keyword").value<QColor>(), QColor("#112233"));
        QCOMPARE(theme.colors().value("syntax-string").value<QColor>(), QColor("#445566"));
        QCOMPARE(theme.colors().value("syntax-function").value<QColor>(), QColor("#778899"));
        theme.select("stock");
        QCOMPARE(theme.colors().value("syntax-keyword").value<QColor>(), QColor("#abcdef"));
        QVERIFY(!theme.colors().contains("syntax-function"));
    }

    void lowContrastSyntaxUsesTheThemeTextColor() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.filePath("theme/colors.toml"), "background = '#101010'\nforeground = '#eeeeee'"));
        QVERIFY(write(dir.filePath("theme/vscode-theme.json"),
                      R"({"semanticTokenColors":{"comment":"#151515","number":"#99ddff"}})"));
        Theme theme(dir.path());
        QVERIFY(theme.colors().value("syntax-comment").value<QColor>().red() >= 125);
        QCOMPARE(theme.colors().value("syntax-number").value<QColor>(), QColor("#99ddff"));
        QVERIFY(write(dir.filePath("theme/colors.toml"), "background = '#ffffff'\nforeground = '#101010'"));
        theme.reload();
        QCOMPARE(theme.colors().value("syntax-comment").value<QColor>(), QColor("#151515"));
        QVERIFY(theme.colors().value("syntax-number").value<QColor>().blue() < 200);
    }

    void manualThemeIgnoresSystemChangesUntilRemoved() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(QDir(dir.path()).mkpath("themes/nord"));
        const auto current = dir.filePath("theme/colors.toml");
        const auto nord = dir.filePath("themes/nord/colors.toml");
        QVERIFY(write(current, "accent = \"#112233\""));
        QVERIFY(write(nord, "accent = \"#abcdef\""));
        Theme theme(dir.path());
        QCOMPARE(theme.installed(), QStringList{"nord"});
        theme.select("nord");
        QVERIFY(write(current, "accent = \"#445566\""));
        theme.reload();
        QCOMPARE(theme.colors().value("accent").value<QColor>(), QColor("#abcdef"));
        QVERIFY(QFile::remove(nord));
        QTRY_VERIFY(theme.installed().isEmpty());
        QCOMPARE(theme.colors().value("accent").value<QColor>(), QColor("#445566"));
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void restoresScrollPositionsAfterRestart() {
        QTemporaryDir library;
        Translator translator(library.filePath("language"));
        Theme theme(library.path());
        const auto notes = library.filePath("Notes.md");
        const auto code = library.filePath("example.py");
        const auto html = library.filePath("preview.html");
        QVERIFY(write(notes, "**Bold** and *italic*.\n\n```bash\necho test\n```\n\n" + QByteArray("Paragraph.\n\n").repeated(1500)));
        QVERIFY(write(code, QByteArray("print(42)\n").repeated(12000) + "# ! end\n"));
        QVERIFY(write(html, "<body style='height:3000px'>Example</body>"));
        for (int pass = 0; pass < 2; ++pass) {
            Backend backend;
            if (pass) QVERIFY(backend.restore());
            else backend.openUrls({QUrl::fromLocalFile(notes), QUrl::fromLocalFile(code), QUrl::fromLocalFile(html)});
            QQuickWebEngineProfile::defaultProfile()->setUrlRequestInterceptor(&backend);
            QQmlApplicationEngine engine;
            engine.rootContext()->setContextProperty("translator", &translator);
            engine.rootContext()->setContextProperty("theme", &theme);
            engine.rootContext()->setContextProperty("backend", &backend);
            engine.load(QUrl("qrc:/Main.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());
            auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
            QVERIFY(window && QTest::qWaitForWindowExposed(window));
            auto *page = item(window->contentItem(), "page");
            QVERIFY(page);
            QTRY_VERIFY(page->property("ready").toBool());
            QTRY_VERIFY(!backend.busy());
            if (pass) {
                QCOMPARE(backend.path(), code);
                QCOMPARE(backend.zoom(), 120);
                QTRY_COMPARE(measure(page, "scrollY"), 823.);
                QTRY_VERIFY(measure(page, "CSS.highlights.get('mi')?.size", 0) > 0);
                backend.selectTab(0);
                QCOMPARE(backend.zoom(), 140);
                QTRY_COMPARE(measure(page, "scrollY"), 437.);
                QCOMPARE(measure(page, "parseFloat(getComputedStyle(document.body).fontSize)"), 19.6);
            } else {
                QTRY_VERIFY(measure(page, "document.querySelectorAll('p').length") > 50);
                QCOMPARE(measure(page, "document.querySelectorAll('pre code[data-lazy]').length"), 1.);
                QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('strong')).fontWeight)"), 700.);
                QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('em')).fontStyle === 'italic')"), 1.);
                backend.setZoom(140);
                QTRY_COMPARE(measure(page, "parseFloat(getComputedStyle(document.body).fontSize)"), 19.6);
                QCOMPARE(measure(page, "scrollTo(0,437); scrollY"), 437.);
            }
            backend.selectTab(2);
            if (!pass) {
                QCOMPARE(backend.zoom(), 100);
                backend.setZoom(150);
            }
            QTRY_VERIFY(item(window->contentItem(), "htmlPage"));
            auto *preview = item(window->contentItem(), "htmlPage");
            QTRY_COMPARE(preview->property("loadedPath").toString(), html);
            QCOMPARE(preview->property("zoomFactor").toDouble(), 1.5);
            if (pass) {
                QTRY_COMPARE(measure(preview, "scrollY"), 568.);
                backend.selectTab(0);
                QTRY_COMPARE(measure(page, "scrollY"), 437.);
                // Close and reopen while the previous tab's snapshot is in flight.
                QVERIFY(QMetaObject::invokeMethod(page, "savePositions", Q_ARG(QVariant, false)));
                backend.closeTab(0);
                backend.open(notes);
                QCOMPARE(measure(page, "1"), 1.); // Drain the earlier WebEngine callback.
                QVERIFY(!backend.positions().contains(notes));
                QTRY_VERIFY(!backend.busy());
                QTRY_VERIFY(measure(page, "document.querySelectorAll('p').length") > 50);
                QCOMPARE(measure(page, "scrollY"), 0.);
                QCOMPARE(backend.zoom(), 100);
                QCOMPARE(measure(page, "scrollTo(0,200); scrollY"), 200.);
                backend.closeTab(0); // Inactive code tab, after saving its position on the first pass.
                QTRY_VERIFY(backend.positions().contains(notes));
                QVERIFY(!backend.positions().contains(code));
                backend.open(code);
                QTRY_COMPARE(measure(page, "document.querySelectorAll('pre[data-lang=py]').length"), 1.);
                QCOMPARE(measure(page, "scrollY"), 0.);
                backend.selectTab(1);
                QTRY_COMPARE(measure(page, "scrollY"), 200.);
            } else {
                QCOMPARE(measure(preview, "scrollTo(0,568); scrollY"), 568.);
                QTRY_COMPARE(backend.htmlScroll(html), 568.);
                backend.selectTab(1);
                QCOMPARE(backend.zoom(), 100);
                backend.setZoom(120);
                QTRY_VERIFY(measure(page, "Number(!!document.querySelector('pre[data-lang=py]'))") == 1.);
                QTRY_VERIFY(measure(page, "CSS.highlights.get('mi')?.size", 0) > 0);
                QVERIFY(measure(page, "CSS.highlights.get('mi').size", 0) < 1000);
                const auto height = measure(page, "document.body.scrollHeight");
                QTest::keyClick(window, Qt::Key_End);
                QTRY_COMPARE(measure(page, "Number(CSS.highlights.has('bc-alert'))", 0), 1.);
                QCOMPARE(measure(page, "document.body.scrollHeight"), height);
                QCOMPARE(measure(page, "scrollTo(0,823); scrollY"), 823.);
                QTRY_COMPARE(measure(page, "Number(CSS.highlights.has('bc-alert'))", 0), 0.);
            }
            window->close();
            QTRY_VERIFY(!window->isVisible());
            QQuickWebEngineProfile::defaultProfile()->setUrlRequestInterceptor(nullptr);
        }
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("themes/paper-white"));
        QVERIFY(write(dir.filePath("themes/paper-white/colors.toml"), "background = \"#fafafa\"\nforeground = \"#123456\"\n"));
        QVERIFY(write(dir.filePath("themes/paper-white/vscode-theme.json"), "{\"semanticTokenColors\":{\"number\":\"#456789\"}}"));
        QSettings().setValue("omarchyTheme", "paper-white");
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend;
        QTemporaryDir library;
        QVERIFY(QDir(library.path()).mkdir("Code"));
        QVERIFY(write(library.filePath("Code/data.json"), R"({"answer": 42})"));
        const auto paragraphs = QByteArray("Some text.\n\n").repeated(40);
        QVERIFY(write(library.filePath("Book.md"),
                      "# Lecture\n\n[Reference](https://example.com) [Docs](https://example.org/docs)\n\n"
                      "> Text with `code`.\n>\n> More\n\n```py\nif 1 < 2:\n    print(42)\n```\n\n"
                      "```http\nOPTIONS /posts\nOrigin: https://example.com\n```\n\n"
                      "```bash\n# ! Demo\ncurl \"$HOST\"\n```\n\n"
                      "```cs\n// Demo\napp.UseCors(\"Frontend\");\n```\n\n"
                      + paragraphs + "## Lecture\n\n" + paragraphs));
        backend.open(library.filePath("Book.md"));

        QQuickWebEngineProfile::defaultProfile()->setUrlRequestInterceptor(&backend);
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *page = item(window->contentItem(), "page");
        auto *panel = item(window->contentItem(), "panel");
        auto *tree = item(window->contentItem(), "tree");
        QVERIFY(page && tree && panel);
        QTRY_VERIFY(page->property("ready").toBool());
        QVERIFY(page->property("profile").value<QObject *>()->property("offTheRecord").toBool());
        QTRY_VERIFY(!backend.busy());
        QTRY_COMPARE(tree->property("rows").toInt(), 2);
        auto click = [&](int row) {
            QTest::mouseClick(window, Qt::LeftButton, {}, tree->mapToScene({60., 17. + row * 34}).toPoint());
        };
        QTest::keyClick(window, Qt::Key_H, Qt::ControlModifier);
        QTRY_VERIFY(tree->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_G);
        QTest::keyClick(window, Qt::Key_G);
        QTRY_COMPARE(tree->property("currentRow").toInt(), 0);
        QTest::keyClick(window, Qt::Key_L);
        QTRY_COMPARE(tree->property("rows").toInt(), 3);
        QTest::keyClick(window, Qt::Key_J);
        QTRY_COMPARE(tree->property("currentRow").toInt(), 1);
        QTest::keyClick(window, Qt::Key_H);
        QTRY_COMPARE(tree->property("currentRow").toInt(), 0);
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTRY_VERIFY(!tree->hasActiveFocus());
        click(1);
        QTRY_VERIFY(backend.path().endsWith("data.json"));
        QTRY_VERIFY(backend.html().contains("answer"));
        click(2);
        QTRY_VERIFY(backend.html().contains("Lecture"));
        QTRY_VERIFY(measure(page, "document.body.scrollHeight") > 900);
        auto *clipboard = QGuiApplication::clipboard();
        auto point = [&](const QString &selector, int x) {
            const auto rect = "document.querySelector('" + selector + "').getBoundingClientRect()";
            return page->mapToScene({measure(page, rect + ".left") + x, measure(page, rect + ".top") + 10}).toPoint();
        };
        const auto start = point("blockquote p", 10);
        const auto end = point("pre code", 65);
        QTRY_COMPARE(measure(page, "document.querySelectorAll('button.copy').length"), 4.);
        const auto copyOpacity = "Number(getComputedStyle(document.querySelector('.copy')).opacity)";
        QTest::mouseMove(window, end);
        QTRY_COMPARE(measure(page, copyOpacity), 1.);
        QTest::mouseMove(window, start);
        QTRY_COMPARE(measure(page, copyOpacity), 0.);
        QTest::mousePress(window, Qt::LeftButton, {}, start);
        QTest::mouseMove(window, (start + end) / 2);
        QTest::mouseMove(window, end);
        QTest::mouseRelease(window, Qt::LeftButton, {}, end);
        QTRY_VERIFY(measure(page, "getSelection().toString().length") > 10);
        for (auto modifier : {Qt::ControlModifier, Qt::MetaModifier}) {
            clipboard->clear();
            QTest::keyClick(window, Qt::Key_C, modifier);
            QTRY_VERIFY_WITH_TIMEOUT(clipboard->text().contains("with code."), 1500);
            QVERIFY(clipboard->text().contains("More"));
            QVERIFY(clipboard->text().contains("if 1"));
        }
        const auto copy = point("button.copy", 12);
        QTest::mouseMove(window, copy);
        QTRY_COMPARE(measure(page, copyOpacity), 1.);
        QTest::mouseClick(window, Qt::LeftButton, {}, copy);
        QTRY_COMPARE_WITH_TIMEOUT(clipboard->text(), "if 1 < 2:\n    print(42)\n", 1500);
        QTRY_COMPARE(measure(page, "document.querySelectorAll('.copied').length"), 1.);
        QTest::mouseClick(window, Qt::LeftButton, {}, end);
        auto *chapters = item(window->contentItem(), "chapters");
        QVERIFY(chapters && !chapters->isVisible());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(chapters->isVisible());
        QTRY_VERIFY(item(chapters, "chapter1"));
        auto *chapter = item(chapters, "chapter1");
        const auto chapterPoint = chapter->mapToScene({40, 15}).toPoint();
        QTest::mouseMove(window, chapterPoint);
        QTRY_COMPARE(window->cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(window, Qt::LeftButton, {}, chapterPoint);
        QTRY_VERIFY(measure(page, "scrollY") > 900);
        QVERIFY(chapters->isVisible());
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_COMPARE(measure(page, "scrollY"), 0.);
        click(1);
        QTRY_VERIFY(!chapters->isVisible());
        click(0);
        QTRY_COMPARE(tree->property("rows").toInt(), 2);
        backend.selectTab(0);
        QTRY_VERIFY(chapters->isVisible());
        backend.selectTab(1);
        QTRY_COMPARE(tree->property("rows").toInt(), 3);
        backend.selectTab(0);
        QTRY_VERIFY(chapters->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!chapters->isVisible());
        QTest::keyClick(window, Qt::Key_J);
        QTRY_COMPARE(measure(page, "scrollY"), 48.);
        QTest::keyClick(window, Qt::Key_K);
        QTRY_COMPARE(measure(page, "scrollY"), 0.);
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_VERIFY(measure(page, "scrollY") > 100);
        QTest::keyClick(window, Qt::Key_U, Qt::ControlModifier);
        QTRY_COMPARE(measure(page, "scrollY"), 0.);
        QTest::keyClick(window, Qt::Key_G, Qt::ShiftModifier);
        QTRY_VERIFY(measure(page, "scrollY") > 1000);
        QTest::keyClick(window, Qt::Key_G);
        QTest::keyClick(window, Qt::Key_G);
        QTRY_COMPARE(measure(page, "scrollY"), 0.);
        QTest::keyClick(window, Qt::Key_PageDown);
        QTRY_VERIFY(measure(page, "scrollY") > 100);
        click(1);
        QTRY_COMPARE(measure(page, "scrollY"), 0.);
        click(2);
        QTRY_VERIFY(measure(page, "scrollY") > 100);
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(!panel->isVisible());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(panel->isVisible());
        auto *toolbar = item(window->contentItem(), "settingsButton");
        auto *header = item(window->contentItem(), "header");
        auto *zoomValue = item(window->contentItem(), "zoomValue");
        QVERIFY(toolbar && header && zoomValue);
        auto reveal = [&] {
            QTest::mouseMove(window, {window->width() / 2, 4});
            QTRY_COMPARE(header->opacity(), 1.);
        };
        reveal();
        auto *folder = item(window->contentItem(), "folder");
        QVERIFY(folder);
        const auto folderTop = folder->mapToScene({0., 0.}).y();
        QVERIFY(folderTop >= header->height());
        QCOMPARE(backend.tabs().size(), 2);
        QTest::keyClick(window, Qt::Key_2, Qt::AltModifier);
        QCOMPARE(backend.path(), library.filePath("Code/data.json"));
        QTest::keyClick(window, Qt::Key_1, Qt::AltModifier);
        QCOMPARE(backend.path(), library.filePath("Book.md"));
        QTest::keyClick(window, Qt::Key_L, Qt::ShiftModifier);
        QCOMPARE(backend.path(), library.filePath("Code/data.json"));
        QTest::keyClick(window, Qt::Key_H, Qt::ShiftModifier);
        QCOMPARE(backend.path(), library.filePath("Book.md"));
        QTest::keyClick(window, Qt::Key_BracketRight);
        QTest::keyClick(window, Qt::Key_B);
        QCOMPARE(backend.path(), library.filePath("Code/data.json"));
        QTest::keyClick(window, Qt::Key_PageUp, Qt::ControlModifier);
        QCOMPARE(backend.path(), library.filePath("Book.md"));
        auto *tab = item(window->contentItem(), "tab1");
        QVERIFY(tab && tab->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, {}, tab->mapToScene({30., 15.}).toPoint());
        QVERIFY(backend.path().endsWith("data.json"));
        QTest::keyClick(window, Qt::Key_Tab, Qt::ControlModifier);
        QTRY_VERIFY(backend.path().endsWith("Book.md"));
        QTRY_VERIFY(measure(page, "scrollY") > 100);
        QTest::keyClick(window, Qt::Key_Tab, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(backend.path().endsWith("data.json"));
        QTest::keyClick(window, Qt::Key_W, Qt::ControlModifier);
        QCOMPARE(backend.tabs().size(), 1);
        QVERIFY(backend.path().endsWith("Book.md"));
        QTest::mouseMove(window, {600, 300});
        QTRY_VERIFY(!toolbar->isVisible());
        QVERIFY(panel->isVisible());
        QCOMPARE(folder->mapToScene({0., 0.}).y(), folderTop);
        const auto wheel = [&](int delta, Qt::KeyboardModifiers mods, QPoint pos = {600, 300}) {
            QWheelEvent event(pos, window->mapToGlobal(pos), {}, QPoint(0, delta),
                              Qt::NoButton, mods, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(window, &event);
        };
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_COMPARE(measure(page, "scrollY"), 0.);
        wheel(-120, Qt::NoModifier);
        QTRY_VERIFY(measure(page, "scrollY") > 0);
        QVERIFY(!toolbar->isVisible());
        QCOMPARE(zoomValue->property("text").toString(), "100%");
        wheel(120, Qt::ControlModifier);
        QTRY_COMPARE(zoomValue->property("text").toString(), "110%");
        QTRY_VERIFY(measure(page, "parseFloat(getComputedStyle(document.body).fontSize)") > 15.);
        QVERIFY(!toolbar->isVisible());
        wheel(-120, Qt::ControlModifier);
        QTRY_COMPARE(zoomValue->property("text").toString(), "100%");
        reveal();
        const auto percent = zoomValue->mapToScene({20., 15.}).toPoint();
        QTest::mouseMove(window, percent);
        wheel(120, Qt::NoModifier, percent);
        QTRY_COMPARE(zoomValue->property("text").toString(), "110%");
        QTest::mouseClick(window, Qt::LeftButton, {}, percent);
        QCOMPARE(zoomValue->property("text").toString(), "100%");
        const auto width = page->width();
        QTest::keyClick(window, Qt::Key_Z);
        QTest::mouseMove(window, {600, 300});
        QTRY_COMPARE(QSettings().value("autoHide", true).toBool(), false);
        QVERIFY(panel->isVisible());
        QCOMPARE(page->width(), width);
        QCOMPARE(page->mapToScene({0., 0.}).y(), header->height());
        click(1);
        QTRY_VERIFY(backend.html().contains("answer"));
        QTest::qWait(2250); // Longer than the hide delay and fade combined.
        QVERIFY(panel->isVisible() && toolbar->isVisible());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(!panel->isVisible());
        QTest::keyClick(window, Qt::Key_Z);
        QTRY_COMPARE(QSettings().value("autoHide").toBool(), true);
        QTRY_VERIFY(!toolbar->isVisible());
        QVERIFY(!panel->isVisible());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(panel->isVisible());
        QCOMPARE(page->width(), width);
        reveal();
        click(2);
        QTRY_VERIFY(backend.html().contains("Lecture"));
        QTRY_COMPARE(measure(page, "parseFloat(getComputedStyle(document.body).fontSize)"), 14.);
        QCOMPARE(measure(page, "parseFloat(getComputedStyle(document.querySelector('h1')).fontSize)"), 28.);
        reveal();
        auto *closeTab = item(window->contentItem(), "closeTab1");
        QVERIFY(closeTab && closeTab->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, {}, closeTab->mapToScene({12., 12.}).toPoint());
        QCOMPARE(backend.tabs().size(), 1);
        QVERIFY(backend.path().endsWith("Book.md"));
        QTest::keyClick(window, Qt::Key_F11);
        QTRY_VERIFY(!panel->isVisible());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(chapters->isVisible() && item(chapters, "chapter1"));
        QTest::mouseClick(window, Qt::LeftButton, {}, item(chapters, "chapter1")->mapToScene({40, 15}).toPoint());
        QTRY_VERIFY(!chapters->isVisible());
        QTRY_VERIFY(measure(page, "scrollY") > 900);
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(panel->isVisible() && !toolbar->isVisible());
        QCOMPARE(window->visibility(), QWindow::FullScreen);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible() && !toolbar->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(panel->isVisible());

        auto *preferences = window->findChild<QObject *>("preferences");
        QVERIFY(preferences);
        QTest::keyClick(window, Qt::Key_Minus, Qt::ControlModifier);
        QCOMPARE(backend.zoom(), 90);
        QTest::keyClick(window, Qt::Key_0, Qt::ControlModifier);
        QCOMPARE(backend.zoom(), 100);
        QTest::keyClick(window, Qt::Key_Plus, Qt::ControlModifier);
        QCOMPARE(backend.zoom(), 110);
        QTest::keyClick(window, Qt::Key_F6);
        QTRY_VERIFY(tree->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!tree->hasActiveFocus());

        auto openOptions = [&] {
            reveal();
            QTest::mouseClick(window, Qt::LeftButton, {}, toolbar->mapToScene({15., 15.}).toPoint());
            QTRY_VERIFY(window->findChild<QObject *>("options")->property("opened").toBool());
        };
        auto selectOption = [&](const QString &name, const QString &subItem = {}) {
            openOptions();
            QTRY_VERIFY(item(window->contentItem(), name));
            auto *option = item(window->contentItem(), name);
            QTRY_VERIFY(option->isVisible());
            QTest::mouseClick(window, Qt::LeftButton, {}, option->mapToScene({55., 18.}).toPoint());
            if (!subItem.isEmpty()) {
                QTRY_VERIFY(item(window->contentItem(), subItem));
                auto *choice = item(window->contentItem(), subItem);
                QTRY_VERIFY(choice->isVisible());
                QTest::mouseMove(window, choice->mapToScene({55., 18.}).toPoint());
                QTRY_COMPARE(window->color(), QColor("#fafafa"));
                QTRY_COMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre .mi')).color === 'rgb(69, 103, 137)')"), 1.);
                QVERIFY(preferences->property("omarchyTheme").toString().isEmpty());
                QTest::mouseClick(window, Qt::LeftButton, {}, choice->mapToScene({55., 18.}).toPoint());
            }
            QTRY_VERIFY(!option->isVisible());
        };
        QCOMPARE(window->color(), QColor("#fafafa"));
        openOptions();
        auto *fontsButton = item(window->contentItem(), "fontsButton");
        auto *formatButton = item(window->contentItem(), "formatButton");
        auto *firstTheme = item(window->contentItem(), "mode0");
        QVERIFY(fontsButton && formatButton && firstTheme);
        QVERIFY(fontsButton->y() < formatButton->y() && formatButton->y() < firstTheme->y());
        auto *dark = item(window->contentItem(), "mode1");
        QVERIFY(dark);
        QTest::mouseMove(window, dark->mapToScene({55., 18.}).toPoint());
        QTRY_COMPARE(window->color(), QColor("#121314"));
        QCOMPARE(preferences->property("mode").toInt(), 0);
        QCOMPARE(preferences->property("omarchyTheme").toString(), "paper-white");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dark->isVisible());
        QTRY_COMPARE(window->color(), QColor("#fafafa"));
        selectOption("mode0");
        QTRY_COMPARE(window->color(), QColor("#0e0e10"));
        selectOption("themeMenu", "theme-paper-white");
        QTRY_COMPARE(QSettings().value("omarchyTheme").toString(), "paper-white");
        QTRY_COMPARE(window->color(), QColor("#fafafa"));
        QTRY_COMPARE(measure(page, "Number(getComputedStyle(document.body).color === 'rgb(18, 52, 86)')"), 1.);
        QTRY_COMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre .mi')).color === 'rgb(69, 103, 137)')"), 1.);
        selectOption("mode2");
        QTRY_COMPARE(preferences->property("mode").toInt(), 2);
        QTRY_COMPARE(window->color(), QColor("#ffffff"));
        QCOMPARE(panel->property("color").value<QColor>(), QColor("#fafafd"));
        QTRY_COMPARE(measure(page, "Number(getComputedStyle(document.body).color === 'rgb(32, 32, 32)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre .mi')).color === 'rgb(5, 80, 174)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('blockquote')).borderLeftColor === 'rgb(240, 241, 242)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('blockquote code')).color === 'rgb(59, 59, 59)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('blockquote code')).backgroundColor === 'rgb(206, 206, 206)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre .na')).color === 'rgb(5, 80, 174)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre[data-lang=cs] .nf')).color === 'rgb(130, 80, 223)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre .c')).color === 'rgb(110, 119, 129)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('.bc-alert')).color === 'rgb(189, 41, 12)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre')).borderLeftColor === 'rgb(226, 226, 229)')"), 1.);
        QCOMPARE(measure(page, "parseFloat(getComputedStyle(document.querySelector('pre')).borderLeftWidth)"), 1.);
        const auto row = tree->mapToScene({60., 51.}).toPoint();
        auto *content = tree->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        auto *entry = content->childAt(60, 51);
        QVERIFY(entry);
        QTest::mouseMove(window, row);
        QTRY_COMPARE(entry->property("color").value<QColor>(), QColor("#14000000"));
        QTest::mouseMove(window, {1, 1});
        QTRY_COMPARE(entry->property("color").value<QColor>().alpha(), 0);
        auto *selected = content->childAt(60, 85);
        QVERIFY(selected);
        QCOMPARE(selected->property("color").value<QColor>(), QColor("#25000000"));
        selectOption("mode1");
        QTRY_COMPARE(window->color(), QColor("#121314"));
        QTRY_COMPARE(QSettings().value("mode").toInt(), 1);
        QTRY_COMPARE(measure(page, "Number(getComputedStyle(document.querySelector('.link')).color === 'rgb(72, 160, 199)')"), 1.);
        QCOMPARE(measure(page, "document.querySelectorAll('blockquote > p').length"), 2.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('blockquote')).backgroundColor === 'rgb(36, 37, 38)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('blockquote code')).color === 'rgb(140, 140, 140)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('blockquote code')).backgroundColor === 'rgb(38, 38, 38)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre .na')).color === 'rgb(121, 192, 255)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre[data-lang=cs] .nf')).color === 'rgb(210, 168, 255)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre .c')).color === 'rgb(139, 148, 158)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('.bc-alert')).color === 'rgb(255, 113, 88)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre .mi')).color === 'rgb(121, 192, 255)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('blockquote')).borderLeftColor === 'rgb(42, 43, 44)')"), 1.);
        QCOMPARE(measure(page, "parseFloat(getComputedStyle(document.querySelector('blockquote')).borderLeftWidth)"), 5.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre')).backgroundColor === 'rgb(36, 37, 38)')"), 1.);
        QCOMPARE(measure(page, "parseFloat(getComputedStyle(document.querySelector('pre')).borderLeftWidth)"), 1.);
        BrowserProbe browser;
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_COMPARE(measure(page, "scrollY"), 0.);
        const auto link = page->mapToScene({
            measure(page, "document.querySelector('.link').getBoundingClientRect().left") + 12,
            measure(page, "document.querySelector('.link').getBoundingClientRect().top") + 8
        }).toPoint();
        auto *hint = item(window->contentItem(), "linkHint");
        QVERIFY(hint);
        QTest::mouseMove(window, link);
        QTRY_VERIFY_WITH_TIMEOUT(hint->isVisible(), 250);
        QCOMPARE(hint->property("text").toString(), "https://example.com/");
        const auto docs = page->mapToScene({
            measure(page, "document.querySelectorAll('.link')[1].getBoundingClientRect().left") + 12,
            measure(page, "document.querySelectorAll('.link')[1].getBoundingClientRect().top") + 8
        }).toPoint();
        QTest::mouseMove(window, docs);
        QTRY_COMPARE_WITH_TIMEOUT(hint->property("text").toString(), "https://example.org/docs", 250);
        QTest::mouseMove(window, link);
        QTRY_COMPARE_WITH_TIMEOUT(hint->property("text").toString(), "https://example.com/", 250);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, link);
        QTest::mouseClick(window, Qt::LeftButton, Qt::ControlModifier, link);
        QTRY_COMPARE(browser.urls, QList<QUrl>({QUrl("https://example.com/")}));
        QTest::mouseClick(window, Qt::LeftButton, Qt::MetaModifier, link);
        QTRY_COMPARE(browser.urls.size(), 2);
        QCOMPARE(page->property("url").toUrl(), QUrl("qrc:/reader.html"));
        QTest::mouseMove(window, {600, 300});
        QTRY_VERIFY(!hint->isVisible());
        auto *fonts = window->findChild<QObject *>("fonts");
        QVERIFY(fonts);
        selectOption("fontsButton");
        QTRY_VERIFY(fonts->property("opened").toBool());
        auto *search = item(window->contentItem(), "fontSearch");
        QTRY_VERIFY(search && search->hasActiveFocus());
        auto *family = item(window->contentItem(), "fontRow1");
        QVERIFY(family);
        auto fontPoint = family->mapToScene({40., 16.}).toPoint();
        QTest::mouseMove(window, fontPoint);
        const auto name = family->property("text").toString();
        QVERIFY(!name.isEmpty());
        QTRY_COMPARE(fonts->property("preview").toString(), name);
        QTRY_COMPARE(measure(page, "Number(!!document.body.style.fontFamily)"), 1.);
        QVERIFY(preferences->property("textFont").toString().isEmpty());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!fonts->property("visible").toBool());
        QTRY_COMPARE(measure(page, "Number(!!document.body.style.fontFamily)"), 0.);
        selectOption("fontsButton");
        QTRY_VERIFY(fonts->property("opened").toBool());
        QTest::mouseClick(window, Qt::LeftButton, {}, fontPoint);
        QTRY_COMPARE(QSettings().value("textFont").toString(), name);
        QTRY_VERIFY(!fonts->property("visible").toBool());
        selectOption("fontsButton");
        QTRY_VERIFY(fonts->property("opened").toBool());
        auto *codeTab = item(window->contentItem(), "codeTab");
        QVERIFY(codeTab);
        QTest::mouseClick(window, Qt::LeftButton, {}, codeTab->mapToScene({40., 16.}).toPoint());
        QTRY_VERIFY(search->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Q);
        QTest::keyClick(window, Qt::Key_Z);
        QCOMPARE(search->property("text").toString(), "qz");
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Backspace);
        QVERIFY(measure(page, R"(
            window.fontOf = selector => getComputedStyle(document.querySelector(selector)).fontFamily
            window.headingFont = fontOf('h1')
            window.inlineFont = fontOf('blockquote code')
            window.snippetFont = fontOf('pre code')
            snippetFont.length
        )") > 0);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Down);
        QTRY_COMPARE(measure(page, "Number(!!document.documentElement.style.getPropertyValue('--code-font'))"), 1.);
        QTRY_COMPARE(measure(page, "Number(fontOf('pre code') !== snippetFont)"), 1.);
        QCOMPARE(measure(page, "Number(fontOf('blockquote code') === inlineFont)"), 1.);
        QCOMPARE(measure(page, "Number(fontOf('h1') === headingFont)"), 1.);
        const auto codeName = fonts->property("preview").toString();
        QVERIFY(!codeName.isEmpty());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(QSettings().value("codeFont").toString(), codeName);
        QCOMPARE(QSettings().value("textFont").toString(), name);
        QTRY_VERIFY(!fonts->property("visible").toBool());
        selectOption("formatButton");
        QTRY_VERIFY(backend.property("formatted").toBool());
        QTRY_VERIFY(!backend.busy());
        auto *find = window->findChild<QObject *>("findBar");
        QVERIFY(find);
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_COMPARE(measure(page, "scrollY"), 0.);
        QTest::keyClick(window, Qt::Key_Slash);
        QTRY_VERIFY(find->property("opened").toBool());
        auto *counter = item(window->contentItem(), "findCounter");
        QVERIFY(counter);
        for (auto key : {Qt::Key_S, Qt::Key_O, Qt::Key_M, Qt::Key_E})
            QTest::keyClick(window, key);
        QTRY_COMPARE(counter->property("text").toString(), "1 / 80");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!find->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_N);
        QTRY_COMPARE(counter->property("text").toString(), "2 / 80");
        QTest::keyClick(window, Qt::Key_N, Qt::ShiftModifier);
        QTRY_COMPARE(counter->property("text").toString(), "1 / 80");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!find->property("highlighting").toBool());
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(find->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_X);
        QTest::keyClick(window, Qt::Key_Z);
        QTRY_COMPARE(counter->property("text").toString(), "No matches");
        QCOMPARE(find->property("matches").toInt(), 0);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!find->property("visible").toBool());
        auto *help = window->findChild<QObject *>("help");
        const auto beforeHelp = window->grabWindow();
        QVERIFY(!beforeHelp.isNull());
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        const auto withHelp = window->grabWindow();
        const QPoint sidebar(6, beforeHelp.height() / 2);
        QCOMPARE(withHelp.pixelColor(sidebar), beforeHelp.pixelColor(sidebar));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        const auto html = library.filePath("Code/index.html");
        const auto css = library.filePath("theme.css");
        const auto outside = dir.filePath("outside.css");
        QVERIFY(write(outside, "body { padding-top: 123px }"));
        QVERIFY(QFile::link(outside, library.filePath("linked.css")));
        QVERIFY(write(html, R"(<title>Demo</title><link rel="stylesheet" href="../theme.css">)"
                            R"(<link rel="stylesheet" href="../linked.css"><link rel="stylesheet" href=")"
                            + QUrl::fromLocalFile(outside).toEncoded()
                            + R"("><script>document.title="bad"</script><p>Hello</p>)"));
        QVERIFY(write(css, "body { min-height: 1800px }"));
        backend.open(html, true);
        QVERIFY(!backend.busy() && backend.html().isEmpty());
        backend.openUrls({QUrl::fromLocalFile(html)});
        QCOMPARE(backend.folder(), library.path());
        QTRY_VERIFY(item(window->contentItem(), "htmlPage"));
        auto *preview = item(window->contentItem(), "htmlPage");
        QTRY_COMPARE(preview->property("loadedPath").toString(), html);
        QCOMPARE(preview->property("title").toString(), "Demo");
        QVERIFY(preview->mapToScene({0., 0.}).y() >= header->height());
        QTRY_VERIFY(measure(preview, "document.body.scrollHeight") >= 1800);
        QCOMPARE(measure(preview, "parseFloat(getComputedStyle(document.body).paddingTop)"), 0.);
        QPointer<QQuickItem> original = preview;
        QVERIFY(write(css, "body { min-height: 2300px }"));
        QTRY_VERIFY(!original);
        QTRY_VERIFY(item(window->contentItem(), "htmlPage"));
        preview = item(window->contentItem(), "htmlPage");
        QTRY_COMPARE(preview->property("loadedPath").toString(), html);
        QTRY_VERIFY(measure(preview, "document.body.scrollHeight") >= 2300);
        QVERIFY(!backend.busy() && backend.html().isEmpty());
        QTest::keyClick(window, Qt::Key_PageDown);
        QTRY_VERIFY(measure(preview, "scrollY") > 100);
        QTest::keyClick(window, Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(page->isVisible());
        QTRY_VERIFY(backend.html().contains("&lt;"));
        QTest::keyClick(window, Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(item(window->contentItem(), "htmlPage"));
        QVERIFY(!backend.busy() && backend.html().isEmpty());
        // A Find hit straddling a hard chunk boundary must survive recoloring.
        const auto dense = library.filePath("Code/dense.json");
        const auto json = QByteArray("[\"") + QByteArray(4096 * 15 - 4, 'a') + "some\",42]";
        QVERIFY(write(dense, json));
        backend.setFormatted(false);
        backend.open(dense);
        QTRY_COMPARE(measure(page, "document.querySelectorAll('code[data-lazy] > span').length"), 16.);
        QTRY_VERIFY(measure(page, "CSS.highlights.has('s')", 0) == 1.);
        QCOMPARE(measure(page, "document.querySelector('code').textContent.length"), double(json.size()));
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(find->property("opened").toBool());
        for (auto key : {Qt::Key_S, Qt::Key_O, Qt::Key_M, Qt::Key_E})
            QTest::keyClick(window, key);
        QTRY_COMPARE(counter->property("text").toString(), "1 / 1");
        QTRY_VERIFY(measure(page, "scrollY") > 1000);
        QTRY_VERIFY(measure(page, "CSS.highlights.has('mi')", 0) == 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('code span'), '::highlight(mi)').color === 'rgb(121, 192, 255)')"), 1.);
        QTest::keyClick(window, Qt::Key_F3);
        QTRY_COMPARE(counter->property("text").toString(), "1 / 1");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!find->property("visible").toBool());

        // Reveal a deeply nested tab after changing roots and loading the directories asynchronously.
        QTemporaryDir other;
        QVERIFY(QDir(other.path()).mkpath("A/B"));
        for (int i = 0; i < 40; ++i)
            QVERIFY(write(other.filePath(QString("A/B/%1.md").arg(i)), "Text"));
        const auto last = other.filePath("A/B/Last.md");
        QByteArray snippets = "# End\n\n";
        for (auto lang : {"cs", "zsh", "bash", "csharp", "js", "ts", "py", "python", "javascript", "typescript"})
            snippets += QByteArray("```") + lang + "\n# example\n```\n\n";
        QVERIFY(write(last, snippets));
        backend.open(other.path());
        backend.open(last, true);
        const int lastTab = backend.tabs().indexOf(last);
        backend.selectTab(0);
        QTRY_VERIFY(backend.html().contains("Lecture"));
        backend.selectTab(lastTab);
        QTRY_COMPARE(tree->property("rows").toInt(), 43);
        QTRY_COMPARE(tree->property("bottomRow").toInt(), 42);
        QTRY_COMPARE(measure(page, "document.querySelectorAll('pre > button.copy').length"), 10.);
        QCOMPARE(measure(page, "document.querySelectorAll('h1').length"), 1.);
        window->resize(480, 640);
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(chapters->isVisible() && item(chapters, "chapter0"));
        QTest::mouseClick(window, Qt::LeftButton, {}, item(chapters, "chapter0")->mapToScene({40, 15}).toPoint());
        QTRY_VERIFY(!chapters->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

int main(int argc, char **argv) {
    QTemporaryDir settings;
    qputenv("XDG_CONFIG_HOME", settings.path().toUtf8());
    QtWebEngineQuick::initialize();
    QGuiApplication app(argc, argv);
    app.setOrganizationName("TeleprompterTests");
    TeleprompterTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "teleprompter_tests.moc"
