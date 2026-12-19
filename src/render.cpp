#include "render.h"

#include <QDeadlineTimer>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <md4c.h>
#include <future>

namespace Render {

QString languageKey(const QString &language) {
    static const QHash<QString, QString> aliases{
        {"htm", "html"},  {"markdown", "md"}, {"mdown", "md"},      {"mkd", "md"},    {"javascript", "js"},
        {"mjs", "js"},    {"cjs", "js"},      {"typescript", "ts"}, {"mts", "ts"},    {"cts", "ts"},
        {"python", "py"}, {"python3", "py"},  {"py3", "py"},        {"csharp", "cs"}, {"c#", "cs"}};
    const auto key = language.toLower();
    return aliases.value(key, key);
}

namespace {

struct Formatter {
    const Cancelled &cancelled;
    QDeadlineTimer deadline{4000};

    QString run(const QString &program, QStringList args, const QString &source, bool batch = false) const {
        if (deadline.hasExpired() || source.trimmed().isEmpty() || (cancelled && cancelled())) return {};
        QProcess job;
        job.setWorkingDirectory("/");
        job.setStandardErrorFile(QProcess::nullDevice());
        job.start(program, args);
        job.write(source.toUtf8());
        job.closeWriteChannel();
        while (!job.waitForFinished(qMin<qint64>(50, deadline.remainingTime()))) {
            if (job.state() == QProcess::NotRunning) return {};
            if (deadline.hasExpired() || (cancelled && cancelled())) {
                job.kill();
                job.waitForFinished();
                return {};
            }
        }
        if (job.exitStatus() != QProcess::NormalExit || (!batch && job.exitCode())) return {};
        const auto bytes = job.readAllStandardOutput();
        if (!bytes.isValidUtf8()) return {};
        auto text = QString::fromUtf8(bytes).replace("\r\n", "\n").replace('\r', '\n');
        return text.trimmed().isEmpty() ? QString() : text;
    }

    QString format(const QString &source, const QString &ext) const {
        static const QSet<QString> oxfmt{"md",   "mdx",   "js",    "jsx",  "ts", "tsx",
                                         "json", "jsonc", "json5", "html", "css"};
        QString result;
        if (ext == "py")
            result = run("ruff", {"format", "--isolated", "-"}, source);
        else if (ext == "cs")
            result =
                run("csharpier",
                    {"format", "--no-cache", "--no-msbuild-check", "--write-stdout", "--stdin-path", "/snippet.cs"},
                    source);
        else if (oxfmt.contains(ext))
            result = run("oxfmt", {"--stdin-filepath", "/snippet." + ext}, source);
        return result.isEmpty() ? source : result;
    }
};

struct Fence {
    int position;
    QString language, text;
};

void formatFences(QList<Fence> &fences, const Formatter &formatter) {
    QList<int> cs, py;
    QString payload;
    for (int i = 0; i < fences.size(); ++i) {
        const auto &f = fences[i];
        const auto key = languageKey(f.language);
        if (key == "cs" && !f.text.contains(QChar(3))) {
            payload += "/s" + QString::number(cs.size()) + ".cs\003" + f.text + "\003";
            cs.append(i);
        } else if (key == "py")
            py.append(i);
    }
    std::future<QString> batch;
    if (!cs.isEmpty())
        batch =
            std::async(std::launch::async, [&] { return formatter.run("csharpier", {"pipe-files"}, payload, true); });
    QHash<QString, QString> cache;
    for (int i : py) {
        auto &text = fences[i].text;
        if (!cache.contains(text)) cache.insert(text, formatter.format(text, "py"));
        text = cache.value(text);
    }
    if (!batch.valid()) return;
    auto parts = batch.get().split(QChar(3));
    if (parts.size() != cs.size() + 1 || !parts.last().isEmpty()) return;
    for (int i = 0; i < cs.size(); ++i)
        if (!parts[i].trimmed().isEmpty()) fences[cs[i]].text = parts[i];
}

QString blockTag(MD_BLOCKTYPE type, void *detail) {
    switch (type) {
    case MD_BLOCK_QUOTE: return "blockquote";
    case MD_BLOCK_UL: return "ul";
    case MD_BLOCK_OL: return "ol";
    case MD_BLOCK_LI: return "li";
    case MD_BLOCK_H: return "h" + QString::number(static_cast<MD_BLOCK_H_DETAIL *>(detail)->level);
    case MD_BLOCK_P: return "p";
    case MD_BLOCK_TABLE: return "table";
    case MD_BLOCK_THEAD: return "thead";
    case MD_BLOCK_TBODY: return "tbody";
    case MD_BLOCK_TR: return "tr";
    case MD_BLOCK_TH: return "th";
    case MD_BLOCK_TD: return "td";
    default: return {};
    }
}

QString spanTag(MD_SPANTYPE type) {
    switch (type) {
    case MD_SPAN_EM: return "em";
    case MD_SPAN_STRONG: return "strong";
    case MD_SPAN_CODE: return "code";
    case MD_SPAN_A: return "a";
    case MD_SPAN_DEL: return "s";
    default: return {};
    }
}

QString attribute(const MD_ATTRIBUTE &a) {
    return QString::fromUtf8(a.text, a.size);
}

// Only emit reader markup. Raw HTML is text, images contribute their alt text.
struct Markdown {
    const Cancelled &cancelled;
    QString html = QStringLiteral("");
    QString blocked;
    QList<Fence> fences;
    QList<int> tableBreaks;

