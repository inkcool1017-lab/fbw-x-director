#include "unified-agent.h"
#include "access.h"
#include "documents.h"
#include "harness-director-runtime.h"
#include "harness-sdk.h"
#include "native-protected-http.h"
#include "production-overview.h"
#include "workspace-permissions.h"
#include <QElapsedTimer>
#include <QScopeGuard>
#include <windows.h>

namespace {
void need(bool condition, const QString &message) { if (!condition) throw Failure(message); }

QString modelRequestId(const QString &run, const QByteArray &bytes) {
    return QUuid::createUuidV5(QUuid("{aeca0c2f-0232-4c65-992a-21dac26c7012}"),run.toUtf8()+bytes).toString(QUuid::WithoutBraces);
}

QSet<QString> receiptToolIds(const QByteArray &receipt) {
    QSet<QString> ids;
    for (const auto &line:receipt.split('\n')) {
        if (!line.startsWith("data:")) continue;
        const auto frame=QJsonDocument::fromJson(line.mid(5).trimmed()).object();
        const auto block=frame["content_block"].toObject();
        if (frame["type"]=="content_block_start" && block["type"]=="tool_use" && !block["id"].toString().isEmpty())
            ids.insert(block["id"].toString());
    }
    return ids;
}

Array resumedModelHistory(const Array &prior, const Array &messages, const QSet<QString> &ids) {
    for (qsizetype index=0;index<messages.size();++index) {
        const auto message=messages[index].toObject();
        if (message["role"]!="assistant") continue;
        const auto parts=message["content"].toArray();
        const auto recovered=std::any_of(parts.begin(),parts.end(),[&](const QJsonValue &part) {
            const auto block=part.toObject();
            return block["type"]=="tool_use" && ids.contains(block["id"].toString());
        });
        if (!recovered) continue;
        auto result=prior;
        for (qsizetype current=index;current<messages.size();++current) result.append(messages[current]);
        return result;
    }
    return messages;
}

QByteArray modelReceipt(Store &store, const QString &id, const QByteArray &bytes, const Cancel &cancel, const Progress &progress) {
    QElapsedTimer timer; timer.start();
    int transportFailures = 0;
    bool announced = false;
    for (;;) {
        ProtectedDirector::Response response;
        try {
            response=ProtectedDirector::request(store,"POST","/api/desktop/agent/messages",bytes,cancel,
                {{"Accept","text/event-stream"},{"X-FBW-Request-Id",id.toLatin1()}});
        } catch (const ServiceFailure &error) {
            if (!error.uncertain || ++transportFailures >= 4 || (cancel && cancel->load())) throw;
        }
        if (response.status == 200 && response.contentType.startsWith("text/event-stream") &&
            response.body.contains("event: message_stop")) return response.body;
        const auto error = QJsonDocument::fromJson(response.body).object()["error"].toObject();
        const auto code = error["code"].toString();
        const bool polling = response.status == 409 && code == "AGENT_RECEIPT_PENDING";
        const bool transient = response.status == 0 || response.status == 502 || response.status == 503 || response.status == 504;
        if ((!polling && !transient) || timer.elapsed() >= 245000) {
            const auto message = code == "AGENT_RECEIPT_INCOMPLETE" ? QString("原模型回合未返回完整回执，已保存任务和已完成的内容")
                : response.status == 403 ? QString("在线制作请求被拒绝。请核对当前账号的制作授权，随后可继续这条任务。")
                : response.status == 401 ? QString("账号登录已过期。重新登录原账号后可继续这条任务。")
                : response.status == 402 ? QString("Claude 服务额度不足，原任务已保存")
                : QString("项目模型回执未完成（HTTP %1），原任务已保存").arg(response.status);
            throw ServiceFailure(message, response.status, polling || transient || code == "AGENT_RECEIPT_INCOMPLETE", {{"code",code}});
        }
        if (response.status && transient && ++transportFailures >= 4)
            throw ServiceFailure("暂时无法读取模型回执，已保留原编号",response.status,true);
        if (!announced) { progress("正在接回原模型回执"); announced=true; }
        for (int wait=0; wait<50; ++wait) {
            if (cancel && cancel->load()) throw Failure("已停止当前任务");
            QThread::msleep(100);
        }
    }
}

QString localName(QString name) {
    name = QFileInfo(name).fileName().left(160);
    name.replace(QRegularExpression(R"([<>:"/\\|?*\x00-\x1f])"), "_");
    while (name.endsWith(' ') || name.endsWith('.')) name.chop(1);
    return name;
}

QString fileKind(const QString &name) {
    const auto ext = QFileInfo(name).suffix().toLower();
    if (Documents::supported(name)) return "document";
    if (QStringList{"png","jpg","jpeg","webp"}.contains(ext)) return "image";
    if (QStringList{"mp4","mov","mkv","webm"}.contains(ext)) return "video";
    if (QStringList{"mp3","wav","m4a","ogg","flac"}.contains(ext)) return "audio";
    return "file";
}

// Pin the opened file throughout copying. A path rename or an attribute change
// cannot redirect ingestion to an unrelated file after validating its handle.
QByteArray projectBytes(const QDir &workspace, const QString &relative) {
    need(!relative.isEmpty() && QDir::isRelativePath(relative) && !relative.contains(':') &&
        !QDir::fromNativeSeparators(relative).split('/').contains(".."), "请交付此项目工作目录内的文件");
    const auto path = QDir::toNativeSeparators(workspace.filePath(relative));
    HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    need(handle != INVALID_HANDLE_VALUE, "交付的文件不存在或正在写入");
    auto close = qScopeGuard([&] { CloseHandle(handle); });
    BY_HANDLE_FILE_INFORMATION info{};
    need(GetFileInformationByHandle(handle, &info) && info.nNumberOfLinks == 1 && !info.nFileSizeHigh &&
        info.nFileSizeLow > 0 && info.nFileSizeLow <= 256*1024*1024 &&
        !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)), "请选择项目内已完成的普通文件");
    std::wstring finalPath(32768,0);
    const auto size = GetFinalPathNameByHandleW(handle,finalPath.data(),DWORD(finalPath.size()),FILE_NAME_NORMALIZED);
    need(size && size < finalPath.size(), "无法核对交付文件的位置");
    auto real = QDir::fromNativeSeparators(QString::fromWCharArray(finalPath.data(),int(size)));
    if (real.startsWith("//?/UNC/")) real="//"+real.mid(8);
    else if (real.startsWith("//?/")) real=real.mid(4);
    need(real.startsWith(workspace.absolutePath()+'/',Qt::CaseInsensitive), "交付路径超出此项目");
    QByteArray bytes(info.nFileSizeLow,Qt::Uninitialized);
    DWORD count = 0;
    need(ReadFile(handle,bytes.data(),info.nFileSizeLow,&count,nullptr) && count == info.nFileSizeLow, "无法完整读取交付文件");
    return bytes;
}

