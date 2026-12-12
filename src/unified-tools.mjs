import {createRequire} from 'node:module';
import {pathToFileURL} from 'node:url';
import transport from './unified-model.cjs';
export const inject = ['tools'];
export async function apply(ctx) {
    const host = createRequire(pathToFileURL(process.argv[1]));
    const {defineTool} = await import(pathToFileURL(host.resolve('@deepseek-ai/dsh-tools')).href);
    const output = {schema:{type:'string'},render:(_args,value)=>[{type:'text',text:value}]};
    for (const [name,description,parameters,kind] of [
        ['use_director_tools','将当前用户原话交给同一项目的导演工具。可查询制作目录、规格和费用记录，也可直接制作视频、保存分镜、续跑订单和交付。沿用当前用户授权和已有成果。',
            {next_step:{type:'string',description:'本轮尚需执行的制作事项，已有文件请先交付。'}},'director'],
        ['deliver_project_file','将已完成的工作文件作为成果交付到此项目的原会话。路径相对当前项目工作目录。',
            {file:{type:'string',required:true,description:'工作目录内已经生成的相对文件路径'}},'deliver']
    ]) {
        ctx.tools.register(defineTool({name,description,parameters,output,async execute(args,execution) {
            const receipt = await transport.exchange(kind,args,execution.signal);
            if (!receipt.ok) throw Error(receipt.error || '项目操作未完成');
            return JSON.stringify(receipt);
        }}));
    }
}
