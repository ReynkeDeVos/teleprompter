#include "backend.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QSettings>
#include <QUuid>

Backend::Backend() {
    m_formatted = QSettings().value("formatPreview", false).toBool();
    m_timeout.setSingleShot(true);
    m_files.setReadOnly(true);
    m_files.setFilter(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot);
    m_files.setNameFilterDisables(false);
    m_files.setNameFilters({"*.md", "*.markdown", "*.mdx", "*.txt", "*.py", "*.cs", "*.js", "*.mjs",
                            "*.cjs", "*.jsx", "*.ts", "*.tsx", "*.mts", "*.cts", "*.json", "*.jsonc", "*.html", "*.htm", "*.css"});
    m_files.sort(0);
    m_debounce.setInterval(180);
    m_debounce.setSingleShot(true);
    connect(&m_watch, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_watch, &QFileSystemWatcher::directoryChanged, this, [this] {
        if (!m_watch.files().contains(m_path) && QFileInfo::exists(m_path)) m_debounce.start();
    });
    connect(&m_debounce, &QTimer::timeout, this, &Backend::reload);
    connect(this, &Backend::sourceModeChanged, this, [this] { open(m_path); });
}

// Observe the window so a tab switch can move focus between press and release.
bool Backend::eventFilter(QObject *, QEvent *event) {
    if (event->type() == QEvent::WindowDeactivate) {
        emit altHeldChanged(false);
    } else if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Alt && !key->isAutoRepeat())
            emit altHeldChanged(event->type() == QEvent::KeyPress);
    }
    return false;
}

// The packaged reader needs only its own resources. Static HTML may additionally
// use local styles, images and fonts inside the selected project.
void Backend::interceptRequest(QWebEngineUrlRequestInfo &request) {
    using Info = QWebEngineUrlRequestInfo;
    const auto url = request.requestUrl();
    const auto type = request.resourceType();
    if (url == QUrl("qrc:/reader.html") || url == QUrl("qrc:/reader.js")) return;
    if (type == Info::ResourceTypeMainFrame && url.isLocalFile() && url == m_pageUrl) return;
    if (!m_pageUrl.isEmpty() && url.isLocalFile() &&
        (type == Info::ResourceTypeStylesheet || type == Info::ResourceTypeImage || type == Info::ResourceTypeFontResource)) {
        const auto root = QFileInfo(folder()).canonicalFilePath();
        const QFileInfo file(url.toLocalFile());
        if (!root.isEmpty() && file.isFile() && file.canonicalFilePath().startsWith(root + '/')) {
            if (type == Info::ResourceTypeStylesheet && !m_watch.files().contains(file.absoluteFilePath()))
                m_watch.addPath(file.absoluteFilePath());
            return;
        }
    }
    request.block(true);
}

void Backend::savePositions(const QVariantMap &positions) {
    m_positions = positions;
    m_positions.removeIf([this](auto it) { return !m_roots.contains(it.key()); });
    saveSession();
}

void Backend::setHtmlScroll(const QString &path, double y) {
    if (m_roots.contains(path)) m_htmlScroll.insert(path, y);
}

void Backend::setZoom(int percent) {
    percent = qBound(60, percent, 300);
    if (m_path.isEmpty() || percent == zoom()) return;
    m_zoom.insert(m_path, percent);
    saveSession();
    emit zoomChanged();
}

void Backend::setChaptersOpen(bool open) {
    if (m_path.isEmpty() || open == chaptersOpen()) return;
    if (open) m_chaptersOpen.insert(m_path);
    else m_chaptersOpen.remove(m_path);
    saveSession();
    emit chaptersOpenChanged();
}

void Backend::saveSession() const {
    if (qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT")) return;
    QSettings settings;
    settings.setValue("lastFolder", folder());
    settings.setValue("lastPath", m_path);
    settings.remove("tabs");
    settings.beginWriteArray("tabs", m_tabs.size());
    for (int i = 0; i < m_tabs.size(); ++i) {
        settings.setArrayIndex(i);
        settings.setValue("path", m_tabs[i]);
        settings.setValue("folder", m_roots.value(m_tabs[i]));
        settings.setValue("zoom", m_zoom.value(m_tabs[i], 100));
        if (m_chaptersOpen.contains(m_tabs[i])) settings.setValue("chaptersOpen", true);
        if (m_positions.contains(m_tabs[i])) settings.setValue("position", m_positions.value(m_tabs[i]));
        if (m_htmlScroll.value(m_tabs[i]) > 0) settings.setValue("htmlY", m_htmlScroll.value(m_tabs[i]));
    }
    settings.endArray();
}

bool Backend::restore() {
    QSettings settings;
    const auto root = settings.value("lastFolder").toString();
    const auto last = settings.value("lastPath").toString();
    const int legacyZoom = settings.value("zoom", 100).toInt();
    auto restoreTab = [this](const QString &path, const QString &dir, int zoom) {
        const QFileInfo file(path);
        if (!file.isFile()) return;
        const bool inside = QFileInfo(dir).isDir() && !QDir(dir).relativeFilePath(file.absoluteFilePath()).startsWith("../");
        rememberTab(file.absoluteFilePath(), inside ? dir : file.absolutePath());
        m_zoom.insert(file.absoluteFilePath(), qBound(60, zoom, 300));
    };
    const int count = settings.beginReadArray("tabs");
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        const auto path = settings.value("path").toString();
        restoreTab(path, settings.value("folder").toString(), settings.value("zoom", legacyZoom).toInt());
        if (!m_roots.contains(path)) continue;
        if (settings.value("chaptersOpen").toBool()) m_chaptersOpen.insert(path);
        const auto position = settings.value("position").toList();
        if (position.size() == 3) m_positions.insert(path, position);
        if (settings.contains("htmlY")) setHtmlScroll(path, settings.value("htmlY").toDouble());
    }
    settings.endArray();
    // Older versions saved only the active file and its lecture folder.
    if (!count) restoreTab(last, root, legacyZoom);

    if (m_roots.contains(last) || (!count && QFileInfo(last).isDir()))
        open(last);
    else if (!m_tabs.isEmpty() && (!last.isEmpty() || !QFileInfo(root).isDir()))
        open(m_tabs.first());
    else if (QFileInfo(root).isDir())
        open(root);
    else
        return false;
    return true;
}

