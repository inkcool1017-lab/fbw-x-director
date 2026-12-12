#pragma once
#include "creative-core.hpp"
namespace fbw {
inline json image_recipe(json doc,const json& req){
 const auto source=req.value("source",std::string()),nid=req.value("node_id",std::string()),kind=req.value("recipe",std::string());const auto n=node(doc,source);
 if(n.is_null()||!n["data"].contains("media")||n["data"]["media"].value("kind",std::string())!="image")return {{"error","先选择已就绪的图片"}};
 if(nid.empty()||nid.size()>80||!node(doc,nid).is_null()||doc["nodes"].size()>=1000)return {{"error","编辑节点无法建立"}};
 const auto options=req.value("options",json::object());if(!options.is_object())return {{"error","编辑参数无效"}};
 std::string prompt="根据参考图编辑，保持主体身份、产品结构和品牌细节。",name;
 if(kind=="view"){
  if(!options.contains("yaw")||!options["yaw"].is_number_integer()||!options.contains("pitch")||!options["pitch"].is_number_integer())return {{"error","视角参数无效"}};
  const int yaw=options["yaw"],pitch=options["pitch"];const auto shot=options.value("shot",std::string("medium"));if(yaw < -180||yaw>180||pitch < -80||pitch>80||!std::set<std::string>{"wide","medium","close"}.count(shot))return {{"error","视角参数超出范围"}};
  name="视角调整";prompt+="调整相机视角：水平环绕 "+std::to_string(yaw)+" 度，垂直俯仰 "+std::to_string(pitch)+" 度，景别为"+(shot=="wide"?std::string("全景"):shot=="close"?std::string("近景"):std::string("中景"))+"。重新构建合理透视、遮挡与背景，保持主体比例一致。";
 }else if(kind=="lighting"){
  const auto direction=options.value("direction",std::string("left")),color=options.value("color",std::string("#fff4df"));if(!std::set<std::string>{"left","right","front","back","top"}.count(direction)||color.size()!=7||color[0]!='#'||color.substr(1).find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos||!options.contains("intensity")||!options["intensity"].is_number()||!options.contains("rim")||!options["rim"].is_boolean())return {{"error","打光参数无效"}};
  const double intensity=options["intensity"];if(!std::isfinite(intensity)||intensity<.3||intensity>2)return {{"error","光照强度须在 0.3 至 2 之间"}};
  const auto label=direction=="right"?"右侧":direction=="front"?"正面":direction=="back"?"后方":direction=="top"?"顶部":"左侧";
  name="AI 打光";prompt+="重新设计真实光照：主光来自"+std::string(label)+"，颜色为 "+color+"，相对强度 "+std::to_string(intensity)+"。"+(options["rim"].get<bool>()?"加入自然轮廓光。":"不额外添加轮廓光。")+"更新表面反射、明暗和投影，保留真实材质与原构图。";
 }else if(kind=="portrait"){
  const auto strength=options.value("strength",std::string("light")),mood=options.value("mood",std::string("original"));if(!std::set<std::string>{"light","medium","strong"}.count(strength)||!std::set<std::string>{"original","smile","calm","serious"}.count(mood))return {{"error","人像参数无效"}};
  name="人像修饰";prompt+="修饰人像质感，强度为"+std::string(strength=="light"?"轻度":strength=="medium"?"中度":"较强")+"，保留皮肤纹理、五官比例和人物辨识度，避免塑料皮肤和过度磨皮。";if(mood!="original")prompt+="表情调整为"+std::string(mood=="smile"?"自然微笑":mood=="calm"?"平静放松":"认真坚定")+"。";
 }else if(kind=="background"){
  const auto text=options.value("background",std::string());if(text.empty()||text.size()>6000)return {{"error","请填写背景要求"}};name="更换背景";prompt+="更换背景为："+text+"。保留主体的结构、图案和比例，让接触阴影、透视与环境光自然一致。";
 }else return {{"error","此编辑方式尚未开放"}};
 const auto extra=req.value("extra",std::string());if(extra.size()>6000)return {{"error","补充要求过长"}};if(!extra.empty())prompt+="补充要求："+extra;
 const auto model=req.value("model",json::object());if(!model.is_object()||!model.contains("id")||!model["id"].is_string())return {{"error","图片模型无效"}};
 double x=n.value("x",120.)+500,y=n.value("y",120.);for(int i=0;i<1000;i++){bool overlap=false;for(const auto& item:doc["nodes"])if(std::abs(item.value("x",0.)-x)<430&&std::abs(item.value("y",0.)-y)<450){overlap=true;break;}if(!overlap)break;y+=500;}
 json data={{"name",name},{"text",prompt},{"provider_model",model["id"]},{"preset",req.value("preset",std::string())},{"output_format","provider"},{"generation_mode","image"},{"source_parent",source},{"image_recipe",{{"kind",kind},{"options",options}}}};
 doc["nodes"].push_back({{"id",nid},{"type","image"},{"x",x},{"y",y},{"data",data}});doc["edges"].push_back({{"source",source},{"target",nid},{"output",n.value("type",std::string())=="image"?"result":"asset"},{"input","references"}});
 const auto error=validate_creative(doc);if(!error.empty())return {{"error",error}};return {{"doc",doc},{"created",json::array({nid})},{"prompt",prompt}};
}
inline json reuse_media(json doc,const json& req){
 const auto items=req.value("items",json::array());const auto target=req.value("target",std::string()),parent=req.value("source_parent",std::string());
 if(!items.is_array()||items.empty()||items.size()>25||(!target.empty()&&items.size()!=1))return {{"error","素材引用参数无效"}};
 if(!parent.empty()&&node(doc,parent).is_null())return {{"error","原素材节点已变化"}};
 if(!req.contains("x")||!req["x"].is_number()||!req.contains("y")||!req["y"].is_number())return {{"error","素材位置无效"}};
 const double sx=req["x"],sy=req["y"];if(!std::isfinite(sx)||!std::isfinite(sy)||std::abs(sx)>1e6||std::abs(sy)>1e6)return {{"error","素材位置无效"}};
 if(target.empty()&&doc["nodes"].size()+items.size()>1000)return {{"error","画布已满，请新建画布"}};
 json created=json::array();int index=0;
 for(const auto& item:items){
  if(!item.is_object()||!item.contains("media")||!item["media"].is_object()||!item.contains("node_id")||!item["node_id"].is_string()||!item.contains("name")||!item["name"].is_string())return {{"error","素材内容无效"}};
  const auto& media=item["media"];const auto kind=media.value("kind",std::string()),mid=media.value("id",std::string());
  if(mid.size()!=32||mid.find_first_not_of("0123456789abcdef")!=std::string::npos||!std::set<std::string>{"image","video","audio"}.count(kind))return {{"error","素材类型无效"}};
  if(!target.empty()){
   bool found=false;for(auto& n:doc["nodes"])if(n["id"]==target){if(n.value("type",std::string())!="asset"||n["data"].value("media_type",kind)!=kind)return {{"error","所选节点不能接收这种素材"}};const bool had_media=n["data"].contains("media");n["data"]["media"]=media;n["data"]["reuse_request"]=req.value("request_key",std::string());if(!n["data"].contains("name")||!had_media)n["data"]["name"]=item["name"];found=true;break;}if(!found)return {{"error","参考节点已删除"}};created.push_back(target);
  }else{
   const auto nid=item["node_id"].get<std::string>();if(nid.empty()||nid.size()>80||!node(doc,nid).is_null())return {{"error","素材节点编号重复"}};
   double x=sx+(index%5)*460,y=sy+(index/5)*500;bool occupied=true;for(int attempt=0;attempt<1000&&occupied;attempt++){occupied=false;for(const auto& n:doc["nodes"])if(std::abs(n.value("x",0.)-x)<430&&std::abs(n.value("y",0.)-y)<460){occupied=true;break;}if(occupied){x+=460;if(x>20000){x=120;y+=500;}}}if(occupied||std::abs(y)>1e6)return {{"error","请在空白位置添加素材"}};
   json data={{"name",item["name"]},{"asset_role","reference"},{"media_type",kind},{"category","other"},{"media",media},{"reuse_request",req.value("request_key",std::string())}};if(!parent.empty())data["source_parent"]=parent;
   doc["nodes"].push_back({{"id",nid},{"type","asset"},{"x",x},{"y",y},{"data",data}});created.push_back(nid);
  }index++;
 }
 const auto error=validate_creative(doc);if(!error.empty())return {{"error",error}};return {{"doc",doc},{"created",created}};
}
inline json resize_layout(json l,int width,int height){
 if(width<64||height<64||width>8192||height>8192)return {{"error","尺寸须在 64 至 8192 像素之间"}};
 const double ow=l.at("width"),oh=l.at("height"),s=std::min(width/ow,height/oh),dx=(width-ow*s)/2,dy=(height-oh*s)/2;
 for(auto& o:l["objects"]){const double x=o.at("x"),y=o.at("y"),w=o.at("width"),h=o.at("height");const auto a=o.value("anchor",std::string("scale"));
  o["width"]=std::max(1.,std::round(w*s));o["height"]=std::max(1.,std::round(h*s));o["x"]=std::round(x*s+dx);o["y"]=std::round(y*s+dy);
  if(a=="fill"){o["x"]=0;o["y"]=0;o["width"]=width;o["height"]=height;}
  else if(a!="scale") {o["x"]=a.find("right")!=std::string::npos?width-(ow-x-w)*s-w*s:a.find("center")!=std::string::npos?width/2+(x+w/2-ow/2)*s-w*s/2:x*s;o["y"]=a.find("bottom")!=std::string::npos?height-(oh-y-h)*s-h*s:a=="center"?height/2+(y+h/2-oh/2)*s-h*s/2:y*s;}
  if(o.value("type","")=="text")o["font_size"]=std::clamp(o.at("font_size").get<double>()*s,6.,1024.);
 }l["width"]=width;l["height"]=height;return {{"layout",l}};
}
inline json delivery_check(const json& doc){
 json issues=json::array();int layouts=0;
 const auto add=[&](const json& n,const json& o,const std::string& code,const std::string& message){json issue={{"node",n["id"]},{"code",code},{"severity","warning"},{"message",message}};if(o.is_object()&&o.contains("id"))issue["object"]=o["id"];issues.push_back(issue);};
 for(const auto& n:doc["nodes"]){const auto& d=n["data"];
  if(n.value("type","")=="layout"){
   layouts++;const auto& l=d["layout"];
   for(const auto& o:l["objects"]){
    const double x=o["x"],y=o["y"],w=o["width"],h=o["height"];
    if(x<0||y<0||x+w>l["width"].get<double>()+1||y+h>l["height"].get<double>()+1)add(n,o,"outside_canvas","对象超出画板，导出时会被裁切");
    if(o.value("type","")=="text"){
     if(o.value("text","").find_first_not_of(" \t\r\n")==std::string::npos)add(n,o,"empty_text","有未填写的文字框");
     if(text_lines(o).size()*o.value("font_size",24.)*o.value("line_height",1.3)>h)add(n,o,"text_height","文字可能超出文字框，请检查换行与高度");
     if(!o.value("wrap",false)){auto wrapped=o;wrapped["wrap"]=true;const auto lines=text_lines(wrapped);if(lines.size()>text_lines(o).size())add(n,o,"text_width","文字可能超出文字框宽度，请检查字号或开启换行");}
    }
   }
  }
  if(d.contains("media")&&!d["media"].contains("id"))add(n,json(),"missing_media","作品缺少素材文件");
 }
 return {{"issues",issues},{"checked_layouts",layouts},{"price_known",false},{"note","文字边界为估算，请结合预览核对；不替代版权、内容与印刷色彩审核；当前导出为 RGB"}};
}
inline json starter(json doc,const std::string& kind,const std::string& prefix){
 if(!std::set<std::string>{"poster","social","illustration","video"}.count(kind))return {{"error","创作起点不存在"}};
 const bool video=kind=="video";const auto prompt=kind=="poster"?"为产品制作主视觉。保持产品外形与比例，背景简洁，留出标题和品牌标识的空间。":kind=="social"?"为同一主题设计社交媒体主视觉。主体清楚，构图便于方形、竖版与故事尺寸适配；精确文字在版式里添加。":kind=="illustration"?"围绕一个主题探索插画方向。明确主体、配色、笔触与氛围；先做一张，再保留原稿建立新方案。":"根据产品参考图制作短视频。明确主体动作、镜头运动与光线，保持产品外形；不要自动添加字幕。";
 if(doc["nodes"].empty()&&doc.value("name",std::string())=="未命名创作")doc["name"]=kind=="poster"?"品牌海报":kind=="social"?"社交媒体主视觉":kind=="illustration"?"插画探索":"产品短视频";
 double x=100,y=100;for(const auto& n:doc["nodes"])x=std::max(x,n.value("x",0.)+480);if(x>20000)x=100;
 json additions=json::array({{{"id",prefix+"ref"},{"type","asset"},{"x",x},{"y",y},{"data",{{"name",video?"上传产品 / 首帧":"上传参考素材"},{"asset_role","reference"},{"media_type","image"}}}},{{"id",prefix+"generate"},{"type",video?"video":"image"},{"x",x+480},{"y",y},{"data",{{"name",video?"产品短视频":"主视觉"},{"text",prompt},{"generation_mode","auto"}}}}});
 if(doc["nodes"].size()+additions.size()>1000)return {{"error","画布已满，请使用新画布"}};
 for(const auto& n:additions)doc["nodes"].push_back(n);
 doc["edges"].push_back({{"source",prefix+"ref"},{"target",prefix+"generate"},{"output","asset"},{"input","references"},{"reference_roles",json::array({video?"first_frame":"subject"})}});
 auto project=doc.value("production_project",json{{"schema","fbw-project/1"},{"brief",json::object()},{"works",json::array()}});const auto wid=prefix+"work";
 project["works"].push_back({{"id",wid},{"name",video?"产品短视频":"主视觉"},{"kind",video?"video":"image"},{"depends_on",json::array()},{"nodes",json::array({prefix+"generate"})}});
 if(kind=="poster"||kind=="social"){const json sizes=kind=="poster"?json::array({json{{"width",1080},{"height",1350},{"name","主海报"}}}):json::array({json{{"width",1080},{"height",1080},{"name","方形社交图"}},json{{"width",1080},{"height",1350},{"name","竖版社交图"}},json{{"width",1080},{"height",1920},{"name","故事尺寸"}}});int i=0;for(const auto& size:sizes)project["works"].push_back({{"id",prefix+"size"+std::to_string(i++)},{"name",size["name"]},{"kind","layout"},{"width",size["width"]},{"height",size["height"]},{"depends_on",json::array({wid})},{"nodes",json::array()}});}
 doc["production_project"]=project;const auto error=validate_project(doc);if(!error.empty())return {{"error",error}};
 return {{"doc",doc},{"node_id",prefix+"generate"}};
}
}
