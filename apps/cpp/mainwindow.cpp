//
// Created by pzy123 on 1/6/2024.
//

// You may need to build the project (run Qt uic code generator) to get "ui_Mainwindow.h" resolved 你好

#include "mainwindow.h"
#include "ui_mainwindow.h"
#include <QString>
#include <QDebug>
#include <QIcon>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QVBoxLayout>
#include <QLineEdit>
#include <QDialog>
#include <QFileDialog>
#include <QScrollArea>
#include <QScreen>
#include <QSaveFile>
#include <QApplication>
#include <QDialogButtonBox>
#include "Ocr/OcrBackend.h"

MainWindow::MainWindow(QWidget *parent) :
		QMainWindow(parent), ui(new Ui::MainWindow) {
	ui->setupUi(this);
    initVariable();
    initSignalSlot();
    initEvent();
    initSettings();
    initWindows();
    initTest();
}

MainWindow::~MainWindow() {
    closing = true;
    screenshot->cancel(false);
    cancelTranslations();
    delete mouse_listener;
    delete cursorEN;
    delete cursorZH;
    delete ui;
}

void MainWindow::closeEvent(QCloseEvent *event) {
    SET_SIZE(this->width(), this->height());
    SET_PROXY_FLAG(BasicEngine::proxy_flag);
    SET_PROXY_ADDRESS(BasicEngine::proxy_address);
    SET_PROXY_PORT(BasicEngine::proxy_port);
    // Call your custom function
    WRITE_SETTINGS();

    // Optionally, prompt the user before closing
    auto reply = QMessageBox::question(this, tr("Confirm Close"),
                                       tr("Are you sure you want to quit?"),
                                       QMessageBox::Yes | QMessageBox::No);

    if (reply == QMessageBox::Yes) {
        closing = true;
        screenshot->cancel(false);
        cancelTranslations();
        event->accept(); // Accept the close event
        QApplication::quit();
    } else {
        event->ignore(); // Ignore the close event
    }
}

void MainWindow::on_exitBtn_clicked() {
	this->close();
}

void MainWindow::screenshotTranslate(){
    if (closing || screenshot->isActive())
        return;
    ui->statusEN->setText(tr("正在截图，Esc 或右键取消…"));
    mouse_listener->setIfMouseSelect(false);
    screenshot->start(this);
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event) {
	// Check if the event is a key press event
	if (event->type() == QEvent::KeyPress) {
		auto *keyEvent = dynamic_cast<QKeyEvent *>(event);

		// Handling Shift+Enter for newline insertion
		if (keyEvent->key() == Qt::Key_Return && keyEvent->modifiers() == Qt::ShiftModifier) {
			if (obj == ui->inputZH || obj == ui->inputEN) {
                auto *textEdit = qobject_cast<QPlainTextEdit *>(obj);
				if (textEdit) {
					textEdit->insertPlainText("\n");
				}
				return true;
			}
		}
			// Handling Enter for triggering translation
		else if (keyEvent->key() == Qt::Key_Return) {
			if (obj == ui->inputZH) {
				zh2enTranslate();
				this->clearFocus();
				return true;
			} else if (obj == ui->inputEN) {
				en2zhTranslate();
				this->clearFocus();
				return true;
			}
		}
	}
	// Pass the event on to the parent class
	return QMainWindow::eventFilter(obj, event);
}

void MainWindow::en2zhTranslate() {
    startTranslation(ui->inputEN->toPlainText(), true);
}

void MainWindow::startTranslation(const QString &text, bool en2zh) {
    auto &pending = en2zh ? en2zh_request : zh2en_request;
    auto old = pending;
    pending.clear();
    if (old)
        old->cancel();
    auto *output = en2zh ? ui->outputZH : ui->outputEN;
    output->clear();
    setCursorFormat(en2zh ? cursorZH : cursorEN);
    auto *request = en2zh ? engine->en2zh(text, ui->actionChatGPT_Stream->isChecked())
                         : engine->zh2en(text, ui->actionChatGPT_Stream->isChecked());
    pending = request;
    (en2zh ? ui->statusEN : ui->statusZH)->setText("正在翻译...");
    connect(request, &TranslationReply::text, this, [this, request, en2zh](const QString &text) {
        if ((en2zh ? en2zh_request : zh2en_request) == request)
            display_status_result(text, "正在翻译...", en2zh);
    });
    connect(request, &TranslationReply::finished, this, [this, request, en2zh](const QString &, const QString &status) {
        auto &pending = en2zh ? en2zh_request : zh2en_request;
        if (pending == request) {
            display_status_result({}, status, en2zh);
            pending.clear();
        }
    });
}

