#pragma once
#include <shlobj.h>
#include <commdlg.h>

// Explicit, local Git operations. No GitHub integration or remote operations.
namespace gittools {
namespace detail {
using std::wstring;
namespace fs=localtools::impl;
enum Action { List=4301, History, Create, Switch, Worktree, Branch, Output, Label };
struct Error { wstring message; };
inline void check(bool yes,const wchar_t* text){if(!yes)throw Error{text};}

inline wstring findGit() {
    for(auto id:{CSIDL_PROGRAM_FILES,CSIDL_PROGRAM_FILESX86}){
        wchar_t base[MAX_PATH]{};
        if(SUCCEEDED(SHGetFolderPathW(nullptr,id,nullptr,0,base))){
            auto path=wstring(base)+L"\\Git\\cmd\\git.exe";
            if(GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES)return path;
        }
    }
    return ui::pickFile(L"Выберите доверенный Git для Windows",L"Git\0git.exe\0\0");
}
inline void verifyGit(const wstring& git) {
    auto pos=git.rfind(L'\\');
    check(pos!=wstring::npos&&pos>2&&_wcsicmp(git.substr(pos+1).c_str(),L"git.exe")==0&&git.size()<MAX_PATH,
          L"Выберите установленный git.exe на локальном диске.");
    fs::rootDir(u8(git));
}
inline wstring chooseNewFolder(HWND owner) {
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW p{};p.lStructSize=sizeof(p);p.hwndOwner=owner;p.lpstrFile=file;p.nMaxFile=MAX_PATH;
    p.lpstrTitle=L"Введите имя новой папки рабочего дерева";
    p.lpstrFilter=L"Новая папка\0*.*\0\0";
    p.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_DONTADDTORECENT|OFN_NOREADONLYRETURN;
    return GetSaveFileNameW(&p)?file:L"";
}
inline bool validBranch(const wstring& name){
    if(name.empty() || name.size()>150 || name.front()==L'-' || name.back()==L'/' ||
       name.find(L"..")!=wstring::npos || name.find(L"@{")!=wstring::npos ||
       _wcsicmp(name.c_str(),L"HEAD")==0 || name.rfind(L"refs/",0)==0)return false;
    for(auto c:name)if(!((c>=L'a'&&c<=L'z')||(c>=L'A'&&c<=L'Z')||(c>=L'0'&&c<=L'9')||
       (c>=0x0400 && c<=0x04ff)||c==L'-'||c==L'.'||c==L'_'||c==L'/'))return false;
    for(size_t i=0,j;i<name.size();i=j+1){
        j=name.find(L'/',i);
        auto part=name.substr(i,j-i);
        if(!fs::component(part,false)||part.front()==L'.'||
           (part.size()>=5 && fs::lower(part.substr(part.size()-5))==L".lock"))return false;
        if(j==wstring::npos)break;
    }
    return true;
}
inline void checkTarget(const wstring& target) {
    check(!target.empty() && target.size()<MAX_PATH && target==fs::rootDir(u8(target)) &&
          fs::component(target.substr(target.rfind(L'\\')+1),false),L"Укажите новую папку на локальном диске.");
    check(GetFileAttributesW(target.c_str())==INVALID_FILE_ATTRIBUTES && GetLastError()==ERROR_FILE_NOT_FOUND,
          L"Нужна новая папка внутри существующего каталога. Не выбирайте существующий файл или папку.");
}
inline wstring arguments(int op,const wstring& branch,const wstring& path) {
    const wstring prefix=L"--no-pager --no-optional-locks -c color.ui=false -c core.quotePath=false "
        L"-c core.hooksPath=NUL -c core.fsmonitor=false -c submodule.recurse=false "
        L"-c protocol.allow=never -c log.showSignature=false ";
    if(op==List)return prefix+L"branch --list --no-color --no-column";
    if(op==History)return prefix+L"log --oneline --decorate=short --no-color -n 60";
    check(validBranch(branch),L"Введите имя ветки. Разрешены латинские и русские буквы, цифры и знаки . _ - /");
    if(op==Create)return prefix+L"branch --no-track -- "+branch+L" HEAD";
    if(op==Switch)return prefix+L"switch --no-guess -- "+branch;
    check(op==Worktree,L"Неизвестная операция.");
    checkTarget(path);
    return prefix+L"worktree add -b "+branch+L" \""+path+L"\" HEAD";
}
inline wstring execute(int op,const wstring& git,const wstring& project,const wstring& branch,
                       const wstring& path,std::atomic_bool& stop) {
    verifyGit(git);
    auto root=fs::rootDir(u8(project));
    fs::Directories guard;
    guard.lock(root,false);
    guard.lock(git.substr(0,git.rfind(L'\\')),false);
    fs::Handle binary(CreateFileW(git.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                                  FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    check(bool(binary),L"Не удалось открыть выбранный Git.");
    // Git for Windows installs its cmd launchers as hard links. Check the
    // actual opened path and attributes, keeping the executable pinned.
    BY_HANDLE_FILE_INFORMATION info{};
    wchar_t actual[MAX_PATH+8]{};
    auto n=GetFinalPathNameByHandleW(binary.h,actual,MAX_PATH+8,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
    check(n>4&&n<MAX_PATH+8&&CompareStringOrdinal(actual+4,-1,git.c_str(),-1,TRUE)==CSTR_EQUAL&&
        GetFileInformationByHandle(binary.h,&info)&&!(info.dwFileAttributes&
        (FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_HIDDEN)),
        L"Неподходящий путь к Git. Укажите установленный git.exe.");
    if(op==Worktree)guard.lock(path.substr(0,path.rfind(L'\\')),false);
    auto result=wide(fs::command(root,arguments(op,branch,path),stop,git));
    if(result.rfind(L"Exit code ",0)==0)result.replace(0,10,L"Код выхода ");
    return ui::crlf(result);
}

struct Modal {
    HWND h{},out{},branch{};
    HFONT font{},mono{};
    HBRUSH bg{},panel{};
    COLORREF ink{},paper{},surface{};
    wstring git,dir,result;
    bool dark=false,busy=false;
    std::thread worker;
    std::atomic_bool stop{false},done{false};
    ~Modal(){
        stop=true;if(worker.joinable())worker.join();
        for(auto f:{font,mono})if(f)DeleteObject(f);
        for(auto b:{bg,panel})if(b)DeleteObject(b);
    }
    void toggle(bool work){
        busy=work;
        for(int i=List;i<=Branch;++i)EnableWindow(GetDlgItem(h,i),!work);
        SetWindowTextW(GetDlgItem(h,IDCANCEL),work?L"Остановить":L"Закрыть");
    }
    void launch(int op) {
        if(busy)return;
        auto name=ui::textOf(branch);
        auto path=op==Worktree?chooseNewFolder(h):L"";
        if(op==Worktree&&path.empty())return;
        auto args=arguments(op,name,path);
        auto prompt=L"Проект\n"+dir+L"\n\nКоманда\n\""+git+L"\" "+args+
           L"\n\nИспользуйте доверенный Git и проект. Настройки проекта могут запускать программы. "
           L"Результат останется в приложении.";
        if(op==Switch)prompt+=L"\n\nGit переключит ветку без принудительного сброса. Сохраните изменения редактора.";
        if(op==Worktree)prompt+=L"\n\nGit создаст новую ветку от HEAD и рабочую папку.";
        if(MessageBoxW(h,prompt.c_str(),L"Выполнить команду Git?",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)return;
        stop=false;done=false;toggle(true);
        SetWindowTextW(out,L"Выполняется Git…");
        if(!SetTimer(h,1,100,nullptr)){toggle(false);throw Error{L"Не удалось запустить таймер."};}
        try{
            worker=std::thread([this,op,path,name]{
                try {result=execute(op,git,dir,name,path,stop);}
                catch(const Error& e){result=e.message;}
                catch(const std::exception& e){result=stop?L"Команда остановлена. Проверьте состояние проекта.":L"Git · "+wide(e.what());}
                catch(...){result=L"Ошибка запуска Git.";}
                done=true;
            });
        }catch(...){KillTimer(h,1);toggle(false);throw Error{L"Не удалось запустить Git."};}
    }
    void init() {
        auto dc=GetDC(h);int dpi=GetDeviceCaps(dc,LOGPIXELSY);ReleaseDC(h,dc);
        auto px=[&](int n){return MulDiv(n,dpi,96);};
        auto face=[&](const wchar_t* name){
            return CreateFontW(-px(14),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,name);
        };
        font=face(L"Segoe UI");mono=face(L"Consolas");
        ink=dark?RGB(235,235,235):RGB(30,30,30);
        paper=dark?RGB(30,30,30):RGB(255,255,255);
        surface=dark?RGB(43,43,43):RGB(243,243,243);
        bg=CreateSolidBrush(paper);panel=CreateSolidBrush(surface);
        SetWindowTextW(h,L"Ветки и рабочие деревья  ·  Git");
        RECT r{0,0,px(680),px(450)};
        AdjustWindowRectEx(&r,DWORD(GetWindowLongW(h,GWL_STYLE)),FALSE,DWORD(GetWindowLongW(h,GWL_EXSTYLE)));
        RECT p{};GetWindowRect(GetWindow(h,GW_OWNER),&p);
        int width=r.right-r.left,height=r.bottom-r.top;
        SetWindowPos(h,nullptr,(p.left+p.right-width)/2,(p.top+p.bottom-height)/2,width,height,SWP_NOZORDER);
        auto add=[&](int id,LPCWSTR type,LPCWSTR title,int x,int y,int w,int ht,DWORD style){
            auto ctl=CreateWindowExW(0,type,title,WS_VISIBLE|WS_CHILD|style,px(x),px(y),px(w),px(ht),
                   h,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
            SendMessageW(ctl,WM_SETFONT,(WPARAM)(id==Output?mono:font),TRUE);return ctl;
        };
        auto button=[&](int id,LPCWSTR text,int x,int y,int w){return add(id,L"Button",text,x,y,w,32,WS_TABSTOP|BS_PUSHBUTTON);};
        add(Label,L"Static",dir.c_str(),18,14,644,24,SS_PATHELLIPSIS|SS_NOPREFIX);
        button(List,L"Показать ветки",18,46,147);button(History,L"История коммитов",172,46,169);
        button(Worktree,L"Создать рабочее дерево и ветку…",348,46,314);
        add(-1,L"Static",L"Ветка",18,94,58,22,0);
        branch=add(Branch,L"Edit",L"",78,90,244,27,WS_TABSTOP|ES_AUTOHSCROLL|WS_BORDER);
        SendMessageW(branch,EM_LIMITTEXT,150,0);
        button(Create,L"Создать от HEAD",332,86,158);button(Switch,L"Переключиться",499,86,163);
        out=add(Output,L"Edit",L"Запросите список веток или историю.\r\nДля создания рабочего дерева введите имя новой ветки.",
             18,133,644,255,WS_TABSTOP|ES_MULTILINE|ES_READONLY|WS_VSCROLL|WS_HSCROLL|ES_AUTOHSCROLL|ES_NOHIDESEL);
        SendMessageW(out,EM_LIMITTEXT,100000,0);
        add(-1,L"Static",L"Локальный Git   ·   Без отправки на сервер",18,408,455,22,0);
        button(IDCANCEL,L"Закрыть",530,400,132);
        SetFocus(GetDlgItem(h,List));
    }
};
inline INT_PTR CALLBACK procedure(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    auto m=(Modal*)GetWindowLongPtrW(h,DWLP_USER);
    if(msg==WM_INITDIALOG){
        m=(Modal*)lp;SetWindowLongPtrW(h,DWLP_USER,lp);m->h=h;m->init();return FALSE;
    }
    if(!m)return FALSE;
    if(msg==WM_CTLCOLORDLG)return (INT_PTR)m->bg;
    if(msg==WM_CTLCOLORSTATIC||msg==WM_CTLCOLOREDIT){
        auto dc=(HDC)wp;bool edit=(HWND)lp==m->out || (HWND)lp==m->branch;
        SetTextColor(dc,m->ink);SetBkColor(dc,edit?m->surface:m->paper);
        return (INT_PTR)(edit?m->panel:m->bg);
    }
    if(msg==WM_TIMER&&m->busy&&m->done.load()){
        KillTimer(h,1);m->worker.join();m->toggle(false);SetWindowTextW(m->out,m->result.c_str());return TRUE;
    }
    if(msg==WM_CLOSE||(msg==WM_COMMAND&&LOWORD(wp)==IDCANCEL)){
        if(m->busy)m->stop=true;else EndDialog(h,0);return TRUE;
    }
    if(msg==WM_COMMAND&&HIWORD(wp)==BN_CLICKED&&LOWORD(wp)>=List&&LOWORD(wp)<=Worktree){
        try {m->launch(LOWORD(wp));}
        catch(const Error& e){SetWindowTextW(m->out,e.message.c_str());}
        catch(...){SetWindowTextW(m->out,L"Проверьте выбранное имя и путь.");}
        return TRUE;
    }
    return FALSE;
}
} // namespace detail
inline void open(HWND owner,const std::wstring& cwd,bool dark) {
    detail::Modal modal;modal.dark=dark;
    try {
        modal.dir=detail::fs::rootDir(u8(cwd));
        detail::fs::Directories check;
        check.lock(modal.dir,false);
        modal.git=detail::findGit();if(modal.git.empty())return;
        detail::verifyGit(modal.git);
    }catch(...){MessageBoxW(owner,L"Укажите локальную папку и доверенный git.exe.",L"Git",MB_OK|MB_ICONWARNING);return;}
    struct alignas(4) Template {DLGTEMPLATE dialog;WORD menu,klass,title;} layout{};
    layout.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;
    layout.dialog.cx=390;layout.dialog.cy=260;
    if(DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.dialog,owner,detail::procedure,(LPARAM)&modal)==-1)
        MessageBoxW(owner,L"Не удалось открыть окно Git.",L"Git",MB_OK|MB_ICONERROR);
}
} // namespace gittools