void Backend::rememberTab(const QString &path, const QString &root) {
    const bool added = !m_roots.contains(path);
    m_roots.insert(path, root);
    if (added) {
        m_tabs.append(path);
        emit tabsChanged();
    }
}

void Backend::openUrls(const QList<QUrl> &urls) {
    QStringList paths;
    for (const auto &url : urls)
        if (url.isLocalFile()) paths.append(QDir::cleanPath(QFileInfo(url.toLocalFile()).absoluteFilePath()));
    if (paths.isEmpty()) {
        emit pickerFailed();
        return;
    }
    // Render only the first file of a multi-selection.
    for (const auto &path : paths)
        if (!m_roots.contains(path) && QFileInfo(path).isFile()) rememberTab(path, QFileInfo(path).absolutePath());
    open(paths.first());
}

void Backend::selectTab(int index) {
    const auto path = m_tabs.value(index);
    if (path.isEmpty() || path == m_path) return;
    open(path);
}

void Backend::closeTab(int index) {
    if (index < 0 || index >= m_tabs.size()) return;
    const auto path = m_tabs.takeAt(index);
    m_roots.remove(path);
    m_positions.remove(path);
    m_htmlScroll.remove(path);
    m_zoom.remove(path);
    m_chaptersOpen.remove(path);
    m_previews.remove(path);
    emit tabClosed(path);
    emit tabsChanged();
    if (path != m_path) saveSession();
    else if (m_tabs.isEmpty()) open(folder());
    else selectTab(qMin(index, int(m_tabs.size()) - 1));
}

void Backend::open(const QString &path, bool fromTree) {
    QFileInfo info(QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
    const auto folderPath = info.isDir() ? info.absoluteFilePath() : info.absolutePath();
    const auto root = fromTree ? folder() : m_roots.value(info.absoluteFilePath(), folderPath);
    if (folder() != root) {
        m_files.setRootPath(root);
        emit folderChanged();
    }
    const auto previous = m_watch.files() + m_watch.directories();
    if (!previous.isEmpty()) m_watch.removePaths(previous);
    m_path = info.isDir() ? QString() : info.absoluteFilePath();
    if (!m_path.isEmpty()) {
        rememberTab(m_path, folder());
        m_watch.addPath(folderPath);
    }
    if (info.exists()) saveSession();
    m_html.clear();
    emit pathChanged();
    emit zoomChanged();
    emit chaptersOpenChanged();
    load();
}

void Backend::setFormatted(bool value) {
    if (m_formatted == value) return;
    m_formatted = value;
    m_previews.clear();
    emit formattedChanged();
    if (m_pageUrl.isEmpty()) load();
}

void Backend::reload() {
    m_previews.remove(m_path);
    load();
}

void Backend::load() {
    m_debounce.stop();
    // Recreate the static view even when only a linked stylesheet changed.
    if (!m_pageUrl.isEmpty()) {
        m_pageUrl.clear();
        emit pageUrlChanged();
    }
    ++m_request;
    m_timeout.stop();
    if (m_busy) {
        // Do not queue a fresh tab behind an obsolete Markdown parse.
        auto *obsolete = m_renderer;
        m_renderer = nullptr;
        obsolete->kill();
    } else if (m_renderer) {
        m_renderer->write("null\n"); // Cancel background work even on cache hits.
    }
    m_busy = false;
    m_source.clear();
    m_error.clear();
    if (m_path.isEmpty()) {
        emit contentChanged();
        return;
    }
    if (!m_watch.files().contains(m_path)) m_watch.addPath(m_path);
    QFile file(m_path);
    constexpr int limit = 2 * 1024 * 1024;
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly)) {
        m_error = "Cannot read this file. Check its location and permissions.";
    } else if (file.size() > limit) {
        m_error = "Choose a text file up to 2 MiB.";
    }
    const auto bytes = m_error.isEmpty() ? file.read(limit + 1) : QByteArray();
    if (bytes.contains('\0') || bytes.size() > limit || file.error() == QFile::ReadError)
        m_error = "Choose a text file up to 2 MiB.";
    if (!m_error.isEmpty() || bytes.isEmpty()) {
        m_html.clear();
        emit contentChanged();
        return;
    }
    if (isHtml() && !m_sourceMode) {
        m_pageUrl = QUrl::fromLocalFile(m_path);
        emit pageUrlChanged();
        emit contentChanged();
        return;
    }

    // Recheck the file even on a cache hit: only the active tab is watched.
    if (auto *preview = m_previews.object(m_path); preview && preview->source == bytes) {
        m_html = preview->html;
        emit contentChanged();
        return;
    }
    m_source = bytes;
    m_busy = true;
    startRenderer();
    const QJsonObject request{{"id", m_request}, {"source", QString::fromUtf8(bytes)},
                              {"ext", QFileInfo(file).suffix().toLower()}, {"format", m_formatted}};
    m_renderer->write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
    m_timeout.start(60000);
    emit contentChanged();
}