void MainWindow::cancelTranslations() {
    for (auto *pending : {&en2zh_request, &zh2en_request}) {
        auto request = *pending;
        pending->clear();
        if (request)
            request->cancel();
    }
}

void MainWindow::zh2enTranslate() {
    startTranslation(ui->inputZH->toPlainText(), false);
}

void MainWindow::recv_from_mouse_listener(const QString& text) {
    if (closing || screenshot->isActive())
        return;
    ui->inputEN->setPlainText(text);
    en2zhTranslate();
}

void MainWindow::selectionCheckBox_changed() {
    if (ui->selectionCheckBox->isChecked()){
        mouse_listener->setIfMouseSelect(true);
    }else {
        mouse_listener->setIfMouseSelect(false);
    }
}

void MainWindow::on_copyZHBtn_clicked() {
    ui->outputZH->selectAll();
    ui->outputZH->copy();
    ui->outputZH->moveCursor(QTextCursor::End);
//    clipboard->setText(ui->outputZH->toPlainText());
}

void MainWindow::onTopCheckBox_changed() {
    SET_ON_TOP_FLAG(ui->onTopCheckBox->isChecked());
    if (_ON_TOP_FLAG){
        this->setWindowFlags(Qt::WindowStaysOnTopHint);
        this->show();
    } else {
        this->setWindowFlags(Qt::Widget);
        this->show();
    }
}

void MainWindow::display_status_result(const QString& output, const QString& status, bool flag) {
    if (flag){
        ui->statusEN->setText(status);
        cursorZH->insertText(output);
//        ui->outputZH->setPlainText(output);
    } else {
        ui->statusZH->setText(status);
        cursorEN->insertText(output);
//        ui->outputEN->setPlainText(output);
        if (ui->actionAuto_Copy_EN->isChecked()){
            clipboard->setText(ui->outputEN->toPlainText());
        }
    }
}

void MainWindow::initTest() {
    ui->inputZH->setPlainText("请在这里输入中文");
    ui->inputEN->setPlainText("请在这里输入英文");
    ui->outputEN->setText("这里会输出英文");
    ui->outputZH->setText("这里会输出中文");
}

void MainWindow::initVariable() {
    google_engine = std::make_shared<GoogleEngine>();
    openai_engine = std::make_shared<OpenAIEngine>();
    baidu_engine = std::make_shared<BaiduEngine>();
    engine = std::static_pointer_cast<BasicEngine>(google_engine);
    cursorEN = new QTextCursor(ui->outputEN->textCursor());
    cursorZH = new QTextCursor(ui->outputZH->textCursor());
    mouse_listener = new MouseSelection();
    clipboard = QGuiApplication::clipboard();
    screenshot = new ScreenCapture(this);
}

