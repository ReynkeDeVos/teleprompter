#include "render.h"

#include <algorithm>
#include <mutex>
#include <unordered_map>
#include <QCache>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#define PCRE2_CODE_UNIT_WIDTH 16
#include <pcre2.h>

namespace Render {
namespace {

struct Catalog {
    QByteArray data;
    QJsonObject index;
    QSet<QString> types;

    Catalog() {
        QFile file(":/lexers/grammars.dat");
        if (!file.open(QIODevice::ReadOnly)) qFatal("Missing lexer data");
        const auto header = QJsonDocument::fromJson(file.readLine()).array();
        index = header.at(0).toObject();
        for (const auto &type : header.at(1).toArray()) types.insert(type.toString());
        data = file.readAll();
    }
};

const Catalog &catalog() {
    static const Catalog value;
    return value;
}

struct Rule {
    std::shared_ptr<pcre2_code> pattern;
    QStringList styles, changes;
    bool groups;
};

// Compiling a whole grammar takes longer than highlighting a snippet, which enters only a few states.
class State {
  public:
    explicit State(QJsonArray source) : source(std::move(source)) {}

    const QList<Rule> &rules() {
        std::call_once(once, [this] {
            for (const auto &item : std::exchange(source, {})) compile(item.toArray());
        });
        return compiled;
    }

  private:
    void compile(const QJsonArray &fields) {
        auto regex = fields.at(0).toString();
        int error;
        size_t offset;
        // Anchored rules only need this cursor. Searching ahead for a required character costs O(n²).
        constexpr auto flags = PCRE2_UTF | PCRE2_UCP | PCRE2_ANCHORED | PCRE2_NO_START_OPTIMIZE;
        auto *pattern = pcre2_compile(regex.utf16(), regex.size(), flags, &error, &offset, nullptr);
        if (!pattern) {
            qWarning() << "Invalid lexer rule" << regex.left(80) << error << offset;
            return;
        }
        pcre2_jit_compile(pattern, PCRE2_JIT_COMPLETE);
        Rule rule{{pattern, pcre2_code_free}, {}, {}, fields.at(1).isArray()};
        if (rule.groups) {
            for (auto style : fields.at(1).toArray()) rule.styles.append(style.toString());
        } else
            rule.styles.append(fields.at(1).toString());
        for (int i = 2; i < fields.size(); ++i) rule.changes.append(fields.at(i).toString());
        compiled.append(rule);
    }

    QJsonArray source;
    std::once_flag once;
    QList<Rule> compiled;
};

using Grammar = std::unordered_map<QString, State>;

// Worker threads share the grammars, since Qt ends an idle thread after 30 seconds.
std::shared_ptr<Grammar> grammar(const QString &key) {
    const auto entry = catalog().index.value(key).toArray();
    const auto name = entry.at(0).toString();
    static std::mutex mutex;
    static QCache<QString, std::shared_ptr<Grammar>> cache(32);
    const std::lock_guard lock(mutex);
    if (auto hit = cache.object(name)) return *hit;
    auto result = std::make_shared<Grammar>();
    if (!entry.isEmpty()) {
        auto bytes = qUncompress(catalog().data.mid(entry.at(1).toInt(), entry.at(2).toInt()));
        auto states = QJsonDocument::fromJson(bytes).object();
        for (auto it = states.begin(); it != states.end(); ++it) result->try_emplace(it.key(), it.value().toArray());
    }
    cache.insert(name, new std::shared_ptr<Grammar>(result));
    return result;
}

bool oneOf(const QString &word, std::initializer_list<const char *> options) {
    for (auto option : options)
        if (word == QLatin1StringView(option)) return true;
    return false;
}

QString baseStyle(const QString &style) {
    static const QHash<QString, QString> groups = [] {
        QHash<QString, QString> result;
        for (QString names : {"k kd kr kp ow", "nf fm", "nb bp", "nc ne no", "n nx nv vc vg vi vm",
                              "mi mf m mh mo mb il", "s s1 s2 sb sc si sd sh ss sa dl sx", "c c1 cm ch cp cs"}) {
            auto list = names.split(' ');
            for (const auto &name : list) result.insert(name, list.first());
        }
        return result;
    }();
    if (style == "text" || style == "ws") return {};
    return groups.value(style, style);
}

QRegularExpression lookahead(const QString &pattern) {
    return QRegularExpression("(*NO_START_OPT)" + pattern);
}

bool starts(QStringView text, const QRegularExpression &pattern) {
    return pattern
        .matchView(text, 0, QRegularExpression::NormalMatch,
                   QRegularExpression::AnchorAtOffsetMatchOption |
                       QRegularExpression::DontCheckSubjectStringMatchOption)
        .hasMatch();
}

struct Scope {
    QString kind;
    QHash<QString, QString> saved;
};

using Paint = std::function<void(int, int, const QString &)>;

class Lexer {
  public:
    Lexer(QString text, QString language, int recursion = 0)
        : source(std::move(text)), length(source.size()), key(std::move(language)), rules(grammar(key)),
          recursion(recursion) {
        if (!source.endsWith('\n')) source += '\n';
        if (js)
            for (auto name : {"console", "Math", "JSON", "document", "window", "localStorage", "sessionStorage"})
                names.insert(name, "constant");
    }

