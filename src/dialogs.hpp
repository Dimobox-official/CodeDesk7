#pragma once
#include <commdlg.h>
#include <shobjidl.h>
namespace ui {
using namespace std;
HINSTANCE app{};
HWND win{};
constexpr UINT Signal=WM_APP+10, Ask=WM_APP+11;
atomic_bool quitting{false};
DWORD uiThread{};
wstring textOf(HWND w) {
    wstring s(size_t(GetWindowTextLengthW(w))+1,0);
    int n=GetWindowTextW(w,s.data(),int(s.size()));
    s.resize(max(n,0));return s;
}
wstring crlf(const wstring &s) {
    wstring out;
    for(wchar_t c:s){ if(c==L'\n' && (out.empty()||out.back()!=L'\r'))out+=L'\r';out+=c; }
    return out;
}
struct Query {
    wstring title,body,value,yes,no;
    bool password=false;
    bool readOnly=false;
};
INT_PTR CALLBACK dialogProc(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    auto q=(Query*)GetWindowLongPtrW(w,DWLP_USER);
    if(msg==WM_INITDIALOG){
        q=(Query*)lp;SetWindowLongPtrW(w,DWLP_USER,lp);
        SetWindowTextW(w,q->title.c_str());
        HWND box=GetDlgItem(w,102);
        if(!q->readOnly)SetDlgItemTextW(w,101,q->body.c_str());
        if (q->password) SendMessageW(box,EM_SETPASSWORDCHAR,0x25cf,0);
        if (!q->yes.empty()) SetDlgItemTextW(w,IDOK,q->yes.c_str());
        if (!q->no.empty()) SetDlgItemTextW(w,IDCANCEL,q->no.c_str());
        SendMessageW(box,EM_SETLIMITTEXT,q->readOnly?1000000:1024,0);
        SetWindowTextW(box,q->readOnly?crlf(q->body).c_str():q->value.c_str());
        if(q->readOnly){SendMessageW(box,EM_SETSEL,0,0);SetFocus(GetDlgItem(w,IDCANCEL));}
        else {SetFocus(box);SendMessageW(box,EM_SETSEL,0,-1);}
        return FALSE;
    }
    if (msg==WM_COMMAND && (LOWORD(wp)==IDOK||LOWORD(wp)==IDCANCEL)){
        if(q&&!q->readOnly&&LOWORD(wp)==IDOK) q->value=textOf(GetDlgItem(w,102));
        if(q&&q->password)SetDlgItemTextW(w,102,L"");
        EndDialog(w,LOWORD(wp));return TRUE;
    }
    if(msg==WM_CLOSE){EndDialog(w,IDCANCEL);return TRUE;}
    return FALSE;
}
bool query(Query& q) {
    if(quitting)return false;
    return DialogBoxParamW(app,MAKEINTRESOURCEW(q.readOnly?11:10),win,dialogProc,(LPARAM)&q)==IDOK;
}
bool review(const wstring& title,const wstring& body,const wstring& yes=L"Разрешить",const wstring& no=L"Отклонить"){
    if (body.size()>300000){MessageBoxW(win,L"Слишком большой запрос. Действие отклонено.",L"CodeDesk 7",MB_ICONWARNING);return false;}
    Query q{title,body,L"",yes,no,false,true};return query(q);
}
struct Request {
    wstring title,body;
    HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    atomic_bool answer{false};
    ~Request(){if(event)CloseHandle(event);}
};
void info(const wstring& msg,UINT icon=MB_ICONINFORMATION){MessageBoxW(win,msg.c_str(),L"CodeDesk 7",MB_OK|icon);}
wstring pickFolder(){
    IFileOpenDialog* fd=nullptr;wstring result;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&fd)))){
        info(L"Не удалось открыть окно выбора папки.",MB_ICONERROR);return {};
    }
    DWORD opts=0;fd->GetOptions(&opts);
    fd->SetOptions(opts|FOS_NOCHANGEDIR|FOS_PICKFOLDERS|FOS_PATHMUSTEXIST|FOS_FORCEFILESYSTEM|FOS_DONTADDTORECENT);
    fd->SetTitle(L"Рабочая папка проекта");
    if(SUCCEEDED(fd->Show(win))){
        IShellItem* item=nullptr;
        if(SUCCEEDED(fd->GetResult(&item))){
            LPWSTR path=nullptr;
            if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){result=path;CoTaskMemFree(path);}
            item->Release();
        }
    }
    fd->Release();return result;
}
wstring pickFile(const wchar_t* title,const wchar_t* filter,bool save=false){
    wchar_t file[32768]={};
    OPENFILENAMEW of{sizeof(of)};of.hwndOwner=win;of.lpstrFile=file;of.nMaxFile=32768;
    of.lpstrFilter=filter;of.lpstrTitle=title;of.lpstrDefExt=save?L"md":nullptr;
    of.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_DONTADDTORECENT|
             (save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
    if(save?GetSaveFileNameW(&of):GetOpenFileNameW(&of)) return file;
    return {};
}
}
void emitEvent(json event) {
    if(ui::quitting||crew::consume(event))return;
    auto p=new json(std::move(event));
    if(!PostMessageW(ui::win,ui::Signal,0,(LPARAM)p))delete p;
}
bool confirmAction(const std::string& title,const std::string& text){
    if(ui::quitting||text.find('\0')!=std::string::npos||title.find('\0')!=std::string::npos)return false;
    if(GetCurrentThreadId()==ui::uiThread)return ui::review(wide(title),wide(text));
    std::unique_lock<std::mutex> serial(crew::approval);
    if(ui::quitting)return false;
    auto req=std::make_shared<ui::Request>();if(!req->event)return false;
    req->title=wide((crew::destination?crew::destination->name+" · ":"")+title);req->body=wide(text);
    auto p=new std::shared_ptr<ui::Request>(req);
    if(!PostMessageW(ui::win,ui::Ask,0,(LPARAM)p)){delete p;return false;}
    while(!ui::quitting){
        DWORD r=WaitForSingleObject(req->event,100);
        if(r==WAIT_OBJECT_0)return req->answer.load();
        if(r!=WAIT_TIMEOUT)return false;
    }
    return false;
}
