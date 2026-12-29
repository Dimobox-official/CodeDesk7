// Run from the tests directory with Node.js. Uses only synthetic loopback traffic.
const http=require('node:http'),path=require('node:path'),cp=require('node:child_process');
const app=path.resolve(process.argv[2]);
let calls=0;
const server=http.createServer((req,res)=>{
 let body='';req.setEncoding('utf8');req.on('data',c=>body+=c);
 req.on('end',()=>{
  let data=JSON.parse(body);
  if(req.url!='/v1/chat/completions'||data.model!=='test-model'||!body.includes('Тест интерфейса')||req.headers.authorization){res.writeHead(400);res.end();return}
  calls++;
  res.writeHead(200,{'Content-Type':'application/json'});
  res.end(JSON.stringify({choices:[{finish_reason:'stop',message:{role:'assistant',content:'Тест пройден'}}]}));
 });
});
server.listen(0,'127.0.0.1',()=>{
 let proc=cp.spawn(app,[],{windowsHide:true,env:{...process.env,CD7_TEST_PORT:String(server.address().port)}});
 let timeout=setTimeout(()=>proc.kill(),25000);
 proc.on('exit',code=>{
  clearTimeout(timeout);
  console.log('native UI + loopback mock',code,'requests',calls);
  server.close();process.exitCode=code===0&&calls===1?0:1;
 });
});
