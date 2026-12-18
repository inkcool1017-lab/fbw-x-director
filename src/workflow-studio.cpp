#include "workflow-studio.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsItem>
#include <QGraphicsPathItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QPainterPath>
#include <QWheelEvent>
#include <cmath>

namespace {

QString nodeStatusBadge(const QString &status) {
    if (status == "cached") return QStringLiteral("⚡ 缓存命中");
    if (status == "passed") return QStringLiteral("● 已通过");
    if (status == "approved") return QStringLiteral("✓ 已批准");
    if (status == "waiting_approval") return QStringLiteral("⏸ 待审批");
    if (status == "needs_review") return QStringLiteral("⚠ 需复核");
    if (status == "failed") return QStringLiteral("✕ 失败");
    if (status == "blocked") return QStringLiteral("⊘ 上游阻塞");
    return QStringLiteral("○ 待执行");
}

QString nodeTypeTag(const QString &type) {
    if (type == "llm_step") return QStringLiteral("LLM");
    if (type == "image_batch" || type == "comfy_workflow") return QStringLiteral("IMG");
    if (type == "video_batch" || type == "tela_render") return QStringLiteral("VID");
    if (type == "audio_step") return QStringLiteral("AUD");
    if (type == "human_gate") return QStringLiteral("GATE");
    if (type == "qc_gate") return QStringLiteral("QC");
    if (type == "edit_assemble") return QStringLiteral("EDIT");
    if (type == "deliver_pack") return QStringLiteral("PACK");
    return type.left(4).toUpper();
}

QColor nodeTypeColor(const QString &type) {
    if (type == "llm_step") return QColor("#7B9CFF");
    if (type == "image_batch" || type == "comfy_workflow") return QColor("#A68CFF");
    if (type == "video_batch" || type == "tela_render") return QColor("#FF78B4");
    if (type == "audio_step") return QColor("#4AD8C8");
    if (type == "human_gate") return QColor("#F0B65A");
    if (type == "edit_assemble") return QColor("#63B3FF");
    if (type == "deliver_pack") return QColor("#3AD29F");
    return QColor("#989EB3");
}

QColor statusAccentColor(const QString &status) {
    if (status == "cached") return QColor("#3AD29F");
    if (status == "passed" || status == "approved") return QColor("#4CD99A");
    if (status == "waiting_approval") return QColor("#F0B65A");
    if (status == "needs_review" || status == "failed" || status == "blocked") return QColor("#FF6B78");
    return QColor("#384058");
}

QString deploymentLabel(const QString &dep) {
    if (dep == "local") return QStringLiteral("本机");
    if (dep == "remote_server") return QStringLiteral("服务器");
    if (dep == "online") return QStringLiteral("在线");
    return QStringLiteral("自动");
}

// Custom 2D Obsidian Studio DAG Node Card
class WorkflowNodeItem final : public QGraphicsItem {
  public:
    static constexpr qreal kWidth = 244.0;
    static constexpr qreal kHeight = 118.0;

    WorkflowNodeItem(Object node, Object state, Object output, QPixmap thumb, std::function<void(QString)> onClick)
        : node_(std::move(node)),
          state_(std::move(state)),
          output_(std::move(output)),
          thumb_(std::move(thumb)),
          onClick_(std::move(onClick)) {
        setFlags(ItemIsSelectable);
        setCursor(Qt::PointingHandCursor);
        setAcceptHoverEvents(true);
        setZValue(2.0);
    }

    QString nodeId() const { return node_["id"].toString(); }

    QRectF boundingRect() const override { return QRectF(-8, -6, kWidth + 16, kHeight + 12); }

    void setSelectedVisual(bool selected) {
        if (selected_ == selected) return;
        selected_ = selected;
        update();
    }

