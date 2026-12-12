#include "image-production.h"
#include <QtGui>

namespace ImageProduction {
void validate(const Object &options) {
    const QStringList ratios{"1:1", "16:9", "9:16", "4:3", "3:4", "3:2", "2:3"};
    for (auto it = options.begin(); it != options.end(); ++it) {
        if (it.key() == "provider_model") {
            if (!it.value().isString() || it.value().toString().trimmed().isEmpty()) throw Failure("provider_model需为已配置图像路线编号");
        } else if (it.key() == "aspect_ratio" || it.key() == "content_ratio") {
            if (!it.value().isString() || !ratios.contains(it.value().toString()))
                throw Failure(it.key() + " 需为支持的画幅比例");
        } else if (it.key() == "width" || it.key() == "height") {
            const auto size = it.value().toInt(-1);
            if (size < 64 || size > 4096 || size % 2)
                throw Failure(it.key() + " 需为 64–4096 的偶数像素");
        } else if (it.key() == "letterbox") {
            if (!it.value().isBool()) throw Failure("letterbox 需为布尔值");
        } else if (it.key() == "reference_asset_ids" || it.key() == "reference_media_ids") {
            if (!it.value().isArray() || it.value().toArray().size() > 10)
                throw Failure(it.key() + " 需为最多 10 项的编号列表");
            for (const auto &value : it.value().toArray())
                if (!value.isString() || value.toString().isEmpty())
                    throw Failure(it.key() + " 中有无效编号");
        } else throw Failure("不支持的图像制作参数 " + it.key());
    }
    if (options.contains("width") != options.contains("height"))
        throw Failure("输出宽度和高度需一起提供");
    if (options.contains("width") && options.contains("aspect_ratio")) {
        const auto parts = options["aspect_ratio"].toString().split(':');
        if (options["width"].toInt() * parts[1].toInt() != options["height"].toInt() * parts[0].toInt())
            throw Failure("输出宽高与 aspect_ratio 不一致");
    }
}
QByteArray frame(const QByteArray &bytes, const Object &options, Object &metadata) {
    validate(options);
    if (!options["letterbox"].toBool()) return bytes;
    QImage source = QImage::fromData(bytes);
    if (source.isNull()) throw Failure("生成结果无法解码为图片");
    qint64 outputWidth, outputHeight;
    const bool explicitSize = options.contains("width");
    if (explicitSize) {
        outputWidth = options["width"].toInt();
        outputHeight = options["height"].toInt();
    } else if (!options.contains("aspect_ratio")) {
        outputWidth = outputHeight = source.width();
    } else {
        const auto parts = options["aspect_ratio"].toString("1:1").split(':');
        const int horizontal = parts[0].toInt(), vertical = parts[1].toInt();
        qint64 unit = qMax((qint64(source.width()) + horizontal - 1) / horizontal,
                          (qint64(source.height()) + vertical - 1) / vertical);
        unit += unit % 2;
        outputWidth = horizontal * unit;
        outputHeight = vertical * unit;
    }
    if (outputWidth > 64000000 / outputHeight)
        throw Failure("黑边适配后的画布超过6400万像素，请指定所需输出宽高");
    const QSize size{int(outputWidth), int(outputHeight)};
    QImage output(size, QImage::Format_RGB32);
    if (output.isNull()) throw Failure("黑边适配画布无法分配");
    output.fill(Qt::black);
    const QSize fitted = explicitSize || !options.contains("aspect_ratio")
                             ? source.size().scaled(size, Qt::KeepAspectRatio)
                             : source.size();
    const QRect destination(QPoint((size.width() - fitted.width()) / 2, (size.height() - fitted.height()) / 2), fitted);
    QPainter painter(&output);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(destination, source);
    painter.end();
    QByteArray result;
    QBuffer buffer(&result);
    buffer.open(QIODevice::WriteOnly);
    if (!output.save(&buffer, "PNG")) throw Failure("黑边适配图保存失败");
    metadata = {{"source_width", source.width()}, {"source_height", source.height()},
                {"processing", "letterbox-fit"}, {"content_x", destination.x()},
                {"content_y", destination.y()}, {"content_width", fitted.width()}, {"content_height", fitted.height()}};
    return result;
}
}
