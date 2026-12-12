#include "image-production.h"
#include <QtGui>
#include <functional>

Array imageProductionTests() {
    Array checks;
    auto need = [](bool valid, const QString &message) {
        if (!valid) throw Failure(message);
    };
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try {
            run();
            checks.append(Object{{"name", name}, {"passed", true}});
        } catch (const std::exception &error) {
            checks.append(Object{{"name", name}, {"passed", false},
                                 {"error", QString::fromUtf8(error.what())}});
        }
    };
    auto picture = [](const QSize &size) {
        QImage source(size, QImage::Format_RGB32);
        source.fill(QColor("#be3428"));
        source.setPixelColor(0, 0, Qt::blue);
        source.setPixelColor(size.width() - 1, size.height() - 1, Qt::green);
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        if (!source.save(&buffer, "PNG")) throw Failure("测试图片编码失败");
        return bytes;
    };
    test("3比4资产按9比16外框包装且保留原始像素", [&] {
        Object metadata;
        const auto bytes = picture(QSize(300, 400));
        const auto result = QImage::fromData(ImageProduction::frame(bytes,
            {{"aspect_ratio", "9:16"}, {"content_ratio", "3:4"}, {"letterbox", true}}, metadata));
        need(result.width() * 16 == result.height() * 9, "输出未采用9比16外框");
        need(metadata["content_width"].toInt() == 300 && metadata["content_height"].toInt() == 400,
             "默认包装缩放了原始内容");
        const int x = metadata["content_x"].toInt(), y = metadata["content_y"].toInt();
        need(y > x && result.pixelColor(x, y) == QColor(Qt::blue) &&
             result.pixelColor(x + 299, y + 399) == QColor(Qt::green), "上下补边或完整像素保留失败");
        need(result.copy(QRect(x, y, 300, 400)) == QImage::fromData(bytes), "包装改写了原始内容像素");
        need(result.pixelColor(result.width() / 2, 0) == QColor(Qt::black), "缺少顶部黑边");
    });
    test("方形资产按16比9外框包装且不裁切", [&] {
        Object metadata;
        const auto result = QImage::fromData(ImageProduction::frame(picture(QSize(300, 300)),
            {{"aspect_ratio", "16:9"}, {"letterbox", true}}, metadata));
        need(result.width() * 9 == result.height() * 16 && metadata["content_x"].toInt() > metadata["content_y"].toInt(),
             "横版外框没有正确左右补边");
        need(metadata["content_width"].toInt() == 300 && metadata["content_height"].toInt() == 300,
             "默认横版包装改变了原始内容大小");
    });
    test("显式输出尺寸继续按原比例适配完整内容", [&] {
        Object metadata;
        const auto result = QImage::fromData(ImageProduction::frame(picture(QSize(300, 400)),
            {{"aspect_ratio", "9:16"}, {"letterbox", true}, {"width", 900}, {"height", 1600}}, metadata));
        need(result.size() == QSize(900, 1600) && metadata["content_width"].toInt() == 900 &&
             metadata["content_height"].toInt() == 1200 && metadata["content_y"].toInt() == 200,
             "显式尺寸的比例适配行为变化");
    });
    test("旧版未指定画幅的补边请求继续输出方形", [&] {
        Object metadata;
        const auto result = QImage::fromData(ImageProduction::frame(picture(QSize(320, 180)),
            {{"letterbox", true}}, metadata));
        need(result.size() == QSize(320, 320) && metadata["content_width"].toInt() == 320 &&
             metadata["content_height"].toInt() == 180, "旧版默认方形行为变化");
    });
    test("无需补边的图像保留原始字节", [&] {
        const auto bytes = picture(QSize(300, 400));
        Object metadata;
        need(ImageProduction::frame(bytes, {{"aspect_ratio", "9:16"}, {"letterbox", false}}, metadata) == bytes &&
             metadata.isEmpty(), "非补边请求改写了原始图像");
    });
    test("旧版竖图默认方形请求保留既有适配尺寸", [&] {
        Object metadata;
        const auto result = QImage::fromData(ImageProduction::frame(picture(QSize(300, 400)),
            {{"letterbox", true}}, metadata));
        need(result.size() == QSize(300, 300) && metadata["content_width"].toInt() == 225 &&
             metadata["content_height"].toInt() == 300, "旧版竖图默认补边行为变化");
    });
    return checks;
}