    void advance(int end, const Paint &paint, const Cancelled &cancelled, bool raw = false);

  private:
    bool yamlIndentation(const Rule &rule, int end);
    void token(int pos, int stop, const QString &raw, const Paint &paint, const Cancelled &cancelled,
               bool forward = false);
    QString python(int pos, const QString &css, const QString &v);
    QString role(int pos, const QString &css, const QString &v);
    QString bracket(const QString &css, const QString &v);
    bool attribute(int pos, const QString &css, const QString &v, const Paint &paint);

    QString source;
    int length;
    QString key;
    std::shared_ptr<Grammar> rules;
    int recursion, cursor = 0;
    QStringList states{"root"};
    bool yaml = key == "yaml" || key == "yml";
    int yamlIndent = -1, yamlNext = 0, scalarIndent = -1;
    bool js = oneOf(key, {"js", "jsx", "ts", "tsx"});
    bool cs = key == "cs";
    bool shell = oneOf(key, {"bash", "sh", "ksh", "zsh", "shell", "openrc", "tcsh", "csh", "console", "shell-session"});
    bool calls = js || cs || key == "py";
    QString previous, previousCss, brackets, moduleName, bodyLanguage;
    QHash<QString, int> parameters;
    QHash<QString, QString> names;
    QList<Scope> scopes;
    QSet<QString> lambda;
    bool constructor = false, command = true, assignment = false;
    bool importing = false, loop = false, module = false, lambdaBody = false;
    int lineStart = 0, indent = 0, lambdaDepth = -1;
    bool declaration = false, typeDeclaration = false, route = false;
    int signature = -1, attributeDepth = 0, genericEnd = 0, blockDepth = 0, objectColon = -1;
};

// A dedented line belongs to the enclosing mapping. Retry it from the root state.
bool Lexer::yamlIndentation(const Rule &rule, int end) {
    const auto &state = states.last();
    const int width = end - cursor;
    if (state == "root") {
        if (rule.changes.contains("indentation")) {
            yamlNext = width;
            if (yamlIndent > width) yamlIndent = width;
        } else if (!rule.changes.isEmpty()) {
            yamlIndent = -1;
            yamlNext = 0;
        }
    } else if (state == "indentation") {
        if (rule.styles.first().isEmpty()) yamlIndent = yamlNext;
        yamlNext += width;
    } else if (state == "block-line") {
        if (rule.groups || source.at(cursor) == ':') yamlIndent = yamlNext;
    } else if (state == "block-scalar-header") {
        scalarIndent = -1;
        for (int i = cursor; i < end; ++i)
            if (source.at(i).isDigit()) scalarIndent = qMax(0, yamlIndent) + source.at(i).digitValue();
    } else if (state == "block-scalar-content" || state == "plain-scalar-in-block-context-new-line") {
        if (rule.styles.first() != "ws" || (cursor && source.at(cursor - 1) != '\n') ||
            source.at(cursor) == '\n' || end >= source.size() || source.at(end) == '\n') return false;
        if (state == "block-scalar-content") {
            if (scalarIndent < 0 && width > qMax(0, yamlIndent)) scalarIndent = width;
            if (scalarIndent >= 0 && width >= scalarIndent) return false;
        } else if (width > yamlIndent) return false;
        states = {"root"};
        return true;
    }
    return false;
}

// PCRE2 requires a separate JIT stack for each thread. Grow it only for long tokens.
struct MatchContext {
    pcre2_match_context *context = pcre2_match_context_create(nullptr);
    pcre2_jit_stack *stack = pcre2_jit_stack_create(32 * 1024, 8 * 1024 * 1024, nullptr);

