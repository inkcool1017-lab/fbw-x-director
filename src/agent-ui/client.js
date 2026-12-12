window.__ModuleLoader__.load({
  id:'@fbwx/agent-workbench',
  factory(require) {
    const React=require('react');
    const h=React.createElement;
    const {useEffect,useRef,useState}=React;
    const groups={'image-generation':'图像','video-generation':'视频','audio-speech':'语音','music-generation':'音乐','sound-generation':'音效','llm-chat':'语言与多模态',embeddings:'向量'};
    const show=(page,category='')=>window.dispatchEvent(new CustomEvent('fbwx:open',{detail:{page,category}}));
    const action=(label,fn,attrs={})=>h('button',{type:'button',onClick:fn,...attrs},label);
    const mark=(props={})=>h('span',{className:'fbw-mark',style:{width:props.size||24,height:props.size||24},'aria-hidden':true},h('i'),h('i'),h('i'));
    const native=(command)=>window.chrome?.webview?.postMessage(command);
    let theme;
    let draftDb;
    let draftUpdates;
    const storedFileIds=new WeakMap();
    function openDraftDb(){
      if(!draftDb)draftDb=new Promise((resolve,reject)=>{
        const request=indexedDB.open('fbwx-input-drafts',1);
        request.onupgradeneeded=()=>{
          const files=request.result.createObjectStore('files',{keyPath:['scope','id']});
          files.createIndex('scope','scope');
        };
        request.onsuccess=()=>resolve(request.result);
        request.onerror=()=>{draftDb=null;reject(request.error);};
      });
      return draftDb;
    }
    async function attachmentRecord(scope,change){
      const db=await openDraftDb();
      return new Promise((resolve,reject)=>{
        const tx=db.transaction('files',change?'readwrite':'readonly'),store=tx.objectStore('files');
        let read;
        if(change){
          for(const row of change.add)store.put({scope,id:row.id,file:row.file});
          for(const id of change.remove)store.delete([scope,id]);
        }else read=store.index('scope').getAll(scope);
        tx.oncomplete=()=>resolve(read?.result);
        tx.onabort=()=>reject(tx.error||Error('草稿写入中断'));
      });
    }
    function DraftAttachments({input,inputActions,scope,sessionId,service,ordinary}){
      const ids=input.attachmentIds,signature=JSON.stringify(ids);
      const live=useRef(null),known=useRef(new Set()),restoring=useRef(new Map()),latest=useRef(null);
      const [ready,setReady]=useState(false),[warning,setWarning]=useState('');
      latest.current={ids,inputActions};
      useEffect(()=>{
        const token={};live.current=token;
        if(typeof BroadcastChannel==='function')draftUpdates??=new BroadcastChannel('fbwx-draft-updates');
        const hydrate=async()=>{
          const rows=await attachmentRecord(scope);
          if(live.current!==token)return;
          const now=latest.current;
          const visible=service.resolveDraftAttachments(now.ids);
          const existing=new Set(visible.map(a=>storedFileIds.get(a.file)||a.id));
          for(const row of rows)if(existing.has(row.id))known.current.add(row.id);
          const missing=rows.filter(row=>!existing.has(row.id)&&!known.current.has(row.id)&&!restoring.current.has(row.id));
          if(missing.length){
            const restored=service.createDrafts(sessionId,missing.map(row=>row.file),ordinary);
            restored.forEach((attachment,i)=>{
              const id=missing[i].id;
              storedFileIds.set(attachment.file,id);
              restoring.current.set(id,attachment.id);
            });
            if(!now.inputActions.addAttachments(restored.map(a=>a.id))){
              for(const row of missing)restoring.current.delete(row.id);
              service.releaseDraftAttachments(restored);
              throw Error('无法恢复附件');
            }
          }
          setReady(true);
        };
        const readFailed=()=>{if(live.current===token)setWarning('附件草稿暂时无法读取，请检查当前附件。');};
        const remote=({data})=>{
          if(data?.scope!==scope)return;
          for(const id of data.remove){
            const localId=restoring.current.get(id);
            if(localId){restoring.current.delete(id);latest.current.inputActions.removeAttachment(localId);service.releaseDraftAttachment(localId);}
          }
          for(const a of service.resolveDraftAttachments(latest.current.ids)){
            const id=storedFileIds.get(a.file)||a.id;
            if(data.remove.includes(id)){known.current.delete(id);latest.current.inputActions.removeAttachment(a.id);service.releaseDraftAttachment(a.id);}
          }
          if(data.add)hydrate().catch(readFailed);
        };
        draftUpdates?.addEventListener('message',remote);
        hydrate().catch(readFailed);
        return ()=>{live.current=null;draftUpdates?.removeEventListener('message',remote);};
      },[scope]);
      useEffect(()=>{
        if(!ready)return;
        const files=service.resolveDraftAttachments(ids);
        if(files.length!==ids.length)return;
        const rows=files.map(a=>({id:storedFileIds.get(a.file)||a.id,file:a.file}));
        // The composer publishes restored IDs asynchronously. An older empty snapshot is not a removal.
        for(const row of rows)if(restoring.current.delete(row.id))known.current.add(row.id);
        const next=new Set(rows.map(r=>r.id)),add=rows.filter(r=>!known.current.has(r.id));
        const remove=[...known.current].filter(id=>!next.has(id));
        if(!add.length&&!remove.length)return;
        known.current=next;
        attachmentRecord(scope,{add,remove}).then(()=>{
          draftUpdates?.postMessage({scope,remove,add:add.length});
          if(live.current)setWarning('');
        }).catch(()=>{if(live.current)setWarning('附件草稿尚未保存，请检查可用磁盘空间，在发送前保持窗口打开。');});
      },[ready,signature,scope]);
      return warning?h('div',{role:'status',className:'fbw-file-note'},warning):null;
    }
    function chooseTheme(value) {
      theme?.setTheme(value);
      document.documentElement.dataset.fbwTheme=value;
      native('theme-'+value);
    }
    async function workspace(method='GET',change,before='') {
      const response=await fetch('/fbwx/workspace'+(before?'?before='+encodeURIComponent(before):''),{method,credentials:'same-origin',cache:'no-store',...(change?{headers:{'Content-Type':'application/json'},body:JSON.stringify(change)}:{})});
      if(!response.ok) throw Error('工作区暂时无法读取或保存，请重试。');
      return response.json();
    }
    function Home() {
      return h('div',{className:'fbw-home'},h('h1',null,'今天想完成什么？'),h('div',{className:'fbw-actions'},
          action('工作区工具',()=>show('tools')),action('最近交付',()=>show('results')),
          window.chrome?.webview&&action('进入导演台',()=>native('director'))));
    }
    function DeliveryPreview({file,onBack}) {
      const [attempt,setAttempt]=useState(0),[phase,setPhase]=useState('checking'),[failedDecode,setFailedDecode]=useState(false);
      const back=useRef(null),mounted=useRef(false);
      const asset='/fbwx/result?id='+encodeURIComponent(file.id);
      const [viewId]=useState(()=>crypto.randomUUID());
      const previewUrl=asset+'&view='+viewId+'-'+attempt;
      useEffect(()=>{back.current?.focus();},[]);
      useEffect(()=>{
        mounted.current=true;
        const controller=new AbortController();
        fetch(asset,{method:'HEAD',cache:'no-store',credentials:'same-origin',signal:controller.signal})
          .then(response=>{
            if(!controller.signal.aborted)setPhase(response.ok?(failedDecode?'unsupported':'ready'):'unavailable');
          }).catch(()=>{if(!controller.signal.aborted)setPhase('unavailable');});
        return ()=>{controller.abort();mounted.current=false;};
      },[asset,attempt,failedDecode]);
      const retry=()=>{
        setPhase('checking');setFailedDecode(false);setAttempt(n=>n+1);back.current?.focus();
      };
      const mediaError=()=>{if(mounted.current){setPhase('checking');setFailedDecode(true);}};
      const mediaType=file.mime?.split('/')[0];
      const note={checking:'正在读取文件…',unavailable:'这份文件暂时无法打开。可在原位置恢复文件，或检查连接后重新预览。',
        unsupported:'此文件在当前设备上无法预览，可以保存原文件。'}[phase];
      return h(React.Fragment,null,
        h('div',{className:'fbw-file-actions'},action('返回文件列表',onBack,{ref:back,className:'fbw-file-back'}),
          ['ready','unsupported'].includes(phase)&&h('a',{className:'fbw-file-save',href:asset,download:file.name},'保存文件')),
        h('strong',{className:'fbw-file-title'},file.name),
        phase==='ready'&&(mediaType==='image'?h('img',{src:previewUrl,alt:file.name,onError:mediaError}):
          ['video','audio'].includes(mediaType)?h(mediaType,{src:previewUrl,controls:true,preload:'metadata',onError:mediaError}):null),
        note&&h('div',{role:'status',className:'fbw-file-note'},note),
        ['unavailable','unsupported'].includes(phase)&&action('重新预览',retry,{className:'fbw-file-retry'}));
    }
    function PanelHost() {
      const dialog=useRef(null),opener=useRef(null),lock=useRef(false),historyPage=useRef(null),returnFile=useRef(null);
      const [panel,setPanel]=useState(null),[data,setData]=useState(null),[category,setCategory]=useState(''),
        [term,setTerm]=useState(''),[status,setStatus]=useState(''),[busy,setBusy]=useState(false),[file,setFile]=useState(null);
      useEffect(()=>{
        const open=e=>{if(!dialog.current?.open) opener.current=document.activeElement;
          returnFile.current=null;
          setTerm('');setFile(null);setCategory(e.detail.category||'');setStatus('');setPanel({...e.detail});};
        const keys=e=>{if(e.key===','&&(e.ctrlKey||e.metaKey)&&e.altKey){e.preventDefault();show('settings');}};
        window.addEventListener('fbwx:open',open); window.addEventListener('keydown',keys);
        return ()=>{window.removeEventListener('fbwx:open',open);window.removeEventListener('keydown',keys);};
      },[]);
      useEffect(()=>{
        if(!panel) return;
        if(!dialog.current.open) dialog.current.showModal();
        if(!['models','results'].includes(panel.page)) return;
        let active=true;
        setData(null);
        workspace().then(value=>{if(active)setData(value);}).catch(e=>{if(active)setStatus(e.message);});
        return ()=>{active=false;historyPage.current=null;};
      },[panel]);
      useEffect(()=>{
        if(!file&&returnFile.current){
          const row=[...dialog.current.querySelectorAll('[data-delivery-id]')].find(el=>el.dataset.deliveryId===returnFile.current);
          row?.focus();returnFile.current=null;
        }
      },[file]);
      const close=()=>{dialog.current?.close();setPanel(null);opener.current?.focus?.();};
      const loadEarlier=async()=>{
        if(!data?.more_deliveries||historyPage.current)return;
        const cursor=data.recent.at(-1).id;
        historyPage.current=cursor;
        try{
          const older=await workspace('GET',null,cursor);
          if(historyPage.current===cursor)setData(current=>({...current,recent:[...current.recent,...older.recent],more_deliveries:older.more_deliveries}));
        }catch(err){if(historyPage.current===cursor)setStatus(err.message);}
        finally{if(historyPage.current===cursor)historyPage.current=null;}
      };
      const choose=async(type,id)=>{
        if(lock.current)return;
        lock.current=true;setBusy(true);
        try {const saved=await workspace('PUT',{category:type,id});setData(prior=>prior&&({...prior,preferred:saved.preferred}));
          setStatus(id?'已保存，Agent 会在此类任务中读取该偏好。':'已恢复自动选型。');}
        catch(error){setStatus(error.message);}
        finally{lock.current=false;setBusy(false);}
      };
      const page=panel?.page,title={models:'任务模型',settings:'工作区设置',tools:'工作区工具',results:'最近交付'}[page];
      const visible=(data?.models||[]).filter(m=>(!category||category===m.category)&&m.name.toLowerCase().includes(term.trim().toLowerCase()));
      return h('dialog',{ref:dialog,className:'fbw-dialog',onCancel:e=>{e.preventDefault();close();},'aria-labelledby':'fbw-dialog-title'},
        panel&&h(React.Fragment,null,h('header',null,h('h2',{id:'fbw-dialog-title'},title),action('关闭',close,{className:'fbw-close'})),
          page==='models'&&h(React.Fragment,null,
            h('div',{className:'fbw-primary'},h('span',null,'主对话'),h('strong',null,'Claude Sonnet 5.5')),
            h('div',{className:'fbw-filters'},h('input',{type:'search',placeholder:'搜索任务型号','aria-label':'搜索任务型号',value:term,onChange:e=>setTerm(e.target.value)}),
              h('select',{'aria-label':'模型类型',value:category,onChange:e=>setCategory(e.target.value)},h('option',{value:''},'全部类型'),Object.entries(groups).map(([id,label])=>h('option',{key:id,value:id},label)))),
            h('div',{className:'fbw-listhead'},data?'匹配 '+visible.length+' 个型号':'读取模型目录…',category&&action('恢复自动选型',()=>choose(category,null),{disabled:busy||!data?.preferred[category]})),
            h('div',{className:'fbw-models'},visible.map(m=>{const selected=data.preferred[m.category]===m.id;return action(
              h(React.Fragment,null,h('span',null,m.name),h('small',null,selected?'✓ 已选':groups[m.category])),()=>choose(m.category,m.id),
              {key:m.id,'aria-pressed':selected,'data-model-id':m.id,disabled:busy});}),
              data&&!visible.length&&h('p',null,'没有匹配的型号。')),
            h('footer',{'aria-live':'polite'},status||'按任务类型保存偏好。具体制作能力以执行工具的回执为准。',!data&&status&&action('重试',()=>show('models',category)))),
          page==='tools'&&h('div',{className:'fbw-options'},
            h('p',null,'在对话中描述任务，Agent 可以读取工作区文件、调用终端，并核对交付文件。'),
            action('查看图像模型',()=>show('models','image-generation')),action('查看视频模型',()=>show('models','video-generation')),
            window.chrome?.webview&&action('打开影视导演台',()=>native('director'))),
          page==='results'&&h('div',{className:'fbw-options'},
            !data&&h('p',{role:'status'},status||'读取交付记录…'),!data&&status&&action('重试',()=>show('results')),
            data&&!data.recent.length&&h('p',null,'交付的文件会显示在这里。'),
            !!data?.recent.length&&!file&&h('div',{className:'fbw-deliveries'},data.recent.map(r=>{
              const extension=r.name.match(/\.([a-z0-9]{1,5})$/i)?.[1]?.toUpperCase()||'文件';
              return action(h(React.Fragment,null,h('small',{'aria-hidden':true},extension),h('span',null,r.name)),
                ()=>{setStatus('');setFile(r);},{key:r.id,'data-delivery-id':r.id,'aria-label':r.name,title:r.name});
            })),
            data?.more_deliveries&&!file&&action('查看更早的交付',loadEarlier),
            data&&!file&&status&&h('div',{role:'status'},status),
            file&&h(DeliveryPreview,{key:file.id,file,onBack:()=>{returnFile.current=file.id;setFile(null);setStatus('');}})),
          page==='settings'&&h('div',{className:'fbw-options'},h('label',null,'工作区外观',h('select',{'aria-label':'工作区外观',defaultValue:document.documentElement.dataset.fbwTheme||'dark',onChange:async e=>{const select=e.target;try{select.disabled=true;const saved=await workspace('PUT',{appearance:select.value});chooseTheme(saved.appearance);setStatus('外观已保存');}catch(err){setStatus(err.message);select.value=document.documentElement.dataset.fbwTheme;}finally{select.disabled=false;}}},h('option',{value:'dark'},'深色'),h('option',{value:'light'},'浅色'))),status&&h('div',{role:'status'},status),
            action('任务模型偏好',()=>show('models')),window.chrome?.webview&&action('管理 FBW-X 账号',()=>native('account')))));
    }
    function Settings({wide}) {
      return h(React.Fragment,null,action(wide?'工作区设置':'⚙',()=>show('settings'),{className:'fbw-settings','aria-label':'工作区设置'}),h(PanelHost));
    }
    function registerRecoveryNotice(ctx) {
      const recovery={
        zh:'应用在回复结束前关闭了。你可以在这里发送“继续”，让 Agent 核对已有文件和任务回执，再接着处理。',
        en:'The app closed before this reply finished. Send “continue” here to have the agent check existing files and task receipts before resuming.',
        ja:'回答の途中でアプリが終了しました。ここで「続けて」と送信すると、既存のファイルとタスクの実行記録を確認して再開できます。',
        es:'La aplicación se cerró antes de terminar la respuesta. Escribe «continúa» para que el agente compruebe los archivos y el estado de las tareas antes de seguir.',
        fr:'L’application s’est fermée avant la fin de la réponse. Écrivez « continuer » pour que l’agent vérifie les fichiers et l’état des tâches avant de reprendre.',
        de:'Die App wurde während der Antwort geschlossen. Sende „weiter“, damit der Agent vorhandene Dateien und Aufgaben prüft und anschließend fortfährt.',
        ru:'Приложение закрылось до окончания ответа. Напишите «продолжай», чтобы агент проверил сохранённые файлы и состояние задач перед продолжением.',
        pt:'O aplicativo foi fechado antes do fim da resposta. Envie “continue” para que o agente confira os arquivos e o estado das tarefas antes de retomar.'
      };
      const messages=Object.fromEntries(Object.entries(recovery).map(([language,interrupted])=>[language,{interrupted}]));
      ctx.effect(()=>ctx.locale.register('fbwx-recovery',messages),'fbwx recovery text');
      const known={ACCOUNT_SIGNED_OUT:'accountSignedOut',ACCOUNT_SIGN_IN_REQUIRED:'accountSignInRequired',ACCOUNT_QUOTA:'quota',QUOTA:'quota',AUTH:'auth'};
      ctx.slots.inject('conversation.chat.node',()=>ctx.slots.register({
        name:'conversation.chat.node',key:'turn-error',locale:'chat',priority:-10
      },({node,t})=>{
        const {code,message}=node.data;
        const interrupted=code==='INTERRUPTED';
        const details=interrupted?ctx.locale.bind('fbwx-recovery')('interrupted'):
          Object.hasOwn(known,code)?t('message.failure.'+known[code]):message;
        return h('div',{role:'status',className:'fbw-turn-notice'},
          h('strong',null,t(interrupted||code==='ACCOUNT_SIGNED_OUT'?'message.taskStopped':'message.turnError')),
          h('span',null,details),code&&!interrupted&&h('code',null,code));
      }));
    }
    function apply(ctx) {
      registerRecoveryNotice(ctx);
      theme=ctx.theme;
      const title=document.querySelector('title');
      if(title)ctx.effect(()=>{
        const sync=()=>{const parts=document.title.split(' — ');parts[parts.length-1]='FBW-X Agent';const next=parts.join(' — ');if(next!==document.title)document.title=next;};
        const observer=new MutationObserver(sync);observer.observe(title,{childList:true,subtree:true,characterData:true});sync();
        return ()=>observer.disconnect();
      },'fbwx title');
      chooseTheme('dark');
      workspace().then(({appearance})=>{if(appearance==='light')chooseTheme('light');}).catch(()=>{});
      const register=(name,component,id)=>ctx.slots.inject(name,()=>ctx.slots.register({name,...(id?{id}: {})},component));
      register('sidebar.brand.mark',mark);
      register('sidebar.brand.name',()=>h('strong',{className:'fbw-identity'},'FBW-X Agent'));
      register('conversation.hero.brand.mark',Home);
      register('sidebar.settings',Settings);
      register('sidebar.footer.action',({wide})=>action(wide?'交付文件':'▤',()=>show('results'),{className:'fbw-settings','aria-label':'交付文件'}),'fbwx-deliveries');
      register('conversation.input.model.label',({placement})=>h('span',null,placement==='trigger'?'Sonnet 5.5 · 模型':'Claude Sonnet 5.5'));
      register('conversation.input.model.options',({dismiss,locked})=>action('选择任务模型',()=>{dismiss();show('models');},{className:'fbw-picker-action',disabled:locked}),'fbwx-task-models');
      register('conversation.input.right',()=>action('任务模型',()=>show('models'),{className:'fbw-composer-choice'}),'fbwx-model-library');
      ctx.slots.inject('conversation.input.dock',()=>ctx.slots.register({
        name:'conversation.input.dock',id:'fbwx-draft-attachments',
        inject:sessionId=>({draftSessionId:sessionId})
      },props=>{
        const sessionId=props.draftSessionId,service=ctx.get('conversation');
        if(!sessionId||!props.input||!props.inputActions||!service)return null;
        const scope=JSON.stringify([props.session?.cwd||'',sessionId]);
        return h(DraftAttachments,{key:scope,...props,scope,sessionId,service,ordinary:props.session?.subagent===null});
      }));
    }
    return {inject:['slots','theme','locale'],apply};
  }
});
