#include <QQuickWebEngineProfile>
#include <QtWebEngineQuick/qtwebenginequickglobal.h>
#include <QClipboard>
#include <QSaveFile>
#include <QDir>
#include <QDesktopServices>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QtTest>
#include <optional>

#include "backend.h"
#include "theme.h"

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

// A hyprctl that answers with response.json beside it, then counts the call, so a
// counted call never picks up a later response.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\ncat '" + directory.toUtf8() + "/response.json'\necho >> '" + directory.toUtf8()
                       + "/calls'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

// Inspect the document itself. Offscreen Chromium can leave Qt's cached
// contentsSize and scrollPosition unchanged until a compositor frame.
double measure(QQuickItem *view, const QString &script, uint world = 1) {
    auto &engine = *qmlEngine(view);
    auto result = engine.newObject();
    auto callback = engine.evaluate("(box => value => { box.result = value })").call({result});
    QMetaObject::invokeMethod(view, "runJavaScript", Q_ARG(QString, script),
                              Q_ARG(uint, world), Q_ARG(QJSValue, callback));
    if (!QTest::qWaitFor([&] { return result.hasProperty("result"); })) return qQNaN();
    return result.property("result").toNumber();
}

// The real window with a small lecture folder open, starting from default settings.
struct Reader {
    QTemporaryDir dir, library;
    std::optional<Theme> theme;
    std::optional<Backend> backend;
    QStringList warnings;
    std::optional<QQmlApplicationEngine> engine;
    QQuickWindow *window = nullptr;
    QQuickItem *page = nullptr, *tree = nullptr, *panel = nullptr, *chapters = nullptr, *header = nullptr,
               *toolbar = nullptr;

    ~Reader() { QQuickWebEngineProfile::defaultProfile()->setUrlRequestInterceptor(nullptr); }

