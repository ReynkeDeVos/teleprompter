#include "syntax.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <cmath>

namespace {

double luminance(QColor color) {
    auto linear = [](double c) {
        return c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4);
    };
    return .2126 * linear(color.redF()) + .7152 * linear(color.greenF()) + .0722 * linear(color.blueF());
}

// Some Omarchy palettes use a barely visible UI border color for comments.
QColor readableToken(QColor token, QColor background, QColor text) {
    if (!background.isValid() || !text.isValid()) return token;
    const auto base = luminance(background) + .05;
    auto contrast = [base](QColor color) {
        const auto value = luminance(color) + .05;
        return std::max(value, base) / std::min(value, base);
    };
    if (contrast(token) >= 4.5 || contrast(text) <= contrast(token)) return token;
    for (int step = 1; step <= 10; ++step) {
        auto mix = [step](int a, int b) { return a + (b - a) * step / 10; };
        const QColor adjusted(mix(token.red(), text.red()), mix(token.green(), text.green()), mix(token.blue(), text.blue()));
        if (contrast(adjusted) >= 4.5) return adjusted;
    }
    return text;
}

QJsonDocument readJson(const QString &path) {
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024)
        return {};
    const auto bytes = file.readAll();
    const auto json = QJsonDocument::fromJson(bytes);
    if (!json.isNull())
        return json;

    // VS Code themes allow comments and trailing commas. Skip quoted strings in both passes.
    static const QString quoted = R"("(?:[^"\\]++|\\.)*"(*SKIP)(*F)|)";
    static const QRegularExpression comments(quoted + R"(//[^\r\n]*|/\*[\s\S]*?\*/)");
    static const QRegularExpression trailing(quoted + R"(,(?=\s*[}\]]))");
    return QJsonDocument::fromJson(QString::fromUtf8(bytes).remove(comments).remove(trailing).toUtf8());
}

QJsonObject extensionTheme(const QJsonObject &descriptor, const QString &home) {
    const auto id = descriptor.value("extension").toString();
    const auto name = descriptor.value("name").toString();
    if (id.isEmpty() || name.isEmpty())
        return {};

    // Follow Omarchy's editor order. Read only the registered theme data, never run an extension.
    for (const auto editor : {".vscode", ".vscode-insiders", ".vscode-oss", ".cursor"}) {
        const auto root = home + "/" + editor + "/extensions/";
        const auto registry = readJson(root + "extensions.json").array();
        for (const auto &entry : registry) {
            const auto ext = entry.toObject();
            if (ext.value("identifier").toObject().value("id").toString().compare(id, Qt::CaseInsensitive))
                continue;
            const auto location = ext.value("relativeLocation").toString();
            if (location.isEmpty() || location.contains('/') || location == ".." || location == ".")
                continue;
            const auto dir = root + location + "/";
            const auto package = readJson(dir + "package.json").object();
            const auto themes = package.value("contributes").toObject().value("themes").toArray();
            for (const auto &item : themes) {
                const auto theme = item.toObject();
                if (themes.size() > 1 && theme.value("label") != name && theme.value("id") != name)
                    continue;
                const auto path = QDir::cleanPath(theme.value("path").toString());
                if (path.startsWith("../") || QDir::isAbsolutePath(path) || !path.endsWith(".json"))
                    continue;
                const auto file = QFileInfo(dir + path).canonicalFilePath();
                if (!file.startsWith(QDir(dir).canonicalPath() + '/'))
                    continue;
                const auto data = readJson(file).object();
                if (!data.isEmpty())
                    return data;
            }
        }
    }
    return {};
}

} // namespace

bool hasCodeTheme(const QString &folder) {
    const auto descriptor = readJson(folder + "/vscode.json").object();
    return (!descriptor.value("extension").toString().isEmpty() && !descriptor.value("name").toString().isEmpty())
        || !readJson(folder + "/vscode-theme.json").object().isEmpty();
}

void applySyntaxColors(QHash<QString, QColor> &colors, const QString &folder, const QString &base,
                       const QString &home, const QString &omarchy) {
    auto descriptor = readJson(folder + "/vscode.json").object();
    if (descriptor.isEmpty() && base != folder)
        descriptor = readJson(base + "/vscode.json").object();
    auto theme = extensionTheme(descriptor, home);
    if (theme.isEmpty())
        theme = readJson(folder + "/vscode-theme.json").object();
    if (theme.isEmpty())
        theme = readJson(omarchy + "/default/themed/vscode-theme.json.tpl").object();

    QHash<QString, QString> scopes;
    const auto rules = theme.value("tokenColors").toArray();
    for (const auto &rule : rules) {
        const auto entry = rule.toObject();
        const auto foreground = entry.value("settings").toObject().value("foreground").toString();
        if (foreground.isEmpty())
            continue;
        const auto scope = entry.value("scope");
        const auto selectors = scope.isArray() ? scope.toArray() : QJsonArray{scope};
        for (const auto &selector : selectors)
            for (const auto &key : selector.toString().split(','))
                scopes.insert(key.trimmed(), foreground);
    }

    // Pygments identifies token kinds, but has no language server or TextMate scope stack.
    const auto semantic = theme.value("semanticTokenColors").toObject();
    auto token = [&](const QString &role, QString scope) {
        const auto value = semantic.value(role);
        QString color = value.isObject() ? value.toObject().value("foreground").toString() : value.toString();
        while (color.isEmpty() && !scope.isEmpty()) {
            color = scopes.value(scope);
            scope = scope.section('.', 0, -2);
        }
        const auto resolved = color.startsWith("{{") && color.endsWith("}}")
            ? colors.value(color.mid(2, color.size() - 4).trimmed()) : QColor::fromString(color);
        if (resolved.isValid())
            colors.insert("syntax-" + QString(role).replace('.', '-'),
                          readableToken(resolved, colors.value("background"), colors.value("foreground")));
    };
    token("keyword", "keyword.control.flow");
    token("import", "keyword.control.import");
    token("type", "storage.type");
    token("class", "entity.name.type.class");
    token("function", "entity.name.function");
    token("function.defaultLibrary", "support.function.builtin");
    token("decorator", "entity.name.function.decorator");
    token("namespace", "entity.name.namespace");
    token("variable", "variable.other.readwrite");
    token("tag", "entity.name.tag");
    token("attribute", "entity.other.attribute-name");
    token("number", "constant.numeric");
    token("boolean", "constant.language.boolean");
    token("string", "string.quoted");
    token("escape", "constant.character.escape");
    token("operator", "keyword.operator");
    token("punctuation", "punctuation");
    token("comment", "comment");
}
