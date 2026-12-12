#include "window.h"
#include "model-selection.h"
#include <algorithm>
#include <numeric>

namespace {
void waitFor(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
Object stats(QVector<double> values) {
    if (values.isEmpty())
        return {{"count", 0}};
    std::sort(values.begin(), values.end());
    return {{"count", values.size()},
            {"mean_ms", std::accumulate(values.begin(), values.end(), 0.) / values.size()},
            {"p95_ms", values[qMin(values.size() - 1, qsizetype(values.size() * .95))]},
            {"max_ms", values.last()}};
}
} // namespace
void Window::runPerformanceTest(const QString &report) {
    QDir().mkpath(QFileInfo(report).absolutePath());
    refreshTimer_.stop();
    Object p = store_.create("本地性能验证样例", "本地合成数据，用于相同负载对照。\n人物打开木门。\n");
    p = ModelSelection::choose(store_, p["id"].toString(), p["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
    Array shots;
    for (int i = 0; i < 24; ++i)
        shots.append(Object{
            {"id", QString("SH%1").arg(i + 1, 3, 10, QChar('0'))}, {"title", "场景镜头"}, {"duration", 4}});
    p = store_.save(p["id"].toString(), p["revision"].toInt(), {{"shots", shots}}, "性能验证数据");
    for (int i = 0; i < 12; ++i) {
        auto j = store_.enqueue(
            p["id"].toString(), "generation",
            {{"purpose", "storyboard"}, {"shot_id", QString("SH%1").arg(i + 1, 3, 10, QChar('0'))}});
        j["status"] = "succeeded";
        store_.putJob(j);
    }
    loadProject(p["id"].toString());
    root_->setCurrentWidget(archive_);
    Array cases;
    for (auto size : QList<QSize>{{1440, 940}, {1920, 1080}}) {
        setFixedSize(size);
        waitFor(300);
        archive_->profiling = true;
        archive_->profileClock.start();
        archive_->profileBuildMs.clear();
        QVector<double> intervals, eventGaps;
        QElapsedTimer tickClock;
        tickClock.start();
        QTimer probe;
        probe.setTimerType(Qt::PreciseTimer);
        probe.setInterval(8);
        connect(&probe, &QTimer::timeout, &probe, [&] {
            eventGaps.append(tickClock.nsecsElapsed() / 1e6);
            tickClock.restart();
        });
        probe.start();
        for (int i = 0; i < 12; ++i) {
            archive_->profilePaintTimes.clear();
            archive_->findChild<QPushButton *>("archiveCategory" + QString::number(i % 4))->click();
            waitFor(520);
            const auto &times = archive_->profilePaintTimes;
            for (int n = 1; n < times.size(); ++n)
                intervals.append(times[n] - times[n - 1]);
        }
        probe.stop();
        archive_->profiling = false;
        auto paintStats = stats(intervals);
        int late = 0;
        for (double interval : intervals)
            if (interval > 25)
                ++late;
        cases.append(Object{{"size", QString("%1x%2").arg(width()).arg(height())},
                            {"device_pixel_ratio", devicePixelRatioF()},
                            {"screen_hz", screen()->refreshRate()},
                            {"renderer", archive_->renderer_},
                            {"background_build", stats(archive_->profileBuildMs)},
                            {"animation_intervals", paintStats},
                            {"application_fps", 1000 / paintStats["mean_ms"].toDouble(1000)},
                            {"frames_over_25ms", late},
                            {"event_loop", stats(eventGaps)}});
    }
    for (int i = 0; i < 40; ++i) {
        auto j = store_.enqueue(p["id"].toString(), "agent",
                                {{"text", QString("本地性能回归对话 %1，请继续导演设计。").arg(i + 1)}});
        j["status"] = "succeeded";
        j["result"] =
            Object{{"summary", QString("## 导演设计\n\n**本地性能样例**\n\n- 保持场景连续。\n- "
                                       "查看阶段成果。\n\n关于当前项目设置，宽银幕画幅，24 fps。\n\n")
                                   .repeated(8)}};
        store_.putJob(j);
    }
    root_->setCurrentWidget(workspace_);
    setFixedSize(1440, 940);
    showStage(0);
    waitFor(300);
    auto latest = store_.jobs(p["id"].toString()).first().toObject();
    QVector<double> chatMs;
    for (int i = 0; i < 20; ++i) {
        auto result = latest["result"].toObject();
        result["summary"] = result["summary"].toString() + "继续推进。";
        latest["result"] = result;
        store_.putJob(latest);
        QElapsedTimer timer;
        timer.start();
        emit engine_.changed(p["id"].toString());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QCoreApplication::processEvents();
        chatMs.append(timer.nsecsElapsed() / 1e6);
        waitFor(50);
    }
    messages_->verticalScrollBar()->setValue(0);
    grab().save(QFileInfo(report).absolutePath() + "/chat-font.png");
    writeBytes(report, json(Object{{"archive", cases},
                                   {"chat_updates", stats(chatMs)},
                                   {"scope", "same isolated fixture, actual QWidget animation paint cadence "
                                             "and CPU render time; not display scanout FPS"},
                                   {"chat_turns", 40},
                                   {"shots", 24},
                                   {"generation_tasks", 12}},
                            true));
    QCoreApplication::quit();
}
