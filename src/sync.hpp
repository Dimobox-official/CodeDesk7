#pragma once
#include "common.hpp"
#include "memory.hpp"
#include <functional>
#include <bcrypt.h>
#include <wincrypt.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <array>
#include <map>
#include <set>
#include <utility>
#include <cstring>

// Manual, append-only exchange of chat snapshots. The selected folder is
// the transport. No account data, DPAPI blobs, file paths or tools go there.
namespace syncdesk {
namespace detail {
using std::string;
using std::wstring;
namespace fs=localtools::impl;
struct Error { wstring text; };
inline void need(bool ok,const wchar_t* text){if(!ok)throw Error{text};}
inline void crypto(NTSTATUS status){
    need(status==0,L"Windows CNG не смогла выполнить шифрование. Синхронизация остановлена.");
}
inline constexpr size_t limit=12u*1024*1024;
inline constexpr size_t maxFiles=4096;
inline constexpr ULONGLONG rounds=600000;
inline bool guid(const string& s){
    if(s.size()!=36)return false;
    for(size_t i=0;i<36;i++){
        bool dash=i==8||i==13||i==18||i==23;
        if(dash?s[i]!='-':std::strchr("0123456789abcdefABCDEF",s[i])==nullptr||!s[i])return false;
    }
    return true;
}
inline string uid(){
    auto s=storage::uid();need(guid(s),L"Не удалось создать идентификатор.");return s;
}
inline PUCHAR ptr(const string& s){return reinterpret_cast<PUCHAR>(const_cast<char*>(s.data()));}
inline void wipe(string& s){if(!s.empty())SecureZeroMemory(s.data(),s.size());s.clear();}
inline void wipe(wstring& s){if(!s.empty())SecureZeroMemory(s.data(),s.size()*sizeof(wchar_t));s.clear();}
struct Secret {
    string value;
    ~Secret(){wipe(value);}
    Secret()=default;
    Secret(const Secret&)=delete;
};
struct Algorithm {
    BCRYPT_ALG_HANDLE h=nullptr;
    explicit Algorithm(LPCWSTR name,ULONG flags=0){crypto(BCryptOpenAlgorithmProvider(&h,name,nullptr,flags));}
    Algorithm(const Algorithm&)=delete;
    ~Algorithm(){if(h)BCryptCloseAlgorithmProvider(h,0);}
};
struct Hash {
    BCRYPT_HASH_HANDLE h=nullptr;
    ~Hash(){if(h)BCryptDestroyHash(h);}
};
inline string fingerprint(const string& value) {
    Algorithm sha(BCRYPT_SHA256_ALGORITHM);Hash hash;
    crypto(BCryptCreateHash(sha.h,&hash.h,nullptr,0,nullptr,0,0));
    crypto(BCryptHashData(hash.h,ptr(value),ULONG(value.size()),0));
    BYTE digest[32]{};
    crypto(BCryptFinishHash(hash.h,digest,sizeof(digest),0));
    const char* alphabet="0123456789abcdef";
    string out;
    for(auto byte:digest){out+=alphabet[byte>>4];out+=alphabet[byte&15];}
    return out;
}
inline string randomBytes(size_t size) {
    string bytes(size,'\0');
    crypto(BCryptGenRandom(nullptr,ptr(bytes),ULONG(size),BCRYPT_USE_SYSTEM_PREFERRED_RNG));
    return bytes;
}
struct KeyBytes {
    BYTE bytes[32]{};
    ~KeyBytes(){SecureZeroMemory(bytes,sizeof(bytes));}
};
class Vault {
    Algorithm aes{BCRYPT_AES_ALGORITHM};
    BCRYPT_KEY_HANDLE key=nullptr;
public:
    // Version 1 fixes the key parameters. Salt, nonce and tag are binary.
    // Header: CD7SYNC1 | salt[16] | nonce[12] | tag[16] | ciphertext.
    // Record: CD7CHAT1 | nonce[12] | tag[16] | ciphertext.
    Vault(const string& password,const string& salt) {
        need(salt.size()==16 && password.size()>=12 && password.size()<=2048,
             L"Нужна парольная фраза длиной от 12 символов.");
        Algorithm hmac(BCRYPT_SHA256_ALGORITHM,BCRYPT_ALG_HANDLE_HMAC_FLAG);
        KeyBytes secret;
        crypto(BCryptDeriveKeyPBKDF2(hmac.h,ptr(password),ULONG(password.size()),ptr(salt),
            ULONG(salt.size()),rounds,secret.bytes,sizeof(secret.bytes),0));
        wchar_t mode[]=BCRYPT_CHAIN_MODE_GCM;
        crypto(BCryptSetProperty(aes.h,BCRYPT_CHAINING_MODE,reinterpret_cast<PUCHAR>(mode),sizeof(mode),0));
        crypto(BCryptGenerateSymmetricKey(aes.h,&key,nullptr,0,secret.bytes,sizeof(secret.bytes),0));
    }
    Vault(const Vault&)=delete;
    ~Vault(){if(key)BCryptDestroyKey(key);}
    string seal(const string& plain,const string& prefix) const {
        need(!plain.empty() && plain.size()<=limit,L"Превышен размер одной записи.");
        auto nonce=randomBytes(12);
        string tag(16,'\0'),cipher(plain.size(),'\0');
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce=ptr(nonce);info.cbNonce=12;
        info.pbTag=ptr(tag);info.cbTag=16;
        info.pbAuthData=ptr(prefix);info.cbAuthData=ULONG(prefix.size());
        ULONG written=0;
        crypto(BCryptEncrypt(key,ptr(plain),ULONG(plain.size()),&info,nullptr,0,
                             ptr(cipher),ULONG(cipher.size()),&written,0));
        need(written==cipher.size(),L"Не удалось проверить размер записи.");
        return prefix+nonce+tag+cipher;
    }
    string open(const string& blob,const string& prefix) const {
        const size_t n=prefix.size();
        need(blob.size()>n+28 && blob.size()<=limit+n+28 && blob.compare(0,n,prefix)==0,
             L"Неизвестный или неполный формат архива.");
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce=ptr(blob)+n;info.cbNonce=12;
        info.pbTag=ptr(blob)+n+12;info.cbTag=16;
        info.pbAuthData=ptr(prefix);info.cbAuthData=ULONG(n);
        string plain(blob.size()-n-28,'\0');
        ULONG written=0;
        auto code=BCryptDecrypt(key,ptr(blob)+n+28,ULONG(plain.size()),&info,nullptr,0,
                                ptr(plain),ULONG(plain.size()),&written,0);
        if(code!=0 || written!=plain.size()){
            wipe(plain);throw Error{L"Неверная парольная фраза или данные архива повреждены."};
        }
        return plain;
    }
};

inline bool exists(const wstring& path){
    auto attr=GetFileAttributesW(path.c_str());
    if(attr!=INVALID_FILE_ATTRIBUTES)return true;
    DWORD err=GetLastError();
    need(err==ERROR_FILE_NOT_FOUND||err==ERROR_PATH_NOT_FOUND,L"Нет доступа к папке или файлу.");
    return false;
}
inline string read(const wstring& path,size_t cap) {
    fs::Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    need(bool(file),L"Не удалось открыть запись. Проверьте доступность папки.");
    fs::verify(file.h,path,false);
    LARGE_INTEGER size{};
    need(GetFileSizeEx(file.h,&size)&&size.QuadPart>0&&size.QuadPart<=LONGLONG(cap),
         L"Недопустимый размер записи.");
    string bytes(static_cast<size_t>(size.QuadPart),'\0');DWORD count=0;
    need(ReadFile(file.h,bytes.data(),DWORD(bytes.size()),&count,nullptr)&&count==bytes.size(),
        L"Не удалось прочитать запись.");
    return bytes;
}
// No replacement flag, including in the race between the check and the move.
inline void publish(const wstring& path,const string& data) {
    auto tmp=path.substr(0,path.rfind(L'\\')+1)+wide(uid())+L".partial";
    need(path.size()<MAX_PATH && tmp.size()<MAX_PATH,L"Путь к архиву слишком длинный.");
    fs::newFile(tmp,data);
    if(!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH)){
        DeleteFileW(tmp.c_str());
        throw Error{L"Запись не добавлена. Проверьте место на диске и закройте другие окна синхронизации."};
    }
}
inline string protect(const string& text,bool encode) {
    DATA_BLOB input{DWORD(text.size()),ptr(text)},out{};
    BOOL ok=encode?CryptProtectData(&input,L"CodeDesk 7",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)
                  :CryptUnprotectData(&input,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out);
    need(ok!=FALSE,L"Не удалось открыть или защитить локальные данные Windows.");
    string result(reinterpret_cast<char*>(out.pbData),out.cbData);
    SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);
    return result;
}
inline json decode(const string& s) {
    auto data=json::parse(s,[](int depth,json::parse_event_t,json&){
        need(depth<12,L"Сложная структура архива не поддерживается.");return true;
    },false);
    need(data.is_object(),L"Повреждённая запись архива.");
    return data;
}
inline bool sensitive(const string& text) {
    if(fs::secret(text)||text.find('\0')!=string::npos)return true;
    auto s=text;
    for(auto& c:s)if(c>='A'&&c<='Z')c+='a'-'A';
    for(auto marker:{"authorization:","bearer ","access_token","refresh_token","id_token","api_key",
                     "api-key:","apikey=","sk-proj-","sk-svcacct-","private key-----","session_token",
                     "cookie:","password=","password\":","ghp_","github_pat_","xoxb-","client_secret"})
        if(s.find(marker)!=string::npos)return true;
    for(auto marker:{"sk-","eyj","sess-","xoxp-","gho-"}){
        for(size_t pos=s.find(marker);pos!=string::npos;pos=s.find(marker,pos+1)){
            auto end=s.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_./+=",pos);
            if((end==string::npos?s.size():end)-pos>20)return true;
        }
    }
    return false;
}

