#include "window.h"
#include "theme.h"
#include "provider-settings-dialog.h"
#include "onboarding-wizard.h"
#include "team-center-dialog.h"
#include "pack-registry.h"
#include "local-provider.h"
#include "support-report.h"
#include "project-budget.h"
#include "model-selection.h"
#include "documents.h"
#include "production-overview.h"
#include "production-task.h"
#include "direction-trial.h"
#include "video-submission.h"
#include "local-director-turn.h"
#include "workspace-permissions.h"
#include "harness-director-runtime.h"
#include "unified-agent.h"
#include <QDesktopServices>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <limits>
#include <windows.h>

namespace {
QString s(const Object &o, const char *key) { return o.value(key).toString(); }
QString directorSessionScope(const Store &store) {
    const auto owner = s(store.setting("canvas-session"), "account_id");
    return owner.isEmpty() ? QStringLiteral("local") : digest(Array{owner});
}
constexpr auto chatColumnWidth = 824;
constexpr auto chatInset = 20;
constexpr auto chatSurface = "#15171D";
constexpr auto userBubbleFill = "#20232C";
namespace ActivityColor {
constexpr auto text = "#E8E7E3";
constexpr auto secondary = "#A7AAB5";
constexpr auto muted = "#6a6b65";
constexpr auto running = "#2d597b";
constexpr auto success = "#39644e";
constexpr auto attention = "#F0B65A";
constexpr auto error = "#8b493b";
}

QString directorToolLabel(const QString &name) {
    static const QHash<QString, QString> labels{
        {"read_project", "读取项目资料"}, {"read_chat", "读取导演对话"}, {"read_document", "读取文档"},
        {"save_workspace_document", "保存工作成果"},
        {WorkspacePermissions::exportTool, "保存文档副本"},
        {"list_jobs", "查询制作进度"}, {"wait_for_jobs", "等待制作回执"}, {"read_canvas", "读取镜头画布"},
        {"read_direction_draft", "读取导演设计草稿"}, {"plan_direction", "细化导演设计"},
        {"stage_direction", "暂存导演设计"}, {"save_direction", "保存导演设计"}, {"commit_direction", "提交导演设计"},
        {"inspect_direction", "审查导演设计"}, {"update_project_settings", "更新项目规格"},
        {"select_script_source", "选择剧本原稿"}, {"import_director_plan", "导入制作方案"},
        {"define_asset", "更新资产设定"}, {"select_asset_version", "选用资产版本"},
        {"enqueue_asset_batch", "排产资产图"}, {"inspect_image", "检查图片素材"},
        {"compile_shot", "整理文字分镜"}, {"select_storyboard", "选用分镜版本"},
        {"set_storyboard_mode", "设置分镜模式"}, {"select_video_model", "确认制作模型"},
        {"save_video_prompt", "保存视频提示词"}, {"save_wan3_prompt", "保存视频提示词"},
        {"enqueue_generation", "排产媒体"}, {"enqueue_canvas_generation", "排产画布镜头"},
        {"enqueue_canvas_batch", "批量排产画布镜头"}, {"prepare_canvas_generation", "核对镜头生成条件"},
        {"propose_video_submission", "读取视频费用记录"}, {"resume_generation_job", "恢复原生成任务"},
        {"upsert_canvas_node", "更新画布节点"}, {"connect_canvas_nodes", "连接画布节点"},
        {"attach_canvas_media", "挂接画布素材"}, {"render_canvas_layout", "整理画布布局"},
        {"inspect_media", "检查视听素材"}, {"inspect_audio", "检查声音"}, {"sample_media", "抽检视频画面"},
        {"create_contact_sheet", "整理抽帧拼图"}, {"assemble_rough_cut", "剪辑审看版"},
        {"export_review", "导出审看版"}, {"model_response", "核对导演回复"},
        {"request_direction_trial_confirmation", "提出试片确认"}, {"authorize_direction_trial", "记录试片授权"}
    };
    return name.isEmpty() ? QString() : labels.value(name, "执行制作工具");
}

QIcon workspaceNavIcon(int stage) {
    QPixmap pixmap(32, 32);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#d3cfde"), 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (stage == 0) {
        QPainterPath message;
        message.moveTo(4, 11); message.lineTo(2, 13); message.lineTo(2, 4);
        message.quadTo(2, 3, 3, 3); message.lineTo(13, 3); message.quadTo(14, 3, 14, 4);
        message.lineTo(14, 10); message.quadTo(14, 11, 13, 11); message.closeSubpath();
        painter.drawPath(message);
    } else if (stage == 8) {
        painter.drawPolygon(QPolygonF{{8, 2}, {14, 6}, {8, 10}, {2, 6}});
        painter.drawPolyline(QPolygonF{{2, 9}, {8, 13}, {14, 9}});
    } else if (stage == 2) {
        painter.drawRoundedRect(QRectF(2, 3, 12, 10), 1.5, 1.5);
        painter.drawEllipse(QPointF(5.5, 6.3), 0.8, 0.8);
        painter.drawPolyline(QPolygonF{{3, 11}, {6, 8}, {8, 10}, {10.5, 7}, {13, 10}});
    } else if (stage == 5) {
        for (int y : {4, 8, 12}) {
            painter.drawPoint(QPointF(3, y));
            painter.drawLine(QPointF(6, y), QPointF(14, y));
        }
    } else if (stage == 6) {
        painter.drawPolyline(QPolygonF{{2, 8}, {2, 13}, {14, 13}, {14, 8}});
        painter.drawLine(QPointF(8, 2), QPointF(8, 10));
        painter.drawPolyline(QPolygonF{{5, 7}, {8, 10}, {11, 7}});
    } else if (stage == 7) {
        painter.drawRect(QRectF(2, 4, 12, 8));
        painter.drawLines(QVector<QLineF>{{6, 4, 6, 12}, {10, 4, 10, 12}, {2, 8, 14, 8}});
    } else if (stage == 1) {
        painter.drawEllipse(QPointF(8, 8), 5, 5);
        painter.drawLine(QPointF(11.6, 11.6), QPointF(14, 14));
        painter.drawLine(QPointF(8, 5.6), QPointF(8, 10.4));
    } else if (stage == 3) {
        painter.drawRoundedRect(QRectF(2, 4, 12, 8), 1.4, 1.4);
        painter.drawLine(QPointF(6, 4), QPointF(6, 12));
        painter.drawLine(QPointF(10, 4), QPointF(10, 12));
    } else if (stage == 4) {
        painter.drawLine(QPointF(2, 5), QPointF(14, 5));
        painter.drawLine(QPointF(2, 11), QPointF(14, 11));
        painter.drawRect(QRectF(3, 3.6, 4, 2.8));
        painter.drawRect(QRectF(7, 9.6, 5, 2.8));
    }
    painter.end();
    return QIcon(pixmap);
}

struct ActivityRow {
    QString label;
    QString text;
    QString glyph;
    int turn;
    QString detail;

    const char *color() const {
        if (glyph == "›_") return ActivityColor::running;
        if (glyph == "✓") return ActivityColor::success;
        if (glyph == "×") return ActivityColor::error;
        if (glyph == "!" || glyph == "○") return ActivityColor::attention;
        return ActivityColor::secondary;
    }
};

struct ActivityTrace {
    QList<ActivityRow> rows;
    QString summary;
    ActivityRow latestTool;
    int toolCount = 0;

    QString html() const {
        QString result = "<table width='100%' cellspacing='0' cellpadding='0' style='border:0'>";
        for (const auto &row : rows) {
            auto body = row.text.toHtmlEscaped().replace('\n', "<br>");
            if (!row.detail.isEmpty())
                body += QString("<br><span style='font-size:12px;color:%1'>%2</span>")
                            .arg(ActivityColor::secondary, row.detail.toHtmlEscaped());
            result += QString("<tr><td width='24' style='vertical-align:top;padding-top:3px;padding-bottom:5px;"
                              "color:%4;font-family:Segoe UI Symbol;'>%1</td>"
                              "<td width='84' style='vertical-align:top;padding-top:3px;color:%4;'>%2</td>"
                              "<td style='vertical-align:top;padding-top:3px;padding-bottom:5px;color:#E8E7E3;'>%3</td></tr>")
                          .arg(row.glyph.toHtmlEscaped(), row.label.toHtmlEscaped(), body, row.color());
        }
        return result + "</table>";
    }
};

QString activitySummary(const QString &text) {
    static const QRegularExpression token("(?i)(?:bearer\\s+\\S+|sk-[a-z0-9_-]{12,})");
    auto visible = Access::publicText(text).trimmed();
    return visible.replace(token, "[凭据已隐藏]");
}

ActivityTrace directorTrace(const Object &job, bool live = false) {
    ActivityTrace trace;
    constexpr auto unknownTurn = (std::numeric_limits<int>::max)();
    for (const auto &value : job["thinking_summaries"].toArray()) {
        const auto saved = value.toObject();
        const auto summary = activitySummary(s(saved, "text"));
        if (summary.isEmpty()) continue;
        trace.rows.append({"工作摘要", summary, "▤", saved.value("seq").toInt(unknownTurn)});
        trace.summary = summary;
    }
    const auto liveSummary = activitySummary(s(job, "live_thinking_summary"));
    if (live && !liveSummary.isEmpty() && liveSummary != trace.summary) {
        trace.rows.append({"工作摘要", liveSummary, "▤", job.value("protected_seq").toInt(unknownTurn)});
        trace.summary = liveSummary;
    }
    const auto actions = job["result"].toObject().value("actions").toArray(job["actions"].toArray());
    for (const auto &value : actions) {
        const auto action = value.toObject();
        const auto name = directorToolLabel(s(action, "tool"));
        if (name.isEmpty()) continue;
        const auto status = s(action, "status");
        ActivityRow row{"工具调用", name, "›_", action.value("activity_turn").toInt(unknownTurn)};
        if (action.value("code") == "VIDEO_PREPARATION_REQUIRED") { row.label = "制作预检"; row.glyph = "○"; }
        else if (status == "failed") { row.label = "工具失败"; row.glyph = "×"; }
        else if (status == "blocked") { row.label = "工具受阻"; row.glyph = "!"; }
        else if (status == "denied") { row.label = "已拒绝"; row.glyph = "○"; }
        else if (status == "deferred") { row.label = "随新消息调整"; row.glyph = "↪"; }
        else if (status == "executed") { row.label = "工具回执"; row.glyph = "✓"; }
        if (!s(action, "job_id").isEmpty() && status == "executed") row.text += " · 已登记任务";
        if (status == "failed" || status == "blocked") {
            const auto error = s(action, "error");
            row.detail = activitySummary(error.isEmpty() ? s(action["receipt"].toObject(), "error") : error).simplified().left(240);
        }
        trace.rows.append(row);
        trace.latestTool = row;
        ++trace.toolCount;
    }
    const auto running = directorToolLabel(s(job, "live_director_tool"));
    if (live && !running.isEmpty()) {
        trace.rows.append({"工具调用", running, "›_", unknownTurn});
        ++trace.toolCount;
    }
    const auto wait = activitySummary(s(job, "live_director_wait"));
    if (live && !wait.isEmpty())
        trace.rows.append({"等待回执", wait, "○", unknownTurn});
    std::stable_sort(trace.rows.begin(), trace.rows.end(),
                     [](const auto &a, const auto &b) { return a.turn < b.turn; });
    return trace;
}

QString activityPreview(QString text, qsizetype limit = 66) {
    text = text.simplified();
    if (text.size() <= limit) return text;
    if (text.at(limit - 1).isHighSurrogate()) --limit;
    return text.left(limit) + "…";
}

class DirectorChatView final : public QTextBrowser {
  public:
    QSize thumbnailSize(const QString &id) const { return thumbnailSizes_.value(id); }

    void loadThumbnail(const QString &id, const QString &path) {
        if (thumbnailRequested_.contains(id)) return;
        thumbnailRequested_.insert(id);
        static QThreadPool pool;
        pool.setMaxThreadCount(2);
        auto watcher = new QFutureWatcher<QImage>(this);
        connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, id] {
            const auto image = watcher->result();
            watcher->deleteLater();
            if (image.isNull()) return;
            document()->addResource(QTextDocument::ImageResource, QUrl("thumb:" + id), image);
            thumbnailSizes_.insert(id, image.size());
            if (thumbnailRefreshPending_) return;
            thumbnailRefreshPending_ = true;
            QTimer::singleShot(24, this, [this] {
                thumbnailRefreshPending_ = false;
                changed_();
            });
        });
        watcher->setFuture(QtConcurrent::run(&pool, [path] {
            QImageReader reader(path);
            const auto size = reader.size();
            if (size.isEmpty()) return QImage{};
            const auto scaled = size.scaled(560, 340, Qt::KeepAspectRatio).boundedTo(size);
            if (scaled.isEmpty()) return QImage{};
            reader.setScaledSize(scaled);
            return reader.read();
        }));
    }

    explicit DirectorChatView(std::function<void()> changed) : changed_(std::move(changed)) {
        summary_ = new QTextBrowser(viewport());
        summary_->setObjectName("thinkingSummaryBody");
        summary_->setAccessibleName("导演工作摘要与工具回执");
        summary_->setOpenLinks(false);
        summary_->setOpenExternalLinks(false);
        summary_->setFrameShape(QFrame::NoFrame);
        summary_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        summary_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        summary_->setFocusPolicy(Qt::ClickFocus);
        auto textFont = QApplication::font();
        textFont.setPixelSize(14);
        summary_->setFont(textFont);
        summary_->document()->setDefaultFont(textFont);
        summary_->document()->setUseDesignMetrics(true);
        summary_->setStyleSheet("QTextBrowser { color:#E8E7E3; background:#15171D; border:0;"
                                "border-left:1px solid #2A2E38; padding:4px 10px; }");
        summary_->hide();
        connect(this, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
            if (url.scheme() != "thinking") return;
            const auto id = url.path();
            if (!traces_.contains(id)) return;
            expanded_ = expanded_ == id ? QString() : id;
            summary_->hide();
            slotPosition_ = -1;
            setProperty("thinkingExpanded", !expanded_.isEmpty());
            setProperty("thinkingJobId", expanded_);
            rendered_.clear();
            setProperty("thinkingToggle", true);
            changed_();
            setProperty("thinkingToggle", false);
        });
        connect(document(), &QTextDocument::contentsChanged, this, [this] { scheduleSummaryLayout(); });
        connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { positionSummary(); });
        connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged,
                this, [this] { positionSummary(); });
    }

    void setActivityTraces(QMap<QString, ActivityTrace> traces) {
        traces_ = std::move(traces);
        if (!traces_.contains(expanded_)) {
            expanded_.clear();
            summary_->hide();
            setProperty("thinkingExpanded", false);
            setProperty("thinkingJobId", QString());
            rendered_.clear();
        } else if (const auto html = traces_.value(expanded_).html(); rendered_ != html) {
            const auto scroll = summary_->verticalScrollBar()->value();
            summary_->setHtml(html);
            rendered_ = html;
            summary_->verticalScrollBar()->setValue(scroll);
        }
    }

    QString thinkingHtml(const QString &id) const {
        const auto it = traces_.constFind(id);
        if (it == traces_.cend()) return {};
        const bool expanded = expanded_ == id;
        const auto link = QUrl("thinking:" + id).toString(QUrl::FullyEncoded).toHtmlEscaped();
        auto count = it->toolCount ? QString(" · %1 项工具记录").arg(it->toolCount) : QString();
        if (!expanded && !it->latestTool.text.isEmpty())
            count += QString(" · <span style='color:%1'>%2</span> %3")
                         .arg(it->latestTool.color(), it->latestTool.label, activityPreview(it->latestTool.text, 28).toHtmlEscaped());
        else if (!expanded && !it->summary.isEmpty())
            count += " · 工作摘要 · " + activityPreview(it->summary).toHtmlEscaped();
        const QString title = expanded ? "收起执行过程" : "执行过程";
        const QString chevron = expanded ? "trace-chevron:down" : "trace-chevron:right";
        auto html = QString("<p style='font-size:12px;margin-top:9px;margin-bottom:5px'>"
                            "<a style='color:#E8E7E3;font-weight:600;text-decoration:none' href='%1'>"
                            "<img src='%2' width='12' height='12' align='middle'>&nbsp; %3</a>"
                            "<span style='color:#A7AAB5'>%4</span></p>").arg(link, chevron, title, count);
        if (expanded) {
            const auto slot = QUrl("thinking-slot:" + id).toString(QUrl::FullyEncoded).toHtmlEscaped();
            html += "<p style='margin-top:0;margin-bottom:6px;line-height:100%'><img src='" + slot +
                "' width='1' height='160' align='top'></p>";
        }
        return html;
    }

    void bindLivePanel(QWidget *panel, QVBoxLayout *dock) {
        livePanel_ = panel;
        liveDock_ = dock;
        liveDock_->addWidget(panel);
    }

    QWidget *dockActivity(bool inlineActivity) {
        const auto target = inlineActivity ? viewport() : liveDock_->parentWidget();
        if (livePanel_->parentWidget() == target) return livePanel_;
        if (inlineActivity) livePanel_->setParent(target);
        else liveDock_->addWidget(livePanel_);
        return livePanel_;
    }

    QString liveHtml(const QString &jobId) const {
        if (jobId.isEmpty() || !livePanel_ || livePanel_->property("activityRun").toString() != jobId) return {};
        const int height = livePanel_->sizeHint().height() + 4;
        return QString("<p style='margin-top:8px;margin-bottom:8px;line-height:100%'><img src='activity-slot:%1'"
                       " width='1' height='%2' align='top'></p>").arg(jobId.toHtmlEscaped()).arg(height);
    }

    void refreshThinkingLayout() { scheduleSummaryLayout(); }

  protected:
    void paintEvent(QPaintEvent *event) override {
        QTextBrowser::paintEvent(event);
        QPainter painter(viewport());
        painter.setClipRect(event->rect());
        painter.setRenderHint(QPainter::Antialiasing);
        const QPoint offset(-horizontalScrollBar()->value(), -verticalScrollBar()->value());
        const auto layout = document()->documentLayout();
        for (const auto frame : document()->rootFrame()->childFrames()) {
            const auto table = qobject_cast<QTextTable *>(frame);
            if (!table || table->rows() != 1 || table->columns() != 2) continue;
            auto bubble = layout->frameBoundingRect(table).translated(offset);
            if (!bubble.intersects(event->rect())) continue;
            const auto cell = table->cellAt(0, 1);
            const auto format = cell.format().toTableCellFormat();
            if (format.background().color() != QColor(userBubbleFill)) continue;
            const auto line = layout->blockBoundingRect(cell.firstCursorPosition().block()).translated(offset);
            bubble.setLeft(line.left() - format.leftPadding());
            if (bubble.width() < 24 || bubble.height() < 24) continue;
            QPainterPath corners;
            corners.setFillRule(Qt::OddEvenFill);
            corners.addRect(bubble.adjusted(-1.5, -1.5, 1.5, 1.5));
            corners.addRoundedRect(bubble, 12, 12);
            painter.fillPath(corners, QColor(chatSurface));
        }
    }

    QVariant loadResource(int type, const QUrl &url) override {
        if (type == QTextDocument::ImageResource && url.scheme() == "trace-chevron") {
            QImage image(24, 24, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(QColor(ActivityColor::secondary), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            if (url.path() == "down") painter.drawPolyline(QPolygonF{{6, 10}, {12, 16}, {18, 10}});
            else painter.drawPolyline(QPolygonF{{9, 6}, {15, 12}, {9, 18}});
            painter.end();
            return image;
        }
        if (type == QTextDocument::ImageResource && (url.scheme() == "thinking-slot" || url.scheme() == "activity-slot")) {
            QImage spacer(1, 1, QImage::Format_ARGB32_Premultiplied);
            spacer.fill(Qt::transparent);
            return spacer;
        }
        return QTextBrowser::loadResource(type, url);
    }
    void resizeEvent(QResizeEvent *event) override {
        QTextBrowser::resizeEvent(event);
        positionSummary();
    }

  private:
    void scheduleSummaryLayout() {
        if (layoutPending_) return;
        layoutPending_ = true;
        QTimer::singleShot(0, this, [this] {
            layoutPending_ = false;
            slotPosition_ = -1;
            livePosition_ = -1;
            const auto liveRun = livePanel_ ? livePanel_->property("activityRun").toString() : QString();
            for (auto block = document()->begin(); block.isValid(); block = block.next()) {
                for (auto fragment = block.begin(); !fragment.atEnd(); ++fragment) {
                    const auto value = fragment.fragment();
                    if (!value.charFormat().isImageFormat()) continue;
                    const auto format = value.charFormat().toImageFormat();
                    const QUrl url(format.name());
                    if (url.scheme() == "thinking-slot" && url.path() == expanded_) slotPosition_ = value.position();
                    if (url.scheme() == "activity-slot" && url.path() == liveRun) {
                        livePosition_ = value.position();
                        liveHeight_ = qRound(format.height());
                    }
                }
                if ((expanded_.isEmpty() || slotPosition_ >= 0) && (liveRun.isEmpty() || livePosition_ >= 0)) break;
            }
            positionSummary();
        });
    }
    void positionSummary() {
        const auto place = [&](QWidget *panel, int position, int height, int indent) {
            if (!panel) return;
            if (position < 0 || position >= document()->characterCount()) { panel->hide(); return; }
            const auto block = document()->findBlock(position);
            const auto bounds = document()->documentLayout()->blockBoundingRect(block);
            const int top = qRound(bounds.top()) - verticalScrollBar()->value();
            const QRect area(indent, top, qMax(0, viewport()->width() - indent - 12), height);
            panel->setGeometry(area);
            panel->setVisible(area.intersects(viewport()->rect()));
        };
        place(summary_, expanded_.isEmpty() ? -1 : slotPosition_, 160, chatInset + 8);
        const bool active = livePanel_ && !livePanel_->property("activityRun").toString().isEmpty();
        if (livePanel_ && livePanel_->parentWidget() == viewport())
            place(livePanel_, active ? livePosition_ : -1, liveHeight_, chatInset);
    }

    std::function<void()> changed_;
    QTextBrowser *summary_ = nullptr;
    QMap<QString, ActivityTrace> traces_;
    QString rendered_;
    QString expanded_;
    int slotPosition_ = -1;
    QWidget *livePanel_ = nullptr;
    QVBoxLayout *liveDock_ = nullptr;
    int livePosition_ = -1, liveHeight_ = 0;
    bool layoutPending_ = false;
    QSet<QString> thumbnailRequested_;
    QHash<QString, QSize> thumbnailSizes_;
    bool thumbnailRefreshPending_ = false;
};
class DirectorActivity final : public QLabel {
  public:
    explicit DirectorActivity(QWidget *parent = nullptr) : QLabel(parent) {
        setObjectName("directorActivity");
        setAccessibleName("导演处理状态");
        setStyleSheet("QLabel {font-size:13px;font-weight:600;}");
        setMinimumHeight(28);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        timer_.setParent(this);
        timer_.setObjectName("directorActivityTimer");
        timer_.setInterval(16);
        timer_.setTimerType(Qt::PreciseTimer);
        connect(&timer_, &QTimer::timeout, this, [this] {
            const auto display = fontMetrics().elidedText(text(), Qt::ElideRight, qMax(0, width() - 30));
            update(QRect(fontMetrics().horizontalAdvance(display) + 4, 0, 24, height()));
        });
        clock_.start();
        hide();
    }
    void setActivity(const QString &text) {
        if (this->text() != text) setText(text);
        setToolTip(text);
        setProperty("busy", !text.isEmpty());
        setVisible(!text.isEmpty());
        updateAnimation();
    }
    QSize sizeHint() const override { return {qMin(560, fontMetrics().horizontalAdvance(text()) + 30), 28}; }
    QSize minimumSizeHint() const override { return {0, 28}; }

  protected:
    void showEvent(QShowEvent *event) override { QLabel::showEvent(event); updateAnimation(); }
    void hideEvent(QHideEvent *event) override {
        timer_.stop();
        setProperty("animationActive", false);
        QLabel::hideEvent(event);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QColor(ActivityColor::text));
        const auto display = fontMetrics().elidedText(text(), Qt::ElideRight, qMax(0, width() - 30));
        painter.drawText(rect().adjusted(0, 0, -30, 0), Qt::AlignLeft | Qt::AlignVCenter, display);
        const double start = fontMetrics().horizontalAdvance(display) + 8.;
        const double time = clock_.elapsed() / 1000.;
        constexpr double fullCircle = 6.283185307179586;
        constexpr double duration = 1.6;
        painter.setPen(Qt::NoPen);
        for (int index = 0; index < 3; ++index) {
            const double phase = (time - index * .16) * fullCircle / duration;
            const double opacity = timer_.isActive() ? .25 + .5 * (.5 + .5 * std::sin(phase)) : .55;
            auto color = QColor(ActivityColor::muted);
            color.setAlphaF(opacity);
            painter.setBrush(color);
            painter.drawEllipse(QPointF(start + index * 6., height() / 2.), 1.6, 1.6);
        }
    }

  private:
    void updateAnimation() {
        BOOL enabled = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
        const bool animate = enabled && isVisible() && !text().isEmpty();
        if (animate && !timer_.isActive()) timer_.start();
        if (!animate) timer_.stop();
        setProperty("animationActive", timer_.isActive());
        update();
    }
    QTimer timer_;
    QElapsedTimer clock_;
};
class DirectorActivityPanel final : public QWidget {
  public:
    explicit DirectorActivityPanel(std::function<void()> resized) {
        setObjectName("directorActivityPanel");
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 2, 0, 5);
        layout->setSpacing(2);
        auto header = new QHBoxLayout;
        header->setSpacing(8);
        activity_ = new DirectorActivity(this);
        toggle_ = new QToolButton(this);
        toggle_->setObjectName("directorActivityToggle");
        toggle_->setAccessibleName("展开或收起导演执行过程");
        toggle_->setText("展开过程");
        toggle_->setCheckable(true);
        toggle_->setCursor(Qt::PointingHandCursor);
        toggle_->setAutoRaise(true);
        toggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        toggle_->setArrowType(Qt::RightArrow);
        toggle_->setMinimumHeight(28);
        toggle_->setStyleSheet("QToolButton {color:#A7AAB5;border:1px solid transparent;padding:2px 7px;font-size:12px;}"
                             "QToolButton:hover {background:#20232C;border-radius:4px;}"
                             "QToolButton:focus {border-color:#999a94;border-radius:4px;}");
        header->addWidget(activity_, 1);
        header->addWidget(toggle_, 0, Qt::AlignVCenter);
        layout->addLayout(header);
        preview_ = new QLabel(this);
        preview_->setObjectName("directorActivityPreview");
        preview_->setTextFormat(Qt::RichText);
        preview_->setWordWrap(true);
        preview_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        preview_->setStyleSheet("QLabel {font-size:12px;color:#A7AAB5;}");
        layout->addWidget(preview_);
        summary_ = new QTextBrowser(this);
        summary_->setObjectName("directorActivitySummary");
        summary_->setAccessibleName("本轮导演工作摘要与工具回执");
        summary_->setOpenLinks(false);
        summary_->setOpenExternalLinks(false);
        summary_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        summary_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        summary_->setFixedHeight(118);
        summary_->setStyleSheet("QTextBrowser {color:#E8E7E3;background:transparent;border:0;"
                               "border-left:1px solid #2A2E38;padding:3px 10px;font-size:13px;}");
        layout->addWidget(summary_);
        connect(toggle_, &QToolButton::toggled, this, [this, resized = std::move(resized)](bool open) {
            toggle_->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
            summary_->setVisible(open);
            preview_->setVisible(!open && !preview_->text().isEmpty());
            QTimer::singleShot(0, this, resized);
        });
        summary_->hide();
        hide();
    }
    void showActivity(const QString &label, const ActivityTrace &trace, const QString &run) {
        if (run_ != run && !run_.isEmpty() && !run.isEmpty()) toggle_->setChecked(false);
        run_ = run;
        setProperty("activityRun", run);
        if (run.isEmpty()) setVisible(!label.isEmpty());
        activity_->setActivity(label);
        toggle_->setVisible(!run.isEmpty());
        if (run.isEmpty()) toggle_->setChecked(false);
        const auto disclosure = trace.rows.isEmpty() ? QString("执行过程") : QString("执行过程 · %1 项").arg(trace.rows.size());
        if (toggle_->text() != disclosure) toggle_->setText(disclosure);
        QStringList previewLines;
        if (!trace.summary.isEmpty())
            previewLines.append(QString("<span style='color:%1'>工作摘要</span>&nbsp;&nbsp;%2")
                                    .arg(ActivityColor::secondary, activityPreview(trace.summary, 54).toHtmlEscaped()));
        if (!trace.latestTool.text.isEmpty())
            previewLines.append(QString("<span style='color:%1'>%2</span>&nbsp;&nbsp;%3")
                                    .arg(trace.latestTool.color(), trace.latestTool.label, trace.latestTool.text.toHtmlEscaped()));
        const auto preview = previewLines.join("<br>");
        if (preview_->text() != preview) preview_->setText(preview);
        preview_->setVisible(!preview.isEmpty() && !toggle_->isChecked());
        const auto text = trace.rows.isEmpty() ? QString("<p style='color:#A7AAB5'>等待本轮工作摘要或工具回执…</p>") : trace.html();
        if (rendered_ == text) return;
        auto scroll = summary_->verticalScrollBar();
        const int position = scroll->value();
        const bool following = position >= scroll->maximum() - 2;
        summary_->setHtml(text);
        rendered_ = text;
        scroll->setValue(following ? scroll->maximum() : position);
    }
  private:
    DirectorActivity *activity_;
    QToolButton *toggle_;
    QLabel *preview_;
    QTextBrowser *summary_;
    QString run_, rendered_;
};
QString directorActivity(const Object &job) {
    if (job.isEmpty()) return {};
    if (job["status"] == "queued") return "导演正在准备";
    if (job["receipt_check"].toObject()["status"] == "checking") return "正在核对原导演回执";
    const auto events = job["events"].toArray();
    const auto last = events.isEmpty() ? Object{} : events.last().toObject();
    const auto event = last["message"].toString();
    const auto wait = activitySummary(s(job, "live_director_wait"));
    if (!wait.isEmpty()) {
        const auto seconds = qMax(0, int(nowSeconds() - last["time"].toDouble(nowSeconds())));
        if (seconds >= 60)
            return wait + QString(" · 已等待 %1 分 %2 秒").arg(seconds / 60).arg(seconds % 60);
        return wait;
    }
    const auto tool = directorToolLabel(s(job, "live_director_tool"));
    if (!tool.isEmpty()) return "正在执行 · " + tool;
    if (event.isEmpty()) return "导演正在思考";
    if (event.startsWith("执行工具")) return "导演正在工作";
    if (event.startsWith("导演正在处理")) return "导演正在思考" + event.mid(QString("导演正在处理").size());
    return activitySummary(event);
}
void showDirectorActivity(QTextBrowser *messages, const QString &text, const Object &job = {}) {
    if (!messages) return;
    const auto run = s(job, "id");
    auto view = static_cast<DirectorChatView *>(messages);
    auto activity = static_cast<DirectorActivityPanel *>(view->dockActivity(!run.isEmpty()));
    activity->showActivity(text, directorTrace(job, true), run);
}
QStringList droppedFiles(const QMimeData *source) {
    QStringList files;
    for (const auto &url : source->urls())
        if (url.isLocalFile() && !files.contains(url.toLocalFile()))
            files.append(url.toLocalFile());
    return files;
}
Object findRecord(const Array &items, const QString &id) {
    for (const auto &v : items)
        if (s(v.toObject(), "id") == id)
            return v.toObject();
    return {};
}
QString escaped(const QString &text) { return Access::publicText(text).toHtmlEscaped(); }
QString markdown(const QString &text) {
    QTextDocument doc;
    auto font = QApplication::font();
    font.setPixelSize(15);
    doc.setDefaultFont(font);
    doc.setUseDesignMetrics(true);
    doc.setMarkdown(text);
    auto html = doc.toHtml();
    auto begin = html.indexOf('>', html.indexOf("<body")) + 1;
    return html.mid(begin, html.lastIndexOf("</body>") - begin);
}
QLabel *label(const QString &text, const QString &name = {}) {
    auto l = new QLabel(text);
    l->setObjectName(name);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}
