#include "window.h"
#include "app-version.h"
#include "unified-agent.h"
#include "native-protected-director.h"
#include "native-protected-media.h"
#include "frame.h"
#include "theme.h"
#include "documents.h"
#include "license.h"
#include "local-production-grant.h"
#include "production-run.h"
#include "asset-inspection.h"
#include "direction-review.h"
#include "production-input-review.h"
#include <windows.h>
#include <algorithm>
#include <QIcon>

class DirectorStyle final : public QProxyStyle {
  public:
    DirectorStyle() : QProxyStyle("Fusion") {}
    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                       const QWidget *widget = nullptr) const override {
        if (element != PE_FrameFocusRect)
            QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
    int styleHint(StyleHint hint, const QStyleOption *option = nullptr, const QWidget *widget = nullptr,
                  QStyleHintReturn *data = nullptr) const override {
        if (hint == SH_EtchDisabledText)
            return 0;
        return QProxyStyle::styleHint(hint, option, widget, data);
    }
};

class FontRenderingPolicy final : public QObject {
  public:
    using QObject::QObject;
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::FontChange || event->type() == QEvent::Polish) {
            if (auto widget = qobject_cast<QWidget *>(object)) {
                auto font = widget->font();
                auto strategy = QFont::StyleStrategy(font.styleStrategy() | QFont::PreferAntialias |
                                                     QFont::NoSubpixelAntialias);
                if (font.styleStrategy() != strategy || font.hintingPreference() != QFont::PreferNoHinting) {
                    font.setStyleStrategy(strategy);
                    font.setHintingPreference(QFont::PreferNoHinting);
                    widget->setFont(font);
                }
            }
        }
        return false;
    }
};