    void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override {
        p->setRenderHint(QPainter::Antialiasing, true);
        const QString status = state_["status"].toString("pending");
        const QString type = node_["type"].toString();
        const QColor accent = statusAccentColor(status);
        const QColor typeCol = nodeTypeColor(type);

        // Outer soft glow when selected or waiting approval
        if (selected_ || status == "waiting_approval") {
            QColor glow = selected_ ? QColor(139, 109, 255, 62) : QColor(240, 182, 90, 52);
            p->setPen(QPen(glow, 5.0));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(QRectF(0, 0, kWidth, kHeight), 12, 12);
        }

        // Main obsidian card surface
        QLinearGradient bg(0, 0, 0, kHeight);
        bg.setColorAt(0.0, hovered_ ? QColor("#1A1E2B") : QColor("#151823"));
        bg.setColorAt(1.0, QColor("#10131C"));
        QColor borderCol = selected_ ? QColor("#9B80FF") : (hovered_ ? QColor("#4A5370") : accent);
        p->setPen(QPen(borderCol, selected_ ? 1.8 : 1.2));
        p->setBrush(bg);
        p->drawRoundedRect(QRectF(0, 0, kWidth, kHeight), 11, 11);

        // Top 3px semantic accent bar (clipped neatly inside top corners)
        QPainterPath topBar;
        topBar.addRoundedRect(QRectF(1, 1, kWidth - 2, 4.5), 2, 2);
        p->setPen(Qt::NoPen);
        p->setBrush(status == "pending" ? typeCol : accent);
        p->drawPath(topBar);

        QFont uiFont("Segoe UI Variable Text");
        uiFont.setFamilies({"Segoe UI Variable Text", "Microsoft YaHei UI", "Segoe UI"});
        QFont monoFont("Cascadia Mono");
        monoFont.setFamilies({"Cascadia Mono", "Consolas"});

        // Top Row: Type Tag + Status Badge + Escalated indicator
        const QRectF tagRect(12, 13, 44, 18);
        QColor tagFill = typeCol;
        tagFill.setAlpha(36);
        p->setPen(QPen(typeCol, 0.9));
        p->setBrush(tagFill);
        p->drawRoundedRect(tagRect, 5, 5);
        monoFont.setPixelSize(10);
        monoFont.setWeight(QFont::Bold);
        p->setFont(monoFont);
        p->setPen(typeCol.lighter(120));
        p->drawText(tagRect, Qt::AlignCenter, nodeTypeTag(type));

        const QString badgeText = nodeStatusBadge(status);
        uiFont.setPixelSize(10);
        uiFont.setWeight(QFont::DemiBold);
        p->setFont(uiFont);
        const int badgeW = qMin(116, QFontMetrics(uiFont).horizontalAdvance(badgeText) + 14);
        const QRectF statusRect(kWidth - badgeW - 12, 13, badgeW, 18);
        QColor stFill = accent;
        stFill.setAlpha(status == "pending" ? 30 : 42);
        p->setPen(Qt::NoPen);
        p->setBrush(stFill);
        p->drawRoundedRect(statusRect, 5, 5);
        p->setPen(status == "pending" ? QColor("#A4A8B8") : accent.lighter(128));
        p->drawText(statusRect, Qt::AlignCenter, badgeText);

        if (state_["escalated"].toBool(false)) {
            const QRectF escRect(tagRect.right() + 6, 13, 48, 18);
            p->setBrush(QColor(139, 109, 255, 50));
            p->setPen(Qt::NoPen);
            p->drawRoundedRect(escRect, 5, 5);
            p->setPen(QColor("#D7C8FF"));
            p->drawText(escRect, Qt::AlignCenter, "↑ 升级");
        }

        // Middle Row: Title + optional thumbnail
        const qreal textRight = thumb_.isNull() ? (kWidth - 12) : (kWidth - 62);
        uiFont.setPixelSize(13);
        uiFont.setWeight(QFont::Bold);
        p->setFont(uiFont);
        p->setPen(QColor("#F7F6F2"));
        const QString title = node_["title"].toString(nodeId());
        p->drawText(QRectF(12, 38, textRight - 12, 22), Qt::AlignLeft | Qt::AlignVCenter,
                    QFontMetrics(uiFont).elidedText(title, Qt::ElideRight, int(textRight - 12)));

        // Subtitle: Provider & Deployment or pre-run rule summary
        uiFont.setPixelSize(11);
        uiFont.setWeight(QFont::Medium);
        p->setFont(uiFont);
        p->setPen(QColor("#9EA4B8"));
        QString subLine;
        const QString prov = state_["provider_id"].toString();
        if (!prov.isEmpty()) {
            const QString mode = state_["execution_mode"].toString() == "local_preview" ? "预演" : deploymentLabel(state_["deployment"].toString());
            subLine = QString("%1 · [%2]").arg(prov, mode);
        } else if (type == "human_gate") {
            subLine = "人工定妆与质量锁版门禁";
        } else {
            const double minScore = node_["qc"].toObject()["min_score"].toDouble(0.0);
            subLine = minScore > 0.0
                          ? QString("双层质检门槛 ≥ %1 · 自动回退").arg(minScore, 0, 'f', 2)
                          : QString("节点 ID: %1 · 增量缓存").arg(nodeId());
        }
        p->drawText(QRectF(12, 62, textRight - 12, 18), Qt::AlignLeft | Qt::AlignVCenter,
                    QFontMetrics(uiFont).elidedText(subLine, Qt::ElideRight, int(textRight - 12)));

        // Optional right preview thumbnail
        if (!thumb_.isNull()) {
            const QRectF thRect(kWidth - 54, 40, 42, 42);
            QPainterPath clip;
            clip.addRoundedRect(thRect, 6, 6);
            p->save();
            p->setClipPath(clip);
            p->drawPixmap(thRect.toRect(), thumb_);
            p->restore();
            p->setPen(QPen(QColor("#2E354A"), 1.0));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(thRect, 6, 6);
        }

        // Bottom Telemetry Footer
        p->setPen(QPen(QColor("#1F2433"), 1.0));
        p->drawLine(QPointF(12, 87), QPointF(kWidth - 12, 87));

        monoFont.setPixelSize(10);
        monoFont.setWeight(QFont::Medium);
        p->setFont(monoFont);
        if (status != "pending" && status != "waiting_approval") {
            const double qc = state_["qc_score"].toDouble(1.0);
            const int ms = int(state_["latency_ms"].toDouble(0.0));
            const double cost = state_["estimated_cost_cny"].toDouble(0.0);
            // Mini QC bar
            const QRectF barBg(12, 97, 64, 6);
            p->setPen(Qt::NoPen);
            p->setBrush(QColor("#222736"));
            p->drawRoundedRect(barBg, 3, 3);
            p->setBrush(qc >= 0.8 ? QColor("#3AD29F") : (qc >= 0.6 ? QColor("#F0B65A") : QColor("#FF6B78")));
            p->drawRoundedRect(QRectF(12, 97, 64.0 * qBound(0.0, qc, 1.0), 6), 3, 3);

            p->setPen(QColor("#C6CAD8"));
            const QString metricStr = status == "cached"
                                          ? QString("QC %1 · 0ms · ¥0").arg(qc, 0, 'f', 2)
                                          : QString("QC %1 · %2ms · ¥%3").arg(qc, 0, 'f', 2).arg(ms).arg(cost, 0, 'f', 2);
            p->drawText(QRectF(82, 91, kWidth - 94, 18), Qt::AlignRight | Qt::AlignVCenter, metricStr);
        } else {
            const int deps = node_["depends_on"].toArray().size();
            p->setPen(QColor("#7D8399"));
            p->drawText(QRectF(12, 91, kWidth - 24, 18), Qt::AlignLeft | Qt::AlignVCenter,
                        deps > 0 ? QString("上游依赖 %1 项 · SHA-256 缓存").arg(deps)
                                 : QStringLiteral("入口节点 · SHA-256 缓存"));
        }

        // Left Input Port & Right Output Port
        p->setPen(QPen(borderCol, 1.4));
        p->setBrush(QColor("#0E1017"));
        if (!node_["depends_on"].toArray().isEmpty()) {
            p->drawEllipse(QPointF(0, kHeight * 0.5), 4.5, 4.5);
        }
        p->drawEllipse(QPointF(kWidth, kHeight * 0.5), 4.5, 4.5);
    }

  protected:
    void hoverEnterEvent(QGraphicsSceneHoverEvent *) override {
        hovered_ = true;
        update();
    }
    void hoverLeaveEvent(QGraphicsSceneHoverEvent *) override {
        hovered_ = false;
        update();
    }
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override {
        QGraphicsItem::mousePressEvent(event);
        if (onClick_) onClick_(nodeId());
    }

  private:
    Object node_;
    Object state_;
    Object output_;
    QPixmap thumb_;
    std::function<void(QString)> onClick_;
    bool hovered_ = false;
    bool selected_ = false;
};

} // namespace

