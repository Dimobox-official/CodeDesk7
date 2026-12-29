// Private generated samples only. No account data, personal exports or network.
#ifndef TEST_UI
#define TEST_UI 1
#endif
#include "../src/importchat.hpp"
#include <iostream>
using namespace importchat;
using namespace std;
#define REQUIRE(ex) do{ if(!(ex)){cerr<<"CHECK: line "<<__LINE__<<endl;throw runtime_error("test failed");}}while(0)
struct Temp {
    wstring dir;
    vector<wstring> files;
    Temp(){
        wchar_t cwd[1024]{};auto n=GetCurrentDirectoryW(1024,cwd);
        REQUIRE(n && n<1024);
        string key=storage::uid();REQUIRE(!key.empty());
        dir=wstring(cwd)+L"\\test-import-"+wide(key);
        REQUIRE(CreateDirectoryW(dir.c_str(),nullptr));
        storage::scratch=dir;
    }
    ~Temp(){for(auto& file:files)DeleteFileW(file.c_str());RemoveDirectoryW(dir.c_str());}
    wstring put(const wstring& name,const string& contents){
        auto path=dir+L"\\"+name;files.push_back(path);
        REQUIRE(storage::writeText(path,contents));return path;
    }
};
static const string exportExample=R"json([
 {"conversation_id":"safe-export","title":"Беседа № 1","current_node":"leaf","mapping":{
  "root":{"parent":null,"message":null},
  "intro":{"parent":"root","message":{"author":{"role":"system"},"content":{"parts":["not visible"]}}},
  "user":{"parent":"intro","message":{"author":{"role":"user"},"content":{"parts":["Первый вопрос","Строка с { } и \"кавычками\""]}}},
  "bad":{"parent":"user","message":{"author":{"role":"assistant"},"content":{"parts":["wrong branch"]}}},
  "secret":{"parent":"user","message":{"author":{"role":"assistant"},"metadata":{"is_visually_hidden_from_conversation":true},"content":{"parts":["hidden"]}}},
  "t":{"parent":"secret","message":{"author":{"role":"tool"},"content":{"parts":["private result"]}}},
  "leaf":{"parent":"t","message":{"author":{"role":"assistant"},"content":{"content_type":"multimodal_text","parts":[{"content_type":"image_asset_pointer","asset_pointer":"untrusted address"},{"content_type":"text","text":"Ответ"}]}}}
 }},
 {"id":"two","title":"Другой","current_node":"only","mapping":{"only":{"parent":null,"message":{"author":{"role":"user"},"content":{"parts":["hello"]}}}}},
 {"id":"bad1","current_node":"A","mapping":{"A":{"parent":"B"},"B":{"parent":"A"}}},
 {"id":"bad2","current_node":"A","mapping":{"A":{"parent":"missing","message":{"author":{"role":"user"},"content":{"parts":["invalid"]}}}}}
])json";
static const string session=R"json({"type":"session_meta","payload":{"id":"session-1","cwd":"private"}}
{"type":"response_item","payload":{"type":"message","role":"developer","content":[{"type":"input_text","text":"hidden"}]}}
{"type":"response_item","payload":{"type":"message","role":"user","content":[{"type":"input_text","text":"hello"}]}}
{"type":"event_msg","payload":{"type":"user_message","message":"hello"}}
{"type":"event_msg","payload":{"type":"agent_reasoning","text":"private"}}
{"type":"response_item","payload":{"type":"function_call","arguments":"private"}}
{"type":"event_msg","payload":{"type":"agent_message","message":"world"}}
{"type":"response_item","payload":{"type":"message","role":"assistant","content":[{"type":"output_text","text":"world"}]}}
)json";
void invalid(const string& s,bool r=false){
    try{parse(s,r,"");}catch(const Failure&){return;}REQUIRE(false);
}
void dialogTest(const wstring& path,bool dark) {
    INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_LISTVIEW_CLASSES};
    REQUIRE(InitCommonControlsEx(&cc));
    Dialog d;
    d.path=path;
    d.folder="demo";
    d.background=dark?RGB(31,33,38):RGB(245,247,250);
    d.surface=dark?RGB(40,43,48):RGB(255,255,255);
    d.ink=dark?RGB(237,241,247):RGB(26,33,45);
    d.bg=CreateSolidBrush(d.background);
    d.pane=CreateSolidBrush(d.surface);
    struct alignas(4) Template { DLGTEMPLATE header; WORD menu,cls,caption; } t{};
    t.header.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_CLIPCHILDREN|DS_MODALFRAME|DS_CENTER;
    t.header.cx=420;t.header.cy=280;
    auto h=CreateDialogIndirectParamW(GetModuleHandleW(nullptr),&t.header,nullptr,Dialog::procedure,LPARAM(&d));
    REQUIRE(h && !IsWindowVisible(h));
    auto start=GetTickCount64();
    while(d.loading && GetTickCount64()-start<5000) {
        MSG m{};
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}
        Sleep(5);
    }
    REQUIRE(!d.loading && d.visible.size()==2 && d.chosen==0);
    REQUIRE(GetWindowTextLengthW(d.body)>10 && !IsWindowEnabled(d.ok));
    ListView_SetCheckState(d.list,0,TRUE);
    REQUIRE(d.chosen==1 && IsWindowEnabled(d.ok));
    SetWindowTextW(d.filter,L"друг");
    REQUIRE(d.visible.size()==1 && d.chosen==1);
    SendMessageW(h,WM_COMMAND,Dialog::selectId,0);
    REQUIRE(d.chosen==0);
    DestroyWindow(h);
}
int main(){
    try{
        Temp t;
        const string cwd="C:\\Project";
        const string original="\xef\xbb\xbf"+exportExample;
        auto path=t.put(L"conversations.json",original);
        auto catalog=load(path,cwd);
        REQUIRE(catalog.chats.size()==2 && catalog.skipped==2);
        auto& chat=catalog.chats[0];
        REQUIRE(chat.items.size()==2 && chat.id.size()==36 && !chat.duplicate);
        REQUIRE(str(chat.items[0],"role")=="user" && str(chat.items[1],"text")=="Ответ");
        REQUIRE(preview(chat).find(L"wrong branch")==wstring::npos);
        REQUIRE(preview(chat).find(L"Первый вопрос")!=wstring::npos);
        REQUIRE(!exists(chat.id));
        dialogTest(path,false);dialogTest(path,true);
        REQUIRE(!exists(chat.id));
        t.files.push_back(storage::file(chat.id));
        REQUIRE(save(chat,cwd)==Result::saved);
        auto local=storage::read(chat.id);
        REQUIRE(str(local,"title")==chat.title && local["items"]==chat.items && str(local,"cwd")==cwd);
        REQUIRE(load(path,"c:\\project\\").chats[0].duplicate);
        REQUIRE(!load(path,"C:\\Elsewhere").chats[0].duplicate);
        REQUIRE(storage::save(chat.id,cwd,chat.items,"edited",true));
        REQUIRE(save(chat,cwd)==Result::duplicate);
        REQUIRE(str(storage::read(chat.id),"title")=="edited");
        auto retry=json::parse(exportExample);
        retry[0]["title"]="changed";retry.push_back(retry[0]);
        auto same=parse(retry.dump(),false,cwd);
        REQUIRE(same.chats.size()==2 && same.skipped==3 && same.chats[0].duplicate);
        auto codex=load(t.put(L"rollout-demo.jsonl",session),cwd);
        REQUIRE(codex.chats.size()==1 && codex.chats[0].items.size()==2);
        REQUIRE(str(codex.chats[0].items[0],"text")=="hello" && str(codex.chats[0].items[1],"text")=="world");
        REQUIRE(preview(codex.chats[0]).find(L"private")==wstring::npos);
        auto fallback=session.substr(0,session.find(R"({"type":"event_msg")"));
        REQUIRE(parse(fallback,true,cwd).chats[0].items.size()==1);
        invalid("[]");invalid("[{}]");invalid("[{]");invalid("[{\"title\":1},]");invalid("{}\n",true);
        invalid("[{\"a\":"+string(110,'[')+"0"+string(110,']')+"}]");
        Chat big;bool oversized=false;
        try{add(big,"user",string(maxChat+1,'z'));}catch(const Oversize&){oversized=true;}
        REQUIRE(oversized);
        atomic<bool> stop{true};bool cancelled=false;
        try{load(path,cwd,&stop);}catch(const Cancelled&){cancelled=true;}
        REQUIRE(cancelled);
        cout<<"PASS: hidden dialogs, ChatGPT branch, Codex rollout, duplicates, DPAPI, bounds, cancellation"<<endl;
        return 0;
    } catch(const Failure& e){cerr<<u8(e.text)<<endl;} catch(...){}
    return 1;
}