    QByteArrayView input;
    int nextLine = -1;
    int containers = 0, paragraphLines = 0;
    bool inCode = false, fenced = false, finalLine = false, inTable = false;
    int images = 0;

    Markdown(const Cancelled &cancelled, const QByteArray &input) : cancelled(cancelled), input(input) {}

    static int enter(MD_BLOCKTYPE type, void *detail, void *data) {
        auto &md = *static_cast<Markdown *>(data);
        if (md.cancelled && md.cancelled()) return 1;
        if (type == MD_BLOCK_LI || type == MD_BLOCK_QUOTE) ++md.containers;
        md.paragraphLines = type == MD_BLOCK_P && !md.containers ? 1 : 0;
        if (type == MD_BLOCK_TABLE) md.inTable = true;
        if (!md.html.isEmpty() && !md.html.endsWith('\n') && (type != MD_BLOCK_CODE || md.html.endsWith("<li>")))
            md.html += '\n';
        if (type == MD_BLOCK_CODE) {
            md.inCode = true;
            const auto code = static_cast<MD_BLOCK_CODE_DETAIL *>(detail);
            md.fenced = code->fence_char;
            const auto info = quintptr(code->info.text) - quintptr(md.input.data());
            md.nextLine = info < size_t(md.input.size()) ? md.input.indexOf('\n', info) + 1 : -1;
            md.fences.append({int(md.html.size()), attribute(code->lang), {}});
        } else if (type == MD_BLOCK_HR)
            md.html += "<hr />\n";
        else if (auto tag = blockTag(type, detail); !tag.isEmpty()) {
            md.html += "<" + tag;
            if (type == MD_BLOCK_OL) {
                auto start = static_cast<MD_BLOCK_OL_DETAIL *>(detail)->start;
                if (start != 1) md.html += " start=\"" + QString::number(start) + "\"";
            } else if (type == MD_BLOCK_TH || type == MD_BLOCK_TD) {
                auto align = static_cast<MD_BLOCK_TD_DETAIL *>(detail)->align;
                if (align != MD_ALIGN_DEFAULT)
                    md.html += QString(" style=\"text-align:%1\"")
                                   .arg(align == MD_ALIGN_LEFT    ? "left"
                                        : align == MD_ALIGN_RIGHT ? "right"
                                                                  : "center");
            }
            md.html += ">";
            if (type == MD_BLOCK_QUOTE || type == MD_BLOCK_UL || type == MD_BLOCK_OL || type == MD_BLOCK_TABLE ||
                type == MD_BLOCK_THEAD || type == MD_BLOCK_TR || type == MD_BLOCK_TBODY)
                md.html += '\n';
        }
        return 0;
    }

    static int leave(MD_BLOCKTYPE type, void *detail, void *data) {
        auto &md = *static_cast<Markdown *>(data);
        if (type == MD_BLOCK_LI || type == MD_BLOCK_QUOTE) --md.containers;
        if (type == MD_BLOCK_TABLE) md.inTable = false;
        if (type == MD_BLOCK_CODE) {
            md.inCode = false;
            if (!md.fenced)
                md.html += "<pre><code>" + md.fences.takeLast().text.toHtmlEscaped() + "</code></pre>";
            md.html += '\n';
        } else if (auto tag = blockTag(type, detail); !tag.isEmpty())
            md.html += "</" + tag + ">\n";
        return 0;
    }