class WorkflowGraphView final : public QGraphicsView {
  public:
    explicit WorkflowGraphView(QWidget *parent = nullptr) : QGraphicsView(parent), scene_(new QGraphicsScene(this)) {
        setObjectName("workflowDagGraph");
        setScene(scene_);
        setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
        setDragMode(QGraphicsView::ScrollHandDrag);
        setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
        setViewportUpdateMode(QGraphicsView::SmartViewportUpdate);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setStyleSheet("QGraphicsView#workflowDagGraph { background:#0B0D14; border:1px solid #222736; border-radius:10px; }");
    }

    void renderDag(const Object &workflow, const Object &nodeStates, const Object &nodeOutputs,
                   const QString &selectedNodeId, const std::function<void(QString)> &onSelect) {
        scene_->clear();
        nodeItems_.clear();

        const auto nodesArr = workflow["nodes"].toArray();
        if (nodesArr.isEmpty()) return;

        // Compute Kahn topological depth layers so parallel branches stack vertically in the same column
        QMap<QString, Object> byId;
        QStringList order;
        for (const auto &v : nodesArr) {
            const auto n = v.toObject();
            const QString id = n["id"].toString();
            byId.insert(id, n);
            order.append(id);
        }
        try {
            order = WorkflowEngine::validateAndOrder(workflow);
        } catch (...) {
        }

        QMap<QString, int> depth;
        int maxDepth = 0;
        for (const auto &id : order) {
            int d = 0;
            for (const auto &depVal : byId[id]["depends_on"].toArray()) {
                d = qMax(d, depth.value(depVal.toString(), 0) + 1);
            }
            depth[id] = d;
            maxDepth = qMax(maxDepth, d);
        }

        QMap<int, QStringList> columns;
        for (const auto &id : order) columns[depth[id]].append(id);

        constexpr qreal colStepX = WorkflowNodeItem::kWidth + 68.0;
        constexpr qreal rowStepY = WorkflowNodeItem::kHeight + 34.0;
        constexpr qreal bandGapY = 66.0;

        // Smart 2-band layout for long pipelines (>= 5 depth columns) so every card renders >2x larger & legible
        const int numCols = maxDepth + 1;
        const int colsPerBand = (numCols >= 5) ? ((numCols + 1) / 2) : numCols;
        const int numBands = (numCols + colsPerBand - 1) / colsPerBand;

        QVector<qreal> bandTopY(numBands, 24.0);
        QVector<qreal> bandHeight(numBands, rowStepY);
        for (int b = 0; b < numBands; ++b) {
            int maxRowsInBand = 1;
            const int cStart = b * colsPerBand;
            const int cEnd = qMin(numCols, cStart + colsPerBand);
            for (int c = cStart; c < cEnd; ++c) {
                maxRowsInBand = qMax(maxRowsInBand, int(columns[c].size()));
            }
            bandHeight[b] = maxRowsInBand * WorkflowNodeItem::kHeight + qMax(0, maxRowsInBand - 1) * 34.0;
            if (b > 0) {
                bandTopY[b] = bandTopY[b - 1] + bandHeight[b - 1] + bandGapY;
            }
        }

        QMap<QString, QPointF> positions;
        QMap<QString, int> nodeBand;
        for (int col = 0; col <= maxDepth; ++col) {
            const int b = col / colsPerBand;
            const int localCol = col % colsPerBand;
            const auto &colNodes = columns[col];
            const qreal colH = colNodes.size() * WorkflowNodeItem::kHeight + qMax(0, int(colNodes.size()) - 1) * 34.0;
            const qreal startY = bandTopY[b] + (bandHeight[b] - colH) * 0.5;
            for (int r = 0; r < colNodes.size(); ++r) {
                const QString nid = colNodes[r];
                const QPointF pos(36.0 + localCol * colStepX, startY + r * rowStepY);
                positions.insert(nid, pos);
                nodeBand.insert(nid, b);

                const auto st = nodeStates[nid].toObject();
                const auto out = nodeOutputs[nid].toObject();
                QPixmap thumb;
                const QString filePath = out["file_path"].toString();
                if (!filePath.isEmpty() && QFileInfo::exists(filePath)) {
                    QPixmap raw(filePath);
                    if (!raw.isNull()) {
                        thumb = raw.scaled(84, 84, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                    }
                }
                auto *item = new WorkflowNodeItem(byId[nid], st, out, thumb, onSelect);
                item->setPos(pos);
                item->setSelectedVisual(nid == selectedNodeId);
                scene_->addItem(item);
                nodeItems_.insert(nid, item);
            }
        }

        // Draw smooth Bezier edges + clean cross-band corridor routing + directional arrowheads
        for (const auto &nid : order) {
            const auto n = byId[nid];
            const QPointF dst(positions[nid].x(), positions[nid].y() + WorkflowNodeItem::kHeight * 0.5);
            for (const auto &depVal : n["depends_on"].toArray()) {
                const QString depId = depVal.toString();
                if (!positions.contains(depId)) continue;
                const QPointF src(positions[depId].x() + WorkflowNodeItem::kWidth,
                                  positions[depId].y() + WorkflowNodeItem::kHeight * 0.5);
                QPainterPath path(src);
                if (nodeBand[depId] == nodeBand[nid]) {
                    const qreal dx = qMax(36.0, std::abs(dst.x() - src.x()) * 0.48);
                    path.cubicTo(QPointF(src.x() + dx, src.y()), QPointF(dst.x() - dx, dst.y()), dst);
                } else {
                    // Route cleanly through the horizontal corridor between bands without crossing cards
                    const int sb = nodeBand[depId];
                    const qreal corridorY = bandTopY[sb] + bandHeight[sb] + bandGapY * 0.5;
                    const qreal outX = src.x() + 28.0;
                    const qreal inX = dst.x() - 28.0;
                    path.cubicTo(QPointF(outX + 12.0, src.y()), QPointF(outX + 12.0, corridorY),
                                 QPointF(outX - 18.0, corridorY));
                    path.lineTo(QPointF(inX + 18.0, corridorY));
                    path.cubicTo(QPointF(inX - 14.0, corridorY), QPointF(inX - 14.0, dst.y()), dst);
                }

                const QString depStatus = nodeStates[depId].toObject()["status"].toString("pending");
                const bool highlighted = (depId == selectedNodeId || nid == selectedNodeId);
                QColor edgeCol = highlighted ? QColor("#9B80FF") : statusAccentColor(depStatus);
                if (!highlighted && depStatus == "pending") edgeCol = QColor("#3A425B");

                auto *edgeItem = scene_->addPath(path, QPen(edgeCol, highlighted ? 2.4 : 1.8, Qt::SolidLine, Qt::RoundCap));
                edgeItem->setZValue(1.0);

                QPolygonF arrow;
                arrow << dst << QPointF(dst.x() - 8.5, dst.y() - 4.5) << QPointF(dst.x() - 8.5, dst.y() + 4.5);
                auto *arrowItem = scene_->addPolygon(arrow, QPen(Qt::NoPen), QBrush(edgeCol));
                arrowItem->setZValue(1.5);
            }
        }

        const QRectF bounds = scene_->itemsBoundingRect().adjusted(-28, -24, 28, 24);
        scene_->setSceneRect(bounds);
        fitGraph();
    }

    void highlightSelection(const QString &nodeId) {
        for (auto it = nodeItems_.begin(); it != nodeItems_.end(); ++it) {
            it.value()->setSelectedVisual(it.key() == nodeId);
        }
    }

    void fitGraph() {
        if (!scene_ || scene_->sceneRect().isEmpty()) return;
        resetTransform();
        fitInView(scene_->sceneRect(), Qt::KeepAspectRatio);
        // Clamp zoom so small 4-node graphs never look cartoonishly oversized
        const qreal currentScale = transform().m11();
        if (currentScale > 1.05) {
            resetTransform();
            scale(1.0, 1.0);
            centerOn(scene_->sceneRect().center());
        }
    }

  protected:
    void drawBackground(QPainter *painter, const QRectF &rect) override {
        painter->fillRect(rect, QColor("#0B0D14"));
        constexpr int step = 24;
        const int left = int(std::floor(rect.left() / step)) * step;
        const int top = int(std::floor(rect.top() / step)) * step;
        painter->setPen(QPen(QColor("#1D2233"), 1.3));
        QVector<QPointF> dots;
        for (int x = left; x <= int(rect.right()); x += step) {
            for (int y = top; y <= int(rect.bottom()); y += step) {
                dots.append(QPointF(x, y));
            }
        }
        if (!dots.isEmpty()) painter->drawPoints(dots.constData(), int(dots.size()));
    }

    void wheelEvent(QWheelEvent *event) override {
        if (event->modifiers().testFlag(Qt::ControlModifier)) {
            const qreal factor = event->angleDelta().y() > 0 ? 1.12 : 0.89;
            const qreal next = transform().m11() * factor;
            if (next >= 0.35 && next <= 2.0) scale(factor, factor);
            event->accept();
            return;
        }
        QGraphicsView::wheelEvent(event);
    }

    void resizeEvent(QResizeEvent *event) override {
        QGraphicsView::resizeEvent(event);
        fitGraph();
    }

  private:
    QGraphicsScene *scene_ = nullptr;
    QMap<QString, WorkflowNodeItem *> nodeItems_;
};

WorkflowStudio::WorkflowStudio(Store &store, QWidget *parent)
    : QWidget(parent), store_(store) {
    setStyleSheet(R"(
        QWidget#workflowStudio { background:#0A0B0F; color:#F5F4F0; }
        QWidget#workflowStudioBar { background:#0F1117; border-bottom:1px solid #1E2230; }
    )");
    setObjectName("workflowStudio");

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ---- Unified 56px Top Chrome Bar (156px right reserve for frameless windowControls) ----
    auto *headerBar = new QWidget(this);
    headerBar->setObjectName("workflowStudioBar");
    headerBar->setFixedHeight(56);
    auto *bar = new QHBoxLayout(headerBar);
    bar->setContentsMargins(18, 10, 156, 10);
    bar->setSpacing(10);

    auto *back = new QPushButton("← 返回导演台", headerBar);
    back->setObjectName("workflowBackBtn");
    back->setProperty("chip", true);
    back->setFixedHeight(32);
    back->setCursor(Qt::PointingHandCursor);

    auto *title = new QLabel("FBW-X 工作流编排台", headerBar);
    title->setStyleSheet("font-family:'Segoe UI Variable Display','Microsoft YaHei UI';font-size:15px;font-weight:700;color:#FFFFFF;");
    auto *badge = new QLabel("2D DAG 画布 · 双层质检自愈 · 增量缓存", headerBar);
    badge->setStyleSheet("color:#C4B5FF;font-size:11px;font-weight:600;background:rgba(139,109,255,0.16);border:1px solid rgba(139,109,255,0.34);border-radius:6px;padding:3px 9px;");

    auto *importBtn = new QPushButton("导入工作流 JSON", headerBar);
    importBtn->setObjectName("workflowImportBtn");
    importBtn->setProperty("chip", true);
    importBtn->setFixedHeight(32);
    importBtn->setCursor(Qt::PointingHandCursor);

    auto *exportBtn = new QPushButton("导出当前模板", headerBar);
    exportBtn->setObjectName("workflowExportBtn");
    exportBtn->setProperty("chip", true);
    exportBtn->setFixedHeight(32);
    exportBtn->setCursor(Qt::PointingHandCursor);

    bar->addWidget(back);
    bar->addWidget(title);
    bar->addWidget(badge);
    bar->addStretch();
    bar->addWidget(importBtn);
    bar->addWidget(exportBtn);
    root->addWidget(headerBar);

    auto *bodyWrap = new QWidget(this);
    auto *bodyLayout = new QVBoxLayout(bodyWrap);
    bodyLayout->setContentsMargins(16, 14, 16, 16);
    bodyLayout->setSpacing(12);

    auto *splitter = new QSplitter(Qt::Horizontal, bodyWrap);
    splitter->setHandleWidth(8);

    // ---- Left: Template Catalog Card ----
    auto *leftPanel = new QFrame(splitter);
    leftPanel->setObjectName("panel");
    leftPanel->setMinimumWidth(280);
    auto *leftLayout = new QVBoxLayout(leftPanel);
    leftLayout->setContentsMargins(14, 14, 14, 14);
    leftLayout->setSpacing(10);
    auto *leftHeading = new QLabel("行业 SOP 工作流模板", leftPanel);
    leftHeading->setObjectName("sectionTitle");
    leftLayout->addWidget(leftHeading);
    templateList_ = new QListWidget(leftPanel);
    templateList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    templateList_->setTextElideMode(Qt::ElideRight);
    leftLayout->addWidget(templateList_, 1);
    templateMeta_ = new QLabel(leftPanel);
    templateMeta_->setObjectName("mono");
    templateMeta_->setStyleSheet("color:#B7A4FF;font-family:'Cascadia Mono','Microsoft YaHei UI';font-size:11px;font-weight:600;");
    leftLayout->addWidget(templateMeta_);
    templateDesc_ = new QLabel(leftPanel);
    templateDesc_->setWordWrap(true);
    templateDesc_->setStyleSheet("background:#11141D;border:1px solid #222736;padding:10px 12px;border-radius:8px;color:#CFCBF5;font-size:12px;");
    leftLayout->addWidget(templateDesc_);

    // ---- Center: Run Controls + Interactive 2D DAG Canvas Card ----
    auto *centerPanel = new QFrame(splitter);
    centerPanel->setObjectName("panel");
    auto *centerLayout = new QVBoxLayout(centerPanel);
    centerLayout->setContentsMargins(16, 14, 16, 14);
    centerLayout->setSpacing(9);

    auto *briefRow = new QHBoxLayout;
    briefRow->setSpacing(8);
    auto *briefHeading = new QLabel("任务输入与 DAG 调度画布", centerPanel);
    briefHeading->setObjectName("sectionTitle");
    briefRow->addWidget(briefHeading);
    briefRow->addStretch();

    tierPicker_ = new QComboBox(centerPanel);
    tierPicker_->setObjectName("workflowTierPicker");
    tierPicker_->setFixedHeight(30);
    tierPicker_->addItem("终稿档（全质量）", "final");
    tierPicker_->addItem("草稿档（优先本机免费）", "draft");
    briefRow->addWidget(tierPicker_);

    topologyPicker_ = new QComboBox(centerPanel);
    topologyPicker_->setFixedHeight(30);
    topologyPicker_->addItem("自动混合路由", "");
    topologyPicker_->addItem("优先在线 API", "online");
    topologyPicker_->addItem("优先本机引擎", "local");
    topologyPicker_->addItem("优先私有服务器", "remote_server");
    briefRow->addWidget(topologyPicker_);
    centerLayout->addLayout(briefRow);

    briefInput_ = new QPlainTextEdit(centerPanel);
    briefInput_->setPlaceholderText("输入本次创作或批量任务需求（例如：雨夜霓虹科幻预告片 / 旗舰耳机主图套图 / 行业趋势研报）");
    briefInput_->setMaximumHeight(64);
    centerLayout->addWidget(briefInput_);

    auto *actionRow = new QHBoxLayout;
    actionRow->setSpacing(7);
    runBtn_ = new QPushButton("一键启动工作流", centerPanel);
    runBtn_->setObjectName("primary");
    runBtn_->setProperty("primary", true);
    runBtn_->setFixedHeight(32);
    runBtn_->setCursor(Qt::PointingHandCursor);
    approveBtn_ = new QPushButton("批准审核门禁", centerPanel);
    approveBtn_->setFixedHeight(32);
    approveBtn_->setCursor(Qt::PointingHandCursor);
    rerunBtn_ = new QPushButton("单点重跑（跳过缓存）", centerPanel);
    rerunBtn_->setFixedHeight(32);
    rerunBtn_->setCursor(Qt::PointingHandCursor);

    graphModeBtn_ = new QPushButton("2D 画布", centerPanel);
    graphModeBtn_->setObjectName("workflowGraphModeBtn");
    graphModeBtn_->setProperty("chip", true);
    graphModeBtn_->setCheckable(true);
    graphModeBtn_->setChecked(true);
    graphModeBtn_->setFixedHeight(30);

    listModeBtn_ = new QPushButton("列表", centerPanel);
    listModeBtn_->setObjectName("workflowListModeBtn");
    listModeBtn_->setProperty("chip", true);
    listModeBtn_->setCheckable(true);
    listModeBtn_->setFixedHeight(30);

    fitGraphBtn_ = new QPushButton("适配视图", centerPanel);
    fitGraphBtn_->setProperty("chip", true);
    fitGraphBtn_->setFixedHeight(30);

    actionRow->addWidget(runBtn_);
    actionRow->addWidget(approveBtn_);
    actionRow->addWidget(rerunBtn_);
    actionRow->addStretch();
    actionRow->addWidget(graphModeBtn_);
    actionRow->addWidget(listModeBtn_);
    actionRow->addWidget(fitGraphBtn_);
    centerLayout->addLayout(actionRow);

    runMetrics_ = new QLabel("选择左侧 SOP 模板并点击「一键启动工作流」，可拖拽/滚轮缩放 2D 节点图。", centerPanel);
    runMetrics_->setStyleSheet("color:#B7A4FF;font-size:12px;font-weight:600;padding:1px 2px;");
    centerLayout->addWidget(runMetrics_);

    dagStack_ = new QStackedWidget(centerPanel);
    graphView_ = new WorkflowGraphView(dagStack_);
    nodeList_ = new QListWidget(dagStack_);
    dagStack_->addWidget(graphView_);
    dagStack_->addWidget(nodeList_);
    dagStack_->setCurrentWidget(graphView_);
    centerLayout->addWidget(dagStack_, 1);

    // ---- Right: Dual-Layer QC & Execution Inspector Card ----
    auto *rightPanel = new QFrame(splitter);
    rightPanel->setObjectName("panel");
    rightPanel->setMinimumWidth(300);
    auto *rightLayout = new QVBoxLayout(rightPanel);
    rightLayout->setContentsMargins(14, 14, 14, 14);
    rightLayout->setSpacing(10);

    auto *rightHeading = new QLabel("节点质检与执行透视", rightPanel);
    rightHeading->setObjectName("sectionTitle");
    rightLayout->addWidget(rightHeading);

    // Summary HUD card inside inspector
    auto *hudCard = new QFrame(rightPanel);
    hudCard->setStyleSheet("QFrame { background:#10131C; border:1px solid #222736; border-radius:9px; }");
    auto *hud = new QVBoxLayout(hudCard);
    hud->setContentsMargins(12, 10, 12, 10);
    hud->setSpacing(6);

    inspTitle_ = new QLabel("选择画布中的任意节点", hudCard);
    inspTitle_->setStyleSheet("border:0;background:transparent;color:#FFFFFF;font-size:13px;font-weight:700;");
    inspTitle_->setWordWrap(true);
    inspBadges_ = new QLabel("待执行 · 双层质检就绪", hudCard);
    inspBadges_->setStyleSheet("border:0;background:transparent;color:#9EA4B8;font-size:11px;font-weight:600;");
    inspBadges_->setWordWrap(true);

    auto *qcGrid = new QGridLayout;
    qcGrid->setHorizontalSpacing(8);
    qcGrid->setVerticalSpacing(5);
    auto *hardLbl = new QLabel("硬技术 QC", hudCard);
    hardLbl->setStyleSheet("border:0;background:transparent;color:#8B91A6;font-size:11px;font-weight:600;");
    hardQcBar_ = new QProgressBar(hudCard);
    hardQcBar_->setRange(0, 100);
    hardQcBar_->setValue(100);
    hardQcBar_->setFormat("%p%");
    hardQcBar_->setFixedHeight(16);
    hardQcBar_->setStyleSheet("QProgressBar { background:#1C202B; border-radius:4px; color:#FFFFFF; font-size:10px; font-weight:700; text-align:center; }"
                              "QProgressBar::chunk { background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #2FB886,stop:1 #4CD99A); border-radius:4px; }");
    auto *semLbl = new QLabel("视觉语义 QC", hudCard);
    semLbl->setStyleSheet("border:0;background:transparent;color:#8B91A6;font-size:11px;font-weight:600;");
    semQcBar_ = new QProgressBar(hudCard);
    semQcBar_->setRange(0, 100);
    semQcBar_->setValue(100);
    semQcBar_->setFormat("%p%");
    semQcBar_->setFixedHeight(16);
    semQcBar_->setStyleSheet("QProgressBar { background:#1C202B; border-radius:4px; color:#FFFFFF; font-size:10px; font-weight:700; text-align:center; }"
                             "QProgressBar::chunk { background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #7455F2,stop:1 #A990FF); border-radius:4px; }");
    qcGrid->addWidget(hardLbl, 0, 0);
    qcGrid->addWidget(hardQcBar_, 0, 1);
    qcGrid->addWidget(semLbl, 1, 0);
    qcGrid->addWidget(semQcBar_, 1, 1);

    inspRouteMeta_ = new QLabel("算力拓扑：自动混合路由", hudCard);
    inspRouteMeta_->setStyleSheet("border:0;background:transparent;font-family:'Cascadia Mono','Microsoft YaHei UI';color:#AEB4C7;font-size:11px;");
    inspRouteMeta_->setWordWrap(true);

    inspPreview_ = new QLabel(hudCard);
    inspPreview_->setAlignment(Qt::AlignCenter);
    inspPreview_->setStyleSheet("border:1px solid #222736;border-radius:6px;background:#0B0D14;");
    inspPreview_->setMaximumHeight(120);
    inspPreview_->hide();

    openOutputBtn_ = new QPushButton("打开产物目录", hudCard);
    openOutputBtn_->setProperty("chip", true);
    openOutputBtn_->setFixedHeight(28);
    openOutputBtn_->hide();

    hud->addWidget(inspTitle_);
    hud->addWidget(inspBadges_);
    hud->addLayout(qcGrid);
    hud->addWidget(inspRouteMeta_);
    hud->addWidget(inspPreview_);
    hud->addWidget(openOutputBtn_);
    rightLayout->addWidget(hudCard);

    nodeInspector_ = new QPlainTextEdit(rightPanel);
    nodeInspector_->setReadOnly(true);
    nodeInspector_->setStyleSheet(
        "QPlainTextEdit { background:#0E1118; border:1px solid #222736; border-radius:8px; padding:10px;"
        "font-family:'Cascadia Mono','Consolas','Microsoft YaHei UI'; font-size:12px; color:#DCDCE6; }");
    rightLayout->addWidget(nodeInspector_, 1);

    splitter->setStretchFactor(0, 2);
    splitter->setStretchFactor(1, 4);
    splitter->setStretchFactor(2, 2);
    splitter->setSizes({300, 720, 380});
    bodyLayout->addWidget(splitter, 1);
    root->addWidget(bodyWrap, 1);

    connect(back, &QPushButton::clicked, this, &WorkflowStudio::backRequested);
    connect(templateList_, &QListWidget::currentRowChanged, this, [this](int) { loadSelectedTemplate(); });
    connect(runBtn_, &QPushButton::clicked, this, &WorkflowStudio::startSelectedWorkflow);
    connect(approveBtn_, &QPushButton::clicked, this, &WorkflowStudio::approveSelectedNode);
    connect(rerunBtn_, &QPushButton::clicked, this, &WorkflowStudio::rerunSelectedNode);
    connect(exportBtn, &QPushButton::clicked, this, &WorkflowStudio::exportSelectedTemplate);
    connect(importBtn, &QPushButton::clicked, this, &WorkflowStudio::importTemplate);
    connect(graphModeBtn_, &QPushButton::clicked, this, [this] {
        graphModeBtn_->setChecked(true);
        listModeBtn_->setChecked(false);
        dagStack_->setCurrentWidget(graphView_);
        fitGraphBtn_->setVisible(true);
        graphView_->fitGraph();
    });
    connect(listModeBtn_, &QPushButton::clicked, this, [this] {
        listModeBtn_->setChecked(true);
        graphModeBtn_->setChecked(false);
        dagStack_->setCurrentWidget(nodeList_);
        fitGraphBtn_->setVisible(false);
    });
    connect(fitGraphBtn_, &QPushButton::clicked, this, [this] { graphView_->fitGraph(); });
    connect(openOutputBtn_, &QPushButton::clicked, this, [this] {
        if (activeArtifactPath_.isEmpty()) return;
        const QFileInfo fi(activeArtifactPath_);
        const QString dir = fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath();
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    connect(nodeList_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= nodeList_->count()) return;
        selectNode(nodeList_->item(row)->data(Qt::UserRole).toString(), false);
    });

    reloadTemplates();
}

void WorkflowStudio::setProjectId(const QString &projectId) {
    projectId_ = projectId;
    const auto runs = WorkflowEngine::listRuns(store_, projectId_);
    if (!runs.isEmpty()) {
        activeRun_ = runs.first().toObject();
        renderActiveRun();
    }
}

void WorkflowStudio::reloadTemplates(const QString &selectId) {
    templates_ = WorkflowEngine::listTemplates(store_);
    templateList_->clear();
    int targetRow = 0;
    for (int i = 0; i < templates_.size(); ++i) {
        const auto wf = templates_[i].toObject();
        const QString id = wf["id"].toString();
        auto *item = new QListWidgetItem(
            QString("[%1] %2").arg(wf["pack"].toString("core"), wf["name"].toString(id)), templateList_);
        item->setData(Qt::UserRole, id);
        if (!selectId.isEmpty() && id == selectId) targetRow = i;
    }
    if (templateList_->count() > 0) templateList_->setCurrentRow(targetRow);
    loadSelectedTemplate();
}

void WorkflowStudio::rebuildDagVisuals(const Object &workflow, const Object &nodeStates, const Object &nodeOutputs) {
    const auto nodes = workflow["nodes"].toArray();
    if (selectedNodeId_.isEmpty() && !nodes.isEmpty()) {
        selectedNodeId_ = nodes.first().toObject()["id"].toString();
    }

    // Update list view
    nodeList_->blockSignals(true);
    nodeList_->clear();
    int selRow = 0;
    bool hasWaitingGate = false;
    for (int i = 0; i < nodes.size(); ++i) {
        const auto n = nodes[i].toObject();
        const QString nid = n["id"].toString();
        const auto st = nodeStates[nid].toObject();
        const QString status = st["status"].toString("pending");
        if (status == "waiting_approval") hasWaitingGate = true;
        const QString provider = st["provider_id"].toString();
        const QString dep = deploymentLabel(st["deployment"].toString());
        const double score = st["qc_score"].toDouble(1.0);
        const QString extra = provider.isEmpty()
                                  ? st["error"].toString(st["message"].toString(n["type"].toString()))
                                  : QString("%1 [%2] · QC %3 · %4 ms")
                                        .arg(provider, dep)
                                        .arg(score, 0, 'f', 2)
                                        .arg(int(st["latency_ms"].toDouble()));
        auto *item = new QListWidgetItem(
            QString("%1  |  %2  —  %3").arg(nodeStatusBadge(status), n["title"].toString(), extra), nodeList_);
        item->setData(Qt::UserRole, nid);
        if (nid == selectedNodeId_) selRow = i;
    }
    if (nodeList_->count() > 0) nodeList_->setCurrentRow(selRow);
    nodeList_->blockSignals(false);

    // Highlight approve button in amber when a human_gate is paused
    approveBtn_->setStyleSheet(
        hasWaitingGate
            ? "QPushButton { background:rgba(240,182,90,0.22); border:1px solid #F0B65A; color:#FFE0A3; font-weight:700; }"
              "QPushButton:hover { background:rgba(240,182,90,0.34); }"
            : QString());

    // Render 2D visual DAG graph
    graphView_->renderDag(workflow, nodeStates, nodeOutputs, selectedNodeId_,
                          [this](const QString &nid) { selectNode(nid, true); });
    selectNode(selectedNodeId_, false);
}

void WorkflowStudio::selectNode(const QString &nodeId, bool syncList) {
    if (nodeId.isEmpty()) return;
    selectedNodeId_ = nodeId;
    graphView_->highlightSelection(nodeId);
    if (syncList) {
        nodeList_->blockSignals(true);
        for (int i = 0; i < nodeList_->count(); ++i) {
            if (nodeList_->item(i)->data(Qt::UserRole).toString() == nodeId) {
                nodeList_->setCurrentRow(i);
                break;
            }
        }
        nodeList_->blockSignals(false);
    }

    const int tplRow = templateList_->currentRow();
    const auto wf = !activeRun_.isEmpty()
                        ? activeRun_["workflow"].toObject()
                        : (tplRow >= 0 && tplRow < templates_.size() ? templates_[tplRow].toObject() : Object{});
    Object nodeSpec;
    for (const auto &entry : wf["nodes"].toArray()) {
        if (entry.toObject()["id"].toString() == nodeId) {
            nodeSpec = entry.toObject();
            break;
        }
    }

    const auto runStateVal = activeRun_["node_states"].toObject().value(nodeId);
    const auto runOutVal = activeRun_["node_outputs"].toObject().value(nodeId);
    const auto st = runStateVal.toObject();
    const auto out = runOutVal.toObject();
    const QString status = st["status"].toString("pending");

    inspTitle_->setText(nodeSpec["title"].toString(nodeId));
    const QString tier = st["quality_tier"].toString(tierPicker_->currentData().toString());
    const QString mode = st["execution_mode"].toString();
    QString badgeLine = QString("%1 · 类型 %2 · 档位 %3")
                            .arg(nodeStatusBadge(status), nodeTypeTag(nodeSpec["type"].toString()),
                                 tier == "draft" ? "草稿" : "终稿");
    if (st["escalated"].toBool(false)) badgeLine += " · ↑ 已自动升级算力";
    if (mode == "local_preview") badgeLine += " · 本地预演";
    else if (mode == "live") badgeLine += " · 实机调用";
    inspBadges_->setText(badgeLine);

    const auto qcBreak = st["qc_breakdown"].toObject();
    const int hardPct = status == "pending" ? 100 : qRound(qcBreak["hard_score"].toDouble(st["qc_score"].toDouble(1.0)) * 100.0);
    const int semPct = status == "pending" ? 100 : qRound(qcBreak["semantic_score"].toDouble(st["qc_score"].toDouble(1.0)) * 100.0);
    hardQcBar_->setValue(qBound(0, hardPct, 100));
    semQcBar_->setValue(qBound(0, semPct, 100));

    if (st.isEmpty()) {
        inspRouteMeta_->setText("尚未执行 · 点击「一键启动工作流」后产出实时质检与回退链");
    } else {
        inspRouteMeta_->setText(QString("线路: %1 [%2] · 尝试 %3 次 · 耗时 %4ms · 估费 ¥%5")
                                    .arg(st["provider_id"].toString("builtin-local"),
                                         deploymentLabel(st["deployment"].toString()))
                                    .arg(st["attempts"].toInt())
                                    .arg(int(st["latency_ms"].toDouble()))
                                    .arg(st["estimated_cost_cny"].toDouble(), 0, 'f', 2));
    }

    // Preview image & output folder button
    activeArtifactPath_ = out["delivery_dir"].toString(out["file_path"].toString(out["manifest_path"].toString(out["srt_path"].toString())));
    openOutputBtn_->setVisible(!activeArtifactPath_.isEmpty() && QFileInfo::exists(activeArtifactPath_));
    const QString imgPath = out["file_path"].toString();
    if (!imgPath.isEmpty() && QFileInfo::exists(imgPath)) {
        QPixmap px(imgPath);
        if (!px.isNull()) {
            inspPreview_->setPixmap(px.scaled(260, 116, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            inspPreview_->show();
        } else {
            inspPreview_->hide();
        }
    } else {
        inspPreview_->hide();
    }

    if (st.isEmpty()) {
        const Object detail{{"node_id", nodeId},
                            {"status", "pending（待执行，点击「一键启动工作流」后产出实时双层质检与回退链）"},
                            {"definition", nodeSpec}};
        nodeInspector_->setPlainText(QString::fromUtf8(json(detail, true)));
    } else {
        const Object detail{{"node_id", nodeId},
                            {"definition", nodeSpec},
                            {"state", st},
                            {"output", out}};
        nodeInspector_->setPlainText(QString::fromUtf8(json(detail, true)));
    }
}

void WorkflowStudio::loadSelectedTemplate() {
    const int row = templateList_->currentRow();
    if (row < 0 || row >= templates_.size()) return;
    const auto wf = templates_[row].toObject();
    templateDesc_->setText(wf["description"].toString());
    int gateCount = 0;
    for (const auto &n : wf["nodes"].toArray()) {
        if (n.toObject()["type"].toString() == "human_gate") ++gateCount;
    }
    templateMeta_->setText(QString("DAG 节点 %1 个 · 人工门禁 %2 处 · Pack: %3")
                               .arg(wf["nodes"].toArray().size())
                               .arg(gateCount)
                               .arg(wf["pack"].toString("core")));

    if (activeRun_.isEmpty() || activeRun_["workflow_id"] != wf["id"]) {
        activeRun_ = {};
        selectedNodeId_.clear();
        runMetrics_->setText(QString("模板就绪 · 共 %1 个 DAG 节点 · 拖拽可平移，Ctrl+滚轮缩放")
                                 .arg(wf["nodes"].toArray().size()));
        rebuildDagVisuals(wf, {}, {});
    }
}

void WorkflowStudio::renderActiveRun() {
    if (activeRun_.isEmpty()) return;
    const auto wf = activeRun_["workflow"].toObject();
    const auto states = activeRun_["node_states"].toObject();
    const auto outputs = activeRun_["node_outputs"].toObject();
    const auto metrics = activeRun_["metrics"].toObject();
    const QString tierLabel = activeRun_["quality_tier"].toString() == "draft" ? "草稿档" : "终稿档";
    runMetrics_->setText(QString("运行 %1 [%2] · 状态：%3 · 通过 %4/%5 · ⚡ 缓存命中 %6 · ⏸ 待审批 %7 · 需复核 %8")
                             .arg(activeRun_["id"].toString().left(10), tierLabel, activeRun_["status"].toString())
                             .arg(metrics["passed_nodes"].toInt())
                             .arg(metrics["total_nodes"].toInt())
                             .arg(metrics["cache_hits"].toInt())
                             .arg(metrics["waiting_nodes"].toInt())
                             .arg(metrics["failed_nodes"].toInt()));

    // Auto-select waiting human_gate if present for one-click approval
    for (const auto &entry : wf["nodes"].toArray()) {
        const QString nid = entry.toObject()["id"].toString();
        if (states[nid].toObject()["status"].toString() == "waiting_approval") {
            selectedNodeId_ = nid;
            break;
        }
    }
    rebuildDagVisuals(wf, states, outputs);
}

void WorkflowStudio::startSelectedWorkflow() {
    const int row = templateList_->currentRow();
    if (row < 0 || row >= templates_.size()) return;
    const auto wf = templates_[row].toObject();
    const QString brief = briefInput_->toPlainText().trimmed().isEmpty()
                              ? QStringLiteral("雨夜霓虹天台科幻预告片 · 15秒高一致性成片示例")
                              : briefInput_->toPlainText().trimmed();
    try {
        activeRun_ = WorkflowEngine::startRun(store_, projectId_.isEmpty() ? QStringLiteral("default") : projectId_, wf,
                                              Object{{"brief", brief}}, topologyPicker_->currentData().toString(), {}, {},
                                              tierPicker_->currentData().toString());
        renderActiveRun();
    } catch (const std::exception &e) {
        runMetrics_->setText("启动失败：" + QString::fromUtf8(e.what()));
    }
}

void WorkflowStudio::approveSelectedNode() {
    if (activeRun_.isEmpty()) return;
    QString nid = selectedNodeId_;
    const auto states = activeRun_["node_states"].toObject();
    if (states[nid].toObject()["status"].toString() != "waiting_approval") {
        // Auto-find any waiting human_gate for effortless one-click approval
        for (auto it = states.begin(); it != states.end(); ++it) {
            if (it.value().toObject()["status"].toString() == "waiting_approval") {
                nid = it.key();
                break;
            }
        }
    }
    if (nid.isEmpty()) return;
    try {
        activeRun_ = WorkflowEngine::approveGate(store_, activeRun_["id"].toString(), nid, "工作台人工确认通过");
        renderActiveRun();
    } catch (const std::exception &e) {
        runMetrics_->setText("审批提示：" + QString::fromUtf8(e.what()));
    }
}

void WorkflowStudio::rerunSelectedNode() {
    if (activeRun_.isEmpty() || selectedNodeId_.isEmpty()) return;
    try {
        activeRun_ = WorkflowEngine::rerunNode(store_, activeRun_["id"].toString(), selectedNodeId_, true);
        renderActiveRun();
    } catch (const std::exception &e) {
        runMetrics_->setText("单点重跑失败：" + QString::fromUtf8(e.what()));
    }
}

void WorkflowStudio::exportSelectedTemplate() {
    const int row = templateList_->currentRow();
    if (row < 0 || row >= templates_.size()) return;
    const auto wf = templates_[row].toObject();
    const QString path = QFileDialog::getSaveFileName(this, "导出工作流模板", wf["id"].toString() + ".json", "JSON (*.json)");
    if (path.isEmpty()) return;
    writeBytes(path, json(wf, true));
    runMetrics_->setText("已导出工作流模板：" + path);
}

void WorkflowStudio::importTemplate() {
    const QString path = QFileDialog::getOpenFileName(this, "导入工作流模板 JSON", QString(), "JSON (*.json)");
    if (path.isEmpty()) return;
    try {
        const auto wf = readJson(path);
        WorkflowEngine::saveTemplate(store_, wf);
        reloadTemplates(wf["id"].toString());
        runMetrics_->setText("已导入工作流模板：" + wf["name"].toString());
    } catch (const std::exception &e) {
        runMetrics_->setText("导入失败：" + QString::fromUtf8(e.what()));
    }
}
