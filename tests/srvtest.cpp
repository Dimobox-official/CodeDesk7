#include "common.hpp"
#include "server.hpp"
#include <iostream>
using namespace std;
atomic<int> signals{0}, confirms{0};
const string auth="https://auth.openai.com/oauth/authorize?response_type=code&client_id=fake&redirect_uri=http%3A%2F%2F127.0.0.1%3A1455%2Fauth%2Fcallback&scope=openid+email&state=FAKE_SENSITIVE";
atomic<int> browsers{0};
void emitEvent(json e) {
 auto t=str(e,"type");
 if(t!="browser" && e.dump().find("FAKE_SENSITIVE")!=string::npos) {signals|=1024;return;}
 if (t=="browser") {if(str(e,"url")==auth) {++browsers; signals|=512;} else signals|=1024;}
 if (t=="status" && str(e,"text")=="Вход отменён.") signals|=2048;
 if (t=="status" && str(e,"text")=="Выход из аккаунта выполнен.") signals|=4096;
 if (t=="status" && str(e,"text")=="Вход выполнен.") signals|=8192;
 if (t=="status" && str(e,"text").find("Не удалось проверить адрес")!=string::npos) signals|=16384;
 if (t=="inventory"){
    if(str(e,"kind")=="thread/memory/read"&&str(e,"text").find("sample summary")!=string::npos)signals|=4194304;
    if(str(e,"kind")=="memory/status"&&str(e,"text").find("33")!=string::npos)signals|=8388608;
    if(str(e,"kind")=="mcpServer/tool/call"&&str(e,"text").find("test fixture")!=string::npos)signals|=16777216;
    if(str(e,"kind")=="thread/memoryMode/set"&&str(e,"text").find("сохранён")!=string::npos)signals|=33554432;
    if(str(e,"kind")=="plugin/install"&&str(e,"text").find("установлен")!=string::npos)signals|=67108864;
    string kind=str(e,"kind"), text=str(e,"text");
    if(kind=="skills" && text.find("edit-tools")!=string::npos && text.find("проект")!=string::npos)signals|=32768;
    if(kind=="plugins" && text.find("Installed")!=string::npos && text.find("Remote")!=string::npos)signals|=65536;
    if(kind=="mcp" && text.find("alpha")!=string::npos && text.find("beta")!=string::npos && text.find("подключён")!=string::npos)signals|=131072;
 }
 if(t=="history" && str(e,"id")=="forked")signals|=262144;
 if(t=="modified" && str(e,"op")=="rename" && str(e,"id")=="forked")signals|=524288;
 if(t=="modified" && str(e,"op")=="archive" && str(e,"id")=="forked")signals|=1048576;
 if(t=="delta" && str(e,"text")=="review summary")signals|=2097152;
 if (t=="ready") signals|=1;
 if (t=="account") signals|=2;
 if (t=="models" && e["items"].is_array()) signals|=4;
 if (t=="threads" && e["items"].is_array() && !str(e,"cwd").empty()) signals|=8;
 if (t=="error") signals|=1024;
 if (t=="done") signals|=16;
 if (t=="delta" && str(e,"text")=="HELLO") signals|=32;
 if (t=="diff") signals|=64;
 if (t=="history" && (e["items"].size()==2 || e["items"].empty())) signals|=128;
 if (t=="login" && str(e,"code")=="TEST") signals|=256;
 cerr << "event " << t;
 if (e.contains("items")) cerr << " " << e["items"].size();
 if (t=="error" || t=="log") cerr << " " << str(e,"text");
 cerr << endl;
}
bool confirmAction(const string&,const string&) {++confirms; return true;}
bool check(int flags) {
 for(int t=0;t<400;++t) { if ((signals&flags)==flags) return true; if(signals&1024) return false; Sleep(50);}
 cerr<<"timed out "<<flags<<" got "<<signals.load()<<endl;return false;
}
int mock() {
 auto send=[](json j){cout<<j.dump()<<endl;};
 string line;
 json p={{"threadId","tid"},{"turnId","turn"},{"itemId","item"}};
 int turnIdx=0, loginIdx=0;
 string current;
 while(getline(cin,line)){
    auto msg=json::parse(line);
    auto m=str(msg,"method");
    auto id=msg["id"];
    auto reply=[&](json r){send({{"id",id},{"result",r}});};
    auto notify=[&](string method,json args){send({{"method",method},{"params",args}});};
    if(m=="initialize")reply(json::object());
    if(m=="account/read")reply({{"account",nullptr}});
    if(m=="model/list")reply({{"data",json::array({{{"id","mine"}}})}});
    if(m=="thread/list")reply({{"data",json::array({{{"id","t"},{"name","chat"}}})}});
    if(m=="account/login/start") {
      auto type=str(msg["params"],"type");
      if(type=="chatgptDeviceCode"){
         current="device";
         reply({{"type",type},{"verificationUrl","https://auth.openai.com/codex/device"},{"userCode","TEST"},{"loginId",current}});
      }else if(type=="chatgpt"){
         current=to_string(++loginIdx);
         if(loginIdx==1)Sleep(140);
         reply({{"type",type},{"authUrl",loginIdx==2?auth+"&injection=%0A":auth},{"loginId",current}});
         if(loginIdx==3)notify("account/login/completed",{{"loginId",current},{"success",true}});
      }else return 4;
    }
    if(m=="account/login/cancel"){
      if(!msg["params"].contains("loginId") || msg["params"]["loginId"]!=current)return 5;
      if(current=="device")notify("account/login/completed",{{"loginId",current},{"success",false},{"error",auth}});
      reply({{"status","canceled"}});
      if(current!="device")notify("account/login/completed",{{"loginId",current},{"success",false},{"error",auth}});
    }
    if(m=="account/logout"){
      if(msg.contains("params"))return 6;
      reply(json::object());
      notify("account/updated",{{"authMode",nullptr}});
    }
    if(m=="thread/memory/read"&&msg["params"]["threadId"]=="tid")reply({{"summary","sample summary"}});
    if(m=="memory/status")reply({{"v2Ready",true},{"v2ConsolidatedThreads",33}});
    if(m=="thread/memoryMode/set"&&msg["params"]["mode"]=="disabled")reply(json::object());
    if(m=="mcpServer/tool/call"&&msg["params"]["tool"]=="demo")reply(json::parse(R"({"content":[{"type":"text","text":"test fixture"}]})"));
    if(m=="plugin/install"&&msg["params"]["pluginName"]=="sample")reply({{"appsNeedingAuth",json::array()}});
    if(m=="skills/list"){
      if(!msg["params"]["cwds"].is_array())return 10;
      reply(json::parse(R"({"data":[{"skills":[{"name":"edit-tools","description":"FAKE_SENSITIVE","scope":"repo","enabled":true,"path":"FAKE_SENSITIVE"}],"errors":[{"message":"FAKE_SENSITIVE"}]}]})"));
    }
    if(m=="plugin/list"){
      if(!msg["params"]["cwds"].is_array())return 11;
      reply(json::parse(R"({"marketplaces":[{"name":"catalog","path":"FAKE_SENSITIVE","plugins":[{"name":"Installed","enabled":false,"installed":true},{"name":"Remote","enabled":false,"installed":false},{"name":"sk-FAKE_SENSITIVE","installed":true}]}]})"));
    }
    if(m=="mcpServerStatus/list"){
      if(msg["params"]["threadId"]!="tid")return 12;
      if(!msg["params"].contains("cursor"))reply(json::parse(R"({"data":[{"name":"alpha","authStatus":"oAuth","runtimeStatus":"connected","httpUrl":"FAKE_SENSITIVE","tools":{"hidden":{"schema":"FAKE_SENSITIVE"}}}],"nextCursor":"extra"})"));
      else reply(json::parse(R"({"data":[{"name":"beta","toolsError":"FAKE_SENSITIVE","runtimeStatus":"disabled"}]})"));
    }
    if(m=="thread/name/set"||m=="thread/archive"){
      if(msg["params"]["threadId"]!="forked")return 13;
      if(m=="thread/name/set"&&msg["params"]["name"]!="новый чат")return 14;
      reply(json::object());
    }
    if(m=="review/start"){
      auto& args=msg["params"];
      if(args["threadId"]!="tid" || args["delivery"]!="inline" || args["target"]["type"]!="uncommittedChanges")return 15;
      reply(json::parse(R"({"reviewThreadId":"tid","turn":{"id":"review-turn"}})"));
      notify("item/completed",json::parse(R"({"threadId":"tid","turnId":"review-turn","item":{"type":"exitedReviewMode","id":"summary","review":"review summary"}})"));
      notify("turn/completed",json::parse(R"({"threadId":"tid","turn":{"id":"review-turn","status":"completed"}})"));
    }
    if(m=="thread/start"||m=="thread/resume"||m=="thread/fork") {
        auto r=json::parse(R"({"thread":{"id":"tid","turns":[{"items":[{"type":"userMessage","content":[{"type":"text","text":"X"}]},{"type":"agentMessage","text":"Y"}]}]},"sandbox":{"type":"workspaceWrite","networkAccess":false},"approvalPolicy":"on-request","approvalsReviewer":"user"})");
        if(msg["params"]["sandbox"]=="read-only") r["sandbox"]["type"]="readOnly";
        if(m=="thread/fork"){
            if(msg["params"]["threadId"]!="tid" ||msg["params"]["sandbox"]!="read-only")return 16;
            r["thread"]["id"]="forked";
        }
        reply(r);
    }
    if(m=="turn/start") {
        ++turnIdx;
        reply({{"turn",{{"id","turn"}}}});
        if(turnIdx==3)continue;
        auto d=p; d["delta"]="HELLO";
        notify("item/agentMessage/delta",d);
        d["diff"]="diff";
        notify("turn/diff/updated",d);
        d["command"]="test";
        send({{"id","request"},{"method","item/commandExecution/requestApproval"},{"params",d}});
    }
    if(m.empty() && id=="request") {
        if(msg["result"]["decision"]!=(turnIdx==1?"accept":"decline"))return 3;
        notify("item/completed",{{"threadId","tid"},{"turnId","turn"},{"item",{{"type","agentMessage"},{"id","item"},{"text","HELLO"}}}});
        notify("turn/completed",{{"threadId","tid"},{"turn",{{"id","turn"},{"status","completed"}}}});
    }
    if(m=="turn/interrupt"){
        reply(json::object());
        notify("turn/completed",{{"threadId","tid"},{"turn",{{"id","turn"},{"status","interrupted"}}}});
    }
 }
 return 0;
}
int wmain(int argc, wchar_t** argv){
 if(argc>1 && (wstring(argv[1])==L"app-server"||wstring(argv[1])==L"--listen"))return mock();
 bool real=argc==2;
 if(!srv::validBrowserUrl(auth))return 20;
 if(!srv::validBrowserUrl("https://chatgpt.com/oauth/authorize?redirect_uri=http://localhost:1457/auth/callback"))return 21;
 for(auto bad:{auth+"&invalid=%0a",auth+" ",auth+"\"",auth+"&trailing=%",auth+"&redirect_uri=http://localhost:1455/auth/callback",
          string("http://auth.openai.com/oauth/authorize?")+auth.substr(auth.find('?')+1),
          string("https://auth.openai.com.extra.example/oauth/authorize?")+auth.substr(auth.find('?')+1),
          string("https://auth.openai.com@evil.example/oauth/authorize?")+auth.substr(auth.find('?')+1),
          string("https://auth.openai.com/oauth/authorize?redirect_uri=http://evil.example:1455/auth/callback")})
   if(srv::validBrowserUrl(bad))return 22;
 wchar_t cwd[1024]{}; GetCurrentDirectoryW(1024,cwd);
 wchar_t self[1024]{}; GetModuleFileNameW(nullptr,self,1024);
 srv::start(real?argv[1]:self);
 srv::listModels();srv::listThreads(u8(cwd));
 bool ok=check(15);
 if(real && ok){ srv::resume("",u8(cwd),false); ok=check(128); } if(!real && ok) {
    srv::login();srv::send(u8(cwd),"mock","hello","",true,{"img.png"});
    ok=check(256|16|32|64);
    if(ok){srv::cancelLogin();ok=check(2048);}
    if(ok){signals&=~2048;srv::browserLogin();srv::cancelLogin();ok=check(2048)&&browsers==0;}
    if(ok){signals&=~2048;srv::browserLogin();ok=check(2048|16384)&&browsers==0;}
    if(ok){srv::browserLogin();ok=check(512|8192)&&browsers==1;}
    if(ok){srv::logout();ok=check(4096);}
    if(ok){srv::resume("tid",u8(cwd),false);ok=check(128);}
    if(ok){signals&=~16; srv::send(u8(cwd),"","more","tid",false,{});ok=check(16)&&confirms==1;}
    if(ok){signals&=~16; srv::send(u8(cwd),"","cancel","tid",false,{}); Sleep(150); srv::cancel();ok=check(16);}
    if(ok){
        srv::control("thread/memory/read",{{"threadId","tid"}});srv::control("memory/status",json::object());
        srv::control("thread/memoryMode/set",{{"threadId","tid"},{"mode","disabled"}});
        srv::control("mcpServer/tool/call",{{"threadId","tid"},{"server","alpha"},{"tool","demo"}});
        srv::control("plugin/install",{{"pluginName","sample"},{"remoteMarketplaceName","mock"}});
        ok=check(4194304|8388608|16777216|33554432|67108864);
    }
    if(ok){for(auto kind:{"skills","plugins","mcp"})srv::inventory(kind,u8(cwd));ok=check(32768|65536|131072);}
    if(ok){signals&=~16;srv::review("tid",u8(cwd));ok=check(16|2097152);}
    if(ok){srv::forkThread("tid",u8(cwd),false);ok=check(262144);}
    if(ok){srv::renameThread("forked","новый чат");ok=check(524288);}
    if(ok){srv::archiveThread("forked");ok=check(1048576);}
 }
 auto connection=srv::detail::active;
 srv::stop();
 for(int i=0;i<60&&!connection->finished;++i) Sleep(50);
 cerr<<"finished "<<connection->finished<<" test "<<ok<<endl;
 return ok&&connection->finished?0:1;
}



