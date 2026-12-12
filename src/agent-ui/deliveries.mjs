import path from 'node:path';
import {open,realpath} from 'node:fs/promises';
import {readFileSync} from 'node:fs';
import {DatabaseSync} from 'node:sqlite';
import {pipeline} from 'node:stream/promises';
import {randomUUID} from 'node:crypto';
import {setTimeout as delay} from 'node:timers/promises';

const types={'.png':'image/png','.jpg':'image/jpeg','.jpeg':'image/jpeg','.webp':'image/webp','.mp4':'video/mp4','.webm':'video/webm','.wav':'audio/wav','.mp3':'audio/mpeg','.txt':'text/plain','.md':'text/plain'};
const typeOf=name=>types[path.extname(name).toLowerCase()]||'application/octet-stream';
let db;
const columns='sessionId,seq,item AS "index",id,name,time,mime';
async function withDatabase(operation) {
  const deadline=Date.now()+30000;
  let wait=35;
  while(true){
    try{return operation(database());}
    catch(error){
      const code=error.errcode & 255;
      if((code!==5&&code!==6)||Date.now()>=deadline)throw error;
      await delay(wait);
      wait=Math.min(400,wait*2);
    }
  }
}
function saveBatch(connection,entries) {
  const insert=connection.prepare('INSERT INTO deliveries(sessionId,seq,item,id,name,time,mime) VALUES(?,?,?,?,?,?,?) ON CONFLICT(sessionId,seq,item) DO NOTHING');
  for(const e of entries.toReversed()) insert.run(e.sessionId,e.seq,e.index,e.id,e.name,e.time,e.mime);
}
function database() {
  if(db)return db;
  const conn=new DatabaseSync(path.join(process.env.DSH_HOME,'deliveries.sqlite'));
  try {
    conn.exec('PRAGMA busy_timeout=100; PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL');
    if(conn.prepare('PRAGMA user_version').get().user_version===0){
      conn.exec('BEGIN IMMEDIATE');
      // Another process can finish the migration between the initial read and the lock.
      if(conn.prepare('PRAGMA user_version').get().user_version===0){
        conn.exec('CREATE TABLE deliveries(sessionId TEXT NOT NULL,seq INTEGER NOT NULL,item INTEGER NOT NULL,id TEXT NOT NULL UNIQUE,name TEXT NOT NULL,time TEXT NOT NULL,mime TEXT NOT NULL,UNIQUE(sessionId,seq,item))');
        let prior=[];
        try{prior=JSON.parse(readFileSync(path.join(process.env.DSH_HOME,'recent-deliveries.json'),'utf8'));}
        catch(error){if(error.code!=='ENOENT')throw error;}
        saveBatch(conn,prior);
        conn.exec('PRAGMA user_version=1');
      }
      conn.exec('COMMIT');
    }
  } catch(error){conn.close();throw error;}
  db=conn;
  return db;
}
export function recentDeliveries(before='',limit=128) {
  return withDatabase(connection=>before
    ? connection.prepare('SELECT '+columns+' FROM deliveries WHERE rowid < (SELECT rowid FROM deliveries WHERE id=?) ORDER BY rowid DESC LIMIT ?').all(before,limit)
    : connection.prepare('SELECT '+columns+' FROM deliveries ORDER BY rowid DESC LIMIT ?').all(limit));
}
function record(session,event) {
  const time=new Date().toISOString();
  const entries=event.data.files.map((file,index)=>({sessionId:session.id,seq:event.seq,index,
    id:randomUUID(),name:path.basename(file.path),time,mime:typeOf(file.path)}));
  return withDatabase(connection=>{
    connection.exec('BEGIN IMMEDIATE');
    try{saveBatch(connection,entries);connection.exec('COMMIT');}
    catch(error){connection.exec('ROLLBACK');throw error;}
  });
}
function byteRange(header,size) {
  if(!header)return null;
  const match=/^bytes=(\d*)-(\d*)$/.exec(header);
  if(!match||!size||(!match[1]&&!match[2]))return false;
  const start=match[1]?Number(match[1]):Math.max(0,size-Number(match[2]));
  const end=match[1]&&match[2]?Math.min(Number(match[2]),size-1):size-1;
  return Number.isSafeInteger(start)&&Number.isSafeInteger(end)&&start<=end&&start<size?{start,end}:false;
}
export function mountDeliveries(ctx) {
  ctx.on('session/event',(session,event)=>{
    if(event.type==='deliverables/presented'&&Array.isArray(event.data?.files))
      return record(session,event);
  });
  ctx.inject(['webServer','connection','sessionQuery','workspaceFiles','sandboxPolicy'],scope=>{
    scope.effect(()=>scope.webServer.register({kind:'exact',path:'/fbwx/result',async handler(req,res){
      const fail=(status)=>{res.writeHead(status,{'Cache-Control':'no-store'});res.end();};
      const rejection=scope.connection.requestRejection(req);
      if(rejection)return fail(rejection);
      if(!['GET','HEAD'].includes(req.method))return fail(405);
      let handle;
      try{
        const id=new URL(req.url,scope.webServer.getOrigin()).searchParams.get('id');
        const entry=await withDatabase(connection=>connection.prepare('SELECT '+columns+' FROM deliveries WHERE id=?').get(id));
        if(!entry)return fail(404);
        const {session,target}=await scope.sessionQuery.readEvent({sessionId:entry.sessionId,seq:entry.seq,before:0,after:0});
        const file=target.type==='deliverables/presented'&&target.data.files[entry.index];
        if(!file||path.basename(file.path)!==entry.name)return fail(404);
        const workspaceRoot=session.cwd??scope.sandboxPolicy.workspaceRoot;
        const {absolutePath}=await scope.workspaceFiles.stat({sessionId:entry.sessionId,workspaceRoot},file.path);
        const resolved=await realpath(absolutePath), base=await realpath(workspaceRoot),relative=path.relative(base,resolved);
        if(!relative||relative==='..'||relative.startsWith('..'+path.sep)||path.isAbsolute(relative))return fail(403);
        handle=await open(resolved,'r');const info=await handle.stat();
        if(!info.isFile())return fail(404);
        const range=byteRange(req.headers.range,info.size);
        if(range===false){res.writeHead(416,{'Content-Range':'bytes */'+info.size});res.end();return;}
        const headers={'Content-Type':typeOf(entry.name),'Content-Length':range?range.end-range.start+1:info.size,'Accept-Ranges':'bytes',
          'Cache-Control':'no-store','X-Content-Type-Options':'nosniff','Content-Security-Policy':"default-src 'none'; sandbox",
          'Content-Disposition':(entry.mime==='application/octet-stream'?'attachment':'inline')+"; filename*=UTF-8''"+encodeURIComponent(entry.name)};
        if(range)headers['Content-Range']='bytes '+range.start+'-'+range.end+'/'+info.size;
        res.writeHead(range?206:200,headers);
        if(req.method==='HEAD'||!info.size){res.end();return;}
        await pipeline(handle.createReadStream({...range,autoClose:false}),res);
      }catch{if(!res.headersSent)fail(404);else res.destroy();}
      finally{await handle?.close();}
    }}),'fbwx delivery preview');
  });
}
