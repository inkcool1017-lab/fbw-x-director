#include "documents.h"
#include <QtCore/private/qzipreader_p.h>
#include <QPdfDocument>
#include <QPdfSelection>
#include <windows.h>

namespace {
void requireDocument(bool valid, const QString &message) {
    if (!valid)
        throw Failure(message);
}
QString decodeText(QByteArray bytes) {
    if (bytes.startsWith("\xef\xbb\xbf"))
        bytes.remove(0, 3);
    if (bytes.startsWith("\xff\xfe") || bytes.startsWith("\xfe\xff")) {
        QStringDecoder decoder(QStringDecoder::Utf16);
        return decoder(bytes);
    }
    QStringDecoder decoder(QStringDecoder::Utf8);
    const auto text = decoder(bytes);
    if (!decoder.hasError())
        return text;
    auto size = MultiByteToWideChar(54936, MB_ERR_INVALID_CHARS, bytes.data(), int(bytes.size()), nullptr, 0);
    requireDocument(size > 0, "文本编码无法识别，请另存为 UTF-8 后添加");
    std::wstring unicode(size, L'\0');
    MultiByteToWideChar(54936, MB_ERR_INVALID_CHARS, bytes.data(), int(bytes.size()), unicode.data(), size);
    return QString::fromStdWString(unicode);
}
QString wordText(const QString &file) {
    QZipReader zip(file);
    qint64 total = 0;
    bool hasDocument = false;
    for (const auto &entry : zip.fileInfoList()) {
        total += entry.size;
        if (entry.filePath == "word/document.xml") {
            hasDocument = true;
            requireDocument(entry.size <= 16 * 1024 * 1024, "Word 正文过大，请拆分文档后添加");
        }
    }
    requireDocument(hasDocument && total <= 128 * 1024 * 1024, "Word 文件无效或解压内容过大");
    QXmlStreamReader xml(zip.fileData("word/document.xml"));
    QString text;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            if (xml.name() == u"t")
                text += xml.readElementText(QXmlStreamReader::IncludeChildElements);
            else if (xml.name() == u"tab")
                text += '\t';
            else if (xml.name() == u"br" || xml.name() == u"cr")
                text += '\n';
        } else if (xml.isEndElement()) {
            if (xml.name() == u"p" || xml.name() == u"tr")
                text += '\n';
            else if (xml.name() == u"tc")
                text += '\t';
        }
    }
    requireDocument(!xml.hasError(), "Word 正文无法解析，请重新保存文档后添加");
    return text.trimmed();
}
QString normalizePdfIdeographs(QString text) {
    // Some embedded CJK fonts map ordinary Han glyphs to radical code points.
    // Use Unicode's equivalent ideographs while preserving punctuation and spacing.
    static const auto equivalents = [] {
        QHash<ushort, ushort> result;
        for (auto line : readBytes(":/text/unified-ideographs.txt").split('\n')) {
            auto fields = line.split('#').first().trimmed().split(';');
            if (fields.size() != 2)
                continue;
            auto range = fields[0].trimmed().split('.');
            auto first = range.first().toUShort(nullptr, 16);
            auto last = range.size() > 1 ? range.last().toUShort(nullptr, 16) : first;
            auto equivalent = fields[1].trimmed().toUShort(nullptr, 16);
            if (first < 0x2e80 || last > 0x2fdf)
                continue;
            for (int value = first; value <= last; ++value)
                result.insert(ushort(value), equivalent);
        }
        return result;
    }();
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto value = text[i].unicode();
        if (equivalents.contains(value))
            text[i] = QChar(equivalents[value]);
        else if (value >= 0x2f00 && value <= 0x2fdf)
            text.replace(i, 1, QString(text[i]).normalized(QString::NormalizationForm_KC));
    }
    return text;
}
} // namespace

bool Documents::supported(const QString &file) {
    return QStringList{"txt", "md", "markdown", "docx", "pdf", "csv", "tsv", "json"}.contains(QFileInfo(file).suffix().toLower());
}
Object Documents::read(const QString &file) {
    requireDocument(supported(file), "支持 TXT、Markdown、DOCX、PDF、CSV、TSV 和 JSON 文件");
    const auto size = QFileInfo(file).size();
    requireDocument(size > 0 && size <= 32 * 1024 * 1024, "文档需在 32 MB 以内");
    const auto extension = QFileInfo(file).suffix().toLower();
    QString text;
    int pages = 0;
    if (extension == "pdf") {
        QPdfDocument pdf;
        const auto error = pdf.load(file);
        requireDocument(error != QPdfDocument::Error::IncorrectPassword, "PDF 已加密，请解锁后再添加");
        requireDocument(error == QPdfDocument::Error::None, "PDF 文件无法读取");
        pages = pdf.pageCount();
        requireDocument(pages <= 1000, "PDF 超过 1000 页，请按章节拆分后添加");
        for (int page = 0; page < pages; ++page) {
            text += QString("\n\n[第 %1 页]\n").arg(page + 1) + pdf.getAllText(page).text();
            requireDocument(text.size() <= 2 * 1024 * 1024, "PDF 正文过长，请按章节拆分后添加");
        }
        text = normalizePdfIdeographs(text);
    } else if (extension == "docx")
        text = wordText(file);
    else
        text = decodeText(readBytes(file));
    text.replace("\r\n", "\n");
    requireDocument(!text.contains(QChar::Null), "文件含有二进制内容，无法作为文本读取");
    requireDocument(text.size() <= 2 * 1024 * 1024, "文档正文过长，请按章节拆分后添加");
    bool readable = !text.trimmed().isEmpty();
    if (extension == "pdf") {
        auto body = text;
        body.remove(QRegularExpression("\\[第 \\d+ 页\\]"));
        readable = !body.trimmed().isEmpty();
    }
    return {{"text", text}, {"format", extension}, {"characters", text.size()},
            {"pages", pages}, {"readable", readable},
            {"note", readable ? "" : "文档暂无可提取的文字，扫描件需要文字识别后才能读取正文"}};
}

Object Documents::excerpt(Store &store, const QString &project, const QString &id, int offset, int length) {
    auto media = store.medium(id, project);
    requireDocument(media["kind"] == "document", "所选附件不是文档");
    requireDocument(offset >= 0 && length > 0 && length <= 16000, "文档读取范围无效");
    auto document = read(store.mediaPath(id, project));
    auto text = document.take("text").toString();
    requireDocument(offset <= text.size(), "文档读取位置超出正文范围");
    document["media_id"] = id;
    document["name"] = media["name"];
    document["offset"] = offset;
    document["text"] = text.mid(offset, length);
    document["next_offset"] = offset + length < text.size() ? QJsonValue(offset + length) : QJsonValue();
    return document;
}