int main(int argc, char **argv) {
    // Qt 6.8's DirectWrite raster path can still produce RGB coverage for
    // NoSubpixelAntialias. Use the bundled native FreeType engine for consistent
    // grayscale edges on fractional-DPI displays without changing Windows.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "windows:fontengine=freetype");
    QApplication app(argc, argv);
    app.setApplicationName("FBW-X Director");
    app.setWindowIcon(QIcon(":/branding/app-icon.ico"));
    app.setOrganizationName("FBW-X");
    app.setApplicationVersion(FBWX_APP_VERSION);
    app.setStyle(new DirectorStyle);
    QNetworkProxyFactory::setUseSystemConfiguration(true);
    for (const auto path : {":/fonts/Regular.ttf", ":/fonts/Medium.ttf", ":/fonts/Bold.ttf"})
        QFontDatabase::addApplicationFont(path);
    QFontDatabase::addApplicationFallbackFontFamily(QChar::Script_Han, "Resource Han Rounded CN");
    QFont font("Resource Han Rounded CN");
    font.setPixelSize(13);
    font.setWeight(QFont::Normal);
    font.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
    font.setHintingPreference(QFont::PreferNoHinting);
    app.setFont(font);
    FontRenderingPolicy fontPolicy;
    app.installEventFilter(&fontPolicy);
    Theme::install(app);
    app.setFont(Theme::uiFont(13));
    ClientFrame::installDialogFrames(app);
    QString appRoot = QCoreApplication::applicationDirPath(), dataRoot = appRoot + "/user-data/production";
    const auto arguments = app.arguments();
    auto option = [&](const QString &name, const QString &fallback) {
        int i = arguments.indexOf(name);
        return i >= 0 && i + 1 < arguments.size() ? arguments[i + 1] : fallback;
    };
    if (QFileInfo::exists(appRoot + "/data-location.txt"))
        dataRoot = QString::fromUtf8(readBytes(appRoot + "/data-location.txt")).trimmed() + "/production";
    dataRoot = option("--data", dataRoot);
    QTemporaryDir smokeData;
        if (arguments.contains("--call-tool")) {
            // 本地工具入口：直接调用原生工具，不经模型、不访问网络。
            // 用于在不消耗模型费用的前提下验证交付管线。
            Store store(dataRoot);
            const auto localSkillRoot = appRoot + "/private/director.pack";
            Engine engine(dataRoot, appRoot, localSkillRoot);
            const auto tool = option("--call-tool", {});
            const auto projectId = option("--project", {});
            const auto argsText = option("--args", "{}");
            if (tool.isEmpty() || projectId.isEmpty()) throw Failure("本地工具调用需要 --call-tool 与 --project");
            auto args = QJsonDocument::fromJson(argsText.toUtf8()).object();
            Object job{{"id", "cli-tool-session"}, {"project", projectId}, {"kind", "agent"},
                       {"payload", Object{{"actor", "codex"}, {"text", "local tool session"}}},
                       {"status", "running"}};
            Object result;
            QString error;
            try { result = engine.callTool(store, projectId, tool, args, job); }
            catch (const std::exception &failure) { error = QString::fromUtf8(failure.what()); }
            writeBytes(option("--report", appRoot + "/acceptance/call-tool.json"),
                json(Object{{"tool", tool}, {"project", projectId}, {"ok", error.isEmpty()},
                            {"error", error}, {"result", result}}, true));
            QTextStream(stdout) << json(Object{{"tool", tool}, {"ok", error.isEmpty()},
                {"error", error}, {"result", result}}, true).trimmed() << Qt::endl;
            return error.isEmpty() ? 0 : 1;
        }
    if (arguments.contains("--normal-startup-test") || arguments.contains("--startup-test") || arguments.contains("--smoke-test") || arguments.contains("--performance-test") || arguments.contains("--canvas-test") || arguments.contains("--queue-test") || arguments.contains("--archive-test") || arguments.contains("--agent-document-test") || arguments.contains("--agent-settings-test") || arguments.contains("--agent-reliability-test") || arguments.contains("--agent-wan-canvas-test") || arguments.contains("--agent-direction-test"))
    {
        const auto markedHomeTest = arguments.contains("--startup-test") && arguments.contains("--director-home-surface") &&
            arguments.contains("--data") && QDir::isAbsolutePath(dataRoot) &&
            QFileInfo(QDir(dataRoot).filePath(".fbwx-director-home-test")).isFile();
        if (!markedHomeTest) dataRoot = smokeData.path() + "/production";
    }
    auto skillRoot = appRoot + "/private/director.pack";
    try {
        if (arguments.contains("--updater-test")) {
            const auto directory = option("--report-dir", appRoot + "/acceptance/updater");
            const auto checks = updaterTests(directory);
            const bool passed = std::all_of(checks.begin(), checks.end(), [](const QJsonValue &value) {
                return value.toObject()["passed"].toBool();
            });
            writeBytes(option("--report", directory + "/report.json"),
                json(Object{{"passed", passed}, {"checks", checks}, {"isolated_data", true},
                    {"paid_requests", 0}, {"network_audit", Access::testNetworkAudit()},
                    {"version", QCoreApplication::applicationVersion()}}, true));
            return passed ? 0 : 1;
        }
        if (arguments.contains("--export-production-input-review")) {
            Store store(dataRoot);
            QTemporaryDir schedulerData;
            Engine engine(schedulerData.path(), appRoot, skillRoot);
            const auto project = option("--project", {}), target = option("--target", {});
            const auto planFile = option("--plan", {});
            auto plan = planFile.isEmpty() ? engine.prepareCanvas(store, project, target) : readJson(planFile);
            if (plan["project_id"] != project || plan["target_id"] != target)
                throw Failure("导出的实际输入必须对应当前项目与目标");
            plan["review_model_catalog"] = engine.canvasModels(store);
            const auto input = ProductionInputReview::input(store, plan, engine.ffmpeg());
            const auto current = store.get(project);
            const Object result{{"stage", "P5"}, {"current_project", Object{{"id", project}, {"spec", current["spec"]},
                {"bible", Object{{"video_model_selection", current["bible"].toObject()["video_model_selection"]}}}}},
                {"prepared_input", input}, {"required_checks", ProductionInputReview::requiredChecks()}};
            writeBytes(option("--report", appRoot + "/acceptance/production-input-context.json"), json(result, true));
            return 0;
        }
        if (arguments.contains("--export-direction-review")) {
            Store store(dataRoot);
            const auto result = DirectionReview::reviewContext(store, option("--project", {}), {}, option("--parent-job", {}));
            writeBytes(option("--report", appRoot + "/acceptance/direction-context.json"), json(Access::publicValue(result), true));
            return 0;
        }
        if (arguments.contains("--recover-direction-review")) {
            Store store(dataRoot);
            const auto project = option("--project", {});
            const bool apply = arguments.contains("--apply");
            const auto result = DirectionReview::recoverStored(store, project, option("--receipt", {}), apply);
            writeBytes(option("--report", appRoot + "/acceptance/direction-recovery.json"),
                json(Access::publicValue(Object{{"project_id", project}, {"applied", apply}, {"result", result}, {"network_calls", 0}}), true));
            return 0;
        }
        if (arguments.contains("--recover-asset-reviews") || arguments.contains("--repair-asset-framing")) {
            Store store(dataRoot);
            const auto project = option("--project", {});
            const bool apply = arguments.contains("--apply");
            Array results;
            if (arguments.contains("--recover-asset-reviews")) results = AssetReview::recoverStored(store, project, apply);
            else {
                Engine engine(dataRoot, appRoot, skillRoot);
                results = engine.repairAssetFraming(store, project, apply);
            }
            writeBytes(option("--report", appRoot + "/acceptance/asset-recovery.json"),
                json(Access::publicValue(Object{{"project_id", project}, {"applied", apply}, {"items", results}, {"network_calls", 0}}), true));
            return 0;
        }
        if (arguments.contains("--resume-direction-review")) {
            Store store(dataRoot);
            Engine engine(dataRoot, appRoot, skillRoot);
            const auto project = option("--project", {});
            const auto result = engine.resumeDirectionReview(store, project);
            writeBytes(option("--report", appRoot + "/acceptance/resumed-direction-review.json"),
                json(Access::publicValue(Object{{"project_id", project}, {"resumed_saved_review_only", true}, {"result", result}}), true));
            return result["phase"] == "running" ? 2 : 0;
        }
        if (arguments.contains("--run-director"))
            return runDirectorRequest(app, dataRoot, appRoot, skillRoot, option("--request", {}),
                option("--report", appRoot + "/acceptance/director-run.json"));
        if(arguments.contains("--test-canvas-service")){
            QTemporaryDir temp;Store data(temp.path());CloudSession cloud(data);Array checks;
            cloud.request("GET","/api/auth/config",{},&app,[&](QJsonValue value,QString error,int status){
                checks.append(Object{{"name","EdgeOne 账号服务"},{"passed",status==200&&value.toObject()["provider"]=="password"},{"status",status},{"error",error}});
                cloud.request("GET","/api/account",{},&app,[&](QJsonValue,QString,int code){checks.append(Object{{"name","未登录账号不得读取账号资料"},{"passed",code==401},{"status",code}});writeBytes(option("--report",appRoot+"/cloud-test.json"),json(Object{{"checks",checks}},true));app.exit(code==401?0:1);});
            });QTimer::singleShot(30000,&app,[&]{writeBytes(option("--report",appRoot+"/cloud-test.json"),json(Object{{"timeout",true},{"checks",checks}},true));app.exit(1);});return app.exec();
        }
        if (arguments.contains("--export-director-tools")) {
            // Public protocol metadata only. Never open/recover the operator's production data for this export.
            QTemporaryDir metadata;
            if (!metadata.isValid()) throw Failure("工具协议导出临时目录不可用");
            Engine tools(metadata.path(), appRoot, skillRoot);
            writeBytes(option("--report", appRoot + "/acceptance/director-tools.json"), json(tools.directorTools(), true));
            return 0;
        }
#if FBWX_DEVELOPER_BUILD
        if (arguments.contains("--issue-local-production-grant")) {
            const auto output = option("--output", {});
            if (QFileInfo(output).suffix() != "fbwgrant") throw Failure("授权文件需使用 .fbwgrant 后缀");
            LocalProductionGrant::issue(option("--issuer", {}), option("--sealed-input", {}), output);
            return 0;
        }
        if (arguments.contains("--license-self-test")) {
            const auto result = DirectorLicense::testIssuer(option("--issuer", {}));
            writeBytes(option("--report", appRoot + "/acceptance/license-tests.json"), json(result, true));
            const auto fixture = option("--fixture-output", {});
            if (result["passed"].toBool() && !fixture.isEmpty()) writeBytes(fixture,
                Access::protect(DirectorLicense::issue(option("--issuer", {}), "普通版授权核验", 1).toUtf8()));
            return result["passed"].toBool() ? 0 : 1;
        }
        if (arguments.contains("--issue-license")) {
            bool valid = false;
            const auto days = option("--days", "0").toInt(&valid);
            if (!valid || option("--output", {}).isEmpty()) throw Failure("请提供有效期与授权码输出文件");
            const auto code = DirectorLicense::issue(option("--issuer", {}), option("--name", "创作者"), days);
            writeBytes(option("--output", {}), code.toUtf8());
            return 0;
        }
        if (arguments.contains("--sample-media")) {
            const auto file = option("--source", {});
            const auto report = option("--report", appRoot + "/acceptance/media-samples.json");
            Object sampling;
            for (const auto &key : {"start", "end", "samples"}) {
                const auto value = option("--" + QString(key), {});
                if (!value.isEmpty()) {
                    bool valid = false;
                    const auto number = value.toDouble(&valid);
                    if (!valid) throw Failure("媒体采样参数需为数字");
                    sampling[key] = number;
                }
            }
            const auto result = sampleMedia(file, appRoot + "/tools/ffmpeg.exe",
                option("--frames-directory", QFileInfo(report).absolutePath() + "/frames"), sampling);
            writeBytes(report, json(result, true));
            return 0;
        }
        if(arguments.contains("--seal-rules")) {
            const auto source=option("--source",{}),destination=option("--destination",skillRoot);
            if(source.isEmpty())throw Failure("缺少开发资料源目录");Object files;
            QDirIterator iterator(source,{"*.md","VERSION"},QDir::Files,QDirIterator::Subdirectories);
            while(iterator.hasNext()){auto file=iterator.next();files[QDir(source).relativeFilePath(file)]=QString::fromUtf8(readBytes(file));}
            Object bundle{{"documents",files},{"version",QString::fromUtf8(readBytes(source+"/VERSION")).trimmed()}};
            auto wan=option("--wan-source",{});if(!wan.isEmpty())bundle["wan"]=QString::fromUtf8(readBytes(wan));
            const auto account = option("--account-id", {});
            if (!account.isEmpty()) {
                bundle["format"] = "fbwx-local-director/1";
                bundle["owner"] = account;
            }
            writeBytes(destination,Access::protect(json(bundle)));return 0;
        }
#endif
        if (arguments.contains("--self-test") && arguments.contains("--only-bridge-recovery")) {
            const auto checks=protectedDirectorTests(appRoot,skillRoot);
            const bool passed=checks.size()==1 && checks.first().toObject().value("passed").toBool();
            writeBytes(option("--report",appRoot+"/acceptance/bridge-recovery.json"),json(Object{{"passed",passed},{"checks",checks}},true));
            return passed ? 0 : 1;
        }
        if (arguments.contains("--self-test") && arguments.contains("--only-video-continuation")) {
            const auto checks = protectedDirectorTests(appRoot, skillRoot);
            const auto audit = Access::testNetworkAudit();
            const bool passed = !checks.isEmpty() && audit["external_factory_starts"].toInt() == 0 &&
                audit["blocked_external_attempts"].toInt() == 0 &&
                std::all_of(checks.begin(), checks.end(), [](const auto &value) { return value.toObject()["passed"].toBool(); });
            writeBytes(option("--report", appRoot + "/acceptance/video-continuation.json"),
                json(Object{{"version", app.applicationVersion()}, {"passed", passed}, {"checks", checks}, {"network_audit", audit}}, true));
            return passed ? 0 : 1;
        }
        if (arguments.contains("--self-test") && arguments.contains("--unified-project-test"))
            return UnifiedAgent::testProject(appRoot, option("--report", appRoot + "/acceptance/unified-project.json"));
        if (arguments.contains("--self-test") && arguments.contains("--only-media-recovery")) {
            auto checks = protectedMediaTests(appRoot, skillRoot);
            for (const auto &check : protectedGenerationTests(appRoot, skillRoot)) checks.append(check);
            const auto audit = Access::testNetworkAudit();
            const bool passed = !checks.isEmpty() && audit["external_factory_starts"].toInt() == 0 &&
                audit["blocked_external_attempts"].toInt() == 0 &&
                std::all_of(checks.begin(), checks.end(), [](const auto &value) { return value.toObject()["passed"].toBool(); });
            writeBytes(option("--report", appRoot + "/acceptance/media-recovery.json"),
                json(Object{{"version", app.applicationVersion()}, {"passed", passed}, {"checks", checks}, {"network_audit", audit}}, true));
            return passed ? 0 : 1;
        }
        if (arguments.contains("--self-test"))
            return runSelfTests(appRoot, skillRoot,
                                option("--report", appRoot + "/acceptance/native-tests.json"));
        if (arguments.contains("--export-package")) {
            Store store(dataRoot);
            const auto projectId = option("--project", {}), output = option("--output", {});
            if (output.isEmpty()) throw Failure("工程导出需要指定output路径");
            const auto project = store.get(projectId);
            const auto file = store.exportPackage(projectId, output);
            writeBytes(option("--report", appRoot + "/acceptance/exported-project.json"), json(Object{{"project_id", projectId},
                {"revision", project["revision"]}, {"output", QFileInfo(file).absoluteFilePath()}, {"bytes", QFileInfo(file).size()},
                {"sha256", QString::fromLatin1(QCryptographicHash::hash(readBytes(file), QCryptographicHash::Sha256).toHex())},
                {"project_unchanged", store.get(projectId) == project}, {"network_calls", 0}}, true));
            return 0;
        }
        if (arguments.contains("--verify-package")) {
            QTemporaryDir temporary;
            QDir().mkpath(temporary.path() + "/production");
            Store importedStore(temporary.path() + "/production");
            const auto imported = importedStore.importPackage(option("--verify-package", {}));
            const auto pid = imported["id"].toString();
            importedStore.validate(imported);
            const auto state = importedStore.canvas(pid);
            Array nodes;
#if FBWX_DEVELOPER_BUILD
            Engine engine(importedStore.root(), appRoot, skillRoot);
            for (const auto &value : state["document"].toObject()["nodes"].toArray()) {
                const auto node = value.toObject();
                if (node["type"] != "video") continue;
                const auto plan = engine.prepareCanvas(importedStore, pid, node["id"].toString());
                nodes.append(Object{{"node_id", node["id"]}, {"references", plan["references"].toArray().size()},
                    {"duration", plan["duration"]}, {"ready", true}});
            }
#endif
            writeBytes(option("--report", appRoot + "/acceptance/package-verification.json"),
                json(Object{{"passed", true}, {"isolated_import", true},
                    {"assets", imported["assets"].toArray().size()}, {"shots", imported["shots"].toArray().size()},
                    {"timeline", imported["timeline"].toArray().size()}, {"media", importedStore.media(pid).size()},
                    {"canvas_nodes", state["document"].toObject()["nodes"].toArray().size()}, {"video_nodes", nodes}}, true));
            return 0;
        }
        if (arguments.contains("--audit-data")) {
            Store store(dataRoot);
            Array results;
            int errors = 0, active = 0;
            for (const auto &value : store.projects()) {
                auto summary = value.toObject();
                auto p = store.get(summary["id"].toString());
                try {
                    store.validate(p);
                    summary["valid"] = true;
                } catch (const std::exception &e) {
                    summary["valid"] = false;
                    summary["error"] = QString::fromUtf8(e.what());
                    ++errors;
                }
                summary["shots"] = p["shots"].toArray().size();
                summary["assets"] = p["assets"].toArray().size();
                summary["timeline"] = p["timeline"].toArray().size();
                results.append(summary);
            }
            for (const auto &value : store.jobs()) {
                auto state = value.toObject()["status"].toString();
                if (state == "running" || state == "queued")
                    ++active;
            }
            writeBytes(
                option("--report", appRoot + "/acceptance/existing-project-audit.json"),
                json(Object{{"projects", results}, {"errors", errors}, {"active_jobs", active}}, true));
            return errors ? 1 : 0;
        }
        if (arguments.contains("--test-connection")) {
            QJsonObject result;
            Engine engine(dataRoot, appRoot, skillRoot);
            QObject::connect(
                &engine, &Engine::connectionResult, &app,
                [&](const QString &kind, bool success, const QString &message, const QStringList &models) {
                    result = {{"kind", kind},
                              {"success", success},
                              {"message", message},
                              {"models", QJsonArray::fromStringList(models)}};
                    writeBytes(option("--report", appRoot + "/acceptance/connection.json"),
                               json(result, true));
                    app.exit(success ? 0 : 1);
                });
            engine.testConnection("deepseek");
            return app.exec();
        }
        if (Access::developmentBuild() && (arguments.contains("--agent-test") || arguments.contains("--agent-document-test") || arguments.contains("--agent-settings-test") || arguments.contains("--agent-reliability-test") || arguments.contains("--agent-wan-canvas-test") || arguments.contains("--agent-direction-test"))) {
            QDir().mkpath(dataRoot);
            Store store(dataRoot);
            auto p = store.create("原生聊天工具联调", "一个人推开门，门外的人回头。");
            const bool documentTest = arguments.contains("--agent-document-test");
            const bool settingsTest = arguments.contains("--agent-settings-test");
            const bool reliabilityTest = arguments.contains("--agent-reliability-test");
            const bool wanCanvasTest = arguments.contains("--agent-wan-canvas-test");
            const bool directionTest = arguments.contains("--agent-direction-test");
            const auto expected = documentTest || reliabilityTest ? QUuid::createUuid().toString(QUuid::Id128).left(8).toUpper() : QString("原生工具链验证通过");
            Array testAttachments;
            if (directionTest) {
                Array shots;
                for (int i = 1; i <= 19; ++i)
                    shots.append(Object{{"id", QString("S%1").arg(i, 2, 10, QChar('0'))}, {"duration", 75. / 19}});
                const Object clip{{"id", "CAPTION"}, {"track", "subtitle"}, {"shot_id", "S19"},
                    {"start", 0}, {"in", 0}, {"out", 1}, {"text", "隔离测试字幕"}};
                p = store.save(p["id"].toString(), p["revision"].toInt(), {{"shots", shots}, {"timeline", Array{clip}}}, "长镜表联调初态");
            }
            if (wanCanvasTest) {
                auto document = CanvasCore::fresh("全部画布请求保存联调");
                Array nodes;
                for (int i = 1; i <= 2; ++i) {
                    const auto id = QString("video_G0%1").arg(i);
                    document = CanvasCore::add(document, "video", QPointF(i * 400, 0),
                        {{"name", QString("G0%1").arg(i)}, {"text", i == 1 ? "第一组15秒。一个人推开门。" : "第二组15秒。门外的人回头。"},
                         {"seconds", 15}, {"preset", "720p-9_16"}, {"provider_model", "sd25-15s"}, {"generation_mode", "text"}});
                    nodes = document["nodes"].toArray();
                    auto node = nodes.last().toObject();
                    node["id"] = id;
                    nodes[nodes.size() - 1] = node;
                    document["nodes"] = nodes;
                }
                store.saveCanvas(p["id"].toString(), 0, {{"document", document}});
                auto prior = store.enqueue(p["id"].toString(), "agent", {{"text", "按官方模板整理画布视频请求。"}});
                prior["status"] = "failed";
                prior["result"] = Object{{"summary", "画布节点编号无法保存，需要新建摄影镜头。"}};
                store.putJob(prior);
            }
            if (reliabilityTest) {
                QImage image(800, 500, QImage::Format_RGB32);
                image.fill(Qt::white);
                QPainter painter(&image);
                painter.fillRect(QRect(0, 0, 400, 250), QColor("#e43732"));
                painter.fillRect(QRect(400, 0, 400, 250), QColor("#3768cf"));
                painter.fillRect(QRect(0, 250, 400, 250), QColor("#38a25e"));
                painter.fillRect(QRect(400, 250, 400, 250), QColor("#edc83b"));
                painter.fillRect(QRect(80, 180, 640, 140), Qt::white);
                auto font = QApplication::font();
                font.setPixelSize(88);
                painter.setFont(font);
                painter.setPen(Qt::black);
                painter.drawText(image.rect(), Qt::AlignCenter, expected);
                painter.end();
                const auto path = dataRoot + "/vision-fixture.png";
                image.save(path);
                testAttachments.append(store.ingest(p["id"].toString(), path, probeMedia(path, appRoot + "/tools/ffmpeg.exe"))["id"]);
            }
            if (settingsTest) {
                auto prior = store.enqueue(p["id"].toString(), "agent", {{"text", "第一集做 75 秒，9:16 竖屏。"}});
                prior["status"] = "failed";
                prior["result"] = Object{{"summary", "项目规格仍是 1280×720、60 秒，工具只能保存导演层产物，需要手动修改。"}};
                store.putJob(prior);
            }
            if (documentTest) {
                auto file = dataRoot + "/聊天附件验收.txt";
                writeBytes(file, (QString("用于验证文档附件读取的导演材料。\n").repeated(400) + "\n验收编号 " + expected).toUtf8());
                auto metadata = Documents::read(file);
                metadata.remove("text");
                metadata["kind"] = "document";
                testAttachments.append(store.ingest(p["id"].toString(), file, metadata)["id"]);
            }
            Engine engine(dataRoot, appRoot, skillRoot);
            QString jobId;
            QTimer poll, timeout;
            timeout.setSingleShot(true);
            timeout.start(directionTest ? 360000 : 180000);
            QObject::connect(&timeout, &QTimer::timeout, &app, [&] {
                engine.cancel(jobId);
                writeBytes(option("--report", appRoot + "/acceptance/agent-live-test.json"),
                           json(Object{{"passed", false}, {"error", "联调超时"}}, true));
                app.exit(1);
            });
            QObject::connect(&poll, &QTimer::timeout, &app, [&] {
                auto job = store.job(jobId);
                auto status = job["status"].toString();
                if (status == "queued" || status == "running")
                    return;
                auto actual = store.get(p["id"].toString());
                bool saved = actual["analysis"].toObject()["structure"].toString() == expected;
                if (settingsTest) {
                    const auto spec = actual["spec"].toObject();
                    saved = spec["width"] == 720 && spec["height"] == 1280 && spec["targetDuration"] == 75 &&
                            spec["fps"] == 24 && actual["source"] == p["source"] &&
                            actual["analysis"] == p["analysis"] && actual["shots"] == p["shots"];
                }
                if (reliabilityTest) {
                    const auto state = store.canvas(p["id"].toString());
                    const auto node = CanvasCore::node(state["document"].toObject(), "reliability_prompt");
                    saved = actual["analysis"].toObject()["structure"].toString().trimmed() == expected &&
                            actual["bible"].toObject()["visual"] == "工具链回归" && node["type"] == "prompt" &&
                            !job["image_observations"].toArray().isEmpty();
                }
                if (wanCanvasTest) {
                    saved = true;
                    const auto document = store.canvas(p["id"].toString())["document"].toObject();
                    for (const auto &value : document["nodes"].toArray()) {
                        const auto node = value.toObject(), data = node["data"].toObject();
                        saved = saved && data["text"].toString().startsWith("【核心任务】") && data["text"].toString().contains("【情节概要】") &&
                            data["wan_prompt_basis"] == digest(CanvasCore::wanSnapshot(document, node["id"].toString()));
                    }
                    for (const auto &value : store.jobs(p["id"].toString()))
                        saved = saved && value.toObject()["kind"] != "generation";
                }
                if (directionTest) {
                    double duration = 0;
                    for (const auto &shot : actual["shots"].toArray()) duration += shot.toObject()["duration"].toDouble();
                    saved = actual["shots"].toArray().size() == 30 && qAbs(duration - 75) < .0001 &&
                        actual["timeline"].toArray().first().toObject()["shot_id"] == "N30" &&
                        actual["source"] == p["source"];
                    bool staged = false, committed = false;
                    for (const auto &action : job["result"].toObject()["actions"].toArray()) {
                        const auto entry = action.toObject();
                        staged = staged || (entry["tool"] == "stage_direction" && entry["status"] == "executed");
                        committed = committed || (entry["tool"] == "commit_direction" && entry["status"] == "executed");
                    }
                    saved = saved && staged && committed;
                }
                Object report{{"passed", status == "succeeded" && saved},
                              {"status", status},
                              {"saved_analysis", saved},
                              {"actions", job["result"].toObject()["actions"]},
                              {"summary", job["result"].toObject()["summary"]},
                              {"error", job["error"]},
                              {"scope", "live DeepSeek streaming and real native project tool writes on a "
                                        "synthetic isolated project"},
                              {"media_generation", false}};
                report["document_attachment"] = documentTest;
                if (directionTest) {
                    report["shot_count"] = actual["shots"].toArray().size();
                    report["staged_replacement_verified"] = saved;
                }
                if (wanCanvasTest) {
                    report["all_canvas_requests_saved"] = saved;
                    report["expected_video_nodes"] = 2;
                }
                if (settingsTest) {
                    report.remove("saved_analysis");
                    report["saved_settings"] = saved;
                    report["actual_spec"] = actual["spec"];
                    report["previous_capability_gap_in_history"] = true;
                }
                if (reliabilityTest) {
                    report["actual_visual_observation"] = job["image_observations"];
                    report["saved_analysis"] = saved;
                    report["native_canvas_node"] = !store.canvas(p["id"].toString()).isEmpty();
                }
                writeBytes(option("--report", appRoot + "/acceptance/agent-live-test.json"),
                           json(report, true));
                app.exit(status == "succeeded" && saved ? 0 : 1);
            });
            jobId = engine
                        .startAgent(p["id"].toString(),
                                    wanCanvasTest ? "全部镜头。请按当前官方Wan3模板整理本机画布中全部视频节点的生成请求，并逐项真实保存后读回核对。本轮范围是请求整理与保存。" :
                                    directionTest ? "隔离的长镜表恢复联调。把旧19镜完整替换为30镜，编号N01到N30，每镜2.5秒，总计75秒。每镜填写title、intent、action、camera、sound，asset_ids为空，动作围绕原稿开门和回头按序展开。本次明确使用stage_direction，每次最多3镜，登记expected_counts.shots=30及expected_duration=75，按回执版本续写。原时间轴CAPTION字幕的shot_id同步改成N30，其他字幕字段原样保留，也暂存到同一草稿。全部齐备后commit_direction一次提交，再read_project核对。保留原稿。本次只做原生写入测试。" :
                                    documentTest ? "读取本次上传的文档附件。必须用 read_document 读取末尾的验收编号，将该编号原样保存到 analysis.structure。通过 read_project 获取项目版本，再用 save_direction 保存，保留其他字段。完成后简短说明。" :
                                    settingsTest ? "继续落实之前用户提出的第一集时长和画幅要求，使用720短边、1280长边，保留24fps。范围为修改制作规格并读回核对，其余内容保留。历史失败回复中的工具能力判断已修复，请按当前工具执行。" :
                                    reliabilityTest ? "这是隔离工具联调。请用 inspect_image 读取附件图片中心的八位字母数字标记，将读出的标记原样保存到 analysis.structure，再单独保存 bible.visual 为“工具链回归”。读取画布并用 upsert_canvas_node 创建稳定编号 reliability_prompt 的 prompt 节点，data.text 写“工具链回归”，坐标交给原生工具。完成后读回核对，本次范围仅为以上工具操作。" :
                                    "这是原生导演台工具联调，使用测试项目。请调用 read_project "
                                    "取得当前版本，再调用 save_direction，只把 analysis.structure "
                                    "设为“原生工具链验证通过”，保留其他字段。不要生成媒体，不要创作其他内容。"
                                    "成功保存后简短说明。",
                                    store.setting("native-llm")["model"].toString("deepseek-flash"), testAttachments)["id"]
                        .toString();
            poll.start(300);
            return app.exec();
        }
        QDir().mkpath(dataRoot);
        QLockFile lock(dataRoot + "/native-director.lock");
        lock.setStaleLockTime(30000);
        if (!lock.tryLock(100)) {
            if (arguments.contains("--director-actions")) {
                writeBytes(option("--report", appRoot + "/acceptance/director-actions.json"),
                           json(Object{{"status", "failed"}, {"error", "客户端正在运行，请关闭后执行原生导演操作"}}, true));
                return 1;
            }
            QMessageBox::information(nullptr, "导演台已运行", "当前项目目录已有原生导演台正在运行。");
            return 1;
        }
        {Store data(dataRoot);data.protectPrivateStorage();}
#if FBWX_DEVELOPER_BUILD
        if (arguments.contains("--director-actions")) {
            QJsonParseError parseError;
            const auto request = QJsonDocument::fromJson(readBytes(option("--director-actions", {})), &parseError);
            if (parseError.error != QJsonParseError::NoError || !request.isObject()) throw Failure("导演操作文件无法解析");
            Engine engine(dataRoot, appRoot, skillRoot);
            const auto result = engine.executeDirectorActions(request.object());
            writeBytes(option("--report", appRoot + "/acceptance/director-actions.json"), json(result, true));
            return result["status"] == "succeeded" ? 0 : 1;
        }
#endif
        Window window(dataRoot, appRoot, skillRoot);
        quint64 normalStartupSwaps = 0;
        auto normalStartupArchive = window.findChild<Archive *>();
        if (arguments.contains("--normal-startup-test"))
            QObject::connect(normalStartupArchive, &QOpenGLWidget::frameSwapped, &window, [&] { ++normalStartupSwaps; });
        if (arguments.contains("--startup-test") || arguments.contains("--performance-test") || arguments.contains("--smoke-test") || arguments.contains("--canvas-test") || arguments.contains("--queue-test") || arguments.contains("--archive-test") ||
            arguments.contains("--background"))
            window.setAttribute(Qt::WA_ShowWithoutActivating);
        if (arguments.contains("--workspace") && Access::developmentBuild())
            window.findChild<Archive *>()->stageRequested(0);
        const bool diagnostic = arguments.contains("--startup-test") || arguments.contains("--smoke-test") ||
            arguments.contains("--performance-test") || arguments.contains("--canvas-test") ||
            arguments.contains("--queue-test") || arguments.contains("--archive-test");
        if (!diagnostic && !(arguments.contains("--workspace") && Access::developmentBuild())) window.startStartup();
        if (arguments.contains("--startup-test") && (arguments.contains("--agent-surface") || arguments.contains("--director-home-surface"))) {
            window.setWindowFlag(Qt::Tool);
            window.setAttribute(Qt::WA_ShowWithoutActivating);
            window.move(-30000,-30000);
        }
        window.show();
        const bool automatedTest = std::any_of(arguments.begin(), arguments.end(), [](const QString &argument) {
            return argument.startsWith("--") && (argument.contains("test") || argument == "--record-startup");
        });
        if (!automatedTest) window.startUpdateChecks();
        if (arguments.contains("--normal-startup-test")) QTimer::singleShot(1500, &window, [&] {
            const auto directory = option("--report-dir", appRoot + "/acceptance/normal-startup");
            QDir().mkpath(directory);
            const auto login = window.findChild<QWidget *>("startupLogin");
            const auto effect = login ? qobject_cast<QGraphicsOpacityEffect *>(login->graphicsEffect()) : nullptr;
            const bool exposed = window.windowHandle() && window.windowHandle()->isExposed();
            const auto beforeSwaps = normalStartupSwaps;
            const auto beforePaints = normalStartupArchive->paintedFrames;
            Array checks;
            auto record = [&](const QString &name, bool passed) { checks.append(Object{{"name", name}, {"passed", passed}}); };
            record("正常show前登录初始化后首帧已绘制并提交", beforeSwaps > 0 && beforePaints > 0);
            record("正常顶层窗口已经曝光", exposed);
            record("正常登录层可见且完全显示", login && login->isVisible() && effect && effect->opacity() >= .999);
            const auto forced = window.grab().toImage();
            record("主动抓取控件渲染可保存", !forced.isNull() && forced.save(directory + "/widget-render.png"));
            QSet<QRgb> colors;
            for (int y = 0; y < forced.height(); y += 3)
                for (int x = 0; x < forced.width(); x += 3) colors.insert(forced.pixel(x, y));
            record("控件渲染包含登录界面像素层次", colors.size() > 20);
            bool passed = true;
            for (const auto &check : checks) passed &= check.toObject()["passed"].toBool();
            writeBytes(directory + "/normal-startup.json", json(Object{{"passed", passed}, {"checks", checks},
                {"pre_grab_frame_swaps", double(beforeSwaps)}, {"pre_grab_paint_calls", double(beforePaints)},
                {"post_grab_frame_swaps", double(normalStartupSwaps)},
                {"post_grab_paint_calls", double(normalStartupArchive->paintedFrames)},
                {"qwindow_exposed", exposed}, {"login_visible", login && login->isVisible()},
                {"login_opacity", effect ? effect->opacity() : 0.}, {"sampled_widget_colors", colors.size()},
                {"widget_image", directory + "/widget-render.png"},
                {"capture_scope", "pre-grab paint/swap counters from the unchanged normal startup path; QWidget grab is a subsequent forced internal render; external compositor capture remains separately verified"},
                {"isolated_data", true}, {"created", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}}, true));
            app.exit(passed ? 0 : 1);
        });
        if (arguments.contains("--startup-test")) QTimer::singleShot(400, &window, [&] {
            window.runStartupTests(option("--report-dir", appRoot + "/acceptance/startup"), option("--license-fixture", option("--issuer", {})));
        });
        if(arguments.contains("--canvas-test"))QTimer::singleShot(400,&window,[&]{window.runCanvasTests(option("--report-dir",appRoot+"/acceptance/canvas"));});
        if(arguments.contains("--queue-test"))QTimer::singleShot(400,&window,[&]{window.runQueueTests(option("--report-dir",appRoot+"/acceptance/queue"));});
        if(arguments.contains("--archive-test"))QTimer::singleShot(400,&window,[&]{window.runArchiveTests(option("--report-dir",appRoot+"/acceptance/archive"));});
        if (arguments.contains("--performance-test"))
            QTimer::singleShot(500, &window, [&] {
                window.runPerformanceTest(option("--report", appRoot + "/performance.json"));
            });
        if (arguments.contains("--smoke-test"))
            QTimer::singleShot(650, &window,
                               [&] { window.runSmokeTest(option("--report-dir", appRoot + "/acceptance")); });
        return app.exec();
    } catch (const std::exception &error) {
        auto message = QString::fromUtf8(error.what());
        if (arguments.contains("--updater-test")) {
            writeReportFailure(option("--report", option("--report-dir", appRoot + "/acceptance/updater") + "/report.json"), error);
            return 1;
        }
        if (arguments.contains("--export-production-input-review") || arguments.contains("--export-direction-review") || arguments.contains("--recover-direction-review") || arguments.contains("--recover-asset-reviews") || arguments.contains("--repair-asset-framing") || arguments.contains("--resume-direction-review") || arguments.contains("--export-package") || arguments.contains("--run-director") || arguments.contains("--license-self-test") || arguments.contains("--issue-license") || arguments.contains("--self-test") || arguments.contains("--director-actions") || arguments.contains("--verify-package") ||
            arguments.contains("--sample-media")) {
            const auto fallback = arguments.contains("--run-director") ? appRoot + "/acceptance/director-run.json" : appRoot + "/acceptance/native-tests.json";
            writeReportFailure(option("--report", fallback), error);
            return 1;
        }
        QMessageBox::critical(nullptr, "导演台启动失败", message);
        return 1;
    }
}
