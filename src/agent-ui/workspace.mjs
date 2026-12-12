import {existsSync,readFileSync} from 'node:fs';
import {rename,writeFile,rm} from 'node:fs/promises';
import {randomUUID} from 'node:crypto';
import path from 'node:path';
import directory from './model-catalog.json' with {type:'json'};
import {mountDeliveries,recentDeliveries} from './deliveries.mjs';

// This is the product's public directory, not a dump of upstream routing data.
export const models=directory.models;
const byId=new Map(models.map(model=>[model.id,model]));
const knownCategories=new Set(models.map(model=>model.category));
const preferencesPath=()=>path.join(process.env.DSH_HOME,'model-selection.json');
export function preferences() {
  let saved;
  try {saved=JSON.parse(readFileSync(preferencesPath(),'utf8'));}
  catch(error) {if(error.code==='ENOENT') return {};throw Error('模型偏好无法读取');}
  return Object.fromEntries(Object.entries(saved).filter(([category,id])=>byId.get(id)?.category===category));
}
let writes=Promise.resolve();
function saveChoice(category,id) {
  const update=writes.then(async()=>{
    const value=preferences();
    if(id===null) delete value[category];else value[category]=id;
    const dest=preferencesPath(),temp=dest+'.'+randomUUID()+'.tmp';
    try {await writeFile(temp,JSON.stringify(value),{flag:'wx',mode:0o600});await rename(temp,dest);}
    finally {await rm(temp,{force:true});}
    return value;
  });
  writes=update.catch(()=>{});
  return update;
}
export function modelForTask(category,requested) {
  if(!knownCategories.has(category)) throw Error('未知任务类型');
  const id=requested||preferences()[category];
  if(!id) return {mode:'automatic',category};
  const model=byId.get(id);
  if(!model||model.category!==category) throw Error('所选型号与此类任务不匹配');
  return {mode:requested?'requested':'preferred',model};
}
export function productInstructions() {
  let choices;
  try {choices=Object.entries(preferences()).map(([key,id])=>key+' = '+byId.get(id).name+' ('+id+')').join(', ');}
  catch {choices='暂时无法读取，执行前用 resolve_task_model 核对';}
  const encoder=path.resolve(path.dirname(process.execPath),'..','..','tools','ffmpeg.exe');
  const mediaHint=existsSync(encoder)?'随安装包提供的本地媒体工具为 '+encoder+'。如导演导出无法启动媒体处理器，使用本地交付技能核对已有镜头和剪辑要求，并在工作区直接调用该工具恢复导出。':'';
  return '你在 FBW-X Agent 工作区为用户执行任务。导演台是影视制作功能。用用户的语言说明实际进展。'+
    '涉及制作时使用本次明确指定的型号和版本，否则按此账号的任务模型偏好选择。当前偏好：'+(choices||'自动')+'。'+
    '模型目录仅用于选型。调用已接入的执行工具，根据实际回执报告提交、失败或完成。'+
    '批量制作须逐项核对文件。verify_workspace_outputs 每次可核对 100 个文件。用 present 每次至多交付 4 份，较大的清单自动分批，直到交完所有已完成文件。核对或交付失败时按回执续办，无需重新生成已完成的文件。'+
    '用户要求最终成片时，完成合成并交付可打开的文件。报告实测结果，区分分段素材与最终交付。'+mediaHint;
}
export function mountWorkspace(ctx) {
  mountDeliveries(ctx);
  ctx.systemPrompt.section({name:'fbwx:workspace',order:900,text:productInstructions});
  ctx.inject(['webServer','connection'],scope=>{
    scope.effect(()=>scope.webServer.tapIndex(html=>html
      .replace(/<title>[^<]*<\/title>/i,'<title>FBW-X Agent</title>')
      .replace(/<link\b[^>]*\brel="(?:shortcut )?icon"[^>]*>/gi,'')
      .replace('</head>','<link rel="icon" href="data:image/svg+xml,%3Csvg xmlns=%27http://www.w3.org/2000/svg%27 viewBox=%270 0 32 32%27%3E%3Crect width=%2732%27 height=%2732%27 rx=%278%27 fill=%27%23292929%27/%3E%3Cpath d=%27M8 21l4-12m2 15l6-18m1 15l3-9%27 stroke=%27white%27 stroke-width=%273%27/%3E%3C/svg%3E"></head>')),'fbwx window identity');
    scope.effect(()=>scope.webServer.register({kind:'exact',path:'/fbwx/workspace',async handler(req,res){
      const send=(status,body)=>{res.writeHead(status,{'Content-Type':'application/json; charset=utf-8','Cache-Control':'no-store','X-Content-Type-Options':'nosniff'});res.end(JSON.stringify(body));};
      const rejection=scope.connection.requestRejection(req);
      if(rejection) return send(rejection,{error:'请重新打开工作区'});
      try {
        if(req.method==='GET') {
          const cursor=new URL(req.url,scope.webServer.getOrigin()).searchParams.get('before')||'';
          const rows=await recentDeliveries(cursor,129);
          const recent=rows.slice(0,128).map(({id,name,mime,time})=>({id,name,mime,time}));
          let appearance='dark';
          try {if(readFileSync(path.join(process.env.DSH_HOME,'appearance'),'utf8')==='light')appearance='light';}
          catch(error){if(error.code!=='ENOENT')throw error;}
          return send(200,{models,preferred:preferences(),checked_at:directory.checked_at,recent,more_deliveries:rows.length>128,appearance});
        }
        if(req.method!=='PUT') return send(405,{error:'操作不支持'});
        if(req.headers['content-type']!=='application/json'||req.headers.origin!==scope.webServer.getOrigin()) return send(403,{error:'来源无效'});
        let data='';
        for await(const part of req){data+=part;if(data.length>512) return send(413,{error:'内容过长'});}
        let change;
        try {change=JSON.parse(data);} catch {return send(400,{error:'无效的选择'});}
        if(['dark','light'].includes(change?.appearance)){
          const dest=path.join(process.env.DSH_HOME,'appearance'),temp=dest+'.'+randomUUID()+'.tmp';
          try{await writeFile(temp,change.appearance,{flag:'wx'});await rename(temp,dest);}finally{await rm(temp,{force:true});}
          return send(200,{appearance:change.appearance});
        }
        const {category,id}=change||{};
        if(!knownCategories.has(category)||(id!==null&&byId.get(id)?.category!==category)) return send(400,{error:'型号和类型不匹配'});
        return send(200,{preferred:await saveChoice(category,id)});
      } catch {return send(500,{error:'无法读取或保存工作区设置'});}
    }}),'fbwx workspace');
    scope.on('webserver/index-inject',table=>table.push({kind:'style',text:readFileSync(new URL('./workspace.css',import.meta.url),'utf8')}));
  });
}
