#include "media-protocol.h"
#include "canvas-providers.h"
#include "access.h"
namespace {
void need(bool value,const QString &error){if(!value)throw Failure(error);}
QUrl safeUrl(const QString &value){QUrl u(value);need(u.scheme()=="https"&&!u.host().isEmpty()&&u.userInfo().isEmpty(),"工具返回了无效地址");return u;}
Object parse(const QByteArray &bytes){QJsonParseError e;auto doc=QJsonDocument::fromJson(bytes,&e);need(e.error==QJsonParseError::NoError&&doc.isObject(),"工具响应无法解析，原请求未重新提交");return doc.object();}
bool hasMedia(const Object &result) {
    return result.contains("url") || result.contains("base64") || !result["results"].toArray().isEmpty();
}
QString remoteId(const QString &id){need(QRegularExpression("^[A-Za-z0-9_-]{1,200}$").match(id).hasMatch(),"工具任务编号无效");return id;}
QUrl endpoint(const Object &model,const QString &path){auto u=safeUrl(model["base_url"].toString());need(!u.hasQuery()&&!u.hasFragment()&&path.startsWith('/')&&!path.startsWith("//")&&!path.contains(".."),"工具地址配置无效");u.setPath(path);return u;}
void terminal(const QString &message){throw ServiceFailure(message,400,false);}
Object legacyTaskData(const Object &value){int code=value["code"].toInt();if(code==200)return value["data"].toObject();if(code>=400&&code<500&&code!=408&&code!=409)terminal("生成工具拒绝请求，请核对权限、参数或余额");throw Failure("工具提交结果待核对，未重复提交");}
QByteArray multipart(const Array &refs,const QByteArray &boundary,const QByteArray &field,const Object &extra={}){
 QByteArray bytes;for(auto it=extra.begin();it!=extra.end();++it)bytes+="--"+boundary+"\r\nContent-Disposition: form-data; name=\""+it.key().toUtf8()+"\"\r\n\r\n"+it.value().toString().toUtf8()+"\r\n";
 for(auto v:refs){auto r=v.toObject();bytes+="--"+boundary+"\r\nContent-Disposition: form-data; name=\""+field+"\"; filename=\"reference."+r["extension"].toString().toUtf8()+"\"\r\nContent-Type: "+r["mime"].toString().toUtf8()+"\r\n\r\n"+QByteArray::fromBase64(r["bytes"].toString().toLatin1())+"\r\n";}
 bytes+="--"+boundary+"--\r\n";need(bytes.size()<64*1024*1024,"参考素材超过 64 MB");return bytes;
}
}
Array CanvasProviders::models(const QString &root){
#if FBWX_DEVELOPER_BUILD
 auto file=root+"/private/canvas-tools.pack";if(!QFileInfo::exists(file))return {};auto sealed=readBytes(file);need(sealed.startsWith("FBWX-DPAPI-1\n"),"本机工具配置必须使用加密包");
 static thread_local QByteArray cachedHash;static thread_local Array cachedModels;
 auto hash=QCryptographicHash::hash(sealed,QCryptographicHash::Sha256);
 if(hash!=cachedHash){cachedModels=parse(Access::unprotect(sealed))["models"].toArray();cachedHash=hash;}
 return cachedModels;
#else
 Q_UNUSED(root);return {};
#endif
}
Object CanvasProviders::prepare(const Object &model,const Object &node,const Array &refs,const QString &prompt){
 auto d=node["data"].toObject(),contract=model["contract"].toObject();
 need(QStringList{"legacy-image","gateway-image","legacy-video","gateway-video"}.contains(MediaProtocol::canonical(model["protocol"].toString())),"本机尚未适配此工具");
 need(model["output"]==node["type"],"生成工具与节点类型不符");
 int length=prompt.toUcs4().size();need(length>=contract["prompt_min"].toInt(1)&&length<=contract["prompt_max"].toInt(32000),"创作要求长度超出此模型支持的范围");
 need(refs.size()<=model["max_references"].toInt(0),"参考素材数量超过模型上限");
 for(auto r:refs)need(r.toObject()["media"].toObject()["kind"]=="image","此生成工具仅支持图片参考");
 need(!d.contains("edit_mask"),"所选工具尚未声明支持蒙版；请使用支持局部重绘的图像工具");
 Object preset;for(auto p:model["presets"].toArray())if(p.toObject()["id"]==d["preset"])preset=p.toObject();
 need(!preset.isEmpty(),"请选择该模型支持的尺寸与画幅");
 auto format=d["output_format"].toString("provider");need(model["formats"].toArray().contains(format),"模型不支持所选输出格式");
 int seconds=d["seconds"].toInt();if(node["type"]=="video")need(seconds>0&&seconds<=120&&(model["seconds"].toArray().isEmpty()||model["seconds"].toArray().contains(seconds)),"模型不支持所选视频时长");
 return {{"model",model["model"]},{"prompt",prompt},{"size",preset["size"]},{"aspect_ratio",preset["aspect_ratio"]},{"format",format},{"seconds",seconds}};
}
Object CanvasProviders::imageModel(Store &store, const QString &appRoot, const QString &purpose, const QString &requested) {
    const auto overrides = store.setting("image-routing");
    const auto selected = overrides.value(purpose);
    for (auto value : models(appRoot)) {
        auto model = value.toObject();
        if (!requested.isEmpty() && model["id"] == requested) {
            need(model["output"] == "image" && (!model.contains("configured") || model["configured"].toBool()), "所选路线不是当前已配置图像模型");
            return model;
        }
        if (model["output"] != "image")
            continue;
        if (requested.isEmpty() && (selected.isString() ? model["id"] == selected : model["default_for"].toArray().contains(purpose)))
            return model;
    }
    need(requested.isEmpty(), "所选图像路线未配置，请从read_canvas当前图像目录选择实际route");
    return {};
}
Object CanvasProviders::imagePlan(const Object &model, const Object &plan, const QString &ratio) {
    const auto role = plan["purpose"].toString();
    Object preset;
    for (auto value : model["presets"].toArray()) {
        auto candidate = value.toObject();
        if (candidate["aspect_ratio"] == ratio && candidate["usage"] == role) {
            preset = candidate;
            break;
        }
    }
    need(!preset.isEmpty(), "所选图像模型没有当前用途与画幅的预设");
    Object data{{"preset", preset["id"]}, {"output_format", "provider"}};
    return prepare(model, {{"type", "image"}, {"data", data}}, plan["references"].toArray(), plan["prompt"].toString());
}
Object CanvasProviders::request(const Object &model,const Object &plan,const Array &refs){
 auto protocol=MediaProtocol::canonical(model["protocol"].toString()),size=plan["size"].toString(),ratio=plan["aspect_ratio"].toString();const auto contract=model["contract"].toObject();Object body;QString path;
 if(protocol=="legacy-image"){
  Object input=contract["defaults"].toObject();input["prompt"]=plan["prompt"];Array urls;for(auto v:refs){auto u=v.toObject()["providerUrl"].toString();safeUrl(u);urls.append(u);}
  if(!contract.isEmpty()){
   need(contract["sizes"].toObject().contains(size)&&contract["ratios"].toArray().contains(ratio),"模型尺寸或画幅不支持");
   input[contract["size_field"].toString()]=contract["sizes"].toObject()[size];input[contract["ratio_field"].toString()]=ratio;
   if(!urls.isEmpty())input[contract["reference_field"].toString()]=urls;
   auto format=plan["format"].toString("provider");if(format!="provider"){need(contract["formats"].toArray().contains(format),"图片格式不支持");input["output_format"]=format;}
   body["model"]=contract[refs.isEmpty()?"text_model":"edit_model"];
  }else{
   need(QStringList{"1K","2K","4K"}.contains(size),"模型分辨率不支持");
   auto root=model["model"].toString();root.remove(QRegularExpression("-(text-to-image|image-to-image)$"));
   input["aspect_ratio"]=ratio;input["resolution"]=size;if(!urls.isEmpty())input["input_urls"]=urls;
   if(size=="1K"&&model.contains("background"))input["background"]=model["background"];
   body["model"]=root+(refs.isEmpty()?"-text-to-image":"-image-to-image");
  }body["input"]=input;path="/api/v1/jobs/createTask";
 }else if(protocol=="gateway-image"){
  need(contract["models"].toObject().contains(size)&&contract["ratios"].toArray().contains(ratio),"模型尺寸或画幅不支持");
  body={{"model",contract["models"].toObject()[size]},{"prompt",plan["prompt"]},{"n",1}};
  if(!contract["pixel_resolution"].toBool())body["aspect_ratio"]=ratio;
  if(!contract["resolution_in_model"].toBool())body["resolution"]=size.toLower();Array images;for(auto v:refs){auto r=v.toObject();images.append(Object{{"base64","data:"+r["mime"].toString()+";base64,"+r["bytes"].toString()}});}if(!images.isEmpty())body["reference_images"]=images;path="/v8/images/generations";
 }else if(protocol=="gateway-video"){
  const auto seconds = plan["seconds"].toInt();
  need(QStringList{"480p","720p","1080p"}.contains(size) &&
       QStringList{"16:9","9:16","1:1","4:3","3:4"}.contains(ratio) &&
       seconds >= 2 && seconds <= 30 && refs.size() <= 10, "Wan3 直连规格或参考数量无效");
  body = {{"model",plan["model"]},{"prompt",plan["prompt"]},{"duration",seconds},{"resolution",size},
          {"aspect_ratio",ratio},{"mode",refs.isEmpty() ? "t2v" : "r2v"},{"generate_audio",true},{"watermark",false}};
  Array images;
  for (const auto &value : refs) images.append(Object{{"role","reference_image"},{"base64",value.toObject()["bytes"]}});
  if (!images.isEmpty()) body["reference_images"] = images;
  path = "/v8/videos/generations";
 }else if(protocol=="legacy-video"){
  Array images;for(auto v:refs){auto u=v.toObject()["providerUrl"].toString();safeUrl(u);images.append(u);}body={{"model",plan["model"]},{"prompt",plan["prompt"]},{"duration",plan["seconds"]},{"ratio",ratio},{"resolution",size},{"images",images}};path="/v1/videos/generations";
 }else throw Failure("本机工具协议未适配");return {{"path",path},{"body",body}};
}
Object CanvasProviders::interpret(const Object &model,const Object &value,const QString &remote){
 auto protocol=MediaProtocol::canonical(model["protocol"].toString());if(protocol=="gateway-image"){
  auto code=value["code"].toVariant().toString();if(value.contains("error")||value["success"]==false||(!code.isEmpty()&&!QStringList{"0","200","success","SUCCESS"}.contains(code))){int n=value["code"].toVariant().toInt();if(n>=400&&n<500&&n!=408&&n!=409)terminal("生成工具拒绝请求，请核对工具权限与余额");throw Failure("生成工具响应异常，原请求未重新提交");}
  auto items=value["data"].isArray()?value["data"].toArray():value["data"].toObject()["data"].toArray();
  need(!items.isEmpty() && items.size() <= 16, "工具返回的图片列表为空或超出范围，请核对原请求");
  Array results;
  for (auto value : items) {
      const auto item = value.toObject();
      if (!item["b64_json"].toString().isEmpty())
          results.append(Object{{"base64", item["b64_json"]}});
      else {
          safeUrl(item["url"].toString());
          results.append(Object{{"url", item["url"]}});
      }
  }
  return results.size() == 1 ? results.first().toObject() : Object{{"results", results}};
 }
 auto data=protocol=="legacy-image"?legacyTaskData(value):value;auto id=data[protocol=="legacy-image"?"taskId":"task_id"].toString(remote);remoteId(id);need(remote.isEmpty()||id==remote,"工具返回了不匹配的任务，结果未采用");
 auto status=data[protocol=="legacy-image"?"state":"status"].toString();
 if(QStringList{"fail","failed","cancelled"}.contains(status))terminal("生成工具报告任务失败；请核对原任务记录");
 if(status=="success"||status=="succeeded"){
  QString url;if(protocol=="legacy-image"){auto result=data["resultJson"].isObject()?data["resultJson"].toObject():parse(data["resultJson"].toString().toUtf8());need(!result["resultUrls"].toArray().isEmpty(),"任务完成但结果地址缺失，请恢复查询原任务");url=result["resultUrls"].toArray().first().toString();}
  else {need(!data["result"].toObject()["videos"].toArray().isEmpty(),"任务完成但视频地址缺失，请恢复查询原任务");url=data["result"].toObject()["videos"].toArray().first().toString();}safeUrl(url);return {{"id",id},{"url",url}};
 }
 need(QStringList{"","waiting","queuing","generating","queued","processing","running","pending"}.contains(status),"生成工具返回未知状态，请恢复查询原任务");return {{"id",id}};
}
void CanvasProviders::run(Store &store,Object &job,const Cancel &cancel,const Progress &progress,const std::function<void(const QByteArray &,const QString &)> &save){
#if FBWX_DEVELOPER_BUILD
 auto payload=job["payload"].toObject(),model=payload["canvas_provider"].toObject(),plan=payload["plan"].toObject(),spec=plan["provider_plan"].toObject();auto protocol=MediaProtocol::canonical(model["protocol"].toString()),pid=job["project"].toString();auto key=model["credential"].toString().toUtf8();need(!key.isEmpty()&&model["auth"]=="bearer","本机生成凭据尚未配置");
 auto result=job["provider_result"].toObject();
 if(result.isEmpty()&&job["external_id"].toString().isEmpty()){
  need(!job["submitted"].toBool(),"原请求结果待核对且没有任务编号，未重复扣费提交");Array refs;
  for(auto v:plan["references"].toArray()){
   auto m=v.toObject()["media"].toObject();auto file=store.mediaPath(m["id"].toString(),pid);auto bytes=readBytes(file);auto mime=QMimeDatabase().mimeTypeForFile(file).name();need(QStringList{"image/png","image/jpeg","image/webp"}.contains(mime)&&bytes.size()<=24*1024*1024,"参考图格式或大小不支持");
   refs.append(Object{{"mime",mime},{"extension",mime=="image/jpeg"?"jpg":mime.section('/',1)},{"bytes",QString::fromLatin1(bytes.toBase64())}});
  }
  if(!refs.isEmpty()&&(protocol=="legacy-image"||protocol=="legacy-video")){
   progress("上传本次生成所需参考图");auto upload=[&](const Array &items,const QUrl &url,const QByteArray &field,const Object &extra={}){auto boundary=uid("upload").toUtf8();return parse(httpRequest(url,multipart(items,boundary,field,extra),key,cancel,{},"multipart/form-data; boundary="+boundary,45000));};
   if(protocol=="legacy-image")for(int i=0;i<refs.size();++i){auto r=refs[i].toObject();auto name=uid("ref")+"."+r["extension"].toString();auto out=legacyTaskData(upload({r},QUrl("https://kieai.redpandaai.co/api/file-stream-upload"),"file",{{"uploadPath","fbw/references"},{"fileName",name}}));safeUrl(out["downloadUrl"].toString());r["providerUrl"]=out["downloadUrl"];refs[i]=r;}
   else {auto out=upload(refs,endpoint(model,"/api/ai/upload"),"files")["files"].toArray();need(out.size()==refs.size(),"参考图上传结果不完整，生成尚未提交");for(int i=0;i<refs.size();++i){auto r=refs[i].toObject();safeUrl(out[i].toObject()["url"].toString());r["providerUrl"]=out[i].toObject()["url"];refs[i]=r;}}
  }
  auto req=request(model,spec,refs);job["submitted"]=true;job["submission_id"]=uid("request");store.putJob(job);progress("提交镜头生成请求");
  try{result=interpret(model,parse(httpRequest(endpoint(model,req["path"].toString()),json(req["body"].toObject()),key,cancel,{},"application/json",360000,job["submission_id"].toString().toUtf8())));}catch(const ServiceFailure &e){if(!e.uncertain){job["submitted"]=false;store.putJob(job);}throw;}
  if(result.contains("id"))job["external_id"]=result["id"];if(hasMedia(result))job["provider_result"]=result;store.putJob(job);
 }
 QElapsedTimer wait;wait.start();
 while(!hasMedia(result)){
  need(wait.elapsed()<30*60*1000,"生成仍在运行，原任务编号已保存，可恢复查询");if(cancel&&cancel->load())throw Failure("任务已停止，本机保留原任务编号");auto id=remoteId(job["external_id"].toString());auto url=endpoint(model,protocol=="legacy-image"?"/api/v1/jobs/recordInfo":"/v1/tasks/"+id);if(protocol=="legacy-image"){QUrlQuery q;q.addQueryItem("taskId",id);url.setQuery(q);}
  try{result=interpret(model,parse(httpRequest(url,QByteArray(),key,cancel,{},"application/json",30000)),id);}catch(const ServiceFailure &e){if(!e.uncertain){job["submitted"]=false;store.putJob(job);}throw;}
  if(hasMedia(result)){job["provider_result"]=result;store.putJob(job);break;}progress("工具正在生成，等待原任务结果");for(int i=0;i<20;++i){if(cancel&&cancel->load())throw Failure("任务已停止，本机保留原任务编号");QThread::msleep(100);}
 }
 auto outputs = result["results"].toArray();
 if (outputs.isEmpty())
     outputs.append(result);
 for (int index = 0; index < outputs.size(); ++index) {
     const auto output = outputs[index].toObject();
     progress(plan["media_type"] == "video" ? "生成完成，正在下载视频并归档" : "正在下载图片并归档");
     auto bytes = output.contains("base64")
                      ? QByteArray::fromBase64(output["base64"].toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors)
                      : httpRequest(safeUrl(output["url"].toString()), QByteArray(), {}, cancel, {}, "application/octet-stream", 180000);
     need(!bytes.isEmpty(), "生成结果为空，已保存原请求信息");
     QString extension;
     if (plan["media_type"] == "image") {
         const auto image = QImage::fromData(bytes);
         need(!image.isNull(), "生成结果不是有效图片，已保存原请求信息");
         progress(QString("收到图片 %1/%2 · 实际尺寸 %3×%4").arg(index + 1).arg(outputs.size()).arg(image.width()).arg(image.height()));
         extension = bytes.startsWith("\x89PNG") ? "png" : bytes.startsWith("\xff\xd8") ? "jpg" : "webp";
     } else {
         need(bytes.mid(4, 4) == "ftyp" || bytes.startsWith(QByteArray::fromHex("1a45dfa3")), "生成结果不是支持的视频，已保存原请求信息");
         extension = bytes.mid(4, 4) == "ftyp" ? "mp4" : "webm";
     }
     save(bytes, outputs.size() == 1 ? "canvas-result." + extension : QString("canvas-result-%1.%2").arg(index + 1).arg(extension));
 }
#else
 Q_UNUSED(store);Q_UNUSED(job);Q_UNUSED(cancel);Q_UNUSED(progress);Q_UNUSED(save);throw Failure("本机私有执行器未启用");
#endif
}
void CanvasProviders::tests(Array &checks,const QString &root){
 auto test=[&](QString name,std::function<bool()> fn){try{checks.append(Object{{"name",name},{"passed",fn()}});}catch(const std::exception &e){checks.append(Object{{"name",name},{"passed",false},{"error",Access::publicText(QString::fromUtf8(e.what()))}});}};
 test("异步图片工具请求与原任务查询解析",[]{Object m{{"protocol","legacy-image"},{"model","gpt-image-2-5-flare"}};auto r=request(m,{{"prompt","test"},{"size","2K"},{"aspect_ratio","16:9"}},{});auto a=interpret(m,{{"code",200},{"data",Object{{"taskId","abc_12"},{"state","waiting"}}}});auto b=interpret(m,{{"code",200},{"data",Object{{"taskId","abc_12"},{"state","success"},{"resultJson","{\"resultUrls\":[\"https://example.com/result.png\"]}"}}}},"abc_12");return r["body"].toObject()["model"]=="gpt-image-2-5-flare-text-to-image"&&a["id"]=="abc_12"&&b.contains("url");});
 test("异步工具拒绝交叉任务结果",[]{try{interpret({{"protocol","legacy-image"}},{{"code",200},{"data",Object{{"taskId","another"}}}},"expected");return false;}catch(const Failure&){return true;}});
 test("视频工具生成参数和失败状态",[]{auto r=request({{"protocol","legacy-video"}},{{"model","video"},{"prompt","test"},{"seconds",15},{"aspect_ratio","9:16"},{"size","720p"}},{});try{interpret({{"protocol","legacy-video"}},{{"task_id","abc"},{"status","failed"}});return false;}catch(const ServiceFailure &e){return !e.uncertain&&r["body"].toObject()["duration"]==15;}});
 test("同步图片工具处理单图与空结果",[]{auto r=interpret({{"protocol","gateway-image"}},{{"data",Array{Object{{"b64_json","YWJj"}}}}});try{interpret({{"protocol","gateway-image"}},{{"data",Array{}}});return false;}catch(const Failure&){return r["base64"]=="YWJj";}});
 test("同步图片接口返回多个候选时保留全部结果",[]{auto result=interpret({{"protocol","gateway-image"}},{{"data",Array{Object{{"url","https://example.com/first.png"}},Object{{"url","https://example.com/second.png"}}}}});return result["results"].toArray().size()==2&&hasMedia(result);});
#if FBWX_DEVELOPER_BUILD
 test("资产与简笔分镜分别选择默认模型及像素参数",[&]{
  QTemporaryDir temporary;Store store(temporary.path());
  auto asset=imageModel(store,root,"asset"),board=imageModel(store,root,"storyboard");
  if(asset.isEmpty()||board.isEmpty())return false;
  Object plan{{"purpose","storyboard"},{"prompt","蓝色人物在左，橙色人物在右，绘制简笔轮廓。"},{"references",Array{}}};
  auto compiled=imagePlan(board,plan,"16:9");auto body=request(board,compiled,{})["body"].toObject();
  auto assetPlan=plan;assetPlan["purpose"]="asset";
  const auto assetBody=request(asset,imagePlan(asset,assetPlan,"1:1"),{})["body"].toObject();
  bool result=assetBody["resolution"]=="2048x2048"&&body["resolution"]=="1024x576"&&!body.contains("aspect_ratio");
  const auto overrideModel=models(root).at(1).toObject();
  store.setSetting("image-routing",{{"asset",overrideModel["id"]},{"storyboard",""}});
  return result&&imageModel(store,root,"asset")["id"]==overrideModel["id"]&&imageModel(store,root,"storyboard").isEmpty();
 });
 auto path=root+"/private/canvas-tools.pack";
 if(QFileInfo::exists(path)){auto pack=parse(Access::unprotect(readBytes(path)));auto catalog=pack["models"].toArray(),fixtures=pack["fixtures"].toArray();int count=0;bool passed=!fixtures.isEmpty();for(auto v:fixtures){auto f=v.toObject();Object model;for(auto m:catalog)if(m.toObject()["id"]==f["model_id"])model=m.toObject();try{auto actual=request(model,f["plan"].toObject(),f["references"].toArray());passed&=actual["body"]==f["expected"]&&actual["path"]==f["path"];++count;}catch(...){passed=false;}}checks.append(Object{{"name","全部尺寸与参考模式对照原画布协议"},{"passed",passed},{"cases",count}});}
#else
 Q_UNUSED(root);
#endif
}
