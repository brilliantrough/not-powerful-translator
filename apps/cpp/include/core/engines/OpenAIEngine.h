//
// Created by pzy123 on 2/1/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_OPENAIENGINE_H
#define NOT_POWERFUL_TRANSLATOR_OPENAIENGINE_H

#include "core/engines/BasicEngine.h"

class OpenAIEngine : public BasicEngine {
public:
    OpenAIEngine();
    ~OpenAIEngine() override;

    std::string key;
    std::string model;

    static QString buildSystemPrompt(
        const QString &src,
        const QString &preset,
        const QString &customPrompt = {});

    TranslationReply *translate(const QString &text, const QString &src, const QString &dst, bool stream = false) override;
    TranslationReply *chatWithPrompt(const QString &systemPrompt, const QString &userText, bool stream = true);
    void setAPI() override;
};

#endif // NOT_POWERFUL_TRANSLATOR_OPENAIENGINE_H
