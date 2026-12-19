#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <functional>
#include <memory>

namespace Render {
using Cancelled = std::function<bool()>;
QString languageKey(const QString &language);
QString preview(QString source, QString language, bool format = false, const Cancelled &cancelled = {});
QString code(QString text, const QString &language, bool lazy, const Cancelled &cancelled);

class Block;
class Viewport {
  public:
    void highlight(const QJsonObject &request, const std::function<void(QJsonArray)> &reply,
                   const Cancelled &cancelled = {});

  private:
    int page = -1;
    QHash<int, std::shared_ptr<Block>> blocks;
};
} // namespace Render
