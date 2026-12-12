#include "unified-agent.h"
#include "access.h"
#include "direction-review.h"
#include "harness-sdk.h"
#include "model-selection.h"
#include "support-report.h"

namespace {
QByteArray modelStep(int step, const QString &tool, const Object &args, const QString &text = {}) {
    const QString call = "toolu_project_" + QString::number(step);
    const bool usingTool = !tool.isEmpty();
    const Object block = usingTool ? Object{{"type","tool_use"},{"name",tool},{"id",call},{"input",Object{}}}
                                   : Object{{"type","text"},{"text",""}};
    const Object delta = usingTool ? Object{{"type","input_json_delta"},{"partial_json",QString::fromUtf8(json(args))}}
                                   : Object{{"type","text_delta"},{"text",text}};
    const Object message{{"id","msg_project_"+QString::number(step)},{"type","message"},{"role","assistant"},
        {"model","claude-sonnet-5-5"},{"content",Array{}},{"stop_reason",QJsonValue::Null},
        {"usage",Object{{"input_tokens",8},{"output_tokens",0}}}};
    const Array frames{Object{{"type","message_start"},{"message",message}},
        Object{{"type","content_block_start"},{"index",0},{"content_block",block}},
        Object{{"type","content_block_delta"},{"index",0},{"delta",delta}},
        Object{{"type","content_block_stop"},{"index",0}},
        Object{{"type","message_delta"},{"delta",Object{{"stop_reason",usingTool?"tool_use":"end_turn"},{"stop_sequence",QJsonValue::Null}}},
            {"usage",Object{{"output_tokens",8}}}}, Object{{"type","message_stop"}}};
    QByteArray result;
    for (const auto &frame : frames)
        result += "event: "+frame.toObject()["type"].toString().toUtf8()+"\ndata: "+json(frame)+"\n\n";
    return result;
}
}