    static QString altMarker(MD_SPANTYPE type) {
        switch (type) {
        case MD_SPAN_EM: return "*";
        case MD_SPAN_STRONG: return "**";
        case MD_SPAN_CODE: return "`";
        case MD_SPAN_DEL: return "~~";
        case MD_SPAN_SUBSCRIPT: return "~";
        default: return {};
        }
    }

    static int open(MD_SPANTYPE type, void *detail, void *data) {
        auto &md = *static_cast<Markdown *>(data);
        if (type == MD_SPAN_CODE) md.nextLine = -1;
        if (type == MD_SPAN_IMG) ++md.images;
        if (md.images) {
            md.html += altMarker(type);
            return 0;
        }
        if (type == MD_SPAN_SUBSCRIPT)
            md.html += '~';
        else if (type == MD_SPAN_A) {
            auto url = attribute(static_cast<MD_SPAN_A_DETAIL *>(detail)->href).replace("&amp;", "&").replace('"', "%22");
            static const QRegularExpression unsafe(
                R"(^(?:javascript|vbscript|file|data(?!:image/(?:gif|png|jpeg|webp);)):)",
                QRegularExpression::CaseInsensitiveOption);
            if (unsafe.match(url).hasMatch()) {
                md.blocked = url.toHtmlEscaped();
                md.html += '[';
                return 0;
            }
            md.html += "<a class=\"link\"";
            if (url.startsWith("http://", Qt::CaseInsensitive) || url.startsWith("https://", Qt::CaseInsensitive))
                md.html += " href=\"" + url.toHtmlEscaped() + "\" target=\"_blank\" rel=\"noopener noreferrer\"";
            md.html += ">";
        } else if (auto tag = spanTag(type); !tag.isEmpty())
            md.html += "<" + tag + ">";
        return 0;
    }

    static int close(MD_SPANTYPE type, void *, void *data) {
        auto &md = *static_cast<Markdown *>(data);
        if (type == MD_SPAN_IMG)
            --md.images;
        else if (md.images)
            md.html += altMarker(type);
        else {
            if (type == MD_SPAN_SUBSCRIPT)
                md.html += '~';
            else if (type == MD_SPAN_A && !md.blocked.isEmpty()) {
                md.html += "](" + md.blocked + ")";
                md.blocked.clear();
            } else
                md.html += "</" + spanTag(type) + ">";
        }
        return 0;
    }

    // MD4C emits the remaining indent as spaces. Recover the original tabs after list and quote prefixes.
    void restoreTabs(QString &code, int end) const {
        const int spaces = code.size() - code.lastIndexOf('\n') - 1;
        int start = end;
        while (start && (input[start - 1] == ' ' || input[start - 1] == '\t')) --start;
        if (!input.sliced(start, end - start).contains('\t')) return;
        int column = start ? start - input.lastIndexOf('\n', start - 1) - 1 : 0;
        auto advance = [&](int i) { column += input[i] == '\t' ? 4 - column % 4 : 1; };
        const int initial = column;
        for (int i = start; i < end; ++i) advance(i);
        const int skip = column - spaces;
        if (skip < initial) return;
        column = initial;
        while (column < skip) advance(start++);
        code.chop(spaces);
        code += QString(column - skip, ' ') + QString::fromLatin1(input.sliced(start, end - start));
    }

    // MD4C needs a blank line before a table that interrupts a paragraph.
    void checkTable(int offset, int size, const QString &row) {
        if (offset < 2 || input[offset - 1] != '\n') return;
        const int end = offset + size;
        if (end < input.size() && input[end] != '\n' && input[end] != '\r') return;
        static const QRegularExpression delimiter(R"(^\|?([ \t]*:?-+:?[ \t]*\|)+([ \t]*:?-+:?)?[ \t]*$)");
        if (!delimiter.match(row).hasMatch()) return;
        const int start = input.lastIndexOf('\n', offset - 2) + 1;
        auto header = input.sliced(start, offset - 1 - start).trimmed();
        auto columns = [](auto line) { return 1 + line.count('|') - line.startsWith('|') - line.endsWith('|'); };
        if (!header.contains('|') || columns(header) - header.count("\\|") != columns(row.trimmed())) return;
        tableBreaks.append(start);
        paragraphLines = 0;
    }

