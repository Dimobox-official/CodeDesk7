#pragma once
#include "common.hpp"
#include "storage.hpp"
#include <commctrl.h>
#include <commdlg.h>
#include <string_view>
#include <set>
#include <stdexcept>
#include <cwctype>

namespace importchat {
using std::string;
using std::wstring;
using std::string_view;
using std::vector;
using std::size_t;
constexpr size_t MiB=1024u*1024u, maxFile=128*MiB, maxChat=8*MiB;
constexpr size_t maxConversations=10000, maxMessages=100000, maxSelected=100;
struct Chat {
    string id, title;
    json items=json::array();
    size_t bytes=0;
    bool duplicate=false, marked=false;
};
struct Catalog {
    vector<Chat> chats;
    size_t skipped=0, bytes=0, messages=0;
    std::set<string> ids;
};
struct Failure { const wchar_t* text; };
struct Oversize {};
struct Cancelled {};
inline const json& member(const json& o,const char* key) {
    static const json nil;
    auto it=o.find(key);
    return it==o.end()?nil:*it;
}
inline void checkCancel(const std::atomic<bool>* flag) {
    if(flag && flag->load()) throw Cancelled{};
}
inline string heading(const string& raw) {
    auto title=wide(raw.substr(0,800));
    for(auto& c:title)
        if(c<32 || (c>=0x202a && c<=0x202e) || (c>=0x2066 && c<=0x2069)) c=L' ';
    auto start=title.find_first_not_of(L' ');
    if(start==wstring::npos)return {};
    title=title.substr(start,140);
    if(!title.empty() && title.back()>=0xd800 && title.back()<=0xdbff)title.pop_back();
    return u8(title);
}
// A deterministic, profile-local file name. The source id is never used as a path.
// A later export of the same conversation cannot replace a continued local chat.
inline string copyId(const string& kind,const string& cwd,const string& source,const json& items){
    auto folder=wide(cwd);
    for(auto& c:folder)if(c==L'/')c=L'\\';
    while(folder.size()>3 && folder.back()==L'\\')folder.pop_back();
    if(!folder.empty())CharLowerBuffW(folder.data(),DWORD(folder.size()));
    string input="CodeDesk7 import v1\n"+kind+"\n"+u8(folder)+"\n"+
                 (source.empty()?"messages\n"+items.dump():"id\n"+source);
    HCRYPTPROV provider=0;
    HCRYPTHASH hash=0;
    BYTE digest[32]{};
    DWORD len=sizeof(digest);
    bool ok=CryptAcquireContextW(&provider,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT) &&
            CryptCreateHash(provider,CALG_SHA_256,0,0,&hash) &&
            CryptHashData(hash,reinterpret_cast<const BYTE*>(input.data()),DWORD(input.size()),0) &&
            CryptGetHashParam(hash,HP_HASHVAL,digest,&len,0) && len==sizeof(digest);
    SecureZeroMemory(input.data(),input.size());
    if(hash)CryptDestroyHash(hash);
    if(provider)CryptReleaseContext(provider,0);
    if(!ok)throw Failure{L"Windows не смогла создать идентификатор копии."};
    constexpr char digits[]="0123456789ABCDEF";
    string id;
    for(int i=0;i<16;++i){
        if(i==4 || i==6 || i==8 || i==10)id+='-';
        id+=digits[digest[i]>>4];id+=digits[digest[i]&15];
    }
    return id;
}
inline bool exists(const string& id) {
    const auto path=storage::file(id);
    if(path.empty())throw Failure{L"Не удалось определить папку локального профиля."};
    if(GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES)return true;
    DWORD last=GetLastError();
    if(last!=ERROR_FILE_NOT_FOUND && last!=ERROR_PATH_NOT_FOUND)
        throw Failure{L"Нет доступа к папке локального профиля."};
    return false;
}
enum class Result {saved,duplicate,failed};
inline Result save(const Chat& chat,const string& cwd) {
    if(chat.items.empty() || chat.id.empty())return Result::failed;
    auto key=L"Local\\CodeDesk7Import-"+wide(chat.id);
    HANDLE lock=CreateMutexW(nullptr,FALSE,key.c_str());
    if(!lock)return Result::failed;
    auto status=WaitForSingleObject(lock,1000);
    Result res=Result::failed;
    if(status==WAIT_OBJECT_0 || status==WAIT_ABANDONED){
        try {
            if(exists(chat.id))res=Result::duplicate;
            else if(storage::save(chat.id,cwd,chat.items,chat.title,false))res=Result::saved;
        }catch(...){}
        ReleaseMutex(lock);
    }
    CloseHandle(lock);
    return res;
}
inline void add(Chat& chat,const string& role,string text) {
    if(role!="user" && role!="assistant")return;
    if(text.find_first_not_of(" \n\t\r")==string::npos)return;
    std::replace(text.begin(),text.end(),'\0',' ');
    if(chat.items.size()>=5000 || text.size()>maxChat-chat.bytes)throw Oversize{};
    chat.bytes+=text.size();
    chat.items.push_back({{"role",role},{"text",std::move(text)}});
}
inline void keep(Catalog& out,Chat chat,const string& kind,const string& cwd,const string& source) {
    if(chat.items.empty()){++out.skipped;return;}
    if(out.chats.size()>=maxConversations || chat.bytes>64*MiB-out.bytes ||
       chat.items.size()>maxMessages-out.messages)
        throw Failure{L"Слишком большой объём истории. Для одного импорта доступно до 10 000 чатов, 100 000 сообщений и 64 МиБ текста."};
    if(chat.title.empty())chat.title=heading(str(chat.items[0],"text"));
    if(chat.title.empty())chat.title=kind=="codex"?"Сеанс Codex":"Чат ChatGPT";
    chat.id=copyId(kind,cwd,source,chat.items);
    if(!out.ids.insert(chat.id).second){++out.skipped;return;}
    chat.duplicate=exists(chat.id);
    out.messages+=chat.items.size();
    out.bytes+=chat.bytes;
    out.chats.push_back(std::move(chat));
}
// Bound the depth and token count before building the DOM. Only one conversation
// is parsed at a time, keeping a large export usable in a 32-bit process.
inline size_t objectEnd(string_view s,size_t pos,const std::atomic<bool>* cancel,bool* tooBig=nullptr) {
    if(pos>=s.size() || s[pos]!='{')throw Failure{L"Ожидался объект JSON."};
    size_t start=pos,tokens=0,depth=0;
    bool quote=false,escape=false;
    for(;pos<s.size();++pos) {
        if((pos&65535)==0)checkCancel(cancel);
        char c=s[pos];
        if(quote) {
            if(escape)escape=false;
            else if(c=='\\')escape=true;
            else if(c=='"')quote=false;
        } else if(c=='"')quote=true;
        else if(c=='{' || c=='[') {
            if(++depth>100)throw Failure{L"Слишком большая вложенность JSON."};
            ++tokens;
        } else if(c==',' || c==':')++tokens;
        else if(c=='}' || c==']') {
            if(!depth)break;
            if(!--depth) {
                if(tokens>350000 || pos-start>=24*MiB){if(tooBig)*tooBig=true;else throw Oversize{};}
                return pos+1;
            }
        }
    }
    throw Failure{L"Файл JSON повреждён или обрывается."};
}
inline json parseRecord(string_view piece) {
    auto o=json::parse(piece.begin(),piece.end(),nullptr,false);
    if(!o.is_object())throw Failure{L"Некорректный JSON. Нужен исходный файл UTF-8 без ручного редактирования."};
    return o;
}
inline void fromChatGPT(Catalog& out,const json& obj,const string& cwd) {
    const auto& nodes=member(obj,"mapping");
    string id=str(obj,"current_node");
    if(!nodes.is_object() || id.empty() || nodes.size()>30000){++out.skipped;return;}
    vector<const json*> order;
    std::set<string> visited;
    while(!id.empty()){
        auto it=nodes.find(id);
        if(it==nodes.end() || !it->is_object() || !visited.insert(id).second) {
            ++out.skipped; return;
        }
        order.push_back(&member(*it,"message"));
        if(!member(*it,"parent").is_null() && !member(*it,"parent").is_string()){++out.skipped;return;}
        id=str(*it,"parent");
    }
    Chat chat;
    chat.title=heading(str(obj,"title"));
    for(auto p=order.rbegin();p!=order.rend();++p) {
        const auto& m=**p;
        const auto& content=member(m,"content");
        auto role=str(member(m,"author"),"role");
        if((role!="user" && role!="assistant") || member(member(m,"metadata"),"is_visually_hidden_from_conversation")==true ||
           str(m,"recipient","all")!="all" || str(m,"channel")=="analysis")continue;
        auto kind=str(content,"content_type","text");
        if(kind!="text" && kind!="multimodal_text")continue;
        string text;
        for(const auto& part:member(content,"parts")){
            string fragment;
            if(part.is_string())fragment=part.get<string>();
            else if(str(part,"content_type")=="text")fragment=str(part,"text");
            if(fragment.empty())continue;
            if(!text.empty())text+='\n';
            text+=fragment;
        }
        if(text.empty())text=str(content,"text");
        add(chat,role,std::move(text));
    }
    auto source=str(obj,"conversation_id");
    if(source.empty())source=str(obj,"id");
    keep(out,std::move(chat),"chatgpt",cwd,source);
}
inline string_view trim(string_view s) {
    const auto first=s.find_first_not_of(" \n\t\r");
    if(first==string_view::npos)return {};
    return s.substr(first,s.find_last_not_of(" \n\t\r")-first+1);
}
inline void rollout(Catalog& out,string_view data,const string& cwd,const std::atomic<bool>* cancel) {
    struct Line { bool event; string role,text; };
    vector<Line> lines;
    string session;
    bool userEvent=false,assistantEvent=false;
    size_t bytes=0;
    while(!data.empty()){
        checkCancel(cancel);
        auto n=data.find('\n');
        auto row=trim(data.substr(0,n));
        data.remove_prefix(n==string_view::npos?data.size():n+1);
        if(row.empty())continue;
        if(objectEnd(row,0,cancel)!=row.size())throw Failure{L"В строке JSONL найдено несколько объектов."};
        auto obj=parseRecord(row);
        const auto& body=member(obj,"payload");
        auto type=str(obj,"type"),kind=str(body,"type");
        if(type=="session_meta") {
            if(!session.empty() && session!=str(body,"id"))
                throw Failure{L"В одном файле ожидается один сеанс Codex."};
            session=str(body,"id");continue;
        }
        bool event=type=="event_msg";
        string role,text;
        if(event && (kind=="user_message" || kind=="agent_message")) {
            role=kind=="user_message"?"user":"assistant";
            text=str(body,"message");
        } else if(type=="response_item" && kind=="message"){
            role=str(body,"role");
            if((role!="user" && role!="assistant") || str(body,"channel")=="analysis")continue;
            for(const auto& part:member(body,"content")){
                auto partType=str(part,"type");
                if(partType!="input_text" && partType!="output_text" && partType!="text")continue;
                if(!text.empty())text+='\n';
                text+=str(part,"text");
            }
            auto clean=trim(text);
            if(role=="user" && (clean.find("<environment_context>")==0 ||
                clean.find("# AGENTS.md instructions")==0 || clean.find("<permissions instructions>")==0 ||
                clean.find("<collaboration_mode>")==0 || clean.find("<user_instructions>")==0))continue;
        } else continue;
        if(trim(text).empty())continue;
        if(event) { if(role=="user")userEvent=true;else assistantEvent=true; }
        bytes+=text.size();
        if(bytes>32*MiB || lines.size()>=20000)throw Oversize{};
        lines.push_back({event,std::move(role),std::move(text)});
    }
    if(session.empty())throw Failure{L"В файле нет идентификатора сеанса Codex (session_meta)."};
    Chat chat;
    for(auto& line:lines) {
        // Current rollouts repeat visible messages under response_item and
        // event_msg. Prefer the visible channel for each role when present.
        if(!line.event && (line.role=="user"?userEvent:assistantEvent))continue;
        add(chat,line.role,std::move(line.text));
    }
    keep(out,std::move(chat),"codex",cwd,session);
}
inline Catalog parse(string_view data,bool isRollout,const string& cwd,const std::atomic<bool>* cancel=nullptr) {
    if(data.empty() || data.size()>maxFile)throw Failure{L"Выберите непустой файл размером до 128 МиБ."};
    if(data.substr(0,3)=="\xef\xbb\xbf")data.remove_prefix(3);
    data=trim(data);
    Catalog out;
    if(isRollout) {
        try{rollout(out,data,cwd,cancel);}catch(const Oversize&){throw Failure{L"Слишком большой сеанс Codex. Допускается до 8 МиБ текста и 5 000 сообщений."};}
    } else {
        if(data.size()<2 || data.front()!='[' || data.back()!=']')
            throw Failure{L"Выберите распакованный conversations.json из экспорта ChatGPT."};
        data=trim(data.substr(1,data.size()-2));
        while(!data.empty()) {
            checkCancel(cancel);
            bool big=false;
            auto end=objectEnd(data,0,cancel,&big);
            try{if(big)throw Oversize{};fromChatGPT(out,parseRecord(data.substr(0,end)),cwd);}
            catch(const Oversize&){++out.skipped;}
            data.remove_prefix(end);
            auto pos=data.find_first_not_of(" \n\t\r");
            if(pos==string_view::npos)break;
            if(data[pos]!=',')throw Failure{L"В файле JSON пропущен разделитель."};
            pos=data.find_first_not_of(" \n\t\r",pos+1);
            if(pos==string_view::npos)throw Failure{L"Неверное окончание массива JSON."};
            data.remove_prefix(pos);
        }
    }
    if(out.chats.empty())throw Failure{L"Нет доступных текстовых бесед. Проверьте формат и ограничения размера."};
    return out;
}
inline Catalog load(const wstring& path,const string& cwd,const std::atomic<bool>* cancel=nullptr) {
    if(path.size()<4 || path[1]!=L':' || path[2]!=L'\\' || path.find(L':',2)!=wstring::npos)
        throw Failure{L"Выберите локальный файл."};
    auto drive=GetDriveTypeW(path.substr(0,3).c_str());
    if(drive!=DRIVE_FIXED && drive!=DRIVE_REMOVABLE)throw Failure{L"Поддерживаются только файлы на локальном диске."};
    for(size_t p=path.find(L'\\',3);p!=wstring::npos;p=path.find(L'\\',p+1)){
        auto dir=GetFileAttributesW(path.substr(0,p).c_str());
        if(dir==INVALID_FILE_ATTRIBUTES || (dir&FILE_ATTRIBUTE_REPARSE_POINT))
            throw Failure{L"Выберите файл в обычной локальной папке без ссылок."};
    }
    auto name=path.substr(path.find_last_of(L'\\')+1);
    CharLowerBuffW(name.data(),DWORD(name.size()));
    bool isRollout=name.size()>14 && name.compare(0,8,L"rollout-")==0 && name.substr(name.size()-6)==L".jsonl";
    if(!isRollout && (name.size()<6 || name.substr(name.size()-5)!=L".json"))
        throw Failure{L"Нужен файл conversations.json или rollout-*.jsonl."};
    struct File { HANDLE h; ~File(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);} };
    File file{CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                          FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr)};
    BY_HANDLE_FILE_INFORMATION stat{};
    if(file.h==INVALID_HANDLE_VALUE || GetFileType(file.h)!=FILE_TYPE_DISK || !GetFileInformationByHandle(file.h,&stat) ||
       (stat.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE)))
        throw Failure{L"Не удалось прочитать локальный файл. Ссылки и облачные файлы без локальной копии не поддерживаются."};
    if(stat.nFileSizeHigh || !stat.nFileSizeLow || stat.nFileSizeLow>maxFile)
        throw Failure{L"Выберите непустой файл размером до 128 МиБ."};
    string data(stat.nFileSizeLow,'\0');
    for(size_t p=0;p<data.size();){
        checkCancel(cancel);DWORD got=0;
        if(!ReadFile(file.h,data.data()+p,DWORD(std::min<size_t>(MiB,data.size()-p)),&got,nullptr) || got==0)
            throw Failure{L"Не удалось дочитать файл."};
        p+=got;
    }
    CloseHandle(file.h);file.h=INVALID_HANDLE_VALUE;
    return parse(data,isRollout,cwd,cancel);
}

