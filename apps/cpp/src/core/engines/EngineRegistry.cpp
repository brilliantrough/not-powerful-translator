#include "core/engines/EngineRegistry.h"

#include "app/Settings.h"
#include "core/engines/BaiduEngine.h"
#include "core/engines/GoogleEngine.h"
#include "core/engines/OpenAIEngine.h"

namespace Engines {

const QList<EngineDescriptor> &descriptors() {
    static const QList<EngineDescriptor> items = {
        {
            QStringLiteral("Google"),
            QStringLiteral("Google"),
            false,
            []() { return true; },
            []() { return QStringLiteral("Google"); },
            []() -> std::shared_ptr<BasicEngine> { return std::make_shared<GoogleEngine>(); },
        },
        {
            QStringLiteral("OpenAI"),
            QStringLiteral("OpenAI"),
            true,
            []() { return Settings::check_openai_api(); },
            []() {
                const QString model = QString::fromStdString(Settings::OPENAI_MODEL).trimmed();
                return model.isEmpty() ? QStringLiteral("OpenAI") : QStringLiteral("OpenAI · %1").arg(model);
            },
            []() -> std::shared_ptr<BasicEngine> { return std::make_shared<OpenAIEngine>(); },
        },
        {
            QStringLiteral("Baidu"),
            QStringLiteral("Baidu"),
            true,
            []() { return Settings::check_baidu_api(); },
            []() { return QStringLiteral("Baidu"); },
            []() -> std::shared_ptr<BasicEngine> { return std::make_shared<BaiduEngine>(); },
        },
    };
    return items;
}

const EngineDescriptor *findById(const QString &id) {
    const QString key = id.trimmed();
    for (const EngineDescriptor &desc : descriptors()) {
        if (desc.id.compare(key, Qt::CaseInsensitive) == 0)
            return &desc;
    }
    // 兼容历史配置把 OpenAI 写成 ChatGPT
    if (key.compare(QStringLiteral("ChatGPT"), Qt::CaseInsensitive) == 0)
        return findById(QStringLiteral("OpenAI"));
    return nullptr;
}

QStringList availableIds() {
    QStringList ids;
    for (const EngineDescriptor &desc : descriptors())
        ids.append(desc.id);
    return ids;
}

QString defaultId() {
    return descriptors().first().id;
}

std::shared_ptr<BasicEngine> createById(const QString &id) {
    const EngineDescriptor *desc = findById(id);
    if (!desc)
        desc = &descriptors().first();
    return desc->create();
}

} // namespace Engines