// Only plain conversation content is shared. No role injection, tool events,
// attachments, provider metadata, credentials or program state are imported.
inline json canonical(const json& doc) {
    if(!doc.is_object() || !doc.contains("items") || !doc["items"].is_array() ||
       doc["items"].empty() || doc["items"].size()>50000)return nullptr;
    auto title=str(doc,"title");
    if(sensitive(title))return nullptr;
    json data={{"title",title},{"archived",doc.contains("archived")&&doc["archived"]==true},
               {"items",json::array()}};
    for(auto& row:doc["items"]) {
        auto role=str(row,"role");
        if((role!="user" && role!="assistant") || !row.contains("text") || !row["text"].is_string())return nullptr;
        auto text=str(row,"text");
        if(sensitive(text))return nullptr;
        data["items"].push_back({{"role",role},{"text",std::move(text)}});
    }
    return data;
}
struct Entry {wstring file;string id;};
using Index=std::map<string,Entry>;
struct Stats {int added=0,received=0,conflicts=0,skipped=0,unchanged=0,notesOut=0,notesIn=0;};
inline std::vector<wstring> names(const wstring& dir,const wstring& ext) {
    WIN32_FIND_DATAW f{};std::vector<wstring> result;
    fs::Find scan{FindFirstFileW((dir+L"\\*"+ext).c_str(),&f)};
    if(scan.h==INVALID_HANDLE_VALUE){
        need(GetLastError()==ERROR_FILE_NOT_FOUND,L"Не удалось прочитать каталог.");
        return result;
    }
    do {
        wstring file=f.cFileName;
        if(file.size()<=ext.size()||file.substr(file.size()-ext.size())!=ext)continue;
        need(!(f.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)),
             L"В хранилище обнаружена недопустимая ссылка.");
        need(result.size()<maxFiles,L"Слишком много записей. Выберите другую папку обмена.");
        result.push_back(file);
    }while(FindNextFileW(scan.h,&f));
    need(GetLastError()==ERROR_NO_MORE_FILES,L"Ошибка чтения каталога.");
    return result;
}
inline bool below(const wstring& path,const wstring& root){
    return path.size()>=root.size()&&(root.size()==path.size()||path[root.size()]==L'\\')&&
           CompareStringOrdinal(path.data(),int(root.size()),root.data(),int(root.size()),TRUE)==CSTR_EQUAL;
}
inline wstring stateBase(){
#ifdef TEST_UI
    return storage::home()+L"\\Sync";
#else
    wchar_t d[MAX_PATH]{};
    need(SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA|CSIDL_FLAG_CREATE,nullptr,0,d)),
         L"Не найдена папка данных пользователя.");
    return wstring(d)+L"\\CodexWin7\\Sync";