int UnifiedAgent::testProject(const QString &appRoot, const QString &report) {
    Array checks;
    int calls = 0;
    auto save = [&](bool passed, const QString &error = {}) {
        writeBytes(report,json(Object{{"passed",passed},{"error",error},{"checks",checks},{"fixture_requests",calls},
            {"network_audit",Access::testNetworkAudit()},{"version",QCoreApplication::applicationVersion()}},true));
    };
    auto verify = [&](const QString &name, bool ok) {
        checks.append(Object{{"name",name},{"passed",ok}});
        if (!ok) throw Failure(name);
    };
    try {
        QTemporaryDir folder;
        if (!folder.isValid()) throw Failure("No isolated test directory");
        Store store(folder.filePath("production"));
        const auto pid=store.create("同一项目交付")["id"].toString();
        const Object identity{{"account_id","fixture-project-owner"},{"identity_epoch","fixture-session"}};
        store.setSetting("canvas-session",identity);
        const QString original=uid("asset"), reply=uid("delivered");
        const auto src=folder.filePath("广告素材.csv");
        writeBytes(src,"asset\n"+original.toUtf8());
        const auto media=store.ingest(pid,src,{{"kind","document"}});
        const QString staged=media["id"].toString()+"-"+media["name"].toString();
        auto makeJob = [&](const QString &request, const Array &attachments) {
            auto job=store.enqueue(pid,"agent",{{"text",request},{"attachments",attachments}});
            job["protected_account_id"]=identity["account_id"];
            job["protected_identity_epoch"]=identity["identity_epoch"];
            store.putJob(job);
            return job;
        };
        auto job=makeJob("读取附件，保存项目清单。",{media["id"]});
        const auto first = [&](const Object &body, const QString &id) {
            ++calls;
            if (QUuid(id).isNull()) throw Failure("Missing request identity");
            const auto messages=body["messages"].toArray();
            const auto last=json(messages.last());
            if (calls==1) {
                QSet<QString> tools;
                for (const auto &tool:body["tools"].toArray()) tools.insert(tool.toObject()["name"].toString());
                verify("same session exposes file and director tools",tools.contains("read") && tools.contains("write") &&
                    tools.contains("deliver_project_file") && tools.contains("use_director_tools"));
                if (!json(messages).contains(staged.toUtf8()))
                    throw Failure("Missing staged name in model input: "+staged+"; "+QString::fromUtf8(json(messages)).right(1800));
                verify("project input references staged attachment",true);
                return modelStep(calls,"read",{{"file_path",staged}});
            }
            if (calls==2) {
                verify("file tool read unique attachment contents",last.contains(original.toUtf8()));
                return modelStep(calls,"write",{{"file_path","outline.md"},{"content",original}});
            }
            if (calls==3) return modelStep(calls,"deliver_project_file",{{"file","outline.md"}});
            verify("registered artifact returned to model",calls==4 && last.contains("media_id"));
            return modelStep(calls,{},{},reply);
        };
        const auto progress=[](const QString &){};
        const auto result=run(store,job,appRoot,{},progress,first);
        verify("public reply survives original turn",result["summary"]==reply);
        QString deliverId;
        for (const auto &entry:store.media(pid)) {
            const auto row=entry.toObject();
            if (row["workspace_run"]==job["id"]) deliverId=row["id"].toString();
        }
        verify("delivered bytes match source",!deliverId.isEmpty() && readBytes(store.mediaPath(deliverId,pid))==original.toUtf8());
        verify("reopening finished job avoids a new request",run(store,job,appRoot,{},progress,first)==result && calls==4);
        job["result"]=result;
        job["status"]="succeeded";
        store.putJob(job);
        auto next=makeJob("基于刚才的清单，准备广告分镜。",{});
        int nextCalls=0;
        auto mixed=[&](const Object &body,const QString &) {
            ++calls;
            if (++nextCalls==1) {
                verify("director followup shares previous conversation",json(body["messages"]).contains(reply.toUtf8()));
                verify("prior artifact is visible with its real ID",json(body["messages"]).contains(deliverId.toUtf8()));
                return modelStep(calls,"deliver_project_file",{{"file","outline.md"}});
            }
            verify("followup finds existing project file",nextCalls==2 && json(body["messages"].toArray().last()).contains("media_id"));
            return modelStep(calls,"use_director_tools",{{"next_step","使用交付清单设计分镜"}});
        };
        run(store,next,appRoot,{},progress,mixed);
        verify("handoff retains job, file and next action",next["unified_director"].toBool() &&
            next["unified_handoff"].toObject()["delivered_files"].toArray().size()==1 &&
            next["unified_handoff"].toObject()["suggested_next_step"]=="使用交付清单设计分镜");
        verify("handoff resumes without new file or model call",run(store,next,appRoot,{},progress,mixed).isEmpty() && nextCalls==2);

        auto interrupted=makeJob("保存并交付一份恢复测试记录。",{});
        interrupted["status"]="running";
        interrupted["started"]=nowSeconds();
        store.putJob(interrupted);
        QString requestId;
        Object originalInput;
        int interruptedCalls=0;
        try {
            run(store,interrupted,appRoot,{},progress,[&](const Object &body,const QString &id) {
                ++calls;
                if (++interruptedCalls==1) return modelStep(calls,"write",{{"file_path","resume.md"},{"content","recover exactly once"}});
                requestId=id; originalInput=body;
                throw ServiceFailure("fixture disconnect before receipt handoff",0,true);
            });
        } catch (const ServiceFailure &) {}
        verify("exact pending model request is durable before dispatch",interruptedCalls==2 && hasPendingModel(store.job(interrupted["id"].toString())));
        auto forbidden = store.job(interrupted["id"].toString());
        forbidden["status"] = "failed";
        forbidden["service_diagnostic"] = Object{{"http_status", 403}};
        verify("previous versions' saved workspace 403 can open account recovery", needsAccountCheck(forbidden));
        forbidden["service_diagnostic"] = Object{{"http_status", 503}};
        verify("transport interruptions retain ordinary receipt recovery", !needsAccountCheck(forbidden));
        store.recoverJobs();
        interrupted=store.job(interrupted["id"].toString());
        const auto active=interrupted;
        verify("restart queues the original model checkpoint",active["status"]=="queued" && active["unified_model_request"]==requestId);
        int resumedCalls=0;
        const auto resumed=run(store,interrupted,appRoot,{},progress,[&](const Object &body,const QString &id) {
            ++calls;
            if (++resumedCalls==1) {
                verify("resume reuses identical model bytes and ID",body==originalInput && id==requestId);
                return modelStep(calls,"deliver_project_file",{{"file","resume.md"}});
            }
            const auto replayed=body["messages"].toArray();
            const auto originalHistory=originalInput["messages"].toArray();
            bool preserved=replayed.size()>originalHistory.size();
            for (qsizetype i=0;i<originalHistory.size() && preserved;++i) preserved=replayed[i]==originalHistory[i];
            if (!preserved || !json(replayed.last()).contains("media_id"))
                throw Failure(QString("Continuation fixture: first history %1, second %2, history preserved %3, last %4")
                    .arg(originalHistory.size()).arg(replayed.size()).arg(preserved).arg(QString::fromUtf8(json(replayed.last())).left(700)));
            verify("continuation keeps the prior model and tool results",preserved && json(replayed.last()).contains("media_id"));
            return modelStep(calls,{},{},"Recovered original task");
        });
        verify("recovered tool runs and creates a single verified delivery",resumedCalls==2 && !hasPendingModel(interrupted) &&
               resumed["summary"]=="Recovered original task");
        int deliveredAfterResume=0;
        for (const auto &entry:store.media(pid)) {
            const auto row=entry.toObject();
            if (row["workspace_run"]==interrupted["id"] && row["name"]=="resume.md" &&
                readBytes(store.mediaPath(row["id"].toString(),pid))=="recover exactly once") ++deliveredAfterResume;
        }
        verify("resume stores one copy with the original bytes",deliveredAfterResume==1);

        auto slowStart = makeJob("读取现有附件并确认收到。", {media["id"]});
        int startupCalls = 0;
        const auto retried = run(store, slowStart, appRoot, {}, progress, [&](const Object &body, const QString &) {
            ++startupCalls;
            verify("startup retry keeps the original message and attachment", json(body).contains(staged.toUtf8()) &&
                json(body).contains(slowStart["payload"].toObject()["text"].toString().toUtf8()));
            return modelStep(1, {}, {}, "已收到原附件");
        }, [](const QString &phase, int attempt) {
            if (phase == "INITIALIZE" && attempt == 1)
                throw HarnessSdk::TransportFailure(HarnessSdk::FailureKind::Timeout, "private fixture path");
        });
        const auto afterStartup = store.job(slowStart["id"].toString());
        verify("local startup timeout retries once then completes the same task", startupCalls == 1 &&
            retried["summary"] == "已收到原附件" && !hasPendingStart(afterStartup) && !hasPendingModel(afterStartup));
        const auto diagnosticReport = SupportReport::snapshot(store.get(pid), Array{afterStartup}, {},
            "stage-0", false, "FBWR-00000000000000000000000000000000");
        const auto encodedReport = json(diagnosticReport);
        verify("support report keeps the startup step and omits raw errors", encodedReport.contains("WORKSPACE_RUNNER_INITIALIZE_TIMEOUT") &&
            !encodedReport.contains("private fixture path") && !encodedReport.contains("user_text"));

        auto fallback = makeJob("解读脚本并保存本次导演设计。", {media["id"]});
        int attempts = 0;
        const auto missingRunner = [&](const QString &phase, int) {
            if (phase != "PROCESS") return;
            ++attempts;
            throw HarnessSdk::TransportFailure(HarnessSdk::FailureKind::Start, "fixture runner missing");
        };
        const auto unexpectedWire = [](const Object &, const QString &) -> QByteArray {
            throw Failure("Before-dispatch fallback incorrectly sent a model request");
        };
        const auto originalFallbackId = fallback.value("id");
        const auto preservedInput = fallback.value("payload");
        verify("persistent startup failure selects the native route before any model call",
            run(store, fallback, appRoot, {}, progress, unexpectedWire, missingRunner).isEmpty() && attempts == 2 &&
            fallback["workspace_native_fallback"] == true && fallback["id"] == originalFallbackId &&
            fallback["payload"] == preservedInput && hasPendingStart(fallback));
        fallback["status"] = "running";
        fallback["started"] = nowSeconds();
        store.putJob(fallback);
        store.recoverJobs();
        fallback = store.job(originalFallbackId.toString());
        verify("a restart preserves the native fallback without launching another runner", fallback["status"] == "queued" &&
            run(store, fallback, appRoot, {}, progress, unexpectedWire, missingRunner).isEmpty() &&
            attempts == 2 && fallback["payload"] == preservedInput);

        auto pendingStartup = active;
        pendingStartup["status"] = "unknown";
        store.setSetting("unified-model-request/" + pendingStartup["id"].toString(), {{"input", originalInput}});
        bool keptRequest = false;
        try { run(store, pendingStartup, appRoot, {}, progress, unexpectedWire, missingRunner); }
        catch (const ServiceFailure &error) { keptRequest = error.uncertain; }
        verify("bootstrap failure cannot switch away from an existing model receipt", keptRequest &&
            pendingStartup["unified_model_request"] == requestId && !pendingStartup["workspace_native_fallback"].toBool() &&
            store.setting("unified-model-request/" + pendingStartup["id"].toString())["input"] == originalInput);

        auto stopped=active;
        stopped["status"]="running";
        stopped["started"]=nowSeconds();
        store.putJob(stopped);
        store.setSetting("explicit-stop/"+stopped["id"].toString(),{{"started",stopped["started"]},{"source","user"}});
        store.recoverJobs();
        verify("startup honors explicit user stop",store.job(stopped["id"].toString())["status"]=="unknown");

        auto directorCheckpoint = [&](const QString &status) {
            auto item = makeJob("按原回执继续导演任务。", {});
            const auto id = item["id"].toString();
            item["status"] = status;
            item["started"] = nowSeconds();
            item["protected_pending_request"] = Object{{"role","main"},{"run_id",id},{"request_id",id + "-3"},{"seq",3}};
            if (status == "unknown") item["error"] = "上次退出时任务尚未结束，请按原任务号核对";
            store.putJob(item);
            return item;
        };
        const auto forcedExit = directorCheckpoint("running");
        const auto migrated = directorCheckpoint("unknown");
        auto paused = directorCheckpoint("running");
        paused["workspace_approval"] = Object{{"state","waiting"}};
        store.putJob(paused);
        const auto stoppedDirector = directorCheckpoint("running");
        store.setSetting("explicit-stop/" + stoppedDirector["id"].toString(), {{"source","user"},{"started",stoppedDirector["started"]}});
        store.recoverJobs();
        for (const auto &checkpoint : {forcedExit, migrated}) {
            const auto recovered = store.job(checkpoint["id"].toString());
            verify(checkpoint["status"] == "running" ? "abrupt exit resumes the saved director receipt" : "old unknown state resumes the saved director receipt",
                recovered["status"] == "queued" && recovered["receipt_lookup_from"] == "unknown" &&
                recovered["continue_after_receipt_lookup"] == true && recovered["protected_pending_request"] == checkpoint["protected_pending_request"]);
        }
        verify("director recovery leaves explicit stop and approvals alone",
            store.job(stoppedDirector["id"].toString())["status"] == "unknown" && store.job(paused["id"].toString())["status"] == "unknown");

        auto videoProject = store.create("待核设计入队");
        const auto videoProjectId = videoProject["id"].toString();
        videoProject = ModelSelection::choose(store, videoProjectId, videoProject["revision"].toInt(), "wan3", {}, {{"actor","user_interface"}});
        const Array videoShots{"shot-one"};
        const Object shot{{"id","shot-one"},{"title","隔离短镜"},{"duration",2},{"asset_ids",Array{}}};
        videoProject = store.save(videoProjectId, videoProject["revision"].toInt(), {{"shots",Array{shot}}}, "隔离镜头");
        auto review = DirectionReview::verdict(DirectionReview::input(videoProject, videoShots), {});
        review["id"] = uid("review"); review["kind"] = "direction";
        videoProject = store.save(videoProjectId, videoProject["revision"].toInt(), {{"reviews",Array{review}}}, "独立审查待核验");
        const Object plan{{"target_id","shot-one"},{"purpose","video"},{"media_type","video"},{"shot_ids",videoShots},
            {"direction_review",DirectionReview::snapshot(videoProject, videoShots)}};
        const auto queued = store.enqueue(videoProjectId, "generation", {{"plan",plan}});
        verify("an unverified completed design review is retained and queues normally",
            queued["status"] == "queued" && !queued["submitted"].toBool() &&
            queued["payload"].toObject()["plan"].toObject()["direction_review"].toObject()["status"] == "unverified" &&
            !queued["payload"].toObject()["plan"].toObject().contains("production_trial"));

        store.setSetting("canvas-session",Object{{"account_id","other"},{"identity_epoch","new"}});
        bool denied=false;
        try {run(store,next,appRoot,{},progress,mixed);} catch (const Failure &) {denied=true;}
        verify("account switch isolates current project",denied && nextCalls==2);
        save(true); return 0;
    } catch (const std::exception &error) {
        save(false,QString::fromUtf8(error.what())); return 1;
    }
}
