//
// Created by pzy123 on 4/16/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_BAIDUENGINE_H
#define NOT_POWERFUL_TRANSLATOR_BAIDUENGINE_H
#include "BasicEngine.h"
#include "md5.h"
#include <random>
#include <chrono>
#include <string>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <iomanip>


class BaiduEngine: public BasicEngine {
public:
    BaiduEngine();

    ~BaiduEngine() override;

    TranslationReply *translate(const QString &text, const QString &src, const QString &dst, bool stream = false) override;

private:
    std::string appid, appkey;

    int random_int(int min, int max);

    void setAPI() override;
};

#endif //NOT_POWERFUL_TRANSLATOR_BAIDUENGINE_H
