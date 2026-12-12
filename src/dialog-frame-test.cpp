#include "frame.h"
#include <QRawFont>
#include <windows.h>

namespace {
void record(QJsonArray &checks, const QString &name, bool passed) {
    checks.append(QJsonObject{{"name", name}, {"passed", passed}});
}

void inspectDialog(QDialog &dialog, const QString &name, const QString &file,
                   QJsonArray &checks) {
    dialog.ensurePolished();
    dialog.setAttribute(Qt::WA_ShowWithoutActivating);
    dialog.show();
    QApplication::processEvents();
    auto caption = dialog.findChild<QWidget *>("dialogCaption");
    auto close = dialog.findChild<QPushButton *>("dialogClose");
    auto handle = reinterpret_cast<HWND>(dialog.winId());
    auto style = GetWindowLongPtrW(handle, GWL_STYLE);
    record(checks, name + "使用背景一体的顶部区域",
           dialog.windowFlags().testFlag(Qt::FramelessWindowHint) && caption && close &&
               !(style & WS_CAPTION) && dialog.layout()->contentsMargins().top() >= 40);

    RECT bounds;
    GetWindowRect(handle, &bounds);
    MSG message{};
    message.hwnd = handle;
    message.message = WM_NCHITTEST;
    message.lParam = MAKELPARAM(bounds.left + qRound(100 * dialog.devicePixelRatioF()),
                               bounds.top + qRound(20 * dialog.devicePixelRatioF()));
    qintptr hit = 0;
    bool drag = ClientFrame::nativeEvent(&dialog, &message, &hit, 40,
                                         QRect(dialog.width() - 46, 0, 46, 40),
                                         dialog.property("clientDialogResizable").toBool()) &&
                hit == HTCAPTION;
    record(checks, name + "顶部可拖动且标题完整留在窗口内",
           drag && caption && caption->geometry().right() < dialog.width());
    if (!file.isEmpty())
        dialog.grab().save(file);
    dialog.hide();
}
} // namespace

void ClientFrame::runDialogTests(QWidget *parent, const QString &directory, QJsonArray &checks) {
    auto rawFont = QRawFont::fromFont(QApplication::font());
    record(checks, "内置简体圆体覆盖中文与拉丁字符",
           QFontInfo(QApplication::font()).family() == "Resource Han Rounded CN" &&
               rawFont.supportsCharacter(uint(0x5BFC)) && rawFont.supportsCharacter(uint('A')));
    record(checks, "正文与占位文字使用加深的颜色",
           QApplication::palette().color(QPalette::Text).lightness() < 50 &&
               QApplication::palette().color(QPalette::PlaceholderText).lightness() < 115);
    QImage focus(120, 40, QImage::Format_ARGB32);
    focus.fill(Qt::transparent);
    const auto emptyFocus = focus;
    QStyleOptionFocusRect option;
    option.rect = focus.rect();
    option.state = QStyle::State_HasFocus | QStyle::State_KeyboardFocusChange;
    {
        QPainter painter(&focus);
        QApplication::style()->drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter);
    }
    record(checks, "统一取消按钮与标签的额外焦点框", focus == emptyFocus);

    QDialog preview(parent);
    preview.setWindowTitle("项目素材 · 添加到画布");
    preview.resize(480, 420);
    auto layout = new QVBoxLayout(&preview);
    auto list = new QListWidget;
    list->addItems({"雨夜街道 · 场景参考", "角色回头 · 分镜首帧", "门口侧逆光 · 镜头候选"});
    layout->addWidget(list);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    inspectDialog(preview, "素材弹窗", directory + "/rounded-material-dialog.png", checks);
    preview.setWindowTitle("项目素材 · 修改后的标题");
    auto title = preview.findChild<QLabel *>("dialogCaptionTitle");
    record(checks, "窗口标题变化会同步到自绘标题", title && title->text() == preview.windowTitle());
    const auto topMargin = layout->contentsMargins().top();
    preview.show();
    QApplication::processEvents();
    preview.hide();
    record(checks, "反复打开弹窗不重复增加顶部间距", topMargin == layout->contentsMargins().top());
    preview.show();
    QApplication::processEvents();
    preview.findChild<QPushButton *>("dialogClose")->click();
    record(checks, "顶部关闭按钮正常关闭弹窗", !preview.isVisible());

    QInputDialog input(parent);
    input.setWindowTitle("新建导演项目");
    input.setLabelText("项目名称");
    input.setTextValue("中文字体与窗口样式验证");
    inspectDialog(input, "输入弹窗", directory + "/rounded-input-dialog.png", checks);
    auto edit = input.findChild<QLineEdit *>();
    record(checks, "输入弹窗保留文本内容", edit && edit->text() == input.textValue());

    QMessageBox confirmation(QMessageBox::Question, "离开当前页面", "当前内容尚未保存，是否继续？",
                            QMessageBox::Discard | QMessageBox::Cancel, parent);
    inspectDialog(confirmation, "确认弹窗", directory + "/rounded-confirmation.png", checks);
    QTimer::singleShot(0, &confirmation, [&] { confirmation.button(QMessageBox::Cancel)->click(); });
    record(checks, "确认弹窗保留取消语义", confirmation.exec() == QMessageBox::Cancel);

    QFileDialog picker(parent, "导入参考素材", directory, "图片 (*.png *.jpg *.webp)");
    picker.setFileMode(QFileDialog::ExistingFile);
    inspectDialog(picker, "文件选择弹窗", directory + "/rounded-file-dialog.png", checks);
    picker.selectFile(directory + "/rounded-material-dialog.png");
    auto expected = QFileInfo(directory + "/rounded-material-dialog.png").absoluteFilePath();
    bool selected = !picker.selectedFiles().isEmpty() &&
                    QFileInfo(picker.selectedFiles().first()).absoluteFilePath() == expected;
    record(checks, "统一文件选择器保留文件路径和筛选器",
           selected && picker.nameFilters().first().contains("*.png"));
    QTimer::singleShot(0, &picker, [&] { QMetaObject::invokeMethod(&picker, "accept"); });
    record(checks, "统一文件选择器能正常确认已有文件",
           picker.exec() == QDialog::Accepted &&
               QFileInfo(picker.selectedFiles().first()).absoluteFilePath() == expected);

    QDialog nested(&preview);
    nested.setWindowTitle("素材预览");
    auto nestedLayout = new QVBoxLayout(&nested);
    nestedLayout->addWidget(new QLabel("导演设计、资产管理、分镜板、制作队列"));
    inspectDialog(nested, "嵌套预览弹窗", {}, checks);
    record(checks, "测试窗口使用的显示缩放", true);
    auto last = checks.last().toObject();
    last["device_pixel_ratio"] = preview.devicePixelRatioF();
    checks[checks.size() - 1] = last;
    ClientFrame::runWindowControlTests(parent, directory, checks);
}
