import { spawn } from 'node:child_process';
import { createHash } from 'node:crypto';
import { once } from 'node:events';
import { mkdtemp, rm, writeFile, access } from 'node:fs/promises';
import { resolve, join } from 'node:path';
import { tmpdir } from 'node:os';
import { pathToFileURL } from 'node:url';
const [runner, module, chatbus] = process.argv.slice(2);
const { WebSocketServer } = await import(pathToFileURL(resolve(chatbus,'node_modules/ws/wrapper.mjs')).href);
const dir = await mkdtemp(join(tmpdir(),'timeline-streamerbot-fixture-'));
const server = new WebSocketServer({host:'127.0.0.1',port:0});
await once(server,'listening');
const hash=s=>createHash('sha256').update(s).digest('base64');
let peer;
server.on('connection',ws=>{
 const info={name:'fixture',version:'1.0.7',source:'websocketServer'};
 ws.on('message',raw=>{
  const req=JSON.parse(String(raw));
  const reply=(data,status='ok')=>ws.send(JSON.stringify({id:req.id,status,...data}));
  if(req.request==='Authenticate')reply({},req.authentication===hash(hash('fixture-onlysalt')+'challenge')?'ok':'error');
  else if(req.request==='GetInfo')reply({info});
  else if(req.request==='GetEvents')reply({events:{}});
  else if(req.request==='GetBroadcaster')reply({platforms:{twitch:{broadcastUser:'room',broadcastUserId:'42'}},connected:['twitch'],disconnected:[]});
  else if(req.request==='Subscribe'){reply({events:req.events});peer=ws;}
  else reply({},'error');
 });
 ws.send(JSON.stringify({request:'Hello',info,authentication:{salt:'salt',challenge:'challenge'}}));
});
const child=spawn('bash',[runner,module,'--native'],{stdio:'inherit',env:{...process.env,
 STREAMERBOT_PROBE_DIR:dir,TIMELINE_STREAMERBOT_NODE:process.execPath,
 TIMELINE_STREAMERBOT_PIPE:resolve(chatbus,'dist/streamerbot-pipe.mjs'),
 TIMELINE_STREAMERBOT_CONFIG:JSON.stringify({platform:'twitch',channelName:'room',channelId:'42',password:'fixture-only',url:'ws://127.0.0.1:'+server.address().port}),
}});
const exited=once(child,'exit');
const send=(id,isTest,user='123',channel='42')=>peer.send(JSON.stringify({
 timeStamp:new Date().toISOString(),event:{source:'Twitch',type:'ChatMessage'},
 data:{messageId:id,user:{id:user,login:'alice'},broadcaster:{id:channel,login:'room'},text:'!hide',isTest},
}));
const pending=new Set(['invalid','valid','duplicate','fresh']);
let busy=false;
const timer=setInterval(async()=>{
 if(busy||!peer||peer.readyState!==1)return;
 busy=true;
 try{
  for(const name of pending){
   try{await access(join(dir,name+'-request'));}catch{continue;}
   pending.delete(name);
   if(name==='invalid'){send('test',true);send('unknown',undefined);send('wrong-user',false,'456');send('wrong-room',false,'123','43');}
   else if(name==='fresh')send('fresh',false);
   else send('valid',false);
   await writeFile(join(dir,name+'-sent'),'1');
  }
 }finally{busy=false;}
},30);
try{
 const [code]=await exited;
 if(code!==0||pending.size)process.exitCode=1;
 if(server.clients.size)await new Promise(r=>setTimeout(r,200));
 if(server.clients.size)throw Error('Native child did not release upstream');
}finally{
 clearInterval(timer);
 for(const ws of server.clients)ws.terminate();
 await new Promise(r=>server.close(r));
 await rm(dir,{recursive:true,force:true});
}