    static int text(MD_TEXTTYPE type, const char *bytes, MD_SIZE size, void *data) {
        auto &md = *static_cast<Markdown *>(data);
        const auto value = QString::fromUtf8(bytes, size);
        const auto offset = quintptr(bytes) - quintptr(md.input.data());
        if (md.paragraphLines && (type == MD_TEXT_SOFTBR || type == MD_TEXT_BR)) ++md.paragraphLines;
        if (md.paragraphLines >= 3 && type == MD_TEXT_NORMAL && value.contains('|') &&
            offset < size_t(md.input.size()))
            md.checkTable(offset, size, value);
        if (md.inCode) {
            auto &code = md.fences.last().text;
            if (md.fenced && offset < size_t(md.input.size())) {
                if (code.endsWith(' ')) md.restoreTabs(code, offset);
                md.nextLine = offset + size;
            } else if (md.fenced && value == "\n" && md.nextLine >= 0) {
                int &i = md.nextLine;
                const int start = i;
                while (i < md.input.size() && (md.input[i] == ' ' || md.input[i] == '\t')) ++i;
                if (i > start && code.endsWith(' ')) md.restoreTabs(code, i);
                if (i < md.input.size() && md.input[i] == '\r') ++i;
                if (i < md.input.size() && md.input[i] == '\n') ++i;
            }
            // MD4C supplies a synthetic newline for a fence still open at EOF.
            if (!md.finalLine) code += value;
            md.finalLine = md.fenced && bytes + size == md.input.end();
        } else if (type == MD_TEXT_CODE) {
            // Outside lists and quotes, indentation after a soft break belongs to the code span.
            if (!md.containers && offset < size_t(md.input.size())) {
                if (md.nextLine >= 0 && md.nextLine < int(offset)) {
                    auto gap = md.input.sliced(md.nextLine, offset - md.nextLine);
                    if (gap.startsWith("\r\n")) gap = gap.sliced(1);
                    if (gap.startsWith('\n') && gap.trimmed().isEmpty())
                        md.html += QString::fromLatin1(gap.sliced(1));
                }
                md.nextLine = offset + size;
            }
            md.html += md.inTable ? value.toHtmlEscaped().replace("\\|", "|") : value.toHtmlEscaped();
        } else if (type == MD_TEXT_BR)
            md.html += "<br />\n";
        else if (!md.images && type == MD_TEXT_ENTITY)
            md.html += value;
        else
            md.html += value.toHtmlEscaped();
        return 0;
    }
};
} // namespace

QString preview(QString source, QString language, bool format, const Cancelled &cancelled) {
    const auto ext = languageKey(language);
    Formatter formatter{cancelled};
    if (format) source = formatter.format(source, ext);
    const bool lazy = source.size() > 32768 || (source.size() > 16384 && source.toUcs4().size() > 16384);
    if (ext != "md" && ext != "mdx") return code(source, language, lazy, cancelled);
    const auto bytes = source.toUtf8();
    Markdown md(cancelled, bytes);
    // Distinguish literal single tildes from double-tilde strikethrough.
    MD_PARSER parser{0,
                     MD_FLAG_NOHTML | MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH | MD_FLAG_SUBSCRIPTS,
                     Markdown::enter,
                     Markdown::leave,
                     Markdown::open,
                     Markdown::close,
                     Markdown::text,
                     nullptr,
                     nullptr};
    if (md_parse(bytes.constData(), bytes.size(), &parser, &md)) return {};
    QByteArray separated;
    if (!md.tableBreaks.isEmpty()) {
        separated.reserve(bytes.size() + md.tableBreaks.size());
        int start = 0;
        for (int pos : std::as_const(md.tableBreaks)) {
            separated.append(bytes.constData() + start, pos - start).append('\n');
            start = pos;
        }
        separated.append(bytes.constData() + start, bytes.size() - start);
        md.html.clear();
        md.fences.clear();
        md.input = separated;
        if (md_parse(separated.constData(), separated.size(), &parser, &md)) return {};
    }
    if (format) formatFences(md.fences, formatter);
    if (md.fences.isEmpty()) return md.html;
    QString html;
    int start = 0;
    for (const auto &f : md.fences) {
        if (cancelled && cancelled()) return {};
        html += QStringView(md.html).sliced(start, f.position - start);
        html += code(f.text, f.language, lazy, cancelled);
        start = f.position;
    }
    return html + QStringView(md.html).sliced(start);
}
} // namespace Render
