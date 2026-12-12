#include "engine.h"
#include "native-protected-director.h"
#include "native-protected-media.h"
#include "native-protected-generation.h"
#include "local-director-media.h"
#include "video-submission.h"
#include "model-selection.h"
#include "canvas.h"
#include "access.h"
#include "image-production.h"
#include <QtGui/QImage>

namespace {
void need(bool value, const QString &message) { if (!value) throw Failure(message); }
template<typename Function> void rejected(Function function) {
    bool blocked = false;
    try { function(); } catch (const std::exception &) { blocked = true; }
    need(blocked, "未经授权的生成输入未被拒绝");
}
QString hash(const QByteArray &bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}
ProtectedDirector::Response answer(const Object &value, int status = 200) {
    ProtectedDirector::Response response;
    response.status = status;
    response.body = json(value);
    response.contentType = "application/json";
    return response;
}
void legacyTransport(Object &job) {
    auto payload = job["payload"].toObject(), prepared = payload["protected_media"].toObject();
    prepared.remove("transport_version"); payload["protected_media"] = prepared; job["payload"] = payload;
}
}

Array protectedGenerationTests(const QString &appRoot, const QString &skillRoot) {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try { run(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
    };
    test("公开任务回执区分供应商完成与已下载待归档且普通list_jobs不泄露私密字段", [&] {
        QTemporaryDir temp; Store archive(temp.path()); const auto pid=archive.create("交付状态摘要隔离").value("id").toString();
        auto job=archive.enqueue(pid,"generation",{{"protected_media",Object{{"request_id",QString(32,'a')}}}});
        job["submitted"]=true;job["status"]="unknown";job["error"]="格式归档待处理";
        job["protected_media_receipt"]=Object{{"job",Object{{"state","completed"},{"origin","https://private-origin.invalid/key"},{"remote_id","private-remote"}}}};
        job["protected_media_download"]=Object{{"media_id","candidate"},{"complete",true},{"size",1024},{"bytes",1024},{"sha256",QString(64,'b')},{"path","C:/private-cached-video.media"}};
        archive.putJob(job);const auto delivery=Access::publicJob(job).value("delivery").toObject();
        need(delivery.value("provider_completed")==true&&delivery.value("download_complete")==true&&delivery.value("archive_complete")==false&&delivery.value("original_request_recoverable")==true&&delivery.value("note").toString().contains("归档待处理"),"已下载结果被误报为无结果或已归档");
        Engine executor(archive.root(),appRoot,skillRoot);executor.timer_.stop();Object parent;
        const auto listed=executor.callTool(archive,pid,"list_jobs",{},parent).value("jobs").toArray();
        need(listed.size()==1&&listed[0].toObject().value("delivery").toObject()==delivery,"普通list_jobs未沿用相同交付摘要");
        const auto bytes=json(listed);need(!bytes.contains("private-origin")&&!bytes.contains("private-cached")&&!bytes.contains("private-remote"),"安全交付摘要泄露路径或服务详情");
    });
    test("公开交付摘要正常归档与未提交未知状态保持独立且不代签成功", [&] {
        const Object prepared{{"protected_media",Object{{"request_id",QString(32,'c')}}}};
        Object job{{"id","delivery-fixture"},{"kind","generation"},{"status","queued"},{"payload",prepared}};
        auto delivery=Access::publicJob(job).value("delivery").toObject();
        need(delivery.value("provider_completed").isNull()&&delivery.value("download_complete").isNull()&&delivery.value("archive_complete")==false&&delivery.value("original_request_recoverable")==false,"未提交被当作已完成或已受理");
        job["submitted"]=true;job["status"]="unknown";job["protected_media_receipt"]=Object{{"job",Object{{"state","unknown"}}}};
        delivery=Access::publicJob(job).value("delivery").toObject();
        need(delivery.value("provider_completed").isNull()&&delivery.value("archive_complete")==false&&delivery.value("original_request_recoverable")==true,"未知供应商被签为完成或丢原请求");
        job["protected_media_receipt"]=Object{{"job",Object{{"state","completed"}}}};
        job["protected_media_download"]=Object{{"media_id","candidate"},{"complete",true},{"size",1024},{"sha256",QString(64,'d')}};
        job["retrieved_media"]=Object{{"candidate",Object{{"media_id","local-media"},{"source_sha256",QString(64,'d')}}}};
        job["result"]=Object{{"media",Array{Object{{"id","local-media"},{"kind","video"}}}}};
        delivery=Access::publicJob(job).value("delivery").toObject();
        need(delivery.value("provider_completed")==true&&delivery.value("download_complete")==true&&delivery.value("archive_complete")==true,"正常已归档状态缺失");
        job.remove("retrieved_media");job.remove("result");job["protected_media_download"]=Object{{"media_id","candidate"},{"complete",true},{"size",0},{"sha256","invalid"}};
        need(Access::publicJob(job).value("delivery").toObject().value("download_complete")==false,"仅complete标记冒充完整文件");
    });
    auto confirmVideo = [&](Store &archive, const QString &project, const QString &target) {
        // Isolated Store fixture uses the same native presentation and human-message consumer as Window.
        VideoSubmission::propose(archive, project, Array{target}, "本机mock手动视频，精确目录上限0.000001元；不访问供应商");
        VideoSubmission::markPresented(archive, project, VideoSubmission::proposals(archive, project));
        VideoSubmission::consume(archive, project, "可以，提交吧", uid("native_mock_user"));
    };
    QTemporaryDir formatFiles;
    const auto mp4File = formatFiles.path() + "/actual-mp4.media", movFile = formatFiles.path() + "/actual-mov.media";
    auto makeVideo = [&](const QString &container, const QString &file) {
        QProcess process;
        process.start(appRoot + "/tools/ffmpeg.exe", {"-hide_banner", "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i",
            "color=c=red:size=64x96:rate=24:duration=0.25", "-c:v", "mpeg4", "-q:v", "4", "-movflags", "+faststart", "-f", container, file});
        need(process.waitForStarted(10000) && process.waitForFinished(30000) && process.exitCode() == 0,
             "合成本地容器失败 · " + QString::fromUtf8(process.readAllStandardError()));
    };
    auto ingest = [&](Store &archive, const QString &pid, const QString &file, const QString &kind, const QString &sha = {}) {
        const Object plan{{"target_id", uid("format-target")}, {"purpose", kind == "video" ? "video" : "asset"}, {"media_type",kind},{"output_name","本机格式夹具"}};
        auto job = archive.enqueue(pid,"generation",{{"plan",plan}});job["protected_media_account_id"]="format-owner";
        Engine executor(archive.root(),appRoot,skillRoot);executor.timer_.stop();
        return executor.ingestProtectedCandidates(archive,job,plan,Array{Object{{"file",file},{"sha256",sha.isEmpty()?hash(readBytes(file)):sha},
            {"media_id",uid("remote")},{"candidate_index",0},{"mime","video/mp4"},{"kind","video"}}},{});
    };
    test("实际MP4内容规范后缀后完整解码入库且原字节不变", [&] {
        makeVideo("mp4",mp4File);const auto before=hash(readBytes(mp4File));
        need(ProtectedGeneration::canonicalMediaSuffix(mp4File)=="mp4","有效ftyp MP4未规范后缀");
        QTemporaryDir temp;Store archive(temp.path());const auto pid=archive.create("MP4别名归档").value("id").toString();
        const auto files=ingest(archive,pid,mp4File,"video");const auto medium=files.first().toObject();
        need(medium.value("kind")=="video"&&medium.value("width")==64&&medium.value("height")==96&&
            QFileInfo(archive.mediaPath(medium.value("id").toString(),pid)).suffix()=="mp4"&&medium.value("sha256")==before&&hash(readBytes(mp4File))==before,
            "MP4原字节、类型或实际尺寸归档错误");
    });
    const auto localWanJob = [](Store &archive, const QString &pid) {
        const Object owner{{"account_id", "offline-media-owner"}, {"identity_epoch", "offline-media-epoch"}};
        archive.setSetting("canvas-session", owner);
        const Object preset{{"id", "720p-vertical"}, {"aspect_ratio", "9:16"}, {"size", "720p"}};
        const QString priceVersion(64, '7');
        const Object price{{"version", 1}, {"currency", "CNY"}, {"pricing_version", priceVersion},
            {"reference_image_amount_micros", 0}, {"prices", Array{Object{{"preset", preset["id"]},
                {"seconds", 5}, {"estimated_amount_micros", 1600000}}}}};
        const Object model{{"id", "fixture-direct-wan3"}, {"name", "Wan3 本机验收"}, {"family", "wan3"},
            {"model", "wan3.0"}, {"protocol", "gateway-video"}, {"output", "video"},
            {"base_url", "https://media.example.invalid"}, {"credential", "fixture-media-credential"},
            {"formats", Array{"provider"}}, {"seconds", Array{5}}, {"max_references", 10}, {"presets", Array{preset}}, {"price", price}};
        archive.setSetting("local-director-media", {{"account_id", owner["account_id"]}, {"models", Array{model}}});
        const Object plan{{"target_id", "local-media-target"}, {"purpose", "video"}, {"media_type", "video"},
            {"output_name", "本机 Wan3 原片"}, {"duration", 5}, {"preset", preset["id"]}, {"model_route", model["id"]},
            {"prompt", "暮色落在空站台，一张车票从长椅滑到地面。"}, {"currency", "CNY"}, {"max_amount_micros", 1600000},
            {"pricing_version", priceVersion}, {"quote_version", 1}};
        auto prepared = ProtectedMedia::prepare(pid, plan, model["id"].toString());
        prepared["account_id"] = owner["account_id"];
        prepared["identity_epoch"] = owner["identity_epoch"];
        return archive.enqueue(pid, "generation", {{"plan", plan}, {"protected_media", prepared},
            {"local_media", LocalDirectorMedia::binding(archive, model["id"].toString())}});
    };
    test("本机Wan3中断后恢复原任务，刷新过期下载地址，解码归档且仅提交一次", [&] {
        if (!QFileInfo::exists(mp4File)) makeVideo("mp4", mp4File);
        const auto media = readBytes(mp4File);
        QTemporaryDir temp; Store archive(temp.path());
        const auto pid = archive.create("本机 Wan3 断点验收")["id"].toString();
        auto job = localWanJob(archive, pid);
        job["status"] = "running";
        archive.putJob(job);
        const auto catalog = LocalDirectorMedia::catalog(archive);
        need(catalog.size() == 1 && !json(catalog).contains("fixture-media-credential") &&
             !json(catalog).contains("media.example.invalid"), "普通目录泄露供应商凭据或地址");
        const auto cancel = std::make_shared<std::atomic_bool>(false);
        const QString remote = "original-task-726";
        int posts = 0, polls = 0, downloads = 0;
        QStringList progress;
        const auto record = [&](const QString &status) { progress.append(status); };
        const auto wire = [&](const QUrl &url, const QByteArray &body, bool authenticated) -> QByteArray {
            if (!body.isNull()) {
                need(authenticated && ++posts == 1 && url.path() == "/v8/videos/generations", "重发了付费提交");
                const auto params = QJsonDocument::fromJson(body).object();
                need(params["model"] == "wan3.0" && params["duration"] == 5 && params["resolution"] == "720p" &&
                     params["mode"] == "t2v" && !params.contains("reference_images"), "原请求规格与确认项不一致");
                cancel->store(true);
                return json(Object{{"code", 200}, {"data", Object{{"task_id", remote}, {"status", "QUEUED"}}}});
            }
            if (authenticated) {
                need(url.path() == "/v8/videos/generations/" + remote, "查询换成了不同供应商任务");
                ++polls;
                if (polls == 1) throw ServiceFailure("模拟查询网络中断", 503, true);
                if (polls == 2)
                    return json(Object{{"data", Object{{"id", remote}, {"status", "RUNNING"}, {"progress", "31%"}}}});
                return json(Object{{"data", Object{{"id", remote}, {"status", "SUCCESS"},
                    {"metadata", Object{{"url", polls == 3 ? "https://cdn.example.invalid/stale" : "https://cdn.example.invalid/fresh"}}}}}});
            }
            need(url.host() == "cdn.example.invalid", "向未预期地址下载文件");
            ++downloads;
            if (url.path() == "/stale") throw ServiceFailure("模拟下载链接过期", 403, false);
            need(url.path() == "/fresh", "过期链接未沿原任务刷新");
            return media;
        };
        rejected([&] { LocalDirectorMedia::run(archive, job, cancel, record, wire); });
        job = archive.job(job["id"].toString());
        need(job["submitted"] == true && job["external_id"] == remote && posts == 1 && polls == 0, "中断前原受理编号未落盘");
        archive.recoverJobs();
        job = archive.job(job["id"].toString());
        need(job["status"] == "queued" && job["external_id"] == remote, "重启未沿原受理任务自动恢复");
        cancel->store(false);
        const auto candidates = LocalDirectorMedia::run(archive, job, cancel, record, wire);
        need(candidates.size() == 1 && candidates.first().toObject()["sha256"] == hash(media) &&
             progress.contains("供应商正在生成 · 31%") && posts == 1 && polls == 4 && downloads == 2, "原任务恢复、进度或媒体摘要错误");
        need(Access::publicJob(job)["delivery"].toObject()["download_complete"] == true, "下载状态未进入普通队列回执");
        Engine executor(archive.root(), appRoot, skillRoot); executor.timer_.stop();
        const auto files = executor.ingestProtectedCandidates(archive, job, job["payload"].toObject()["plan"].toObject(), candidates, {});
        need(files.size() == 1 && files.first().toObject()["sha256"] == hash(media) &&
             Access::publicJob(job)["delivery"].toObject()["archive_complete"] == true, "原视频未完整解码归档");
        const auto bill = job["billing"].toObject();
        need(bill["estimated_amount_micros"] == 1600000 && bill["settlement"] == "pending_provider_receipt" &&
             !bill.contains("actual_charge_micros"), "供应商未对账却误报实扣");
        archive.setSetting("canvas-session", {{"account_id", "other-owner"}, {"identity_epoch", "other-epoch"}});
        rejected([&] { LocalDirectorMedia::run(archive, job, cancel, record, wire); });
        need(LocalDirectorMedia::catalog(archive).isEmpty() && posts == 1 && polls == 4 && downloads == 2, "跨账号可使用或读取原任务");
    });
    test("本机Wan3区分明确未受理与提交结果不明，保留原编号且不盲目重扣", [&] {
        QTemporaryDir temp; Store archive(temp.path());
        const auto pid = archive.create("本机 Wan3 提交受理")["id"].toString();
        const auto ignore = [](const QString &) {};
        auto declined = localWanJob(archive, pid);
        rejected([&] { LocalDirectorMedia::run(archive, declined, {}, ignore,
            [](const QUrl &, const QByteArray &, bool) { return json(Object{{"code", "402"}}); }); });
        declined = archive.job(declined["id"].toString());
        need(declined["submitted"] == false && declined["billing"].toObject()["settlement"] == "not_dispatched",
             "供应商明确拒绝未释放未受理金额");
        const auto anotherProject = archive.create("本机 Wan3 提交超时")["id"].toString();
        auto unknown = localWanJob(archive, anotherProject);
        unknown["status"] = "running";
        archive.putJob(unknown);
        int posts = 0;
        const auto dropped = [&](const QUrl &, const QByteArray &body, bool) -> QByteArray {
            if (!body.isNull()) ++posts;
            throw ServiceFailure("模拟发送后连接丢失", 0, true);
        };
        rejected([&] { LocalDirectorMedia::run(archive, unknown, {}, ignore, dropped); });
        archive.recoverJobs();
        unknown = archive.job(unknown["id"].toString());
        rejected([&] { LocalDirectorMedia::run(archive, unknown, {}, ignore, dropped); });
        need(unknown["status"] == "unknown" && unknown["submitted"] == true && unknown["submission_id"].isString() && posts == 1,
             "受理情况不明时重新发起了生成");
    });
    test("本机资产图沿原任务提交并记当前价格，恢复不重复生成", [&] {
        QTemporaryDir temp; Store archive(temp.path());
        const auto pid = archive.create("本机资产入库")["id"].toString();
        archive.setSetting("canvas-session", {{"account_id", "image-owner"}, {"identity_epoch", "image-session"}});
        const QString pricingVersion(64, 'c');
        const Object preset{{"id", "asset-1k"}, {"size", "1K"}, {"aspect_ratio", "1:1"}, {"usage", "asset"}};
        const Object price{{"version", 1}, {"currency", "CNY"}, {"pricing_version", pricingVersion},
            {"prices", Array{Object{{"preset", preset["id"]}, {"seconds", 0}, {"estimated_amount_micros", 150000}}}}};
        Object model{{"id", "offline-asset"}, {"name", "资产测试"}, {"output", "image"}, {"protocol", "gateway-image"},
            {"base_url", "https://media.example.invalid"}, {"credential", "fixture-image-key"}, {"formats", Array{"provider"}},
            {"presets", Array{preset}}, {"price", price}, {"contract", Object{{"models", Object{{"1K", "fixture-image-model"}}}, {"ratios", Array{"1:1"}}}}};
        const auto setModel = [&] { archive.setSetting("local-director-media", {{"account_id", "image-owner"}, {"models", Array{model}}}); };
        setModel();
        const Object plan{{"target_id", "asset-target"}, {"purpose", "asset"}, {"media_type", "image"},
            {"prompt", "一张在屋檐下被雨晕开的纸质戏票"}, {"preset", preset["id"]}, {"model_route", model["id"]},
            {"currency", "CNY"}, {"pricing_version", pricingVersion}, {"quote_version", 1}};
        const auto prepared = ProtectedMedia::prepare(pid, plan, model["id"].toString());
        auto job = archive.enqueue(pid, "generation", {{"plan", plan}, {"protected_media", prepared},
            {"local_media", LocalDirectorMedia::binding(archive, model["id"].toString())}});
        QImage image(40, 40, QImage::Format_RGB32); image.fill(QColor("#978371"));
        QByteArray png; QBuffer buffer(&png); buffer.open(QIODevice::WriteOnly);
        need(image.save(&buffer, "PNG"), "资产测试图编码失败");
        const auto ignore = [](const QString &) {};
        int posts = 0;
        const auto wire = [&](const QUrl &url, const QByteArray &body, bool auth) {
            need(auth && url.path() == "/v8/images/generations" && !body.isNull() && ++posts == 1,
                 "重发了资产生成或使用错误线路");
            return json(Object{{"data", Array{Object{{"b64_json", QString::fromLatin1(png.toBase64())}}}}});
        };
        auto updatedPrice = price; updatedPrice["pricing_version"] = QString(64, 'd');
        updatedPrice["prices"] = Array{Object{{"preset", preset["id"]}, {"seconds", 0}, {"estimated_amount_micros", 160000}}};
        model["price"] = updatedPrice; setModel();
        const auto candidates = LocalDirectorMedia::run(archive, job, {}, ignore, wire);
        job = archive.job(job["id"].toString());
        need(LocalDirectorMedia::run(archive, job, {}, ignore, wire) == candidates && posts == 1, "续跑资产重新发起了生成");
        Engine executor(archive.root(), appRoot, skillRoot); executor.timer_.stop();
        const auto files = executor.ingestProtectedCandidates(archive, job, plan, candidates, {});
        need(files.size() == 1 && files.first().toObject()["sha256"] == hash(png) &&
             job["billing"].toObject()["estimated_amount_micros"] == 160000, "资产未真实归档或未保存当前价格");
    });
    test("实际QuickTime的qt别名规范mov且原内容完整解码", [&] {
        makeVideo("mov",movFile);const auto mime=QMimeDatabase().mimeTypeForFile(movFile,QMimeDatabase::MatchContent);
        need(mime.name()=="video/quicktime"&&mime.preferredSuffix()=="qt"&&ProtectedGeneration::canonicalMediaSuffix(movFile)=="mov","未复现和修复Qt别名");
        QTemporaryDir temp;Store archive(temp.path());const auto pid=archive.create("MOV别名归档").value("id").toString();
        const auto files=ingest(archive,pid,movFile,"video");const auto medium=files.first().toObject();
        need(QFileInfo(archive.mediaPath(medium.value("id").toString(),pid)).suffix()=="mov"&&medium.value("kind")=="video"&&medium.value("sha256")==hash(readBytes(movFile)),"MOV内容未保真归档");
    });
    test("原PNG及JPEG内容识别路径保留且远端类型提示不代替实际像素", [&] {
        QTemporaryDir temp;Store archive(temp.path());const auto pid=archive.create("原位图路径").value("id").toString();
        for(const auto &format:{"PNG","JPEG"}){
            QImage image(32,48,QImage::Format_RGB32);image.fill(QColor("#735a48"));QByteArray bytes;QBuffer buffer(&bytes);buffer.open(QIODevice::WriteOnly);
            need(image.save(&buffer,format),"位图夹具编码失败");const auto file=temp.path()+"/"+format+".media";writeBytes(file,bytes);
            const auto files=ingest(archive,pid,file,"image");const auto medium=files.first().toObject();
            need(medium.value("kind")=="image"&&medium.value("width")==32&&medium.value("height")==48&&medium.value("sha256")==hash(bytes),"既有位图路径被格式修复改变");
        }
    });
    test("HTML未知文件及伪ftyp不能以远端mp4标签入库", [&] {
        QTemporaryDir temp;Store archive(temp.path());const auto pid=archive.create("伪造格式拒绝").value("id").toString();
        const QList<QByteArray> bad{QByteArray("<!doctype html><html><body>error</body></html>"),QByteArray(64,char(0x87)),QByteArray::fromHex("000000206674797069736f6d0000020069736f6d69736f32617663316d7034310000000866726565")};
        for(int i=0;i<bad.size();++i){const auto file=temp.path()+"/bad"+QString::number(i)+".mp4";writeBytes(file,bad[i]);rejected([&]{ingest(archive,pid,file,"video");});}
        need(archive.media(pid).isEmpty(),"伪文件污染了媒体库");
    });
    test("规范容器前原件SHA变化拒绝且实际型别守卫仍生效", [&] {
        if(!QFileInfo::exists(mp4File))makeVideo("mp4",mp4File);
        QTemporaryDir temp;Store archive(temp.path());const auto pid=archive.create("SHA与型别拒绝").value("id").toString();
        rejected([&]{ingest(archive,pid,mp4File,"video",QString(64,'0'));});
        rejected([&]{ingest(archive,pid,mp4File,"image");});
        need(archive.media(pid).isEmpty(),"摘要或类型不符时已插入媒体");
    });
    test("可识别ftyp但实际截断的视频完整解码失败并保留原件", [&] {
        if(!QFileInfo::exists(mp4File))makeVideo("mp4",mp4File);
        QTemporaryDir temp;Store archive(temp.path());const auto pid=archive.create("截断媒体拒绝").value("id").toString();
        const auto bytes=readBytes(mp4File);const auto data=bytes.indexOf("mdat");need(data>=4,"缺少实际mdat数据段");
        const auto file=temp.path()+"/truncated.media";writeBytes(file,bytes.left(data+4+(bytes.size()-data-4)/2));const auto before=hash(readBytes(file));
        need(probeMedia(file,appRoot+"/tools/ffmpeg.exe").value("kind")=="video","截断夹具未保留可识别的视频容器头");
        bool decodeRejected=false;try{ingest(archive,pid,file,"video");}catch(const Failure &error){decodeRejected=QString::fromUtf8(error.what()).contains("完整解码失败");}
        need(decodeRejected&&archive.media(pid).isEmpty()&&hash(readBytes(file))==before,"截断媒体未在完整解码处拒绝或原件被改变");
    });
    QTemporaryDir temporary;
    const auto toolsRoot = temporary.path() + "/app";
    const Object fixturePriceRow{{"preset", "720p-16_9"}, {"seconds", 15}, {"estimated_amount_micros", 1}};
    const Object fixturePrice{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')},
        {"reference_image_amount_micros", 0}, {"prices", Array{fixturePriceRow}}};
    const Object videoModel{{"id", "sd25-isolated"}, {"name", "SD2.5 隔离线路"}, {"family", "sd2.5"},
        {"configured", true}, {"price", fixturePrice},
        {"model", "seedance2.5"}, {"output", "video"}, {"protocol", "legacy-video"},
        {"max_references", 9}, {"seconds", Array{15}}, {"presets", Array{Object{{"id", "720p-16_9"},
            {"size", "720p"}, {"aspect_ratio", "16:9"}}}}, {"formats", Array{"provider"}}};
    test("SD2.5 三秒剪辑以四秒素材执行，五秒和六秒按原时长传输", [&] {
        QTemporaryDir isolated;
        Store archive(isolated.path());
        auto p = archive.create("短镜头真实时长");
        const auto pid = p["id"].toString();
        p = ModelSelection::choose(archive, pid, p["revision"].toInt(), "sd2.5", "sd25-isolated", {{"actor", "user_interface"}});
        auto profile = p["spec"].toObject();
        profile["width"] = 1280; profile["height"] = 720;
        p = archive.save(pid, p["revision"].toInt(), {{"spec", profile},
            {"shots", Array{Object{{"id", "S01"}, {"duration", 3}, {"title", "三秒"}}}}}, "隔离短镜头");
        auto currentModel = videoModel;
        currentModel["seconds"] = Array{4, 5, 6, 15, 30};
        Object shortPlan;
        for (const int seconds : {3, 5, 6, 30}) {
            Object plan{{"duration", seconds}, {"prompt", "灰色色块保持静止。"}, {"target_id", "S01"}};
            ProtectedGeneration::bindVideoRoute(plan, p, Array{currentModel});
            const auto request = ProtectedMedia::prepare(pid, plan, currentModel["id"].toString());
            need(plan["duration"] == seconds && request["seconds"] == qMax(4, seconds), "剪辑时长与实际生成时长绑定错误");
            if (seconds == 3) shortPlan = plan;
        }
        const auto file = isolated.path() + "/source.mp4";
        QProcess encode;
        encode.start(appRoot + "/tools/ffmpeg.exe", {"-hide_banner", "-nostdin", "-loglevel", "error", "-f", "lavfi",
            "-i", "color=s=160x90:r=30:d=4", "-an", "-c:v", "mpeg4", "-threads", "1", "-y", file});
        need(encode.waitForFinished(30000) && encode.exitCode() == 0, "四秒30fps隔离素材生成失败");
        const auto media = archive.ingest(pid, file, probeMedia(file, appRoot + "/tools/ffmpeg.exe"));
        auto child = archive.enqueue(pid, "generation", {{"plan", shortPlan}});
        child["status"] = "succeeded";
        child["result"] = Object{{"media", Array{media}}};
        archive.putJob(child);
        Engine editor(archive.root(), appRoot, skillRoot);
        editor.timer_.stop();
        editor.assembleRoughCut(archive, pid);
        const auto timeline = archive.get(pid)["timeline"].toArray();
        need(timeline.size() == 1 && timeline.first().toObject()["out"] == 3 &&
             media["duration"].toDouble() >= 4 && hash(readBytes(file)) == media["sha256"].toString(),
             "三秒剪辑未落盘或四秒原片被替换");
    });
#if FBWX_DEVELOPER_BUILD
    writeBytes(toolsRoot + "/private/canvas-tools.pack", Access::protect(json(Object{{"models", Array{videoModel}}})));
#endif
    Store canvasStore(temporary.path() + "/canvas");
    auto film = canvasStore.create("生成来源隔离项目");
    const auto filmId = film["id"].toString();
    canvasStore.setSetting("canvas-session", {{"identity_epoch", "generation-fixture"}, {"account_id", "generation-owner"}});
    canvasStore.setSetting("desktop-media-catalog", {{"models", Array{videoModel}}, {"at", nowSeconds()}, {"identity_epoch", "generation-fixture"}});
    Engine canvasEngine(canvasStore.root(), toolsRoot, skillRoot);
    canvasEngine.timer_.stop();
    Object toolJob = canvasStore.enqueue(filmId, "agent", {{"text", "本地隔离来源测试"}});
    canvasEngine.callTool(canvasStore, filmId, "upsert_canvas_node", {{"canvas_revision", 0}, {"node_id", "video_test"},
        {"type", "video"}, {"data", Object{{"text", "色块缓慢移动"}, {"provider_model", "sd25-isolated"},
            {"source", "manual_canvas"}, {"preset", "720p-16_9"}, {"seconds", 15}, {"output_format", "provider"}, {"generation_mode", "text"}}}}, toolJob);
    test("Agent不能伪造手动画布来源绕过设计选模", [&] {
        rejected([&] { canvasEngine.callTool(canvasStore, filmId, "enqueue_canvas_generation", {{"node_id", "video_test"}}, toolJob); });
        need(canvasStore.jobs(filmId).size() == 1, "拒绝后仍排入生成任务");
    });
    test("真实UI独立手动节点保留原有明确模型直接排产入口", [&] {
        confirmVideo(canvasStore, filmId, "video_test");
        auto queued = canvasEngine.enqueueCanvas(canvasStore, filmId, "video_test");
        const auto payload = queued["payload"].toObject(), plan = payload["plan"].toObject();
        need(plan["source"] == "manual_canvas" && plan["model_route"] == "sd25-isolated", "手动来源或明确模型丢失");
        auto basis = plan; basis.remove("sha256");
        need(plan["sha256"] == digest(basis), "最终画布快照未包含来源和规格");
        queued["status"] = "cancelled"; canvasStore.putJob(queued);
    });
    test("已有镜表的Agent视频必须关联真实镜号且正文凭据不能经通用节点工具伪造", [&] {
        film = ModelSelection::choose(canvasStore, filmId, film["revision"].toInt(), "sd2.5", "sd25-isolated", {{"actor", "user_interface"}});
        film = canvasStore.save(filmId, film["revision"].toInt(), {{"shots", Array{Object{{"id", "S1"}, {"title", "看见色块"},
            {"duration", 15}, {"intent", "观察变化"}, {"action", "色块移动"}, {"camera", "固定"}, {"asset_ids", Array{}}}}}}, "隔离镜表");
        rejected([&] { canvasEngine.callTool(canvasStore, filmId, "enqueue_canvas_generation", {{"node_id", "video_test"}}, toolJob); });
        auto state = canvasStore.canvas(filmId);
        rejected([&] { canvasEngine.callTool(canvasStore, filmId, "upsert_canvas_node", {{"canvas_revision", state["revision"]},
            {"node_id", "video_test"}, {"type", "video"}, {"data", Object{{"video_prompt_selection_id", ModelSelection::state(film)["selection_id"]}}}}, toolJob); });
        auto document = state["document"].toObject();
        auto nodes = document["nodes"].toArray(); auto node = nodes.first().toObject(); auto data = node["data"].toObject();
        data["video_prompt_rule_proof"] = Object{{"coverage", true}}; node["data"] = data; nodes[0] = node; document["nodes"] = nodes;
        rejected([&] { canvasEngine.callTool(canvasStore, filmId, "save_canvas", {{"revision", state["revision"]}, {"document", document}}, toolJob); });
    });

    {
        Store frames(temporary.path() + "/frames");
        const auto frameProject = frames.create("首尾帧正常画布入口回归")["id"].toString();
        const auto frameRoot = temporary.path() + "/frame-app";
        auto wan = videoModel;
        wan["id"] = "frame-route"; wan["name"] = "隔离首尾帧线路"; wan["family"] = "wan3";
        wan["capabilities"] = Object{{"modes", Array{"text", "image", "reference"}}};
        auto legacy = wan; legacy["id"] = "legacy-frame-route"; legacy.remove("capabilities");
        const Array models{wan, legacy, videoModel};
#if FBWX_DEVELOPER_BUILD
        writeBytes(frameRoot + "/private/canvas-tools.pack", Access::protect(json(Object{{"models", models}})));
#endif
        frames.setSetting("canvas-session", {{"identity_epoch", "frame-fixture"}, {"account_id", "frame-owner"}});
        frames.setSetting("desktop-media-catalog", {{"models", models}, {"identity_epoch", "frame-fixture"}});
        Engine frameEngine(frames.root(), frameRoot, skillRoot); frameEngine.timer_.stop();
        Object actor;
        QStringList media;
        test("空画布可直接添加首张素材并保留后续媒体映射", [&] {
            for (int index = 0; index < 3; ++index) {
                QImage pixels(64, 64, QImage::Format_RGB32); pixels.fill(QColor(30 + index * 40, 60, 90));
                const auto file = temporary.path() + QString("/frame-%1.png").arg(index);
                need(pixels.save(file), "首尾帧夹具无法保存");
                const auto medium = frames.ingest(frameProject, file, {{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 64}});
                media.append(medium["id"].toString());
                frameEngine.callTool(frames, frameProject, "attach_canvas_media", {{"canvas_revision", frames.canvas(frameProject).value("revision").toInt(0)},
                    {"node_id", QString("frame_%1").arg(index)}, {"media_id", medium["id"]}}, actor);
            }
            const auto videoFile = temporary.path() + "/frame-video.mp4";
            writeBytes(videoFile, "synthetic video metadata fixture");
            const auto video = frames.ingest(frameProject, videoFile, {{"kind", "video"}, {"mime", "video/mp4"}, {"width", 64}, {"height", 64}, {"duration", 1}});
            frameEngine.callTool(frames, frameProject, "attach_canvas_media", {{"canvas_revision", frames.canvas(frameProject).value("revision").toInt(0)},
                {"node_id", "video_reference"}, {"media_id", video["id"]}}, actor);
            need(frames.canvas(frameProject)["document"].toObject()["nodes"].toArray().size() == 4 &&
                frames.canvas(frameProject)["local_media"].toObject().size() == 4, "首张素材初始化或后续映射丢失");
        });
        int targets = 0;
        auto target = [&](const QString &route, const QStringList &sources, const QString &mode = "image") {
            const auto nodeId = QString("frames_%1").arg(++targets);
            frameEngine.callTool(frames, frameProject, "upsert_canvas_node", {{"canvas_revision", frames.canvas(frameProject).value("revision").toInt(0)},
                {"node_id", nodeId}, {"type", "video"}, {"data", Object{{"text", "物体从首帧状态移动到尾帧状态"},
                    {"provider_model", route}, {"preset", "720p-16_9"}, {"seconds", 15}, {"output_format", "provider"}, {"generation_mode", mode}}}}, actor);
            for (const auto &source : sources)
                frameEngine.callTool(frames, frameProject, "connect_canvas_nodes", {{"canvas_revision", frames.canvas(frameProject).value("revision").toInt(0)},
                    {"source", source}, {"target", nodeId}, {"role", "general"}}, actor);
            return nodeId;
        };
        auto enqueue = [&](const QString &nodeId) {
            confirmVideo(frames, frameProject, nodeId);
            auto queued = frameEngine.enqueueCanvas(frames, frameProject, nodeId);
            queued["status"] = "cancelled"; frames.putJob(queued);
            return queued["payload"].toObject();
        };
        test("Wan图生画布单图明确首帧并经正常手动入口入队", [&] {
            const auto payload = enqueue(target("frame-route", {"frame_1"}));
            const auto refs = payload["plan"].toObject()["references"].toArray();
            need(refs.size() == 1 && refs[0].toObject()["role"] == "first_frame" &&
                refs[0].toObject()["media"].toObject()["id"].toString() == media[1], "单首帧角色或真实媒体绑定错误");
            need(ProtectedMedia::prepare(frameProject, payload["plan"].toObject(), "frame-route")["local_references"].toArray() == refs,
                 "受保护请求丢失首帧绑定");
        });
        test("Wan图生画布双图按实际连接顺序绑定首尾并保留请求顺序", [&] {
            const auto payload = enqueue(target("frame-route", {"frame_2", "frame_0"}));
            const auto refs = payload["plan"].toObject()["references"].toArray();
            need(refs.size() == 2 && refs[0].toObject()["role"] == "first_frame" && refs[1].toObject()["role"] == "last_frame" &&
                refs[0].toObject()["media"].toObject()["id"].toString() == media[2] && refs[1].toObject()["media"].toObject()["id"].toString() == media[0],
                "首尾帧被反转、按编号排序或仍当普通参考");
            need(ProtectedMedia::prepare(frameProject, payload["plan"].toObject(), "frame-route")["local_references"].toArray() == refs,
                 "受保护请求改变首尾帧顺序或角色");
        });
        test("Wan首尾帧在本地拒绝超两图空参考与非图像且不创建生成任务", [&] {
            for (const auto &sources : QList<QStringList>{{"frame_0", "frame_1", "frame_2"}, {"video_reference"}, {}}) {
                const auto nodeId = target("frame-route", sources);
                const auto count = frames.jobs(frameProject).size();
                rejected([&] { frameEngine.enqueueCanvas(frames, frameProject, nodeId); });
                need(frames.jobs(frameProject).size() == count, "无效首尾帧仍创建任务");
            }
        });
        test("Wan旧线路仍限单首帧且参考生与其他模型保持原参考角色", [&] {
            rejected([&] { enqueue(target("legacy-frame-route", {"frame_0", "frame_1"})); });
            need(enqueue(target("legacy-frame-route", {"frame_0"}))["plan"].toObject()["references"].toArray().size() == 1,
                 "未声明双帧能力的旧线路失去原单首帧能力");
            for (const auto &route : {QString("frame-route"), QString("sd25-isolated")}) {
                const auto mode = route == "frame-route" ? "reference" : "image";
                const auto refs = enqueue(target(route, {"frame_1", "frame_0"}, mode))["plan"].toObject()["references"].toArray();
                need(refs.size() == 2 && refs[0].toObject()["role"] == "general" && refs[1].toObject()["role"] == "general",
                     "参考生或其他模型被强改为首尾帧");
            }
        });
    }

#if !FBWX_DEVELOPER_BUILD
    {
        const Object selection{{"family", "wan3"}, {"route", "rounded-video"}, {"selection_id", "original-paid-prompt-selection"}};
        const Object video{{"id", "rounded-video"}, {"name", "Wan3取整回归"}, {"family", "wan3"}, {"output", "video"}, {"configured", true},
            {"presets", Array{Object{{"id", "480p-16_9"}, {"size", "480p"}, {"aspect_ratio", "16:9"}},
                Object{{"id", "480p-9_16"}, {"size", "480p"}, {"aspect_ratio", "9:16"}},
                Object{{"id", "720p-16_9"}, {"size", "720p"}, {"aspect_ratio", "16:9"}},
                Object{{"id", "720p-9_16"}, {"size", "720p"}, {"aspect_ratio", "9:16"}}}}};
        auto bind = [&](int width, int height, const Object &model, const QString &requested = QString()) {
            const Object project{{"spec", Object{{"width", width}, {"height", height}, {"fps", 24}, {"duration", 2}}},
                {"bible", Object{{"video_model_selection", selection}}}};
            const auto before = digest(project);
            Object plan{{"purpose", "video"}, {"prompt", "已付费保存的原Wan3正文"}, {"basis", "original-prompt-basis"},
                {"preset", requested}, {"references", Array{}}};
            const auto bound = ProtectedGeneration::bindVideoRoute(plan, project, Array{model});
            need(bound["id"] == model["id"] && digest(project) == before && plan["project_spec"] == project["spec"] &&
                plan["prompt"] == "已付费保存的原Wan3正文" && plan["basis"] == "original-prompt-basis" &&
                plan["video_model_selection"].toObject()["selection_id"] == selection["selection_id"], "画幅适配改写了原规格、正文或选模依据");
            return plan;
        };
        test("release视频854乘480及480乘854取整匹配16比9和9比16且720p精确规格保持", [&] {
            for (const auto &size : QList<QSize>{QSize(854, 480), QSize(480, 854), QSize(853, 480), QSize(480, 853), QSize(1280, 720), QSize(720, 1280)}) {
                const auto expected = QString::number(qMin(size.width(), size.height())) + (size.width() > size.height() ? "p-16_9" : "p-9_16");
                need(bind(size.width(), size.height(), video)["preset"] == expected, "常见取整规格未保留服务目录预设");
            }
        });
        test("release视频常见画幅仅容许长边一像素且非标准保持严格拒绝", [&] {
            for (const auto &size : QList<QSize>{QSize(850, 480), QSize(480, 850), QSize(852, 480), QSize(855, 480), QSize(1000, 480)})
                rejected([&] { bind(size.width(), size.height(), video); });
            for (const auto &aspect : QStringList{"4:3", "3:4", "3:2", "2:3", "1:1"}) {
                auto model = video;
                model["presets"] = Array{Object{{"id", "rounded-common"}, {"size", "480p"}, {"aspect_ratio", aspect}}};
                const bool portrait = aspect == "3:4" || aspect == "2:3";
                const int edge = aspect == "1:1" ? 480 : (aspect == "4:3" || aspect == "3:4" ? 640 : 720);
                need(bind(portrait ? 480 : edge + 1, portrait ? edge + 1 : 480, model)["preset"] == "rounded-common", "白名单画幅一像素边界被拒绝");
                rejected([&] { bind(portrait ? 480 : edge + 2, portrait ? edge + 2 : 480, model); });
            }
        });
        test("release视频精确非标准预设优先于默认及指定取整预设且图像不应用容差", [&] {
            auto model = video; auto presets = model["presets"].toArray();
            auto rounded = presets[0].toObject(); rounded["default_for"] = "video"; presets[0] = rounded;
            presets.append(Object{{"id", "exact-427_240"}, {"size", "480p"}, {"aspect_ratio", "427:240"}}); model["presets"] = presets;
            need(bind(854, 480, model, "480p-16_9")["preset"] == "exact-427_240", "默认或指定取整预设覆盖了精确匹配");
            model["presets"] = Array{Object{{"id", "exact-85_48"}, {"size", "480p"}, {"aspect_ratio", "85:48"}}};
            need(bind(850, 480, model)["preset"] == "exact-85_48", "目录明确支持的原非标准画幅被归一化");
            auto image = video; image["output"] = "image";
            image["price"] = Object{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')}};
            const Object plan{{"purpose", "storyboard"}, {"project_spec", Object{{"width", 854}, {"height", 480}}}};
            rejected([&] { ProtectedGeneration::imageRoute(Array{image}, plan); });
        });
        test("release视频零负尺寸与异常画幅尺寸预设安全拒绝", [&] {
            for (const auto &size : QList<QSize>{QSize(0, 0), QSize(0, 480), QSize(854, 0), QSize(-854, 480), QSize(854, -480)})
                rejected([&] { bind(size.width(), size.height(), video); });
            for (const auto &aspect : Array{QJsonValue(), QJsonValue(16), QJsonValue("16:0"), QJsonValue("-16:9"),
                     QJsonValue("16:9 "), QJsonValue("16/9"), QJsonValue("32:18"), QJsonValue("427:239")}) {
                auto model = video; model["presets"] = Array{Object{{"id", "malformed"}, {"size", "480p"}, {"aspect_ratio", aspect}}};
                rejected([&] { bind(854, 480, model); });
            }
            auto wrongSize = video; wrongSize["presets"] = Array{Object{{"id", "wrong-size"}, {"size", "720p"}, {"aspect_ratio", "16:9"}}};
            rejected([&] { bind(854, 480, wrongSize); });
            auto missingId = video; missingId["presets"] = Array{Object{{"size", "480p"}, {"aspect_ratio", "16:9"}}};
            rejected([&] { bind(854, 480, missingId); });
        });
    }
    test("多个图像模型和视频模型可同时选择", [&] {
        Store routes(temporary.path() + "/mixed-image-video-routes");
        const auto pid = routes.create("唯一生图不得误伤视频") ["id"].toString();
        const Object image{{"id", "minimax-h3-image"}, {"name", "MiniMax H3 Image"},
            {"output", "image"}, {"configured", true}};
        auto otherImage = image; otherImage["id"] = "image-alternative";
        auto retired = image; retired["id"] = "retired-image25-sunburst"; retired["protocol"] = "legacy-image";
        const Object video{{"id", "director-video"}, {"name", "Wan3"}, {"family", "wan3"},
            {"output", "video"}, {"configured", true}};
        auto disabled = video; disabled["id"] = "disabled-video"; disabled["configured"] = false;
        const Array catalog{image, otherImage, retired, video, disabled};
        routes.setSetting("canvas-session", {{"identity_epoch", "mixed-epoch"}, {"account_id", "mixed-owner"}});
        routes.setSetting("desktop-media-catalog", {{"models", catalog}, {"identity_epoch", "mixed-epoch"}});
        Engine executor(routes.root(), temporary.path() + "/mixed-app", skillRoot); executor.timer_.stop();
        const auto models = executor.canvasModels(routes);
        QSet<QString> ids;
        for (const auto &entry : models) ids.insert(entry.toObject()["id"].toString());
        need(ids == QSet<QString>{"minimax-h3-image", "image-alternative", "director-video"}, "已配置的图像或视频缺失，或停用线路仍可见");
        auto actor = routes.enqueue(pid, "agent", {{"text", "视频模型选Wan3即可"}});
        const auto canvas = executor.callTool(routes, pid, "read_canvas", {}, actor);
        need(canvas["models"].toArray() == models, "导演可见目录与执行器目录不一致");
        executor.callTool(routes, pid, "select_video_model", {{"revision", routes.get(pid)["revision"]}, {"family", "wan3"}, {"route", "director-video"},
            {"source_job_id", actor["id"]}, {"quote", "视频模型选Wan3即可"}}, actor);
        need(ModelSelection::resolveRoute(routes.get(pid), models) == "director-video", "真实选模工具仍拒绝已配置Wan3");
        const auto unbound = routes.create("家族选模解析Wan3") ["id"].toString();
        auto selected = ModelSelection::choose(routes, unbound, routes.get(unbound)["revision"].toInt(), "wan3", "", {{"actor", "user_interface"}});
        need(ModelSelection::resolveRoute(selected, models) == "director-video", "仅选家族无法解析唯一Wan3线路");
        routes.setSetting("desktop-media-catalog", {{"models", Array{otherImage, retired, video, disabled}}, {"identity_epoch", "mixed-epoch"}});
        QSet<QString> withoutH3;
        for (const auto &entry : executor.canvasModels(routes)) withoutH3.insert(entry.toObject()["id"].toString());
        need(withoutH3 == QSet<QString>{"image-alternative", "director-video"}, "无MiniMax目录的原过滤行为改变");
        need(routes.jobs(pid).size() == 1, "目录与选模回归意外创建制作任务");
    });
#endif
    Store store(temporary.path() + "/image");
    {
        Store routes(temporary.path() + "/image-routes");
        const auto pid = routes.create("资产显式图像路线回归")["id"].toString();
        const auto routeRoot = temporary.path() + "/route-app";
        const Object primary{{"id", "image-primary"}, {"name", "默认图像线路"}, {"output", "image"}, {"configured", true},
            {"protocol", "gateway-image"}, {"model", "fixture"}, {"max_references", 0}, {"default_for", Array{"asset"}}, {"formats", Array{"provider"}},
            {"price", Object{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')}}},
            {"presets", Array{Object{{"id", "square"}, {"size", "1K"}, {"aspect_ratio", "1:1"}, {"usage", "asset"}}}}};
        auto alternative = primary; alternative["id"] = "image-alternative"; alternative.remove("default_for");
        auto disabled = alternative; disabled["id"] = "image-disabled"; disabled["configured"] = false;
        auto video = alternative; video["id"] = "video-route"; video["output"] = "video";
        const Array models{primary, alternative, disabled, video};
#if FBWX_DEVELOPER_BUILD
        writeBytes(routeRoot + "/private/canvas-tools.pack", Access::protect(json(Object{{"models", models}})));
#endif
        routes.setSetting("canvas-session", {{"identity_epoch", "route-epoch"}, {"account_id", "route-owner"}});
        routes.setSetting("desktop-media-catalog", {{"models", models}, {"identity_epoch", "route-epoch"}});
        Engine executor(routes.root(), routeRoot, skillRoot); executor.timer_.stop();
        auto actor = routes.enqueue(pid, "agent", {{"text", "按既有授权选择合适的已配置图像线路"}});
        auto define = [&](const Object &generation) {
            return executor.callTool(routes, pid, "define_asset", {{"asset_id", "TARGET"}, {"title", "全身母板"}, {"kind", "character"},
                {"description", "完整保留头部与身体的全身母板"}, {"generation", generation}}, actor);
        };
        test("正常资产工具显式选现有图像路线并进入实际计划及原币报价", [&] {
            define({});
            auto first = executor.callTool(routes, pid, "enqueue_generation", {{"target_id", "TARGET"}, {"purpose", "asset"}}, actor);
            auto original = routes.job(first["id"].toString());
            need(original["payload"].toObject()["plan"].toObject()["model_route"] == "image-primary", "默认图像用途路由改变");
            original["status"] = "cancelled"; routes.putJob(original);
            define({{"provider_model", "image-alternative"}});
            const auto next = executor.callTool(routes, pid, "enqueue_generation", {{"target_id", "TARGET"}, {"purpose", "asset"}}, actor);
            const auto plan = routes.job(next["id"].toString())["payload"].toObject()["plan"].toObject();
            need(next["id"] != first["id"] && plan["model_route"] == "image-alternative" &&
                plan["generation"].toObject()["provider_model"] == "image-alternative" && plan["creative_basis"] != original["payload"].toObject()["plan"].toObject()["creative_basis"],
                "显式模型没有进入新计划或仍去重为旧路线");
#if !FBWX_DEVELOPER_BUILD
            need(!plan.contains("pricing_version") && plan["preset"] == "square", "图像排产不应冻结缓存费用，仍需保留实际预设");
#endif
        });
        test("图像路线误配未配置非image与不支持画幅真实拒绝", [&] {
            const auto before = routes.get(pid);
            for (const auto &route : {"missing-route", "video-route", "image-disabled"}) rejected([&] { define({{"provider_model", route}}); });
            rejected([&] { define({{"provider_model", 5}}); });
            need(routes.get(pid) == before, "无效路线写入项目或静默回退默认模型");
            for (const auto &entry : routes.jobs(pid)) {
                auto job = entry.toObject(); if (job["kind"] == "generation") { job["status"] = "cancelled"; routes.putJob(job); }
            }
            define({{"aspect_ratio", "4:3"}});
            const auto count = routes.jobs(pid).size();
            rejected([&] { executor.callTool(routes, pid, "enqueue_generation", {{"target_id", "TARGET"}, {"purpose", "asset"}}, actor); });
            need(routes.jobs(pid).size() == count, "不支持的模型画幅仍生成任务");
        });
    }
    {
        Store routes(temporary.path() + "/image-routing-without-price");
        const auto pid = routes.create("图像费用与选模独立")["id"].toString();
        const auto routeRoot = temporary.path() + "/price-app";
        const Object priced{{"id", "image25-sunburst"}, {"name", "Image 2.5 Sunburst"}, {"output", "image"}, {"configured", true},
            {"protocol", "gateway-image"}, {"model", "fixture"}, {"max_references", 0}, {"formats", Array{"provider"}},
            {"price", Object{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')}}},
            {"presets", Array{Object{{"id", "square"}, {"size", "1K"}, {"aspect_ratio", "1:1"}, {"usage", "asset"}}}}};
        auto retired = priced;
        retired["id"] = "retired-image25-sunburst"; retired["protocol"] = "legacy-image";
        auto unpriced = priced;
        unpriced["id"] = "image26-flare"; unpriced["name"] = "Image 2.6 Flare"; unpriced.remove("price");
        unpriced["default_for"] = Array{"asset"};
        const Array models{unpriced, priced, retired};
        routes.setSetting("canvas-session", {{"identity_epoch", "price-epoch"}, {"account_id", "price-owner"}});
        routes.setSetting("desktop-media-catalog", {{"models", models}, {"identity_epoch", "price-epoch"}});
        Engine executor(routes.root(), routeRoot, skillRoot); executor.timer_.stop();
        auto actor = routes.enqueue(pid, "agent", {{"text", "按已授权生成资产"}});
        auto define = [&](const Object &generation) {
            return executor.callTool(routes, pid, "define_asset", {{"asset_id", "A"}, {"title", "全身母板"}, {"kind", "character"},
                {"description", "完整保留头部与身体的全身母板"}, {"generation", generation}}, actor);
        };
        test("目录费用缺失时保留设定的图像线路，停用线路仍不可选", [&] {
            define({});
            auto queued = executor.callTool(routes, pid, "enqueue_generation", {{"target_id", "A"}, {"purpose", "asset"}}, actor);
            auto plan = routes.job(queued["id"].toString())["payload"].toObject()["plan"].toObject();
            need(plan["model_route"] == "image26-flare" && !plan.contains("pricing_version"), "费用缓存影响了默认图像线路");
            auto job = routes.job(queued["id"].toString()); job["status"] = "cancelled"; routes.putJob(job);
            define({{"provider_model", "image26-flare"}});
            const auto next = executor.callTool(routes, pid, "enqueue_generation", {{"target_id", "A"}, {"purpose", "asset"}}, actor);
            plan = routes.job(next["id"].toString())["payload"].toObject()["plan"].toObject();
            need(plan["model_route"] == "image26-flare" && !plan.contains("pricing_version"), "图像明确选择被费用缓存覆盖");
            rejected([&] { define({{"provider_model", "retired-image25-sunburst"}}); });
        });
    }
    auto project = store.create("标准图像制作隔离项目");
    const auto pid = project["id"].toString();
    const Object imageModel{{"id", "public-image"}, {"name", "资产图像模型"}, {"output", "image"}, {"configured", true},
        {"price", Object{{"currency", "CNY"}, {"version", 1}, {"pricing_version", QString(64, 'a')}}},
        {"default_for", "asset"}, {"presets", Array{Object{{"id", "square-1k"}, {"aspect_ratio", "1:1"}},
            Object{{"id", "square-2k"}, {"aspect_ratio", "1:1"}, {"default_for", Array{"asset"}}}}}};
    store.setSetting("canvas-session", {{"identity_epoch", "image-fixture"}, {"account_id", "image-owner"}});
    store.setSetting("desktop-media-catalog", {{"models", Array{imageModel}}, {"at", nowSeconds()}, {"identity_epoch", "image-fixture"}});
    project = store.save(pid, project["revision"].toInt(), {{"assets", Array{Object{{"id", "character"}, {"title", "人物母版"},
        {"kind", "character"}, {"description", "人物全身正面"}, {"versions", Array{}}, {"adopted", ""}}}}}, "独立资产准备");
    Engine engine(store.root(), appRoot, skillRoot);
    engine.timer_.stop();
    test("独立资产按真实用途默认图像模型本地排产且输入修改先于网络提交被拦截", [&] {
        auto queued = engine.enqueueProtectedGeneration(store, pid, "character", "asset");
        const auto plan = queued["payload"].toObject()["plan"].toObject();
        need(plan["model_route"] == "public-image" && plan["preset"] == "square-2k" && ModelSelection::state(project)["status"] == "unselected", "独立图像用途错误依赖视频选模");
        auto assets = project["assets"].toArray(); auto asset = assets.first().toObject(); asset["description"] = "人物侧面"; assets[0] = asset;
        project = store.save(pid, project["revision"].toInt(), {{"assets", assets}}, "排队后修改资产");
        int requests = 0;
        engine.protectedMediaTransport_ = [&](const QByteArray &, const QString &, const QByteArray &, const ProtectedDirector::Headers &) { ++requests; return answer({}); };
        rejected([&] { engine.generateProtected(store, queued, {}, {}); });
        need(requests == 0, "过期资产输入仍触发服务请求");
        queued["status"] = "cancelled"; store.putJob(queued);
    });
    test("受保护高分辨图像保留941乘1672原件及实际尺寸并沿原任务恢复", [&] {
        QImage pixels(941, 1672, QImage::Format_RGB32); pixels.fill(QColor("#53765d")); pixels.setPixelColor(23, 17, QColor("#da9f63"));
        QByteArray png; QBuffer buffer(&png); buffer.open(QIODevice::WriteOnly); need(pixels.save(&buffer, "PNG"), "本地隔离图像保存失败");
        auto queued = engine.enqueueProtectedGeneration(store, pid, "character", "asset");
        legacyTransport(queued);
        const auto requestId = queued["payload"].toObject()["protected_media"].toObject()["request_id"].toString();
        int submissions = 0, downloads = 0;
        auto receipt = [&] {
            return Object{{"request_id", requestId}, {"status", "completed"}, {"job_id", QString(32, 'd')},
                {"billing", Object{{"schema", "desktop-api-cost/1"}, {"scope", "task"}, {"ledger_ref", requestId}, {"currency", "CNY"},
                    {"credential_owner", "publisher"}, {"usage_cost_micros", 150000}, {"actual_charge_micros", QJsonValue()}, {"settlement", "pending_reconciliation"}}},
                {"result", Object{{"media_id", QString(32, 'c')}, {"size", png.size()}, {"mime", "image/png"}, {"kind", "image"},
                    {"etag", "\"immutable-result\""}, {"sha256", hash(png)}, {"download_path", "/api/desktop/media/" + requestId + "/result"}}}};
        };
        engine.protectedMediaTransport_ = [&](const QByteArray &, const QString &path, const QByteArray &body, const ProtectedDirector::Headers &headers) {
            const auto input = QJsonDocument::fromJson(body).object();
            if (path.endsWith("/quote")) return answer({{"request_id", requestId}, {"quote_hash", "signed-fixture"},
                {"quote", Object{{"currency", "CNY"}, {"estimated_amount_micros", 150000}, {"version", 1}, {"pricing_version", QString(64, 'a')}, {"credential_owner", "publisher"}}}});
            if (path.endsWith("/submit")) { ++submissions; need(input["currency"] == "CNY" && input["max_amount_micros"] == 150000 && !input.contains("max_credits"), "未采用真实原币报价"); return answer(receipt(), 202); }
            if (path.endsWith("/result")) {
                ++downloads; need(headers.value("If-Match") == "\"immutable-result\"", "结果未绑定原版本");
                ProtectedDirector::Response result; result.status = 206; result.body = png; result.contentType = "image/png";
                result.contentRange = "bytes 0-" + QByteArray::number(png.size() - 1) + "/" + QByteArray::number(png.size());
                result.headers = {{"etag", "\"immutable-result\""}, {"content-length", QByteArray::number(png.size())}}; return result;
            }
            return answer(receipt());
        };
        const auto output = engine.generateProtected(store, queued, {}, {});
        const auto medium = output["media"].toArray().first().toObject();
        need(medium["sha256"] == hash(png) && medium["width"] == 941 && medium["height"] == 1672 &&
            medium["server_media_id"] == QString(32, 'c') &&
            medium["server_source_sha256"] == hash(png) && QImage(store.mediaPath(medium["id"].toString(), pid)).pixelColor(23, 17) == QColor("#da9f63"), "实际原始像素或远端来源未归档");
        engine.generateProtected(store, queued, {}, {});
        const auto asset = store.get(pid)["assets"].toArray().first().toObject();
        need(submissions == 1 && downloads == 1 && asset["versions"].toArray().size() == 1 && store.media(pid).size() == 1 &&
            asset["adopted"].toString().isEmpty() && queued["billing"].toObject()["actual_charge_micros"].isNull(), "恢复重复生成、重复归档或伪造采用/实扣");
    });
    test("同一请求多图全部成为独立备选且恢复不重复归档或计费", [&] {
        for (const auto &value : store.jobs(pid)) { auto previous = value.toObject(); previous["status"] = "succeeded"; store.putJob(previous); }
        auto project = store.get(pid); auto assets = project["assets"].toArray();
        assets.append(Object{{"id", "multiple"}, {"title", "多图人物"}, {"kind", "character"}, {"description", "人物参考"}, {"versions", Array{}}, {"adopted", ""}});
        project = store.save(pid, project["revision"].toInt(), {{"assets", assets}}, "准备多候选目标");
        QVector<QByteArray> pixels;
        for (const auto &color : {QColor("#9c3626"), QColor("#26569c"), QColor("#9c3626")}) {
            QImage image(64, 64, QImage::Format_RGB32); image.fill(color);
            QByteArray bytes; QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly); need(image.save(&buffer, "PNG"), "多图像素夹具创建失败"); pixels.append(bytes);
        }
        auto queued = engine.enqueueProtectedGeneration(store, pid, "multiple", "asset");
        legacyTransport(queued);
        auto requestId = queued["payload"].toObject()["protected_media"].toObject()["request_id"].toString();
        int submissions = 0, downloads = 0;
        auto descriptor = [&](int index) {
            return Object{{"media_id", QString(32, QChar('a' + index))}, {"size", pixels[index].size()}, {"mime", "image/png"}, {"kind", "image"},
                {"etag", QString("\"candidate-%1\"").arg(index)}, {"sha256", hash(pixels[index])},
                {"download_path", "/api/desktop/media/" + requestId + "/result" + (index == 0 ? QString() : "/" + QString::number(index))}};
        };
        auto receipt = [&] {
            return Object{{"request_id", requestId}, {"status", "completed"}, {"job_id", QString(32, 'd')},
                {"billing", Object{{"schema", "desktop-api-cost/1"}, {"scope", "task"}, {"ledger_ref", requestId}, {"currency", "CNY"},
                    {"usage_cost_micros", 50000}, {"actual_charge_micros", QJsonValue()}, {"settlement", "pending_reconciliation"}}},
                {"result", descriptor(0)}, {"additional_results", Array{descriptor(1), descriptor(2)}}};
        };
        engine.protectedMediaTransport_ = [&](const QByteArray &, const QString &path, const QByteArray &body, const ProtectedDirector::Headers &) {
            if (path.endsWith("/quote")) return answer({{"request_id", requestId}, {"quote_hash", "multiple-signed-fixture"},
                {"quote", Object{{"currency", "CNY"}, {"estimated_amount_micros", 50000}, {"version", 1}, {"pricing_version", QString(64, 'a')}, {"credential_owner", "publisher"}}}});
            if (path.endsWith("/submit")) { ++submissions; need(QJsonDocument::fromJson(body).object()["max_amount_micros"] == 50000, "多图重复报价或费用错误"); return answer(receipt(), 202); }
            if (path.contains("/result")) {
                ++downloads; int index = path.endsWith("/1") ? 1 : path.endsWith("/2") ? 2 : 0;
                ProtectedDirector::Response result; result.status = 206; result.body = pixels[index]; result.contentType = "image/png";
                result.contentRange = "bytes 0-" + QByteArray::number(result.body.size() - 1) + "/" + QByteArray::number(result.body.size());
                result.headers = {{"etag", descriptor(index)["etag"].toString().toUtf8()}, {"content-length", QByteArray::number(result.body.size())}};
                return result;
            }
            return answer(receipt());
        };
        const auto result = engine.generateProtected(store, queued, {}, {});
        const auto files = result["media"].toArray();
        need(files.size() == 3 && files[0].toObject()["sha256"] == files[2].toObject()["sha256"] &&
            files[0].toObject()["id"] != files[2].toObject()["id"] && files[0].toObject()["server_media_id"] != files[2].toObject()["server_media_id"], "同像素多候选来源被合并或候选丢失");
        engine.generateProtected(store, queued, {}, {});
        for (const auto &value : store.get(pid)["assets"].toArray()) if (value.toObject()["id"] == "multiple")
            need(value.toObject()["versions"].toArray().size() == 3 && value.toObject()["adopted"].toString().isEmpty(), "恢复重复候选或自动盲选采用");
        need(submissions == 1 && downloads == 3 && queued["billing"].toObject()["usage_cost_micros"] == 50000,
             "多图候选重复提交、重复下载或重复记费");
        auto shotProject = store.create("多图分镜明确审选"); const auto shotId = shotProject["id"].toString();
        shotProject = ModelSelection::choose(store, shotId, shotProject["revision"].toInt(), "sd2.5", {}, {{"actor", "user_interface"}});
        shotProject = store.save(shotId, shotProject["revision"].toInt(), {{"shots", Array{Object{{"id", "S1"}, {"title", "两人交接"}, {"duration", 4},
            {"intent", "看清交接"}, {"action", "共握后松手"}, {"camera", "固定"}, {"asset_ids", Array{}}}}}}, "分镜测试设计");
        auto shotJob = store.enqueue(shotId, "generation", {});
        Array copies;
        for (const auto &file : files) copies.append(store.ingest(shotId, store.mediaPath(file.toObject()["id"].toString(), pid), {{"kind", "image"}, {"mime", "image/png"}, {"width", 64}, {"height", 64}}));
        engine.attachGenerationResults(store, shotJob, {{"purpose", "storyboard"}, {"target_id", "S1"}, {"storyboard_review_basis", Store::storyboardBasis(shotProject, shotProject["shots"].toArray().first().toObject())}}, copies, false);
        need(store.get(shotId)["shots"].toArray().first().toObject()["storyboard"].toString().isEmpty() && shotJob["storyboard_review_jobs"].toArray().size() == 3,
             "多图分镜未经逐候选审查就自动选择或漏审");
        auto document = CanvasCore::add(CanvasCore::fresh("多图恢复布局"), "image", QPointF(100, 50), {{"name", "多图请求"}});
        const auto nodeId = document["nodes"].toArray().first().toObject()["id"].toString();
        store.saveCanvas(shotId, 0, {{"document", document}});
        auto canvasJob = store.enqueue(shotId, "generation", {});
        const Object canvasPlan{{"canvas", true}, {"purpose", "canvas"}, {"target_id", nodeId}};
        engine.attachGenerationResults(store, canvasJob, canvasPlan, Array{copies.first()});
        engine.attachGenerationResults(store, canvasJob, canvasPlan, copies);
        QSet<double> positions;
        int candidateCount = 0;
        for (const auto &value : store.canvas(shotId)["document"].toObject()["nodes"].toArray()) {
            const auto node = value.toObject();
            if (node["data"].toObject()["director_job"] == canvasJob["id"]) { ++candidateCount; positions.insert(node["y"].toDouble()); }
        }
        need(candidateCount == 3 && positions.size() == 3, "部分候选恢复后画布重叠或重复添加");
        queued["status"] = "succeeded"; store.putJob(queued);
        project = store.get(pid); assets = project["assets"].toArray();
        assets.append(Object{{"id", "partial"}, {"title", "局部回收"}, {"kind", "character"}, {"description", "人物参考"}, {"versions", Array{}}, {"adopted", ""}});
        project = store.save(pid, project["revision"].toInt(), {{"assets", assets}}, "准备部分回收目标");
        auto partial = engine.enqueueProtectedGeneration(store, pid, "partial", "asset");
        legacyTransport(partial);
        requestId = partial["payload"].toObject()["protected_media"].toObject()["request_id"].toString();
        pixels[1] = "invalid image pixels";
        rejected([&] { engine.generateProtected(store, partial, {}, {}); });
        need(partial["partial_result"].toObject()["media"].toArray().size() == 1 && partial["retrieved_media"].toObject().size() == 1,
             "附图损坏时完整主图未保留到本机候选");
        for (const auto &value : store.get(pid)["assets"].toArray()) if (value.toObject()["id"] == "partial")
            need(value.toObject()["versions"].toArray().size() == 1 && value.toObject()["adopted"].toString().isEmpty(), "部分失败被自动全量采用");
    });
    test("旧方形包装从同任务原图本地修复追加候选且保留原采用和审查", [&] {
        QTemporaryDir directory; Store archive(directory.path());
        Engine repairEngine(archive.root(), appRoot, skillRoot); repairEngine.timer_.stop();
        repairEngine.protectedMediaTransport_ = [&](const QByteArray &, const QString &, const QByteArray &, const ProtectedDirector::Headers &) -> ProtectedDirector::Response {
            throw Failure("本地包装修复不应请求服务");
        };
        auto p = archive.create("零重生成画幅修复"); const auto projectId = p["id"].toString();
        QImage pixels(90, 120, QImage::Format_RGB32); pixels.fill(Qt::red);
        const auto originalFile = directory.path() + "/original.png"; need(pixels.save(originalFile), "原图夹具写入失败");
        const auto original = archive.ingest(projectId, originalFile, {{"kind", "image"}, {"mime", "image/png"}, {"width", 90}, {"height", 120},
            {"server_media_id", "remote-original"}, {"server_owner_scope", "repair-owner"}, {"server_source_sha256", hash(readBytes(originalFile))}});
        Object oldFrame;
        const auto oldBytes = ImageProduction::frame(readBytes(originalFile), {{"letterbox", true}}, oldFrame);
        const auto oldFile = directory.path() + "/old-frame.png"; writeBytes(oldFile, oldBytes);
        oldFrame["kind"] = "image"; oldFrame["mime"] = "image/png"; oldFrame["width"] = 90; oldFrame["height"] = 90; oldFrame["source_media_id"] = original["id"];
        const auto previous = archive.ingest(projectId, oldFile, oldFrame);
        const Object generation{{"aspect_ratio", "9:16"}, {"content_ratio", "3:4"}, {"letterbox", true}};
        Object item{{"id", "prop"}, {"kind", "prop"}, {"title", "原道具"}, {"description", "完整红色道具"}, {"generation", generation},
            {"adopted", "old"}, {"versions", Array{Object{{"id", "old"}, {"media_id", previous["id"]}}}}};
        Array reviews{Object{{"id", "old-review"}, {"kind", "asset"}, {"target", "prop"}, {"media_id", previous["id"]}, {"status", "failed"}, {"evidence", "旧包装失败"}}};
        p = archive.save(projectId, p["revision"].toInt(), {{"assets", Array{item}}, {"reviews", reviews}}, "旧包装入档");
        reviews = p["reviews"].toArray();
        auto plan = repairEngine.prepareGeneration(archive, projectId, "prop", "asset"); plan["media_type"] = "image";
        need(plan["prompt"].toString().contains("9:16") && plan["prompt"].toString().contains("3:4 纵向") &&
            !plan["prompt"].toString().contains("方形交付"), "生成说明未反映实际内容与外框");
        auto job = archive.enqueue(projectId, "generation", {{"plan", plan}});
        job["status"] = "succeeded"; job["protected_media_account_id"] = "repair-owner";
        job["retrieved_media"] = Object{{"remote-original", Object{{"media_id", previous["id"]}, {"source_sha256", original["sha256"]}}}};
        job["protected_media_candidate_items"] = Array{Object{{"media_id", "remote-original"}, {"candidate_index", 0}, {"sha256", original["sha256"]}, {"kind", "image"}}};
        archive.putJob(job);
        const auto before = digest(archive.get(projectId));
        const auto dry = repairEngine.repairAssetFraming(archive, projectId);
        need(dry.size() == 1 && digest(archive.get(projectId)) == before && archive.media(projectId).size() == 2, "本地适配预览修改项目");
        const auto result = repairEngine.repairAssetFraming(archive, projectId, true);
        p = archive.get(projectId); item = p["assets"].toArray().first().toObject();
        need(result.size() == 1 && item["versions"].toArray().size() == 2 && item["adopted"] == "old" && p["reviews"].toArray() == reviews &&
            repairEngine.repairAssetFraming(archive, projectId, true).isEmpty() && archive.jobs(projectId).size() == 1, "本地修复替换了原采用审查或重复任务");
        const auto revised = archive.medium(item["versions"].toArray().last().toObject()["media_id"].toString(), projectId);
        need(revised["width"].toInt() * 16 == revised["height"].toInt() * 9 && revised["content_width"] == 90 && revised["content_height"] == 120 &&
            revised["source_media_id"] == original["id"], "修复候选缺原始内容或来源");
    });
    Array actionsWaitCases;
#if FBWX_DEVELOPER_BUILD
    for (const auto &variant : {"complete", "default_no_wait", "timeout_original", "unknown_original"})
    test("开发者原生操作媒体等待隔离 · " + QString(variant), [&] {
        const QString mode = variant;
        QTemporaryDir directory; Store archive(directory.path());
        auto p = archive.create("零Main媒体等待"); const auto projectId = p["id"].toString();
        p = archive.save(projectId, p["revision"].toInt(), {{"assets", Array{Object{{"id", "local"}, {"title", "本地人物"}, {"kind", "character"},
            {"description", "合成彩色图形"}, {"versions", Array{}}, {"adopted", ""}}}}}, "隔离准备");
        Engine executor(archive.root(), appRoot, skillRoot); executor.timer_.stop();
        QImage pixels(32, 48, QImage::Format_RGB32); pixels.fill(Qt::darkCyan);
        QByteArray bytes; QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly); need(pixels.save(&buffer, "PNG"), "等待夹具像素创建失败");
        auto target = archive.enqueue(projectId, "generation", {{"plan", Object{{"purpose", "asset"}, {"media_type", "image"}, {"target_id", "local"}}},
            {"canvas_provider", Object{{"credential", "synthetic-no-network"}, {"auth", "bearer"}, {"protocol", "gateway-image"}}}});
        target["submitted"] = true; target["external_id"] = "synthetic-original-provider-id";
        target["status"] = mode == "timeout_original" ? "running" : "unknown";
        target["provider_result"] = Object{{"base64", QString::fromLatin1((mode == "unknown_original" ? QByteArray("invalid-image") : bytes).toBase64())}};
        if (mode == "timeout_original") {
            auto payload = target["payload"].toObject(), plan = payload["plan"].toObject();
            plan["canvas"] = true; plan["media_type"] = "video"; payload["plan"] = plan; target["payload"] = payload;
        }
        archive.putJob(target);
        const auto originalRequest = json(target["payload"]), providerResult = json(target["provider_result"]);
        const auto unrelated = archive.enqueue(projectId, "agent", {{"text", "此旧任务禁止执行模型"}});
        const auto unrelatedBefore = json(unrelated);
        Object request{{"schema", "fbwx-director-actions/1"}, {"project_id", projectId}, {"expected_revision", p["revision"]},
            {"text", "仅执行已受理媒体的本地恢复，不运行Main"}, {"wait_media", mode != "default_no_wait"}, {"timeout_seconds", mode == "timeout_original" ? 1 : 20},
            {"actions", Array{Object{{"tool", "resume_generation_job"}, {"args", Object{{"job_id", target["id"]}}}}}}};
        if (mode == "timeout_original") request["actions"] = Array{Object{{"tool", "enqueue_canvas_batch"}, {"args", Object{{"node_ids", Array{"local"}}}}}};
        const auto output = executor.executeDirectorActions(request);
        const auto saved = archive.job(target["id"].toString());
        need(json(archive.job(unrelated["id"].toString())) == unrelatedBefore && json(saved["payload"]) == originalRequest &&
            json(saved["provider_result"]) == providerResult, "等待触发了无关Main、改写原媒体请求或更换已返回结果");
        if (mode == "complete") {
            need(output["status"] == "succeeded" && output["media_wait"].toObject()["completed_count"] == 1 &&
                saved["status"] == "succeeded" && saved["result"].toObject()["media"].toArray().size() == 1, "原生事件循环未完成真实本机归档");
            const auto before = json(saved);
            request["expected_revision"] = archive.get(projectId)["revision"];
            const auto repeated = executor.executeDirectorActions(request);
            need(repeated["media_wait"].toObject()["completed_count"] == 1 && json(archive.job(target["id"].toString())) == before, "已完成原任务被再次执行或提交");
        } else if (mode == "default_no_wait")
            need(output["status"] == "succeeded" && !output.contains("media_wait") && saved["status"] == "queued", "旧CLI默认行为被改为运行媒体");
        else if (mode == "timeout_original")
            need(output["status"] == "timeout" && saved["status"] == "running" && saved["external_id"] == target["external_id"] &&
                output["media_wait"].toObject()["submitted_count"] == 1, "等待超时重提或修改了外部仍运行的原任务");
        else need(output["status"] == "needs_attention" && saved["status"] == "unknown" && saved["external_id"] == target["external_id"], "原受理结果异常被伪报成功或丢失原服务号");
        actionsWaitCases.append(Object{{"mode", mode}, {"status", output["status"]}, {"media_wait", output["media_wait"]}, {"unrelated_job_unchanged", true}});
    });
#endif
    writeBytes(appRoot + "/acceptance/actions-media-wait-tests.json", json(Object{{"schema", "actions-media-wait-tests/1"}, {"cases", actionsWaitCases}}, true));
    test("已受理媒体短时断线后只查原单，明确失败退出等待且旧记录可恢复", [&] {
        QTemporaryDir directory; Store archive(directory.path() + "/production");
        archive.setSetting("canvas-session", {{"identity_epoch", "failure-epoch"}, {"account_id", "failure-owner"}});
        archive.setSetting("desktop-media-catalog", {{"models", Array{imageModel}}, {"at", nowSeconds()}, {"identity_epoch", "failure-epoch"}});
        auto p = archive.create("终态故障注入"); const auto projectId = p["id"].toString();
        p = archive.save(projectId, p["revision"].toInt(), {{"assets", Array{Object{{"id", "local"}, {"title", "测试资产"},
            {"kind", "character"}, {"description", "项目独立素材"}, {"versions", Array{}}, {"adopted", ""}}}}}, "终态隔离资产");
        Engine executor(archive.root(), appRoot, skillRoot); executor.timer_.stop();
        const auto target = executor.enqueueProtectedGeneration(archive, projectId, "local", "asset");
        const auto id = target["id"].toString();
        const auto requestId = target["payload"].toObject()["protected_media"].toObject()["request_id"].toString();
        const auto orderPath = "/api/desktop/media/v2/" + requestId;
        int submitted = 0, checked = 0;
        bool missingReceipt = false;
        executor.protectedMediaTransport_ = [&](const QByteArray &method, const QString &path, const QByteArray &, const ProtectedDirector::Headers &) {
            if (path.endsWith("/quote")) return answer({{"request_id", requestId}, {"quote_hash", "fixture"},
                {"quote", Object{{"currency", "CNY"}, {"estimated_amount_micros", 50000}, {"version", 1}, {"pricing_version", QString(64, 'a')}}}});
            if (path.endsWith("/submit")) { ++submitted; return answer({{"request_id", requestId}, {"status", "running"}}, 202); }
            need(method == "GET" && path == orderPath, "临时读回故障后改变原订单或重复提交");
            if (++checked == 1) return answer({{"error", "合成读回故障"}}, 503);
            if (missingReceipt) return answer({{"error", "合成已受理回执暂时找不到"}}, 404);
            return answer({{"request_id", requestId}, {"status", "error"},
                {"billing", Object{{"state", "reserved"}, {"reserved_amount_micros", 50000}}}});
        };
        executor.execute(id, std::make_shared<std::atomic_bool>(false));
        auto failed = archive.job(id);
        need(submitted == 1 && checked == 2 && failed["status"] == "failed" && failed["external_id"] == requestId && failed["submitted"] == true &&
            failed["error"].toString().contains("预留费用仍在核对"), "明确终态被当成结果待核对，或错误报告费用已释放");
        const auto original = failed;
        failed["status"] = "unknown";
        archive.putJob(failed);
        archive.recoverJobs();
        need(archive.job(id)["status"] == "failed", "旧记录已收到终态但重开后仍阻塞");
        failed = original;
        failed["status"] = "running";
        failed["protected_media_receipt"] = Object{{"status", "running"}, {"request_id", requestId}};
        archive.putJob(failed);
        archive.setSetting("canvas-session", {{"identity_epoch", "failure-reopen-epoch"}, {"account_id", "failure-owner"}});
        archive.recoverJobs();
        need(archive.job(id)["status"] == "queued" && archive.job(id)["external_id"] == requestId &&
            archive.job(id)["protected_media_identity_epoch"] == "failure-reopen-epoch", "原账号重开未自动接回原媒体任务");
        missingReceipt = true;
        executor.execute(id, std::make_shared<std::atomic_bool>(false));
        need(submitted == 1 && checked == 5 && archive.job(id)["status"] == "unknown", "已受理的原单暂时查不到时应保留原号且不重新提交");
        missingReceipt = false;
        executor.execute(id, std::make_shared<std::atomic_bool>(false));
        need(submitted == 1 && checked == 6 && archive.job(id)["status"] == "failed", "原始回执恢复后未收尾或增加了一笔订单");
    });
    Array transportCases;
    for (const auto &variant : {"complete", "ack_unknown", "local_missing_expired", "partial_invalid"
#if !FBWX_DEVELOPER_BUILD
         , "quote_outage"
#endif
    })
    test("本地媒体v2正常制作归档与清理确认 · " + QString(variant), [&] {
        const QString mode = variant;
        QTemporaryDir directory; Store archive(directory.path() + "/production");
        archive.setSetting("canvas-session", {{"identity_epoch", "v2-generation-identity"}, {"account_id", "v2-generation-owner"}});
        archive.setSetting("desktop-media-catalog", {{"models", Array{imageModel}}, {"at", nowSeconds()}, {"identity_epoch", "v2-generation-identity"}});
        auto p = archive.create("本机主数据v2隔离"); const auto projectId = p["id"].toString();
        p = archive.save(projectId, p["revision"].toInt(), {{"assets", Array{Object{{"id", "local"}, {"title", "测试人物"},
            {"kind", "character"}, {"description", "蓝色与红色的候选"}, {"versions", Array{}}, {"adopted", ""}}}}}, "隔离资产");
        Engine executor(archive.root(), appRoot, skillRoot); executor.timer_.stop();
        auto job = executor.enqueueProtectedGeneration(archive, projectId, "local", "asset");
        need(job["payload"].toObject()["protected_media"].toObject()["transport_version"] == 2, "新原生生成仍采用旧云画布协议");
        const auto requestId = job["payload"].toObject()["protected_media"].toObject()["request_id"].toString();
        QVector<QByteArray> bytes;
        for (const auto &color : {Qt::blue, Qt::red}) {
            QImage pixels(80, 120, QImage::Format_RGB32); pixels.fill(color);
            QByteArray png; QBuffer buffer(&png); buffer.open(QIODevice::WriteOnly);
            need(pixels.save(&buffer, "PNG"), "v2归档夹具创建失败"); bytes.append(png);
        }
        if (mode == "partial_invalid") bytes[1] = "not an image";
        auto descriptor = [&](int index) {
            const auto id = QString(32, QChar('a' + index));
            return Object{{"media_id", id}, {"result_id", id}, {"sha256", hash(bytes[index])}, {"size", bytes[index].size()},
                {"mime", "image/png"}, {"kind", "image"}, {"etag", QString("\"immutable-%1\"").arg(index)},
                {"download_path", "/api/desktop/media/v2/" + requestId + "/result" + (index ? "/1" : "")}};
        };
        Array manifest;
        for (int index = 0; index < bytes.size(); ++index) {
            const auto item = descriptor(index); Object selected;
            for (const auto key : {"result_id", "sha256", "size", "mime", "kind", "etag"}) selected[key] = item[key];
            manifest.append(selected);
        }
        const auto manifestSha = digest(manifest);
        const Object receipt{{"request_id", requestId}, {"status", "completed"}, {"job_id", QString(32, 'd')},
            {"manifest_sha256", manifestSha}, {"result", descriptor(0)}, {"additional_results", Array{descriptor(1)}},
            {"billing", Object{{"schema", "desktop-api-cost/1"}, {"scope", "task"}, {"ledger_ref", requestId},
                {"currency", "CNY"}, {"usage_cost_micros", 50000}, {"actual_charge_micros", QJsonValue()}, {"settlement", "pending_reconciliation"}}}};
        int submits = 0, downloads = 0, acknowledgements = 0, quotes = 0;
        bool expired = false, unknownAck = mode == "ack_unknown";
        executor.protectedMediaTransport_ = [&](const QByteArray &method, const QString &path, const QByteArray &body, const ProtectedDirector::Headers &) {
            need(path.startsWith("/api/desktop/media/v2/"), "新生成触发网站媒体或旧画布端点");
            const auto input = QJsonDocument::fromJson(body).object();
            need(!input.contains("canvas_id") && !input.contains("nodes") && !input.contains("edges"), "客户端上传本地画布主数据");
            if (path.endsWith("/quote")) {
                ++quotes;
                need(input["request_id"] == requestId, "恢复前后媒体请求编号被换掉");
                if (mode == "quote_outage" && quotes == 1) return answer({{"error", "模拟发单前断线"}}, 503);
                return answer({{"request_id", requestId}, {"quote_hash", "local-only-signed"},
                    {"quote", Object{{"currency", "CNY"}, {"estimated_amount_micros", 50000}, {"version", 1}, {"pricing_version", QString(64, 'a')}}}});
            }
            if (path.endsWith("/submit")) { ++submits; return answer(receipt, 202); }
            if (path.endsWith("/ack")) {
                ++acknowledgements;
                const auto saved = archive.job(job["id"].toString());
                need(saved["protected_media_local_delivery"].toObject()["full_decode_verified"] == true &&
                    saved["result"].toObject()["media"].toArray().size() == 2 &&
                    archive.get(projectId)["assets"].toArray().first().toObject()["versions"].toArray().size() == 2 &&
                    input["manifest_sha256"] == manifestSha && input["items"].toArray().size() == 2, "本机像素归档或候选挂接持久之前发出ACK");
                if (unknownAck) throw ServiceFailure("本地测试ACK回执未知", 0, true);
                Array acknowledged;
                for (const auto &item : input["items"].toArray()) acknowledged.append(Object{{"result_id", item.toObject()["result_id"]}, {"acknowledged", true}});
                return answer({{"request_id", requestId}, {"manifest_sha256", manifestSha}, {"acknowledged", acknowledged}});
            }
            if (path.contains("/result")) {
                ++downloads;
                if (expired) return answer({{"code", "DESKTOP_TRANSFER_EXPIRED"}, {"error", "临时结果已过期，禁止重生成"}, {"regenerate", false}}, 410);
                const int index = path.endsWith("/1") ? 1 : 0;
                ProtectedDirector::Response response; response.status = 206; response.body = bytes[index]; response.contentType = "image/png";
                response.contentRange = "bytes 0-" + QByteArray::number(bytes[index].size() - 1) + "/" + QByteArray::number(bytes[index].size());
                response.headers = {{"etag", descriptor(index)["etag"].toString().toUtf8()}, {"content-length", QByteArray::number(bytes[index].size())}};
                return response;
            }
            need(method == "GET", "v2出现非约定网络操作"); return answer(receipt);
        };
        if (mode == "partial_invalid") {
            rejected([&] { executor.generateProtected(archive, job, {}, {}); });
            need(acknowledgements == 0 && job["partial_result"].toObject()["media"].toArray().size() == 1 &&
                !job.contains("protected_media_local_delivery"), "候选不完整仍确认清理或未保留已完成原件");
        } else {
            Object result;
            if (mode == "quote_outage") {
                const auto id = job["id"].toString();
                auto cancel = std::make_shared<std::atomic_bool>(false);
                executor.execute(id, cancel);
                job = archive.job(id);
                need(job["status"] == "queued" && job["media_retry_at"].toDouble() > nowSeconds() &&
                     !job["submitted"].toBool() && submits == 0, "真实断线后提前标记失败或提交了订单");
                job["media_retry_at"] = nowSeconds() - 1;
                archive.putJob(job);
                executor.schedule();
                QElapsedTimer deadline;
                deadline.start();
                while (deadline.elapsed() < 10000 && archive.job(id)["status"] == "running") {
                    QCoreApplication::processEvents();
                    QThread::msleep(20);
                }
                job = archive.job(id);
                need(job["status"] == "succeeded" && quotes == 2, "同一排队任务恢复后未完成归档");
                result = job["result"].toObject();
            } else result = executor.generateProtected(archive, job, {}, {});
            need(result["media"].toArray().size() == 2 && job["protected_media_ack_pending"].toBool() == unknownAck &&
                archive.get(projectId)["assets"].toArray().first().toObject()["adopted"].toString().isEmpty(), "v2未完整归档、ACK未知影响成功或盲自动采用");
            for (const auto &value : result["media"].toArray()) need(value.toObject()["server_transport_version"] == 2, "本机媒体缺少临时协议来源");
            unknownAck = false; expired = true;
            if (mode == "local_missing_expired") {
                const auto medium = result["media"].toArray().first().toObject();
                need(QFile::remove(archive.mediaPath(medium["id"].toString(), projectId)), "隔离缺失文件夹具未创建");
                for (const auto &item : job["protected_media_candidate_items"].toArray()) QFile::remove(item.toObject()["file"].toString());
                rejected([&] { executor.generateProtected(archive, job, {}, {}); });
                need(job["protected_media_local_delivery_warning"].toString().contains("禁止重新生成"), "本机缺失与服务过期没有真实提示");
            } else {
                const auto repeated = executor.generateProtected(archive, job, {}, {});
                need(repeated == result && downloads == 2 && job["protected_media_ack_pending"] == false, "缓存过期后有效本机归档仍依赖服务下载或无法补ACK");
            }
        }
        need(submits == 1 && job["billing"].toObject()["usage_cost_micros"] == 50000 &&
            job["billing"].toObject()["actual_charge_micros"].isNull(), "恢复重复生成、错误累计费用或将未知实扣当零");
        transportCases.append(Object{{"mode", mode}, {"submissions", submits}, {"downloads", downloads}, {"acknowledgements", acknowledgements},
            {"ack_pending", job.value("protected_media_ack_pending")}, {"local_delivery", job.contains("protected_media_local_delivery")}});
    });
    writeBytes(appRoot + "/acceptance/media-v2-delivery-cases.json", json(Object{{"schema", "media-v2-delivery-cases/1"}, {"cases", transportCases}}, true));
    return checks;
}
