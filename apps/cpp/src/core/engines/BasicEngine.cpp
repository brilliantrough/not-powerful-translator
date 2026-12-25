//
// Created by pzy123 on 1/7/2024.
//

#include "core/engines/BasicEngine.h"
#include <QNetworkProxy>

BasicEngine::BasicEngine(): network(this){
    read_settings();
    if (first_flag){
        first_flag = false;
        // if Settings::data has proxy, set proxy
        if (_PROXY_FLAG){
            proxy_flag = true;
            proxy_address = _PROXY_ADDRESS;
            proxy_port = _PROXY_PORT;
        }
    }
}

void BasicEngine::setProxy(const std::string &address, int port, bool unset) {
    SET_PROXY_FLAG(!unset);
    proxy_flag = !unset;
    if (unset) {
        proxy_address = "";
        proxy_port = 0;
    } else {
        proxy_address = address;
        proxy_port = port;
    }
    SET_PROXY_ADDRESS(proxy_address);
    SET_PROXY_PORT(proxy_port);
}
TranslationReply *BasicEngine::en2zh(const QString &text, bool stream) {
	return translate(text, "en", "zh", stream);
}

TranslationReply *BasicEngine::zh2en(const QString &text, bool stream) {
	return translate(text, "zh", "en", stream);
}

bool BasicEngine::first_flag = true;
bool BasicEngine::read_flag = false;
bool BasicEngine::proxy_flag = false;
std::string BasicEngine::proxy_address = "";
int BasicEngine::proxy_port = 0;

void BasicEngine::read_settings() {
    if (read_flag && !_FIRST_FLAG)
        return;
    READ_SETTINGS();
    read_flag = true;
}

std::string BasicEngine::getProxy() {
    if (proxy_flag)
        return proxy_address + ":" + std::to_string(proxy_port);
    else
        return "系统代理";
}

void BasicEngine::applyProxy() {
    network.setProxy(proxy_flag
        ? QNetworkProxy(QNetworkProxy::HttpProxy, QString::fromStdString(proxy_address), proxy_port)
        : QNetworkProxy());
}
