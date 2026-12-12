#include "canvas.h"
#include "canvas-core/studio-core.hpp"
#include "canvas-core/production-core.hpp"
namespace {
using Native = nlohmann::json;
Native native(const Object &v) {
    auto b = json(v);
    return Native::parse(b.constData(), b.constData() + b.size());
}
Object qt(const Native &v) { return QJsonDocument::fromJson(QByteArray::fromStdString(v.dump())).object(); }
std::string utf8(const QString &v) { return v.toUtf8().toStdString(); }
void need(bool condition, const QString &message) {
    if (!condition)
        throw Failure(message);
}
} // namespace
Object CanvasCore::fresh(const QString &name) {
    return {{"schema", "h3-canvas/1"},
            {"id", QUuid::createUuid().toString(QUuid::Id128)},
            {"name", name},
            {"revision", 1},
            {"language", "zh"},
            {"theme", "mono-dark"},
            {"view", Object{{"x", 0}, {"y", 0}, {"zoom", 1}}},
            {"nodes", Array{}},
            {"edges", Array{}}};
}
Object CanvasCore::snapshot(const Object &document,const QString &id){validate(document);auto value=fbw::generation_snapshot(native(document),utf8(id));if(value.is_null())throw Failure("画布节点不存在");return qt(value);}
Object CanvasCore::wanSnapshot(const Object &document, const QString &id) {
    auto result = snapshot(document, id);
    auto settings = result["settings"].toObject();
    settings.remove("provider_model");
    settings.remove("output_format");
    const auto preset = settings["preset"].toString();
    const auto ratio = QRegularExpression("(\\d+)[_:](\\d+)$").match(preset);
    if (ratio.hasMatch()) settings["preset"] = ratio.captured(1) + ":" + ratio.captured(2);
    result["settings"] = settings;
    return result;
}
Object CanvasCore::saveWanPrompt(Object document, const QString &id, const QString &prompt, const QString &skillHash) {
    need(prompt.startsWith("【核心任务】") && prompt.contains("【情节概要】"), "Wan3 正文需包含核心任务与情节概要");
    auto nodes = document["nodes"].toArray();
    for (int i = 0; i < nodes.size(); ++i) {
        auto current = nodes[i].toObject();
        if (current["id"] != id) continue;
        need(current["type"] == "video", "Wan3 请求需保存到视频节点");
        auto data = current["data"].toObject();
        data["text"] = prompt;
        data["wan_skill_sha256"] = skillHash;
        current["data"] = data;
        nodes[i] = current;
        document["nodes"] = nodes;
        data["wan_prompt_basis"] = digest(wanSnapshot(document, id));
        current["data"] = data;
        nodes[i] = current;
        document["nodes"] = nodes;
        validate(document);
        return document;
    }
    throw Failure("画布视频节点不存在");
}
Object CanvasCore::mergeState(const Object &base,const Object &local,const Object &remote){
    std::function<QJsonValue(QJsonValue,QJsonValue,QJsonValue,QString)> merge=[&](QJsonValue b,QJsonValue l,QJsonValue r,QString key)->QJsonValue{
        if(l==b)return r;if(r==b||l==r)return l;
        if(l.isObject()&&r.isObject()&&(b.isObject()||b.isUndefined())){auto bo=b.toObject(),lo=l.toObject(),ro=r.toObject();QSet<QString> keys;for(auto o:{bo,lo,ro})for(auto i=o.begin();i!=o.end();++i)keys.insert(i.key());Object out;for(auto k:keys){if(k=="revision"){out[k]=ro[k];continue;}auto value=merge(bo[k],lo[k],ro[k],k);if(!value.isUndefined())out[k]=value;}return out;}
        if(l.isArray()&&r.isArray()&&(key=="nodes"||key=="edges")){auto index=[&](Array a){Object out;for(auto v:a){auto o=v.toObject();auto id=key=="nodes"?o["id"].toString():o["source"].toString()+"/"+o["target"].toString();out[id]=v;}return out;};auto bo=index(b.toArray()),lo=index(l.toArray()),ro=index(r.toArray());auto merged=merge(bo,lo,ro,"items").toObject();Array out;QSet<QString> used;for(auto list:{r.toArray(),l.toArray()})for(auto v:list){auto o=v.toObject();auto id=key=="nodes"?o["id"].toString():o["source"].toString()+"/"+o["target"].toString();if(merged.contains(id)&&!used.contains(id)){out.append(merged[id]);used.insert(id);}}return out;}
        throw Failure("同一项画布内容正在被同时修改，本机草稿已保留；请导出草稿后重新打开核对");
    };auto result=merge(base,local,remote,"state").toObject();validate(result["document"].toObject());return result;
}
void CanvasCore::validate(const Object &doc) {
    need(doc["nodes"].isArray() && doc["edges"].isArray(), "不是有效的画布文档");
    need(doc["nodes"].toArray().size() <= 300 && doc["edges"].toArray().size() <= 900,
         "画布最多 300 个节点、900 条连线");
    need(json(doc).size() <= 2 * 1024 * 1024, "画布文档过大");
    QSet<QString> ids, edges;
    int index = 0;
    for (auto v : doc["nodes"].toArray()) {
        auto n = v.toObject();
        const auto path = QString("nodes[%1]").arg(index++);
        auto id = n["id"].toString();
        need(QRegularExpression("^[A-Za-z0-9_-]{1,80}$").match(id).hasMatch() && !ids.contains(id),
             path + ".id 编号重复或无效");
        ids.insert(id);
        need(QStringList{"asset", "prompt", "image", "video", "layout"}.contains(n["type"].toString()),
             path + ".type 需为 asset/prompt/image/video/layout");
        need(n["data"].isObject(), path + ".data 需为对象，提示文字填写 data.text");
        for (auto key : {"x", "y"})
            need(n[key].isDouble() && qIsFinite(n[key].toDouble()) && qAbs(n[key].toDouble()) <= 100000,
                 path + "." + key + " 需为有限数值，范围为 -100000 至 100000；可改用 upsert_canvas_node 自动布局");
    }
    QMap<QString, QStringList> graph;
    for (auto v : doc["edges"].toArray()) {
        auto e = v.toObject();
        auto from = e["source"].toString(), to = e["target"].toString(), key = from + "/" + to;
        need(ids.contains(from) && ids.contains(to) && from != to && !edges.contains(key),
             "连线重复或引用不存在的节点");
        edges.insert(key);
        graph[from] << to;
    }
    QSet<QString> visiting, visited;
    std::function<void(QString)> walk = [&](QString id) {
        need(!visiting.contains(id), "连线形成循环，请调整依赖关系");
        if (visited.contains(id))
            return;
        visiting.insert(id);
        for (const auto &next : graph[id])
            walk(next);
        visiting.remove(id);
        visited.insert(id);
    };
    for (const auto &id : ids)
        walk(id);
    auto error = fbw::validate_creative(native(doc));
    need(error.empty(), QString::fromStdString(error));
}
Object CanvasCore::node(const Object &doc, const QString &id) {
    for (auto v : doc["nodes"].toArray())
        if (v.toObject()["id"] == id)
            return v.toObject();
    return {};
}
Object CanvasCore::operation(const Object &doc, const QString &op, const Object &args) {
    validate(doc);
    auto d = native(doc), a = native(args);
    Native out;
    if (op == "branch")
        out = fbw::branch(d, utf8(args["id"].toString()), utf8(uid("n")));
    else if (op == "contact_sheet")
        out = fbw::studio_contact_sheet(d, a, utf8(args["node_id"].toString(uid("n"))));
    else if (op == "recipe")
        out = fbw::image_recipe(d, a);
    else if (op == "template_capture")
        out = fbw::studio_template_capture(d, utf8(args["name"].toString()));
    else if (op == "template_apply")
        out = fbw::studio_template_apply(d, a["template"], a.value("inputs", Native::object()));
    else if (op == "memory")
        out = fbw::studio_memory(d, a);
    else if (op == "svg") {
        auto n = fbw::node(d, utf8(args["id"].toString()));
        need(!n.is_null() && n.value("type", std::string()) == "layout", "请选择版式节点");
        out = {{"svg", fbw::layout_svg(n["data"]["layout"], [&](const std::string &id) {
                    return utf8(args["assets"].toObject()[QString::fromStdString(id)].toString());
                })}};
    } else
        throw Failure("画布操作不支持");
    auto result = qt(out);
    if (result.contains("error"))
        throw Failure(result["error"].toString());
    if (result.contains("doc"))
        validate(result["doc"].toObject());
    return result;
}
QByteArray CanvasCore::renderLayout(Store &store, const QString &project, const Object &state, const QString &nodeId) {
    const auto document = state["document"].toObject();
    validate(document);
    const auto selected = node(document, nodeId);
    need(selected["type"] == "layout", "请选择版式节点");
    const auto layout = selected["data"].toObject()["layout"].toObject();
    const QSize size(layout["width"].toInt(), layout["height"].toInt());
    need(size.width() * qint64(size.height()) <= 40000000, "导出版式最多 4000 万像素");
    const auto mapping = state["local_media"].toObject();
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor(layout["background"].toString("#ffffff")));
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (const auto &value : layout["objects"].toArray()) {
        const auto object = value.toObject();
        const QRectF box(object["x"].toDouble(), object["y"].toDouble(), object["width"].toDouble(), object["height"].toDouble());
        const auto type = object["type"].toString();
        if (type == "rect") {
            painter.fillRect(box, QColor(object["color"].toString("#dceae0")));
        } else if (type == "image") {
            auto alias = object["media_id"].toString();
            if (alias.isEmpty()) alias = node(document, object["source_node"].toString())["data"].toObject()["media"].toObject()["id"].toString();
            if (alias.isEmpty()) {
                painter.fillRect(box, QColor("#e5ede8"));
                continue;
            }
            need(mapping.contains(alias), "版式引用的图片尚未关联本机素材");
            QImageReader reader(store.mediaPath(mapping[alias].toString(), project));
            const auto sourceSize = reader.size();
            need(sourceSize.width() > 0 && sourceSize.height() > 0 && sourceSize.width() * qint64(sourceSize.height()) <= 64000000,
                 "版式图片尺寸无效或超出 6400 万像素");
            const auto source = reader.read();
            need(!source.isNull(), "版式引用图片无法解码");
            QSizeF display(source.size());
            display.scale(box.size(), object["fit"] == "cover" ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio);
            QPointF position = box.center() - QPointF(display.width() / 2, display.height() / 2);
            const auto focus = object["focus"].toString("center");
            if (focus == "top") position.setY(box.top());
            if (focus == "bottom") position.setY(box.bottom() - display.height());
            if (focus == "left") position.setX(box.left());
            if (focus == "right") position.setX(box.right() - display.width());
            painter.save();
            painter.setClipRect(box);
            painter.drawImage(QRectF(position, display), source);
            painter.restore();
        } else if (type == "text") {
            const auto family = object["font_family"].toString("sans");
            QFont font(family == "serif" ? "Georgia" : family == "mono" ? "Consolas" : "Arial");
            font.setPixelSize(qRound(object["font_size"].toDouble()));
            font.setWeight(QFont::Weight(object["font_weight"].toInt(700)));
            font.setLetterSpacing(QFont::AbsoluteSpacing, object["letter_spacing"].toDouble());
            font.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
            const auto align = object["text_align"].toString("left");
            QTextOption options;
            options.setAlignment(align == "center" ? Qt::AlignHCenter : align == "right" ? Qt::AlignRight : Qt::AlignLeft);
            options.setWrapMode(object["wrap"].toBool() ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::NoWrap);
            QTextLayout text(object["text"].toString().replace('\n', QChar::LineSeparator), font);
            text.setTextOption(options);
            text.beginLayout();
            double top = 0;
            for (auto line = text.createLine(); line.isValid(); line = text.createLine()) {
                line.setLineWidth(box.width());
                line.setPosition(QPointF(0, top));
                top += font.pixelSize() * object["line_height"].toDouble(1.3);
            }
            text.endLayout();
            painter.save();
            painter.setPen(QColor(object["color"].toString("#263b35")));
            painter.setClipRect(box);
            text.draw(&painter, box.topLeft());
            painter.restore();
        }
    }
    painter.end();
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    need(image.save(&buffer, "PNG"), "版式图片保存失败");
    return bytes;
}
Object CanvasCore::add(Object doc, const QString &type, const QPointF &position, const Object &data) {
    auto nodes = doc["nodes"].toArray();
    auto content = data;
    if (!content.contains("name"))
        content["name"] = type == "image"    ? "图像生成"
                          : type == "video"  ? "视频镜头"
                          : type == "prompt" ? "创作提示"
                          : type == "layout" ? "分镜版式"
                                             : "参考素材";
    if (type == "layout" && !content.contains("layout"))
        content["layout"] =
            Object{{"width", 1920}, {"height", 1080}, {"background", "#f7f6ef"}, {"objects", Array{}}};
    nodes.append(Object{
        {"id", uid("n")}, {"type", type}, {"x", position.x()}, {"y", position.y()}, {"data", content}});
    doc["nodes"] = nodes;
    validate(doc);
    return doc;
}
Object CanvasCore::connect(Object doc, const QString &source, const QString &target, const QString &role) {
    auto from = node(doc, source), to = node(doc, target);
    need(!from.isEmpty() && !to.isEmpty(), "请先选择节点");
    auto edges = doc["edges"].toArray();
    edges.append(Object{{"source", source},
                        {"target", target},
                        {"output", from["type"] == "prompt" ? "text" : "asset"},
                        {"input", from["type"] == "prompt" ? "prompt" : "references"},
                        {"reference_roles", Array{role}}});
    doc["edges"] = edges;
    validate(doc);
    return doc;
}
Object CanvasCore::remove(Object doc, const QStringList &ids) {
    Array nodes, edges;
    for (auto v : doc["nodes"].toArray())
        if (!ids.contains(v.toObject()["id"].toString()))
            nodes.append(v);
    for (auto v : doc["edges"].toArray()) {
        auto e = v.toObject();
        if (!ids.contains(e["source"].toString()) && !ids.contains(e["target"].toString()))
            edges.append(e);
    }
    doc["nodes"] = nodes;
    doc["edges"] = edges;
    // Reconcile dependent layouts and project work lists using the original native core.
    auto nativeDoc = fbw::studio_reconcile(native(doc));
    if (nativeDoc.contains("production_project"))
        for (auto &w : nativeDoc["production_project"]["works"]) {
            auto &list = w["nodes"];
            list.erase(std::remove_if(list.begin(), list.end(),
                                      [&](const Native &x) {
                                          return ids.contains(QString::fromStdString(x.get<std::string>()));
                                      }),
                       list.end());
            if (w.contains("selected") &&
                ids.contains(QString::fromStdString(w["selected"].get<std::string>())))
                w.erase("selected");
        }
    doc = qt(nativeDoc);
    validate(doc);
    return doc;
}
Object CanvasCore::bind(Store &store, const QString &pid, const QString &sid, const QString &mid,
                        bool storyboard) {
    auto p = store.get(pid);
    auto m = store.medium(mid, pid);
    bool found = false;
    auto shots = p["shots"].toArray();
    for (int i = 0; i < shots.size(); ++i) {
        auto shot = shots[i].toObject();
        if (shot["id"] != sid)
            continue;
        found = true;
        if (storyboard) {
            need(m["kind"] == "image", "分镜图必须是图片");
            shot["storyboard"] = mid;
            shot["imageReview"] = "";
            shots[i] = shot;
        }
    }
    need(found, "目标镜头不存在，请重新选择");
    if (storyboard)
        return store.save(pid, p["revision"].toInt(), {{"shots", shots}}, "从画布选入待核验分镜图");
    need(m["kind"] == "video", "镜头原片必须是视频");
    auto assets = p["assets"].toArray();
    int index = -1;
    Object asset;
    for (int i = 0; i < assets.size(); ++i) {
        auto a = assets[i].toObject();
        if (a["shot_id"] == sid && a["kind"] == "footage") {
            asset = a;
            index = i;
            break;
        }
    }
    if (index < 0)
        asset = {{"id", uid("asset")},
                 {"title", sid + " · 画布镜头"},
                 {"kind", "footage"},
                 {"shot_id", sid},
                 {"description", "手动画布生成的镜头候选"},
                 {"versions", Array{}},
                 {"adopted", ""}};
    auto versions = asset["versions"].toArray();
    for (auto v : versions)
        if (v.toObject()["media_id"] == mid)
            return p;
    versions.append(Object{{"id", uid("version")},
                           {"label", QString("画布候选 V%1").arg(versions.size() + 1)},
                           {"media_id", mid}});
    asset["versions"] = versions;
    if (index < 0)
        assets.append(asset);
    else
        assets[index] = asset;
    return store.save(pid, p["revision"].toInt(), {{"assets", assets}}, "从画布保存镜头候选，等待采用");
}
