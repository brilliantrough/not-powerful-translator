#ifndef NOT_POWERFUL_TRANSLATOR_CORE_ENGINES_ENGINEREGISTRY_H
#define NOT_POWERFUL_TRANSLATOR_CORE_ENGINES_ENGINEREGISTRY_H

#include "core/engines/BasicEngine.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

namespace Engines {

struct EngineDescriptor {
    QString id;
    QString displayName;
    bool requiresCredentials = false;
    std::function<bool()> hasCredentials;
    std::function<QString()> badgeLabel;
    std::function<std::shared_ptr<BasicEngine>()> create;
};

const QList<EngineDescriptor> &descriptors();
const EngineDescriptor *findById(const QString &id);
QStringList availableIds();
QString defaultId();
std::shared_ptr<BasicEngine> createById(const QString &id);

} // namespace Engines

#endif // NOT_POWERFUL_TRANSLATOR_CORE_ENGINES_ENGINEREGISTRY_H
