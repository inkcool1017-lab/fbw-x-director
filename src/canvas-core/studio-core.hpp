#pragma once
#include "creative-core.hpp"
namespace fbw {
inline json studio_error(const std::string& text){return {{"error",text}};}
inline bool studio_id(const std::string& s){return s.size()==32&&s.find_first_not_of("0123456789abcdef")==std::string::npos;}
inline json studio_contact_sheet(json doc,const json& input,const std::string& nid){
 if(!input.is_object()||!input.contains("nodes")||!input["nodes"].is_array()||input["nodes"].size()<2||input["nodes"].size()>16)return studio_error("拼图需要选择 2 至 16 张图片");
 for(const auto* key:{"width","height","columns","margin","gap"})if(!input.contains(key)||!input[key].is_number_integer())return studio_error("拼图规格无效");
 const int width=input["width"],height=input["height"],columns=input["columns"],margin=input["margin"],gap=input["gap"],count=input["nodes"].size();
 if(width<256||height<256||width>8192||height>8192||static_cast<long long>(width)*height>40000000||columns<1||columns>4||margin<0||margin>256||gap<0||gap>128)return studio_error("拼图规格超出范围");
 if(!input.contains("labels")||!input["labels"].is_boolean()||!input.contains("fit")||!input["fit"].is_string()||!std::set<std::string>{"contain","cover"}.count(input["fit"]))return studio_error("拼图填充与标注设置无效");
 if(nid.empty()||!node(doc,nid).is_null())return studio_error("拼图编号无效");
 const int rows=(count+columns-1)/columns;const double cell_width=(width-2.*margin-(columns-1)*gap)/columns,cell_height=(height-2.*margin-(rows-1)*gap)/rows,font_size=std::clamp(width*.012,12.,32.),caption=input["labels"].get<bool>()?font_size*2.2:0.;
 if(cell_width<64||cell_height-caption<64)return studio_error("图片位置过小，请减少列数、边距或间距");
 json objects=json::array(),sources=json::array();std::set<std::string> seen;double x=0,y=0;
 for(int i=0;i<count;i++){
  if(!input["nodes"][i].is_string())return studio_error("拼图图片编号无效");const auto sid=input["nodes"][i].get<std::string>();const auto source=node(doc,sid);
  if(!seen.insert(sid).second||source.is_null()||!source["data"].contains("media")||source["data"]["media"].value("kind",std::string())!="image")return studio_error("请选择当前画布中不同的已完成图片");
  x=std::max(x,source.value("x",0.));y=std::max(y,source.value("y",0.));const double left=margin+(i%columns)*(cell_width+gap),top=margin+(i/columns)*(cell_height+gap);
  objects.push_back({{"id","photo"+std::to_string(i+1)},{"type","image"},{"x",left},{"y",top},{"width",cell_width},{"height",cell_height-caption},{"media_id",source["data"]["media"]["id"]},{"source_node",sid},{"fit",input["fit"]},{"focus","center"},{"anchor","scale"}});
  if(caption>0)objects.push_back({{"id","caption"+std::to_string(i+1)},{"type","text"},{"x",left},{"y",top+cell_height-caption+font_size*.35},{"width",cell_width},{"height",caption-font_size*.35},{"text",std::to_string(i+1)+"  "+source["data"].value("name",std::string("图片"))},{"font_size",font_size},{"font_family","sans"},{"font_weight",600},{"color","#354a3b"},{"text_align","left"},{"wrap",true},{"line_height",1.2},{"anchor","scale"}});
  sources.push_back(sid);
 }
 doc["nodes"].push_back({{"id",nid},{"type","layout"},{"x",x+520},{"y",y},{"data",{{"name","拼图与分镜板"},{"layout",{{"width",width},{"height",height},{"background","#F7F8F4"},{"objects",objects}}}}}});
 for(const auto& sid:sources)doc["edges"].push_back({{"source",sid},{"target",nid},{"output","asset"},{"input","references"}});
 const auto error=validate_creative(doc);if(!error.empty())return studio_error(error);return{{"doc",doc},{"created",json::array({nid})}};
}
inline json studio_requirements(json doc){
 if(!doc.contains("production_project"))return doc;auto& brief=doc["production_project"]["brief"];
 if(doc.contains("project_memory")){auto& memory=doc["project_memory"];for(const auto& pair:std::map<std::string,std::string>{{"goal","message"},{"audience","audience"},{"preserve","preserve"},{"avoid","avoid"},{"exact_text","exact_text"}})if(memory.contains(pair.first)){if(!brief.contains(pair.second))brief[pair.second]=memory[pair.first];memory.erase(pair.first);}if(memory.contains("colors")){if(!doc.value("creative_profile",json::object()).contains("colors"))doc["creative_profile"]["colors"]=memory["colors"];memory.erase("colors");}}
 if(doc.contains("creative_profile")&&doc["creative_profile"].contains("preserve")){if(!brief.contains("preserve"))brief["preserve"]=doc["creative_profile"]["preserve"];doc["creative_profile"].erase("preserve");}return doc;
}
inline json studio_reconcile(json doc){if(!doc.contains("nodes")||!doc["nodes"].is_array())return doc;for(auto& n:doc["nodes"]){if(!n.is_object()||!n.contains("data")||!n["data"].is_object()||n.value("type",std::string())!="layout"||!n["data"].contains("layout")||!n["data"]["layout"].is_object()||!n["data"]["layout"].contains("objects")||!n["data"]["layout"]["objects"].is_array())continue;for(auto& o:n["data"]["layout"]["objects"]){if(!o.is_object()||!o.contains("source_node")||!o["source_node"].is_string())continue;const auto source=node(doc,o["source_node"].get<std::string>());if(source.is_null()){o.erase("source_node");if(!o.contains("media_id")){o["type"]="rect";o["color"]="#e5ede8";}}else if(source["data"].contains("media")&&source["data"]["media"].is_object()&&source["data"]["media"].contains("id")&&source["data"]["media"]["id"].is_string())o["media_id"]=source["data"]["media"]["id"];}}
 if(doc.contains("production_project"))for(auto& w:doc["production_project"]["works"])for(const auto& n:doc["nodes"]){const auto& d=n["data"];if(n.value("type",std::string())!="asset"||!d.contains("media")||!d["media"].is_object()||d["media"].value("kind",std::string())!=w["kind"]||w["nodes"].size()>=32||std::find(w["nodes"].begin(),w["nodes"].end(),n["id"])!=w["nodes"].end())continue;for(const auto* k:{"producer","generated_from","source_parent"})if(d.contains(k)&&d[k].is_string()&&std::find(w["nodes"].begin(),w["nodes"].end(),d[k])!=w["nodes"].end()){w["nodes"].push_back(n["id"]);break;}}
 return studio_requirements(doc);}
inline json studio_memory(json doc,const json& memory){
 if(!memory.is_object())return studio_error("项目记忆格式无效");
 const std::set<std::string> fields={"brand","audience","goal","preserve","avoid","exact_text","approved_nodes","colors"};
 for(auto it=memory.begin();it!=memory.end();++it){if(!fields.count(it.key()))return studio_error("项目记忆包含不支持的内容");
  if(it.key()=="approved_nodes"){if(!it.value().is_array()||it.value().size()>32)return studio_error("已确认素材最多 32 项");for(const auto& v:it.value())if(!v.is_string()||node(doc,v.get<std::string>()).is_null())return studio_error("已确认素材不在当前画布中");}
  else if(it.key()=="colors"){if(!it.value().is_array()||it.value().size()>8)return studio_error("项目配色最多 8 项");for(const auto& v:it.value())if(!v.is_string()||v.get<std::string>().size()!=7||v.get<std::string>()[0]!='#'||v.get<std::string>().find_first_not_of("0123456789abcdefABCDEF",1)!=std::string::npos)return studio_error("配色须使用 #RRGGBB");}
  else if(!it.value().is_string()||it.value().get<std::string>().size()>8000)return studio_error("项目记忆文字过长");
 }
 json previous=doc.value("project_memory",json::object());for(auto it=memory.begin();it!=memory.end();++it){if(doc.contains("production_project")&&std::set<std::string>{"goal","audience","preserve","avoid","exact_text"}.count(it.key()))doc["production_project"]["brief"][it.key()=="goal"?"message":it.key()]=it.value();else if(doc.contains("production_project")&&it.key()=="colors")doc["creative_profile"]["colors"]=it.value();else previous[it.key()]=it.value();}doc["project_memory"]=previous;return {{"doc",studio_requirements(doc)}};
}
inline json studio_template_capture(const json& doc,const std::string& name){
 if(name.empty()||name.size()>240)return studio_error("请输入模板名称");
 json next=doc,form=json::array(),nodes=json::array();std::set<std::string> kept;
 for(auto n:doc["nodes"]){auto& d=n["data"];const bool output=d.value("asset_role",std::string())=="result";
  for(const auto* k:{"job_id","media_job_id","generation_state","generation_progress","generation_fingerprint","generation_snapshot","generation_note","generation_updated","generation_elapsed_seconds","agent_run","creative_review"})d.erase(k);
  if(n["type"]=="asset"){d.erase("media");d["asset_role"]=output?"output_slot":"reference";if(!output)form.push_back({{"node",n["id"]},{"kind","reference"},{"label",d.value("name",std::string("参考素材"))},{"media_type",d.value("media_type",std::string("image"))}});}
  if(n["type"]=="prompt"||n["type"]=="image"||n["type"]=="video")form.push_back({{"node",n["id"]},{"kind","text"},{"label",d.value("name",std::string("创作要求"))},{"default",d.value("text",std::string())}});
  kept.insert(n["id"].get<std::string>());nodes.push_back(n);
 }
 if(nodes.empty()||form.size()>80)return studio_error("请选择含参考素材或生成步骤的画布，表单最多 80 项");
 for(auto& n:nodes){auto& d=n["data"];d.erase("edit_mask");d.erase("preserve_outside_mask");if(n["type"]=="layout")for(auto& o:d["layout"]["objects"])if(o.value("type",std::string())=="image"){bool bound=false;for(const auto& original:doc["nodes"])if(original["data"].contains("media")&&original["data"]["media"].value("id",std::string())==o.value("media_id",std::string())){o["source_node"]=original["id"];o.erase("media_id");bound=true;break;}if(!bound)return studio_error("版式中有未放入画布的素材，请先建立素材节点后保存模板");}}
 next["nodes"]=nodes;next["edges"]=json::array();for(const auto& e:doc["edges"])if(kept.count(e.value("source",std::string()))&&kept.count(e.value("target",std::string())))next["edges"].push_back(e);
 for(const auto* k:{"id","revision","agent_applied","dismissed_media_jobs"})next.erase(k);
 if(next.contains("project_memory"))next["project_memory"].erase("approved_nodes");
 if(next.contains("production_project"))for(auto& work:next["production_project"]["works"])for(const auto* key:{"selected","selection_signature","accepted_signature"})work.erase(key);
 return {{"schema","fbw-template/1"},{"name",name},{"document",next},{"form",form}};
}
inline json studio_template_apply(json doc,const json& value,const json& inputs){
 if(!value.is_object()||value.value("schema",std::string())!="fbw-template/1"||!value.contains("document")||!value.contains("form")||!value["form"].is_array()||!inputs.is_object())return studio_error("工作流模板无效");
 if(!doc["nodes"].empty())return studio_error("模板需要建立新画布，当前作品保留");
 const auto id=doc.value("id",std::string());const auto revision=doc.value("revision",0);doc=value["document"];doc["id"]=id;doc["revision"]=revision;
 for(const auto& field:value["form"]){const auto nid=field.value("node",std::string()),kind=field.value("kind",std::string());if(!inputs.contains(nid))continue;bool found=false;
  for(auto& n:doc["nodes"])if(n["id"]==nid){found=true;if(kind=="text"){if(!inputs[nid].is_string()||inputs[nid].get<std::string>().size()>16000)return studio_error("模板文字过长");n["data"]["text"]=inputs[nid];}
   else if(kind=="reference"){const auto& m=inputs[nid];if(!m.is_object()||!studio_id(m.value("id",std::string()))||m.value("kind",std::string())!=field.value("media_type",std::string("image")))return studio_error("模板素材类型不匹配");n["data"]["media"]=m;}
  }if(!found)return studio_error("模板表单与节点不匹配");
 }
 for(auto& n:doc["nodes"])if(n["type"]=="layout")for(auto& o:n["data"]["layout"]["objects"])if(o.contains("source_node")){const auto source=node(doc,o.value("source_node",std::string()));if(!source.is_null()&&source["data"].contains("media"))o["media_id"]=source["data"]["media"]["id"];}
 const auto error=validate_creative(doc);if(!error.empty())return studio_error(error);return {{"doc",doc}};
}
inline json studio_timeline(const json& doc,const json& timeline){
 if(!timeline.is_object())return studio_error("视频作品设置无效");
 for(const auto* key:{"width","height","fps"})if(!timeline.contains(key)||!timeline[key].is_number_integer())return studio_error("视频需要明确尺寸与帧率");
 const int w=timeline["width"],h=timeline["height"],fps=timeline["fps"];if(w<256||h<256||w>3840||h>3840||w*h>3840*2160||fps<12||fps>60)return studio_error("视频规格超过当前范围");
 if(!timeline.contains("clips")||!timeline["clips"].is_array()||timeline["clips"].empty()||timeline["clips"].size()>64)return studio_error("视频需要 1 至 64 个片段");
 json normalized=timeline;double duration=0,previous_seconds=0;std::set<std::string> seen;for(auto& clip:normalized["clips"]){if(!clip.is_object()||!clip.contains("node")||!clip["node"].is_string())return studio_error("片段格式无效");const auto n=node(doc,clip.value("node",std::string()));if(n.is_null()||!n["data"].contains("media")||!std::set<std::string>{"image","video"}.count(n["data"]["media"].value("kind",std::string())))return studio_error("片段需要当前画布中已完成的图片或视频");
  for(const auto* key:{"in","duration","transition","volume"})if(clip.contains(key)&&(!clip[key].is_number()||!std::isfinite(clip[key].get<double>())))return studio_error("片段时间或音量无效");
  const double volume=clip.value("volume",1.);if(volume<0||volume>1)return studio_error("片段音量须在 0 至 1 之间");clip["volume"]=volume;
  const double start=clip.value("in",0.),seconds=clip.value("duration",5.),fade=clip.value("transition",0.);if(start<0||start>7200||seconds<.1||seconds>300||fade<0||fade>std::min(2.,seconds/2))return studio_error("片段时长或过渡超出范围");
  clip["in"]=start;clip["duration"]=seconds;if(duration==0&&fade>0)return studio_error("首个片段无需淡入交叠");if(fade>previous_seconds/2)return studio_error("淡入交叠不可超过前一片段的一半");clip["transition"]=fade;clip["at"]=duration-fade;duration+=seconds-fade;previous_seconds=seconds;
 }
 if(duration>600)return studio_error("单次视频作品最长 10 分钟");
 if(normalized.contains("audio")&&!normalized["audio"].is_string())return studio_error("音轨格式无效");const auto audio=normalized.value("audio",std::string());if(!audio.empty()){const auto n=node(doc,audio);if(n.is_null()||!n["data"].contains("media")||n["data"]["media"].value("kind",std::string())!="audio")return studio_error("音轨需要当前画布中的音频素材");}
 if(normalized.contains("volume")&&(!normalized["volume"].is_number()||normalized["volume"].get<double>()<0||normalized["volume"].get<double>()>1))return studio_error("音量须在 0 至 1 之间");
 const auto subtitles=normalized.value("subtitles",json::array());if(!subtitles.is_array()||subtitles.size()>300)return studio_error("字幕最多 300 条");for(const auto& s:subtitles){if(!s.is_object()||!s.contains("start")||!s.contains("end")||!s["start"].is_number()||!s["end"].is_number()||!s.contains("text")||!s["text"].is_string()||s["text"].get<std::string>().size()>1000||!std::isfinite(s["start"].get<double>())||!std::isfinite(s["end"].get<double>())||s["start"].get<double>()<0||s["end"].get<double>()<=s["start"].get<double>()||s["end"].get<double>()>duration)return studio_error("字幕文字或时间超出作品范围");}
 normalized["duration"]=duration;normalized["audio"]=audio;normalized["volume"]=normalized.value("volume",.5);normalized["subtitles"]=subtitles;return {{"timeline",normalized}};
}
inline json studio_schedule(const json& value){
 const auto state=value.value("state",std::string());if(state=="flow_paused"||state=="flow_review"||state=="completed"||state=="stopped")return {{"action","stop"},{"delay",0}};
 if(state=="flow_advancing"){const auto lease=value.value("lease_until",0LL),time=value.value("now",0LL);return {{"action",lease<=time?"advance":"wait"},{"delay",lease<=time?50:2000}};}
 if(state=="flow_waiting")return {{"action","advance"},{"delay",4000}};
 if(state=="flow_queued")return {{"action","advance"},{"delay",50}};
 return {{"action","stop"},{"delay",0}};
}
}