    MatchContext() {
        if (context) pcre2_jit_stack_assign(context, nullptr, stack);
    }
    ~MatchContext() {
        pcre2_match_context_free(context);
        pcre2_jit_stack_free(stack);
    }
};

void Lexer::advance(int end, const Paint &paint, const Cancelled &cancelled, bool raw) {
    thread_local MatchContext jit;
    std::unique_ptr<pcre2_match_data, decltype(&pcre2_match_data_free)> match(pcre2_match_data_create(128, nullptr),
                                                                              pcre2_match_data_free);
    const auto *text = source.utf16();
    int empty = 0;
    while (cursor < end) {
        if (cancelled && cancelled()) return;
        const auto state = rules->find(states.last());
        bool matched = false;
        // Some rules only switch states. Bound zero-width cycles on incomplete input.
        if (state != rules->end() && empty < 16) {
            for (const auto &rule : state->second.rules()) {
                int count = pcre2_match(rule.pattern.get(), text, source.size(), cursor, PCRE2_NO_UTF_CHECK,
                                        match.get(), jit.context);
                // Long tokens can exhaust the JIT stack. Retry the same rule with the interpreter.
                if (count == PCRE2_ERROR_JIT_STACKLIMIT)
                    count = pcre2_match(rule.pattern.get(), text, source.size(), cursor,
                                        PCRE2_NO_UTF_CHECK | PCRE2_NO_JIT, match.get(), jit.context);
                if (count < 1) continue;
                const auto *offsets = pcre2_get_ovector_pointer(match.get());
                if (yaml && yamlIndentation(rule, offsets[1])) {
                    matched = true;
                    break;
                }
                for (int i = 0; i < rule.styles.size(); ++i) {
                    int group = i + rule.groups;
                    if (group >= count) break;
                    auto a = offsets[2 * group], b = offsets[2 * group + 1];
                    if (a >= b || a >= size_t(length)) continue;
                    const auto &style = rule.styles[i];
                    // The second capture holds the language, before any optional Markdown fence title.
                    if (style == "@fence") bodyLanguage = source.mid(offsets[4], offsets[5] - offsets[4]);
                    // Nested HTTP examples forward raw tokens, so read the header before forwarding its value.
                    if (style == "l" && key == "http" && rule.styles.first() == "na" &&
                        source.mid(offsets[2], offsets[3] - offsets[2]).compare("content-type", Qt::CaseInsensitive) == 0)
                        bodyLanguage = source.mid(a, b - a).section(';', 0, 0).trimmed().section('/', -1).section('+', -1);
                    if (raw && !style.startsWith('@'))
                        paint(a, qMin<int>(b, length), style);
                    else
                        token(a, qMin<int>(b, length), style, paint, cancelled, raw);
                }
                empty = offsets[1] == size_t(cursor) ? empty + 1 : 0;
                cursor = offsets[1];
                for (auto change : rule.changes) {
                    if (change == "#pop") {
                        if (states.size() > 1) states.removeLast();
                    } else
                        states.append(change == "#push" ? states.last() : change);
                }
                matched = true;
                break;
            }
        }
        if (!matched) {
            if (source.at(cursor) == '\n' || empty) states = {"root"};
            const int next = cursor + 1 + source.at(cursor).isHighSurrogate();
            if (source.at(cursor) != '\n' && !rules->empty()) paint(cursor, next, "err");
            cursor = next;
            empty = 0;
        }
    }
}

QString Lexer::bracket(const QString &css, const QString &v) {
    if (v.size() != 1) return css;
    const auto i = QStringLiteral("([{<").indexOf(v);
    int depth = brackets.size();
    if (i >= 0)
        brackets.append(QStringLiteral(")]}>").at(i));
    else if (brackets.endsWith(v)) {
        brackets.chop(1);
        --depth;
    } else
        return css;
    return css + " bracket" + QString::number(depth % 3);
}

bool flow(const QString &v) {
    return oneOf(
        v, {"if", "else", "for", "while", "break", "continue", "return", "yield", "try", "finally", "case", "await"});
}

QString Lexer::python(int pos, const QString &css, const QString &v) {
    if (lineStart >= 0) {
        indent = pos - lineStart;
        lineStart = -1;
        parameters.removeIf([&](auto it) { return it.value() >= indent; });
    }
    const auto rest = QStringView(source).sliced(pos + v.size());
    const int depth = brackets.size();
    static const auto argument = lookahead(R"([ \t]*=(?!=))");
    if (css == "kn")
        importing = v == "import";
    else if (css == "k" && v == "lambda") {
        lambdaDepth = depth;
        lambdaBody = false;
    } else if (css == "k" &&
               (flow(v) || oneOf(v, {"elif", "except", "raise", "assert", "with", "as", "pass", "match"}))) {
        loop |= v == "for";
        return "flow";
    } else if (css == "k" && oneOf(v, {"in", "not", "and", "or", "is"})) {
        bool inLoop = v == "in" && loop;
        loop = false;
        return inLoop ? "flow" : "literal";
    } else if (css == "nf" && previous == "def") {
        signature = 1;
        names[v] = "function-name";
        if (v.startsWith("__") && v.endsWith("__")) return "builtin";
    } else if (css == "kc")
        return "constant";
    else if (css == "nb") {
        if (catalog().types.contains(v)) return "type-name";
        return oneOf(v, {"self", "cls"}) ? "variable" : "function-name";
    } else if (oneOf(css, {"o", "nn"}) &&
               (v == "." || (v == "-" && rest.startsWith('>')) || (v == ">" && previous == "-")))
        return "plain";
    else if (css == "nn" || css == "nc") {
        names[v] = "type-name";
        if (previous == "from") moduleName = v;
    } else if (css == "nf" && previous != "." && names.value(v) == "type-name")
        return "type-name";
    else if (css == "n") {
        if (signature == 1 && depth == 1 && oneOf(previous, {"(", ",", "*", "**"})) parameters[v] = indent;
        if (lambdaDepth == depth && !lambdaBody && oneOf(previous, {"lambda", ","})) lambda.insert(v);
        if ((previous != "." && (parameters.contains(v) || lambda.contains(v))) ||
            (brackets.endsWith(')') && oneOf(previous, {"(", ","}) && starts(rest, argument)))
            return "parameter";
        const bool constant = v.isUpper() && v.toLower() != v;
        const bool math = oneOf(v, {"pi", "e", "tau", "inf", "nan"});
        if (importing) {
            QString result = constant ? "constant" : v.front().isUpper() ? "type-name" : "function-name";
            if ((moduleName == "datetime" &&
                 oneOf(v, {"date", "datetime", "time", "timedelta", "timezone", "tzinfo"})) ||
                (moduleName == "collections" && oneOf(v, {"deque", "defaultdict"})))
                result = "type-name";
            if (moduleName == "math" && math) result = "constant";
            if (moduleName == "os" && v == "path") result = "variable";
            names[v] = result;
            return result;
        }
        if (previous == "." && module && rest.startsWith('.')) return "type-name";
        if (previous != "." && names.contains(v)) return names.value(v);
        if (constant || (previous == "." && module && math)) return "constant";
    }
    return {};
}

bool Lexer::attribute(int pos, const QString &css, const QString &v, const Paint &paint) {
    if (!attributeDepth) {
        if (v != "[" || !(css == "na" || (signature == brackets.size() && oneOf(previous, {"(", ","})))) return false;
        paint(pos, pos + 1, bracket("na", v));
        attributeDepth = brackets.size();
        route = false;
    } else if (v.contains('\n')) {
        brackets.truncate(attributeDepth - 1);
        attributeDepth = 0;
        if (!css.isEmpty()) paint(pos, pos + v.size(), css);
    } else if (css == "p" && oneOf(v, {"(", ")", "[", "]", "{", "}"})) {
        paint(pos, pos + 1, bracket("na", v));
        if (brackets.size() < attributeDepth) attributeDepth = 0;
    } else if ((css == "n" || css == "nf") && brackets.size() == attributeDepth) {
        route = oneOf(v, {"Route", "HttpGet", "HttpPost", "HttpPut", "HttpDelete", "HttpPatch"});
        paint(pos, pos + v.size(), "na type-name");
    } else if (css == "s" && route) {
        static const QRegularExpression parts(R"(\[\w+\]|[{}]|[^\[{}]+|\[)");
        for (auto match : parts.globalMatch(v))
            paint(pos + match.capturedStart(), pos + match.capturedEnd(),
                  QStringLiteral("[{}").contains(match.capturedView().front()) ? "na route" : "na argument");
    } else {
        static const QHash<QString, QString> roles{
            {"mi", "na number"}, {"s", "na argument"}, {"o", "na operator"}, {"k", "na storage"}};
        paint(pos, pos + v.size(), roles.value(css, "na plain"));
    }
    return true;
}

QString cssRole(const QString &css, const QString &v, const QString &previous, const QString &previousCss) {
    if (css == "nt") return previous == "(" ? "attribute" : v.front().isDigit() ? "number" : "css-tag";
    if (oneOf(css, {"nc", "nn", "nd"}) || oneOf(v, {".", "#", "::"})) return "selector";
    if (v == ":" && css == "o") return "plain";
    if (v == ":" && (oneOf(previousCss, {"nt", "nc", "nn"}) || oneOf(previous, {"", ",", "]", "}", "*"})))
        return "selector";
    if (v == "*" && oneOf(previous, {"", "}", ",", ">", "+", "~"})) return "html-tag";
    if ((css == "k" && previous == "@") || v == "@") return "flow";
    if (css == "n" && v == "system-ui") return "css-value";
    if (css == "k" || css == "n") return "attribute";
    if (css == "kc" || (css == "mi" && v.startsWith('#'))) return "css-value";
    if (css == "kt") return "number";
    if (css == "nf") return "builtin";
    if (v == "," || v == "/") return "plain";
    return {};
}

const auto call = lookahead(R"([ \t]*\()");
const QString arrowPattern(R"(\s*(?:async\s+)?(?:\w+|\([^()]*\))\s*=>)");
const auto arrow = lookahead(arrowPattern);

QString Lexer::role(int pos, const QString &css, const QString &v) {
    const int end = pos + v.size();
    auto rest = QStringView(source).sliced(end);
    if (key == "py") return python(pos, css, v);
    if (key == "css") return cssRole(css, v, previous, previousCss);
    if (key == "html") {
        if (css == "p" && oneOf(v, {"<", "/", ">"})) return "tag-mark";
        if (css == "s") return "html-string";
        if (css == "o" && v == "=") return "plain";
        if (css == "ni") return "storage";
    }
    if (shell) {
        if (css == "k" && v.front().isLetter()) return "flow";
        if ((css == "kc" && previous == "[") || v == "|") return "operator";
        if (v == "&&" || v == "||") return "plain";
        if (css == "nf" && !starts(rest, call)) return "command";
        if (css == "nb" && oneOf(v, {"local", "export", "declare", "readonly"})) return "literal";
        if (css.isEmpty() && previous != "for") return "argument";
    }
    if (!cs && !js) return {};
    declaration = false;
    if (css == "k" && (flow(v) || oneOf(v, {"do", "switch", "default", "catch", "throw"}) ||
                       (cs ? oneOf(v, {"foreach", "in"}) : oneOf(v, {"import", "export", "from", "as"}))))
        return "flow";
    if (js && oneOf(previous, {"interface", "type"}) && css == "n") typeDeclaration = true;
    if (js && v == ";") typeDeclaration = false;
    static const auto resource = lookahead(R"(\s*(?:\(|var\s+\w))");
    if (cs && v == "using" && starts(rest, resource)) return "flow";
    if (cs && previous == "using" && oneOf(v, {"static", "var"})) return "storage";
    if (cs && css == "p" && v == ".") return "operator";
    if (js && pos == objectColon) return "object-key";
    if (js && css == "p" && oneOf(v, {".", ",", ";"}) && blockDepth) return "variable";
    if (js && css == "k" && v == "void" && previous == ":") return "type-name";
    if (cs && css == "k" && oneOf(v, {"group", "select", "where", "from", "by", "value"})) return "variable";
    if (js && css == "k" &&
        oneOf(v,
              {"true", "false", "null", "async", "new", "extends", "private", "public", "static", "implements", "of"}))
        return "literal";
    if (js && css == "p" && v == "=>") return "storage";
    const bool property = previous == "." || previous == "?.";
    if (js && ((css == "k" && v == "this") || (property && oneOf(v, {"textContent", "innerHTML", "innerText"}))))
        return "constant";
    if (css == "nf") {
        declaration = previous == "function" || previousCss == "kt" || previousCss == "nc" || previous == "void" ||
                      (!previous.isEmpty() && previous.front().isUpper());
        return {};
    }
    if (!oneOf(css, {"n", "nb", "kt"})) return {};
    if ((cs || key == "ts" || key == "tsx") && rest.startsWith('<')) {
        static const QRegularExpression generic(R"(^<[\w.][\w.,?\[\] \t<>]*>)");
        auto match = generic.matchView(rest.left(256));
        if (match.hasMatch()) {
            genericEnd = end + match.capturedLength();
            return starts(QStringView(source).sliced(genericEnd), call) && previous != "new" ? "function-name"
                                                                                             : "type-name";
        }
    }
    if (js && css == "kt") return v.front().isDigit() ? "number" : "type-name";
    if (css == "kt") return {};
    static const auto arrowParam = lookahead(R"(\s*=>)");
    static const auto arrowAssignment = lookahead("\\s*=" + arrowPattern);
    static const auto type = lookahead(R"(\s+\w)");
    if (starts(rest, arrowParam)) {
        parameters[v] = brackets.size();
        return "parameter";
    }
    if (signature == brackets.size() &&
        (js ? oneOf(previous, {"(", ","}) : !oneOf(previous, {"(", ",", "this", "ref", "out", "in", "="}))) {
        parameters[v] = brackets.size() - 1;
        return "parameter";
    }
    if ((!property && parameters.contains(v)) || (cs && oneOf(previous, {"(", ","}) && rest.startsWith(':')))
        return "parameter";
    const bool destructured = !scopes.isEmpty() && scopes.last().kind == "destructure" && oneOf(previous, {"{", ","});
    if (js && (destructured || oneOf(previous, {"const", "var", "let"}))) {
        QString binding;
        if (starts(rest, arrowAssignment))
            binding = "function-name";
        else if (!oneOf(previous, {"var", "let"}))
            binding = "constant";
        int scope = scopes.size() - 1 - destructured;
        if (scope >= 0 && !scopes[scope].saved.contains(v)) scopes[scope].saved[v] = names.value(v);
        names[v] = binding;
        return binding;
    }
    if (js && oneOf(previous, {"{", ",", ";"}) && rest.startsWith(':')) {
        if (!scopes.isEmpty() && scopes.last().kind == "object") objectColon = end;
        return "variable";
    }
    if (js && !property && names.contains(v)) return names.value(v);
    if (!property && v.front().isUpper() &&
        (js || oneOf(previous, {"new", "<", "class", "interface", ":", "this", "static", "public", "private"}) ||
         rest.startsWith('.') || starts(rest, type)))
        return "type-name";
    return {};
}

void Lexer::token(int pos, int stop, const QString &raw, const Paint &paint, const Cancelled &cancelled,
                  bool forward) {
    auto v = source.mid(pos, stop - pos);
    if (raw.startsWith('@')) {
        auto language = languageKey(raw.mid(1));
        if (raw == "@self") language = key;
        if (raw == "@body") language = bodyLanguage;
        if (raw == "@fence") {
            language = languageKey(bodyLanguage);
            if (!catalog().index.contains(language)) {
                paint(pos, stop, "s");
                return;
            }
        }
        if (recursion >= 8 || language.isEmpty() || (language == key && v.size() == length)) return;
        Lexer nested(v, language, recursion + 1);
        // Resolve nested lexers first, then assign roles once in the enclosing scope.
        const bool inherit = !forward && (raw == "@self" || raw == "@fence");
        nested.advance(
            v.size(),
            [&](int a, int b, const QString &style) {
                if (!inherit)
                    paint(pos + a, pos + b, style);
                else
                    token(pos + a, pos + b, style, paint, cancelled);
            },
            cancelled, forward || inherit);
        return;
    }
    QString css = baseStyle(raw);
    const bool space = v.trimmed().isEmpty();
    const auto rest = QStringView(source).sliced(stop);
    if (calls && !space && css != "c") {
        if (oneOf(raw, {"n", "nx", "nf"}) && starts(rest, call))
            css = constructor || (key == "py" && raw == "n" && v.front().isUpper()) ? "nc" : "nf";
        constructor = v == "new" && key != "py";
    }
    if (shell) {
        static const QRegularExpression executable(R"(^[\w./][\w./+-]*$)"), option(R"(^--?[a-zA-Z][\w-]*$)");
        if (oneOf(raw, {"nv", "vc", "vg", "vi", "vm"})) {
            css = "shell-var";
            if (command) assignment = rest.startsWith('=') || rest.startsWith(QLatin1StringView("+="));
        } else if (raw == "text") {
            if (command && executable.match(v).hasMatch())
                css = "nf";
            else if (option.match(v).hasMatch())
                css = "kc";
        }
        if (space || css == "c") {
            command = command || assignment || v.contains('\n');
            assignment = false;
        } else
            command = css == "gp" || oneOf(v, {"|", "||", "&&", ";", "$("}) ||
                      (css == "k" && oneOf(v, {"if", "then", "elif", "else", "while", "until", "do"}));
    }
    if (cs && attribute(pos, css, v, paint)) return;
    if (space || css == "c") {
        if (key == "py" && brackets.isEmpty() && v.contains('\n')) {
            lineStart = pos + v.lastIndexOf('\n') + 1;
            importing = loop = false;
            moduleName.clear();
            lambda.clear();
            lambdaDepth = -1;
        }
        if (css == "c") {
            static const QRegularExpression tag(R"(^(?:#|//|--|<!--|/\*)[ \t]([^\s:：]+)[ \t:：])");
            static const QHash<QString, QString> tags{{"#", "heading"},   {"!", "alert"},    {"?", "question"},
                                                      {"//", "strike"},   {"todo", "todo"},  {"to-do", "todo"},
                                                      {"*", "highlight"}, {"bug", "bug"},    {"hack", "hack"},
                                                      {"fixme", "fix"},   {"fix-me", "fix"}, {"fix", "fix"}};
            auto match = tag.match(v);
            auto name = tags.value(match.captured(1).toLower());
            if (!name.isEmpty() && !(name == "strike" && v.startsWith("//") && !v.startsWith("// // "))) {
                int start = pos + match.capturedStart(1);
                int end = stop;
                if (v.startsWith("/*") && v.endsWith("*/")) end -= 2;
                if (v.startsWith("<!--") && v.endsWith("-->")) end -= 3;
                paint(pos, start, "c");
                paint(start, end, "bc-" + name);
                if (end < stop) paint(end, stop, "c");
                return;
            }
            if (key == "css" && raw == "cp" && v == "!important") css = "c storage";
            if (key == "html" && raw == "cp") {
                static const QRegularExpression doctype(R"(^(<!)(doctype)(\s+[^>]+)(>)$)",
                                                        QRegularExpression::CaseInsensitiveOption);
                auto match = doctype.match(v);
                if (match.hasMatch()) {
                    int i = 1;
                    for (auto part : {"c tag-mark", "c html-tag", "c attribute", "c tag-mark"}) {
                        paint(pos + match.capturedStart(i), pos + match.capturedEnd(i), part);
                        ++i;
                    }
                    return;
                }
            }
        }
        if (!css.isEmpty()) paint(pos, stop, css);
        return;
    }
    const int depth = brackets.size();
    if (key == "py" && raw == "si" && (v.endsWith('{') || v.endsWith('}'))) {
        if (v.size() > 1) paint(pos, stop - 1, "s storage");
        pos = stop - 1;
        v = v.right(1);
        css = "s interpolation";
    } else if (key == "py" && (raw == "sa" || raw == "si"))
        css = "s storage";
    else if ((key == "js" || key == "ts") && raw == "si")
        css = "s literal";
    if ((cs || js) && !parameters.isEmpty() && css == "p" && oneOf(v, {";", "}", ")"}))
        parameters.removeIf([&](auto it) { return it.value() >= depth - (v == "}"); });

    if (cs && css == "nn" && v.contains('.')) {
        for (auto part : v.split('.')) {
            if (!part.isEmpty()) paint(pos, pos + part.size(), "nn");
            pos += part.size();
            if (pos < stop) {
                paint(pos, pos + 1, "nn operator");
                ++pos;
            }
        }
    } else if (css == "s" && (js || cs || key == "json") && v.contains('\\') && !v.startsWith("@\"")) {
        static const QRegularExpression escape(R"(\\(?:u[\da-fA-F]{4}|x[\da-fA-F]{2}|.))");
        int start = pos;
        for (auto match : escape.globalMatch(v)) {
            if (start < pos + match.capturedStart()) paint(start, pos + match.capturedStart(), "s");
            start = pos + match.capturedEnd();
            paint(pos + match.capturedStart(), start, "s escape");
        }
        if (start < stop) paint(start, stop, "s");
    } else if ((key == "json" && css == "p") || (pos < genericEnd && oneOf(v, {"<", ">", ">>"}))) {
        for (auto ch : v) {
            paint(pos, pos + 1, bracket(css, ch));
            ++pos;
        }
    } else if (key == "py" && (css == "p" || css == "s interpolation")) {
        if (lambdaDepth == depth) {
            if (v == ":")
                lambdaBody = true;
            else if (oneOf(v, {")", "]", "}", ";"}) || (v == "," && lambdaBody)) {
                lambda.clear();
                lambdaDepth = -1;
            }
        }
        if (v == ")" && depth == 1) signature = -1;
        module = false;
        paint(pos, stop, bracket(css == "p" ? "p" : "s", v));
    } else if ((js || cs || shell || key == "css") && (css == "p" || css == "o") &&
               oneOf(v, {"(", ")", "[", "]", "{", "}"})) {
        if (v == "(" && (declaration || (js && starts(QStringView(source).sliced(pos), arrow)))) signature = depth + 1;
        if (js && v == "{") {
            QString kind;
            if (typeDeclaration)
                kind = "type";
            else if (previous == "const")
                kind = "destructure";
            else if (oneOf(previous, {"=", "(", "[", ",", ":", "return"}))
                kind = "object";
            else {
                kind = "block";
                ++blockDepth;
            }
            scopes.append({kind, {}});
            typeDeclaration = false;
        }
        if (js && v == "}" && !scopes.isEmpty()) {
            auto scope = scopes.takeLast();
            if (scope.kind == "block") --blockDepth;
            for (auto it = scope.saved.begin(); it != scope.saved.end(); ++it) {
                if (it.value().isEmpty())
                    names.remove(it.key());
                else
                    names[it.key()] = it.value();
            }
        }
        if (v == ")" && signature == depth) signature = -1;
        paint(pos, stop, bracket(css, v));
        declaration = false;
    } else {
        const auto extra = role(pos, css, v);
        if (key == "py" && v != ".") module = extra == "type-name";
        if (!extra.isEmpty())
            paint(pos, stop, (css.isEmpty() ? "text" : css) + " " + extra);
        else if (!css.isEmpty())
            paint(pos, stop, css);
    }
    previous = v;
    previousCss = css;
}

QList<int> boundaries(const QString &text) {
    QList<int> offsets{0};
    int start = 0;
    while (start < text.size()) {
        int end = start, line = 0;
        for (int i = 0; i < 4096 && end < text.size(); ++i) {
            auto ch = text.at(end++);
            if (ch.isHighSurrogate()) ++end;
            if (i >= 2048 && ch == '\n') line = end;
        }
        if (end < text.size() && line) end = line;
        offsets.append(end);
        start = end;
    }
    return offsets;
}

QString plain(QString text) {
    return text.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;");
}

QString escaped(QStringView value) {
    return value.toString().toHtmlEscaped().replace('\'', "&#x27;");
}
} // namespace

QString code(QString text, const QString &language, bool lazy, const Cancelled &cancelled) {
    auto key = languageKey(language);
    if (key == "jsonc") key = "json";
    if (key == "text" || !catalog().index.contains(key)) return "<pre><code>" + plain(text) + "</code></pre>";
    QString html = "<pre";
    if (key != "md" && key != "mdx") html += " data-lang=\"" + escaped(language) + "\"";
    html += "><code";
    if (lazy && !text.isEmpty()) {
        html += " data-lazy=\"" + escaped(key) + "\">";
        text.replace("\r\n", "\n").replace('\r', '\n');
        const auto offsets = boundaries(text);
        for (int i = 1; i < offsets.size(); ++i)
            html += "<span>" + plain(text.mid(offsets[i - 1], offsets[i] - offsets[i - 1])) + "</span>";
    } else {
        html += ">";
        int start = 0;
        Lexer lexer(text, key);
        lexer.advance(
            text.size(),
            [&](int a, int b, const QString &style) {
                if (a < start) return;
                if (a > start) html += escaped(QStringView(text).sliced(start, a - start));
                html += "<span class=\"" + style + "\">" + escaped(QStringView(text).sliced(a, b - a)) + "</span>";
                start = b;
            },
            cancelled);
        html += escaped(QStringView(text).sliced(start));
    }
    return html + "</code></pre>";
}

class Block {
  public:
    Block(QString text, QString key) : text(text), key(key), offsets(boundaries(text)), lexer(text, key) {}
    QString text, key;
    QList<int> offsets;
    Lexer lexer;
    QList<QByteArray> cache;
    QHash<int, QJsonArray> pending;

