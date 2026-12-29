// Run from the tests directory with Node.js. Uses only synthetic loopback traffic.
const http=require('node:http'),path=require('node:path'),cp=require('node:child_process');
const app=path.resolve(process.argv[2]);
let calls=0,waiting=[],routed=0,coordinator=false,job=false;
const server=http.createServer((req,res)=>{
 let body='';req.setEncoding('utf8');req.on('data',c=>body+=c);
 req.on('end',()=>{
  let data=JSON.parse(body);
  const last=data.messages.at(-1).content;
  let answer=(s)=>{res.writeHead(200,{"Content-Type":"application/json"});res.end(JSON.stringify({choices:[{finish_reason:"stop",message:{role:"assistant",content:s}}]}))};
  if(req.url!="/v1/chat/completions"||data.model!=="test-model"||req.headers.authorization)throw Error("bad destination");
  calls++;
  if(last==="Тест интерфейса")return answer("Тест пройден");
  if(last==="Задача по расписанию"){
     if(data.messages.length!==1||data.tools||body.includes("memory-fixture"))throw Error("job data leak");
     job=true;return answer("Ответ на задачу");
  }
  if(!last.includes("memory-fixture")||!last.includes("Группа агентов"))throw Error("missing context");
  if(last.includes("Сопоставь независимые")){
     if(data.tools||!["sample-1","sample-2","sample-3"].every(x=>last.includes(x)))throw Error("coordinator data");
     coordinator=true;return answer("Итог готов");
  }
  if(data.tools?.length!==3||data.tools.some(t=>t.function.name==="run_command"))throw Error("team permissions");
  waiting.push(answer);
  // A serial implementation would deadlock at this barrier.
  if(waiting.length===3)for(const reply of waiting)reply("sample-"+(++routed));
 });
});
server.listen(0,'127.0.0.1',()=>{
 let proc=cp.spawn(app,[],{windowsHide:true,env:{...process.env,CD7_TEST_PORT:String(server.address().port)}});
 let timeout=setTimeout(()=>proc.kill(),25000);
 proc.on('exit',code=>{
  clearTimeout(timeout);
  console.log('native UI + loopback mock',code,'requests',calls);
  server.close();process.exitCode=code===0&&calls===6&&routed===3&&coordinator&&job?0:1;
 });
});
