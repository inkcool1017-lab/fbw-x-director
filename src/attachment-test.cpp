#include "window.h"
#include "documents.h"
#include <QtCore/private/qzipwriter_p.h>
#include <QPdfWriter>

void Window::runComposerTests(const QString &directory, Array &checks) {
    auto record = [&](const QString &name, bool passed) {
        checks.append(Object{{"name", name}, {"passed", passed}, {"dpi_scale", devicePixelRatioF()}});
    };
    Composer editor(this);
    editor.setStyleSheet("QPlainTextEdit#composerInput{background:#fcfbf6;}");
    editor.resize(800, 64);
    editor.show();
    const auto hint = editor.placeholderText();
    int sends = 0;
    connect(&editor, &Composer::sendRequested, &editor, [&] { ++sends; });
    auto compose = [&](const QString &text) {
        QTextCharFormat format;
        format.setUnderlineStyle(QTextCharFormat::DashUnderline);
        QList<QInputMethodEvent::Attribute> attributes;
        if (!text.isEmpty()) {
            attributes.append({QInputMethodEvent::TextFormat, 0, int(text.size()), format});
            attributes.append({QInputMethodEvent::Cursor, int(text.size()), 1, {}});
        }
        QInputMethodEvent event(text, attributes);
        QApplication::sendEvent(&editor, &event);
    };
    compose("da'wa'd");
    auto layout = editor.textCursor().block().layout();
    record("输入法预编辑隐藏占位文字且保留拼音", editor.placeholderText().isEmpty() &&
           editor.toPlainText().isEmpty() && layout && layout->preeditAreaText() == "da'wa'd");
    editor.grab().save(directory + "/composer-preedit.png");
    QKeyEvent confirm(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(&editor, &confirm);
    record("输入法组词期间回车不会发送或停止任务", sends == 0 && editor.toPlainText().isEmpty());
    QInputMethodEvent commit;
    commit.setCommitString("达瓦党");
    QApplication::sendEvent(&editor, &commit);
    record("确认中文候选后保留完整文字", editor.toPlainText() == "达瓦党");
    QKeyEvent send(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    const auto priorSends = sends;
    QApplication::sendEvent(&editor, &send);
    record("中文上屏后的普通回车发送一次", sends == priorSends + 1 && editor.toPlainText() == "达瓦党");
    QKeyEvent newline(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier);
    QApplication::sendEvent(&editor, &newline);
    record("Shift+Enter 保留换行且不发送", sends == priorSends + 1 && editor.toPlainText() == "达瓦党\n");
    editor.clear();
    compose("fen'jing");
    compose({});
    record("取消输入法预编辑后恢复占位提示", editor.toPlainText().isEmpty() && editor.placeholderText() == hint);
    compose("fen");
    QInputMethodEvent partial("jing", {});
    partial.setCommitString("分");
    QApplication::sendEvent(&editor, &partial);
    record("分段确认候选时继续保留预编辑", editor.toPlainText() == "分" &&
           editor.textCursor().block().layout()->preeditAreaText() == "jing");
    QInputMethodEvent finish;
    finish.setCommitString("镜");
    QApplication::sendEvent(&editor, &finish);
    record("多段中文候选完整上屏", editor.toPlainText() == "分镜");
    editor.undo();
    record("中文候选支持撤销", editor.toPlainText() == "分");
    editor.redo();
    record("中文候选支持重做", editor.toPlainText() == "分镜");
    editor.grab().save(directory + "/composer-committed.png");
    editor.clear();
    compose("cao'gao");
    editor.setPlainText("切换后的草稿");
    editor.clear();
    record("替换草稿后清空仍能恢复占位提示", editor.placeholderText() == hint);

    ComposerActionButton action(this);
    action.show();
    action.setStopping(true);
    const auto icon = action.grab().toImage();
    const auto scale = action.devicePixelRatioF();
    const QRect inner(qRound(7 * scale), qRound(7 * scale), qRound(20 * scale), qRound(20 * scale));
    QRect square;
    int pixels = 0;
    for (int y = inner.top(); y <= inner.bottom(); ++y)
        for (int x = inner.left(); x <= inner.right(); ++x) {
            const auto color = icon.pixelColor(x, y);
            if (color.red() >= 240 && color.green() >= 240 && color.blue() >= 232) {
                square |= QRect(x, y, 1, 1);
                ++pixels;
            }
        }
    const QPointF markCenter(square.x() + square.width() / 2.0, square.y() + square.height() / 2.0);
    const QPointF buttonCenter(action.width() * scale / 2, action.height() * scale / 2);
    const auto error = markCenter - buttonCenter;
    checks.append(Object{{"name", "终止图标为轴对齐的实心正方形且物理像素居中"},
                         {"passed", !square.isEmpty() && square.width() == square.height() &&
                                        pixels == square.width() * square.height() &&
                                        std::abs(error.x()) <= 0.5 && std::abs(error.y()) <= 0.5},
                         {"dpi_scale", scale}, {"square_pixels", pixels},
                         {"square_width", square.width()}, {"square_height", square.height()},
                         {"center_error_x", error.x()}, {"center_error_y", error.y()}});
    icon.save(directory + "/composer-stop.png");
    auto alternateFont = action.font();
    alternateFont.setFamily("Times New Roman");
    alternateFont.setPixelSize(32);
    action.setFont(alternateFont);
    record("终止图标不受字体和字号影响", action.grab().toImage() == icon && action.text().isEmpty());
    int clicks = 0;
    connect(&action, &QPushButton::clicked, &action, [&] { ++clicks; });
    action.click();
    record("终止按钮保留点击与无障碍名称", clicks == 1 && action.accessibleName() == "停止导演任务");
    action.setStopping(false);
    record("任务结束后恢复发送箭头", action.accessibleName() == "发送消息" && action.grab().toImage() != icon);

    const auto draft = composer_->toPlainText();
    composer_->clear();
    QInputMethodEvent preview("da'wa'd", {});
    QApplication::sendEvent(composer_, &preview);
    send_->setStopping(true);
    findChild<QFrame *>("composer")->grab().save(directory + "/composer-panel-preedit.png");
    QInputMethodEvent cancel;
    QApplication::sendEvent(composer_, &cancel);
    composer_->setPlainText(draft);
    send_->setStopping(!runningAgent_.isEmpty());
}

void Window::runAttachmentTests(const QString &directory, Array &checks) {
    auto record = [&](const QString &name, bool passed) {
        checks.append(Object{{"name", name}, {"passed", passed}});
    };
    const auto original = project_["source"];
    auto text = QString("第一场 雨夜街道\n角色走到门口，转身看向朋友。\n");
    auto txt = QFileInfo(directory + "/拖入剧本.txt").absoluteFilePath();
    auto md = QFileInfo(directory + "/角色设定.md").absoluteFilePath();
    auto word = QFileInfo(directory + "/导演方案.docx").absoluteFilePath();
    auto pdf = QFileInfo(directory + "/分镜资料.pdf").absoluteFilePath();
    auto csv = QFileInfo(directory + "/库存.csv").absoluteFilePath();
    auto tsv = QFileInfo(directory + "/盘点.tsv").absoluteFilePath();
    auto configuration = QFileInfo(directory + "/采购规则.json").absoluteFilePath();
    writeBytes(csv, "货号,库存\nA01,8\n");
    writeBytes(tsv, "货号\t库存\nA01\t8\n");
    writeBytes(configuration, R"({"threshold":10})");
    writeBytes(txt, text.toUtf8());
    writeBytes(md, ("# 角色设定\n\n" + text).toUtf8());
    {
        QZipWriter zip(word);
        zip.addFile("word/document.xml", QByteArray(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body><w:p><w:r><w:t>第一场 雨夜街道</w:t></w:r></w:p><w:p><w:r><w:t>角色转身看向朋友。</w:t></w:r></w:p></w:body></w:document>"));
        zip.close();
    }
    {
        QPdfWriter writer(pdf);
        QPainter painter(&writer);
        auto font = QApplication::font();
        font.setPointSize(16);
        painter.setFont(font);
        painter.drawText(QRect(100, 100, 4000, 1000), text);
    }
    record("TXT、Markdown 与 DOCX 实际正文读取",
           Documents::read(txt)["text"].toString().contains("雨夜街道") &&
               Documents::read(md)["text"].toString().contains("角色设定") &&
               Documents::read(word)["text"].toString().contains("转身看向朋友"));
    auto pdfText = Documents::read(pdf)["text"].toString();
    checks.append(Object{{"name", "PDF 内嵌中文文字提取"},
                         {"passed", pdfText.contains("雨夜街道")}, {"extracted", pdfText}});

    auto utf16 = QFileInfo(directory + "/unicode.txt").absoluteFilePath();
    auto bytes = QByteArray::fromHex("fffe") + QByteArray(reinterpret_cast<const char *>(text.utf16()), text.size() * 2);
    writeBytes(utf16, bytes);
    record("UTF-16 中文文本读取", Documents::read(utf16)["text"] == text);
    auto invalid = QFileInfo(directory + "/损坏.docx").absoluteFilePath();
    writeBytes(invalid, "invalid-document");
    bool rejected = false;
    try {
        Documents::read(invalid);
    } catch (const Failure &) {
        rejected = true;
    }
    record("损坏的 Word 文件不会作为成功正文", rejected);

    showStage(0);
    composer_->setPlainText("请根据附件继续导演设计");
    QMimeData data;
    data.setUrls({QUrl::fromLocalFile(txt), QUrl::fromLocalFile(md), QUrl::fromLocalFile(word), QUrl::fromLocalFile(pdf),
                  QUrl::fromLocalFile(csv), QUrl::fromLocalFile(tsv), QUrl::fromLocalFile(configuration), QUrl::fromLocalFile(invalid)});
    QDragEnterEvent enter(QPoint(20, 20), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(composer_->viewport(), &enter);
    QDropEvent drop(QPointF(20, 20), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(composer_->viewport(), &drop);
    record("聊天输入框直接接收多文件拖入", enter.isAccepted() && drop.isAccepted() && !pendingAttachments_.isEmpty());
    record("文件拖入保留已输入的消息", composer_->toPlainText() == "请根据附件继续导演设计");

    QEventLoop loop;
    QTimer timeout, poll;
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    connect(&poll, &QTimer::timeout, &loop, [&] {
        if (pendingAttachments_.isEmpty())
            loop.quit();
    });
    poll.start(20);
    timeout.start(10000);
    if (!pendingAttachments_.isEmpty())
        loop.exec();
    record("后台混合导入文档和数据附件", pendingAttachments_.isEmpty() && attachments_.size() == 7);
    const auto projectId = project_.value("id").toString();
    QSet<QString> dataFormats;
    for (const auto &attachment : attachments_) {
        const auto document = Documents::excerpt(store_, projectId, attachment.toString());
        const auto format = document.value("format").toString();
        const auto body = document.value("text").toString();
        if ((format == "csv" && body == "货号,库存\nA01,8\n") ||
            (format == "tsv" && body == "货号\t库存\nA01\t8\n") ||
            (format == "json" && body == R"({"threshold":10})")) dataFormats.insert(format);
    }
    record("CSV、TSV 和 JSON 拖入后可读取原文本", dataFormats.size() == 3);
    record("添加聊天文档保留项目剧本原文", store_.get(project_["id"].toString())["source"] == original);
    if (!attachments_.isEmpty()) {
        auto id = attachments_.first().toString();
        const auto first = Documents::excerpt(store_, project_["id"].toString(), id, 0, 8);
        const auto next = Documents::excerpt(store_, project_["id"].toString(), id, 8, 16000);
        record("导演文档工具可按位置连续读取正文",
               first["next_offset"] == 8 && first["text"].toString() + next["text"].toString() == text);
        auto other = store_.create("文档权限验证");
        bool isolated = false;
        try {
            Documents::excerpt(store_, other["id"].toString(), id);
        } catch (const Failure &) {
            isolated = true;
        }
        record("文档读取限定在所属项目", isolated);
        const auto before = attachments_.size();
        attachmentBar_->findChildren<QPushButton *>().first()->click();
        record("文档附件可以从发送列表移除", attachments_.size() == before - 1);
    }
    statusBar()->clearMessage();
    grab().save(directory + "/chat-documents.png");
    attachments_ = {};
    composer_->clear();
    renderAttachments();
}