    void open() {
        QSettings().clear();
        // Use a temporary theme so the test is independent of the desktop.
        QVERIFY(QDir(dir.path()).mkpath("themes/paper-white"));
        QVERIFY(write(dir.filePath("themes/paper-white/colors.toml"), "background = \"#fafafa\"\nforeground = \"#123456\"\n"));
        QVERIFY(write(dir.filePath("themes/paper-white/vscode-theme.json"), "{\"semanticTokenColors\":{\"number\":\"#456789\"}}"));
        QSettings().setValue("omarchyTheme", "paper-white");
        theme.emplace(dir.path());
        backend.emplace();
        QVERIFY(QDir(library.path()).mkdir("Code"));
        QVERIFY(write(library.filePath("Code/data.json"), R"({"answer": 42})"));
        const auto paragraphs = QByteArray("Some text.\n\n").repeated(40);
        QVERIFY(write(library.filePath("Book.md"),
                      "# Lecture\n\n[Reference](https://example.com) [Docs](https://example.org/docs)\n\n"
                      "> Text with `code`.\n>\n> More\n\n```py\nif 1 < 2:\n    print(42)\n```\n\n"
                      "```http\nOPTIONS /posts\nOrigin: https://example.com\n```\n\n"
                      "```bash\n# ! Demo\n# # Topic\n# ? Why\n# // Old\n# TODO: Read\n# * Key\n"
                      "# BUG: Issue\n# HACK: Workaround\n# FIXME: Fix\ncurl \"$HOST\"\n```\n\n"
                      "```cs\n// Demo\nusing BlogApi.Dtos.Posts;\n[Fact]\nvoid Check() {\n"
                      "var results = new List<ValidationResult>();\nValidate(all: true);\n"
                      "app.Run(ctx => Task.FromResult(ctx));\n}\n```\n\n"
                      "```js\nconst count = 1;\nconsole.log(count);\n```\n\n"
                      "```ts\nconst book: Book = { price: 20 };\nconsole.log(book.price);\n```\n\n"
                      "```html\n<p id=\"demo\">Text</p>\n```\n\n```css\n.demo { color: red }\n```\n\n"
                      "```json\n{\"ok\": true}\n```\n\n"
                      + paragraphs + "## Lecture\n\n" + paragraphs));
        backend->open(library.filePath("Book.md"));

        QQuickWebEngineProfile::defaultProfile()->setUrlRequestInterceptor(&*backend);
        engine.emplace();
        QObject::connect(&*engine, &QQmlEngine::warnings, &*engine, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine->rootContext()->setContextProperty("theme", &*theme);
        engine->rootContext()->setContextProperty("backend", &*backend);
        engine->load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine->rootObjects().isEmpty());
        window = qobject_cast<QQuickWindow *>(engine->rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        page = item(window->contentItem(), "page");
        panel = item(window->contentItem(), "panel");
        tree = item(window->contentItem(), "tree");
        chapters = item(window->contentItem(), "chapters");
        header = item(window->contentItem(), "header");
        toolbar = item(window->contentItem(), "settingsButton");
        QVERIFY(page && tree && panel && chapters && header && toolbar);
        QTRY_VERIFY(page->property("ready").toBool());
        QTRY_VERIFY(!backend->busy());
        QTRY_COMPARE(tree->property("rows").toInt(), 2);
        QTRY_COMPARE(measure(page, "document.querySelectorAll('button.copy[aria-label=\"Copy code\"]').length"), 9.);
    }
    void click(int row) {
        QTest::mouseClick(window, Qt::LeftButton, {}, tree->mapToScene({60., 17. + row * 34}).toPoint());
    }
    // Afterwards the rows are Code, data.json and Book.md.
    void expandFolder() {
        click(0);
        QTRY_COMPARE(tree->property("rows").toInt(), 3);
    }
    void reveal() {
        QTest::mouseMove(window, {window->width() / 2, 4});
        QTRY_COMPARE(header->opacity(), 1.);
    }
    void dragEdge(QQuickItem *side, int dx) {
        const auto start = side->mapToScene({side == panel ? side->width() : 0., 200.}).toPoint();
        const auto end = start + QPoint(dx, 0);
        QTest::mouseMove(window, start);
        QTRY_COMPARE(window->cursor().shape(), Qt::SizeHorCursor);
        QTest::mousePress(window, Qt::LeftButton, {}, start);
        QTest::mouseMove(window, (start + end) / 2);
        QTest::mouseMove(window, end);
        QTest::mouseRelease(window, Qt::LeftButton, {}, end);
    }
};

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
    void initTestCase() {
        QQuickStyle::setStyle("Material");
        // CMakeLists.txt finds the test functions by their "void name() {" lines.
        QCOMPARE(staticMetaObject.methodCount() - staticMetaObject.methodOffset(), FOUND_TESTS);
    }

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
        {
            // Starting with a file adds it to the restored tabs, before their preview is ready.
            Backend withFile;
            QVERIFY(withFile.restore());
            withFile.openUrls({QUrl::fromLocalFile(closed)});
            QTRY_VERIFY(withFile.html().contains("Closed"));
            Backend later;
            QVERIFY(later.restore());
            QCOMPARE(later.tabs(), QStringList({notes, code, more, closed}));
            QCOMPARE(later.path(), closed);
            later.closeTab(3);
            later.selectTab(1);
        }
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