void MainWindow::initSignalSlot() {
    QObject::connect(mouse_listener, &MouseSelection::passSelectedText, this, &MainWindow::recv_from_mouse_listener);
    QObject::connect(ui->selectionCheckBox, &QCheckBox::checkStateChanged, this, &MainWindow::selectionCheckBox_changed);
    QObject::connect(ui->onTopCheckBox, &QCheckBox::checkStateChanged, this, &MainWindow::onTopCheckBox_changed);
    QObject::connect(ui->modeBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::updateWindow);
    QObject::connect(ui->hideInputCheckBox, &QCheckBox::checkStateChanged, this, &MainWindow::updateWindow);
    QObject::connect(ui->engineBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::engineBox_changed);
    QObject::connect(ui->actionCheck_Proxy, &QAction::triggered, this, &MainWindow::check_proxy);
    QObject::connect(ui->actionSet_Proxy, &QAction::triggered, this, &MainWindow::set_proxy);
    QObject::connect(ui->actionMinimalist_Mode, &QAction::triggered, this, &MainWindow::minimalListMode);
    QObject::connect(ui->actionModify_OpenAI_API, &QAction::triggered, this, &MainWindow::enterOpenAIAPI);
    QObject::connect(ui->actionModify_Baidu_API, &QAction::triggered, this, &MainWindow::enterBaiduAPI);
    ui->menusettings->addAction(tr("OCR 设置…"), this, &MainWindow::configureOcr);
    QObject::connect(ui->actionAbout, &QAction::triggered, this, &MainWindow::about);
    QObject::connect(ui->screenshotBtn, &QPushButton::clicked, this, &MainWindow::screenshotTranslate);
    ui->screenshotBtn->setText(tr("截图"));
    ui->screenshotBtn->setToolTip(tr("区域截图与预览；C++ 版尚未接入 OCR"));
    connect(screenshot, &ScreenCapture::canceled, this, [this] {
        if (!closing) {
            mouse_listener->setIfMouseSelect(ui->selectionCheckBox->isChecked());
            ui->statusEN->setText(tr("已取消截图"));
        }
    });
    connect(screenshot, &ScreenCapture::failed, this, [this](const QString &message) {
        mouse_listener->setIfMouseSelect(ui->selectionCheckBox->isChecked());
        ui->statusEN->setText(message);
    });
    connect(screenshot, &ScreenCapture::captured, this, [this](const QImage &image) {
        mouse_listener->setIfMouseSelect(ui->selectionCheckBox->isChecked());
        const auto backend = QString::fromStdString(Settings::OCR_BACKEND);
        const auto *info = Ocr::backendInfo(backend);
        ui->statusEN->setText(tr("截图完成；%1 尚未接入，当前仅预览").arg(info ? info->name : backend));
        auto *viewer = new QDialog(this);
        viewer->setAttribute(Qt::WA_DeleteOnClose);
        viewer->setWindowTitle(tr("截图预览"));
        auto *layout = new QVBoxLayout(viewer);
        auto *label = new QLabel;
        label->setAccessibleName(tr("选区截图"));
        label->setPixmap(QPixmap::fromImage(image));
        auto *scroll = new QScrollArea;
        scroll->setWidget(label);
        layout->addWidget(scroll);
        auto *save = new QPushButton(tr("保存图片…"));
        layout->addWidget(save);
        connect(save, &QPushButton::clicked, viewer, [viewer, image] {
            const auto path = QFileDialog::getSaveFileName(viewer, tr("保存截图"),
                                                         "screenshot.png", tr("PNG 图片 (*.png)"));
            if (path.isEmpty())
                return;
            QSaveFile output(path);
            if (!output.open(QIODevice::WriteOnly) || !image.save(&output, "PNG") || !output.commit())
                QMessageBox::warning(viewer, tr("保存失败"), tr("无法写入图片，请检查路径和权限。"));
        });
        auto *close = new QPushButton(tr("关闭"));
        layout->addWidget(close);
        connect(close, &QPushButton::clicked, viewer, &QDialog::close);
        const auto available = screen()->availableGeometry().size();
        viewer->resize(qMin(900, int(available.width() * 0.85)), qMin(650, int(available.height() * 0.85)));
        viewer->show();
    });
    QObject::connect(ui->actionManual, &QAction::triggered, this, &MainWindow::openManual);
}

void MainWindow::initEvent() {
    ui->outputEN->hide();
    ui->inputZH->hide();
    ui->inputZH->installEventFilter(this);
    ui->inputEN->installEventFilter(this);
}

void MainWindow::initSettings() {
    READ_SETTINGS();
}

void MainWindow::initWindows() {
    setWindowTitle("not-powerful-translator");
    setWindowIcon(QIcon(":/IDI_ICON1"));
    resize(_SIZE_WIDTH, _SIZE_HEIGHT);
    if (_ON_TOP_FLAG){
        this->setWindowFlags(Qt::WindowStaysOnTopHint);
        ui->onTopCheckBox->setChecked(true);
    }
    if (_MINIMAL_FLAG){
        ui->actionMinimalist_Mode->setChecked(true);
        ui->display_widget->hide();
        ui->func_widget->hide();
    }
    if (_HIDE_INPUT_FLAG){
        ui->hideInputCheckBox->setChecked(true);
        ui->inputZH->hide();
        ui->inputEN->hide();
    }
    ui->copyZHBtn->hide();
    if (!mouse_listener->isAvailable()) {
        ui->selectionCheckBox->setChecked(false);
        ui->selectionCheckBox->setEnabled(false);
        ui->selectionCheckBox->setToolTip(tr("当前桌面未提供 Qt 主选区，跨应用划词尚未适配"));
    }
}

void MainWindow::engineBox_changed(int index) {
    switch (index) {
        case 0:
            engine = std::static_pointer_cast<BasicEngine>(google_engine);
            break;
        case 1:
            if (!CHECK_OPENAI_API())
                enterOpenAIAPI();
            if (CHECK_OPENAI_API()){
                engine = std::static_pointer_cast<BasicEngine>(openai_engine);
                engine->setAPI();
            }
            else
                ui->engineBox->setCurrentIndex(0);
            break;
        case 2:
            if (!CHECK_BAIDU_API())
                enterBaiduAPI();
            if (CHECK_BAIDU_API()) {
                engine = std::static_pointer_cast<BasicEngine>(baidu_engine);
                engine->setAPI();
            }
            else
                ui->engineBox->setCurrentIndex(0);
            break;
        default:
            engine = std::static_pointer_cast<BasicEngine>(google_engine);
            break;
    }
}