#endif
}
inline string profile(){return storage::localMode?"local":storage::accountId.empty()?"api":"chatgpt";}
inline json local(const string& id,const string& cwd){
    auto doc=storage::read(id);
    return str(doc,"cwd")==cwd?canonical(doc):json(nullptr);
}
inline json remote(const Vault& vault,const wstring& path,string& id) {
    auto blob=read(path,limit+64);
    auto doc=decode(vault.open(blob,"CD7CHAT1"));
    id=str(doc,"id");
    need(guid(id),L"Некорректный идентификатор записи архива.");
    auto data=canonical(doc);
    need(!data.is_null(),L"Архив содержит недопустимые или чувствительные данные. Импорт остановлен.");
    return data;
}
struct Note {
    string text;
    bool incoming=false,selected=false;
};
using Notes=std::vector<Note>;
using ChooseNotes=std::function<void(Notes&)>;
namespace memo=deskMemory::detail;
inline void exchangeNotes(const Vault& vault,const wstring& dir,const wstring& project,
                          std::set<string>& seen,Stats& stats,const ChooseNotes& choose) {
    auto location=memo::location();
    auto before=memo::read(location);
    auto current=memo::canonical(project);
    std::map<string,string> localNotes,sharedNotes;
    std::set<string> existing;
    for(const auto& row:before.at("rows")){
        if(row.at("all")==true || !memo::applies(row,current))continue;
        auto text=str(row,"text");
        if(sensitive(text)||!memo::allowed(wide(text)))continue;
        auto key="n"+fingerprint(text);
        existing.insert(key);
        if(row.at("active")==true && before.at("enabled")==true)localNotes[key]=text;
    }
    for(const auto& name:names(dir,L".cd7note")) {
        auto path=dir+L"\\"+name;
        need(path.size()<MAX_PATH,L"Слишком длинное имя заметки.");
        auto obj=decode(vault.open(read(path,16384),"CD7NOTE1"));
        auto text=str(obj,"text");
        need(!sensitive(text)&&memo::allowed(wide(text)),L"Заметка повреждена или содержит закрытые данные.");
        sharedNotes.emplace("n"+fingerprint(text),text);
        need(sharedNotes.size()<=memo::MaxNotes,L"Архив содержит слишком много заметок.");
    }
    Notes choices;
    for(auto& row:localNotes)if(!sharedNotes.count(row.first))choices.push_back({row.second,false,false});
    for(auto& row:sharedNotes)if(!existing.count(row.first)&&!seen.count(row.first))
        choices.push_back({row.second,true,false});
    if(choices.empty())return;
    choose(choices);
    auto after=before;
    size_t added=0;
    for(auto& note:choices)if(note.selected) {
        if(note.incoming)after["rows"].push_back({{"text",note.text},{"all",false},{"active",false},{"cwd",u8(current)}});
        else ++added;
    }
    need(after["rows"].size()<=memo::MaxNotes && sharedNotes.size()+added<=memo::MaxNotes,
         L"Недостаточно места для выбранных заметок. Лимит — 500 записей.");
    need(memo::read(location)==before,L"Память изменилась во время просмотра. Повторите выбор.");
    if(after!=before)memo::write(location,before,after);
    for(auto& note:choices)if(note.selected){
        if(note.incoming)++stats.notesIn;
        else {
            auto record=json{{"text",note.text}}.dump();
            publish(dir+L"\\"+wide(uid())+L".cd7note",vault.seal(record,"CD7NOTE1"));
            ++stats.notesOut;
        }
        seen.insert("n"+fingerprint(note.text));
    }
}

