#pragma once

#include <QCache>
#include <QDBusMessage>
#include <QFileSystemModel>
#include <QFileSystemWatcher>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QWebEngineUrlRequestInterceptor>
#include <atomic>

#include "render.h"

class Backend : public QWebEngineUrlRequestInterceptor {
    Q_OBJECT
    Q_PROPERTY(QFileSystemModel *files READ files CONSTANT)
    Q_PROPERTY(QModelIndex root READ root NOTIFY folderChanged)
    Q_PROPERTY(QModelIndex fileIndex READ fileIndex NOTIFY pathChanged)
    Q_PROPERTY(QString folder READ folder NOTIFY folderChanged)
    Q_PROPERTY(QStringList tabs READ tabs NOTIFY tabsChanged)
    Q_PROPERTY(QString path READ path NOTIFY pathChanged)
    Q_PROPERTY(bool isHtml READ isHtml NOTIFY pathChanged)
    Q_PROPERTY(bool sourceMode MEMBER m_sourceMode NOTIFY sourceModeChanged)
    Q_PROPERTY(QUrl pageUrl READ pageUrl NOTIFY pageUrlChanged)
    Q_PROPERTY(QString html READ html NOTIFY contentChanged)
    Q_PROPERTY(QString error READ error NOTIFY contentChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY contentChanged)
    Q_PROPERTY(int zoom READ zoom WRITE setZoom NOTIFY zoomChanged)
    Q_PROPERTY(bool chaptersOpen READ chaptersOpen WRITE setChaptersOpen NOTIFY chaptersOpenChanged)
    Q_PROPERTY(bool formatted MEMBER m_formatted WRITE setFormatted NOTIFY formattedChanged)
public:
    Backend();
    ~Backend() override;
    Q_INVOKABLE void trackAlt(QObject *window) { window->installEventFilter(this); }
    Q_INVOKABLE void highlight(const QString &request);
    bool restore();
    Q_INVOKABLE QVariantMap positions() const { return m_positions; }
    Q_INVOKABLE void savePositions(const QVariantMap &positions);
    Q_INVOKABLE double htmlScroll(const QString &path) const { return m_htmlScroll.value(path); }
    Q_INVOKABLE void setHtmlScroll(const QString &path, double y);
    QFileSystemModel *files() { return &m_files; }
    QModelIndex root() const { return m_files.index(folder()); }
    QModelIndex fileIndex() const { return m_path.isEmpty() ? QModelIndex() : m_files.index(m_path); }
    QString folder() const { return m_files.rootPath(); }
    QStringList tabs() const { return m_tabs; }
    QString path() const { return m_path; }
    bool isHtml() const { return m_path.endsWith(".html", Qt::CaseInsensitive) || m_path.endsWith(".htm", Qt::CaseInsensitive); }
    QUrl pageUrl() const { return m_pageUrl; }
    void interceptRequest(QWebEngineUrlRequestInfo &info) override;
    QString html() const { return m_html; }
    QString error() const { return m_error; }
    bool busy() const { return m_busy; }
    int zoom() const { return m_zoom.value(m_path, 100); }
    void setZoom(int percent);
    bool chaptersOpen() const { return m_chaptersOpen.contains(m_path); }
    void setChaptersOpen(bool open);
    void setFormatted(bool value);
    Q_INVOKABLE void open(const QString &path, bool fromTree = false);
    Q_INVOKABLE void pick(bool directory);
    Q_INVOKABLE void reload();
    Q_INVOKABLE void selectTab(int index);
    Q_INVOKABLE void closeTab(int index);
    Q_INVOKABLE void openUrls(const QList<QUrl> &urls);

signals:
    void altHeldChanged(bool held);
    void folderChanged();
    void tabsChanged();
    void tabClosed(const QString &path);
    void pathChanged();
    void sourceModeChanged();
    void pageUrlChanged();
    void contentChanged();
    void colorsReady(const QString &response);
    void zoomChanged();
    void chaptersOpenChanged();
    void formattedChanged();
    void pickerFailed();

private slots:
    void picked(uint response, const QVariantMap &data, const QDBusMessage &message);

private:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void saveSession() const;
    void rememberTab(const QString &path, const QString &root);
    void load();
    QVariantMap m_positions;
    QHash<QString, double> m_htmlScroll;
    QHash<QString, int> m_zoom;
    QSet<QString> m_chaptersOpen;
    QStringList m_tabs;
    QHash<QString, QString> m_roots;
    struct Preview { QByteArray source; QString html; };
    QCache<QString, Preview> m_previews{16 * 1024 * 1024};
    QFileSystemModel m_files;
    QFileSystemWatcher m_watch;
    QTimer m_debounce;
    QThreadPool m_previewPool, m_colorPool;
    Render::Viewport m_viewport;
    std::atomic<int> m_request = 0, m_colorRequest = 0;
    bool m_busy = false;
    QString m_path, m_html, m_error;
    QUrl m_pageUrl;
    bool m_sourceMode = false;
    bool m_formatted = false;
};
