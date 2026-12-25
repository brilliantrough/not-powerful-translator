//
// Created by pzy123 on 1/7/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_BASICENGINE_H
#define NOT_POWERFUL_TRANSLATOR_BASICENGINE_H
#include "core/engines/TranslationReply.h"
#include "app/Settings.h"


class BasicEngine : public QObject {
protected:
	QUrl url;
	QNetworkAccessManager network;
	void applyProxy();
public:
	BasicEngine();

    virtual ~BasicEngine() = default;

	static void setProxy(const std::string& address, int port, bool unset);

    static std::string getProxy();

	virtual TranslationReply *translate(const QString &text, const QString &src, const QString &dst, bool stream = false) = 0;

    virtual void setAPI() = 0;

	TranslationReply *en2zh(const QString &text, bool stream = false);

	TranslationReply *zh2en(const QString &text, bool stream = false);

    static void read_settings();

    static bool first_flag;

    static bool read_flag;

    static bool proxy_flag;

    static std::string proxy_address;

    static int proxy_port;

};

#endif //NOT_POWERFUL_TRANSLATOR_BASICENGINE_H