// Each row must be opened and deliberately selected. No preselection,
// activation or insertion into the model context takes place during import.
struct Preview {
    Notes& rows;
    bool dark;
    HWND h{},list{},text{},toggle{},apply{};
    HBRUSH bg{},panel{};
    HFONT font{};
    COLORREF ink{},paper{},surface{};
    int index=0;
    ~Preview(){if(font)DeleteObject(font);if(panel)DeleteObject(panel);if(bg)DeleteObject(bg);}
    void show(){
        if(index<0||size_t(index)>=rows.size())return;
        auto& row=rows[index];
        auto content=memo::lines(wide(row.text));
        SetWindowTextW(text,content.c_str());SendMessageW(text,EM_SETSEL,0,0);
        SetWindowTextW(toggle,row.selected?L"Снять выбор":row.incoming?L"Выбрать для импорта":L"Выбрать для экспорта");
        auto count=std::count_if(rows.begin(),rows.end(),[](const Note& r){return r.selected;});
        auto label=L"Применить ("+std::to_wstring(count)+L")";
        SetWindowTextW(apply,label.c_str());EnableWindow(apply,count>0);
    }
    wstring label(int i)const{
        auto& row=rows[i];
        return wstring(row.selected?L"✓   ":L"      ")+(row.incoming?L"На этот ПК    ":L"В папку         ")+std::to_wstring(i+1);
    }
    void init(){
        auto dc=GetDC(h);int dpi=GetDeviceCaps(dc,LOGPIXELSY);ReleaseDC(h,dc);
        auto px=[&](int size){return MulDiv(size,dpi,96);};
        font=CreateFontW(-px(14),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        ink=dark?RGB(235,235,235):RGB(30,30,30);
        paper=dark?RGB(30,30,30):RGB(255,255,255);
        surface=dark?RGB(48,48,48):RGB(242,242,242);
        bg=CreateSolidBrush(paper);panel=CreateSolidBrush(surface);
        SetWindowTextW(h,L"Выбор заметок   ·   CodeDesk 7");
        RECT r{0,0,px(645),px(415)};
        AdjustWindowRectEx(&r,DWORD(GetWindowLongW(h,GWL_STYLE)),FALSE,DWORD(GetWindowLongW(h,GWL_EXSTYLE)));
        RECT p{};GetWindowRect(GetWindow(h,GW_OWNER),&p);
        int width=r.right-r.left,height=r.bottom-r.top;
        SetWindowPos(h,nullptr,(p.left+p.right-width)/2,(p.top+p.bottom-height)/2,width,height,SWP_NOZORDER);
        auto add=[&](int id,LPCWSTR cls,LPCWSTR title,int x,int y,int w,int ht,DWORD style){
            auto ctl=CreateWindowExW(0,cls,title,WS_CHILD|WS_VISIBLE|style,px(x),px(y),px(w),px(ht),h,
                (HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
            SendMessageW(ctl,WM_SETFONT,(WPARAM)font,TRUE);return ctl;
        };
        add(-1,L"Static",L"Прочтите каждую заметку и отметьте нужные. Импортированные заметки появятся в памяти проекта на паузе. "
            L"Включайте их только после проверки. Общие заметки не передаются.",18,15,607,60,SS_NOPREFIX);
        list=add(301,L"ListBox",L"",18,83,170,258,LBS_NOTIFY|LBS_NOINTEGRALHEIGHT|WS_TABSTOP|WS_VSCROLL);
        text=add(302,L"Edit",L"",199,83,428,258,ES_READONLY|ES_MULTILINE|WS_VSCROLL|WS_TABSTOP);
        toggle=add(303,L"Button",L"Выбрать",18,361,197,35,WS_TABSTOP|BS_PUSHBUTTON);
        add(IDCANCEL,L"Button",L"Только чаты",293,361,145,35,WS_TABSTOP|BS_DEFPUSHBUTTON);
        apply=add(IDOK,L"Button",L"Применить",447,361,180,35,WS_TABSTOP|BS_PUSHBUTTON);
        for(int i=0;i<int(rows.size());++i)SendMessageW(list,LB_ADDSTRING,0,(LPARAM)label(i).c_str());
        SendMessageW(list,LB_SETCURSEL,0,0);show();SetFocus(list);
    }
};
inline INT_PTR CALLBACK noteProc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    auto p=(Preview*)GetWindowLongPtrW(h,DWLP_USER);
    if(msg==WM_INITDIALOG){
        p=(Preview*)lp;SetWindowLongPtrW(h,DWLP_USER,lp);p->h=h;p->init();return FALSE;
    }
    if(!p)return FALSE;
    if(msg==WM_CTLCOLORDLG)return (INT_PTR)p->bg;
    if(msg==WM_CTLCOLORSTATIC||msg==WM_CTLCOLORLISTBOX){
        bool edit=(HWND)lp==p->text||(HWND)lp==p->list;
        SetTextColor((HDC)wp,p->ink);SetBkColor((HDC)wp,edit?p->surface:p->paper);
        return (INT_PTR)(edit?p->panel:p->bg);
    }
    if(msg==WM_CLOSE||(msg==WM_COMMAND&&LOWORD(wp)==IDCANCEL)){EndDialog(h,IDCANCEL);return TRUE;}
    if(msg==WM_COMMAND){
        if(LOWORD(wp)==301&&HIWORD(wp)==LBN_SELCHANGE){
            p->index=int(SendMessageW(p->list,LB_GETCURSEL,0,0));p->show();return TRUE;
        }
        if(LOWORD(wp)==303&&p->index>=0&&size_t(p->index)<p->rows.size()){
            auto& note=p->rows[p->index];note.selected=!note.selected;
            int top=int(SendMessageW(p->list,LB_GETTOPINDEX,0,0));
            SendMessageW(p->list,LB_DELETESTRING,p->index,0);
            SendMessageW(p->list,LB_INSERTSTRING,p->index,(LPARAM)p->label(p->index).c_str());
            SendMessageW(p->list,LB_SETCURSEL,p->index,0);
            SendMessageW(p->list,LB_SETTOPINDEX,top,0);
            p->show();return TRUE;
        }
        if(LOWORD(wp)==IDOK&&IsWindowEnabled(p->apply)){EndDialog(h,IDOK);return TRUE;}
    }
    return FALSE;
}
constexpr UINT ConfirmNotes=WM_APP+174;
inline void preview(HWND h,Notes& notes,bool dark){
    Preview pane{notes,dark};
    struct alignas(4) Template{DLGTEMPLATE dialog;WORD menu,klass,title;} layout{};
    layout.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;
    layout.dialog.cx=350;layout.dialog.cy=260;
    if(DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.dialog,h,noteProc,(LPARAM)&pane)!=IDOK)
        for(auto& row:notes)row.selected=false;
}
inline Stats synchronize(const wstring& project,const wstring& chosen,const string& password,
                         const ChooseNotes& choose={},const string& expectedVault={}) {
    auto home=storage::home(),base=stateBase();
    auto cwd=u8(project);
    need(!home.empty()&&!cwd.empty()&&wide(password).size()>=12&&password.size()<=2048,
         L"Выберите проект и задайте парольную фразу от 12 символов.");
    auto root=chosen;
    while(root.size()>3 && root.back()==L'\\')root.pop_back();
    need(root.size()>3 && root[1]==L':' && root[2]==L'\\' && root.size()+66<MAX_PATH &&
         home.size()+48<MAX_PATH && base.size()+90<MAX_PATH,L"Выберите отдельную папку с более коротким путём.");
    auto drive=GetDriveTypeW(root.substr(0,3).c_str());
    need((drive==DRIVE_FIXED||drive==DRIVE_REMOVABLE) && !below(root,home)&&!below(home,root)&&
         !below(base,root)&&!below(root,base)&&!below(root,project),
         L"Выберите папку обмена на локальном диске или флешке вне проекта и данных CodeDesk.");
    fs::Directories guard;
    guard.lock(root,false);
    need(storage::makeDir(home)&&storage::makeDir(base),L"Не удалось открыть локальную историю.");
    guard.lock(home,false);guard.lock(base,false);
    auto dir=root+L"\\CodeDesk7.sync";
    bool fresh=CreateDirectoryW(dir.c_str(),nullptr)!=FALSE;
    need(fresh||GetLastError()==ERROR_ALREADY_EXISTS,L"Не удалось открыть папку обмена.");
    guard.lock(dir,false);
    auto manifest=dir+L"\\vault.bin";
    bool create=!exists(manifest);
    string head=create?string():read(manifest,4096);
    need(expectedVault.empty()||(!create&&fingerprint(head)==expectedVault),L"Папка обмена изменилась.");
    if(create)need(names(dir,L".cd7").empty()&&names(dir,L".cd7note").empty(),
                   L"В архиве отсутствует заголовок. Восстановите файл vault.bin.");
    else need(head.size()>=52 && head.compare(0,8,"CD7SYNC1")==0,L"Неизвестный формат заголовка архива.");
    auto salt=create?randomBytes(16):head.substr(8,16);
    Vault vault(password,salt);
    string vaultId;
    if(create) {
        vaultId=uid();
        json meta={{"vault",vaultId},{"mode",profile()}};
        publish(manifest,vault.seal(meta.dump(),"CD7SYNC1"+salt));
    } else {
        auto meta=decode(vault.open(head,"CD7SYNC1"+salt));
        need(str(meta,"mode")==profile(),L"В этой папке история другого режима. Выберите соответствующий профиль.");
        vaultId=str(meta,"vault");
        need(guid(vaultId),L"Не удалось проверить идентификатор хранилища.");
    }
    auto localPath=base+L"\\"+wide(vaultId);
    fs::Handle lock(CreateFileW((localPath+L".lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,
                                OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    need(bool(lock),L"Синхронизация уже открыта в другом окне или нет доступа к локальным данным.");
    fs::verify(lock.h,localPath+L".lock",false);
    auto statePath=localPath+L".state";
    std::set<string> seen;
    auto persist=[&]{
        json state={{"cwd",cwd},{"profile",u8(home)},{"kind",profile()},{"seen",seen}};
        need(storage::writeText(statePath,protect(state.dump(),true)),L"Не удалось сохранить локальный журнал обмена.");
    };
    if(exists(statePath)){
        auto saved=decode(protect(read(statePath,1024*1024),false));
        need(str(saved,"cwd")==cwd&&str(saved,"profile")==u8(home)&&str(saved,"kind")==profile(),
            L"На этом компьютере папка обмена связана с другим проектом или профилем. Выберите другую папку.");
        need(saved["seen"].is_array(),L"Локальный журнал обмена повреждён.");
        seen=saved["seen"].get<std::set<string>>();
    } else persist();

    Stats stats;
    Index mine,other;
    for(const auto& name:names(home,L".chat")){
        auto id=u8(name.substr(0,name.size()-5));
        if(!guid(id))continue;
        auto doc=storage::read(id);
        if(str(doc,"cwd")!=cwd)continue;
        auto record=canonical(doc);
        if(record.is_null()){++stats.skipped;continue;}
        mine.emplace(fingerprint(record.dump()),Entry{L"",id});
    }
    // Validate every incoming snapshot before importing any of them.
    for(const auto& name:names(dir,L".cd7")){
        auto path=dir+L"\\"+name;string id;
        need(path.size()<MAX_PATH,L"Слишком длинное имя записи.");
        auto data=remote(vault,path,id);
        other.emplace(fingerprint(data.dump()),Entry{path,id});
    }
    size_t count=other.size();
    for(auto& row:mine)if(!other.count(row.first))++count;
    need(count<=maxFiles,L"Не хватает места для новых версий в архиве. Выберите другую папку.");
    for(auto& row:mine) {
        if(!other.count(row.first)){
            auto data=local(row.second.id,cwd);
            need(!data.is_null()&&fingerprint(data.dump())==row.first,
                 L"Чат изменился во время синхронизации. Повторите операцию.");
            data["id"]=row.second.id;
            publish(dir+L"\\"+wide(uid())+L".cd7",vault.seal(data.dump(),"CD7CHAT1"));
            ++stats.added;
        }
        seen.insert(row.first);
    }
    for(auto& row:other) {
        if(seen.count(row.first)){++stats.unchanged;continue;}
        string id;
        auto data=remote(vault,row.second.file,id);
        need(row.second.id==id && fingerprint(data.dump())==row.first,
             L"Папка обмена изменилась во время синхронизации. Запустите её ещё раз.");
        auto path=storage::file(id);
        if(exists(path)){id=uid();path=storage::file(id);++stats.conflicts;}
        data["id"]=id;data["cwd"]=cwd;
        auto raw=data.dump();
        need(raw.size()<=limit,L"Слишком длинная история для локального профиля.");
        publish(path,protect(raw,true));
        seen.insert(row.first);++stats.received;
    }
    persist();
    if(choose){
        exchangeNotes(vault,dir,project,seen,stats,choose);
        persist();
    }
    return stats;
}
inline wstring folder(HWND owner){
    IFileOpenDialog* fd=nullptr;wstring result;
    need(SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&fd))),
         L"Не удалось открыть выбор папки.");
    DWORD opts=0;fd->GetOptions(&opts);
    fd->SetOptions(opts|FOS_NOCHANGEDIR|FOS_PICKFOLDERS|FOS_PATHMUSTEXIST|FOS_FORCEFILESYSTEM|FOS_DONTADDTORECENT);
    fd->SetTitle(L"Папка обмена для одного проекта и профиля");
    if(SUCCEEDED(fd->Show(owner))) {
        IShellItem* item=nullptr;
        if(SUCCEEDED(fd->GetResult(&item))){
            LPWSTR path=nullptr;
            if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){result=path;CoTaskMemFree(path);}
            item->Release();
        }
    }
    fd->Release();return result;
}
struct Dialog {
    HWND h{},first{},second{},status{};
    wstring project,directory,result;
    HFONT normal{},title{};
    HBRUSH bg{},panel{};
    COLORREF ink{},paper{},surface{};
    bool dark=false,busy=false,success=false,notes=false,keep=false;
    std::atomic<Notes*> selection{nullptr};
    Secret password;
    std::thread worker;
    std::atomic_bool finished{false};
    ~Dialog(){
        if(worker.joinable())worker.join();
        for(auto f:{normal,title})if(f)DeleteObject(f);
        for(auto b:{bg,panel})if(b)DeleteObject(b);
    }
    void toggle(bool work){
        busy=work;
        for(auto id:{101,102,104,IDOK,IDCANCEL})EnableWindow(GetDlgItem(h,id),!work);
        EnableMenuItem(GetSystemMenu(h,FALSE),SC_CLOSE,MF_BYCOMMAND|(work?MF_GRAYED:MF_ENABLED));
    }
    void init(){
        auto dc=GetDC(h);int dpi=GetDeviceCaps(dc,LOGPIXELSY);ReleaseDC(h,dc);
        auto px=[&](int size){return MulDiv(size,dpi,96);};
        auto face=[&](int size,int weight){
            return CreateFontW(-px(size),0,0,0,weight,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        };
        normal=face(14,FW_NORMAL);title=face(19,FW_SEMIBOLD);
        ink=dark?RGB(235,235,235):RGB(30,30,30);
        paper=dark?RGB(30,30,30):RGB(255,255,255);
        surface=dark?RGB(48,48,48):RGB(242,242,242);
        bg=CreateSolidBrush(paper);panel=CreateSolidBrush(surface);
        SetWindowTextW(h,L"Синхронизация чатов   ·   CodeDesk 7");
        RECT r{0,0,px(600),px(420)};
        AdjustWindowRectEx(&r,DWORD(GetWindowLongW(h,GWL_STYLE)),FALSE,DWORD(GetWindowLongW(h,GWL_EXSTYLE)));
        RECT p{};GetWindowRect(GetWindow(h,GW_OWNER),&p);
        int width=r.right-r.left,height=r.bottom-r.top;
        SetWindowPos(h,nullptr,(p.left+p.right-width)/2,(p.top+p.bottom-height)/2,width,height,SWP_NOZORDER);
        auto add=[&](int id,LPCWSTR cls,LPCWSTR text,int x,int y,int w,int ht,DWORD style,HFONT font=nullptr){
            HWND f=CreateWindowExW(0,cls,text,WS_CHILD|WS_VISIBLE|style,px(x),px(y),px(w),px(ht),h,
                (HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
            SendMessageW(f,WM_SETFONT,(WPARAM)(font?font:normal),TRUE);return f;
        };
        add(-1,L"Static",L"Обмен историей между компьютерами",20,15,560,31,SS_NOPREFIX,title);
        auto local=L"Проект   ·   "+project;
        auto target=L"Папка   ·   "+directory;
        add(-1,L"Static",local.c_str(),20,53,560,21,SS_PATHELLIPSIS|SS_NOPREFIX);
        add(-1,L"Static",target.c_str(),20,78,560,21,SS_PATHELLIPSIS|SS_NOPREFIX);
        add(-1,L"Static",L"Обмен в обе стороны для текущего профиля. Передаются названия, текст чатов и архив. "
            L"Новые версии сохраняются отдельно. Удаления не переносятся. Перед обменом проверьте личные данные в сообщениях.",
            20,107,560,64,SS_NOPREFIX);
        add(-1,L"Static",L"Парольная фраза",20,185,267,20,SS_NOPREFIX);
        add(-1,L"Static",L"Повторите фразу",310,185,270,20,SS_NOPREFIX);
        auto style=WS_TABSTOP|ES_PASSWORD|ES_AUTOHSCROLL|WS_BORDER;
        first=add(101,L"Edit",L"",20,209,267,30,style);
        second=add(102,L"Edit",L"",310,209,270,30,style);
        for(auto f:{first,second})SendMessageW(f,EM_LIMITTEXT,256,0);
        add(-1,L"Static",L"От 12 символов. Используйте длинную уникальную фразу. На втором ПК выберите свою папку проекта, эту же папку обмена и введите ту же фразу. Восстановить её невозможно.",
            20,254,560,60,SS_NOPREFIX);
        status=add(103,L"Static",keep?L"Автообмен · фраза останется в памяти до остановки.":L"Содержимое папки CodeDesk7.sync зашифровано. Фраза не сохраняется.",
            20,321,560,45,SS_NOPREFIX);
        add(104,L"Button",L"Также выбрать заметки…",20,371,227,33,WS_TABSTOP|BS_PUSHBUTTON);
        add(IDCANCEL,L"Button",L"Отмена",258,371,119,33,WS_TABSTOP|BS_PUSHBUTTON);
        add(IDOK,L"Button",L"Синхронизировать",388,371,192,33,WS_TABSTOP|BS_DEFPUSHBUTTON);
        SetFocus(first);
    }
    void start(){
        if(busy)return;
        auto read=[](HWND field){
            wchar_t s[258]{};int n=GetWindowTextW(field,s,258);
            wstring value(s,n);
            SecureZeroMemory(s,sizeof(s));return value;
        };
        auto a=read(first),b=read(second);
        bool match=a==b && a.size()>=12;
        if(match)password.value=u8(a);
        wipe(a);wipe(b);
        for(auto f:{first,second}){SetWindowTextW(f,L"");SendMessageW(f,EM_EMPTYUNDOBUFFER,0,0);}
        if(!match){SetWindowTextW(status,L"Введите одинаковые фразы длиной от 12 символов.");SetFocus(first);return;}
        toggle(true);finished=false;success=false;
        SetWindowTextW(status,L"Проверка зашифрованных записей и обмен версиями…");
        if(!SetTimer(h,1,100,nullptr)){toggle(false);wipe(password.value);return;}
        try {
            worker=std::thread([this]{
                try {
                    ChooseNotes choose;
                    if(notes)choose=[this](Notes& choices){
                        selection.store(&choices);
                        SendMessageW(h,ConfirmNotes,0,0);
                        selection.store(nullptr);
                    };
                    auto s=synchronize(project,directory,password.value,choose);
                    result=L"В папку добавлено версий — "+std::to_wstring(s.added)+
                        L"\nНа этот ПК добавлено — "+std::to_wstring(s.received)+
                        L"\nОтдельных копий при совпадении идентификатора — "+std::to_wstring(s.conflicts)+
                        L"\nПропущено местных чатов с возможными секретами или неподдерживаемыми данными — "+
                        std::to_wstring(s.skipped);
                    if(notes)result+=L"\nЗаметок в папку — "+std::to_wstring(s.notesOut)+
                        L"\nИмпортировано заметок на паузе — "+std::to_wstring(s.notesIn);
                    success=true;
                }catch(const Error& e){result=e.text;}
                catch(...){result=L"Ошибка обмена. Проверьте права на папки и отсутствие файлов-ссылок.";}
                if(!keep||!success)wipe(password.value);finished=true;
            });
        }catch(...){KillTimer(h,1);toggle(false);wipe(password.value);SetWindowTextW(status,L"Не удалось запустить обмен.");}
    }
};
inline INT_PTR CALLBACK procedure(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    auto p=(Dialog*)GetWindowLongPtrW(h,DWLP_USER);
    if(msg==WM_INITDIALOG){
        p=(Dialog*)lp;SetWindowLongPtrW(h,DWLP_USER,lp);p->h=h;p->init();return FALSE;
    }
    if(!p)return FALSE;
    if(msg==ConfirmNotes){
        if(auto rows=p->selection.exchange(nullptr))preview(h,*rows,p->dark);
        return TRUE;
    }
    if(msg==WM_COMMAND&&LOWORD(wp)==104&&!p->busy){
        p->notes=!p->notes;
        SetDlgItemTextW(h,104,p->notes?L"✓  Выбрать заметки":L"Также выбрать заметки…");
        SetWindowTextW(p->status,p->notes?
            L"После обмена чатами появится выбор новых заметок. Из памяти доступны только активные заметки этого проекта.":
            L"Будут переданы только чаты. Память останется на этом ПК.");
        return TRUE;
    }
    if(msg==WM_CTLCOLORDLG)return (INT_PTR)p->bg;
    if(msg==WM_CTLCOLORSTATIC||msg==WM_CTLCOLOREDIT){
        auto dc=(HDC)wp;bool edit=msg==WM_CTLCOLOREDIT;
        SetTextColor(dc,p->ink);SetBkColor(dc,edit?p->surface:p->paper);
        return (INT_PTR)(edit?p->panel:p->bg);
    }
    if(msg==WM_TIMER&&p->busy&&p->finished.load()){
        KillTimer(h,1);p->worker.join();p->toggle(false);
        MessageBoxW(h,p->result.c_str(),p->success?L"Обмен завершён":L"Синхронизация остановлена",
            MB_OK|(p->success?MB_ICONINFORMATION:MB_ICONWARNING));
        if(p->success)EndDialog(h,IDOK);
        else {SetWindowTextW(p->status,L"Существующие чаты не перезаписаны.");SetFocus(p->first);}
        return TRUE;
    }
    if(msg==WM_CLOSE||(msg==WM_COMMAND&&LOWORD(wp)==IDCANCEL)){
        if(!p->busy)EndDialog(h,IDCANCEL);
        return TRUE;
    }
    if(msg==WM_COMMAND&&LOWORD(wp)==IDOK){p->start();return TRUE;}
    return FALSE;
}
} // namespace detail
inline bool manage(HWND owner,const std::wstring& cwd,bool dark,detail::Secret* pass=nullptr,std::wstring* path=nullptr) {
    try {
        detail::need(!cwd.empty(),L"Выберите проект перед обменом историей.");
        detail::Dialog pane;pane.dark=dark;pane.project=cwd;pane.directory=detail::folder(owner);
        if(pane.directory.empty())return false;
        pane.keep=pass&&path;
        struct alignas(4) Template{DLGTEMPLATE dialog;WORD menu,klass,title;} layout{};
        layout.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;
        layout.dialog.cx=350;layout.dialog.cy=260;
        auto result=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.dialog,owner,
            detail::procedure,(LPARAM)&pane);
        detail::need(result!=-1,L"Не удалось открыть окно обмена.");
        if(result!=IDOK||!pane.success)return false;
        if(pane.keep){pass->value.swap(pane.password.value);*path=pane.directory;}
        return true;
    }catch(const detail::Error& e){MessageBoxW(owner,e.text.c_str(),L"Синхронизация",MB_OK|MB_ICONWARNING);}
    return false;
}
} // namespace syncdesk
