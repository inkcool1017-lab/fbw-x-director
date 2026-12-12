#pragma once
#include <string>
#include <set>
#include <cmath>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <vector>
#include <stdexcept>
#include "json.hpp"
#include "project-schema.hpp"
// Product rules shared by the native service and the hosted WebAssembly core.
namespace fbw {
using json=nlohmann::json;
inline const std::set<std::string> reference_roles={"general","subject","brand","composition","style","color","material","lighting","first_frame","last_frame"};
inline std::string validate_review(const json& r){
 if(!r.is_object()||!r.contains("summary")||!r["summary"].is_string()||r["summary"].get<std::string>().empty()||r["summary"].get<std::string>().size()>2000)return "图片检查结论无效";
 if(!r.contains("checks")||!r["checks"].is_array()||r["checks"].empty()||r["checks"].size()>8)return "图片检查须包含 1 至 8 项要求";
 for(const auto& c:r["checks"]){if(!c.is_object())return "图片检查项目无效";for(auto it=c.begin();it!=c.end();++it)if(!std::set<std::string>{"criterion","status","evidence"}.count(it.key()))return "图片检查包含不支持的字段";
  for(const auto* k:{"criterion","evidence"})if(!c.contains(k)||!c[k].is_string()||c[k].get<std::string>().empty()||c[k].get<std::string>().size()>(std::string(k)=="criterion"?240:1200))return "图片检查依据无效";
  if(!c.contains("status")||!c["status"].is_string()||!std::set<std::string>{"pass","change","unknown"}.count(c["status"].get<std::string>()))return "图片检查状态无效";
 }
 return "";
}
inline std::string validate_creative(const json& doc){
 const auto project_error=validate_project(doc);if(!project_error.empty())return project_error;
 if(doc.contains("project_memory")){const auto& m=doc["project_memory"];if(!m.is_object())return "项目记忆无效";for(auto it=m.begin();it!=m.end();++it){if(std::set<std::string>{"brand","audience","goal","preserve","avoid","exact_text"}.count(it.key())){if(!it.value().is_string()||it.value().get<std::string>().size()>8000)return "项目记忆文字无效";}else if(it.key()=="colors"){if(!it.value().is_array()||it.value().size()>8)return "项目配色无效";for(const auto& c:it.value())if(!c.is_string()||c.get<std::string>().size()!=7||c.get<std::string>()[0]!='#'||c.get<std::string>().find_first_not_of("0123456789abcdefABCDEF",1)!=std::string::npos)return "项目配色无效";}else if(it.key()=="approved_nodes"){if(!it.value().is_array()||it.value().size()>32)return "确认素材无效";for(const auto& v:it.value())if(!v.is_string())return "确认素材无效";}else return "项目记忆字段无效";}}
 if(doc.contains("creative_profile")){
  const auto& p=doc["creative_profile"];if(!p.is_object())return "项目视觉规范无效";
  for(const auto* k:{"name","direction","preserve"})if(p.contains(k)&&(!p[k].is_string()||p[k].get<std::string>().size()>4000))return "项目视觉规范文字过长";
  if(p.contains("colors")){if(!p["colors"].is_array()||p["colors"].size()>8)return "最多保存 8 个项目颜色";for(const auto& c:p["colors"]){if(!c.is_string())return "项目颜色无效";const auto s=c.get<std::string>();if(s.size()!=7||s[0]!='#'||s.find_first_not_of("0123456789abcdefABCDEF",1)!=std::string::npos)return "请使用 #RRGGBB 颜色";}}
 }
 if(!doc.contains("nodes")||!doc["nodes"].is_array()||!doc.contains("edges")||!doc["edges"].is_array())return "画布结构无效";
 for(const auto& e:doc["edges"]){
  if(e.contains("reference_roles")){if(!e["reference_roles"].is_array()||e["reference_roles"].size()>reference_roles.size())return "参考用途无效";std::set<std::string> seen;for(const auto& r:e["reference_roles"]){if(!r.is_string()||!reference_roles.count(r.get<std::string>())||!seen.insert(r.get<std::string>()).second)return "参考用途无效";}}
  if(e.contains("reference_note")&&(!e["reference_note"].is_string()||e["reference_note"].get<std::string>().size()>2000))return "参考说明过长";
 }
 for(const auto& n:doc["nodes"]){if(!n.is_object()||!n.contains("data")||!n["data"].is_object())return "节点数据无效";const auto& d=n["data"];
  if(d.contains("preserve_outside_mask")&&!d["preserve_outside_mask"].is_boolean())return "蒙版保存选项无效";if(d.contains("edit_mask")){const auto& m=d["edit_mask"];if(!m.is_object()||!m.contains("id")||!m["id"].is_string()||!m.contains("mime")||!m["mime"].is_string())return "蒙版素材无效";}
  for(const auto* k:{"preserve_requirements","variant_note"})if(d.contains(k)&&(!d[k].is_string()||d[k].get<std::string>().size()>4000))return "创作说明过长";
  if(d.contains("creative_review")){const auto error=validate_review(d["creative_review"]);if(!error.empty())return error;const auto& r=d["creative_review"];if(!r.contains("based_on_media")||!r["based_on_media"].is_string()||r["based_on_media"].get<std::string>().size()!=32||r["based_on_media"].get<std::string>().find_first_not_of("0123456789abcdef")!=std::string::npos)return "图片检查来源无效";}
  if(d.contains("variant_status")&&(!d["variant_status"].is_string()||!std::set<std::string>{"draft","review","selected","archived"}.count(d["variant_status"].get<std::string>())))return "方案状态无效";
  if(n.value("type","")=="layout"){
   if(!d.contains("layout")||!d["layout"].is_object())return "版式数据无效";const auto& l=d["layout"];
   for(const auto* k:{"width","height"})if(!l.contains(k)||!l[k].is_number_integer()||l[k].get<int>()<64||l[k].get<int>()>8192)return "版式尺寸须在 64 至 8192 像素之间";
   if(!l.contains("objects")||!l["objects"].is_array()||l["objects"].size()>200)return "版式最多包含 200 个对象";
   std::set<std::string> ids;
   const auto color=[](const json& v){if(!v.is_string())return false;const auto s=v.get<std::string>();return s=="transparent"||(s.size()==7&&s[0]=='#'&&s.find_first_not_of("0123456789abcdefABCDEF",1)==std::string::npos);};
   if(l.contains("background")&&!color(l["background"]))return "版式背景色无效";
   for(const auto& o:l["objects"]){if(!o.is_object()||!o.contains("id")||!o["id"].is_string()||!ids.insert(o["id"].get<std::string>()).second)return "版式对象编号无效";const auto type=o.value("type","");if(type!="text"&&type!="image"&&type!="rect")return "版式对象类型无效";
    for(const auto* k:{"x","y","width","height"})if(!o.contains(k)||!o[k].is_number()||!std::isfinite(o[k].get<double>())||std::abs(o[k].get<double>())>32768)return "版式对象位置或尺寸无效";
    if(o["width"].get<double>()<=0||o["height"].get<double>()<=0)return "版式对象尺寸必须大于零";
    if(o.contains("color")&&!color(o["color"]))return "版式对象颜色无效";
    if(o.contains("locked")&&!o["locked"].is_boolean())return "对象锁定状态无效";
    if(o.contains("anchor")&&(!o["anchor"].is_string()||!std::set<std::string>{"scale","top-left","top-right","bottom-left","bottom-right","center","fill"}.count(o["anchor"].get<std::string>())))return "尺寸适配规则无效";
    if(o.contains("fit")&&(!o["fit"].is_string()||!std::set<std::string>{"contain","cover"}.count(o["fit"].get<std::string>())))return "图片填充方式无效";
    if(o.contains("focus")&&(!o["focus"].is_string()||!std::set<std::string>{"center","top","bottom","left","right"}.count(o["focus"].get<std::string>())))return "图片裁切位置无效";
    if(type=="text"){if(!o.contains("text")||!o["text"].is_string()||o["text"].get<std::string>().size()>8000)return "版式文字过长";if(!o.contains("font_size")||!o["font_size"].is_number()||!std::isfinite(o["font_size"].get<double>())||o["font_size"].get<double>()<6||o["font_size"].get<double>()>1024)return "版式字号无效";
     if(o.contains("font_weight")&&(!o["font_weight"].is_number_integer()||o["font_weight"].get<int>()<100||o["font_weight"].get<int>()>900))return "字重无效";
     if(o.contains("text_align")&&(!o["text_align"].is_string()||!std::set<std::string>{"left","center","right"}.count(o["text_align"].get<std::string>())))return "文字对齐方式无效";
     if(o.contains("font_family")&&(!o["font_family"].is_string()||!std::set<std::string>{"sans","serif","mono"}.count(o["font_family"].get<std::string>())))return "字体类别无效";
     for(const auto* k:{"line_height","letter_spacing"})if(o.contains(k)&&(!o[k].is_number()||!std::isfinite(o[k].get<double>())||o[k].get<double>()<(std::string(k)=="line_height"?0.8:-10)||o[k].get<double>()>(std::string(k)=="line_height"?3:100)))return std::string(k)=="line_height"?"行高须为字号的 0.8 至 3 倍，不能填写像素值":"字距须在 -10 至 100 像素之间";
     if(o.contains("wrap")&&!o["wrap"].is_boolean())return "文字换行设置无效";}
    if(o.contains("source_node")&&(!o["source_node"].is_string()||!std::any_of(doc["nodes"].begin(),doc["nodes"].end(),[&](const json& n){return n["id"]==o["source_node"];})))return "版式素材节点不存在";
    if(type=="image"&&(o.contains("media_id")||!o.contains("source_node"))&&(!o.contains("media_id")||!o["media_id"].is_string()||o["media_id"].get<std::string>().size()!=32||o["media_id"].get<std::string>().find_first_not_of("0123456789abcdef")!=std::string::npos))return "版式图片引用无效";
   }
  }
 }
 return "";
}
inline json node(const json& doc,const std::string& id){for(const auto& n:doc.at("nodes"))if(n.value("id","")==id)return n;return nullptr;}
inline json reference_bindings(const json& doc,const std::string& id){
 json result=json::array();std::set<std::string> seen;const auto collect=[&](const std::string& target){for(const auto& e:doc.at("edges")){if(e.value("target","")!=target)continue;auto n=node(doc,e.value("source",""));if(n.is_null()||n.value("type","")!="asset")continue;
  const auto key=e.value("source","")+":"+target;if(!seen.insert(key).second)continue;
  result.push_back({{"node",n["id"]},{"via",target},{"name",n["data"].value("name",std::string("参考素材"))},{"media",n["data"].value("media",json::object())},{"roles",e.value("reference_roles",json::array({"general"}))},{"note",e.value("reference_note",std::string())}});
 }};collect(id);for(const auto& e:doc.at("edges"))if(e.value("target","")==id){auto n=node(doc,e.value("source",""));if(!n.is_null()&&n.value("type","")=="prompt")collect(n.value("id",""));}return result;
}
inline json generation_snapshot(const json& doc,const std::string& id){
 auto n=node(doc,id);if(n.is_null())return nullptr;json settings=json::object();
 for(const auto* k:{"text","description","provider_model","generation_mode","preset","size","aspect_ratio","output_format","seconds","preserve_requirements","layout","edit_mask","preserve_outside_mask"})if(n["data"].contains(k))settings[k]=n["data"][k];
 json prompts=json::array();for(const auto& e:doc.at("edges"))if(e.value("target","")==id){auto p=node(doc,e.value("source",""));if(!p.is_null()&&p.value("type","")=="prompt")prompts.push_back({{"text",p["data"].value("text",std::string())},{"preserve",p["data"].value("preserve_requirements",std::string())}});}
 json snapshot={{"type",n.value("type","")},{"settings",settings},{"prompts",prompts},{"references",reference_bindings(doc,id)},{"profile",doc.value("creative_profile",json::object())},{"memory",doc.value("project_memory",json::object())}};
 if(doc.contains("production_project")){snapshot["brief"]=doc["production_project"]["brief"];if(n["type"]=="image"||n["type"]=="video")snapshot["brief"].erase("exact_text");}return snapshot;
}
inline std::string fingerprint(const json& value){unsigned long long hash=14695981039346656037ull;for(unsigned char c:value.dump()){hash^=c;hash*=1099511628211ull;}std::ostringstream out;out<<std::hex<<std::setw(16)<<std::setfill('0')<<hash;return out.str();} // Change detection, not a security hash.
inline json branch(json doc,const std::string& from,const std::string& new_id){
 auto original=node(doc,from);if(original.is_null())return {{"error","请选择要建立分支的作品"}};
 if(original.value("type","")=="asset"&&original["data"].contains("generated_from")){auto source=node(doc,original["data"].value("generated_from",std::string()));if(!source.is_null())original=source;}
 const auto source_id=original.value("id","");json copied=original;copied["id"]=new_id;copied["x"]=original.value("x",0.0)+original.value("width",360.0)+80;copied["y"]=original.value("y",0.0);
 auto& d=copied["data"];for(const auto* k:{"job_id","media_job_id","generation_state","generation_progress","generation_note","generation_elapsed","generation_fingerprint","generation_snapshot","generated_from"})d.erase(k);
 if(original.value("type","")=="image"||original.value("type","")=="video")d.erase("media");
 auto family=original["data"].value("variant_family",source_id);d["variant_family"]=family;d["variant_parent"]=from;d["variant_status"]="draft";d["name"]=original["data"].value("name",std::string("创作"))+" · 新方案";
 for(auto& n:doc["nodes"])if(n.value("id","")==source_id){n["data"]["variant_family"]=family;if(!n["data"].contains("variant_status"))n["data"]["variant_status"]="draft";}
 json incoming=json::array();for(const auto& e:doc["edges"])if(e.value("target","")==source_id){auto copy=e;copy["target"]=new_id;incoming.push_back(copy);}for(const auto& e:incoming)doc["edges"].push_back(e);doc["nodes"].push_back(copied);
 return {{"doc",doc},{"node_id",new_id}};
}
inline std::string xml(const std::string& s){std::string out;for(char c:s){switch(c){case '&':out+="&amp;";break;case '<':out+="&lt;";break;case '>':out+="&gt;";break;case '"':out+="&quot;";break;case '\'':out+="&apos;";break;default:if(static_cast<unsigned char>(c)>=32||c=='\n'||c=='\t')out+=c;}}return out;}
inline std::vector<std::string> text_lines(const json& o){
 if(o.contains("measured_lines")&&o["measured_lines"].is_array()){std::vector<std::string> measured;std::string joined;bool valid=true;for(const auto& value:o["measured_lines"]){if(!value.is_string()){valid=false;break;}const auto line=value.get<std::string>();measured.push_back(line);joined+=line;}auto text=o.value("text",std::string());text.erase(std::remove(text.begin(),text.end(),'\r'),text.end());text.erase(std::remove(text.begin(),text.end(),'\n'),text.end());if(valid&&joined==text&&!measured.empty())return measured;}
 const auto text=o.value("text",std::string());std::vector<std::string> lines;std::string line;double used=0;
 const double size=o.value("font_size",24.),width=o.value("width",200.),spacing=o.value("letter_spacing",0.);const bool wrap=o.value("wrap",false);
 for(size_t i=0;i<text.size();){const unsigned char c=text[i];const size_t length=std::min(text.size()-i,size_t(c<128?1:c<224?2:c<240?3:4));const auto glyph=text.substr(i,length);i+=length;
  if(c=='\n'){lines.push_back(line);line.clear();used=0;continue;}if(c=='\r')continue;
  const double advance=size*(c>=128?1:c==' '?0.33:0.6)+spacing;
  if(wrap&&!line.empty()&&used+advance>width){lines.push_back(line);line.clear();used=0;}line+=glyph;used+=advance;
 }lines.push_back(line);return lines;
}
template<class Resolver> inline std::string layout_svg(const json& l,Resolver resolve){
 std::ostringstream svg;const int width=l.at("width"),height=l.at("height");svg<<"<svg xmlns=\"http://www.w3.org/2000/svg\" width=\""<<width<<"\" height=\""<<height<<"\" viewBox=\"0 0 "<<width<<" "<<height<<"\">";
 svg<<"<rect width=\"100%\" height=\"100%\" fill=\""<<xml(l.value("background",std::string("#ffffff")))<<"\"/>";
 for(const auto& o:l.at("objects")){const auto type=o.value("type","");const double x=o.at("x"),y=o.at("y"),w=o.at("width"),h=o.at("height");
  if(type=="rect")svg<<"<rect x=\""<<x<<"\" y=\""<<y<<"\" width=\""<<w<<"\" height=\""<<h<<"\" fill=\""<<xml(o.value("color",std::string("#dceae0")))<<"\"/>";
  else if(type=="image"&&!o.contains("media_id")){svg<<"<rect x=\""<<x<<"\" y=\""<<y<<"\" width=\""<<w<<"\" height=\""<<h<<"\" fill=\"#e5ede8\"/>";}
  else if(type=="image"){const auto f=o.value("focus",std::string("center"));svg<<"<image x=\""<<x<<"\" y=\""<<y<<"\" width=\""<<w<<"\" height=\""<<h<<"\" preserveAspectRatio=\""<<(f=="top"?"xMidYMin":f=="bottom"?"xMidYMax":f=="left"?"xMinYMid":f=="right"?"xMaxYMid":"xMidYMid")<<" "<<(o.value("fit",std::string("contain"))=="cover"?"slice":"meet")<<"\" href=\""<<xml(resolve(o.at("media_id").template get<std::string>()))<<"\"/>";}
  else if(type=="text"){const double size=o.at("font_size");const auto align=o.value("text_align",std::string("left"));const int weight=o.value("font_weight",700);svg<<"<svg x=\""<<x<<"\" y=\""<<y<<"\" width=\""<<w<<"\" height=\""<<h<<"\" overflow=\"hidden\"><text font-family=\"Arial,Microsoft YaHei,sans-serif\" font-size=\""<<size<<"\" font-weight=\""<<std::clamp(weight,100,900)<<"\" fill=\""<<xml(o.value("color",std::string("#263b35")))<<"\" text-anchor=\""<<(align=="center"?"middle":align=="right"?"end":"start")<<"\">";
   // System font choices require no external font requests or uploaded font files.
   svg<<"<tspan font-family=\""<<(o.value("font_family",std::string("sans"))=="serif"?"Georgia,SimSun,serif":o.value("font_family",std::string("sans"))=="mono"?"Consolas,monospace":"Arial,Microsoft YaHei,sans-serif")<<"\" letter-spacing=\""<<o.value("letter_spacing",0.)<<"\">";
   int index=0;for(const auto& line:text_lines(o))svg<<"<tspan x=\""<<(align=="center"?w/2:align=="right"?w:0)<<"\" y=\""<<size*(1+o.value("line_height",1.3)*index++)<<"\">"<<xml(line)<<"</tspan>";svg<<"</tspan></text></svg>";
  }
  if(svg.tellp()>32*1024*1024){
#ifdef FBW_NO_EXCEPTIONS
   return "";
#else
   throw std::runtime_error("版式导出过大，请减少图片或尺寸");
#endif
  }
 }
 svg<<"</svg>";return svg.str();
}
}
