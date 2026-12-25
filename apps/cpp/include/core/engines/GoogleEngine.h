//
// Created by pzy123 on 1/7/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_GOOGLEENGINE_H
#define NOT_POWERFUL_TRANSLATOR_GOOGLEENGINE_H
#include "core/engines/BasicEngine.h"
class GoogleEngine: public BasicEngine{
public:
	GoogleEngine();

    ~GoogleEngine() override;

public:
	TranslationReply *translate(const QString &text, const QString &src, const QString &dst, bool stream = false) override;

    void setAPI() override;


};

#endif //NOT_POWERFUL_TRANSLATOR_GOOGLEENGINE_H