QString stageIconName(int stage) {
    switch (stage) {
    case 0: return "chat";
    case 8: return "overview";
    case 5: return "queue";
    case 2: return "assets";
    case 6: return "delivery";
    case 1: return "design";
    case 3: return "storyboard";
    case 7: return "canvas";
    default: return "edit";
    }
}

QString displayStatus(const QString &state) {
    return QMap<QString, QString>{{"queued", "等待执行"}, {"running", "执行中"},     {"succeeded", "完成"},
                                  {"failed", "失败"},     {"unknown", "结果待核对"}, {"cancelled", "已停止"},
                                  {"passed", "通过"},     {"unverified", "待核验"}}
        .value(state, state);
}
QString displayJobKind(const QString &kind) {
    return QMap<QString, QString>{{"agent", "导演对话"},
                                  {"generation", "媒体生成"},
                                  {"export", "成片导出"},
                                  {"inspect", "媒体检查"},
                                  {"import-media", "素材导入"}}
        .value(kind, "制作任务");
}
QString exportFile(const Store &store, const Object &job, const QString &field) {
    if (job["kind"] != "export" || job["status"] != "succeeded") return {};
    const auto result = job.value("result").toObject();
    const auto directory = s(result, "directory"), name = result[field].toString();
    static const QRegularExpression directoryPattern("^delivery-[a-f0-9]+$");
    if (!directoryPattern.match(directory).hasMatch()) return {};
    if (!(field == "package" ? name == "delivery.zip" :
          (field == "video" && (name == "review.mp4" || name == "final.mp4")))) return {};
    const QFileInfo info(store.root() + "/exports/" + directory + "/" + name);
    return info.isFile() && info.size() > 0 ? info.absoluteFilePath() : QString();
}
const QStringList stages = {"导演对话", "导演设计", "资产管理", "分镜板", "剪辑与声音", "制作队列", "交付", "镜头画布", "制作总览"};
double duration(const Object &p) {
    double result = 0;
    for (const auto &v : p["timeline"].toArray()) {
        auto c = v.toObject();
        result = qMax(result, c["start"].toDouble() + c["out"].toDouble() - c["in"].toDouble());
    }
    return result;
}
} // namespace

Composer::Composer(QWidget *parent) : QPlainTextEdit(parent) {
    setObjectName("composerInput");
    idlePlaceholder_ = "告诉我你想完成什么，或拖入文件…";
    setPlaceholderText(idlePlaceholder_);
    setFixedHeight(64);
    setTabChangesFocus(true);
    setAcceptDrops(true);
    connect(this, &QPlainTextEdit::textChanged, this, [this] {
        const auto layout = textCursor().block().layout();
        if (!layout || layout->preeditAreaText().isEmpty())
            setPlaceholderText(idlePlaceholder_);
    });
}
void Composer::keyPressEvent(QKeyEvent *e) {
    const bool enter = e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter;
    const auto layout = textCursor().block().layout();
    if (enter && layout && !layout->preeditAreaText().isEmpty()) {
        e->accept();
        return;
    }
    if (enter && !(e->modifiers() & Qt::ShiftModifier)) {
        emit sendRequested();
        e->accept();
    } else
        QPlainTextEdit::keyPressEvent(e);
}
void Composer::inputMethodEvent(QInputMethodEvent *event) {
    setPlaceholderText(event->preeditString().isEmpty() ? idlePlaceholder_ : QString());
    QPlainTextEdit::inputMethodEvent(event);
    viewport()->update();
}
void Composer::dragEnterEvent(QDragEnterEvent *event) {
    if (!droppedFiles(event->mimeData()).isEmpty())
        event->acceptProposedAction();
    else
        QPlainTextEdit::dragEnterEvent(event);
}
void Composer::dragMoveEvent(QDragMoveEvent *event) {
    if (!droppedFiles(event->mimeData()).isEmpty())
        event->acceptProposedAction();
    else
        QPlainTextEdit::dragMoveEvent(event);
}
void Composer::dropEvent(QDropEvent *event) {
    const auto files = droppedFiles(event->mimeData());
    if (files.isEmpty()) {
        QPlainTextEdit::dropEvent(event);
        return;
    }
    emit filesAttached(files);
    event->acceptProposedAction();
}
bool Composer::canInsertFromMimeData(const QMimeData *source) const {
    return !droppedFiles(source).isEmpty() || QPlainTextEdit::canInsertFromMimeData(source);
}
void Composer::insertFromMimeData(const QMimeData *source) {
    const auto files = droppedFiles(source);
    if (files.isEmpty())
        QPlainTextEdit::insertFromMimeData(source);
    else
        emit filesAttached(files);
}

ComposerActionButton::ComposerActionButton(QWidget *parent) : QPushButton(parent) {
    setObjectName("composerAction");
    setAccessibleName("发送消息");
    setToolTip(accessibleName());
    setCursor(Qt::PointingHandCursor);
    setFixedSize(34, 34);
    setStyleSheet("border:0;background:transparent;padding:0;");
}
void ComposerActionButton::setStopping(bool stopping) {
    if (stopping_ == stopping)
        return;
    stopping_ = stopping;
    setAccessibleName(stopping ? "停止导演任务" : "发送消息");
    setToolTip(accessibleName());
    update();
}
void ComposerActionButton::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto background = !isEnabled() ? QColor("#a3a39e")
                            : isDown() ? QColor("#191a18")
                            : underMouse() ? QColor("#41423e") : QColor("#E8E7E3");
    const QColor foreground("#faf9f2");
    painter.setPen(Qt::NoPen);
    painter.setBrush(background);
    const QPointF center(width() / 2.0, height() / 2.0);
    const auto radius = qMin(width(), height()) / 2.0;
    painter.drawEllipse(center, radius, radius);
    if (stopping_) {
        const auto scale = devicePixelRatioF();
        const int side = qRound(12 * scale);
        const QPointF origin(std::round(center.x() * scale - side / 2.0) / scale,
                             std::round(center.y() * scale - side / 2.0) / scale);
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.fillRect(QRectF(origin, QSizeF(side / scale, side / scale)), foreground);
        return;
    }
    painter.setPen(QPen(foreground, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    QPainterPath arrow;
    arrow.moveTo(center.x(), center.y() + 6);
    arrow.lineTo(center.x(), center.y() - 6);
    arrow.moveTo(center.x() - 5, center.y() - 1);
    arrow.lineTo(center.x(), center.y() - 6);
    arrow.lineTo(center.x() + 5, center.y() - 1);
    painter.drawPath(arrow);
}

Timeline::Timeline(QWidget *parent) : QWidget(parent) {
    setMinimumHeight(324);
    setMouseTracking(true);
}
void Timeline::setProject(const Object &p) {
    project_ = p;
    setMinimumWidth(qMax(780, int(duration(p) * scale_ + 160)));
    update();
}
void Timeline::setClock(double t) {
    int oldX = qRound(84 + clock_ * scale_);
    clock_ = t;
    int newX = qRound(84 + clock_ * scale_);
    update(QRect(qMin(oldX, newX) - 6, 0, qAbs(newX - oldX) + 13, height()));
}
void Timeline::setScale(double scale) {
    scale_ = scale;
    setProject(project_);
}
void Timeline::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor("#121419"));
    auto font = QApplication::font();
    font.setPixelSize(11);
    p.setFont(font);
    const QStringList tracks = {"video", "dialogue", "music", "effects", "subtitle"},
                      names = {"画面", "对白", "音乐", "音效", "字幕"};
    for (int i = 0; i <= 5; ++i) {
        int y = 34 + i * 56;
        p.setPen(QColor("#262A34"));
        p.drawLine(0, y, width(), y);
        if (i < 5) {
            p.fillRect(QRectF(0, y, 76, 56), QColor("#171A21"));
            p.setPen(QColor("#A7AAB5"));
            p.drawText(QRectF(12, y, 62, 56), Qt::AlignVCenter, names[i]);
        }
    }
    for (int sec = 0; sec * scale_ < width(); sec += 5) {
        p.setPen(QColor("#8F93A0"));
        p.drawText(QPointF(84 + sec * scale_, 23), QString::number(sec) + "s");
        p.setPen(QColor("#22262F"));
        p.drawLine(QPointF(84 + sec * scale_, 34), QPointF(84 + sec * scale_, 314));
    }
    rects_.clear();
    for (const auto &v : project_["timeline"].toArray()) {
        auto c = v.toObject();
        int row = tracks.indexOf(s(c, "track"));
        if (row < 0)
            continue;
        auto r = QRectF(84 + c["start"].toDouble() * scale_, 42 + row * 56,
                        qMax(32., (c["out"].toDouble() - c["in"].toDouble()) * scale_), 40);
        rects_[s(c, "id")] = r;
        QColor fill = QList<QColor>{QColor("#2A2F3C"), QColor("#3A2F4A"), QColor("#24313B"),
                                    QColor("#3A2E2A"), QColor("#2E2A3C")}[row];
        p.setBrush(fill);
        p.setPen(QPen(s(c, "id") == selected_ ? QColor("#8C6BFF") : QColor("#3A404E"),
                      s(c, "id") == selected_ ? 2 : 1));
        p.drawRoundedRect(r, 3, 3);
        p.setPen(QColor("#E8E7E3"));
        p.drawText(r.adjusted(9, 2, -6, -16), Qt::AlignVCenter,
                   QFontMetrics(p.font()).elidedText(c["title"].toString(c["text"].toString()),
                                                     Qt::ElideRight, int(r.width() - 15)));
        p.setPen(QColor("#A7AAB5"));
        p.drawText(r.adjusted(9, 18, -6, 0), Qt::AlignVCenter,
                   QString::number(c["in"].toDouble(), 'f', 2) + " → " +
                       QString::number(c["out"].toDouble(), 'f', 2));
    }
    double x = 84 + clock_ * scale_;
    p.setPen(QPen(QColor("#F0B65A"), 1.5));
    p.drawLine(QPointF(x, 8), QPointF(x, 314));
    p.setBrush(QColor("#F0B65A"));
    p.drawPolygon(QPolygonF{{x - 4, 5}, {x + 4, 5}, {x, 11}});
}
void Timeline::mousePressEvent(QMouseEvent *e) {
    for (auto it = rects_.begin(); it != rects_.end(); ++it)
        if (it.value().contains(e->position())) {
            selected_ = it.key();
            dragging_ = selected_;
            dragStart_ = e->position().x();
            auto c = findRecord(project_["timeline"].toArray(), selected_);
            originalStart_ = c["start"].toDouble();
            emit selected(selected_, originalStart_);
            update();
            return;
        }
    emit seek(qMax(0., (e->position().x() - 84) / scale_));
}
void Timeline::mouseMoveEvent(QMouseEvent *e) {
    if (!dragging_.isEmpty()) {
        auto r = rects_.value(dragging_);
        r.moveLeft(84 + qMax(0., originalStart_ + (e->position().x() - dragStart_) / scale_) * scale_);
        setCursor(Qt::ClosedHandCursor);
    } else
        setCursor(Qt::ArrowCursor);
}
void Timeline::mouseReleaseEvent(QMouseEvent *e) {
    if (!dragging_.isEmpty()) {
        auto id = dragging_;
        dragging_.clear();
        if (std::abs(e->position().x() - dragStart_) > 5) {
            double fps = project_["spec"].toObject()["fps"].toDouble(24);
            emit moved(
                id,
                qMax(0., qRound64((originalStart_ + (e->position().x() - dragStart_) / scale_) * fps) / fps));
        }
    }
}