Object deliver(Store &store, const Object &job, const QDir &workspace, const QString &relative) {
    const auto name = localName(relative);
    need(!name.isEmpty(), "请提供交付文件名");
    const auto bytes = projectBytes(workspace, relative);
    const auto sha = QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
    const auto project = job["project"].toString();
    for (const auto &value : store.media(project)) {
        const auto media=value.toObject();
        if (media["workspace_run"]==job["id"] && media["name"]==name && media["sha256"]==sha)
            return {{"ok",true},{"media_id",media["id"]},{"name",name},{"sha256",sha}};
    }
    QTemporaryDir temp;
    need(temp.isValid(),"无法暂存交付文件");
    const auto file = temp.filePath("delivery."+QFileInfo(name).suffix());
    writeBytes(file,bytes);
    const auto media=store.ingest(project,file,{{"kind",fileKind(name)},{"name",name},{"workspace_run",job["id"]}});
    return {{"ok",true},{"media_id",media["id"]},{"name",name},{"sha256",sha}};
}
}

bool UnifiedAgent::hasPendingModel(const Object &job) {
    return job["kind"] == "agent" && job["unified_started"].toBool() && !job["unified_director"].toBool() &&
           !QUuid(job["unified_model_request"].toString()).isNull();
}

bool UnifiedAgent::needsAccountCheck(const Object &job) {
    return hasPendingModel(job) && job.value("status") == "failed" &&
        job.value("service_diagnostic").toObject().value("http_status").toInt() == 403;
}