Backend::~Backend() {
    if (!m_renderer) return;
    m_renderer->disconnect(this);
    m_renderer->kill();
    m_renderer->waitForFinished();
}

void Backend::startRenderer() {
    if (m_renderer) return;
    QFile renderer(":/render.py");
    if (!renderer.open(QIODevice::ReadOnly)) qFatal("Missing embedded renderer");
    auto *job = m_renderer = new QProcess(this);
    connect(&m_timeout, &QTimer::timeout, job, &QProcess::kill);
    connect(job, &QProcess::readyReadStandardOutput, this, [this, job] {
        if (job == m_renderer) readPreview();
    });
    auto failed = [this, job] {
        job->deleteLater();
        if (job != m_renderer) return;
        m_timeout.stop();
        qWarning().noquote() << job->errorString() << job->readAllStandardError();
        m_renderer = nullptr;
        if (!m_busy) return; // A readable preview survives a failed background task.
        m_busy = false;
        m_error = "Preview failed. Check Python, markdown-it-py and Pygments.";
        emit contentChanged();
    };
    connect(job, &QProcess::finished, this, failed);
    connect(job, &QProcess::errorOccurred, this, [failed](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) failed();
    });
    job->setWorkingDirectory("/");
    job->start("/usr/bin/python", {"-I", "-c", QString::fromUtf8(renderer.readAll()), "--worker"});
}

void Backend::highlight(const QString &request) {
    if (m_busy || m_html.isEmpty()) return;
    startRenderer();
    m_renderer->write(request.toUtf8() + '\n');
}

void Backend::readPreview() {
    while (m_renderer && m_renderer->canReadLine()) {
        const auto line = m_renderer->readLine();
        if (line.startsWith('[')) {
            emit colorsReady(QString::fromUtf8(line));
            continue;
        }
        const auto reply = QJsonDocument::fromJson(line).object();
        if (reply["id"].toInt() != m_request) continue;
        m_timeout.stop();
        m_busy = false;
        const bool finished = reply.contains("formatted");
        const auto html = reply[finished ? "formatted" : "html"].toString();
        if (!finished || !html.isEmpty()) m_html = html;
        if (!m_formatted || finished)
            m_previews.insert(m_path, new Preview{m_source, m_html}, m_source.size() + 2 * m_html.size());
        if (!finished || !html.isEmpty()) emit contentChanged();
    }
}

static void unsubscribe(Backend *backend, const QString &path) {
    QDBusConnection::sessionBus().disconnect("org.freedesktop.portal.Desktop", path,
        "org.freedesktop.portal.Request", "Response", backend, SLOT(picked(uint,QVariantMap,QDBusMessage)));
}

void Backend::pick(bool directory) {
    auto bus = QDBusConnection::sessionBus();
    auto request = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                  "org.freedesktop.portal.FileChooser", "OpenFile");
    const auto token = "lecture" + QUuid::createUuid().toString(QUuid::Id128);
    const auto path = "/org/freedesktop/portal/desktop/request/" + bus.baseService().mid(1).replace('.', '_') + "/" + token;
    QVariantMap options{{"handle_token", token}, {"directory", directory}, {"multiple", !directory},
                        {"current_folder", QFile::encodeName(folder()) + '\0'}};
    request << QString() << QString(directory ? "Open folder" : "Open file") << options;
    if (!bus.connect("org.freedesktop.portal.Desktop", path, "org.freedesktop.portal.Request", "Response",
                this, SLOT(picked(uint,QVariantMap,QDBusMessage)))) {
        emit pickerFailed();
        return;
    }
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(request), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, path] {
        watcher->deleteLater();
        if (watcher->isError()) {
            unsubscribe(this, path);
            emit pickerFailed();
        }
    });
}

void Backend::picked(uint response, const QVariantMap &data, const QDBusMessage &message) {
    unsubscribe(this, message.path());
    if (response == 0) {
        openUrls(QUrl::fromStringList(data.value("uris").toStringList()));
    }
}
