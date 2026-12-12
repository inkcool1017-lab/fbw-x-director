import {createRequire} from 'node:module';
import path from 'node:path';
import {pathToFileURL} from 'node:url';
import catalog from './model-catalog.json' with {type:'json'};
import {models,preferences,modelForTask,mountWorkspace} from './workspace.mjs';

export const inject=['tools','systemPrompt','fs','workingDirectory','workspaceRegistry'];
export async function apply(ctx) {
  const personal=path.join(process.env.DSH_HOME,'workspace');
  const initial=await ctx.workspaceRegistry.initializeDefault(async()=>personal);
  if(initial && path.resolve(initial.path)===path.resolve(personal) && initial.title===path.basename(personal))
    await initial.setTitle('FBW-X 工作区');
  if(initial && /[\\/]deepseek-harness[\\/]default-workspace$/i.test(initial.path))
    await ctx.workspaceRegistry.create(personal,'FBW-X 工作区');
  mountWorkspace(ctx);
  const host=createRequire(pathToFileURL(process.argv[1]));
  const {defineTool}=await import(pathToFileURL(host.resolve('@deepseek-ai/dsh-tools')).href);
  const output={schema:{type:'string'},render:(_args,value)=>[{type:'text',text:value}]};
  ctx.tools.register(defineTool({
    name:'list_specialist_models',
    description:'Find models for image, video, speech, music, effects, OCR, transcription, embeddings and multimodal chat. Claude remains the conversation model. Preserve the user-selected tier and model. This is a directory lookup.',
    parameters:{query:{type:'string',description:'Exact model or search text.'},capability:{type:'string',description:'Optional capability, e.g. music-generation, transcription, video-generation.'}},
    output,
    async execute({query,capability}) {
      const term=String(query||'').toLowerCase().trim();
      const found=models.filter(m=>(!capability || [m.category,m.capability].includes(capability)) && (!term || m.id===term || m.name.toLowerCase().includes(term)));
      const preferred=preferences();
      return JSON.stringify({checked_at:catalog.checked_at,preferred,count:found.length,models:found,state:'account_catalog'});
    }
  }));
  ctx.tools.register(defineTool({
    name:'inspect_specialist_model',
    description:'Inspect the capabilities and input options of a public model ID. This action reads model metadata.',
    parameters:{model:{type:'string',required:true,description:'Model ID from list_specialist_models.'}},
    output,
    execute({model}) {
      const spec=models.find(m=>m.id===model);
      if (!spec) throw Error('当前目录中没有这个模型编号');
      return JSON.stringify(spec);
    }
  }));
  ctx.tools.register(defineTool({
    name:'resolve_task_model',description:'Resolve the exact user-selected model for this type of task before calling an execution tool. Automatic mode leaves the choice to the agent.',
    parameters:{category:{type:'string',required:true},requested:{type:'string',description:'Public model ID only when the user explicitly overrides the preference.'}},
    output,execute:({category,requested})=>JSON.stringify(modelForTask(category,requested))
  }));
  ctx.tools.register(defineTool({
    name:'verify_workspace_outputs',description:'Check which expected deliverables exist in the current workspace. Use before presenting batch results. A file receipt verifies presence only.',
    parameters:{files:{type:'array',required:true,items:{type:'string'},description:'Expected relative file paths in the current session workspace.'}},
    output,async execute({files},exec) {
      if(!files.length||files.length>100) throw Error('每次可核对 1 至 100 个文件');
      const cwd=await ctx.workingDirectory.ensure(exec.agent,exec.signal);
      const receipts=[];
      for(const file of files){
        if(typeof file!=='string'||!file.trim()||file.length>1024||/^[a-z]:|^[\\/]|(^|[\\/])\.\.([\\/]|$)/i.test(file))
          throw Error('请使用工作区内的相对路径');
        const info=await ctx.fs.lstat(file,{cwd},exec.signal);
        receipts.push({file,status:info?.type==='file'?(info.size===0?'empty':'present'):info?'not_file':'missing'});
      }
      return JSON.stringify({all_present:receipts.every(row=>row.status==='present'),receipts});
    }
  }));
}