void MainWindow::enterOpenAIAPI() {
    QDialog dialog(this);
    dialog.setWindowTitle("输入OpenAI API");
    dialog.resize(200, 200);
    auto *layout = new QVBoxLayout(&dialog);
    auto *apibaseEdit = new QLineEdit(&dialog);
    auto *apikeyEdit = new QLineEdit(&dialog);
    apibaseEdit->setText(QString::fromStdString(_OPENAI_BASE_URL));
    apibaseEdit->setPlaceholderText("https://api.openai.com/v1");
    auto *apibaseLabel = new QLabel("OPENAI_BASE_URL", &dialog);
    auto *apikeyLabel = new QLabel("OPENAI API KEY", &dialog);
    auto *button = new QPushButton("确定", &dialog);
    layout->addWidget(apibaseLabel);
    layout->addWidget(apibaseEdit);
    layout->addWidget(apikeyLabel);
    layout->addWidget(apikeyEdit);
    layout->addWidget(button);
    QObject::connect(button, &QPushButton::clicked, [&](){
        SET_OPENAI_BASE_URL(apibaseEdit->text().toStdString());
        SET_OPENAI_API_KEY(apikeyEdit->text().toStdString());
        dialog.close();
    });
    dialog.show();
    dialog.exec();
}

void MainWindow::enterBaiduAPI() {
    QDialog dialog(this);
    dialog.setWindowTitle("输入Baidu API");
    dialog.resize(200, 200);
    auto *layout = new QVBoxLayout(&dialog);
    auto *apibaseEdit = new QLineEdit(&dialog);
    auto *apikeyEdit = new QLineEdit(&dialog);
    auto *apibaseLabel = new QLabel("BAIDU APPID", &dialog);
    auto *apikeyLabel = new QLabel("BAIDU KEY", &dialog);
    auto *button = new QPushButton("确定", &dialog);
    layout->addWidget(apibaseLabel);
    layout->addWidget(apibaseEdit);
    layout->addWidget(apikeyLabel);
    layout->addWidget(apikeyEdit);
    layout->addWidget(button);
    QObject::connect(button, &QPushButton::clicked, [&](){
        SET_BAIDU_APPID(apibaseEdit->text().toStdString());
        SET_BAIDU_KEY(apikeyEdit->text().toStdString());
        dialog.close();
    });
    dialog.show();
    dialog.exec();
}

void MainWindow::configureOcr() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("OCR 设置"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *local = new QComboBox(&dialog);
    auto *enhancement = new QComboBox(&dialog);
    enhancement->addItem(tr("不使用"), "");
    for (const auto &info : Ocr::backends()) {
        auto *combo = info.remote ? enhancement : local;
        combo->addItem(info.name + (info.implemented ? QString{} : tr("（预留）")), info.id);
    }
    const auto select = [](QComboBox *combo, const std::string &id) {
        const auto value = QString::fromStdString(id);
        auto index = combo->findData(value);
        if (index < 0) {
            combo->addItem(tr("未知后端（%1）").arg(value), value);
            index = combo->count() - 1;
        }
        combo->setCurrentIndex(index);
    };
    select(local, Settings::OCR_BACKEND);
    select(enhancement, Settings::OCR_ENHANCEMENT_BACKEND);
    for (auto *combo : {local, enhancement}) {
        const auto title = combo == local ? tr("本地 OCR：") : tr("手动 API 增强：");
        auto *label = new QLabel(title, &dialog);
        label->setBuddy(combo);
        combo->setAccessibleName(title);
        layout->addWidget(label);
        layout->addWidget(combo);
    }
    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    const auto updateStatus = [=] {
        QStringList descriptions;
        for (auto *combo : {local, enhancement}) {
            const auto id = combo->currentData().toString();
            if (id.isEmpty())
                continue;
            const auto *info = Ocr::backendInfo(id);
            descriptions << (info ? info->name + "：" + info->description : tr("未知 OCR 后端：%1").arg(id));
        }
        status->setText(descriptions.join('\n'));
    };
    connect(local, &QComboBox::currentIndexChanged, &dialog, updateStatus);
    connect(enhancement, &QComboBox::currentIndexChanged, &dialog, updateStatus);
    updateStatus();
    auto *note = new QLabel(tr("当前 C++ 后端均为预留，截图仍仅预览和保存。选择不会安装模型或发出请求；API 增强仅供手动使用，不自动上传或回退。"), &dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Save)->setText(tr("保存"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        auto settings = Settings::data;
        settings["OCR_BACKEND"] = local->currentData().toString().toStdString();
        settings["OCR_ENHANCEMENT_BACKEND"] = enhancement->currentData().toString().toStdString();
        if (!Settings::save_settings(settings)) {
            QMessageBox::warning(&dialog, tr("保存失败"), tr("无法写入 OCR 设置，请检查配置文件路径和权限。"));
            return;
        }
        Settings::OCR_BACKEND = settings["OCR_BACKEND"];
        Settings::OCR_ENHANCEMENT_BACKEND = settings["OCR_ENHANCEMENT_BACKEND"];
        dialog.accept();
    });
    layout->addWidget(buttons);
    dialog.resize(540, 380);
    dialog.exec();
}