    void restoresScrollPositionsAfterRestart() {
        QTemporaryDir library;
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

    void keepsTopLineDuringReflow() {
        QTemporaryDir dir;
        const auto path = dir.filePath("Lesson.md");
        const auto words = QByteArray("What happens if we remove this entry? ").repeated(60);
        QVERIFY(write(path, words + "\n\n## Chapter 3\n\n```py\n# "
                      + words + "\n# ! Read here\n```\n\n" + QByteArray("More.\n\n").repeated(50)));
        Theme theme(dir.path());
        Backend backend;
        backend.open(path);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(480, 480);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *page = item(window->contentItem(), "page");
        QVERIFY(page);
        QTRY_COMPARE(measure(page, "document.querySelectorAll('.bc-alert').length"), 1.);
        QTRY_COMPARE(measure(page, "innerWidth"), 480.);
        // Mark the first character of a wrapped line halfway through the paragraph.
        QVERIFY(measure(page, R"(
            // Wait for Chromium to deliver each scroll before resizing the window.
            addEventListener('scroll', () => window.lastScroll = scrollY)
            const selection = getSelection()
            selection.collapse(document.querySelector('p').firstChild, 1100)
            selection.modify('move', 'backward', 'lineboundary')
            selection.modify('extend', 'forward', 'character')
            selection.anchorOffset
        )") > 0);
        for (auto target : {"getSelection().getRangeAt(0)", "document.querySelector('h2')",
                            "document.querySelector('.bc-alert')"}) {
            const auto top = QString(target) + ".getBoundingClientRect().top";
            const auto position = measure(page, "scrollBy(0, " + top + " - 4); scrollY");
            QTRY_COMPARE(measure(page, "window.lastScroll"), position);
            QTRY_VERIFY(qAbs(measure(page, top) - 4) <= 1);
            for (int width : {680, 560, 480}) {
                window->resize(width, 480);
                QTRY_COMPARE(measure(page, "innerWidth"), double(width));
                QTRY_VERIFY(qAbs(measure(page, top) - 4) <= 1);
            }
        }
        backend.setZoom(150);
        QTRY_COMPARE(measure(page, "parseFloat(getComputedStyle(document.body).fontSize)"), 21.);
        QTRY_VERIFY(qAbs(measure(page, "document.querySelector('.bc-alert').getBoundingClientRect().top") - 4) <= 1);
        const auto end = measure(page, "scrollTo(0, document.body.scrollHeight); scrollY");
        QVERIFY(end > 1000);
        QTRY_COMPARE(measure(page, "window.lastScroll"), end);
        // Growing across the toolbar breakpoint can clamp scrollY before the resize event.
        const QString margin = "parseFloat(getComputedStyle(headings[0]).scrollMarginTop)";
        const QString passage = "document.querySelector('p:nth-last-child(4)').getBoundingClientRect().top";
        const auto top = measure(page, passage);
        const auto twoRows = measure(page, margin, 0);
        window->resize(680, 760);
        QTRY_COMPARE(measure(page, "innerHeight"), 760.);
        QTRY_VERIFY(measure(page, margin, 0) < twoRows);
        QTRY_VERIFY(qAbs(measure(page, passage) - top) <= 1);

        // A chapter jump leaves room for the floating toolbar, even when it changes rows.
        QVERIFY(measure(page, "jumpToChapter(0); scrollY", 0) > 0);
        window->resize(480, 320);
        QTRY_COMPARE(measure(page, "innerWidth"), 480.);
        QTRY_COMPARE(measure(page, margin, 0), twoRows);
        QTRY_VERIFY(qAbs(measure(page, "headings[0].getBoundingClientRect().top", 0) - twoRows) <= 1);

        // Once the whole document fits again, Home should remove any extra scroll space.
        const auto shortFile = dir.filePath("Short.md");
        QVERIFY(write(shortFile, QByteArray("Short paragraph.\n\n").repeated(7)));
        backend.open(shortFile);
        QTRY_COMPARE(measure(page, "document.querySelectorAll('p').length"), 7.);
        QCOMPARE(measure(page, "scrollTo(0, 60); scrollY"), 60.);
        QTRY_COMPARE(measure(page, "window.lastScroll"), 60.);
        window->resize(680, 900);
        QTRY_COMPARE(measure(page, "innerHeight"), 900.);
        QTRY_COMPARE(measure(page, "scrollY"), 60.);
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_COMPARE(measure(page, "document.documentElement.scrollHeight"), 900.);
    }

    void closingTheLastTabOfADeletedFolderOpensHome() {
        QTemporaryDir library;
        const auto path = library.filePath("Notes.md");
        QVERIFY(write(path, "# Notes"));
        Backend backend;
        backend.open(path);
        QVERIFY(library.remove());
        backend.closeTab(0);
        QVERIFY(backend.tabs().isEmpty());
        QVERIFY(backend.path().isEmpty());
        QCOMPARE(backend.folder(), QDir::homePath());
    }

    void wideWindowsCloseTheDrawerAndSpacePressesTheFocusedButton() {
        QTemporaryDir dir;
        const auto path = dir.filePath("Notes.md");
        QVERIFY(write(path, "# Notes\n\n" + QByteArray("Some text.\n\n").repeated(200)));
        Theme theme(dir.path());
        Backend backend;
        backend.open(path);
        backend.setChaptersOpen(true);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *chapters = item(window->contentItem(), "chapters");
        auto *page = item(window->contentItem(), "page");
        auto *settings = item(window->contentItem(), "settingsButton");
        QVERIFY(chapters && page && settings);
        QTRY_VERIFY(item(chapters, "chapter0"));

        window->resize(480, 640);
        QTRY_VERIFY(window->property("overlayTree").toBool());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(!chapters->isVisible());
        window->resize(1120, 800);
        QTRY_VERIFY(chapters->isVisible());

        // Keep the toolbar from hiding while the button has the focus.
        QTest::mouseMove(window, {window->width() / 2, 4});
        QTRY_COMPARE(item(window->contentItem(), "header")->opacity(), 1.);
        settings->forceActiveFocus(Qt::TabFocusReason);
        auto *options = window->findChild<QObject *>("options");
        QVERIFY(options);
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(options->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!options->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(measure(page, "scrollY") > 100);
    }

    void chaptersFollowReadingPosition() {
        QTemporaryDir dir;
        const auto path = dir.filePath("Chapters.md");
        QVERIFY(write(path, "# Chapter 7: Step 1 with a title too long for the chapter panel\n\n"
                      + QByteArray("## Section\n\nA paragraph.\n\n").repeated(36)));
        Theme theme(dir.path());
        Backend backend;
        backend.open(path);
        backend.setChaptersOpen(true);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *panel = item(window->contentItem(), "chapters");
        auto *page = item(window->contentItem(), "page");
        QVERIFY(panel && page);
        QTRY_VERIFY(item(panel, "chapter0"));
        auto *first = item(panel, "chapter0");
        QTRY_VERIFY(first->property("active").toBool());
        auto *title = first->property("contentItem").value<QQuickItem *>();
        QVERIFY(title && title->property("truncated").toBool());
        QCOMPARE(title->property("elide").toInt(), int(Qt::ElideRight));
        QTest::keyClick(window, Qt::Key_End);
        QTRY_VERIFY(measure(page, "scrollY") > 1000);
        QTRY_VERIFY(item(panel, "chapter36"));
        auto *last = item(panel, "chapter36");
        QTRY_VERIFY(last->property("active").toBool());
        QVERIFY(last->mapToScene({0, last->height()}).y() <= window->height());
        auto *previous = item(panel, "chapter35");
        QVERIFY(previous);
        QTest::mouseClick(window, Qt::LeftButton, {}, previous->mapToScene({40, 15}).toPoint());
        QTRY_VERIFY(previous->property("active").toBool());
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_VERIFY(item(panel, "chapter0") && item(panel, "chapter0")->property("active").toBool());
    }

    void copiesSelectionsAndFollowsTreeAndChapters() {
        Reader reader;
        reader.open();
        if (QTest::currentTestFailed()) return;
        auto &backend = *reader.backend;
        auto *window = reader.window;
        auto *page = reader.page, *tree = reader.tree, *panel = reader.panel, *chapters = reader.chapters;
        QVERIFY(page->property("profile").value<QObject *>()->property("offTheRecord").toBool());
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
        reader.click(1);
        QTRY_VERIFY(backend.path().endsWith("data.json"));
        QTRY_VERIFY(backend.html().contains("answer"));
        reader.click(2);
        QTRY_VERIFY(backend.html().contains("Lecture"));
        QTRY_VERIFY(measure(page, "document.body.scrollHeight") > 900);
        auto *clipboard = QGuiApplication::clipboard();
        auto point = [&](const QString &selector, int x) {
            const auto rect = "document.querySelector('" + selector + "').getBoundingClientRect()";
            return page->mapToScene({measure(page, rect + ".left") + x, measure(page, rect + ".top") + 10}).toPoint();
        };
        const auto start = point("blockquote p", 10);
        const auto end = point("pre code", 65);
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
        QVERIFY(!chapters->isVisible());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(chapters->isVisible());
        QTRY_VERIFY(item(chapters, "chapter1"));
        const auto treeWidth = panel->width();
        const auto chapterWidth = chapters->width();
        reader.dragEdge(panel, 48);
        QCOMPARE(panel->width(), treeWidth + 48);
        QCOMPARE(chapters->width(), chapterWidth);
        reader.dragEdge(chapters, -24);
        QCOMPARE(chapters->width(), chapterWidth + 24);
        QTRY_COMPARE(QSettings().value("treeWidth").toInt(), treeWidth + 48);
        QTRY_COMPARE(QSettings().value("chapterWidth").toInt(), chapterWidth + 24);
        QTest::keyClick(window, Qt::Key_Left, Qt::AltModifier);
        QTest::keyClick(window, Qt::Key_Right, Qt::AltModifier | Qt::ShiftModifier);
        QCOMPARE(panel->width(), treeWidth + 24);
        QCOMPARE(chapters->width(), chapterWidth);
        QTest::keyClick(window, Qt::Key_Left, Qt::AltModifier);
        QCOMPARE(panel->width(), treeWidth);
        auto *chapter = item(chapters, "chapter1");
        const auto chapterPoint = chapter->mapToScene({40, 15}).toPoint();
        QTest::mouseMove(window, chapterPoint);
        QTRY_COMPARE(window->cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(window, Qt::LeftButton, {}, chapterPoint);
        QTRY_VERIFY(measure(page, "scrollY") > 900);
        QTRY_VERIFY(chapter->property("active").toBool());
        QVERIFY(chapters->isVisible());
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_COMPARE(measure(page, "scrollY"), 0.);
        reader.click(1);
        QTRY_VERIFY(!chapters->isVisible());
        reader.click(0);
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
        reader.click(1);
        QTRY_COMPARE(measure(page, "scrollY"), 0.);
        reader.click(2);
        QTRY_VERIFY(measure(page, "scrollY") > 100);
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(!panel->isVisible());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(panel->isVisible());
        QVERIFY2(reader.warnings.isEmpty(), qPrintable(reader.warnings.join('\n')));
    }

    void showsAHandOverWhatYouCanClick() {
        Reader reader;
        reader.open();
        if (QTest::currentTestFailed()) return;
        auto *window = reader.window;
        auto *page = reader.page;
        const auto expect = [&](const QString &name, QPointF point, Qt::CursorShape shape) {
            QTest::mouseMove(window, point.toPoint());
            QTRY_VERIFY2(window->cursor().shape() == shape, qPrintable(name));
        };
        const auto expectOver = [&](const QString &name, Qt::CursorShape shape = Qt::PointingHandCursor) {
            QTRY_VERIFY2(item(window->contentItem(), name), qPrintable(name));
            auto *target = item(window->contentItem(), name);
            QTRY_VERIFY2(target->isVisible(), qPrintable(name));
            expect(name, target->mapToScene({target->width() / 2, target->height() / 2}), shape);
        };
        const auto expectInPage = [&](const QString &selector, Qt::CursorShape shape) {
            const auto rect = "document.querySelector('" + selector + "').getBoundingClientRect()";
            expect(selector, page->mapToScene({measure(page, rect + ".left") + 12, measure(page, rect + ".top") + 10}), shape);
        };
        const auto open = [&](const char *name) {
            auto *popup = window->findChild<QObject *>(name);
            QVERIFY(popup && QMetaObject::invokeMethod(popup, "open"));
            QTRY_VERIFY2(popup->property("opened").toBool(), name);
        };
        const auto close = [&](const char *name) {
            auto *popup = window->findChild<QObject *>(name);
            QVERIFY(popup && QMetaObject::invokeMethod(popup, "close"));
            QTRY_VERIFY2(!popup->property("visible").toBool(), name);
        };
        reader.expandFolder();
        reader.click(1);
        reader.click(2);
        QTRY_VERIFY(measure(page, "document.querySelectorAll('.copy').length") > 0);
        // Alternate with the text so that no check passes on the previous shape.
        for (const auto &selector : {".link[href]", "button.copy"}) {
            expectInPage("blockquote p", Qt::IBeamCursor);
            expectInPage(selector, Qt::PointingHandCursor);
        }
        expectInPage("blockquote p", Qt::IBeamCursor);
        expect("tree row", reader.tree->mapToScene({60., 17.}), Qt::PointingHandCursor);
        for (const auto &name : {"settingsButton", "tab1", "closeTab1"}) {
            reader.reveal();
            expectOver("folder", Qt::ArrowCursor);
            expectOver(name);
        }
        open("options");
        for (const auto &name : {"fontsButton", "mode1", "themeMenu"}) expectOver(name);
        QTest::mouseClick(window, Qt::LeftButton, {}, item(window->contentItem(), "themeMenu")->mapToScene({55., 18.}).toPoint());
        expectOver("theme-paper-white");
        close("options");
        open("fonts");
        for (const auto &name : {"codeTab", "fontRow1"}) {
            expectOver("fontSearch", Qt::IBeamCursor);
            expectOver(name);
        }
        close("fonts");
        open("pickerError");
        const auto buttons = window->findChild<QObject *>("pickerError")->property("footer").value<QQuickItem *>();
        expect("OK", buttons->mapToScene({buttons->width() - 40, buttons->height() / 2}), Qt::PointingHandCursor);
        close("pickerError");
        reader.backend->closeTab(1);
        reader.backend->closeTab(0);
        expectOver("openFile");
        reader.reveal();
        expectOver("settingsButton");
        expectOver("zoomValue", Qt::ArrowCursor); // Disabled without a file.
        QVERIFY2(reader.warnings.isEmpty(), qPrintable(reader.warnings.join('\n')));
    }

    void switchesTabsAndHidesTheToolbar() {
        Reader reader;
        reader.open();
        if (QTest::currentTestFailed()) return;
        auto &backend = *reader.backend;
        const auto &library = reader.library;
        auto *window = reader.window;
        auto *page = reader.page, *panel = reader.panel, *chapters = reader.chapters,
             *header = reader.header, *toolbar = reader.toolbar;
        reader.expandFolder();
        reader.click(1);
        QTRY_VERIFY(backend.html().contains("answer"));
        reader.click(2);
        QTRY_VERIFY(measure(page, "document.body.scrollHeight") > 900);
        QTest::keyClick(window, Qt::Key_PageDown);
        QTRY_VERIFY(measure(page, "scrollY") > 100);
        auto *zoomValue = item(window->contentItem(), "zoomValue");
        QVERIFY(zoomValue);
        reader.reveal();
        auto *folder = item(window->contentItem(), "folder");
        QVERIFY(folder);
        const auto folderTop = folder->mapToScene({0., 0.}).y();
        QVERIFY(folderTop >= header->height());
        QCOMPARE(backend.tabs().size(), 2);
        auto *number = item(header, "tabNumber1");
        QVERIFY(number && !number->isVisible());
        QTest::keyPress(window, Qt::Key_Alt);
        QVERIFY(number->isVisible());
        QCOMPARE(number->property("text").toString(), "2");
        QTest::keyRelease(window, Qt::Key_Alt);
        QVERIFY(!number->isVisible());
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
        reader.reveal();
        const auto percent = zoomValue->mapToScene({20., 15.}).toPoint();
        QTest::mouseMove(window, percent);
        auto *zoomHint = zoomValue->findChild<QObject *>("shortcutHint");
        QVERIFY(zoomHint && !zoomHint->property("visible").toBool());
        QTRY_VERIFY(zoomHint->property("opened").toBool());
        QCOMPARE(zoomHint->property("text").toString(), "Reset zoom  Ctrl+0");
        wheel(120, Qt::NoModifier, percent);
        QTRY_COMPARE(zoomValue->property("text").toString(), "110%");
        QTest::mouseClick(window, Qt::LeftButton, {}, percent);
        QCOMPARE(zoomValue->property("text").toString(), "100%");
        const auto width = page->width();
        QTest::keyClick(window, Qt::Key_Z);
        QTest::mouseMove(window, {600, 300});
        QTRY_VERIFY(!zoomHint->property("visible").toBool());
        QTRY_COMPARE(QSettings().value("autoHide", true).toBool(), false);
        QVERIFY(panel->isVisible());
        QCOMPARE(page->width(), width);
        QCOMPARE(page->mapToScene({0., 0.}).y(), header->height());
        reader.click(1);
        QTRY_VERIFY(backend.html().contains("answer"));
        QTest::qWait(2250); // Longer than the hide delay and fade combined.
        QVERIFY(panel->isVisible() && toolbar->isVisible());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(!panel->isVisible());
        QTest::keyClick(window, Qt::Key_Z);
        QTRY_COMPARE(QSettings().value("autoHide").toBool(), true);
        QTRY_VERIFY(!toolbar->isVisible());
        QVERIFY(!panel->isVisible());
        QTest::keyPress(window, Qt::Key_Alt);
        QTRY_COMPARE(header->opacity(), 1.);
        auto *firstNumber = item(header, "tabNumber0");
        QVERIFY(firstNumber && firstNumber->isVisible());
        QTest::keyRelease(window, Qt::Key_Alt);
        QTRY_VERIFY(!toolbar->isVisible());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(panel->isVisible());
        QCOMPARE(page->width(), width);
        reader.reveal();
        reader.click(2);
        QTRY_VERIFY(backend.html().contains("Lecture"));
        QTRY_COMPARE(measure(page, "parseFloat(getComputedStyle(document.body).fontSize)"), 14.);
        QCOMPARE(measure(page, "parseFloat(getComputedStyle(document.querySelector('h1')).fontSize)"), 28.);
        reader.reveal();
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
        QVERIFY2(reader.warnings.isEmpty(), qPrintable(reader.warnings.join('\n')));
    }

    void previewsAndSavesThemesAndFonts() {
        Reader reader;
        reader.open();
        if (QTest::currentTestFailed()) return;
        auto &backend = *reader.backend;
        auto *window = reader.window;
        auto *page = reader.page, *tree = reader.tree, *panel = reader.panel, *toolbar = reader.toolbar;
        reader.expandFolder();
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
            reader.reveal();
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
        QTest::keyClick(window, Qt::Key_Comma, Qt::ControlModifier);
        QTRY_VERIFY(window->findChild<QObject *>("options")->property("opened").toBool());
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
        // VS Code 1.151 with semantic highlighting, Pylance and the C# extension.
        auto checkSyntax = [&](bool dark) {
            auto check = [&](QString selector, int lightColor, int darkColor) {
                const auto script = QString(R"(
                    getComputedStyle(document.querySelector('pre%1')).color.match(/\d+/g)
                        .reduce((rgb, n) => (rgb << 8) | Number(n), 0)
                )").arg(selector);
                QCOMPARE(measure(page, script), double(dark ? darkColor : lightColor));
            };
            check("[data-lang=py] .mi", 0x098658, 0xb5cea8);
            check("[data-lang=py] .nb", 0x8250df, 0xd2a8ff);
            check("[data-lang=py] .flow", 0xaf00db, 0xc586c0);
            check("[data-lang=py] .o", 0x000000, 0xd4d4d4);
            check("[data-lang=py] .bracket0", 0x0431fa, 0xffd700);
            check("[data-lang=cs] .k", 0xcf222e, 0xff7b72);
            check("[data-lang=cs] .nn", 0x267f99, 0x4ec9b0);
            check("[data-lang=cs] .nn.operator", 0x000000, 0xd4d4d4);
            check("[data-lang=cs] .na.type-name", 0x267f99, 0x4ec9b0);
            check("[data-lang=cs] .n", 0x1f2328, 0xc9d1d9);
            check("[data-lang=cs] .parameter + .p + .k", 0xcf222e, 0xff7b72);
            check("[data-lang=cs] .bracket1", 0x319331, 0xda70d6);
            check("[data-lang=cs] .parameter", 0x953800, 0xffa657);
            check("[data-lang=cs] .type-name", 0x267f99, 0x4ec9b0);
            check("[data-lang=cs] .nf", 0x8250df, 0xd2a8ff);
            check(" .bc-heading", 0x087140, 0x18b566);
            check(" .bc-alert", 0xbd290c, 0xff2d00);
            check(" .bc-question", 0x0a629d, 0x3498db);
            check(" .bc-strike", 0x474747, 0x474747);
            check(" .bc-todo", 0x994800, 0xff8c00);
            check(" .bc-highlight", 0x3c701e, 0x98c379);
            check(" .bc-bug", 0xa20a55, 0xe84393);
            check(" .bc-hack", 0x6f3485, 0x9b59b6);
            check(" .bc-fix", 0xa21850, 0xfd79a8);
            check("[data-lang=bash] .command", 0x953800, 0xffa657);
            check("[data-lang=js] .constant", 0x0550ae, 0x79c0ff);
            check("[data-lang=js] .bracket0 + .n", 0x0550ae, 0x79c0ff);
            check("[data-lang=ts] .type-name", 0x267f99, 0x4ec9b0);
            check("[data-lang=ts] .object-key", 0x001080, 0x9cdcfe);
            check("[data-lang=ts] .number", 0x098658, 0xb5cea8);
            check("[data-lang=html] .na", 0xe50000, 0x9cdcfe);
            check("[data-lang=html] .html-string", 0x0000ff, 0xa5d6ff);
            check("[data-lang=css] .selector", 0x800000, 0xd7ba7d);
            check("[data-lang=css] .css-value", 0x0451a5, 0xce9178);
            check("[data-lang=json] .nt", 0x116329, 0x7ee787);
            check("[data-lang=json] .kc", 0x0000ff, 0x569cd6);
        };
        checkSyntax(false);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('blockquote')).borderLeftColor === 'rgb(240, 241, 242)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('blockquote code')).color === 'rgb(59, 59, 59)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('blockquote code')).backgroundColor === 'rgb(206, 206, 206)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre .na')).color === 'rgb(5, 80, 174)')"), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre .c')).color === 'rgb(110, 119, 129)')"), 1.);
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
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('pre .c')).color === 'rgb(139, 148, 158)')"), 1.);
        checkSyntax(true);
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
        QVERIFY2(reader.warnings.isEmpty(), qPrintable(reader.warnings.join('\n')));
    }

    void findsTextAndOpensStaticPages() {
        Reader reader;
        reader.open();
        if (QTest::currentTestFailed()) return;
        auto &backend = *reader.backend;
        const auto &library = reader.library;
        const auto &dir = reader.dir;
        auto *window = reader.window;
        auto *page = reader.page, *tree = reader.tree, *chapters = reader.chapters, *header = reader.header;
        auto *preferences = window->findChild<QObject *>("preferences");
        QVERIFY(preferences);
        preferences->setProperty("mode", 1);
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
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('code span'), '::highlight(mi)').color === 'rgb(181, 206, 168)')"), 1.);
        QTRY_COMPARE(measure(page, "Number(CSS.highlights.has('bracket0'))", 0), 1.);
        QCOMPARE(measure(page, "Number(getComputedStyle(document.querySelector('code span'), '::highlight(bracket0)').color === 'rgb(255, 215, 0)')"), 1.);
        QTest::keyClick(window, Qt::Key_F3);
        QTRY_COMPARE(counter->property("text").toString(), "1 / 1");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!find->property("visible").toBool());

        preferences->setProperty("mode", 0);
        QTRY_COMPARE(measure(page, "Number(CSS.highlights.has('p') && !CSS.highlights.has('bracket0'))", 0), 1.);
        preferences->setProperty("mode", 1);
        QTRY_COMPARE(measure(page, "Number(CSS.highlights.has('bracket0'))", 0), 1.);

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
        reader.reveal();
        auto *strip = item(window->contentItem(), "tabStrip");
        QVERIFY(strip && strip->property("overflow").toBool());
        QTRY_VERIFY(strip->property("atXEnd").toBool());
        QTest::keyClick(window, Qt::Key_PageUp, Qt::AltModifier);
        QTRY_VERIFY(!strip->property("atXEnd").toBool());
        QTest::keyClick(window, Qt::Key_PageDown, Qt::AltModifier);
        QTRY_VERIFY(strip->property("atXEnd").toBool());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(chapters->isVisible() && item(chapters, "chapter0"));
        reader.dragEdge(chapters, -300);
        QCOMPARE(page->width(), window->width());
        QVERIFY(chapters->width() < window->width());
        QTest::mouseClick(window, Qt::LeftButton, {}, item(chapters, "chapter0")->mapToScene({40, 15}).toPoint());
        QTRY_VERIFY(!chapters->isVisible());
        QVERIFY2(reader.warnings.isEmpty(), qPrintable(reader.warnings.join('\n')));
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
