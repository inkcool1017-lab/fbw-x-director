#include "edit-plan.h"
#include "direction-design.h"
#include "engine.h"
#include <QtGui/QFontMetrics>
#include <QtGui/QImageReader>
#include <QtGui/QPainter>
#include <cmath>

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
bool number(const QJsonValue &value) { return value.isDouble() && std::isfinite(value.toDouble()); }
Object find(const Array &items, const QString &id) {
    for (const auto &item : items) if (item.toObject()["id"] == id) return item.toObject();
    return {};
}
QString ffmpeg() { return QCoreApplication::applicationDirPath() + "/tools/ffmpeg.exe"; }
Array clocked(const Object &project) {
    const auto issues = DirectionDesign::productionIssues(project);
    need(issues.isEmpty(), issues.join("；"));
    const auto items = project["bible"].toObject()["edit_plan"].toObject()["clips"].toArray();
    need(!items.isEmpty(), "剪辑计划尚无条目");
    Array result; double cursor = 0;
    for (const auto &item : items) {
        auto clip = item.toObject();
        const auto name = clip["id"].toString();
        const double duration = clip["duration"].toDouble();
        need(duration > 0 && std::isfinite(duration) && cursor + duration <= 7200, "剪辑计划时长无效 · " + name);
        for (const auto key : {"start", "end"}) if (clip.contains(key))
            need(number(clip[key]) && std::abs(clip[key].toDouble() - (QString(key) == "start" ? cursor : cursor + duration)) < .001,
                 "剪辑计划的原顺序与共同时间不一致 · " + name + " · " + key);
        clip["start"] = cursor; cursor += duration; clip["end"] = cursor;
        result.append(clip);
    }
    return result;
}
QString renderBasis(const Object &project, const Object &clip) {
    const auto spec = project["spec"].toObject();
    return digest(Object{{"schema", "local-edit-card/1"}, {"kind", clip["kind"]}, {"text", clip["kind"] == "title" ? clip["text"] : QJsonValue("")},
        {"width", spec["width"]}, {"height", spec["height"]}, {"font", "Resource Han Rounded CN"}});
}
Object renderCard(Store &store, const Object &project, const Object &clip) {
    const auto basis = renderBasis(project, clip), pid = project["id"].toString();
    for (const auto &item : store.media(pid)) {
        const auto medium = item.toObject();
        if (medium["edit_plan_render_basis"] != basis) continue;
        const auto path = store.mediaPath(medium["id"].toString(), pid);
        const auto sha = QString::fromLatin1(QCryptographicHash::hash(readBytes(path), QCryptographicHash::Sha256).toHex());
        if (sha == medium["sha256"] && !QImage(path).isNull()) return medium;
    }
    const auto spec = project["spec"].toObject();
    QImage image(spec["width"].toInt(), spec["height"].toInt(), QImage::Format_RGB32);
    need(!image.isNull(), "本地图文画布无法分配"); image.fill(Qt::black);
    const auto title = clip["kind"] == "title";
    if (title) {
        const auto text = clip["text"].toString();
        need(!text.trimmed().isEmpty() && text.size() <= 2000, "题卡需提供1–2000字的实际text · " + clip["id"].toString());
        QPainter painter(&image); painter.setRenderHint(QPainter::TextAntialiasing); painter.setPen(Qt::white);
        QFont font("Resource Han Rounded CN");
        const QRect bounds(image.width() / 10, image.height() / 10, image.width() * 8 / 10, image.height() * 8 / 10);
        const int flags = Qt::AlignCenter | Qt::TextWordWrap;
        int size = qMax(8, qMin(image.width(), image.height()) / 13);
        for (; size >= 8; --size) {
            font.setPixelSize(size);
            const auto metrics = QFontMetrics(font).boundingRect(bounds, flags, text);
            if (metrics.height() <= bounds.height() && metrics.width() <= bounds.width()) break;
        }
        need(size >= 8, "题卡文字无法在本次画幅完整排入，请分卡或调整文案 · " + clip["id"].toString());
        painter.setFont(font); painter.drawText(bounds, flags, text); painter.end();
    }
    QByteArray bytes; QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly);
    need(image.save(&buffer, "PNG"), "本地图文像素保存失败");
    const auto path = store.root() + "/work/edit-card-" + pid + "-" + basis + ".png";
    writeBytes(path, bytes);
    const auto medium = store.ingest(pid, path, {{"kind", "image"}, {"video", true}, {"audio", false},
        {"duration", QJsonValue::Null}, {"width", image.width()}, {"height", image.height()},
        {"name", title ? clip["text"].toString().left(60) : QString("黑场")},
        {"edit_plan_render_basis", basis}, {"edit_plan_render_kind", clip["kind"]}});
    QFile::remove(path); return medium;
}
Object binding(Store &store, const Object &project, const Object &clip, QString &reason) {
    if (clip.contains("source_binding")) {
        need(clip["source_binding"].isObject(), "source_binding需为真实媒体区间对象 · " + clip["id"].toString());
        return clip["source_binding"].toObject();
    }
    Array existing;
    for (const auto &item : project["timeline"].toArray()) {
        const auto candidate = item.toObject();
        if (candidate["track"] == "video" && candidate["shot_id"] == clip["shot_id"] &&
            number(candidate["in"]) && number(candidate["out"])) existing.append(candidate);
    }
    if (existing.size() == 1) {
        const auto candidate = existing.first().toObject();
        return {{"media_id", candidate["media_id"]}, {"in", candidate["in"]}, {"out", candidate["out"]}};
    }
    if (existing.size() > 1) { reason = "已有多个摄影片段，请以source_binding明确本条原片与区间"; return {}; }
    Array adopted;
    for (const auto &item : project["assets"].toArray()) {
        const auto asset = item.toObject();
        if (asset["shot_id"] != clip["shot_id"] || asset["kind"] != "footage") continue;
        const auto version = find(asset["versions"].toArray(), asset["adopted"].toString());
        if (!version.isEmpty()) adopted.append(version);
    }
    if (adopted.size() == 1) {
        const auto version = adopted.first().toObject(), medium = store.medium(version["media_id"].toString(), project["id"].toString());
        if (number(version["in"]) && number(version["out"]))
            return {{"media_id", medium["id"]}, {"in", version["in"]}, {"out", version["out"]}};
        if (medium["kind"] == "video" && number(medium["duration"]) &&
            std::abs(medium["duration"].toDouble() - clip["duration"].toDouble()) < .001)
            return {{"media_id", medium["id"]}, {"in", 0}, {"out", medium["duration"]}};
        reason = "已采用独立原片与本镜时长不同，请明确source_binding.in/out"; return {};
    }
    reason = adopted.isEmpty() ? "尚无已确认的视频与真实区间。画布分组原片请逐镜填写source_binding.media_id/in/out" :
        "有多个采用原片，请明确source_binding.media_id/in/out";
    return {};
}
Object checkedVideo(Store &store, const Object &project, const Object &clip, const Object &source, QHash<QString, Object> &cache) {
    const auto id = clip["id"].toString(), pid = project["id"].toString();
    need(!source["media_id"].toString().isEmpty() && number(source["in"]) && number(source["out"]),
         "视频绑定缺少media_id/in/out · " + id);
    const auto medium = store.medium(source["media_id"].toString(), pid);
    need(medium["kind"] == "video", "摄影片段需实际视频，图片不能作为摄影原片 · " + id);
    Object actual;
    if (cache.contains(medium["id"].toString())) actual = cache.value(medium["id"].toString());
    else {
        const auto path = store.mediaPath(medium["id"].toString(), pid);
        need(QString::fromLatin1(QCryptographicHash::hash(readBytes(path), QCryptographicHash::Sha256).toHex()) == medium["sha256"],
             "采用视频原件已改变 · " + id);
        actual = probeMedia(path, ffmpeg());
        need(actual["kind"] == "video", "摄影原件无法识别为实际视频 · " + id);
        cache.insert(medium["id"].toString(), actual);
    }
    const double in = source["in"].toDouble(), out = source["out"].toDouble();
    need(in >= 0 && out > in && std::abs(out - in - clip["duration"].toDouble()) < .001,
         "视频真实入出点长度与计划duration不符 · " + id);
    need(number(actual["duration"]) && out <= actual["duration"].toDouble() + .001, "视频出点超过实际原片长度 · " + id);
    return medium;
}
double playbackVolume(const Object &project, const Object &clip, const Object &source) {
    const auto id = clip["id"].toString();
    need(!source.contains("volume") || (number(source["volume"]) && source["volume"].toDouble() >= 0 && source["volume"].toDouble() <= 1),
         "source_binding.volume需为0至1的有效音量 · " + id);
    need(!source.contains("mute") || source["mute"].isBool(), "source_binding.mute需为明确布尔值 · " + id);
    if (source["mute"].toBool()) return 0;
    if (source.contains("volume")) return source["volume"].toDouble();
    double volume = 1; bool found = false;
    for (const auto &value : project["timeline"].toArray()) {
        const auto previous = value.toObject();
        if (previous["track"] != "video" || previous["edit_plan_clip_id"] != clip["id"] || !previous.contains("volume")) continue;
        need(number(previous["volume"]) && previous["volume"].toDouble() >= 0 && previous["volume"].toDouble() <= 1,
             "已有摄影原音量无效 · " + id);
        need(!found || std::abs(volume - previous["volume"].toDouble()) < .000001, "同一剪辑条目已有冲突音量，请明确source_binding.volume · " + id);
        volume = previous["volume"].toDouble(); found = true;
    }
    return volume;
}
Object timelineClip(const Object &project, const Object &clip, const Object &medium, double in, double out, double volume = 1) {
    Object result{{"id", "edit-" + digest(Object{{"project", project["id"]}, {"clip", clip["id"]}}).left(24)},
        {"title", clip["kind"] == "title" ? clip["text"] : clip["id"]}, {"track", "video"}, {"start", clip["start"]},
        {"in", in}, {"out", out}, {"volume", volume}, {"media_id", medium["id"]},
        {"edit_plan_clip_id", clip["id"]}, {"edit_plan_kind", clip["kind"]}, {"source_sha256", medium["sha256"]}};
    if (clip["kind"] == "shot") result["shot_id"] = clip["shot_id"];
    return result;
}
}