void MainWindow::updateWindow() {
    SET_HIDE_INPUT_FLAG(ui->hideInputCheckBox->isChecked());
    if (ui->modeBox->currentIndex() == 0) {
        ui->statusEN->show();
        ui->statusZH->hide();
        ui->outputZH->show();
        ui->inputZH->hide();
        ui->outputEN->hide();
        if (!_HIDE_INPUT_FLAG) {
            ui->inputEN->show();
        } else {
            ui->inputEN->hide();
        }
    } else if (ui->modeBox->currentIndex() == 1) {
        ui->statusEN->hide();
        ui->statusZH->show();
        ui->outputZH->hide();
        ui->inputEN->hide();
        ui->outputEN->show();
        if (!_HIDE_INPUT_FLAG) {
            ui->inputZH->show();
        } else {
            ui->inputZH->hide();
        }
    } else {
        ui->statusEN->show();
        ui->outputZH->show();
        ui->outputEN->show();
        if (!_HIDE_INPUT_FLAG) {
            ui->inputZH->show();
            ui->inputEN->show();
        } else {
            ui->inputZH->hide();
            ui->inputEN->hide();
        }
    }
}
void MainWindow::setCursorFormat(QTextCursor *cursor) {
    cursor->movePosition(QTextCursor::Start);
    auto block_format = QTextBlockFormat();
    block_format.setLineHeight(150, QTextBlockFormat::ProportionalHeight);
    cursor->setBlockFormat(block_format);
}

void MainWindow::check_proxy() {
    std::string proxy = BasicEngine::getProxy();
    // using QMessageBox to show the proxy
    QMessageBox::information(this, "Proxy", QString(proxy.c_str()));
}

void MainWindow::set_proxy() {
    // using QDialog to set the proxy
    QDialog dialog(this);
    dialog.setWindowTitle("设置代理");
    dialog.resize(200, 200);
    auto *layout = new QVBoxLayout(&dialog);
    auto *proxyEdit = new QLineEdit(&dialog);
    auto *portEdit = new QLineEdit(&dialog);
    auto *proxyLabel = new QLabel("代理地址", &dialog);
    auto *portLabel = new QLabel("端口", &dialog);
    auto *button = new QPushButton("确定", &dialog);
    layout->addWidget(proxyLabel);
    layout->addWidget(proxyEdit);
    layout->addWidget(portLabel);
    layout->addWidget(portEdit);
    layout->addWidget(button);
    QObject::connect(button, &QPushButton::clicked, [&](){
        std::string proxy = proxyEdit->text().toStdString();
        int port = portEdit->text().toInt();
        BasicEngine::setProxy(proxy, port, false);
        dialog.close();
    });
    dialog.show();
    dialog.exec();
}

void MainWindow::about() {
    QMessageBox::about(this, "About",
                             "<p style='font-family: Arial, Simsun; font-size: 16px'>不太全能的翻译(not powerful translator)3.1.0</p>"
                             "<p style='font-family: Arial, Simsun; font-size: 16px'>暂无任何许可证</p>"
                             "<p style='font-family: Arial, Simsun; font-size: 16px'>作者：brilliantrough/pezayo</p>"
                             "<p style='font-family: Arial, Simsun; font-size: 16px'>速速去github给我点个star吧</p>");
}

void MainWindow::openManual() {
    QDesktopServices::openUrl(QUrl("https://github.com/brilliantrough/not-powerful-translator"));
}

void MainWindow::minimalListMode() {
    SET_MINIMAL_FLAG(ui->actionMinimalist_Mode->isChecked());
    if (_MINIMAL_FLAG){
        ui->display_widget->hide();
        ui->func_widget->hide();
    }
    else {
        ui->display_widget->show();
        ui->func_widget->show();
    }
}
