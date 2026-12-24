//
// Created by pzy123 on 2/1/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_OPENAIENGINE_H
#define NOT_POWERFUL_TRANSLATOR_OPENAIENGINE_H
#include "TransEngine/BasicEngine.h"
class OpenAIEngine: public BasicEngine{
public:
    OpenAIEngine();

    ~OpenAIEngine() override;

    std::string key;

public:
    TranslationReply *translate(const QString &text, const QString &src, const QString &dst, bool stream = false) override;

    void setAPI() override;


};

#endif //NOT_POWERFUL_TRANSLATOR_OPENAIENGINE_H