    bool append(int begin, int end, QJsonArray &result, const Cancelled &cancelled) {
        while (cache.size() < end) {
            const int chunk = cache.size();
            // Finish a chunk before cancelling so embedded language state is never half cached.
            if (cancelled && cancelled()) return false;
            lexer.advance(offsets[chunk + 1],
                          [&](int a, int b, const QString &style) {
                              int i = chunk;
                              if (a >= offsets[i + 1])
                                  i = std::upper_bound(offsets.cbegin(), offsets.cend(), a) - offsets.cbegin() - 1;
                              for (; i < offsets.size() - 1 && offsets[i] < b; ++i) {
                                  auto &runs = pending[i];
                                  int first = qMax(a - offsets[i], 0);
                                  int last = qMin(b, offsets[i + 1]) - offsets[i];
                                  if (!runs.isEmpty() && runs.at(runs.size() - 3) == style &&
                                      runs.last().toInt() == first)
                                      runs[runs.size() - 1] = last;
                                  else
                                      runs << style << first << last;
                              }
                          },
                          {});
            cache.append(qCompress(QJsonDocument(pending.take(chunk)).toJson(QJsonDocument::Compact), 1));
        }
        for (int i = begin; i < end; ++i) result.append(QJsonDocument::fromJson(qUncompress(cache[i])).array());
        return true;
    }
};

void Viewport::highlight(const QJsonObject &request, const std::function<void(QJsonArray)> &reply,
                         const Cancelled &cancelled) {
    if (page != request["page"].toInt()) {
        blocks.clear();
        page = request["page"].toInt();
    }
    for (auto item : request["blocks"].toArray()) {
        auto data = item.toArray();
        blocks[data.at(0).toInt()] = std::make_shared<Block>(data.at(2).toString(), data.at(1).toString());
    }
    auto window = request["window"].toArray();
    QJsonArray result;
    for (auto item : request["sections"].toArray()) {
        if (cancelled && cancelled()) return;
        auto section = item.toArray();
        auto block = blocks.value(section.at(0).toInt());
        int begin = section.at(1).toInt(), end = section.at(2).toInt();
        if (!block || begin < 0 || begin >= end || end >= block->offsets.size()) return;
        // Show local colors on a long jump, then correct multiline tokens from the full stream.
        if (begin > block->cache.size() + 1) {
            Block local(block->text.mid(block->offsets[begin], block->offsets[end] - block->offsets[begin]),
                        block->key);
            auto quick = result;
            if (!local.append(0, local.offsets.size() - 1, quick, cancelled)) return;
            reply({page, window.at(0), window.at(1), quick});
        }
        if (!block->append(begin, end, result, cancelled)) return;
    }
    reply({page, window.at(0), window.at(1), result});
}
} // namespace Render
