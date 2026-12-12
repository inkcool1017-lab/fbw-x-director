#include "window.h"
#include "model-selection.h"
#include "access.h"
#include "companion.h"
#include <cmath>

namespace {
void waitFrames(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}
}

void Window::runArchiveTests(const QString &directory) {
    QDir().mkpath(directory);
    refreshTimer_.stop();
    Array checks;
    auto record = [&](const QString &name, bool passed, Object details = {}) {
        details["name"] = name;
        details["passed"] = passed;
        checks.append(details);
        writeBytes(directory + "/archive-tests.json", json(Object{{"checks", checks}, {"running", true}}, true));
    };
    try {
        auto project = store_.create("档案首页 · 长标题与密集记录验证", QString("原稿内容。\n").repeated(120));
        project = ModelSelection::choose(store_, project["id"].toString(), project["revision"].toInt(),
            "wan3", {}, {{"actor", "user_interface"}});
        Array shots, assets;
        for (int index = 0; index < 19; ++index)
            shots.append(Object{{"id", QString("S%1").arg(index + 1, 2, 10, QChar('0'))},
                {"title", "角色停下脚步，转身看向远处的灯光"}, {"duration", 3}});
        for (int index = 0; index < 17; ++index)
            assets.append(Object{{"id", QString("asset-long-identifier-%1-character-healed").arg(index)},
                {"title", QString("角色资产 %1 · 夜景外套与背包状态").arg(index + 1)}, {"kind", "character"},
                {"description", QString("角色与衣物的完整设定。\n").repeated(20)}, {"versions", Array{}}, {"adopted", ""}});
        project = store_.save(project["id"].toString(), project["revision"].toInt(), {{"shots", shots}, {"assets", assets}}, "隔离档案测试资料");
        for (int index = 0; index < 96; ++index) {
            auto job = store_.enqueue(project["id"].toString(), "generation",
                {{"plan", Object{{"target_id", QString("video_G%1").arg(index + 1)}, {"purpose", "canvas"}, {"media_type", "video"}}}});
            job["status"] = "succeeded";
            store_.putJob(job);
        }
        loadProject(project["id"].toString());
        root_->setCurrentWidget(archive_);
        resize(1440, 940);
        waitFrames(100);
        bool firstLayout = true;
        for (auto button : archive_->navigation_->findChildren<QPushButton *>()) {
            if (button->isHidden()) continue;
            firstLayout = firstLayout && button->height() >= button->sizeHint().height() &&
                archive_->navigation_->rect().contains(QRect(button->mapTo(archive_->navigation_, QPoint()), button->size()));
        }
        record("首次打开档案首页两行导航完整显示", firstLayout);
        archive_->changeCategory(2);
        waitFrames(100);
        const double intermediateBank = archive_->cameraBank_;
        waitFrames(380);
        record("分类平移包含中间帧并到达目标列", intermediateBank > 1 && intermediateBank < 2 && std::abs(archive_->cameraBank_ - 2) < .001,
            {{"intermediate_bank", intermediateBank}, {"final_bank", archive_->cameraBank_}});
        archive_->select(14);
        waitFrames(100);
        const double intermediateSlot = archive_->cameraSlot_;
        grab().save(directory + "/archive-motion-middle.png");
        waitFrames(380);
        record("档案纵向平移包含中间帧并到达目标项", intermediateSlot > 0 && intermediateSlot < 14 && std::abs(archive_->cameraSlot_ - 14) < .001,
            {{"intermediate_slot", intermediateSlot}, {"final_slot", archive_->cameraSlot_}});
        bool clicked = false;
        for (auto plate : archive_->plates_) {
            if (plate.category != 1 || plate.slot < 1 || plate.slot >= 19) continue;
            const auto point = plate.top.boundingRect().center();
            if (!archive_->rect().contains(point.toPoint())) continue;
            bool front = false;
            for (auto it = archive_->plates_.crbegin(); it != archive_->plates_.crend(); ++it) {
                if (!it->hit.containsPoint(point, Qt::OddEvenFill)) continue;
                front = it->category == plate.category && it->slot == plate.slot;
                break;
            }
            if (!front) continue;
            QMouseEvent press(QEvent::MouseButtonPress, point, point, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease, point, point, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(archive_, &press);
            QApplication::sendEvent(archive_, &release);
            clicked = true;
            break;
        }
        waitFrames(480);
        record("点击相邻列档案同时完成横向与纵向平移", clicked && archive_->category_ == 1 && std::abs(archive_->cameraBank_ - 1) < .001,
            {{"clicked", clicked}, {"final_bank", archive_->cameraBank_}});
        archive_->closeRecord();
        archive_->moveCamera(2, 8, false);
        const QPointF origin(500, 470), destination = origin + QPointF(120, -20);
        QMouseEvent dragPress(QEvent::MouseButtonPress, origin, origin, Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
        QMouseEvent dragMove(QEvent::MouseMove, destination, destination, Qt::NoButton, Qt::MiddleButton, Qt::NoModifier);
        QMouseEvent dragRelease(QEvent::MouseButtonRelease, destination, destination, Qt::MiddleButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(archive_, &dragPress);
        QApplication::sendEvent(archive_, &dragMove);
        const bool moved = std::abs(archive_->cameraBank_ - 2) > .01 || std::abs(archive_->cameraSlot_ - 8) > .01;
        QApplication::sendEvent(archive_, &dragRelease);
        waitFrames(480);
        record("拖动平移镜头并平滑停靠到档案", moved && !archive_->detailOpen_ &&
            std::abs(archive_->cameraBank_ - archive_->category_) < .001 &&
            std::abs(archive_->cameraSlot_ - archive_->selected_[archive_->category_]) < .001);
        const int selected = archive_->selected_[archive_->category_];
        QWheelEvent horizontal(origin, origin, {}, {120, 0}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(archive_, &horizontal);
        record("水平滚轮事件保持当前档案", archive_->selected_[archive_->category_] == selected);
        bool partial = true;
        for (int index = 0; index < 4; ++index) {
            QWheelEvent wheel(origin, origin, {}, {0, 30}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(archive_, &wheel);
            if (index < 3) partial = partial && archive_->selected_[archive_->category_] == selected;
        }
        record("高精度滚轮累计完整步长后切换一次", partial && archive_->selected_[archive_->category_] == selected - 1);
        archive_->select(13);
        waitFrames(40);
        archive_->changeCategory(3);
        archive_->select(20);
        waitFrames(480);
        record("快速连续输入仍到达最后选择的列与档案", std::abs(archive_->cameraBank_ - 3) < .001 && std::abs(archive_->cameraSlot_ - 20) < .001);
        archive_->moveCamera(2, 7, false);
        const auto selectedId = archive_->groups_[2][archive_->selected_[2]]["id"].toString();
        auto reordered = assets;
        for (int index = 0; index < assets.size(); ++index) reordered[index] = assets[assets.size() - index - 1];
        project = store_.save(project["id"].toString(), project["revision"].toInt(), {{"assets", reordered}}, "隔离资料重排");
        archive_->setProjects(store_.projects(), project);
        record("资料更新按档案身份保留当前选择", archive_->groups_[2][archive_->selected_[2]]["id"] == selectedId &&
            std::abs(archive_->cameraSlot_ - archive_->selected_[2]) < .001);
        for (const auto &size : QList<QSize>{{800, 620}, {1024, 700}, {1440, 940}, {1920, 1080}}) {
            resize(size);
            archive_->setFixedSize(size);
            archive_->changeCategory(2);
            archive_->select(14, false);
            waitFrames(100);
            bool contained = archive_->rect().contains(archive_->navigation_->geometry()) &&
                archive_->rect().contains(archive_->inspector_->geometry());
            bool captions = true;
            Array clipped;
            for (auto button : archive_->findChildren<QPushButton *>()) {
                if (!button->isVisible()) continue;
                const auto bounds = QRect(button->mapTo(archive_, QPoint()), button->size());
                contained = contained && archive_->rect().contains(bounds);
                captions = captions && button->width() >= button->sizeHint().width() && button->height() >= button->sizeHint().height();
                if (button->width() < button->sizeHint().width() || button->height() < button->sizeHint().height())
                    clipped.append(Object{{"text", button->text()}, {"width", button->width()}, {"height", button->height()},
                        {"hint_width", button->sizeHint().width()}, {"hint_height", button->sizeHint().height()}});
            }
            const bool separated = !archive_->navigation_->geometry().intersects(archive_->inspector_->geometry()) &&
                !archive_->navigation_->geometry().intersects(archive_->chat_->geometry()) &&
                !archive_->navigation_->geometry().intersects(archive_->progress_->geometry());
            const auto suffix = QString("%1x%2").arg(size.width()).arg(size.height());
            record("档案首页布局与按钮文字完整 " + suffix, contained && captions && separated,
                {{"contained", contained}, {"captions", captions}, {"separated", separated}, {"clipped", clipped}});
            record("长资产编号使用可读档案标签 " + suffix, !archive_->fileNumber_->text().contains("asset-"));
            record("档案悬停提示隐藏内部编号 " + suffix, archive_->fileNumber_->toolTip().isEmpty());
            record("档案组件实际尺寸 " + suffix, archive_->size() == size);
            archive_->grab().save(directory + "/archive-assets-" + suffix + ".png");
            archive_->showRecord();
            waitFrames(40);
            bool detail = archive_->rect().contains(archive_->detail_->geometry());
            for (auto scroll : archive_->detail_->findChildren<QScrollArea *>())
                if (scroll->isVisible()) detail = detail && scroll->horizontalScrollBar()->maximum() == 0;
            record("长内容档案详情可以纵向阅读 " + suffix, detail);
            bool fullText = false;
            for (auto editor : archive_->detail_->findChildren<QPlainTextEdit *>())
                fullText = fullText || editor->toPlainText() == assets[2].toObject()["description"].toString();
            record("资产详情保留完整视觉设定 " + suffix, fullText);
            archive_->grab().save(directory + "/archive-detail-" + suffix + ".png");
            archive_->closeRecord();
        }
        auto other = store_.create("空项目切换验证");
        archive_->setProjects(store_.projects(), other);
        record("切换空项目复位档案机位并保留导入入口", archive_->cameraSlot_ == 0 && archive_->fileNumber_->isVisible() &&
            archive_->read_->text().contains("工作区"));
        for (const auto &check : companionTests(*archive_, directory)) checks.append(check);
    } catch (const std::exception &failure) {
        record("档案首页验证运行", false, {{"error", Access::publicText(QString::fromUtf8(failure.what()))}});
    }
    int failures = 0;
    for (const auto &value : checks) failures += !value.toObject()["passed"].toBool();
    writeBytes(directory + "/archive-tests.json", json(Object{{"checks", checks}, {"failures", failures}, {"paid_generation", false}}, true));
    QCoreApplication::exit(failures ? 1 : 0);
}