bool UnifiedAgent::hasPendingStart(const Object &job) {
    return job["kind"] == "agent" && job["workspace_start_pending"].toBool() && !job["unified_director"].toBool() &&
           !job["unified_result"].isObject() && !hasPendingModel(job) &&
           job["protected_pending_request"].toObject().isEmpty() && job["protected_seq"].toInt() == 0;
}

namespace {
QString runnerFailureCode(HarnessSdk::FailureKind kind) {
    switch (kind) {
    case HarnessSdk::FailureKind::Start: return "START_FAILED";
    case HarnessSdk::FailureKind::Timeout: return "TIMEOUT";
    case HarnessSdk::FailureKind::Disconnected: return "DISCONNECTED";
    case HarnessSdk::FailureKind::Directory: return "DIRECTORY_MISMATCH";
    }
    return "ERROR";
}

class RunnerFailure final : public Failure {
public:
    explicit RunnerFailure(const Object &diagnostic)
        : Failure("本机项目运行器未能继续，原任务和文件已保留"), diagnostic(diagnostic) {}
    const Object diagnostic;
};

Object runWorkspaceAttempt(Store &store, Object &job, const QString &appRoot, const Cancel &cancel,
                           const Progress &progress, const UnifiedAgent::Wire &wire,
                           const UnifiedAgent::StartupProbe &startupProbe, int attempt) {
    const auto owner=job["protected_account_id"].toString(), epoch=job["protected_identity_epoch"].toString();
    const auto checkOwner=[&] {
        const auto auth=store.setting("canvas-session");
        need(!owner.isEmpty() && auth["account_id"]==owner && !epoch.isEmpty() && auth["identity_epoch"]==epoch,"请使用原账号继续此项目");
    };
    checkOwner();
    need(!wire || Access::offlineTest(),"模拟回执仅可用于本机验收");
    if (job["unified_director"].toBool() || job["workspace_native_fallback"].toBool()) return {};
    if (job["unified_result"].isObject()) return job["unified_result"].toObject();
    const auto pid=job["project"].toString(), runId=job["id"].toString();
    const auto modelKey="unified-model-request/"+runId;
    Object interrupted;
    if (UnifiedAgent::hasPendingModel(job)) {
        interrupted=store.setting(modelKey)["input"].toObject();
        need(!interrupted.isEmpty() && modelRequestId(runId,json(interrupted)) == job["unified_model_request"],
             "中断前的模型请求未能完整读回，已保留项目内容");
    }
    Array recoveredHistory;
    QSet<QString> recoveredTools;
    const QDir workspace(QDir(store.root()).filePath("project-workspaces/"+digest(Object{{"owner",owner},{"project",pid}})));
    need(QDir().mkpath(workspace.absolutePath()) && QFileInfo(workspace.absolutePath()).canonicalFilePath().compare(workspace.absolutePath(),Qt::CaseInsensitive)==0,
        "无法打开当前项目工作目录");
    const auto input=job["payload"].toObject();
    Array files;
    for (const auto &id:input["attachments"].toArray()) {
        const auto media=store.medium(id.toString(),pid);
        const auto name=media["id"].toString()+"-"+localName(media["name"].toString());
        const auto source=store.mediaPath(id.toString(),pid);
        if (!QFileInfo::exists(workspace.filePath(name)))
            need(QFile::copy(source,workspace.filePath(name)),"附件未能复制到项目工作目录");
        files.append(Object{{"name",media["name"]},{"file",name},{"media_id",id}});
    }
    Array history;
    QList<Object> jobs;
    for (const auto &value:store.jobs(pid)) jobs.append(value.toObject());
    std::stable_sort(jobs.begin(),jobs.end(),[](const Object &a,const Object &b){return a["created"].toDouble()<b["created"].toDouble();});
    for(const auto &old:jobs) {
        if(old["id"]==job["id"] || old["kind"]!="agent" || old["protected_account_id"]!=owner || old["created"].toDouble()>job["created"].toDouble()) continue;
        history.append(Object{{"user",old["payload"].toObject()["text"].toString().left(3500)},{"assistant",ProductionOverview::directorSummary(old).left(3500)}});
        if(history.size()>12) history.removeFirst();
    }
    const auto project=store.get(pid);
    Object prompt{{"project",project["title"]},{"conversation",history},{"attachments",files},{"user_message",input["text"]}};
    QSet<QString> ownedRuns;
    for (const auto &old : jobs)
        if (old["protected_account_id"]==owner) ownedRuns.insert(old["id"].toString());
    Array priorFiles;
    for (const auto &value : store.media(pid)) {
        const auto file=value.toObject();
        if (file["workspace_run"]==job["id"] || !ownedRuns.contains(file["workspace_run"].toString())) continue;
        priorFiles.append(Object{{"media_id",file["id"]},{"name",file["name"]},{"kind",file["kind"]}});
        if (priorFiles.size()>40) priorFiles.removeFirst();
    }
    prompt["previous_deliveries"]=priorFiles;
    // A restart never repeats a tool call blindly. Recover from the same files and
    // recorded deliveries; a media order can only be submitted by the director.
    if (job["unified_started"].toBool()) prompt["resume"]="接续同一未完成任务。先查已有文件和交付，避免重复操作。";
    else job["workspace_start_pending"] = true;
    QTemporaryDir channel;
    need(channel.isValid(),"无法建立项目任务通道");
    QDir home(channel.path());
    auto plugin=home.filePath("unified-tools.mjs"), bridge=home.filePath("unified-model.cjs"), profile=home.filePath("profile.json");
    writeBytes(plugin,readBytes(":/director-runtime/unified-tools.mjs"));
    writeBytes(bridge,readBytes(":/director-runtime/unified-model.cjs"));
    Object provider{{"api","anthropic-messages"},{"baseURL","https://fbwx-agent.invalid"},{"apiKeyEnv","FBWX_DIRECTOR_BRIDGE_KEY"},
        {"models",Array{Object{{"id","claude-sonnet-5-5"},{"contextWindow",200000},{"maxTokens",8192},{"input",Array{"text","image"}}}}}};
    writeBytes(profile,json(Array{Object{{"id","llm-pi-ai"},{"config",Object{{"providers",Object{{"fbwx-sonnet",provider}}}}}},
        Object{{"insert",Array{Object{{"id","fbwx-project-tools"},{"name",QUrl::fromLocalFile(plugin).toString(QUrl::FullyEncoded)}}}}}}));
    const auto runtime=HarnessDirectorRuntime::installation(appRoot);
    std::atomic_bool stop=false;
    QMutex noticeMutex;
    Array notices;
    const auto cancelled=[&]{return stop.load() || (cancel && cancel->load());};
    if (cancelled()) throw Failure("已停止当前任务");
    job["unified_started"]=true;store.putJob(job);
    QThreadPool pool;pool.setMaxThreadCount(1);
    auto worker=QtConcurrent::run(&pool,[&] {
        const auto notify = [&](const Object &notification){
            const auto event=notification["params"].toObject()["event"].toObject();
            const auto data=event["data"].toObject();
            const auto message=data["message"].toObject();
            if (event["type"]=="assistant/message" && message["source"].toObject()["kind"]=="model") {
                QString text;
                for (const auto &item : message["content"].toArray()) {
                    const auto block=item.toObject();
                    if (block["type"]=="text") text+=block["text"].toString();
                }
                text=Access::publicText(text).trimmed();
                if (!text.isEmpty()) {
                    QMutexLocker lock(&noticeMutex);
                    notices.append(Object{{"speech",text}});
                }
                return;
            }
            if(event["type"]!="tool/call" && event["type"]!="tool/result") return;
            const auto call=data["call"].toObject();
            const auto name=call["name"].toString(data["name"].toString(message["toolName"].toString()));
            if(name.isEmpty()) return;
            QMutexLocker lock(&noticeMutex);
            notices.append(Object{{"tool",Access::publicText(name).left(96)},{"status",event["type"]=="tool/call"?"running":message["isError"].toBool()?"failed":"executed"}});
        };
        QString phase = "PROCESS";
        const auto diagnostic = [&](const QString &reason) {
            return Object{{"runner_failure", Object{{"category", "local_runner"},
                {"code", "WORKSPACE_RUNNER_" + phase + "_" + reason}, {"phase", phase}}}};
        };
        try {
            if (startupProbe) startupProbe(phase, attempt);
            HarnessSdk sdk(runtime,home.absolutePath(),profile,{},bridge,"workspace-write");
            const int timeoutMs = attempt == 1 ? 20000 : 45000;
            phase = "INITIALIZE";
            if (startupProbe) startupProbe(phase, attempt);
            sdk.initialize(workspace.absolutePath(), cancelled, timeoutMs);
            const auto session = QUuid::createUuid().toString(QUuid::WithoutBraces);
            phase = "DIRECTORY";
            if (startupProbe) startupProbe(phase, attempt);
            sdk.setDirectory(session, workspace.absolutePath(), cancelled, timeoutMs);
            phase = "TURN";
            return sdk.run(session,QString::fromUtf8(json(prompt)),{},notify,cancelled);
        } catch (const HarnessSdk::TransportFailure &failure) {
            return diagnostic(runnerFailureCode(failure.kind));
        } catch (const std::exception &) {
            return diagnostic("ERROR");
        }
    });
    const auto join=qScopeGuard([&]{stop.store(true);pool.waitForDone();});
    progress("正在处理当前项目的请求");
    auto drainNotices=[&]{
        Array events;
        { QMutexLocker lock(&noticeMutex); events.swap(notices); }
        for(const auto &entry:events) {
            const auto event=entry.toObject();
            if (event.contains("speech")) {
                const auto text=event["speech"].toString();
                const auto replies=ProductionOverview::directorReplies(job);
                if (replies.isEmpty() || replies.last()!=text) {
                    ProductionOverview::recordDirectorReply(job,-1000000+job["director_replies"].toArray().size(),text);
                    store.putJob(job); progress("导演已回复");
                }
                continue;
            }
            if(event["status"]=="running") job["live_director_tool"]=event["tool"];
            else {
                job.remove("live_director_tool");
                auto actions=job["actions"].toArray();actions.append(event);job["actions"]=actions;
            }
            store.putJob(job); progress(event["tool"].toString());
        }
    };
    while(!worker.isFinished()) {
        checkOwner();
        drainNotices();
        if(cancelled()) throw Failure("已停止当前任务");
        for(const auto &file:home.entryInfoList({"*.request"},QDir::Files|QDir::NoSymLinks)){
            need(!QUuid(file.completeBaseName()).isNull() && file.size()<=6*1024*1024,"项目请求格式无效");
            const auto req=QJsonDocument::fromJson(readBytes(file.absoluteFilePath())).object();
            need(QFile::remove(file.absoluteFilePath()),"项目请求已变化");
            const auto kind=req["kind"].toString();
            const auto args=req["data"].toObject();
            Object result;
            if(kind=="director") {
                Array delivered;
                for(const auto &value:store.media(pid)) {
                    const auto m=value.toObject();
                    if(m["workspace_run"]==job["id"]) delivered.append(Object{{"media_id",m["id"]},{"name",m["name"]},{"kind",m["kind"]}});
                }
                job["unified_handoff"]=Object{{"suggested_next_step",args["next_step"].toString().left(2000)},
                    {"delivered_files",delivered},{"previous_deliveries",priorFiles}};
                job.remove("live_director_tool");job["unified_director"]=true;store.putJob(job);
                progress("正在接入本项目的导演制作工具");
                return {};
            } else if(kind=="deliver") {
                try {result=deliver(store,job,workspace,args["file"].toString());progress("已交付 "+result["name"].toString());}
                catch(const Failure &e){result={{"ok",false},{"error",QString::fromUtf8(e.what())}};}
            } else if(kind=="model"){
                auto turn=args;
                const auto messages=args["messages"].toArray();
                const bool recovering=!interrupted.isEmpty();
                if (recovering) {
                    recoveredHistory=interrupted["messages"].toArray();
                    turn=interrupted;
                    interrupted=Object{};
                } else if (!recoveredTools.isEmpty()) {
                    turn["messages"]=resumedModelHistory(recoveredHistory,messages,recoveredTools);
                }
                const auto bytes=json(turn);
                const auto replyPath=home.filePath(file.completeBaseName()+".response");
                const auto id=modelRequestId(runId,bytes);
                store.setSetting(modelKey,{{"input",turn}});
                job.remove("workspace_start_pending");
                job["unified_model_request"]=id; store.putJob(job);
                const auto receipt=wire ? wire(turn,id) : modelReceipt(store,id,bytes,cancel,progress);
                if (recovering) recoveredTools=receiptToolIds(receipt);
                checkOwner();
                if (cancelled()) throw Failure("已停止当前任务");
                result={{"status",200},{"body",QString::fromUtf8(receipt)}};
                // Clear before handing the receipt to the tool runner. A crash cannot replay an already issued tool call.
                job.remove("unified_model_request"); store.putJob(job);
                writeBytes(replyPath,json(result));
                store.setSetting(modelKey,{});
                continue;
            } else throw Failure("未知的项目操作");
            writeBytes(home.filePath(file.completeBaseName()+".response"),json(result));
        }
        QThread::msleep(25);
    }
    drainNotices();
    checkOwner();
    if (cancelled()) throw Failure("已停止当前任务");
    const auto output = worker.result();
    if (output["runner_failure"].isObject()) throw RunnerFailure(output["runner_failure"].toObject());
    const auto answer=Access::publicText(output["text"].toString()).trimmed();
    need(!answer.isEmpty(),"未收到完整项目回复");
    auto result=Object{{"summary",answer},{"completion_state","completed"},{"revision",project["revision"]}};
    const auto replies=ProductionOverview::directorReplies(job);
    if (replies.isEmpty() || replies.last()!=answer)
        ProductionOverview::recordDirectorReply(job,-1000000+job["director_replies"].toArray().size(),answer);
    job["unified_result"]=result;
    job.remove("workspace_start_pending");
    store.putJob(job);
    return result;
}
}