bool EditPlan::enabled(const Object &project) {
    return project["bible"].toObject()["edit_plan"].toObject()["schema"] == "direction-edit-plan/1";
}
double EditPlan::duration(const Object &project) {
    return clocked(project).last().toObject()["end"].toDouble();
}
Object EditPlan::assemble(Store &store, const QString &pid) {
    QLockFile lock(store.root() + "/edit-plan-" + pid + ".lock");
    need(lock.tryLock(0), "当前项目正在组接剪辑计划，请稍后读取实际时间轴");
    auto project = store.get(pid); const auto plan = clocked(project);
    Array timeline, missing, planSlots, sourceReviews; QHash<QString, Object> cache;
    for (const auto &value : plan) {
        const auto clip = value.toObject();
        planSlots.append(Object{{"clip_id", clip["id"]}, {"kind", clip["kind"]}, {"start", clip["start"]}, {"end", clip["end"]}, {"duration", clip["duration"]}});
        if (clip["kind"] == "shot") {
            QString reason; const auto source = binding(store, project, clip, reason);
            if (source.isEmpty()) {
                missing.append(Object{{"clip_id", clip["id"]}, {"shot_id", clip["shot_id"]}, {"start", clip["start"]},
                    {"end", clip["end"]}, {"duration", clip["duration"]}, {"reason", reason}});
                continue;
            }
            const auto medium = checkedVideo(store, project, clip, source, cache);
            timeline.append(timelineClip(project, clip, medium, source["in"].toDouble(), source["out"].toDouble(), playbackVolume(project, clip, source)));
        } else {
            const auto medium = renderCard(store, project, clip);
            timeline.append(timelineClip(project, clip, medium, 0, clip["duration"].toDouble()));
        }
    }
    for (const auto &value : project["timeline"].toArray()) if (value.toObject()["track"] != "video") timeline.append(value);
    if (project["timeline"].toArray() != timeline)
        project = store.save(pid, project["revision"].toInt(), {{"timeline", timeline}}, "按结构化剪辑计划与实际原片区间组接粗剪");
    for (const auto &value : timeline) {
        const auto clip = value.toObject();
        if (clip["track"] == "video" && clip["edit_plan_kind"] == "shot") {
            auto state = Store::reviewState(project, store.medium(clip["media_id"].toString(), pid));
            state["clip_id"] = clip["edit_plan_clip_id"]; sourceReviews.append(state);
        }
    }
    const double total = plan.last().toObject()["end"].toDouble();
    return {{"project", project}, {"missing_bindings", missing}, {"plan_slots", planSlots}, {"planned_duration", total},
        {"source_review_states", sourceReviews}, {"status", missing.isEmpty() ? "assembled" : "missing_bindings"}};
}
void EditPlan::requireComplete(Store &store, const Object &project) {
    if (!enabled(project)) return;
    const auto plan = clocked(project); QHash<QString, Object> cache; QSet<QString> expectedIds;
    for (const auto &value : plan) expectedIds.insert(value.toObject()["id"].toString());
    for (const auto &item : project["timeline"].toArray()) {
        const auto candidate = item.toObject();
        if (candidate["track"] == "video") need(expectedIds.contains(candidate["edit_plan_clip_id"].toString()),
            "时间轴含剪辑计划以外的画面，请先按当前计划重新组接");
    }
    for (const auto &value : plan) {
        const auto clip = value.toObject(); Object bound;
        for (const auto &item : project["timeline"].toArray()) {
            const auto candidate = item.toObject();
            if (candidate["track"] != "video" || candidate["edit_plan_clip_id"] != clip["id"]) continue;
            need(bound.isEmpty(), "剪辑计划在时间轴重复绑定 · " + clip["id"].toString()); bound = candidate;
        }
        need(!bound.isEmpty(), "剪辑计划条目尚未真实绑定或渲染 · " + clip["id"].toString());
        need(number(bound["start"]) && std::abs(bound["start"].toDouble() - clip["start"].toDouble()) < .001 &&
             number(bound["in"]) && number(bound["out"]) &&
             std::abs(bound["out"].toDouble() - bound["in"].toDouble() - clip["duration"].toDouble()) < .001,
             "时间轴与剪辑计划共同时间不一致 · " + clip["id"].toString());
        if (clip["kind"] == "shot") {
            need(bound["shot_id"] == clip["shot_id"], "时间轴摄影镜号与计划不符 · " + clip["id"].toString());
            checkedVideo(store, project, clip, bound, cache);
            if (clip.contains("source_binding")) {
                const auto source = clip["source_binding"].toObject();
                need(source["media_id"] == bound["media_id"] && number(source["in"]) && number(source["out"]) &&
                    std::abs(source["in"].toDouble() - bound["in"].toDouble()) < .001 &&
                    std::abs(source["out"].toDouble() - bound["out"].toDouble()) < .001,
                    "时间轴未采用当前计划的真实视频区间，请重新组接 · " + clip["id"].toString());
                if (source.contains("volume") || source.contains("mute"))
                    need(std::abs(playbackVolume(project, clip, source) - bound["volume"].toDouble(1)) < .000001,
                         "时间轴尚未采用当前摄影原音量，请重新组接 · " + clip["id"].toString());
            }
        }
        else {
            const auto medium = store.medium(bound["media_id"].toString(), project["id"].toString());
            need(medium["edit_plan_render_basis"] == renderBasis(project, clip) && medium["kind"] == "image",
                 "图文或黑场尚无本地实际像素 · " + clip["id"].toString());
            const auto path = store.mediaPath(medium["id"].toString(), project["id"].toString());
            need(!QImage(path).isNull() && QString::fromLatin1(QCryptographicHash::hash(readBytes(path), QCryptographicHash::Sha256).toHex()) == medium["sha256"],
                 "本地图文像素已改变 · " + clip["id"].toString());
        }
    }
}
