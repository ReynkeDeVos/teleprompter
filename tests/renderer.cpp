#include "render.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QFile input, output;
    if (!input.open(stdin, QIODevice::ReadOnly) || !output.open(stdout, QIODevice::WriteOnly)) return 1;
    Render::Viewport viewport;
    while (true) {
        const auto line = input.readLine();
        if (line.isEmpty()) break;
        auto request = QJsonDocument::fromJson(line).object();
        auto reply = [&](QJsonArray result) {
            output.write(QJsonDocument(result).toJson(QJsonDocument::Compact) + '\n');
            output.flush();
        };
        if (request.contains("window"))
            viewport.highlight(request, reply);
        else
            reply(
                {Render::preview(request["source"].toString(), request["ext"].toString(), request["format"].toBool())});
    }
}