Window::Window(QString data, QString app, QString skill)
    : store_(data), engine_(data, app, skill, this), rules_(skill), dataRoot_(std::move(data)),
      appRoot_(std::move(app)), skillRoot_(std::move(skill)) {
    setWindowTitle("FBW-X 导演台 · " + QCoreApplication::applicationVersion() + QString(Access::developmentBuild()?" · 开发版":""));
    cloud_=new CloudSession(store_,this);
    connect(cloud_, &CloudSession::transportEvent, this, [this](const QString &path, const QString &event, int status) {
        SupportReport::recordNetwork(supportNetworkEvents_, path, event, status);
    });
    connect(cloud_, &CloudSession::identityChanged, this, [this] { supportNetworkEvents_ = {}; });
    supportReportRetry_.setSingleShot(true);
    connect(&supportReportRetry_, &QTimer::timeout, this, &Window::sendPendingSupportReports);
    connect(cloud_, &CloudSession::identityChanged, &supportReportRetry_, [this] { supportReportRetry_.start(0); });
    supportReportRetry_.start(0);
    updater_ = new DesktopUpdater(this);
    resize(1440, 940);
    setMinimumSize(1024, 700);
    setStyleSheet(Theme::styleSheet() + QStringLiteral(R"(
        QPushButton#workspaceCreateProject { background:#181C27; border:1px solid #2A3042; color:#F2F1EC; text-align:left; }
        QPushButton#welcomeCompose { background:qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #9B80FF,stop:1 #6E4EF2); border:1px solid #9A80FF; color:#FFFFFF; font-weight:600; }
        QPushButton#welcomeCompose:hover { background:qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #AC94FF,stop:1 #7D60F8); }
        QPushButton#runChip[active="true"] { color:#DFD5FF; border-color:#7D60F8; background:rgba(139,109,255,0.18); }
        QPushButton#projectFinderEntry { background:#13161F; border:1px solid #242938; border-radius:9px; color:#8A8FA3; text-align:left; padding:5px 12px; }
        QPushButton#projectFinderEntry:hover { background:#181C28; border-color:#384056; color:#E8E7E2; }
        QLineEdit#projectFinderQuery { background:#141720; border:1px solid #8B6DFF; border-radius:9px;
            padding:8px 12px; font-size:13px; }
        QTreeWidget#projectFinderResults { background:#12151E; border:1px solid #222736; border-radius:10px; }
        QFrame#panel[focusedQueueTask="true"] { border:1px solid #8B6DFF; }
        QTextBrowser#directorChat, QTextBrowser { background:transparent; border:0; }
    )"));
    root_ = new QStackedWidget;
    setCentralWidget(root_);
    archive_ = new Archive(store_);
    root_->addWidget(archive_);
    buildWorkspace();
    auto providerEntry = archive_->makeButton("模型线路", archive_->tools_, [this] { ProviderSettingsDialog dialog(store_, this); dialog.exec(); });
    providerEntry->setObjectName("providerSettingsEntry");
    archive_->tools_->layout()->addWidget(providerEntry);
    auto onboardingEntry = archive_->makeButton("快速向导", archive_->tools_, [this] { openOnboardingWizard(); });
    onboardingEntry->setObjectName("onboardingWizardEntry");
    archive_->tools_->layout()->addWidget(onboardingEntry);
    auto moreEntry = archive_->makeButton("更多 ▾", archive_->tools_, [this] {
        QMenu menu(this);
        auto *upd = menu.addAction("检查更新");
        auto *rep = menu.addAction("问题报告");
        auto *chosen = menu.exec(QCursor::pos());
        if (chosen == upd) showUpdates();
        else if (chosen == rep) showSupportReport();
    });
    moreEntry->setObjectName("archiveMoreEntry");
    archive_->tools_->layout()->addWidget(moreEntry);
    connect(updater_, &DesktopUpdater::updateAvailable, this, [this](const QString &version) {
        statusBar()->showMessage("发现新版本 " + version + "，可打开检查更新查看。", 12000);
    });
    connect(updater_, &DesktopUpdater::automaticChecksChanged, this, [this](bool enabled) {
        store_.setSetting("desktop-updates", {{"automatic", enabled}});
    });
    updateAfterWork_.setInterval(1500);
    connect(&updateAfterWork_, &QTimer::timeout, this, &Window::scheduleUpdateRestart);
    connect(updater_, &DesktopUpdater::restartRequested, this, &Window::scheduleUpdateRestart);
    connect(updater_, &DesktopUpdater::deferredRestartCancelled, this, [this] {
        updateAfterWork_.stop();
        updater_->setWaitingForWork(false);
    });
    connect(cloud_, &CloudSession::identityChanged,this,[this]{
        const auto epoch = store_.setting("canvas-session")["identity_epoch"].toString();
        if (!agentAccountEpoch_.isEmpty() && (agentAccountEpoch_ != epoch || !cloud_->signedIn())) {
            agentWorkbench_->reset();
            agentAccountEpoch_.clear();
            if (root_->currentWidget() == agentWorkbench_) startStartup();
        }
        for(auto control:findChildren<QPushButton *>("developerTools"))control->setVisible(Access::developerTools());
        refreshVideoModelControls();
        const auto identity = digest(Object{{"account", cloud_->account()},
            {"epoch", store_.setting("canvas-session")["identity_epoch"]}});
        if (identity != directorConfigIdentity_) {
            directorConfigIdentity_ = identity;
            directorConfig_ = {};
            confirmedDirectorLabel_.clear();
            connection_->setText("导演未连接");
            archive_->setConnection(connection_->text());
            if (Engine::managedDirector(store_)) {
                modelPicker_->setItemText(0, "导演未连接");
                modelPicker_->setToolTip("尚未确认导演模型");
                if (cloud_->signedIn()) refreshDirectorConfig();
            }
        }
    });
    connect(archive_, &Archive::openProject, this, [this](const QString &id) {
        guard([&] {
            loadProject(id);
            root_->setCurrentWidget(workspace_);
            showStage(0);
        });
    });
    connect(archive_, &Archive::newProject, this, &Window::newProject);
    connect(archive_, &Archive::settings, this, &Window::settings);
    connect(archive_, &Archive::projectChosen, this, [this](const QString &id) {
        guard([&] {
            if (leaveEdits())
                loadProject(id);
        });
    });
    connect(archive_, &Archive::stageRequested, this, [this](int stage) {
        guard([&] {
            if (project_.isEmpty()) {
                newProject();
                return;
            }
            root_->setCurrentWidget(workspace_);
            showStage(stage);
        });
    });
    connect(archive_, &Archive::importScript, this, [this] {
        guard([&] {
            auto file = QFileDialog::getOpenFileName(this, "导入项目剧本", {}, "剧本 (*.txt *.md)");
            if (file.isEmpty())
                return;
            auto bytes = readBytes(file);
            if (bytes.size() > 300000)
                throw Failure("原稿需小于 300 KB");
            if (project_.isEmpty()) {
                auto project = store_.create(QFileInfo(file).completeBaseName(), QString::fromUtf8(bytes));
                loadProject(s(project, "id"));
            } else
                savePatch({{"source", QString::fromUtf8(bytes)}}, "导入剧本原文");
            archive_->setProjects(store_.projects(), project_);
        });
    });
    connect(&engine_, &Engine::changed, this, [this](const QString &pid) {
        if (pid == s(project_, "id")) {
            if (root_->currentWidget() == workspace_)
                refresh();
            else
                archive_->setProjects(store_.projects(), store_.get(pid));
        }
    });
    connect(&engine_, &Engine::connectionResult, this,
            [this](const QString &kind, bool success, const QString &message, const QStringList &models) {
                if (kind == "deepseek" && Engine::managedDirector(store_)) {
                    refreshDirectorConfig();
                    return;
                }
                connection_->setText((success ? "● " : "○ ") + kind + " · " + message);
                archive_->setConnection(connection_->text());
                if (kind == "deepseek" && success && !Engine::managedDirector(store_)) {
                    auto current = modelPicker_->currentText();
                    modelPicker_->clear();
                    modelPicker_->addItems(models);
                    if (models.contains(current))
                        modelPicker_->setCurrentText(current);
                }
                statusBar()->showMessage(message, 12000);
            });
    refreshTimer_.setInterval(800);
    connect(&refreshTimer_, &QTimer::timeout, this, [this] {
        cloud_->synchronizeIdentity();
        reconcileProductionConfirmations();
        if (root_->currentWidget() == workspace_ && !project_.isEmpty())
            guard([&] { refresh(); });
    });
    refreshTimer_.start();
    auto mediaChanges = new QFileSystemWatcher(this);
    mediaChanges->addPath(store_.root() + "/media");
    connect(mediaChanges, &QFileSystemWatcher::directoryChanged, this, [this] {
        if (stage_ != 0 || root_->currentWidget() != workspace_ || !messages_) return;
        chatSignature_.clear();
        guard([this] { renderChat(); });
    });
    refreshProjects();
    draftTimer_.setSingleShot(true);
    draftTimer_.setInterval(650);
    connect(&draftTimer_, &QTimer::timeout, this, [this] {
        try { saveComposerDraft(); }
        catch (const Failure &) { statusBar()->showMessage("草稿暂未写入磁盘，输入内容仍在窗口中", 7000); }
    });
    connect(composer_, &QPlainTextEdit::textChanged, this, [this] { draftTimer_.start(); });
    draftScope_ = directorSessionScope(store_);
    const auto updateDrafts = store_.setting("desktop-update-drafts")["projects"].toObject();
    for (auto it = updateDrafts.begin(); it != updateDrafts.end(); ++it) {
        const auto draft = it.value().toObject();
        const auto key = "director-draft/" + draftScope_ + "/" + it.key();
        if (store_.setting(key).isEmpty() && (!s(draft, "text").isEmpty() || !draft["attachments"].toArray().isEmpty()))
            store_.setSetting(key, draft);
    }
    restoreProjectSelection();
    if (!updateDrafts.isEmpty()) store_.setSetting("desktop-update-drafts", {});
    archive_->setProjects(store_.projects(), project_);
    statusBar()->setSizeGripEnabled(false);
    statusBar()->hide();
    statusToast_ = new QLabel(this);
    statusToast_->setObjectName("statusToast");
    statusToast_->setStyleSheet("background:#1B1F2E;color:#F2F1EC;border:1px solid #3B425B;border-radius:9px;padding:9px 15px;font-size:12px;font-weight:500;");
    statusToast_->setAttribute(Qt::WA_TransparentForMouseEvents);
    statusToast_->hide();
    connect(statusBar(), &QStatusBar::messageChanged, this, [this](const QString &message) {
        statusToast_->setToolTip(message);
        statusToast_->setText(statusToast_->fontMetrics().elidedText(message, Qt::ElideRight, qMin(680, width() - 100)));
        statusToast_->adjustSize();
        positionStatusToast();
        statusToast_->setVisible(!message.isEmpty());
        statusToast_->raise();
    });
    QShortcut *saveShortcut = new QShortcut(QKeySequence::Save, this);
    connect(saveShortcut, &QShortcut::activated, this, [this] {
        if (startupLocked_) return;
        if (root_->currentWidget() == workspace_ && stage_ == 1) {
            if (auto b = content_->findChild<QPushButton *>("saveDirection"))
                b->click();
        }
    });
    auto newProjectShortcut = new QShortcut(QKeySequence("Ctrl+N"), this);
    connect(newProjectShortcut, &QShortcut::activated, this, [this] { newProject(); });
    auto shortcut = new QShortcut(QKeySequence("Ctrl+L"), this);
    connect(shortcut, &QShortcut::activated, this, [this] {
        if (startupLocked_) return;
        if (root_->currentWidget() == agentWorkbench_) return;
        root_->setCurrentWidget(workspace_);
        showStage(0);
        composer_->setFocus();
    });
    buildWindowControls();
}
void Window::openAgentWorkbench() {
    if (startupLocked_ || !leaveEdits()) return;
    if (!agentWorkbench_) {
        agentWorkbench_ = new AgentWorkbench(HarnessDirectorRuntime::installation(appRoot_), dataRoot_, *cloud_, [this] {
            archive_->setProjects(store_.projects(), project_);
            root_->setCurrentWidget(archive_);
            archive_->setFocus();
        }, [this] { account(); }, root_);
        root_->addWidget(agentWorkbench_);
    }
    root_->setCurrentWidget(agentWorkbench_);
    agentAccountEpoch_ = store_.setting("canvas-session")["identity_epoch"].toString();
    agentWorkbench_->activate(cloud_->accountScope());
}
void Window::openH3Workbench() {
    if (startupLocked_ || !leaveEdits()) return;
    if (!h3Workbench_) {
        h3Workbench_ = new H3Workbench(store_, root_);
        connect(h3Workbench_, &H3Workbench::backRequested, this, [this] {
            root_->setCurrentWidget(workspace_);
            showStage(0);
            composer_->setFocus();
        });
        root_->addWidget(h3Workbench_);
    }
    root_->setCurrentWidget(h3Workbench_);
}
void Window::openWorkflowStudio() {
    if (startupLocked_ || !leaveEdits()) return;
    if (!workflowStudio_) {
        workflowStudio_ = new WorkflowStudio(store_, root_);
        connect(workflowStudio_, &WorkflowStudio::backRequested, this, [this] {
            root_->setCurrentWidget(workspace_);
            showStage(0);
            composer_->setFocus();
        });
        root_->addWidget(workflowStudio_);
    }
    workflowStudio_->setProjectId(project_["id"].toString());
    root_->setCurrentWidget(workflowStudio_);
}
void Window::openOnboardingWizard() {
    if (startupLocked_) return;
    OnboardingWizard wizard(store_, this);
    if (wizard.exec() == QDialog::Accepted) {
        refreshProjects();
        if (!wizard.createdProjectId().isEmpty()) {
            loadProject(wizard.createdProjectId());
            root_->setCurrentWidget(workspace_);
            showStage(0);
        }
    }
}
void Window::buildWorkspace() {
    workspace_ = new QWidget;
    workspace_->setObjectName("workspace");
    root_->addWidget(workspace_);
    auto outer = new QVBoxLayout(workspace_);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // ---- top bar (sleek 56px unified command header) ---------------------
    auto header = new QWidget;
    header->setObjectName("workspaceHeader");
    header->setFixedHeight(56);
    auto h = new QHBoxLayout(header);
    h->setContentsMargins(18, 10, 156, 10);
    h->setSpacing(10);

    auto mark = new QLabel;
    mark->setFixedSize(28, 28);
    mark->setPixmap([] {
        QPixmap pixmap(56, 56);
        pixmap.setDevicePixelRatio(2);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        QLinearGradient gradient(0, 0, 28, 28);
        gradient.setColorAt(0, QColor("#A68CFF"));
        gradient.setColorAt(1, QColor("#6644E8"));
        painter.setBrush(gradient);
        painter.drawRoundedRect(QRectF(0.5, 0.5, 27, 27), 8, 8);
        painter.setPen(QPen(QColor("#FFFFFF"), 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(QPolygonF{{9.5, 8.8}, {19.0, 8.8}});
        painter.drawPolyline(QPolygonF{{9.5, 8.8}, {9.5, 19.6}});
        painter.drawPolyline(QPolygonF{{9.5, 14.0}, {16.8, 14.0}});
        return pixmap;
    }());
    h->addWidget(mark);
    auto brand = new QVBoxLayout;
    brand->setContentsMargins(0, 0, 0, 0);
    brand->setSpacing(0);
    auto brandName = label("FBW–X", "workspaceBrand");
    brandName->setWordWrap(false);
    brand->addWidget(brandName);
    auto brandDescription = label("导演工作台", "workspaceBrandDescription");
    brandDescription->setWordWrap(false);
    brand->addWidget(brandDescription);
    h->addLayout(brand);
    h->addSpacing(10);

    auto dividerTop = new QFrame;
    dividerTop->setFixedSize(1, 20);
    dividerTop->setStyleSheet("background:#232836;");
    h->addWidget(dividerTop);
    h->addSpacing(4);

    projectPicker_ = new QComboBox;
    projectPicker_->setObjectName("workspaceProject");
    projectPicker_->setMinimumWidth(124);
    projectPicker_->setMaximumWidth(260);
    projectPicker_->setFixedHeight(32);
    projectPicker_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    projectPicker_->setAccessibleName("当前项目");
    projectPicker_->setToolTip("切换作品");
    projectPicker_->setFocusPolicy(Qt::ClickFocus);
    h->addWidget(projectPicker_);
    auto newProjectButton = button("+ 新建", [this] { newProject(); });
    newProjectButton->setObjectName("workspaceNewProject");
    newProjectButton->setAccessibleName("新建项目");
    newProjectButton->setToolTip("新建项目  Ctrl+N");
    newProjectButton->setProperty("chip", true);
    newProjectButton->setFixedHeight(32);
    h->addWidget(newProjectButton);
    pageCode_ = label("", "workspacePath");
    pageCode_->setWordWrap(false);
    pageCode_->hide();

    h->addStretch(1);

    auto search = button("搜索镜头、素材、工作流、任务…   Ctrl+K", [this] { openProjectPalette(); });
    search->setObjectName("projectFinderEntry");
    search->setIcon(Theme::icon("search", Theme::textMuted, 14));
    search->setMinimumWidth(180);
    search->setMaximumWidth(360);
    search->setFixedHeight(32);
    search->setShortcut(QKeySequence("Ctrl+K"));
    search->setToolTip("按镜头、场次、素材或任务查找  ·  Ctrl+K");
    search->setAccessibleName("查找项目内容");
    h->addWidget(search);

    h->addStretch(1);

    saveState_ = label("已保存", "mono");
    saveState_->setWordWrap(false);
    saveState_->setStyleSheet("font-family:'Cascadia Mono','Consolas';color:#7C8296;font-size:11px;padding:0 6px;");
    h->addWidget(saveState_);

    auto support = button("", [this] { showSupportReport(); });
    support->setObjectName("workspaceSupportEntry");
    support->setIcon(Theme::icon("flag", Theme::textSecondary, 15));
    support->setFixedSize(30, 30);
    support->setProperty("iconOnly", true);
    support->setToolTip("问题报告");
    support->setAccessibleName("问题报告");
    h->addWidget(support);
    auto updates = button("", [this] { showUpdates(); });
    updates->setObjectName("desktopUpdateEntry");
    updates->setIcon(Theme::icon("refresh", Theme::textSecondary, 15));
    updates->setFixedSize(30, 30);
    updates->setProperty("iconOnly", true);
    updates->setToolTip("检查更新");
    updates->setAccessibleName("检查更新");
    h->addWidget(updates);
    auto developer = button("", [this] { settings(); });
    developer->setObjectName("developerTools");
    developer->setIcon(Theme::icon("settings", Theme::textSecondary, 15));
    developer->setFixedSize(30, 30);
    developer->setProperty("iconOnly", true);
    developer->setToolTip("模型与工具");
    developer->setAccessibleName("模型与工具");
    developer->setVisible(Access::developerTools());
    h->addWidget(developer);
    auto accountButton = button("", [this] { account(); });
    accountButton->setObjectName("workspaceAccount");
    accountButton->setIcon(Theme::icon("user", Theme::textSecondary, 15));
    accountButton->setFixedSize(30, 30);
    accountButton->setProperty("iconOnly", true);
    accountButton->setToolTip("账号与授权");
    accountButton->setAccessibleName("账号与授权");
    h->addWidget(accountButton);
    outer->addWidget(header);

    // ---- body ------------------------------------------------------------
    auto body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    outer->addLayout(body, 1);

    auto side = new QWidget;
    side->setObjectName("workspaceSide");
    side->setFixedWidth(236);
    auto sidebar = new QVBoxLayout(side);
    sidebar->setContentsMargins(12, 16, 12, 12);
    sidebar->setSpacing(3);

    const auto addSideSection = [&](const QString &title) {
        auto cap = label(title, "overline");
        cap->setStyleSheet("color:#7D8399;font-size:11px;font-weight:700;letter-spacing:1.1px;padding:6px 10px 2px;");
        sidebar->addWidget(cap);
    };
    const auto addPlatformNav = [&](const QString &title, const QString &iconName, const QString &objName,
                                    const QString &tip, const std::function<void()> &action) {
        auto b = button(title, action);
        b->setProperty("nav", true);
        b->setObjectName(objName);
        b->setAccessibleName(title);
        b->setToolTip(tip);
        b->setIcon(Theme::icon(iconName, QColor("#989EB3"), 15));
        b->setIconSize(QSize(15, 15));
        b->setMinimumHeight(34);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        sidebar->addWidget(b);
        return b;
    };

    addSideSection("工作区");

    nav_.resize(stages.size());
    const auto addNav = [this](QVBoxLayout *layout, int i) {
        auto b = button(stages[i], [this, i] { showStage(i); });
        b->setCheckable(true);
        b->setProperty("nav", true);
        b->setObjectName("stage" + QString::number(i));
        b->setAccessibleName(stages[i]);
        b->setIcon(Theme::icon(stageIconName(i), QColor("#989EB3"), 15));
        b->setIconSize(QSize(15, 15));
        b->setMinimumHeight(34);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        nav_[i] = b;
        layout->addWidget(b);
    };
    addNav(sidebar, 0);
    addNav(sidebar, 8);
    addPlatformNav("工作流编排", "workflow", "workflowStudioChip", "打开声明式 SOP 工作流与质检自愈编排台",
                   [this] { openWorkflowStudio(); });
    addPlatformNav("H3 / Tela 创作台", "video", "h3WorkbenchChip", "打开本机或远程 H3 / Tela Studio 创作工作台",
                   [this] { openH3Workbench(); });

    sidebar->addSpacing(8);
    addSideSection("制作管线");
    addNav(sidebar, 5);
    addNav(sidebar, 2);
    addNav(sidebar, 6);

    auto stagesPanel = new QWidget;
    stagesPanel->setObjectName("workspaceStages");
    auto stageLinks = new QVBoxLayout(stagesPanel);
    stageLinks->setContentsMargins(10, 2, 0, 2);
    stageLinks->setSpacing(2);
    for (const int i : {1, 3, 7, 4}) addNav(stageLinks, i);
    auto stageDisclosure = new QToolButton;
    stageDisclosure->setObjectName("workspaceStageDisclosure");
    stageDisclosure->setText("专业制作环节");
    stageDisclosure->setAccessibleDescription("展开导演设计、分镜板、镜头画布和剪辑与声音");
    stageDisclosure->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    stageDisclosure->setArrowType(Qt::RightArrow);
    stageDisclosure->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    stageDisclosure->setStyleSheet("QToolButton {text-align:left;border:1px solid transparent;border-radius:8px;"
                                   "padding:7px 10px;color:#8A8FA3;font-size:12px;font-weight:500;} "
                                   "QToolButton:hover {background:rgba(255,255,255,0.05);color:#F2F1EC;}"
                                   "QToolButton:focus {border-color:#8B6DFF;}");
    stageDisclosure->setCheckable(true);
    const bool expanded = store_.setting("director-navigation")["professional"].toBool();
    stagesPanel->setVisible(expanded);
    stageDisclosure->setChecked(expanded);
    stageDisclosure->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    connect(stageDisclosure, &QToolButton::toggled, stagesPanel, [this, stagesPanel, stageDisclosure](bool open) {
        stagesPanel->setVisible(open);
        stageDisclosure->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        guard([&] { store_.setSetting("director-navigation", {{"professional", open}}); });
    });
    sidebar->addSpacing(4);
    sidebar->addWidget(stageDisclosure);
    sidebar->addWidget(stagesPanel);

    sidebar->addSpacing(8);
    addSideSection("OS 底座");
    addPlatformNav("算力与模型线路", "cpu", "workspaceProviders", "配置在线 API / 本机引擎 / 私有服务器算力与主备回退",
                   [this] {
                       ProviderSettingsDialog dialog(store_, this);
                       dialog.exec();
                       renderRail();
                   });
    addPlatformNav("生态、记忆与团队", "team", "workspaceTeamCenter",
                   "管理行业 Pack、跨项目风格 DNA 记忆库、原生 MCP 工具总线与零私钥团队同步", [this] {
                       TeamCenterDialog dialog(store_, appRoot_, project_["id"].toString(), this);
                       dialog.exec();
                   });
    addPlatformNav("用量与费用统计", "wallet", "billingDetails",
                   "打开用量与费用统计中心：查看三模算力分布、Token/媒体产出、缓存节省与导出 CSV 报表",
                   [this] { billingDetails(); });
    addPlatformNav("60 秒快速向导", "sparkle", "workspaceOnboarding",
                   "一键扫描本机/服务器引擎并创建行业开箱示例工程", [this] { openOnboardingWizard(); });

    sidebar->addStretch();

    auto sideDivider = new QFrame;
    sideDivider->setObjectName("divider");
    sidebar->addWidget(sideDivider);
    sidebar->addSpacing(6);

    auto footerActions = new QHBoxLayout;
    footerActions->setSpacing(6);
    auto historyButton = button("版本历史", [this] { history(); });
    historyButton->setProperty("ghost", true);
    historyButton->setFixedHeight(28);
    historyButton->setStyleSheet("QPushButton{background:transparent;border:0;color:#8A8FA3;padding:4px 8px;font-size:12px;}"
                                 "QPushButton:hover{background:rgba(255,255,255,0.06);color:#F2F1EC;border-radius:6px;}");
    auto archiveButton = button("返回首页", [this] {
        if (leaveEdits()) {
            stopPlayback();
            archive_->setProjects(store_.projects(), project_);
            root_->setCurrentWidget(archive_);
            archive_->setFocus();
        }
    });
    archiveButton->setObjectName("directorArchiveHome");
    archiveButton->setProperty("ghost", true);
    archiveButton->setFixedHeight(28);
    archiveButton->setStyleSheet("QPushButton{background:transparent;border:0;color:#8A8FA3;padding:4px 8px;font-size:12px;}"
                                 "QPushButton:hover{background:rgba(255,255,255,0.06);color:#F2F1EC;border-radius:6px;}");
    footerActions->addWidget(historyButton);
    footerActions->addWidget(archiveButton);
    footerActions->addStretch();
    sidebar->addLayout(footerActions);

    auto version = label("FBW-X OS · v" + QCoreApplication::applicationVersion(), "mono");
    version->setStyleSheet("font-family:'Cascadia Mono','Consolas';color:#545A6E;font-size:10px;padding:2px 8px 0;");
    sidebar->addWidget(version);
    body->addWidget(side);

    // ---- main column -----------------------------------------------------
    auto room = new QWidget;
    room->setObjectName("workspaceRoom");
    auto roomLayout = new QVBoxLayout(room);
    roomLayout->setContentsMargins(0, 0, 0, 0);
    roomLayout->setSpacing(0);

    auto heading = new QWidget;
    heading->setObjectName("workspaceHeading");
    auto headingLayout = new QHBoxLayout(heading);
    headingLayout->setContentsMargins(32, 16, 26, 14);
    headingLayout->setSpacing(10);
    auto titleBlock = new QVBoxLayout;
    titleBlock->setSpacing(3);
    pageTitle_ = label("", "pageTitle");
    pageTitle_->setWordWrap(false);
    pageSub_ = label("", "caption");
    pageSub_->setWordWrap(false);
    pageSub_->setStyleSheet("color:#7C8296;font-size:12px;");
    titleBlock->addWidget(pageTitle_);
    titleBlock->addWidget(pageSub_);
    headingLayout->addLayout(titleBlock);
    headingLayout->addStretch();
    connection_ = label("导演未连接", "status");
    connection_->setTextFormat(Qt::PlainText);
    connection_->setWordWrap(false);
    connection_->setFixedHeight(28);
    connection_->setStyleSheet("background:#161A25;border:1px solid #292F41;border-radius:14px;color:#B8BCCB;font-size:11px;font-weight:600;padding:0 12px;");
    headingLayout->addWidget(connection_);
    runChip_ = button("制作队列", [this] { showStage(5); });
    runChip_->setObjectName("runChip");
    runChip_->setProperty("chip", true);
    runChip_->setFixedHeight(28);
    runChip_->setToolTip("查看制作队列与任务回执");
    headingLayout->addWidget(runChip_);
    railToggle_ = button("", [this] {
        railVisible_ = !railVisible_;
        store_.setSetting("workbench-rail", Object{{"visible", railVisible_}});
        if (rail_) rail_->setVisible(railVisible_ && width() >= 1280 && stage_ != 4 && stage_ != 7);
        railToggle_->setChecked(railVisible_);
    });
    railToggle_->setObjectName("railToggle");
    railToggle_->setIcon(Theme::icon("info", Theme::textSecondary, 15));
    railToggle_->setFixedSize(28, 28);
    railToggle_->setCheckable(true);
    railToggle_->setChecked(railVisible_);
    railToggle_->setToolTip("显示或隐藏右侧状态栏");
    railToggle_->setAccessibleName("制作状态");
    headingLayout->addWidget(railToggle_);
    roomLayout->addWidget(heading);

    auto workArea = new QWidget;
    auto areaLayout = new QVBoxLayout(workArea);
    workAreaLayout_ = areaLayout;
    areaLayout->setContentsMargins(30, 10, 26, 16);
    areaLayout->setSpacing(10);
    roomLayout->addWidget(workArea, 1);
    scroll_ = new QScrollArea;
    scroll_->viewport()->setAutoFillBackground(false);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    content_ = new QWidget;
    content_->setAutoFillBackground(false);
    contentLayout_ = new QVBoxLayout(content_);
    contentLayout_->setSizeConstraint(QLayout::SetMinimumSize);
    contentLayout_->setContentsMargins(0, 0, 0, 0);
    contentLayout_->setSpacing(18);
    scroll_->setWidget(content_);
    scroll_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    areaLayout->addWidget(scroll_, 1);

    auto composerWrap = new QWidget;
    composerWrap->setObjectName("composerWrap");
    auto center = new QHBoxLayout(composerWrap);
    center->setContentsMargins(0, 0, 0, 0);
    center->setAlignment(Qt::AlignLeft);
    auto panel = new QFrame;
    panel->setObjectName("composer");
    panel->setAcceptDrops(true);
    panel->installEventFilter(this);
    panel->setMaximumWidth(chatColumnWidth);
    auto c = new QVBoxLayout(panel);
    c->setContentsMargins(16, 12, 16, 12);
    c->setSpacing(4);
    attachmentBar_ = new QWidget;
    attachmentBar_->setLayout(new QGridLayout);
    attachmentBar_->layout()->setContentsMargins(0, 0, 0, 0);
    attachmentBar_->hide();
    c->addWidget(attachmentBar_);
    composer_ = new Composer;
    composer_->installEventFilter(this);
    c->addWidget(composer_);
    auto controls = new QHBoxLayout;
    controls->setSpacing(8);
    auto attach = new QToolButton;
    attach->setObjectName("directorAttachments");
    auto addFile = new QAction("添加文件…", attach);
    connect(addFile, &QAction::triggered, this, [this] { guard([this] { importMedia(true); }); });
    attach->setDefaultAction(addFile);
    attach->setText("＋");
    auto attachmentMenu = new QMenu(attach);
    attachmentMenu->addAction(addFile);
    auto legacyFiles = attachmentMenu->addAction("从旧版本导入…");
    legacyFiles->setObjectName("directorWorkspaceFiles");
    connect(attachmentMenu, &QMenu::aboutToShow, this, [this, legacyFiles] {
        legacyFiles->setVisible(legacyWorkspaceAvailable());
    });
    connect(legacyFiles, &QAction::triggered, this, [this] { guard([this] { importLegacyWorkspaceFiles(); }); });
    attach->setPopupMode(QToolButton::MenuButtonPopup);
    attach->setMenu(attachmentMenu);
    attach->setAccessibleName("添加文档或参考素材");
    attach->setToolTip("添加文档、CSV 表格、图片、视频或音频");
    attach->setFixedSize(48, 34);
    attach->setStyleSheet("QToolButton{border:0;font-size:23px;padding:0 12px 0 0;}"
                          "QToolButton::menu-button{width:13px;border:0;}QToolButton:focus{border:1px solid #8C6BFF;border-radius:5px;}");
    controls->addWidget(attach, 0, Qt::AlignVCenter);
    auto skillsButton = button("/ 技能", [this] {
        QMenu menu(this);
        auto director = menu.addAction("导演创作 · 通用导演系统");
        menu.addSeparator();
        QMap<QAction *, QString> skillPrompts;
        for (const auto &entry : PackRegistry::activeSkills(store_, appRoot_)) {
            const auto sk = entry.toObject();
            auto *act = menu.addAction(QString("[%1] %2").arg(sk["pack_id"].toString(), sk["title"].toString()));
            skillPrompts.insert(act, QString("调用技能「%1」：").arg(sk["title"].toString()));
        }
        auto *action = menu.exec(QCursor::pos());
        if (action == director)
            composer_->insertPlainText("使用通用导演系统，");
        else if (skillPrompts.contains(action))
            composer_->insertPlainText(skillPrompts.value(action));
        composer_->setFocus();
    });
    skillsButton->setObjectName("directorSkills");
    const QString composerControlStyle = "QPushButton {background:transparent;color:#B4B8C7;border:1px solid transparent;border-radius:7px;"
        "padding:4px 9px;min-height:0;font-size:12px;font-weight:500;} "
        "QPushButton:hover {background:rgba(255,255,255,0.07);color:#F2F1EC;border-color:#2D3346;}"
        "QPushButton:focus {border-color:#8B6DFF;} QPushButton:disabled {color:#5A5F70;}";
    skillsButton->setStyleSheet(composerControlStyle);
    skillsButton->setFixedHeight(32);
    controls->addWidget(skillsButton, 0, Qt::AlignVCenter);
    videoModelButton_ = button("制作模型 · 选择", [this] { showStage(1); });
    videoModelButton_->setObjectName("videoModelEntry");
    videoModelButton_->setAccessibleName("选择导演制作模型");
    videoModelButton_->setToolTip("在导演设计前确定 Wan3 或 SD2.5，后续阶段沿用对应制作规则");
    videoModelButton_->setStyleSheet(composerControlStyle);
    videoModelButton_->setFixedHeight(32);
    controls->addWidget(videoModelButton_, 0, Qt::AlignVCenter);
    composerStatus_ = label("Enter 发送 · Shift+Enter 换行", "status");
    composerStatus_->setWordWrap(false);
    composerStatus_->setMinimumWidth(0);
    composerStatus_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    controls->addWidget(composerStatus_, 1, Qt::AlignVCenter);
    controls->addStretch();
    workspacePermissionButton_ = button("帮我批准 ▾", [this] {
        const auto pid = s(project_, "id");
        const auto grant = WorkspacePermissions::settings(store_, pid);
        const auto mode = WorkspacePermissions::mode(grant);
        const auto folder = s(grant, "directory");
        QMenu menu(this);
        menu.setObjectName("agentWorkspacePermissionMenu");
        menu.setToolTipsVisible(true);
        for (const auto &entry : QList<QPair<QString, QString>>{
                 {"ask", "保存到输出文件夹前，逐项请你批准"},
                 {"assisted", "自动保存新文件，替换已有同名文件前请你批准"},
                 {"full", "在所选输出文件夹内自动保存和替换，替换时保留备份"}}) {
            auto action = menu.addAction(WorkspacePermissions::label(entry.first));
            action->setToolTip(entry.second);
            action->setStatusTip(entry.second);
            action->setCheckable(true);
            action->setChecked(mode == entry.first);
            connect(action, &QAction::triggered, this, [this, pid, key = entry.first, folder] {
                guard([&] { WorkspacePermissions::configure(store_, pid, key, folder); refresh(); });
            });
        }
        menu.addSeparator();
        auto directory = menu.addAction(folder.isEmpty() ? "选择输出文件夹…" : "更换输出文件夹…");
        directory->setToolTip(QDir::toNativeSeparators(folder));
        connect(directory, &QAction::triggered, this, [this, pid, mode, folder] {
            const auto path = QFileDialog::getExistingDirectory(this, "选择此项目的输出文件夹", folder);
            if (!path.isEmpty()) guard([&] { WorkspacePermissions::configure(store_, pid, mode, path); refresh(); });
        });
        if (!folder.isEmpty()) {
            auto revoke = menu.addAction("撤销文件夹授权");
            connect(revoke, &QAction::triggered, this, [this, pid, mode] {
                guard([&] { WorkspacePermissions::configure(store_, pid, mode, {}); refresh(); });
            });
        }
        menu.exec(workspacePermissionButton_->mapToGlobal(QPoint(0, workspacePermissionButton_->height())));
    });
    workspacePermissionButton_->setObjectName("agentWorkspacePermission");
    workspacePermissionButton_->setAccessibleName("工作区权限");
    workspacePermissionButton_->setStyleSheet(composerControlStyle);
    workspacePermissionButton_->setFixedHeight(32);
    controls->addWidget(workspacePermissionButton_, 0, Qt::AlignVCenter);
    modelPicker_ = new QComboBox;
    modelPicker_->setEditable(true);
    if (Engine::managedDirector(store_)) {
        modelPicker_->addItem("导演未连接");
        modelPicker_->setToolTip("尚未确认导演模型");
        modelPicker_->lineEdit()->setReadOnly(true);
        modelPicker_->setFocusPolicy(Qt::NoFocus);
    }
#if FBWX_DEVELOPER_BUILD
    else modelPicker_->addItem(store_.setting("native-llm")["model"].toString("deepseek-flash"));
#endif
    modelPicker_->setMaximumWidth(210);
    modelPicker_->setMinimumWidth(96);
    modelPicker_->setMinimumHeight(32);
    modelPicker_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    modelPicker_->setStyleSheet(
        "QComboBox{border:0;background:transparent;font-size:12px;padding:4px 24px 4px 6px;}"
        "QComboBox QLineEdit{border:0;background:transparent;padding:0;margin:0;font-size:12px;}"
        "QComboBox::drop-down{border:0;width:20px;}");
    modelPicker_->lineEdit()->setTextMargins(0, 0, 0, 0);
    modelPicker_->lineEdit()->setCursorPosition(0);
    connect(modelPicker_, &QComboBox::currentTextChanged, this, [this](const QString &name) {
        modelPicker_->setToolTip(name);
        if (!modelPicker_->lineEdit()->hasFocus())
            modelPicker_->lineEdit()->setCursorPosition(0);
    });
    modelPicker_->setAccessibleName("导演模型");
#if !FBWX_DEVELOPER_BUILD
    modelPicker_->setStyleSheet(modelPicker_->styleSheet() + "QComboBox{padding-right:6px;}QComboBox::drop-down{width:0;}QComboBox::down-arrow{image:none;}");
    modelPicker_->setAccessibleName("导演模型，由服务配置");
#endif
    controls->addWidget(modelPicker_, 0, Qt::AlignVCenter);
    send_ = new ComposerActionButton;
    connect(send_, &QPushButton::clicked, this, [this] {
        if (runningAgent_.isEmpty() || !composer_->toPlainText().trimmed().isEmpty() || !attachments_.isEmpty()) sendMessage();
        else guard([this] { engine_.cancel(runningAgent_); });
    });
    connect(composer_, &QPlainTextEdit::textChanged, this, &Window::updateComposerAction);
    controls->addWidget(send_);
    c->addLayout(controls);
    center->addWidget(panel, 1);
    areaLayout->addWidget(composerWrap);
    body->addWidget(room, 1);

    rail_ = new QWidget;
    rail_->setObjectName("railPanel");
    rail_->setFixedWidth(284);
    auto railOuter = new QVBoxLayout(rail_);
    railOuter->setContentsMargins(14, 14, 14, 14);
    railOuter->setSpacing(10);
    auto railHead = new QHBoxLayout;
    auto railTitle = label("实时状态与算力", "overline");
    railTitle->setStyleSheet("color:#A993FF;font-size:10px;font-weight:700;letter-spacing:1.4px;");
    railHead->addWidget(railTitle);
    railHead->addStretch();
    auto railClose = button("", [this] {
        railVisible_ = false;
        store_.setSetting("workbench-rail", Object{{"visible", false}});
        if (rail_) rail_->hide();
        if (railToggle_) railToggle_->setChecked(false);
    });
    railClose->setIcon(Theme::icon("close", Theme::textMuted, 12));
    railClose->setFixedSize(24, 24);
    railClose->setProperty("iconOnly", true);
    railClose->setToolTip("收起右侧状态栏");
    railHead->addWidget(railClose);
    railOuter->addLayout(railHead);
    auto railScroll = new QScrollArea;
    railScroll->setWidgetResizable(true);
    railScroll->setFrameShape(QFrame::NoFrame);
    auto railContent = new QWidget;
    railBody_ = new QVBoxLayout(railContent);
    railBody_->setContentsMargins(0, 0, 0, 0);
    railBody_->setSpacing(10);
    railScroll->setWidget(railContent);
    railOuter->addWidget(railScroll, 1);
    body->addWidget(rail_);
    const auto savedRail = store_.setting("workbench-rail");
    railVisible_ = savedRail.value("visible").toBool(true);
    connect(composer_, &Composer::sendRequested, this, &Window::sendMessage);
    connect(composer_, &Composer::filesAttached, this, [this](const QStringList &files) {
        guard([&] { importFiles(files, true); });
    });
    connect(projectPicker_, &QComboBox::activated, this, [this](int i) {
        guard([&] {
            auto id = projectPicker_->itemData(i).toString();
            if (id == "__new_project__") {
                newProject();
                refreshProjects();
                return;
            }
            if (id == "__delete_project__") {
                deleteCurrentProject();
                return;
            }
            if (leaveEdits()) {
                loadProject(id);
                showStage(0);
            } else
                projectPicker_->setCurrentIndex(projectPicker_->findData(s(project_, "id")));
        });
    });
}
void Window::renderRail() {
    if (!rail_ || !railBody_) return;
    while (auto item = railBody_->takeAt(0)) {
        if (item->widget()) {
            item->widget()->hide();
            item->widget()->deleteLater();
        }
        delete item;
    }
    const auto makeCard = [this](const QString &title, const QString &dotColor = {}) -> QVBoxLayout * {
        auto *card = new QFrame;
        card->setObjectName("railCard");
        auto *box = new QVBoxLayout(card);
        box->setContentsMargins(12, 10, 12, 11);
        box->setSpacing(6);
        auto *head = new QHBoxLayout;
        head->setSpacing(6);
        if (!dotColor.isEmpty()) {
            auto *dot = new QLabel("●");
            dot->setStyleSheet(QString("color:%1;font-size:9px;").arg(dotColor));
            head->addWidget(dot);
        }
        auto *caption = label(title, "overline");
        caption->setStyleSheet("color:#959BB0;font-size:11px;font-weight:700;letter-spacing:0.9px;");
        head->addWidget(caption);
        head->addStretch();
        box->addLayout(head);
        railBody_->addWidget(card);
        return box;
    };

    Object active;
    int queued = 0, running = 0, failed = 0;
    for (const auto &value : refreshedJobs_) {
        const auto job = value.toObject();
        if (job["kind"] == "agent" && QStringList{"queued", "running"}.contains(job["status"].toString())) {
            if (active.isEmpty() || job["status"] == "running") active = job;
        }
        if (job["kind"] != "generation" && job["kind"] != "export") continue;
        if (job["status"] == "queued") ++queued;
        else if (job["status"] == "running") ++running;
        else if (job["status"] == "failed") ++failed;
    }

    // Card 1: Current Project & Turn Status (merged for zero clutter)
    auto *turnBox = makeCard("工程与状态", active.isEmpty() ? "#3AD29F" : "#8B6DFF");
    auto *stats = label(QString("%1 场  ·  %2 镜  ·  REV %3")
                            .arg(project_["scenes"].toArray().size())
                            .arg(project_["shots"].toArray().size())
                            .arg(project_["revision"].toInt()),
                        "mono");
    stats->setStyleSheet("font-family:'Cascadia Mono','Consolas';font-size:11px;color:#CFD3E2;");
    turnBox->addWidget(stats);
    QString runText = "空闲，等待你的指令";
    if (!active.isEmpty()) {
        const auto summary = s(active, "live_thinking_summary").trimmed();
        runText = displayStatus(s(active, "status")) + (summary.isEmpty() ? QString()
            : " · " + fontMetrics().elidedText(summary, Qt::ElideRight, 200));
    }
    auto *runLabel = label(runText, "cardBody");
    runLabel->setStyleSheet(QString("font-size:12px;color:%1;").arg(active.isEmpty() ? "#959BB0" : "#F5F4F0"));
    runLabel->setWordWrap(true);
    turnBox->addWidget(runLabel);

    // Card 2: Hybrid Compute Fabric Snapshot (Online / Local / Remote Server) + Quick Launchers
    int onlineCount = 0, localCount = 0, remoteCount = 0;
    for (const auto &entry : LocalProviders::load(store_)) {
        const auto p = entry.toObject();
        const QString dep = p["deployment"].toString("online");
        if (dep == "local") ++localCount;
        else if (dep == "remote_server") ++remoteCount;
        else ++onlineCount;
    }
    auto *computeBox = makeCard("三模混合算力", (onlineCount + localCount + remoteCount) > 0 ? "#3AD29F" : "#F5B84F");
    auto *computeMetrics = label(QString("在线 %1  ·  本机 %2  ·  服务器 %3")
                                     .arg(onlineCount)
                                     .arg(localCount)
                                     .arg(remoteCount),
                                 "mono");
    computeMetrics->setStyleSheet("font-family:'Cascadia Mono','Consolas';font-size:11px;color:#CFD3E2;");
    computeBox->addWidget(computeMetrics);
    auto *computeActions = new QHBoxLayout;
    computeActions->setSpacing(6);
    auto *openCompute = button("算力线路", [this] {
        ProviderSettingsDialog dialog(store_, this);
        dialog.exec();
        renderRail();
    });
    openCompute->setProperty("chip", true);
    openCompute->setFixedHeight(26);
    auto *openWfQuick = button("2D 工作流", [this] { openWorkflowStudio(); });
    openWfQuick->setProperty("chip", true);
    openWfQuick->setFixedHeight(26);
    computeActions->addWidget(openCompute, 1);
    computeActions->addWidget(openWfQuick, 1);
    computeBox->addLayout(computeActions);

    int pending = 0;
    for (const auto &value : VideoSubmission::proposals(store_, s(project_, "id")))
        if (value.toObject()["status"] == "proposed") ++pending;
    if (pending > 0) {
        auto *pendingBox = makeCard("待确认事项", "#F5B84F");
        auto *pendingLabel = label(QString("%1 项提案等待你确认").arg(pending), "cardBody");
        pendingLabel->setStyleSheet("font-size:12px;color:#F5B84F;font-weight:500;");
        pendingBox->addWidget(pendingLabel);
        auto *goChat = button("回到导演对话", [this] { showStage(0); composer_->setFocus(); });
        goChat->setProperty("chip", true);
        goChat->setFixedHeight(26);
        pendingBox->addWidget(goChat);
    }

    // Card 3: Production Queue & Recent Deliverables (merged cleanly)
    const auto media = store_.media(s(project_, "id"));
    auto *mediaBox = makeCard("队列与最近成果", failed > 0 ? "#FF6B78" : (running > 0 ? "#8B6DFF" : "#6B7082"));
    auto *counts = label(QString("排队 %1  ·  执行 %2  ·  失败 %3").arg(queued).arg(running).arg(failed), "mono");
    counts->setStyleSheet(QString("font-family:'Cascadia Mono','Consolas';font-size:11px;color:%1;")
                              .arg(failed ? "#FF8792" : "#959BB0"));
    mediaBox->addWidget(counts);
    int shown = 0;
    for (int index = media.size() - 1; index >= 0 && shown < 3; --index) {
        const auto item = media[index].toObject();
        const auto kind = item["kind"].toString();
        if (kind != "video" && kind != "image") continue;
        const auto id = s(item, "id");
        const auto name = s(item, "name");
        auto *link = button(fontMetrics().elidedText(name, Qt::ElideMiddle, 210),
                            [this, id] { reviewMedia(id, true); });
        link->setStyleSheet("QPushButton{background:transparent;text-align:left;border:0;border-radius:6px;padding:4px 6px;font-size:12px;color:#C4B5FF;}"
                            "QPushButton:hover{background:rgba(139,109,255,0.14);color:#FFFFFF;}");
        link->setToolTip(name);
        mediaBox->addWidget(link);
        ++shown;
    }
    if (shown == 0) {
        auto *empty = label("暂无已交付的画面或成片", "cardBody");
        empty->setStyleSheet("font-size:12px;color:#6B7082;");
        mediaBox->addWidget(empty);
    }

    railBody_->addStretch(1);
    rail_->setVisible(railVisible_ && width() >= 1280 && stage_ != 4 && stage_ != 7);
    if (railToggle_) railToggle_->setChecked(railVisible_);
}

QPushButton *Window::button(const QString &text, const std::function<void()> &action, bool primary) {
    auto b = new QPushButton(text);
    b->setCursor(Qt::PointingHandCursor);
    b->setProperty("primary", primary);
    b->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    b->setMinimumHeight(30);
    connect(b, &QPushButton::clicked, this, [this, action] { guard(action); });
    return b;
}
void Window::guard(const std::function<void()> &action) {
    try {
        action();
    } catch (const std::exception &e) {
        error(QString::fromUtf8(e.what()));
    }
}
void Window::error(const QString &message) {
    statusBar()->showMessage(Access::publicText(message), 15000);
    QMessageBox::warning(this, "导演台", Access::publicText(message));
}
bool Window::leaveEdits() {
    if (!dirty_)
        return true;
    return QMessageBox::question(this, "尚有未保存修改", "离开此页面会丢弃当前表单的未保存修改。继续离开？",
                                 QMessageBox::Discard | QMessageBox::Cancel,
                                 QMessageBox::Cancel) == QMessageBox::Discard;
}
void Window::refreshProjects() {
    auto current = s(project_, "id");
    QSignalBlocker blocker(projectPicker_);
    projectPicker_->clear();
    for (const auto &v : store_.projects()) {
        auto p = v.toObject();
        projectPicker_->addItem(s(p, "title"), s(p, "id"));
    }
    projectPicker_->insertSeparator(projectPicker_->count());
    projectPicker_->addItem("+ 新建项目", "__new_project__");
    if (!current.isEmpty()) projectPicker_->addItem("- 删除当前项目", "__delete_project__");
    projectPicker_->setCurrentIndex(projectPicker_->findData(current));
}
void Window::restoreProjectSelection() {
    const auto projects = store_.projects();
    if (projects.isEmpty()) return;
    const auto scope = directorSessionScope(store_);
    const auto saved = s(store_.setting("director-last-project/" + scope), "id");
    QString id = s(projects.first().toObject(), "id");
    for (const auto &row : projects)
        if (row.toObject()["id"] == saved) { id = saved; break; }
    if (project_["id"] != id || scope != draftScope_) loadProject(id, false);
}
void Window::saveComposerDraft() {
    if (project_.isEmpty() || draftScope_.isEmpty()) return;
    const auto id = s(project_, "id");
    const auto key = "director-draft/" + draftScope_ + "/" + id;
    const auto text = composer_->toPlainText();
    Object draft;
    if (!text.isEmpty() || !attachments_.isEmpty() || !composerReference_.isEmpty())
        draft = {{"text", text}, {"attachments", attachments_}, {"reference", composerReference_}};
    if (store_.setting(key) != draft) store_.setSetting(key, draft);
}
void Window::loadProject(const QString &id, bool remember) {
    if(canvas_&&canvas_->busy())throw Failure("画布正在同步，请稍后切换项目");
    auto next = store_.get(id);
    const auto scope = directorSessionScope(store_);
    if (!project_.isEmpty()) {
        saveComposerDraft();
        drafts_[s(project_, "id")] = {composer_->toPlainText(), attachments_};
        referenceDrafts_[s(project_, "id")] = composerReference_;
    }
    if (scope != draftScope_) { drafts_.clear(); referenceDrafts_.clear(); }
    draftScope_ = scope;
    stopPlayback();
    project_ = next;
    // 打开项目时由导演台按镜序粗搭一次（幂等、零费用）。
    try { engine_.assembleRoughCut(store_, id); project_ = store_.get(id); } catch (const Failure &) {}
    overviewScene_.clear();
    overviewColumn_ = 1;
    dirty_ = false;
    undoVersions_.clear();
    redoVersions_.clear();
    selectedClip_.clear();
    clock_ = 0;
    const auto stored = store_.setting("director-draft/" + scope + "/" + id);
    auto draft = drafts_.value(id, {s(stored, "text"), stored["attachments"].toArray()});
    composer_->setPlainText(draft.first);
    attachments_ = draft.second;
    composerReference_ = referenceDrafts_.value(id, stored["reference"].toObject());
    if (remember && store_.setting("director-last-project/" + scope).value("id") != id)
        store_.setSetting("director-last-project/" + scope, {{"id", id}});
    renderAttachments();
    pageSignature_.clear();
    chatSignature_.clear();
    chatHtmlCache_.clear();
    refreshProjects();
    archive_->setProjects(store_.projects(), project_);
    refresh(true);
}
void Window::deleteCurrentProject() {
    const auto id = s(project_, "id");
    if (id.isEmpty()) return;
    const auto title = s(project_, "title");
    int activeJobs = 0;
    for (const auto &job : store_.jobs(id)) {
        const auto status = job.toObject()["status"].toString();
        if (status == "running" || status == "queued") ++activeJobs;
    }
    if (activeJobs > 0) {
        if (QMessageBox::question(this, "删除项目",
                "「" + title + "」还有 " + QString::number(activeJobs) + " 个运行或排队中的任务，删除会一并丢弃。继续吗？",
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
            return;
    }
    if (QMessageBox::question(this, "删除项目",
            "确定删除「" + title + "」？\n\n项目、媒体、任务与历史版本都会从本机删除，无法恢复。",
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    stopPlayback();
    store_.deleteProject(id);
    project_ = {};
    const auto projects = store_.projects();
    if (projects.isEmpty())
        newProject();
    else
        loadProject(s(projects.first().toObject(), "id"));
    refreshProjects();
    archive_->setProjects(store_.projects(), project_);
    showStage(0);
    statusBar()->showMessage("项目已删除：" + title, 8000);
}
void Window::newProject() {
    if (startupLocked_) return;
    if (!leaveEdits())
        return;
    bool ok = false;
    auto title = QInputDialog::getText(this, "新建项目", "项目名称", QLineEdit::Normal,
                                       "新作品 " + QDate::currentDate().toString("MM-dd"), &ok);
    if (!ok || title.trimmed().isEmpty())
        return;
    try {
        auto p = store_.create(title.trimmed());
        loadProject(s(p, "id"));
        root_->setCurrentWidget(workspace_);
        showStage(0);
        composer_->setFocus();
    } catch (const std::exception &error) {
        QMessageBox::warning(this, "新建项目失败", QString::fromUtf8(error.what()));
    }
}
void Window::showStage(int index) {
    if (startupLocked_) return;
    if(index<0||index>=stages.size())return;
    if (index != stage_ && !leaveEdits())
        return;
    stopPlayback();
    dirty_ = false;
    stage_ = index;
    pageSignature_.clear();
    chatSignature_.clear();
    refresh(true);
}
void Window::clearContent() {
    previewMediaId_.clear();
    previewPath_.clear();
    previewImageKey_.clear();
    previewMedium_ = {};
    inputs_.clear();
    messages_ = nullptr;
    chatWelcome_ = nullptr;
    timeline_ = nullptr;
    video_ = nullptr;
    image_ = nullptr;
    playClock_ = nullptr;
    seek_ = nullptr;
    subtitle_ = nullptr;
    std::function<void(QLayout *)> clear = [&](QLayout *layout) {
        while (auto item = layout->takeAt(0)) {
            if (auto widget = item->widget()) {
                widget->hide();
                widget->deleteLater();
            } else if (auto child = item->layout())
                clear(child);
            delete item;
        }
    };
    clear(contentLayout_);
}
void Window::reconcileProductionConfirmations(const QString &project) try {
    if (startupLocked_ || (!cloud_->signedIn() && project.isEmpty())) return;
    const auto current = s(project_, "id");
    const auto before = pendingProductionContinuations_.value(current);
    const auto session = store_.setting("canvas-session");
    const auto identity = digest(Array{session.value("account_id"), session.value("identity_epoch")});
    QSet<QString> projects;
    if (identity != productionContinuationIdentity_) {
        productionContinuationIdentity_ = identity;
        productionCatalogRecoveryStarted_ = productionCatalogRecoveryFailed_ = false;
        pendingProductionContinuations_.clear();
        if (!session.value("account_id").toString().isEmpty())
            for (const auto &entry : store_.projects()) projects.insert(s(entry.toObject(), "id"));
    } else if (project.isEmpty()) {
        for (auto it = pendingProductionContinuations_.cbegin(); it != pendingProductionContinuations_.cend(); ++it)
            projects.insert(it.key());
    }
    if (!project.isEmpty()) projects.insert(project);
    for (const auto &id : projects) {
        const auto states = engine_.reconcileProductionConfirmations(id);
        if (states.isEmpty()) pendingProductionContinuations_.remove(id);
        else pendingProductionContinuations_.insert(id, states);
    }
    if (!productionCatalogRecoveryStarted_) {
        for (auto pending = pendingProductionContinuations_.cbegin(); pending != pendingProductionContinuations_.cend(); ++pending) {
            const auto states = pending.value();
            if (std::any_of(states.begin(), states.end(), [](const QJsonValue &value) { return value == "checking_project"; })) {
                refreshProductionCatalog(pending.key());
                break;
            }
        }
    }
    if (before != pendingProductionContinuations_.value(current) &&
        root_->currentWidget() == workspace_ && stage_ == 0 && messages_) {
        chatSignature_.clear();
        renderChat();
    }
    productionConfirmationReadFailed_ = false;
} catch (const std::exception &) {
    productionContinuationIdentity_.clear();
    if (!productionConfirmationReadFailed_ && !pendingProductionContinuations_.isEmpty())
        statusBar()->showMessage("暂时无法读取原任务，后台会继续核对。", 5000);
    productionConfirmationReadFailed_ = true;
}

void Window::refreshProductionCatalog(const QString &project) {
    productionCatalogRecoveryStarted_ = true;
    productionCatalogRecoveryFailed_ = false;
    const auto identity = productionContinuationIdentity_;
    const auto settle = [this, project, identity](const QJsonValue &value, const QString &error) {
        if (identity != productionContinuationIdentity_) return;
        productionCatalogRecoveryFailed_ = !error.isEmpty() || !value.toObject().value("models").isArray();
        chatSignature_.clear();
        guard([&] {
            reconcileProductionConfirmations(project);
            if (messages_ && stage_ == 0 && root_->currentWidget() == workspace_) renderChat();
        });
    };
    if (cloud_->isLocalMode()) {
        settle(Object{{"models", Array{}}}, QString{});
        return;
    }
    cloud_->request("GET", "/api/desktop/media/catalog", {}, this,
        [settle](QJsonValue value, const QString &error, int) { settle(value, error); });
}

void Window::refresh(bool force) {
    if (project_.isEmpty())
        return;
    const auto dataToken = store_.changeToken();
    if (!force && refreshDataToken_ == dataToken)
        return;
    refreshDataToken_ = dataToken;
    const auto workspaceGrant = WorkspacePermissions::settings(store_, s(project_, "id"));
    workspacePermissionButton_->setText(WorkspacePermissions::label(WorkspacePermissions::mode(workspaceGrant)) + " ▾");
    const auto outputFolder = s(workspaceGrant, "directory");
    workspacePermissionButton_->setToolTip(outputFolder.isEmpty() ? "设置当前项目的文件权限及输出文件夹" : QDir::toNativeSeparators(outputFolder));
    auto live = store_.get(s(project_, "id"));
    if (!dirty_ && live["revision"] != project_["revision"]) {
        project_ = live;
        pageSignature_.clear();
        refreshProjects();
    } else if (dirty_ && live["revision"] != project_["revision"])
        saveState_->setText("项目已有更新 · 保存时核对版本");
    auto jobs = store_.jobs(s(project_, "id"));
    refreshedJobs_ = jobs;
    const auto accountId = store_.setting("canvas-session").value("account_id").toString();
    runningAgent_.clear();
    for (const auto &v : jobs) {
        auto j = v.toObject();
        if (j["kind"] == "agent" && QStringList{"queued", "running"}.contains(s(j, "status"))) {
            runningAgent_ = s(j, "id");
            if (j["status"] == "running") break;
        }
    }
    updateComposerAction();
    composerStatus_->setText(stage_ == 0 ? "Enter 发送 · Shift+Enter 换行"
        : budgetCheck_ ? "正在连接导演" : runningAgent_.isEmpty() ? "Enter 发送 · Shift+Enter 换行" : "导演正在处理");
    pageCode_->setText("  /  " + stages[stage_]);
    scroll_->setVisible(stage_ != 7);
    if (canvas_) canvas_->setVisible(stage_ == 7);
    if (auto composerWrap = findChild<QWidget *>("composerWrap")) composerWrap->setVisible(stage_ == 0);
    pageTitle_->setText(stages[stage_]);
    if (railToggle_) railToggle_->setVisible(width() >= 1280 && stage_ != 4 && stage_ != 7);
    renderRail();
    pageTitle_->setVisible(true);
    connection_->setVisible(true);
    if (pageSub_) {
        const QStringList hints{
            "说清要什么，直接看结果",
            "剧本解析、摄影与声音设计",
            "角色母版、道具与场景资产",
            "按集、场、镜查看分镜与首帧",
            "时间线、字幕与声音",
            "排队、执行与任务回执",
            "播放、审看与导出交付",
            "手动搭镜与节点连线",
            "按场次查看四个阶段的进度"};
        pageSub_->setText(hints.value(stage_));
    }
    if (runChip_) {
        int queued = 0, running = 0;
        for (const auto &value : jobs) {
            const auto job = value.toObject();
            if (job["status"] == "queued") ++queued;
            else if (job["status"] == "running") ++running;
        }
        const bool hasActivity = !runningAgent_.isEmpty() || running > 0 || queued > 0;
        runChip_->setVisible(stage_ != 5 && width() >= 1120 && hasActivity);
        if (!runningAgent_.isEmpty() || running > 0) {
            runChip_->setText("● 导演执行中  ·  查看");
            runChip_->setProperty("active", true);
        } else if (queued > 0) {
            runChip_->setText(QString("排队 %1 项  ·  查看").arg(queued));
            runChip_->setProperty("active", true);
        } else {
            runChip_->setText("制作队列");
            runChip_->setProperty("active", false);
        }
        runChip_->style()->unpolish(runChip_);
        runChip_->style()->polish(runChip_);
    }
    if (stage_ == 1 || stage_ == 3 || stage_ == 4 || stage_ == 7)
        if (auto disclosure = workspace_->findChild<QToolButton *>("workspaceStageDisclosure")) disclosure->setChecked(true);
    const auto videoSelection = ModelSelection::state(project_);
    const auto videoFamily = videoSelection["family"].toString();
    const QMap<QString, QString> familyLabels{{"wan3", "Wan3"}, {"sd2.5", "SD2.5"}, {"h3", "H3"}};
    videoModelButton_->setText(videoSelection["status"] == "selected"
                                  ? "制作模型 · " + familyLabels.value(videoFamily)
                                  : "制作模型 · 选择");
    saveState_->setText(
        dirty_ ? "尚有未保存修改"
               : QString("REV %1 · 已保存到本机").arg(project_["revision"].toInt(), 3, 10, QChar('0')));
    for (int i = 0; i < nav_.size(); ++i) {
        nav_[i]->setChecked(i == stage_);
        nav_[i]->setIcon(Theme::icon(stageIconName(i),
            i == stage_ ? QColor("#D9CEFF") : QColor("#9EA2AE"), 16));
    }
    auto signature = QString::number(project_["revision"].toInt()) + "/" + QString::number(stage_);
    if (stage_ == 1 || stage_ == 3)
        signature += store_.storyboardImagesPaused() ? "/storyboard-images-paused" : "/storyboard-images-enabled";
    if (stage_ == 5 || stage_ == 6)
        signature += digest(jobs);
    if (stage_ == 8) {
        const auto latest = ProductionOverview::latestDirectorJob(jobs, s(project_, "id"));
        signature += digest(Object{{"id", latest["id"]}, {"status", latest["status"]},
            {"receipt", latest["receipt_check"]}, {"draft", latest["direction_active_draft"]},
            {"actions_count", latest["actions"].toArray().size()}, {"stage", latest["protected_seq"]}});
        Array stages;
        for (const auto &value : jobs) {
            const auto job = value.toObject();
            if (job["kind"] == "agent" && job["direction_active_draft"].isString())
                stages.append(Array{job["id"], job["direction_active_draft"], job["actions"].toArray().size(), job["protected_seq"]});
        }
        signature += digest(stages) + digest(Array{accountId});
        signature += digest(store_.media(s(project_, "id")));
    }
    if (stage_ == 5)
        signature += queueFilter_ + "/" + QString::number(store_.canvas(s(project_, "id"))["revision"].toInt());
    if (stage_ == 2)
        signature += digest(store_.media(s(project_, "id")));
    if (stage_ == 0) {
        if (!messages_ || force) {
            clearContent();
            renderChat();
        } else
            renderChat();
        return;
    }
    if (stage_ == 7 && canvas_ && !force) return;
    if (stage_ == 1) refreshVideoModelControls();
    if (!force && (signature == pageSignature_ || dirty_))
        return;
    pageSignature_ = signature;
    rendering_ = true;
    clearContent();
    switch (stage_) {
    case 1:
        renderDirection();
        break;
    case 2:
        renderAssets();
        break;
    case 3:
        renderShots();
        break;
    case 4:
        renderEdit();
        break;
    case 5:
        renderJobs();
        break;
    case 6:
        renderDelivery();
        break;
    case 7:
        renderCanvas();
        break;
    case 8:
        renderProductionOverview();
        break;
    default:
        break;
    }
    if(stage_!=7)contentLayout_->addStretch();
    rendering_ = false;
}
QWidget *Window::field(const QString &key, const QString &text, const QJsonValue &initial, bool multiline) {
    auto wrapper = new QWidget;
    auto layout = new QVBoxLayout(wrapper);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(7);
    layout->addWidget(label(text, "fieldLabel"));
    QWidget *editor;
    if (multiline) {
        auto edit = new QPlainTextEdit(initial.isObject() || initial.isArray()
                                          ? QString::fromUtf8(json(initial, true)) : initial.toString());
        edit->setProperty("structuredValue", initial.isObject() || initial.isArray());
        edit->setMinimumHeight(key == "source" ? 240 : 100);
        edit->setTabChangesFocus(true);
        connect(edit, &QPlainTextEdit::textChanged, this, [this] {
            if (!rendering_)
                dirty_ = true;
        });
        editor = edit;
    } else {
        auto edit = new QLineEdit(initial.isDouble() ? QString::number(initial.toDouble(), 'g', 12)
                                                     : initial.toString());
        connect(edit, &QLineEdit::textEdited, this, [this] {
            if (!rendering_)
                dirty_ = true;
        });
        editor = edit;
    }
    editor->setObjectName(key);
    editor->setAccessibleName(text);
    inputs_[key] = editor;
    layout->addWidget(editor);
    return wrapper;
}
QJsonValue Window::value(const QString &key) const {
    if (auto edit = qobject_cast<QPlainTextEdit *>(inputs_.value(key))) {
        const auto text = edit->toPlainText();
        if (edit->property("structuredValue").toBool()) {
            QJsonParseError error;
            const auto document = QJsonDocument::fromJson(text.toUtf8(), &error);
            if (error.error != QJsonParseError::NoError)
                throw Failure(edit->accessibleName() + " 的结构化内容格式无效，请修正后保存");
            return document.isArray() ? QJsonValue(document.array()) : QJsonValue(document.object());
        }
        return text;
    }
    if (auto edit = qobject_cast<QLineEdit *>(inputs_.value(key)))
        return edit->text();
    return {};
}
QWidget *Window::section(const QString &title) {
    auto frame = new QFrame;
    frame->setObjectName("panel");
    frame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    auto layout = new QVBoxLayout(frame);
    layout->setSizeConstraint(QLayout::SetMinimumSize);
    layout->setContentsMargins(22, 20, 22, 22);
    layout->setSpacing(16);
    layout->addWidget(label(title, "sectionTitle"));
    contentLayout_->addWidget(frame);
    return frame;
}
void Window::savePatch(const Object &patch, const QString &note) {
    auto previous = project_["revision"].toInt();
    project_ = store_.save(s(project_, "id"), previous, patch, note);
    undoVersions_ << previous;
    redoVersions_.clear();
    dirty_ = false;
    pageSignature_.clear();
    refreshProjects();
    refresh(true);
}
void Window::refreshVideoModelControls() {
    auto familyPicker = content_->findChild<QComboBox *>("videoModelFamily");
    auto routePicker = content_->findChild<QComboBox *>("videoModelRoute");
    if (!familyPicker || !routePicker) return;
    const auto models = engine_.canvasModels(store_);
    const auto selection = ModelSelection::state(project_);
    const auto chosenFamily = familyPicker->currentData().toString();
    const auto signature = digest(Object{{"models", models}, {"selection_id", selection["selection_id"]}, {"family", chosenFamily}});
    if (routePicker->property("catalogSignature").toString() == signature) return;
    const auto previousRoute = routePicker->property("routeFamily").toString() == chosenFamily
        ? routePicker->currentData().toString() : QString();
    const QSignalBlocker familyBlocker(familyPicker), routeBlocker(routePicker);
    bool hasH3 = chosenFamily == "h3" || selection["family"] == "h3";
    for (const auto &value : models)
        hasH3 = hasH3 || ModelSelection::familyForRoute(value.toObject()["id"].toString(), models) == "h3";
    const auto h3Index = familyPicker->findData(QString("h3"));
    if (hasH3 && h3Index < 0) familyPicker->addItem("H3", "h3");
    if (!hasH3 && h3Index >= 0) familyPicker->removeItem(h3Index);
    routePicker->clear();
    routePicker->addItem("稍后确定服务线路", "");
    for (const auto &value : models) {
        const auto model = value.toObject();
        if (model["output"] == "video" && ModelSelection::familyForRoute(model["id"].toString(), models) == chosenFamily)
            routePicker->addItem(Access::publicText(model["name"].toString()), model["id"].toString());
    }
    auto wanted = previousRoute;
    if (wanted.isEmpty() && chosenFamily == selection["family"].toString()) wanted = selection["route"].toString();
    routePicker->setCurrentIndex(qMax(0, routePicker->findData(wanted)));
    routePicker->setEnabled(!chosenFamily.isEmpty());
    routePicker->setProperty("routeFamily", chosenFamily);
    routePicker->setProperty("catalogSignature", signature);
}
void Window::renderDirection() {
    auto modelSection = section("制作模型");
    modelSection->setObjectName("videoModelSelection");
    auto modelLayout = qobject_cast<QVBoxLayout *>(modelSection->layout());
    const auto selection = ModelSelection::state(project_);
    const auto models = engine_.canvasModels(store_);
    auto familyPicker = new QComboBox;
    familyPicker->setObjectName("videoModelFamily");
    familyPicker->setAccessibleName("导演制作模型");
    familyPicker->addItem("选择制作模型", "");
    familyPicker->addItem("Wan3", "wan3");
    familyPicker->addItem("SD2.5", "sd2.5");
    bool hasH3 = selection["family"] == "h3";
    for (const auto &value : models)
        hasH3 = hasH3 || ModelSelection::familyForRoute(value.toObject()["id"].toString(), models) == "h3";
    if (hasH3) familyPicker->addItem("H3", "h3");
    auto routePicker = new QComboBox;
    routePicker->setObjectName("videoModelRoute");
    routePicker->setAccessibleName("视频服务线路");
    familyPicker->setCurrentIndex(qMax(0, familyPicker->findData(selection["family"].toString())));
    connect(familyPicker, &QComboBox::currentIndexChanged, this, &Window::refreshVideoModelControls);
    auto modelStatus = label(selection["status"] == "selected"
        ? "● 已锁定制作模型（切换后需复核受影响分镜）"
        : "○ 请先选定制作模型（原稿导入可先行）", "muted");
    modelStatus->setObjectName("videoModelStatus");
    modelStatus->setStyleSheet("color:#959BB0;font-size:11px;font-weight:500;");
    auto chooseModel = button("采用此模型", [this, familyPicker, routePicker, modelStatus] {
        if (familyPicker->currentData().toString().isEmpty()) throw Failure("请选择制作模型");
        project_ = ModelSelection::choose(store_, s(project_, "id"), project_["revision"].toInt(),
            familyPicker->currentData().toString(), routePicker->currentData().toString(), {{"actor", "user_interface"}});
        modelStatus->setText("● 制作模型已保存，后续设计与分镜编译将沿用当前选择。");
        if (!dirty_) refresh(true);
    }, true);
    chooseModel->setObjectName("chooseVideoModel");
    auto modelControls = new QHBoxLayout;
    modelControls->addWidget(familyPicker);
    modelControls->addWidget(routePicker, 1);
    modelControls->addWidget(chooseModel);
    modelLayout->addLayout(modelControls);
    modelLayout->addWidget(modelStatus);
    refreshVideoModelControls();
    const auto inputMode = store_.storyboardInputState(project_);
    auto storyboardMode = new QComboBox;
    storyboardMode->setObjectName("storyboardControlMode");
    storyboardMode->setAccessibleName("分镜控制方式");
    storyboardMode->addItem("图文分镜", "required");
    storyboardMode->addItem("提示词控制", "prompt_only");
    storyboardMode->setCurrentIndex(storyboardMode->findData(inputMode.value("project_mode").toString()));
    auto inputStatus = label(store_.storyboardImagesPaused()
        ? inputMode.value("message").toString()
        : inputMode.value("mode") == "prompt_only"
        ? "● 当前：提示词控制模式（沿文字摄影与动作设计直接排产）"
        : "● 当前：图文分镜模式", "muted");
    inputStatus->setObjectName("storyboardControlStatus");
    inputStatus->setStyleSheet("color:#959BB0;font-size:11px;font-weight:500;");
    auto confirmInputMode = button("确认分镜控制", [this, storyboardMode, inputStatus] {
        const auto mode = storyboardMode->currentData().toString();
        const auto revision = project_.value("revision").toInt(); const auto pid = project_.value("id").toString();
        QDialog dialog(this); dialog.setObjectName("storyboardControlDialog"); dialog.setWindowTitle("分镜控制"); dialog.resize(500, 260);
        if (Access::offlineTest()) dialog.setAttribute(Qt::WA_ShowWithoutActivating);
        auto layout = new QVBoxLayout(&dialog); layout->setContentsMargins(24,24,24,20);
        auto message = new QLabel(mode == "prompt_only"
            ? "本项目改用提示词控制，视频制作沿已保存的摄影、动作、空间与声音设计执行。分镜图留待后续处理。资产核验、导演设计审查、试片许可和实际声画验收继续分别执行。现有分镜及原始审查完整保留。"
            : "本项目采用图文分镜流程，制作视频前核对当前采用分镜及实际图像审查。现有资产、设计和审查记录完整保留。");
        message->setWordWrap(true); layout->addWidget(message);
        auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel); layout->addWidget(buttons);
        buttons->button(QDialogButtonBox::Ok)->setText("确认选择"); buttons->button(QDialogButtonBox::Ok)->setObjectName("storyboardControlConfirm");
        buttons->button(QDialogButtonBox::Cancel)->setText("取消");
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        project_ = store_.setStoryboardMode(pid, revision, mode,
            mode == "prompt_only" ? "用户在项目设置确认提示词控制，分镜图待后续处理" : "用户在项目设置确认图文分镜流程", StoryboardModeActor::UserInterface);
        inputStatus->setText(store_.storyboardImagesPaused() ? store_.storyboardImagePolicy().value("message").toString()
            : mode == "prompt_only" ? "提示词控制已保存。受影响的设计与生成正文需要按当前选择复核。" : "图文分镜控制已保存。受影响的设计与输入需要复核。");
        if (!dirty_) refresh(true);
    });
    confirmInputMode->setObjectName("chooseStoryboardControl");
    auto inputControls = new QHBoxLayout; inputControls->addWidget(new QLabel("分镜控制")); inputControls->addWidget(storyboardMode,1); inputControls->addWidget(confirmInputMode);
    modelLayout->addLayout(inputControls); modelLayout->addWidget(inputStatus);
    auto imagePolicyStatus = label(store_.storyboardImagePolicy().value("label").toString(), "overline");
    imagePolicyStatus->setObjectName("storyboardImagePolicyStatus");
    auto toggleImagePolicy = new QPushButton(store_.storyboardImagesPaused() ? "恢复分镜制图" : "暂停分镜制图");
    toggleImagePolicy->setObjectName("toggleStoryboardImagePolicy");
    connect(toggleImagePolicy, &QPushButton::clicked, this, [this, toggleImagePolicy, imagePolicyStatus, inputStatus] {
        const bool paused = !store_.storyboardImagesPaused();
        store_.setStoryboardImagesPaused(paused, paused ? "用户在项目设置暂停应用分镜制图" : "用户在项目设置恢复应用分镜制图");
        imagePolicyStatus->setText(store_.storyboardImagePolicy().value("label").toString());
        toggleImagePolicy->setText(paused ? "恢复分镜制图" : "暂停分镜制图");
        inputStatus->setText(store_.storyboardImagePolicy().value("message").toString());
    });
    auto imagePolicyControls = new QHBoxLayout;
    imagePolicyControls->addWidget(new QLabel("应用制作策略"));
    imagePolicyControls->addWidget(imagePolicyStatus, 1);
    imagePolicyControls->addWidget(toggleImagePolicy);
    modelLayout->addLayout(imagePolicyControls);
    auto source = section("原稿");
    auto sourceLayout = qobject_cast<QVBoxLayout *>(source->layout());
    auto row = new QHBoxLayout;
    row->addWidget(field("title", "项目名称", project_["title"]));
    row->addWidget(button("导入剧本", [this] {
        auto file = QFileDialog::getOpenFileName(this, "导入原稿", {}, "剧本 (*.txt *.md)");
        if (file.isEmpty())
            return;
        auto bytes = readBytes(file);
        if (bytes.size() > 300000)
            throw Failure("原稿需小于 300 KB");
        qobject_cast<QPlainTextEdit *>(inputs_["source"])->setPlainText(QString::fromUtf8(bytes));
        dirty_ = true;
    }));
    sourceLayout->addLayout(row);
    sourceLayout->addWidget(field("source", "剧本原文", project_["source"], true));
    auto specs = section("制作规格");
    auto grid = new QGridLayout;
    auto spec = project_["spec"].toObject();
    const QStringList keys = {"kind", "width", "height", "fps", "targetDuration"},
                      names = {"作品形态", "宽度 / px", "高度 / px", "帧率", "目标时长 / 秒"};
    for (int i = 0; i < keys.size(); ++i)
        grid->addWidget(field(keys[i], names[i], spec[keys[i]]), i / 3, i % 3);
    qobject_cast<QVBoxLayout *>(specs->layout())->addLayout(grid);
    auto tabs = new QTabWidget;
    tabs->setObjectName("directionTabs");
    auto analysis = new QWidget;
    auto ag = new QGridLayout(analysis);
    auto data = project_["analysis"].toObject();
    QStringList ak = {"structure", "theme",     "characters", "relationships", "scenes",
                      "world",     "spacetime", "visual",     "sound",         "emotion"},
                an = {"故事结构", "主题与支点", "人物任务与知情", "人物关系", "场次目标",
                      "世界规则", "时间与空间", "视觉线索",       "声音线索", "情绪曲线与节点"};
    for (int i = 0; i < ak.size(); ++i)
        ag->addWidget(field("analysis-" + ak[i], an[i], data[ak[i]], true), i / 2, i % 2);
    tabs->addTab(analysis, "剧本解析");
    auto bible = new QWidget;
    auto bg = new QVBoxLayout(bible);
    auto b = project_["bible"].toObject();
    bg->addWidget(field("bible-visual", "摄影、光色与材质", b["visual"], true));
    bg->addWidget(field("bible-space", "空间与轴线", b["space"], true));
    bg->addWidget(field("bible-sound", "声音与人物音色", b["sound"], true));
    tabs->addTab(bible, "全片创作基准");
    if (!b["dialogue"].toArray().isEmpty() || !b["generation_groups"].toArray().isEmpty()) {
        auto execution = new QWidget;
        auto layout = new QVBoxLayout(execution);
        auto document = new QTextBrowser;
        document->setObjectName("directorExecution");
        document->setOpenLinks(false);
        document->setMinimumHeight(500);
        document->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        auto escaped = [](const QJsonValue &value) { return Access::publicText(value.toVariant().toString()).toHtmlEscaped(); };
        QString html = "<h2>对白与时间</h2>";
        for (const auto &value : b["dialogue"].toArray()) {
            const auto line = value.toObject();
            html += "<h3>" + escaped(line["id"]) + " · " + escaped(line["speaker"]) + " · " +
                    escaped(line["start"]) + "–" + escaped(line["end"]) + " 秒</h3><p>" +
                    escaped(line["zh"]).replace('\n', "<br>") + "</p><p>" + escaped(line["en"]) + "</p>";
        }
        html += "<h2>情绪与声音节点</h2>";
        for (const auto &value : b["emotion_table"].toArray()) {
            const auto node = value.toObject();
            html += "<p><b>" + escaped(node["range"]) + " 秒 · " + escaped(node["beat"]) + "</b><br>强度 " +
                    escaped(node["intensity"]) + " · " + escaped(node["sound"]) + "</p>";
        }
        html += "<h2>制作分组与实际输入</h2>";
        for (const auto &value : b["generation_groups"].toArray()) {
            const auto group = value.toObject();
            html += "<h3>" + escaped(group["id"]) + " · " + escaped(group["start"]) + "–" + escaped(group["end"]) +
                    " 秒</h3><p>" + escaped(group["reason"]) + "</p><p>" + escaped(group["reference_policy"]) +
                    "</p><p>" + escaped(group["prompt"]).replace('\n', "<br>") + "</p>";
        }
        document->setHtml(html);
        layout->addWidget(document);
        layout->addWidget(button("在导演对话中修改执行内容", [this] {
            if (dirty_) throw Failure("请先保存当前导演表单");
            showStage(0);
            composer_->appendPlainText("修改当前已保存的对白、节奏或制作分组，");
            composer_->setFocus();
        }), 0, Qt::AlignLeft);
        tabs->addTab(execution, "对白、节奏与制作分组");
    }
    tabs->setCurrentIndex(qMin(directionTab_, tabs->count() - 1));
    connect(tabs, &QTabWidget::currentChanged, this, [this](int index) {
        if (index >= 0) directionTab_ = index;
    });
    contentLayout_->addWidget(tabs);
    auto save = button(
        "保存导演记录",
        [this, ak] {
            auto spec = project_["spec"].toObject();
            spec["kind"] = value("kind");
            for (const auto &key : {"width", "height", "fps", "targetDuration"}) {
                bool ok = false;
                double n = value(key).toString().toDouble(&ok);
                if (!ok)
                    throw Failure("制作规格需要有效数值");
                spec[key] = n;
            }
            auto analysis = project_["analysis"].toObject();
            for (const auto &key : ak)
                analysis[key] = value("analysis-" + key);
            auto bible = project_["bible"].toObject();
            for (const auto &key : {"visual", "space", "sound"})
                bible[key] = value("bible-" + QString(key));
            savePatch({{"title", value("title")},
                       {"source", value("source")},
                       {"spec", spec},
                       {"analysis", analysis},
                       {"bible", bible}},
                      "编辑原稿与导演设计");
        },
        true);
    save->setObjectName("saveDirection");
    contentLayout_->addWidget(save, 0, Qt::AlignRight);
    for (const auto &pair :
         QList<QPair<QString, QString>>{{"facts", "事实与提案"}, {"scenes", "整场导演设计"}}) {
        auto frame = section(pair.second);
        auto layout = qobject_cast<QVBoxLayout *>(frame->layout());
        for (const auto &v : project_[pair.first].toArray()) {
            auto object = v.toObject();
            auto text = object["title"].toString(object["text"].toString());
            layout->addWidget(button(object["id"].toString() + "   " + text.left(100), [this, pair, object] {
                if (dirty_)
                    throw Failure("请先保存当前导演表单");
                editObject(pair.first, object);
            }));
        }
        layout->addWidget(button("＋ 添加记录", [this, pair] {
            if (dirty_)
                throw Failure("请先保存当前导演表单");
            editObject(pair.first);
        }));
    }
}
void Window::renderChat() {
    if (!messages_) {
        chatWelcome_ = new QWidget;
        auto welcome = new QVBoxLayout(chatWelcome_);
        welcome->setContentsMargins(32, 24, 24, 20);
        welcome->setSpacing(14);
        welcome->addStretch(1);
        const bool hasScript = !s(project_, "source").trimmed().isEmpty();
        welcome->addWidget(label(hasScript ? "从这份剧本继续" : "想做一部什么作品？", "hero"));
        welcome->addWidget(label(hasScript
            ? "项目已保存原稿。可以直接提出改编要求，或打开已有分镜继续制作。"
            : "描述你想拍的画面，或拖入剧本、参考图和需要处理的文件。", "muted"));
        auto links = new QHBoxLayout;
        links->setSpacing(8);
        auto start = button("写下需求", [this] { composer_->setFocus(Qt::OtherFocusReason); });
        start->setObjectName("welcomeCompose");
        start->setFixedHeight(34);
        links->addWidget(start);
        auto wfLaunch = button("⚡ 打开 2D 工作流编排台", [this] { openWorkflowStudio(); });
        wfLaunch->setFixedHeight(34);
        links->addWidget(wfLaunch);
        auto scriptBtn = button(hasScript ? "打开项目剧本" : "导入剧本", [this] {
            if (!s(project_, "source").trimmed().isEmpty()) { showStage(1); return; }
            auto file = QFileDialog::getOpenFileName(this, "导入原稿", {}, "剧本 (*.txt *.md)");
            if (file.isEmpty())
                return;
            auto bytes = readBytes(file);
            if (bytes.size() > 300000)
                throw Failure("原稿需小于 300 KB");
            savePatch({{"source", QString::fromUtf8(bytes)}}, "导入剧本原文");
            composer_->setFocus();
        });
        scriptBtn->setFixedHeight(34);
        links->addWidget(scriptBtn);
        auto computeBtn = button("🔌 配置本机 / 在线算力", [this] {
            ProviderSettingsDialog dialog(store_, this);
            dialog.exec();
            renderRail();
        });
        computeBtn->setFixedHeight(34);
        links->addWidget(computeBtn);
        links->addStretch();
        welcome->addLayout(links);

        // One-click starter prompt chips so new users never face a blank screen.
        // Stacked vertically so long prompts never force horizontal scrolling at narrow widths.
        auto promptCol = new QVBoxLayout;
        promptCol->setSpacing(6);
        for (const auto &promptText : QStringList{
                 "帮我拆解一个 15 秒霓虹科幻预告片并生成分镜清单",
                 "为当前主角生成角色四视图与跨镜一致性设定锚点",
                 "核查当前项目还缺哪些环节，并直接给出下一步排产方案"}) {
            auto *chip = button("↗ " + promptText, [this, promptText] {
                composer_->setPlainText(promptText);
                composer_->setFocus(Qt::OtherFocusReason);
            });
            chip->setProperty("chip", true);
            chip->setFixedHeight(30);
            chip->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
            promptCol->addWidget(chip, 0, Qt::AlignLeft);
        }
        welcome->addLayout(promptCol);
        welcome->addStretch(2);
        contentLayout_->addWidget(chatWelcome_);
        auto chatView = new DirectorChatView([this] {
            if (!messages_ || stage_ != 0 || root_->currentWidget() != workspace_) return;
            chatSignature_.clear();
            renderChat();
        });
        messages_ = chatView;
        chatHtmlCache_.clear();
        chatSignature_.clear();
        chatChunkKeys_.clear();
        chatChunkStarts_.clear();
        auto chatFont = QApplication::font();
        chatFont.setPixelSize(15);
        messages_->setFont(chatFont);
        messages_->document()->setDefaultFont(chatFont);
        messages_->document()->setUseDesignMetrics(true);
        messages_->document()->setDocumentMargin(chatInset);
        messages_->setOpenLinks(false);
        messages_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        messages_->setMinimumHeight(220);
        messages_->setMaximumWidth(chatColumnWidth);
        messages_->document()->setDefaultStyleSheet(Theme::chatDocumentCss());
        auto chatWrap = new QWidget;
        auto chatLayout = new QHBoxLayout(chatWrap);
        chatLayout->setContentsMargins(0, 0, 0, 0);
        chatLayout->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        auto chatColumn = new QWidget;
        chatColumn->setMaximumWidth(chatColumnWidth);
        auto columnLayout = new QVBoxLayout(chatColumn);
        columnLayout->setContentsMargins(0, 0, 0, 0);
        columnLayout->setSpacing(6);
        columnLayout->addWidget(messages_, 1);
        chatView->bindLivePanel(new DirectorActivityPanel([this, chatView] {
            if (messages_ != chatView) return;
            chatSignature_.clear();
            renderChat();
        }), columnLayout);
        chatLayout->addWidget(chatColumn, 1);
        contentLayout_->addWidget(chatWrap, 1);
        connect(messages_, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
            guard([&] {
                if (url.scheme() == "stage")
                    showStage(url.path().toInt());
                else if (url.scheme() == "workspace-approval") {
                    const auto parts = url.path().split('/');
                    if (parts.size() != 2) return;
                    const auto job = store_.job(parts.first());
                    const auto approval = job["workspace_approval"].toObject();
                    const auto owner = store_.setting("canvas-session").value("account_id");
                    if (job["project"] != project_["id"] || owner.toString().isEmpty() ||
                        job["protected_account_id"] != owner || approval["state"] != "waiting" || approval["id"] != parts.last()) return;
                    const auto operation = approval["replaces"].toBool()
                        ? QString("替换已有文档。原文档会保留为备份。") : QString("将项目文档保存为新文件。");
                    const auto destination = QDir(s(approval, "directory")).filePath(s(approval, "filename"));
                    QMessageBox dialog(QMessageBox::Question, "批准文件操作", operation, QMessageBox::NoButton, this);
                    dialog.setTextFormat(Qt::PlainText);
                    dialog.setInformativeText(QDir::toNativeSeparators(destination));
                    const auto allow = dialog.addButton("批准一次", QMessageBox::AcceptRole);
                    const auto deny = dialog.addButton("拒绝", QMessageBox::DestructiveRole);
                    dialog.addButton("稍后处理", QMessageBox::RejectRole);
                    dialog.exec();
                    if (dialog.clickedButton() == allow || dialog.clickedButton() == deny) {
                        engine_.resolveWorkspacePermission(s(project_, "id"), parts.first(), parts.last(), dialog.clickedButton() == allow);
                        refresh();
                    }
                }
                else if (url.scheme() == "director-receipt" || url.scheme() == "director-resume") {
                    const auto job = store_.job(url.path());
                    const bool resume = url.scheme() == "director-resume";
                    const bool workspacePending = UnifiedAgent::hasPendingStart(job) || UnifiedAgent::hasPendingModel(job);
                    const bool productionPending = ProductionOverview::hasUnfinishedVideoTurn(job);
                    if (job["project"] != project_["id"] || !runningAgent_.isEmpty() ||
                        !(ProductionOverview::hasOriginalPending(job) || (resume && (workspacePending || productionPending)))) return;
                    const auto owner = store_.setting("canvas-session")["account_id"].toString();
                    if (resume && (!(workspacePending || productionPending || ProductionOverview::hasVerifiedOriginal(job)) ||
                        owner.isEmpty() || job["protected_account_id"] != owner)) return;
                    engine_.resume(url.path(), !resume);
                    refresh();
                }
                else if (url.scheme() == "video-continuation") {
                    refreshProductionCatalog(s(project_, "id"));
                }
                else if (url.scheme() == "director-check-scope") {
                    if (!composer_->toPlainText().trimmed().isEmpty() || !attachments_.isEmpty()) {
                        composer_->setFocus();
                        statusBar()->showMessage("输入框里还有草稿。可先发送或保存草稿。", 5000);
                        return;
                    }
                    composer_->setPlainText("请核对我刚确认的这一批和当前项目设置。能安全续行就沿用原任务。只有范围或费用真的发生变化时，再给我需要确认的内容。");
                    sendMessage();
                }
                else if (url.scheme() == "director-account") {
                    if (url.path().isEmpty() || url.path() == "open") account();
                    else {
                        const auto job = store_.job(url.path());
                        const auto owner = store_.setting("canvas-session").value("account_id").toString();
                        if (!owner.isEmpty() && job.value("project") == project_.value("id") &&
                            job.value("protected_account_id") == owner && UnifiedAgent::needsAccountCheck(job))
                            showProjectAccount(url.path());
                    }
                }
                else if (url.scheme() == "director-cancel-followup") {
                    const auto job = store_.job(url.path());
                    if (job["project"] == project_["id"] && job["status"] == "queued" &&
                        job["payload"].toObject()["followup_to"].isString() &&
                        (!Engine::managedDirector(store_, job) || job["protected_account_id"] == store_.setting("canvas-session")["account_id"]))
                        engine_.cancel(url.path());
                }
                else if (url.scheme() == "director-discuss-media") {
                    referToDirector("media", store_.medium(url.path(), s(project_, "id")));
                }
                else if (url.scheme() == "director-export-video" || url.scheme() == "director-export-package") {
                    const auto task = store_.job(url.path());
                    const auto path = exportFile(store_, task, url.scheme() == "director-export-package" ? "package" : "video");
                    if (task["project"] == project_["id"] && !path.isEmpty()) {
                        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
                    } else {
                        statusBar()->showMessage("本机已找不到这份导出，请在当前项目重新导出。", 7000);
                    }
                }
                else if (url.scheme() == "queue-job") {
                    revealProjectCard("jobs", url.path());
                }
                else if (url.scheme() == "job") {
                    auto j = store_.job(url.path());
                    if (j["project"] != project_["id"]) return;
                    QDialog dialog(this);
                    dialog.setWindowTitle("工具执行记录");
                    dialog.resize(850, 650);
                    auto l = new QVBoxLayout(&dialog);
                    auto view = new QPlainTextEdit(QString::fromUtf8(json(Access::developerTools()?Access::publicValue(j):Access::publicJob(j), true)));
                    view->setReadOnly(true);
                    l->addWidget(view);
                    dialog.exec();
                } else if (url.scheme() == "media")
                    reviewMedia(url.path(), true);
            });
        });
    }
    const auto &jobs = refreshedJobs_;
    Object activeJob;
    for (const auto &value : jobs) {
        const auto job = value.toObject();
        if (job["kind"] != "agent" || (job["status"] != "queued" && job["status"] != "running")) continue;
        activeJob = job;
        if (job["status"] == "running") break;
    }
    const auto activeRun = s(activeJob, "id");
    showDirectorActivity(messages_, budgetCheck_ ? "正在连接导演" : directorActivity(activeJob), activeJob);
    const auto trialConfirmations = store_.directionTrialConfirmations(project_["id"].toString());
    const auto videoProposals = VideoSubmission::proposals(store_, project_["id"].toString());
    const auto continuations = pendingProductionContinuations_.value(s(project_, "id"));
    const auto mediaRows = store_.media(s(project_, "id"));
    auto signature = digest(Object{{"jobs", jobs}, {"trial_confirmations", trialConfirmations},
        {"video_proposals", videoProposals}, {"production_continuations", continuations},
        {"session", store_.setting("canvas-session").value("identity_epoch")}, {"catalog_retry_failed", productionCatalogRecoveryFailed_},
        {"reviews", project_["reviews"]}, {"media", mediaRows}});
    if (signature == chatSignature_)
        return;
    chatSignature_ = signature;
    QHash<QString, Array> filesByRun;
    QHash<QString, Object> mediaById;
    for (const auto &value : mediaRows) {
        const auto file = value.toObject();
        mediaById.insert(s(file, "id"), file);
        const auto run = s(file, "workspace_run");
        if (!run.isEmpty()) filesByRun[run].append(file);
    }
    QHash<QString, QString> mediaPaths;
    const auto localPath = [&](const QString &id) {
        if (!mediaPaths.contains(id)) {
            QString path;
            if (mediaById.contains(id))
                try { path = store_.localMediaPath(mediaById.value(id)); } catch (const Failure &) {}
            mediaPaths.insert(id, path);
        }
        return mediaPaths.value(id);
    };
    QList<Object> agents;
    QMap<QString, Object> jobsById;
    for (const auto &value : jobs) {
        auto job = value.toObject();
        jobsById[s(job, "id")] = job;
    }
    for (const auto &v : jobs)
        if (v.toObject()["kind"] == "agent")
            agents.prepend(v.toObject());
    std::stable_sort(agents.begin(), agents.end(), [](const Object &a, const Object &b) {
        return a["created"].toDouble() < b["created"].toDouble();
    });
    auto chatView = static_cast<DirectorChatView *>(messages_);
    QMap<QString, ActivityTrace> traces;
    for (const auto &agent : agents) {
        if (agent["id"] == activeRun) continue;
        auto trace = directorTrace(agent);
        if (!trace.rows.isEmpty()) traces.insert(s(agent, "id"), std::move(trace));
    }
    chatView->setActivityTraces(std::move(traces));
    const bool hasProduction = std::any_of(jobs.begin(), jobs.end(), [](const QJsonValue &v) {
        const auto kind = v.toObject()["kind"];
        return kind == "generation" || kind == "export";
    });
    const bool showHistory = !agents.isEmpty() || !trialConfirmations.isEmpty() || hasProduction;
    chatWelcome_->setVisible(!showHistory);
    messages_->setVisible(showHistory);
    const auto turnLinks = ProductionOverview::directorJobLinks(jobs, s(project_, "id"));
    QSet<QString> linkedJobIds;
    for (auto it = turnLinks.cbegin(); it != turnLinks.cend(); ++it)
        for (const auto &id : it.value()) linkedJobIds.insert(id);
    QString html;
    QStringList chunkKeys, chunkHtml;
    for (const auto &j : agents) {
        auto key = digest(j);
        const auto files = filesByRun.value(s(j, "id"));
        if (!files.isEmpty()) key += digest(files);
        for (const auto &v : files) key += localPath(s(v.toObject(), "id")).isEmpty() ? '-' : '+';
        const auto thinkingHtml = chatView->thinkingHtml(s(j, "id"));
        const auto liveHtml = chatView->liveHtml(s(j, "id"));
        if (!thinkingHtml.isEmpty()) key += digest(Array{thinkingHtml});
        if (!liveHtml.isEmpty()) key += digest(Array{liveHtml});
        const auto linked = turnLinks.value(s(j, "id"));
        for (const auto &target : linked) {
            const auto task = jobsById.value(target);
            key += digest(task);
            if (task["kind"] == "export") {
                key += exportFile(store_, task, "video").isEmpty() ? '-' : '+';
                key += exportFile(store_, task, "package").isEmpty() ? '-' : '+';
            }
            for (const auto &entry : task["result"].toObject()["media"].toArray()) {
                const auto id = s(entry.toObject(), "id");
                key += localPath(id).isEmpty() ? '-' : '+';
                if (chatView->thumbnailSize(id).isValid()) key += id;
            }
        }
        chunkKeys.append(key);
        auto cached = chatHtmlCache_.value(s(j, "id"));
        if (cached.first == key) {
            chunkHtml.append(cached.second);
            continue;
        }
        html.clear();
        auto payload = j["payload"].toObject();
        const auto requestText = payload["text"].toString();
        const QFontMetricsF requestMetrics(messages_->document()->defaultFont());
        qreal lineWidth = 0;
        for (const auto &line : requestText.split('\n'))
            lineWidth = qMax(lineWidth, requestMetrics.horizontalAdvance(line));
        const int bubbleWidth = qBound(48, qCeil(lineWidth) + 32, 548);
        html += QString("<table width='100%' cellspacing='0' cellpadding='0'><tr><td></td><td width='%1' ").arg(bubbleWidth) +
                QString("style='background:%1;padding:11px 13px 9px;border:0'>"
                        "<p style='margin-top:0;margin-bottom:0;line-height:100%;font-size:15px'>").arg(userBubbleFill) +
                escaped(requestText).replace('\n', "<br>") + "</p></td></tr></table><br>";
        for (auto attachment : payload["attachments"].toArray()) {
            const auto media = store_.medium(attachment.toString(), s(project_, "id"));
            html += "<p><a href='media:" + escaped(attachment.toString()) + "'>附件 · " +
                    escaped(media["name"].toString()) + " ↗</a></p>";
        }
        const auto reference = payload.value("director_reference").toObject();
        if (!reference.isEmpty()) html += "<p>引用 · " + escaped(s(reference, "title")) + "</p>";
        if (payload.value("followup_to").isString() && j["status"] == "queued") {
            const auto session = store_.setting("canvas-session");
            if (Engine::managedDirector(store_, j) && (j["protected_account_id"] != session["account_id"] ||
                j["protected_identity_epoch"] != session["identity_epoch"]))
                html += "<p>这条补充随原登录会话保存。 <a href='director-account:open'>查看账号</a></p>";
            else html += "<p>补充已排队 · <a href='director-cancel-followup:" + escaped(s(j, "id")) + "'>撤回</a></p>";
        }
        const auto createdMs = qint64(j["created"].toDouble());
        const auto createdText = createdMs > 0
            ? QDateTime::fromMSecsSinceEpoch(createdMs).toString("MM-dd HH:mm") : QString();
        html += "<p style='font-size:11px;color:#767A87;margin-top:6px;margin-bottom:8px'>"
                "<span style='color:#C6B7FF'>导演</span> · 通用导演系统" +
                (createdText.isEmpty() ? QString() : " · " + createdText) + "</p>";
        html += thinkingHtml + liveHtml;
        auto summary = Access::publicText(j["result"].toObject()["summary"].isString()
            ? ProductionOverview::directorSummary(j) : j["partial_text"].toString()).trimmed();
        const auto replies = ProductionOverview::directorReplies(j);
        for (const auto &text : replies) html += markdown(Access::publicText(text));
        if (replies.contains(summary)) summary.clear();
        if (!replies.isEmpty() && summary.endsWith("\n\n" + replies.last()))
            summary.chop(2 + replies.last().size());
        if (!replies.isEmpty() && summary.startsWith(replies.last() + "\n\n"))
            summary.remove(0, replies.last().size() + 2);
        if (!summary.isEmpty())
            html += markdown(summary);
        const auto receiptCheck = j["receipt_check"].toObject();
        if (receiptCheck["status"] == "checking")
            html += "<p style='font-size:12px;color:#8F93A0'>正在核对原导演回执…</p>";
        else if (receiptCheck["message"].isString())
            html += "<p style='font-size:12px;color:#8F93A0'>" + escaped(receiptCheck["message"].toString()) + "</p>";
        for (const auto &value : files) {
            const auto file = value.toObject();
            const auto id = s(file, "id"), name = escaped(s(file, "name"));
            html += localPath(id).isEmpty() ? "<p>" + name + " · 本机文件缺失</p>" :
                "<p><a href='media:" + escaped(id) + "'>" + name + " · 查看文件 ↗</a></p>";
        }
        int ready = 0, running = 0, queued = 0, failed = 0, stopped = 0, toCheck = 0;
        QString productionHtml;
        for (const auto &target : linked) {
            const auto task = jobsById.value(target);
            const auto kind = s(task, "kind"), state = s(task, "status");
            const auto item = task["payload"].toObject()["plan"].toObject()["target_context"].toObject()["item"].toObject();
            const auto title = item["title"].toString();
            const auto itemId = s(item, "id");
            const auto taskLabel = title.isEmpty() ? displayJobKind(kind) : (itemId.isEmpty() ? title : itemId + " · " + title);
            QString output;
            bool available = false, missing = false;
            if (kind == "export" && state == "succeeded") {
                if (!exportFile(store_, task, "video").isEmpty()) {
                    const auto label = task["result"].toObject()["video"] == "final.mp4" ? "播放成片" : "播放审看版";
                    output += "<p><a href='director-export-video:" + escaped(target) + "'>" + label + " ↗</a></p>";
                    available = true;
                } else missing = true;
                if (!exportFile(store_, task, "package").isEmpty())
                    output += "<p><a href='director-export-package:" + escaped(target) + "'>打开交付包 ↗</a></p>";
                else if (task["result"].toObject()["package"].isString()) missing = true;
            }
            for (const auto &value : task["result"].toObject()["media"].toArray()) {
                const auto entry = value.toObject();
                const auto mid = s(entry, "id");
                const auto media = mediaById.value(mid);
                const auto name = escaped(Access::publicText(s(media.isEmpty() ? entry : media, "name")));
                const auto path = localPath(mid);
                if (path.isEmpty()) {
                    missing = true;
                    output += "<p>" + name + (entry["kind"] == "image" ? " · 本机原图缺失</p>" : " · 本机文件缺失</p>");
                    continue;
                }
                available = true;
                output += "<p style='line-height:100%;margin-top:8px;margin-bottom:8px'><a href='media:" + escaped(mid) + "'>";
                if (media["kind"] == "image") {
                    const auto size = chatView->thumbnailSize(mid);
                    if (size.isValid()) {
                        output += QString("<img src='%1' width='%2' height='%3'><br>")
                                    .arg(escaped("thumb:" + mid)).arg(size.width()).arg(size.height());
                    } else chatView->loadThumbnail(mid, path);
                }
                const QString action = media["kind"] == "video" ? "播放视频" : media["kind"] == "image" ? "查看原图" :
                    media["kind"] == "audio" ? "试听" : "查看文件";
                output += name + " · " + action + " ↗</a>  <a href='director-discuss-media:" + escaped(mid) + "'>带入对话</a></p>";
            }
            QString label = displayStatus(state);
            if (kind == "generation" || kind == "export") {
                if (state == "queued") ++queued;
                else if (state == "running") ++running;
                else if (state == "failed") ++failed;
                else if (state == "cancelled") ++stopped;
                else if (state == "succeeded" && available && !missing) { ++ready; label = "已交付"; }
                else { ++toCheck; label = state == "succeeded" ? "本机交付文件待核对" : "结果待核对"; }
            }
            productionHtml += "<p><a href='queue-job:" + escaped(target) + "'>" + escaped(Access::publicText(taskLabel)) +
                " · " + escaped(label) + " ↗</a></p>" + output;
        }
        QStringList counts;
        const auto count = [&](int n, const QString &label) { if (n) counts << QString("%1 项%2").arg(n).arg(label); };
        count(ready, "已交付"); count(running, "执行中"); count(queued, "排队中");
        count(failed, "失败"); count(stopped, "已停止"); count(toCheck, "待核对");
        if (!counts.isEmpty()) html += "<p style='color:#C6B7FF'><b>本次制作</b>　" + counts.join(" · ") + "</p>";
        html += productionHtml;
        if (!j["error"].toString().isEmpty())
            html += "<p style='color:#A7AAB5'>" + escaped(j["error"].toString()) + "</p>";
        QString receiptAction;
        const auto approval = j["workspace_approval"].toObject();
        const bool awaiting = approval["state"] == "waiting" && j["status"] == "unknown";
        if (awaiting) {
            const auto owner = store_.setting("canvas-session").value("account_id");
            if (!owner.toString().isEmpty() && j["protected_account_id"] == owner) {
                const auto operation = approval["replaces"].toBool() ? QString("替换") : QString("保存");
                html += "<p style='color:#F0B65A'>" + operation + "「" + escaped(s(approval, "filename")) +
                    "」 · <a href='workspace-approval:" + escaped(s(j, "id")) + "/" + escaped(s(approval, "id")) +
                    "'>查看并决定 ↗</a></p>";
            }
        } else if (UnifiedAgent::needsAccountCheck(j)) {
            receiptAction = " <a href='director-account:" + escaped(s(j, "id")) + "'>核对制作授权并继续 ↗</a>";
        } else if (ProductionOverview::hasUnfinishedVideoTurn(j) ||
                   ((UnifiedAgent::hasPendingModel(j) || UnifiedAgent::hasPendingStart(j)) &&
                    QStringList{"unknown", "failed", "cancelled"}.contains(s(j, "status")))) {
            receiptAction = " <a href='director-resume:" + escaped(s(j, "id")) + "'>继续原任务 ↗</a>";
        } else if (ProductionOverview::hasOriginalPending(j) && QStringList{"unknown", "failed", "cancelled"}.contains(s(j, "status"))) {
            if (ProductionOverview::hasVerifiedOriginal(j))
                receiptAction = " <a href='director-resume:" + escaped(s(j, "id")) + "'>继续原任务 ↗</a>";
            else receiptAction = " <a href='director-receipt:" + escaped(s(j, "id")) + "'>核对原回执 ↗</a>";
        }
        const auto deliveryProblem = j["delivery_media_attention"].toObject();
        if (!deliveryProblem.isEmpty()) {
            const auto taskId = s(deliveryProblem, "job_id");
            const auto task = jobsById.value(taskId);
            const auto status = s(deliveryProblem, "status");
            html += "<p>原任务待核对 · " + escaped(status == "missing_media" ? "本机片源缺失" :
                status == "missing" ? "本机任务记录缺失" : status == "export_snapshot_stale" ? "导出后项目已修改" :
                status == "export_files_unverified" ? "审看版文件待核对" : displayStatus(status));
            if (!task.isEmpty()) html += " · <a href='job:" + escaped(taskId) + "'>查看原任务 ↗</a>";
            html += "</p>";
        }
        const auto remainingVideo = j["result"].toObject()["video_work_remaining"].toObject();
        if (j["status"] == "succeeded" && !remainingVideo.isEmpty())
            html += "<p class='receipt'>" + escaped(remainingVideo["line"].toString()) + "</p>";
        const auto outcome = ProductionOverview::directorOutcomeLabel(j);
        auto status = awaiting ? QString("等待权限确认") : outcome.isEmpty() ? displayStatus(s(j, "status")) : outcome;
        html += "<p style='font-size:11px;color:#8F93A0'>" + status +
                "  ·  <span style='font-family:Consolas;font-size:10px;color:#6F7380'>" + escaped(s(j, "id")) + "</span>" +
                "  ·  <a href='job:" + s(j, "id") +
                "'>执行记录 ↗</a>" + (j["result"].toObject()["completion_state"] == "design_saved" ?
                    QString("   <a href='stage:1'>打开导演设计 ↗</a>") : QString()) + receiptAction +
                "</p><p style='color:#1F232B;font-size:8px;margin:2px 0 10px'>──────────────────────────────────────────</p>";
        chatHtmlCache_[s(j, "id")] = {key, html};
        chunkHtml.append(html);
    }
    html.clear();
    for (const auto &value : videoProposals) {
        const auto proposal = value.toObject();
        const auto identity = store_.setting("canvas-session");
        if (proposal["owner"] != identity["account_id"] || proposal["status"] != "confirmed") continue;
        html += "<h3>视频制作 · 已确认</h3><p>" + escaped(s(proposal, "description")) + "</p>";
        const auto state = continuations.value(s(proposal, "id")).toString();
        if (state == "waiting_for_director")
            html += "<p>我记下了。当前导演任务结束后，会接着处理这一批。</p>";
        else if (state == "working")
            html += "<p>导演正在接着处理这一批。 <a href='stage:5'>查看制作队列</a></p>";
        else if (state == "checking_receipt")
            html += "<p>连接刚才中断了，正在找回原任务的结果。</p>";
        else if (state == "waiting_for_permission") {
            const auto origin = jobsById.value(s(proposal, "origin_agent_job"));
            const auto approval = origin.value("workspace_approval").toObject();
            html += "<p>视频确认已保存。原任务正在等待文件操作决定。 <a href='workspace-approval:" +
                escaped(s(origin, "id")) + "/" + escaped(s(approval, "id")) + "'>处理文件权限</a></p>";
        }
        else if (state == "receipt_pending") {
            const auto origin = jobsById.value(s(proposal, "origin_agent_job"));
            const bool verified = ProductionOverview::hasVerifiedOriginal(origin);
            html += verified ? "<p>已找回原任务的结果。 <a href='director-resume:" :
                "<p>暂未取得原任务的完整回执，已保存这次确认。 <a href='director-receipt:";
            html += escaped(s(origin, "id")) + (verified ? "'>继续原任务</a></p>" : "'>核对原任务</a></p>");
        }
        else if (state == "checking_project")
            html += productionCatalogRecoveryFailed_
                ? "<p>暂时连不上制作线路。这次确认已保存。 <a href='video-continuation:check'>检查连接</a></p>"
                : "<p>正在核对制作线路和报价。接通后会继续这一批。</p>";
        else if (state == "session_changed")
            html += "<p>登录状态已变化，需要在当前会话核对本批。 <a href='director-account:open'>查看账号</a></p>";
        else if (state == "paused")
            html += "<p>本批已确认，原任务处于暂停状态。 <a href='stage:5'>查看制作队列</a></p>";
        else if (state == "scope_changed" || state == "scope_unavailable")
            html += "<p>当前模型、制作范围或报价与确认时的记录无法对上。 <a href='director-check-scope:check'>让导演核对这一批</a></p>";
        else if (state == "original_incomplete" || state == "original_missing")
            html += "<p>原任务没有留下可继续的执行记录，项目里已保存的成果仍可接着用。 <a href='stage:8'>查看制作总览</a></p>";
        else
            html += "<p>已保存这次确认。 <a href='stage:5'>查看制作队列</a></p>";
    }
    for (const auto &value : trialConfirmations) {
        const auto challenge = value.toObject(); Object decision;
        for (const auto &entry : project_["reviews"].toArray())
            if (entry.toObject()["kind"] == "direction_trial" && entry.toObject()["challenge_id"] == challenge["id"]) decision = entry.toObject();
        if (decision.isEmpty()) {
            html += "<h3>确认试片范围</h3><p>" + escaped(challenge["display_text"].toString()).replace('\n', "<br>") + "</p>";
            continue;
        }
        html += "<h3>试片范围 · 已确认</h3>";
        const auto state = continuations.value(s(challenge, "id")).toString();
        if (state == "waiting_for_director")
            html += "<p>我记下了。当前导演任务结束后，会接着处理这次试片。</p>";
        else if (state == "session_changed")
            html += "<p>登录状态已变化，需要在当前会话核对试片。 <a href='director-account:open'>查看账号</a></p>";
        else if (state == "paused")
            html += "<p>原任务处于暂停状态。 <a href='stage:5'>查看制作队列</a></p>";
        else if (state == "trial_prerequisites" || state == "original_missing")
            html += "<p>这次试片的范围已保存，当前方案或制作费用仍需核对。 <a href='director-check-scope:check'>让导演核对这次试片</a></p>";
        else
            html += "<p>已保存这次试片确认。 <a href='stage:5'>查看制作队列</a></p>";
    }
    for (const auto &v : jobs) {
        auto j = v.toObject();
        if (j["kind"] == "agent" || linkedJobIds.contains(s(j, "id")) ||
            (j["kind"] != "generation" && j["kind"] != "export" && !QStringList{"queued", "running"}.contains(s(j, "status"))))
            continue;
        html += "<p style='color:#8F93A0;font-size:12px'>项目任务 · " + escaped(displayJobKind(j["kind"].toString())) +
                " · " + escaped(displayStatus(s(j, "status"))) + " <a href='queue-job:" + escaped(s(j, "id")) + "'>查看任务</a></p>";
    }
    chunkHtml.append(html);
    chunkKeys.append(digest(html));
    auto bar = messages_->verticalScrollBar();
    bool bottom = !messages_->property("thinkingToggle").toBool() && bar->value() >= bar->maximum() - 40;
    int position = bar->value();
    int common = 0;
    while (common < chatChunkKeys_.size() && common < chunkKeys.size() &&
           chatChunkKeys_[common] == chunkKeys[common])
        ++common;
    if (common < chunkKeys.size() || common < chatChunkKeys_.size()) {
        QTextCursor cursor(messages_->document());
        int start = common < chatChunkStarts_.size() ? chatChunkStarts_[common]
                                                     : messages_->document()->characterCount() - 1;
        cursor.setPosition(start);
        cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        cursor.beginEditBlock();
        cursor.removeSelectedText();
        chatChunkStarts_.resize(common);
        for (int i = common; i < chunkHtml.size(); ++i) {
            chatChunkStarts_.append(cursor.position());
            cursor.insertHtml(chunkHtml[i]);
            cursor.insertBlock();
        }
        cursor.endEditBlock();
        chatChunkKeys_ = chunkKeys;
    }
    if (bottom)
        bar->setValue(bar->maximum());
    else
        bar->setValue(position);
    chatView->refreshThinkingLayout();
    store_.markDirectionTrialConfirmationsPresented(project_["id"].toString(), trialConfirmations);
}
void Window::renderAttachments() {
    if (!draftScope_.isEmpty()) draftTimer_.start();
    auto layout = qobject_cast<QGridLayout *>(attachmentBar_->layout());
    QLayoutItem *item;
    while ((item = layout->takeAt(0))) {
        if (item->widget())
            item->widget()->deleteLater();
        delete item;
    }
    int index = 0;
    if (!composerReference_.isEmpty()) {
        const auto name = s(composerReference_, "title");
        auto chip = button("引用 · " + fontMetrics().elidedText(name, Qt::ElideMiddle, 165) + "  ×", [this] {
            composerReference_ = {};
            renderAttachments();
        });
        chip->setToolTip(name);
        layout->addWidget(chip, 0, 0);
        ++index;
    }
    for (const auto &v : attachments_) {
        auto id = v.toString();
        auto m = store_.medium(id, s(project_, "id"));
        auto chip = button(fontMetrics().elidedText(m["name"].toString(), Qt::ElideMiddle, 190) + "  ×", [this, id] {
            Array next;
            for (const auto &v : attachments_)
                if (v.toString() != id)
                    next.append(v);
            attachments_ = next;
            renderAttachments();
        });
        chip->setToolTip(m["name"].toString());
        layout->addWidget(chip, index / 2, index % 2);
        ++index;
    }
    for (const auto &pending : pendingAttachments_)
        if (pending.first == s(project_, "id"))
            for (const auto &file : pending.second) {
                auto chip = new QLabel(fontMetrics().elidedText(QFileInfo(file).fileName(), Qt::ElideMiddle, 190) + " · 读取中");
                chip->setToolTip(QFileInfo(file).fileName());
                layout->addWidget(chip, index / 2, index % 2);
                ++index;
            }
    attachmentBar_->setVisible(index > 0);
    updateComposerAction();
}
void Window::updateComposerAction() {
    if (send_)
        send_->setStopping(!runningAgent_.isEmpty() && composer_->toPlainText().trimmed().isEmpty() && attachments_.isEmpty());
}
void Window::referToDirector(const QString &kind, const Object &record) {
    if (s(record, "id").isEmpty()) return;
    showStage(0);
    if (stage_ != 0) return;
    composerReference_ = Object{{"kind", kind}, {"id", record["id"]},
        {"title", record.value("title").toString(record.value("name").toString("所选成果"))}};
    renderAttachments();
    composer_->setFocus();
}
void Window::sendMessage() {
    guard([&] {
        if (project_.isEmpty())
            throw Failure("请先创建项目");
        if (dirty_)
            throw Failure("请先保存阶段页面中的修改");
        for (const auto &pending : pendingAttachments_)
            if (pending.first == s(project_, "id")) {
                statusBar()->showMessage("附件正在读取，完成后即可发送", 5000);
                return;
            }
        auto text = composer_->toPlainText().trimmed();
        if (text.isEmpty() && attachments_.isEmpty())
            return;
        if (text.isEmpty())
            text = "请查看我刚上传的附件。如果对话已有明确任务，请把附件作为补充资料。否则请说明附件的主要内容。";
        if (budgetCheck_) return;
        if (DirectionTrial::confirmationMessage(text) &&
            (text.contains("试片") || text.contains("试一") || text.contains("trial_confirm-") ||
             !store_.pendingPresentedDirectionTrials(s(project_, "id")).isEmpty())) {
            if (!attachments_.isEmpty()) throw Failure("试片确认请单独发送，不附加附件");
            store_.consumeDirectionTrialConfirmation(s(project_, "id"), text, uid("user_message"));
            reconcileProductionConfirmations(s(project_, "id"));
            composer_->clear(); chatSignature_.clear(); refresh(true); showStage(0);
            return;
        }
        const bool simpleContinuation = ProductionOverview::simpleContinuationIntent(text);
        if (attachments_.isEmpty() && composerReference_.isEmpty() &&
            (simpleContinuation || ProductionOverview::originalReceiptIntent(text))) {
            const auto pid = s(project_, "id");
            const auto original = ProductionOverview::latestDirectorJob(store_.jobs(pid), pid);
            const auto owner = store_.setting("canvas-session")["account_id"].toString();
            const bool continueOriginal = simpleContinuation || ProductionOverview::originalContinuationIntent(text);
            const bool productionPending = continueOriginal && ProductionOverview::hasUnfinishedVideoTurn(original);
            const bool unifiedPending = UnifiedAgent::hasPendingModel(original) || UnifiedAgent::hasPendingStart(original);
            if (!owner.isEmpty() && original["protected_account_id"] == owner &&
                (productionPending || ((unifiedPending || ProductionOverview::hasOriginalPending(original)) &&
                    QStringList{"failed", "cancelled", "unknown"}.contains(original["status"].toString())))) {
                if (original["workspace_approval"].toObject()["state"] == "waiting") {
                    statusBar()->showMessage("请先在对应消息下批准或拒绝文件操作。", 6000);
                    return;
                }
                const bool resume = productionPending || unifiedPending || (continueOriginal && ProductionOverview::hasVerifiedOriginal(original));
                if (unifiedPending && UnifiedAgent::needsAccountCheck(original)) {
                    composer_->clear();
                    showProjectAccount(original.value("id").toString());
                    return;
                }
                engine_.resume(original["id"].toString(), !resume, continueOriginal);
                composer_->clear();
                showStage(0);
                statusBar()->showMessage(resume ? "正在继续原任务。" : "正在核对原回执。", 7000);
                return;
            }
        }
        const Object pending{{"project_id", project_["id"]}, {"raw_input", composer_->toPlainText()}, {"text", text},
            {"model", modelPicker_->currentText()}, {"attachments", attachments_},
            {"director_reference", composerReference_},
            {"director_provider", Engine::managedDirector(store_) ? "managed" : "direct"}};
        if (Engine::managedDirector(store_)) authorizeMessage(pending);
        else enqueueMessage(pending);
    });
}
void Window::enqueueMessage(const Object &pending) {
    const bool managed = Engine::managedDirector(store_);
    if (pending.contains("director_provider") && pending["director_provider"] != (managed ? "managed" : "direct")) {
        statusBar()->showMessage("导演线路已更新，请核对后再次发送", 6000); return;
    }
    const bool modelChanged = !managed && modelPicker_->currentText() != pending["model"];
    const auto model = managed ? directorConfig_.value("model_label").toString("导演引擎") : pending["model"].toString();
    if (project_["id"] != pending["project_id"] || composer_->toPlainText() != pending["raw_input"] ||
        attachments_ != pending["attachments"].toArray() || composerReference_ != pending["director_reference"].toObject() || modelChanged || dirty_) {
        statusBar()->showMessage("消息或项目已有更新，请核对后再次发送", 6000); return;
    }
    for (const auto &item : pendingAttachments_) if (item.first == pending["project_id"]) {
        statusBar()->showMessage("附件正在读取，完成后即可发送", 6000); return;
    }
    const auto job = engine_.startAgent(pending["project_id"].toString(), pending["text"].toString(), model, pending["attachments"].toArray(),
        managed ? directorConfig_.value("orchestration").toString() : QString{}, true, pending["director_reference"].toObject(),
        managed && directorConfig_.value(WorkspacePermissions::capability) == WorkspacePermissions::capabilityVersion, true);
    composerReference_ = {};
    composer_->clear(); attachments_ = {}; renderAttachments(); showStage(0);
    if (job["payload"].toObject()["followup_to"].isString())
        statusBar()->showMessage("补充已排队", 5000);
}
void Window::authorizeMessage(const Object &pending) {
    if (budgetCheck_) return;
    budgetCheck_ = true;
    send_->setEnabled(false);
    showDirectorActivity(messages_, "正在连接导演");
    if (stage_ != 0) composerStatus_->setText("正在连接导演");
    refreshDirectorConfig([this, pending](Object config, QString error) {
        if (!error.isEmpty()) {
            budgetCheck_ = false;
            send_->setEnabled(!startupLocked_);
            showDirectorActivity(messages_, {});
            composerStatus_->setText("Enter 发送 · Shift+Enter 换行");
            const auto reason = error == "服务请求超时，请重试" ? QString("获取导演配置超时") : error;
            statusBar()->showMessage(reason + "。消息尚未提交，正文和附件已保留。", 10000);
            return;
        }
        if (project_["id"] != pending["project_id"]) {
            budgetCheck_ = false;
            send_->setEnabled(!startupLocked_);
            showDirectorActivity(messages_, {});
            composerStatus_->setText("Enter 发送 · Shift+Enter 换行");
            return;
        }
        authorizeMessageBudget(pending, config["currency"].toString());
    });
}
void Window::refreshDirectorConfig(std::function<void(Object, QString)> done) {
    const auto identity = directorConfigIdentity_;
    const auto sequence = ++directorConfigRequest_;
    const auto apply = [this, identity, sequence, done](Object config, QString error) {
            if (identity != directorConfigIdentity_) error = "账号会话已变化，请重试";
            else if (sequence != directorConfigRequest_) error = "导演引擎配置已更新，请重试";
            if (identity == directorConfigIdentity_ && sequence == directorConfigRequest_) {
                directorConfig_ = error.isEmpty() ? config : Object{};
                if (!directorConfig_.isEmpty()) {
                    confirmedDirectorLabel_ = directorConfig_.value("model_label").toString();
                    if (confirmedDirectorLabel_ == "导演引擎") confirmedDirectorLabel_.clear();
                }
                const auto name = confirmedDirectorLabel_.isEmpty() ? QString("导演未连接") : confirmedDirectorLabel_;
                connection_->setText(confirmedDirectorLabel_.isEmpty() ? (error.isEmpty() ? "导演已连接" : name)
                    : name + (error.isEmpty() ? " · 已连接" : " · 等待重新连接"));
                archive_->setConnection(connection_->text());
                if (Engine::managedDirector(store_)) {
                    modelPicker_->clear();
                    modelPicker_->addItem(confirmedDirectorLabel_.isEmpty() && error.isEmpty() ? "导演名称未确认" : name);
                    modelPicker_->lineEdit()->setReadOnly(true);
                    modelPicker_->setFocusPolicy(Qt::NoFocus);
                    modelPicker_->setToolTip(connection_->text());
                }
            }
            if (done) done(config, error);
    };
    Object localConfig;
    if (LocalDirectorTurn::selected(store_)) {
        try { localConfig = LocalDirectorTurn::configuration(store_); }
        catch (const Failure &failure) {
            apply({}, QString::fromUtf8(failure.what()));
            return;
        }
        if (localConfig.value("orchestration") != "harness-shared-v1") {
            apply(localConfig, {});
            return;
        }
    }
    if (cloud_->isLocalMode()) {
        apply(localConfig, localConfig.isEmpty() ? QString("本地模式未配置导演 LLM 线路") : QString{});
        return;
    }
    cloud_->request("GET", "/api/desktop/director/config", {}, this,
        [apply, localConfig](QJsonValue value, QString error, int) mutable {
            Object config;
            if (error.isEmpty()) {
                try { config = ProjectBudget::validateDirectorConfig(value.toObject()); }
                catch (const Failure &failure) { error = QString::fromUtf8(failure.what()); }
            }
            if (!localConfig.isEmpty()) {
                if (config.value(WorkspacePermissions::capability) == WorkspacePermissions::capabilityVersion)
                    localConfig[WorkspacePermissions::capability] = WorkspacePermissions::capabilityVersion;
                apply(localConfig, {});
                return;
            }
            apply(config, error);
        });
}
void Window::authorizeMessageBudget(const Object &pending, const QString &currency) {
    Q_UNUSED(currency);
    budgetCheck_ = false;
    send_->setEnabled(!startupLocked_);
    showDirectorActivity(messages_, {});
    composerStatus_->setText("Enter 发送 · Shift+Enter 换行");
    guard([&] { enqueueMessage(pending); });
}
bool Window::eventFilter(QObject *watched, QEvent *event) {
    if (watched->objectName() == "composer" &&
        (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove || event->type() == QEvent::Drop)) {
        auto drop = static_cast<QDropEvent *>(event);
        const auto files = droppedFiles(drop->mimeData());
        if (!files.isEmpty()) {
            drop->acceptProposedAction();
            if (event->type() == QEvent::Drop)
                guard([&] { importFiles(files, true); });
            return true;
        }
    }
    if (watched == composer_ && event->type() == QEvent::KeyPress) {
        auto key = static_cast<QKeyEvent *>(event);
        if (key->text() == "/" && composer_->toPlainText().isEmpty()) {
            composer_->setToolTip("/ 技能使用通用导演系统，模型规则按当前项目选择载入");
        }
    }
    return QMainWindow::eventFilter(watched, event);
}
void Window::closeEvent(QCloseEvent *event) {
    if (updateRestartPending_ && updateWorkActive()) {
        updateRestartPending_ = false;
        event->ignore();
        scheduleUpdateRestart();
        return;
    }
    if (!leaveEdits()) {
        updateRestartPending_ = false;
        event->ignore();
        return;
    }
    if (updateRestartPending_) {
        updateRestartPending_ = false;
        try {
            if (updateWorkActive()) {
                event->ignore();
                scheduleUpdateRestart();
                return;
            }
            if (updater_->state() != DesktopUpdater::State::Ready) throw Failure("更新尚未下载完成");
            saveComposerDraft();
            const auto helper = updater_->stageHelper(appRoot_ + "/tools/FBX-Updater.exe");
            const auto manifest = updater_->manifest();
            const QStringList arguments{"--pid", QString::number(QCoreApplication::applicationPid()),
                "--installer", updater_->installer(), "--install-dir", QDir(appRoot_).absolutePath(),
                "--version", manifest["version"].toString(),
                "--restart",
                "--sha256", manifest["sha256"].toString(), "--bytes", QString::number(manifest["bytes"].toInteger())};
            const bool started = QProcess::startDetached(helper, arguments, QFileInfo(helper).absolutePath());
            updater_->recordInstallHandoff(helper, started);
            if (!started)
                throw Failure("更新助手启动失败，请稍后重试");
            stopPlayback();
            event->accept();
            return;
        } catch (const Failure &failure) {
            event->ignore();
            error(QString::fromUtf8(failure.what()));
            return;
        }
    }
    if ((engine_.active() || (agentWorkbench_ && agentWorkbench_->modelBusy())) &&
        QMessageBox::question(this, "任务正在执行",
                              "关闭后本机任务会停止，远端生成保留任务号供下次核对。关闭导演台？") ==
            QMessageBox::No) {
        event->ignore();
        return;
    }
    try { saveComposerDraft(); }
    catch (const Failure &failure) { event->ignore(); error(QString::fromUtf8(failure.what())); return; }
    stopPlayback();
    event->accept();
}
bool Window::updateWorkActive() const {
    return !DesktopUpdater::canRestart(store_.jobs(), engine_.active() || (agentWorkbench_ && agentWorkbench_->modelBusy()) || (canvas_ && canvas_->busy()) ||
        budgetCheck_ || !pendingAttachments_.isEmpty());
}
void Window::scheduleUpdateRestart() {
    if (updater_->state() != DesktopUpdater::State::Ready) {
        updateAfterWork_.stop();
        updater_->setWaitingForWork(false);
        return;
    }
    if (updateWorkActive() || QApplication::activeModalWidget()) {
        if (!updateAfterWork_.isActive()) {
            updateAfterWork_.start();
            updater_->setWaitingForWork(true);
            statusBar()->showMessage("更新已准备好，当前操作结束后将重启安装。", 8000);
        }
        return;
    }
    updateAfterWork_.stop();
    updater_->setWaitingForWork(false);
    updateRestartPending_ = true;
    close();
}
void Window::startUpdateChecks() {
    updater_->startAutomaticChecks(store_.setting("desktop-updates")["automatic"].toBool(true));
}
void Window::showUpdates() {
    updater_->showDialog(this);
    updater_->check();
}





