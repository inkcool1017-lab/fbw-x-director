#include "frame.h"
#include <QAbstractNativeEventFilter>
#include <dwmapi.h>
#include <windows.h>

namespace {
constexpr int captionHeight = 40;

class DialogFrame final : public QObject {
  public:
    explicit DialogFrame(QDialog *dialog) : QObject(dialog), dialog_(dialog) {
        dialog_->setProperty("clientDialogFrame", true);
        dialog_->setWindowFlag(Qt::FramelessWindowHint);
        const auto arguments = QCoreApplication::arguments();
        if (arguments.contains("--canvas-test") || arguments.contains("--smoke-test"))
            dialog_->setAttribute(Qt::WA_ShowWithoutActivating);
        dialog_->installEventFilter(this);

        header_ = new QWidget(dialog_);
        header_->setObjectName("dialogCaption");
        header_->setAutoFillBackground(true);
        header_->setStyleSheet("QWidget#dialogCaption { background:#0F1117; border-bottom:1px solid #1E2230; }");
        title_ = new QLabel(header_);
        title_->setObjectName("dialogCaptionTitle");
        title_->setStyleSheet(
            "background:transparent;color:#E8E7E2;font-family:'Segoe UI Variable Text','Microsoft YaHei UI','Segoe UI';"
            "font-size:12px;font-weight:600;");
        close_ = new QPushButton("×", header_);
        close_->setObjectName("dialogClose");
        close_->setAccessibleName("关闭");
        close_->setToolTip("关闭");
        close_->setFocusPolicy(Qt::NoFocus);
        close_->setStyleSheet(
            "QPushButton{background:transparent;border:0;border-radius:0;padding:0;min-height:0;"
            "font-family:'Segoe UI';font-size:18px;color:#AEB4C7;}"
            "QPushButton:hover{background:#D94854;color:#FFFFFF;}");
        connect(close_, &QPushButton::clicked, dialog_, &QDialog::close);
        reserveCaption();
        updateGeometry();
    }

  protected:
    bool eventFilter(QObject *, QEvent *event) override {
        switch (event->type()) {
        case QEvent::Show:
            reserveCaption();
            updateGeometry();
            configureNativeFrame();
            break;
        case QEvent::Resize:
        case QEvent::WindowTitleChange:
            updateGeometry();
            break;
        case QEvent::LayoutRequest:
            reserveCaption();
            updateGeometry();
            break;
        default:
            break;
        }
        return false;
    }

  private:
    QDialog *dialog_;
    QWidget *header_;
    QLabel *title_;
    QPushButton *close_;
    QPointer<QLayout> reservedLayout_;

    void reserveCaption() {
        auto layout = dialog_->layout();
        if (!layout || reservedLayout_ == layout)
            return;
        auto margins = layout->contentsMargins();
        margins.setTop(margins.top() + captionHeight);
        layout->setContentsMargins(margins);
        reservedLayout_ = layout;
    }
    void updateGeometry() {
        header_->setGeometry(0, 0, dialog_->width(), captionHeight);
        close_->setGeometry(dialog_->width() - 46, 0, 46, captionHeight);
        title_->setGeometry(18, 0, qMax(0, dialog_->width() - 82), captionHeight);
        const auto title = dialog_->windowTitle();
        title_->setText(title_->fontMetrics().elidedText(title, Qt::ElideRight, title_->width()));
        title_->setToolTip(title);
        header_->raise();
    }
    void configureNativeFrame() {
        auto handle = reinterpret_cast<HWND>(dialog_->winId());
        auto style = GetWindowLongPtrW(handle, GWL_STYLE);
        style &= ~WS_CAPTION;
        const bool fixed = dialog_->minimumSize() == dialog_->maximumSize() ||
                           (dialog_->layout() && dialog_->layout()->sizeConstraint() == QLayout::SetFixedSize);
        dialog_->setProperty("clientDialogResizable", !fixed);
        if (fixed)
            style &= ~WS_THICKFRAME;
        else
            style |= WS_THICKFRAME;
        SetWindowLongPtrW(handle, GWL_STYLE, style | WS_SYSMENU);
        MARGINS margins{1, 1, 1, 1};
        DwmExtendFrameIntoClientArea(handle, &margins);
        SetWindowPos(handle, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
};

class DialogFramePolicy final : public QObject, public QAbstractNativeEventFilter {
  public:
    explicit DialogFramePolicy(QApplication &application) : QObject(&application) {
        application.installEventFilter(this);
        application.installNativeEventFilter(this);
    }
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::Polish) {
            if (auto dialog = qobject_cast<QDialog *>(object)) {
                if (dialog->isWindow() && !dialog->property("clientDialogFrame").toBool())
                    new DialogFrame(dialog);
            }
        }
        return false;
    }
    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override {
        if (eventType != "windows_generic_MSG")
            return false;
        const auto msg = static_cast<MSG *>(message);
        if (msg->message != WM_NCCALCSIZE && msg->message != WM_GETMINMAXINFO &&
            msg->message != WM_NCHITTEST)
            return false;
        auto dialog = QWidget::find(reinterpret_cast<WId>(msg->hwnd));
        if (!dialog || !dialog->property("clientDialogFrame").toBool())
            return false;
        return ClientFrame::nativeEvent(dialog, message, result, captionHeight,
                                        QRect(dialog->width() - 46, 0, 46, captionHeight),
                                        dialog->property("clientDialogResizable").toBool());
    }
};
} // namespace

void ClientFrame::installDialogFrames(QApplication &application) {
    // Application-owned file pickers use the same Qt frame as other dialogs.
    application.setAttribute(Qt::AA_DontUseNativeDialogs);
    new DialogFramePolicy(application);
}