Object UnifiedAgent::run(Store &store, Object &job, const QString &appRoot, const Cancel &cancel,
                         const Progress &progress, const Wire &wire, const StartupProbe &startupProbe) {
    need(!startupProbe || Access::offlineTest(), "运行器模拟仅可用于本机验收");
    for (int attempt = 1; ; ++attempt) {
        try {
            return runWorkspaceAttempt(store, job, appRoot, cancel, progress, wire, startupProbe, attempt);
        } catch (const RunnerFailure &failure) {
            job["workspace_runner_diagnostic"] = failure.diagnostic;
            store.putJob(job);
            if (cancel && cancel->load()) throw Failure("已停止当前任务");
            const bool beforeDispatch = hasPendingStart(job);
            const bool setup = failure.diagnostic["phase"] != "TURN";
            if (attempt == 1 && (beforeDispatch || setup || failure.diagnostic["category"] == "local_runner")) {
                progress("正在重新连接本机项目运行器，继续当前任务");
                continue;
            }
            if (beforeDispatch) {
                job["workspace_native_fallback"] = true;
                store.putJob(job);
                progress("本机项目运行器暂未就绪，正在接续原任务");
                return {};
            }
            if (hasPendingModel(job))
                throw ServiceFailure("已保留原模型请求，可沿原任务接续", 0, true, failure.diagnostic);
            throw;
        }
    }
}
