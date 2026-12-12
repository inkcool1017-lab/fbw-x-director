#pragma once
#include "json.hpp"
#include <set>
#include <string>
#include <functional>
#include <map>
#include <algorithm>
#include <cmath>
namespace fbw {
using json=nlohmann::json;
inline bool project_id(const json& v){return v.is_string()&&!v.get<std::string>().empty()&&v.get<std::string>().size()<=80&&v.get<std::string>().find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos;}
inline std::string validate_project(const json& doc){
 if(!doc.contains("production_project"))return "";
 const auto& p=doc["production_project"];if(!p.is_object()||p.value("schema",json())!="fbw-project/1"||!p.contains("brief")||!p["brief"].is_object()||!p.contains("works")||!p["works"].is_array()||p["works"].size()>40)return "创作项目结构无效";
 for(auto it=p.begin();it!=p.end();++it)if(!std::set<std::string>{"schema","brief","works"}.count(it.key()))return "创作项目包含不支持的字段";
 for(auto it=p["brief"].begin();it!=p["brief"].end();++it)if(!std::set<std::string>{"audience","purpose","message","preserve","avoid","exact_text"}.count(it.key())||!it.value().is_string()||it.value().get<std::string>().size()>8000)return "创作要求字段无效或过长";
 std::set<std::string> ids;
 for(const auto& w:p["works"]){if(!w.is_object()||!w.contains("id")||!project_id(w["id"])||!ids.insert(w["id"].get<std::string>()).second)return "交付物编号无效或重复";
  const std::set<std::string> fields={"id","name","kind","width","height","seconds","purpose","depends_on","nodes","selected","selection_signature","accepted_signature"};for(auto it=w.begin();it!=w.end();++it)if(!fields.count(it.key()))return "交付物包含不支持的字段";
  if(!w.contains("name")||!w["name"].is_string()||w["name"].get<std::string>().empty()||w["name"].get<std::string>().size()>240||!w.contains("kind")||!w["kind"].is_string()||!std::set<std::string>{"image","layout","video"}.count(w["kind"].get<std::string>()))return "交付物名称或类型无效";
  if(w.contains("purpose")&&(!w["purpose"].is_string()||w["purpose"].get<std::string>().size()>1000))return "交付物用途过长";
  for(const auto* k:{"width","height"})if(w.contains(k)&&(!w[k].is_number_integer()||w[k].get<double>()<64||w[k].get<double>()>8192))return "交付尺寸须在 64 至 8192 像素之间";
  if(w.contains("seconds")&&(!w["seconds"].is_number()||!std::isfinite(w["seconds"].get<double>())||w["seconds"].get<double>()<=0||w["seconds"].get<double>()>600))return "交付视频时长无效";
  for(const auto* k:{"depends_on","nodes"}){if(!w.contains(k)||!w[k].is_array()||w[k].size()>(std::string(k)=="nodes"?32:40))return "作品关系无效";std::set<std::string> seen;for(const auto& v:w[k])if(!project_id(v)||!seen.insert(v.get<std::string>()).second)return "作品关系包含重复或无效编号";}
  for(const auto* k:{"selected","selection_signature","accepted_signature"})if(w.contains(k)&&(!w[k].is_string()||w[k].get<std::string>().size()>80))return "作品确认记录无效";
  if(w.contains("selected")&&!w["selected"].get<std::string>().empty()&&std::find(w["nodes"].begin(),w["nodes"].end(),w["selected"])==w["nodes"].end())return "选定版本不属于这件作品";
 }
 std::map<std::string,int> visit;std::function<bool(const std::string&)> cyclic=[&](const std::string& id){if(visit[id]==1)return true;if(visit[id]==2)return false;visit[id]=1;for(const auto& w:p["works"])if(w["id"]==id)for(const auto& dep:w["depends_on"]){const auto d=dep.get<std::string>();if(!ids.count(d)||cyclic(d))return true;}visit[id]=2;return false;};for(const auto& id:ids)if(cyclic(id))return "交付依赖包含循环或不存在的作品";
 return "";
}
}