inline wstring preview(const Chat& chat) {
    constexpr size_t limit=64000;
    wstring text;
    for(const auto& item:chat.items) {
        text+=str(item,"role")=="user"?L"Вы\r\n":L"Ассистент\r\n";
        auto raw=str(item,"text");
        auto part=wide(raw.substr(0,limit*4));
        for(auto c:part){
            if(text.size()>=limit)break;
            if(c==L'\n' && !text.empty() && text.back()!=L'\r')text+=L'\r';
            text+=c;
        }
        if(text.size()>=limit){
            if(text.back()>=0xd800 && text.back()<=0xdbff)text.pop_back();
            text+=L"\r\n\r\nПоказано начало. При импорте сохранится весь доступный текст.";
            break;
        }
        text+=L"\r\n\r\n";
    }
    return text;
}

struct Dialog {
    HWND h{},intro{},filter{},list{},title{},body{},summary{},select{},ok{},close{};
    HBRUSH bg{},pane{};
    HFONT font{};
    COLORREF background{},surface{},ink{};
    wstring path,error;
    string folder;
    Catalog data;
    vector<size_t> visible;
    std::thread worker;
    std::atomic<bool> cancel{false};
    bool loading=true,saving=false,changing=false;
    size_t chosen=0,added=0,dupes=0,failed=0;
    constexpr static UINT ready=WM_APP+102;
    constexpr static int editId=110,listId=111,selectId=112;
    ~Dialog(){
        cancel=true;
        if(worker.joinable())worker.join();
        if(font)DeleteObject(font);
        if(bg)DeleteObject(bg);
        if(pane)DeleteObject(pane);
    }
    HWND control(const wchar_t* cls,int id,const wchar_t* text,DWORD style,DWORD ex=0) {
        auto w=CreateWindowExW(ex,cls,text,WS_CHILD|WS_VISIBLE|style,0,0,1,1,h,
             reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
        if(!w)throw Failure{L"Не удалось создать окно импорта."};
        SendMessageW(w,WM_SETFONT,WPARAM(font),FALSE);
        return w;
    }
    void layout() {
        if(!close)return;
        RECT rc{};GetClientRect(h,&rc);
        int w=rc.right,hgt=rc.bottom,left=std::max(230,(w-54)*39/100),right=w-left-50;
        MoveWindow(intro,16,12,w-32,49,TRUE);
        MoveWindow(filter,16,68,left,27,TRUE);
        MoveWindow(title,left+34,70,right,25,TRUE);
        MoveWindow(list,16,103,left,hgt-195,TRUE);
        MoveWindow(body,left+34,103,right,hgt-195,TRUE);
        ListView_SetColumnWidth(list,0,left-23);
        MoveWindow(summary,16,hgt-84,w-32,26,TRUE);
        MoveWindow(select,16,hgt-47,205,32,TRUE);
        MoveWindow(ok,w-343,hgt-47,197,32,TRUE);
        MoveWindow(close,w-134,hgt-47,118,32,TRUE);
    }
    void update() {
        auto status=L"Выбрано "+std::to_wstring(chosen)+L" из "+std::to_wstring(data.chats.size())+
            L"    ·    За один раз до 100    ·    Пропущено при чтении "+std::to_wstring(data.skipped);
        SetWindowTextW(summary,status.c_str());
        SetWindowTextW(select,chosen?L"Снять все отметки":L"Отметить видимые");
        EnableWindow(ok,chosen>0 && !saving);
    }
    void show(int row) {
        if(row<0 || size_t(row)>=visible.size()) {
            SetWindowTextW(title,L"Нет совпадений");
            SetWindowTextW(body,L"");return;
        }
        auto& chat=data.chats[visible[row]];
        auto text=(chat.duplicate?L"Копия уже есть   ·   ":L"Предпросмотр   ·   ")+
                   std::to_wstring(chat.items.size())+L" сообщ.";
        SetWindowTextW(title,text.c_str());
        SetWindowTextW(body,preview(chat).c_str());
        SendMessageW(body,EM_SETSEL,0,0);
        SendMessageW(body,EM_SCROLLCARET,0,0);
    }
    void rebuild(){
        changing=true;
        wchar_t query[201]{};
        GetWindowTextW(filter,query,201);
        CharLowerBuffW(query,DWORD(wcslen(query)));
        SendMessageW(list,WM_SETREDRAW,FALSE,0);
        ListView_DeleteAllItems(list);
        visible.clear();
        for(size_t i=0;i<data.chats.size();++i){
            auto& chat=data.chats[i];
            auto label=wide(chat.title);
            if(query[0]){
                auto cmp=label;CharLowerBuffW(cmp.data(),DWORD(cmp.size()));
                if(cmp.find(query)==wstring::npos)continue;
            }
            if(chat.duplicate)label=L"[Есть] "+label;
            LVITEMW item{};
            item.mask=LVIF_TEXT;item.iItem=int(visible.size());item.pszText=label.data();
            int row=ListView_InsertItem(list,&item);
            if(row<0)break;
            visible.push_back(i);
            ListView_SetCheckState(list,row,chat.marked);
        }
        if(!visible.empty())ListView_SetItemState(list,0,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
        SendMessageW(list,WM_SETREDRAW,TRUE,0);
        InvalidateRect(list,nullptr,TRUE);changing=false;
        show(visible.empty()?-1:0);update();
    }
    void change(const NMLISTVIEW& ev) {
        if(changing || loading || saving || ev.iItem<0 || size_t(ev.iItem)>=visible.size())return;
        auto& chat=data.chats[visible[ev.iItem]];
        if((ev.uNewState^ev.uOldState)&LVIS_STATEIMAGEMASK){
            bool checked=(ev.uNewState&LVIS_STATEIMAGEMASK)==INDEXTOSTATEIMAGEMASK(2);
            if(checked && (chat.duplicate || (chosen>=maxSelected && !chat.marked))){
                changing=true;ListView_SetCheckState(list,ev.iItem,FALSE);changing=false;
                SetWindowTextW(summary,chat.duplicate?L"Копия уже есть в этом профиле и проекте. Существующий чат останется без изменений.":
                               L"За один раз можно выбрать до 100 чатов.");
            } else if(checked!=chat.marked) {
                chat.marked=checked;
                if(checked)++chosen;else --chosen;
                update();
            }
            changing=true;
            ListView_SetItemState(list,ev.iItem,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
            changing=false;
            show(ev.iItem);
        } else if((ev.uNewState&LVIS_SELECTED) && !(ev.uOldState&LVIS_SELECTED)) show(ev.iItem);
    }
    void controls(bool enabled){
        for(HWND w:{filter,list,select,ok})EnableWindow(w,enabled);
    }
    void init() {
        SetWindowTextW(h,L"Импорт истории   ·   CodeDesk 7");
        font=CreateFontW(-15,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                         CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        intro=control(L"STATIC",0,L"Отметьте беседы для локальной копии. Сохраняется текст активной ветки без вложений.\r\nПри импорте отправки нет. Если продолжить чат, история может попасть в запрос модели.",SS_NOPREFIX);
        filter=control(L"EDIT",editId,L"",WS_TABSTOP|ES_AUTOHSCROLL,WS_EX_CLIENTEDGE);
        SendMessageW(filter,EM_SETLIMITTEXT,200,0);
        SendMessageW(filter,EM_SETCUEBANNER,TRUE,LPARAM(L"Поиск по названию"));
        title=control(L"STATIC",0,L"Предпросмотр",SS_NOPREFIX|SS_ENDELLIPSIS);
        list=control(WC_LISTVIEWW,listId,L"",LVS_REPORT|LVS_NOCOLUMNHEADER|LVS_SINGLESEL|LVS_SHOWSELALWAYS|WS_TABSTOP,WS_EX_CLIENTEDGE);
        ListView_SetExtendedListViewStyle(list,LVS_EX_CHECKBOXES|LVS_EX_DOUBLEBUFFER|LVS_EX_FULLROWSELECT);
        ListView_SetBkColor(list,surface);ListView_SetTextBkColor(list,surface);ListView_SetTextColor(list,ink);
        LVCOLUMNW col{};col.mask=LVCF_WIDTH;col.cx=240;
        ListView_InsertColumn(list,0,&col);
        body=control(L"EDIT",0,L"",WS_TABSTOP|ES_MULTILINE|ES_READONLY|WS_VSCROLL|ES_AUTOVSCROLL,WS_EX_CLIENTEDGE);
        SendMessageW(body,EM_SETLIMITTEXT,70000,0);
        summary=control(L"STATIC",0,L"Чтение файла…",SS_ENDELLIPSIS|SS_NOPREFIX);
        select=control(L"BUTTON",selectId,L"Отметить видимые",WS_TABSTOP|BS_PUSHBUTTON);
        ok=control(L"BUTTON",IDOK,L"Импортировать",WS_TABSTOP|BS_DEFPUSHBUTTON);
        close=control(L"BUTTON",IDCANCEL,L"Отмена",WS_TABSTOP|BS_PUSHBUTTON);
        controls(false);
        RECT desk{};
        MONITORINFO mon{sizeof(mon)};
        if(GetMonitorInfoW(MonitorFromWindow(GetParent(h),MONITOR_DEFAULTTONEAREST),&mon))desk=mon.rcWork;
        else SystemParametersInfoW(SPI_GETWORKAREA,0,&desk,0);
        int w=std::min<int>(990,desk.right-desk.left-24),y=std::min<int>(660,desk.bottom-desk.top-24);
        SetWindowPos(h,nullptr,(desk.left+desk.right-w)/2,(desk.top+desk.bottom-y)/2,w,y,SWP_NOZORDER);
        layout();
        worker=std::thread([this]{
            try{data=load(path,folder,&cancel);}
            catch(const Failure& e){error=e.text;}
            catch(const Cancelled&){}
            catch(...){error=L"Не удалось обработать файл. Проверьте формат и размер экспорта.";}
            PostMessageW(h,ready,0,0);
        });
    }
    void commit() {
        if(!chosen || saving || loading)return;
        auto target=folder.empty()?wstring(L"Без проекта"):wide(folder);
        wstring note=L"Создать локальные копии в текущем профиле?\n\nЧатов выбрано "+std::to_wstring(chosen)+
                     L"\nПроект · "+target+L"\n\nСовпадения будут пропущены. Исходный файл не изменится.";
        if(MessageBoxW(h,note.c_str(),L"Импорт истории",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)return;
        controls(false);EnableWindow(close,FALSE);
        SetWindowTextW(summary,L"Сохранение локальных копий с защитой Windows…");
        saving=true;
        worker=std::thread([this]{
            for(auto& chat:data.chats)if(chat.marked){
                try {
                    switch(save(chat,folder)){
                    case Result::saved:++added;break;
                    case Result::duplicate:++dupes;break;
                    default:++failed;break;
                    }
                }catch(...){++failed;}
            }
            PostMessageW(h,ready,0,0);
        });
    }
    void complete() {
        if(worker.joinable())worker.join();
        if(cancel){EndDialog(h,IDCANCEL);return;}
        if(!error.empty()) {
            MessageBoxW(h,error.c_str(),L"Импорт истории",MB_ICONWARNING);
            EndDialog(h,IDCANCEL);return;
        }
        if(saving){
            auto report=L"Создано копий · "+std::to_wstring(added)+L"\nУже есть · "+std::to_wstring(dupes)+
                L"\nНе удалось сохранить · "+std::to_wstring(failed);
            MessageBoxW(h,report.c_str(),L"Импорт завершён",failed?MB_ICONWARNING:MB_ICONINFORMATION);
            EndDialog(h,IDOK);return;
        }
        loading=false;
        controls(true);rebuild();SetFocus(list);
    }
    INT_PTR handle(UINT m,WPARAM w,LPARAM l) {
        switch(m) {
        case WM_INITDIALOG:init();return TRUE;
        case WM_SIZE:layout();return TRUE;
        case WM_GETMINMAXINFO:{
            auto p=reinterpret_cast<MINMAXINFO*>(l);p->ptMinTrackSize={660,440};return TRUE;
        }
        case WM_CTLCOLORDLG:return INT_PTR(bg);
        case WM_CTLCOLOREDIT:case WM_CTLCOLORSTATIC:{
            auto dc=HDC(w);bool field=HWND(l)==filter || HWND(l)==body;
            SetBkColor(dc,field?surface:background);SetTextColor(dc,ink);
            return INT_PTR(field?pane:bg);
        }
        case ready:complete();return TRUE;
        case WM_NOTIFY:{
            auto hdr=reinterpret_cast<NMHDR*>(l);
            if(hdr->hwndFrom==list && hdr->code==LVN_ITEMCHANGED)
                change(*reinterpret_cast<NMLISTVIEW*>(l));
            break;
        }
        case WM_COMMAND:
            if(LOWORD(w)==IDCANCEL){SendMessageW(h,WM_CLOSE,0,0);return TRUE;}
            if(loading || saving)return TRUE;
            if(LOWORD(w)==IDOK){commit();return TRUE;}
            if(LOWORD(w)==editId && HIWORD(w)==EN_CHANGE){rebuild();return TRUE;}
            if(LOWORD(w)==selectId){
                if(chosen){
                    chosen=0;
                    for(auto& chat:data.chats)chat.marked=false;
                }else for(size_t index:visible) {
                    auto& chat=data.chats[index];
                    if(chat.duplicate)continue;
                    chat.marked=true;
                    if(++chosen==maxSelected)break;
                }
                rebuild();return TRUE;
            }
            break;
        case WM_CLOSE:
            if(saving)return TRUE;
            if(loading){cancel=true;EnableWindow(close,FALSE);SetWindowTextW(summary,L"Остановка…");}
            else EndDialog(h,IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
    static INT_PTR CALLBACK procedure(HWND wnd,UINT m,WPARAM w,LPARAM l) {
        auto d=reinterpret_cast<Dialog*>(GetWindowLongPtrW(wnd,DWLP_USER));
        if(m==WM_INITDIALOG) {
            d=reinterpret_cast<Dialog*>(l);
            d->h=wnd;SetWindowLongPtrW(wnd,DWLP_USER,LONG_PTR(d));
        }
        if(!d)return FALSE;
        try{return d->handle(m,w,l);}
        catch(...){
            d->cancel=true;
            if(d->worker.joinable())d->worker.join();
            MessageBoxW(wnd,L"Не удалось открыть или обработать файл импорта.",L"Импорт",MB_ICONWARNING);
            EndDialog(wnd,IDCANCEL);return TRUE;
        }
    }
};
inline void manage(HWND owner,const wstring& cwd,bool dark) {
    wchar_t file[32768]{};
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner=owner;ofn.lpstrFile=file;ofn.nMaxFile=32768;
    ofn.lpstrTitle=L"Выберите conversations.json или rollout-*.jsonl";
    ofn.lpstrFilter=L"История ChatGPT и Codex\0*.json;rollout-*.jsonl\0Экспорт ChatGPT\0*.json\0Сеанс Codex\0rollout-*.jsonl\0\0";
    ofn.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_FILEMUSTEXIST|OFN_HIDEREADONLY|
              OFN_DONTADDTORECENT|OFN_NODEREFERENCELINKS;
    if(!GetOpenFileNameW(&ofn))return;
    INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&cc);
    Dialog d;
    d.path=file;d.folder=u8(cwd);
    d.background=dark?RGB(31,33,38):RGB(245,247,250);
    d.surface=dark?RGB(40,43,48):RGB(255,255,255);
    d.ink=dark?RGB(237,241,247):RGB(26,33,45);
    d.bg=CreateSolidBrush(d.background);
    d.pane=CreateSolidBrush(d.surface);
    struct alignas(4) Template { DLGTEMPLATE header; WORD menu,cls,caption; } t{};
    t.header.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_CLIPCHILDREN|DS_MODALFRAME|DS_CENTER;
    t.header.cx=420;t.header.cy=280;
    if(DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&t.header,owner,Dialog::procedure,LPARAM(&d))==-1)
        MessageBoxW(owner,L"Не удалось создать окно импорта.",L"Импорт",MB_ICONWARNING);
}
} // namespace importchat
