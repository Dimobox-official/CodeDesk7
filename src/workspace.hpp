#pragma once
#include <commctrl.h>
#include <deque>
#include <stdexcept>
#include <utility>

// A modeless, user-operated workbench. Its files and terminal contents are
// never added to model conversations or sent to the agent.
namespace workspace {
namespace detail {
using std::wstring;
using std::string;
namespace fs = localtools::impl;
struct Error { wstring text; };
inline void need(bool ok,const wchar_t* text) { if (!ok) throw Error{text}; }
inline constexpr size_t maxBytes=2u*1024*1024;

struct Document {
    wstring path;
    string raw;
    wstring body;
    BY_HANDLE_FILE_INFORMATION id{};
    bool bom=false,locked=false,mixed=false;
    enum End { LF, CRLF, CR } line=LF;
};

inline string bytes(HANDLE h) {
    LARGE_INTEGER size{};
    need(GetFileSizeEx(h,&size) && size.QuadPart>=0 && size.QuadPart<=LONGLONG(maxBytes),
         L"Редактор открывает файлы до 2 МиБ.");
    string data(static_cast<size_t>(size.QuadPart),'\0');
    DWORD n=0;
    need(data.empty() || (ReadFile(h,data.data(),DWORD(data.size()),&n,nullptr) && n==data.size()),
        L"Не удалось прочитать файл.");
    return data;
}

inline Document load(const wstring& path) {
    fs::Directories guard;
    guard.lock(path.substr(0,path.rfind(L'\\')),false);
    fs::Handle h(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                             FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    need(bool(h),L"Нет доступа к файлу. Возможно, он занят или удалён.");
    fs::verify(h.h,path,false);
    Document doc;
    need(GetFileInformationByHandle(h.h,&doc.id)!=0,L"Не удалось проверить файл.");
    doc.path=path;
    doc.raw=bytes(h.h);
    doc.bom=doc.raw.compare(0,3,"\xef\xbb\xbf")==0;
    auto text=doc.raw.substr(doc.bom?3:0);
    need(text.empty() || (text.find('\0')==string::npos &&
        MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0)>0),
        L"Откройте текстовый файл в кодировке UTF-8.");
    auto in=wide(text);
    doc.body.reserve(in.size());
    bool first=true;
    for (size_t i=0;i<in.size();++i) {
        if (in[i]!=L'\n' && in[i]!=L'\r') { doc.body+=in[i];continue; }
        auto end=Document::LF;
        if (in[i]==L'\r') {
            end=Document::CR;
            if (i+1<in.size() && in[i+1]==L'\n') {end=Document::CRLF;++i;}
        }
        if (first) { doc.line=end;first=false; }
        else if (doc.line!=end) doc.mixed=true;
        doc.body+=L"\r\n";
    }
    doc.locked=doc.mixed || (doc.id.dwFileAttributes&FILE_ATTRIBUTE_READONLY);
    return doc;
}

inline string encodeText(const Document& doc,const wstring& text) {
    auto utf=u8(text);
    need(wide(utf)==text && utf.find('\0')==string::npos,L"Невозможно сохранить повреждённый текст.");
    string out=doc.bom?"\xef\xbb\xbf":"";
    for (size_t i=0;i<utf.size();++i) {
        if (utf[i]=='\r' || utf[i]=='\n') {
            if (utf[i]=='\r' && i+1<utf.size() && utf[i+1]=='\n') ++i;
            out+=doc.line==Document::CRLF?"\r\n":doc.line==Document::CR?"\r":"\n";
        } else out+=utf[i];
    }
    need(out.size()<=maxBytes,L"Результат превышает 2 МиБ. Сохранение отменено.");
    return out;
}

inline bool writeBody(HANDLE handle,const string& data) {
    DWORD count=0;
    LARGE_INTEGER start{};
    return SetFilePointerEx(handle,start,nullptr,FILE_BEGIN) &&
           (data.empty() || (WriteFile(handle,data.data(),DWORD(data.size()),&count,nullptr) && count==data.size())) &&
           SetEndOfFile(handle) && FlushFileBuffers(handle);
}

// Check the original identity and bytes on the very same handle used to
// write. The handle excludes writers and replacement throughout the save.
// A flushed recovery copy stays in the same folder until the write succeeds.
inline void save(Document& doc,const wstring& body) {
    need(!doc.path.empty() && !doc.locked,L"Этот файл открыт только для чтения.");
    auto data=encodeText(doc,body);
    fs::Directories guard;
    auto parent=doc.path.substr(0,doc.path.rfind(L'\\'));
    guard.lock(parent,false);
    fs::Handle h(CreateFileW(doc.path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    need(bool(h),L"Файл занят, перемещён или недоступен для записи. Правки остались в редакторе.");
    fs::verify(h.h,doc.path,false);
    BY_HANDLE_FILE_INFORMATION now{};
    need(GetFileInformationByHandle(h.h,&now) && now.dwVolumeSerialNumber==doc.id.dwVolumeSerialNumber &&
         now.nFileIndexLow==doc.id.nFileIndexLow && now.nFileIndexHigh==doc.id.nFileIndexHigh &&
         bytes(h.h)==doc.raw,
         L"Другая программа изменила файл. Сохранение отменено. Скопируйте свои правки и перечитайте файл.");
    if (doc.raw!=data) {
        auto recovery=parent+L"\\.cd7-"+fs::stamp()+L".bak";
        need(recovery.size()<MAX_PATH,L"Путь к резервной копии слишком длинный.");
        fs::Handle copy(CreateFileW(recovery.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
                                     FILE_ATTRIBUTE_HIDDEN,nullptr));
        need(bool(copy),L"Не удалось создать временную резервную копию. Файл не изменён.");
        FILE_DISPOSITION_INFO remove{TRUE};
        if (!writeBody(copy.h,doc.raw)) {
            SetFileInformationByHandle(copy.h,FileDispositionInfo,&remove,sizeof(remove));
            throw Error{L"Не удалось записать резервную копию. Файл не изменён."};
        }
        if (!writeBody(h.h,data)) {
            if (!writeBody(h.h,doc.raw)) throw Error{L"Ошибка записи. Оригинал сохранён в скрытой копии\n"+recovery};
            SetFileInformationByHandle(copy.h,FileDispositionInfo,&remove,sizeof(remove));
            throw Error{L"Не удалось сохранить файл. Исходное содержимое восстановлено."};
        }
        doc.raw=std::move(data);
        doc.body=body;
        if (!SetFileInformationByHandle(copy.h,FileDispositionInfo,&remove,sizeof(remove)))
            throw Error{L"Файл записан. Не удалось убрать временную копию\n"+recovery};
    }
}

// One explicit cmd.exe invocation, no inherited handles except its own pipes.
// Use the agent's environment allowlist but keep the console entirely local.
inline wstring command(const wstring& dir,const wstring& line,std::atomic_bool& stop) {
    need(!line.empty() && line.size()<=4000 && fs::clean(line),L"Недопустимый ввод команды.");
    fs::Directories directories;
    directories.lock(dir,false);
    wchar_t system[MAX_PATH]{};
    auto len=GetSystemDirectoryW(system,MAX_PATH);
    need(len && len<MAX_PATH,L"Не найден системный каталог.");
    wstring shell=wstring(system)+L"\\cmd.exe";
    auto env=fs::environment(shell);
    auto cmd=L"\""+shell+L"\" /d /q /s /c \""+line+L"\"";
    fs::Handle job(CreateJobObjectW(nullptr,nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
    lim.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    need(job && SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&lim,sizeof(lim)),
         L"Не удалось создать группу процессов.");
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    HANDLE read=nullptr,write=nullptr;
    need(CreatePipe(&read,&write,&sa,0)!=FALSE,L"Не удалось создать канал вывода.");
    fs::Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,
        OPEN_EXISTING,0,nullptr)),reader(read),writer(write);
    need(input && SetHandleInformation(read,HANDLE_FLAG_INHERIT,0),L"Ошибка подготовки консоли.");
    SIZE_T size=0;
    InitializeProcThreadAttributeList(nullptr,1,0,&size);
    std::vector<BYTE> memory(size);
    auto list=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
    need(size && InitializeProcThreadAttributeList(list,1,0,&size),L"Не удалось ограничить дескрипторы.");
    fs::Attributes attrs{list};
    HANDLE inherit[]={input.h,write};
    need(UpdateProcThreadAttribute(list,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,inherit,sizeof(inherit),nullptr,nullptr)!=FALSE,
         L"Не удалось передать каналы.");
    STARTUPINFOEXW si{};
    si.StartupInfo.cb=sizeof(si);si.lpAttributeList=list;
    si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput=input.h;si.StartupInfo.hStdError=si.StartupInfo.hStdOutput=write;
    PROCESS_INFORMATION pi{};
    if(stop)return L"Остановлено.";
    need(CreateProcessW(shell.c_str(),cmd.data(),nullptr,nullptr,TRUE,
         CREATE_NO_WINDOW|CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT|EXTENDED_STARTUPINFO_PRESENT,
         env.data(),dir.c_str(),&si.StartupInfo,&pi)!=FALSE,L"Не удалось запустить cmd.exe.");
    fs::Handle process(pi.hProcess),thread(pi.hThread);
    writer.close();input.close();
    if (!AssignProcessToJobObject(job.h,process.h) || ResumeThread(thread.h)==DWORD(-1)) {
        TerminateProcess(process.h,1);
        throw Error{L"Команда не запущена. Невозможно управлять процессом. Запустите приложение через Проводник."};
    }
    auto end=GetTickCount64()+120000;
    string output;
    wstring result;
    bool ended=false;
    while(true) {
        if(stop){result=L"Остановлено.";break;}
        if(GetTickCount64()>=end){result=L"Превышено время ожидания (120 с).";break;}
        DWORD avail=0;
        if(PeekNamedPipe(read,nullptr,0,nullptr,&avail,nullptr) && avail) {
            char buffer[8192];
            DWORD n=0;
            need(ReadFile(read,buffer,std::min<DWORD>(sizeof(buffer),avail),&n,nullptr) && n,L"Ошибка чтения вывода.");
            if(output.size()+n>512u*1024){result=L"Достигнут предел вывода (512 КиБ).";break;}
            output.append(buffer,n);
        } else if(ended)break;
        else {
            auto state=WaitForSingleObject(process.h,35);
            need(state!=WAIT_FAILED,L"Не удалось дождаться результата команды.");
            ended=state==WAIT_OBJECT_0;
        }
    }
    job.close();
    DWORD code=0;
    if(result.empty() && GetExitCodeProcess(process.h,&code)) result=L"Код выхода "+std::to_wstring(code);
    if(output.empty())return result;
    wstring view;
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,output.data(),int(output.size()),nullptr,0))view=wide(output);
    else {
        view.resize(output.size());
        int n=MultiByteToWideChar(CP_OEMCP,0,output.data(),int(output.size()),view.data(),int(view.size()));
        view.resize(n);
    }
    for(auto& c:view)if(fs::hidden(c)&&c!='\n'&&c!='\r'&&c!='\t')c=L'·';
    return ui::crlf(view)+L"\r\n"+result;
}

struct Entry {
    wstring path;
    bool directory=false, loaded=false;
};
enum Control { Files=3001, Shell, Refresh, Save, Run, Clear, Tree, Editor, Console, Prompt };
struct Panel;
inline std::unique_ptr<Panel> active;
inline LRESULT CALLBACK subclass(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
inline LRESULT CALLBACK procedure(HWND,UINT,WPARAM,LPARAM);

struct Panel {
    HWND window{},owner{},tree{},editor{},console{},prompt{};
    HFONT font{},mono{},small{};
    HBRUSH bgBrush{},paneBrush{};
    COLORREF bg{},pane{},line{},ink{},dim{},accent{};
    int dpi=96;
    bool dark=true,terminal=false,busy=false,setting=false;
    wstring root,status,output,draft;
    Document doc;
    std::deque<Entry> entries;
    std::vector<wstring> history;
    size_t index=0;
    std::thread worker;
    std::atomic_bool stop{false},complete{false};

    int px(int n)const { return MulDiv(n,dpi,96); }
    HWND get(int id)const {return GetDlgItem(window,id);}
    ~Panel() {
        stop=true;
        if(worker.joinable())worker.join();
        for(auto f:{font,mono,small})if(f)DeleteObject(f);
        if(bgBrush)DeleteObject(bgBrush);
        if(paneBrush)DeleteObject(paneBrush);
    }
    void hint(const wstring& text) { status=text;InvalidateRect(window,nullptr,FALSE); }
    void error(const wstring& text) {MessageBoxW(window,text.c_str(),L"CodeDesk 7",MB_OK|MB_ICONWARNING);}
    bool dirty() const { return editor && !doc.path.empty() && SendMessageW(editor,EM_GETMODIFY,0,0); }
    void buttons() {
        EnableWindow(get(Save),!doc.locked && dirty());
        EnableWindow(get(Refresh),TRUE);
        SetWindowTextW(get(Run),busy?L"Остановить":L"Выполнить");
        EnableWindow(prompt,!busy);
        InvalidateRect(window,nullptr,FALSE);
    }
    bool commit() {
        if(!dirty())return true;
        try {
            save(doc,ui::textOf(editor));
            SendMessageW(editor,EM_SETMODIFY,FALSE,0);
            buttons();hint(L"Сохранено");return true;
        }catch(const Error& e){error(e.text);}
        catch(...){error(L"Не удалось сохранить файл. Проверьте путь и права доступа.");}
        return false;
    }
    bool allowDiscard() {
        if(!dirty())return true;
        auto answer=MessageBoxW(window,(L"Сохранить изменения?\n\n"+doc.path).c_str(),L"CodeDesk 7",
                                MB_YESNOCANCEL|MB_ICONQUESTION|MB_DEFBUTTON1);
        return answer==IDNO || (answer==IDYES && commit());
    }
    bool canClose() {
        if(busy && MessageBoxW(window,L"Остановить выполняющуюся команду и закрыть окно?",L"CodeDesk 7",
            MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)return false;
        return allowDiscard();
    }
    void loadFile(const wstring& path,bool reload=false) {
        if((!reload && path==doc.path) || !allowDiscard())return;
        try {
            auto next=load(path);
            setting=true;
            bool ok=SetWindowTextW(editor,next.body.c_str())!=FALSE;
            setting=false;
            if(!ok || ui::textOf(editor)!=next.body) {
                SetWindowTextW(editor,doc.body.c_str());
                error(L"Редактор не смог отобразить файл без изменений.");return;
            }
            doc=std::move(next);
            SendMessageW(editor,EM_SETMODIFY,FALSE,0);
            SendMessageW(editor,EM_SETREADONLY,doc.locked,0);
            ShowWindow(editor,terminal?SW_HIDE:SW_SHOW);
            hint(doc.mixed?L"Смешанные окончания строк. Только чтение.":
                 doc.locked?L"Только чтение":L"Ctrl+S   Сохранить изменения");
            buttons();
        }catch(const Error& e){error(e.text);}
        catch(...){error(L"Файл недоступен. Ссылки и системные файлы не открываются.");}
    }
    void fill(HTREEITEM parent,const wstring& folder) {
        fs::Directories guard;
        try {guard.lock(folder,false);}
        catch(...){hint(L"Нет доступа к папке.");return;}
        std::vector<Entry> list;
        WIN32_FIND_DATAW f{};
        fs::Find search{FindFirstFileW((folder+L"\\*").c_str(),&f)};
        if(search.h==INVALID_HANDLE_VALUE)return;
        do {
            wstring leaf=f.cFileName;
            if((f.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_HIDDEN)) ||
               !fs::component(leaf,false) || leaf==L".git")continue;
            auto path=folder+L"\\"+leaf;
            if(path.size()>=MAX_PATH)continue;
            list.push_back({std::move(path),bool(f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)});
            if(list.size()>=3000 || list.size()+entries.size()>=30000){
                hint(L"Показана часть файлов. Откройте более узкую папку.");break;
            }
        }while(FindNextFileW(search.h,&f));
        std::sort(list.begin(),list.end(),[](const Entry& a,const Entry& b){
            if(a.directory!=b.directory)return a.directory;
            return CompareStringOrdinal(a.path.c_str(),-1,b.path.c_str(),-1,TRUE)==CSTR_LESS_THAN;
        });
        for(auto& child:list) {
            entries.emplace_back(std::move(child));
            auto& e=entries.back();
            auto leaf=e.path.substr(e.path.rfind(L'\\')+1);
            TVINSERTSTRUCTW t{};
            t.hParent=parent;t.hInsertAfter=TVI_LAST;
            t.item.mask=TVIF_TEXT|TVIF_PARAM|TVIF_CHILDREN;
            t.item.pszText=leaf.data();
            t.item.lParam=reinterpret_cast<LPARAM>(&e);
            t.item.cChildren=e.directory?1:0;
            SendMessageW(tree,TVM_INSERTITEMW,0,reinterpret_cast<LPARAM>(&t));
        }
    }
    void refresh() {
        SendMessageW(tree,WM_SETREDRAW,FALSE,0);
        TreeView_DeleteAllItems(tree);entries.clear();
        fill(TVI_ROOT,root);
        SendMessageW(tree,WM_SETREDRAW,TRUE,0);
        if(terminal)ShowWindow(tree,SW_HIDE);
        InvalidateRect(tree,nullptr,TRUE);
    }
    void append(const wstring& text) {
        auto n=GetWindowTextLengthW(console);
        if(n+text.size()>1400000) {
            SendMessageW(console,EM_SETSEL,0,std::max(0,n-380000));
            SendMessageW(console,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(L""));
        }
        const auto end=GetWindowTextLengthW(console);
        SendMessageW(console,EM_SETSEL,end,end);
        SendMessageW(console,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(text.c_str()));
        SendMessageW(console,EM_SCROLLCARET,0,0);
    }
    void run() {
        if(busy) {stop=true;hint(L"Остановка…");return;}
        auto cmd=ui::textOf(prompt);
        if(cmd.find_first_not_of(L" \t")==wstring::npos){SetFocus(prompt);return;}
        if(!fs::clean(cmd)){error(L"Недопустимые или скрытые символы в команде.");return;}
        if(history.empty() || history.back()!=cmd)history.push_back(cmd);
        if(history.size()>100)history.erase(history.begin());
        index=history.size();draft.clear();
        SetWindowTextW(prompt,L"");
        append(L"\r\n"+root+L"> "+cmd+L"\r\n");
        stop=false;complete=false;busy=true;buttons();hint(L"Команда выполняется. Вывод появится после завершения.");
        if(!SetTimer(window,1,80,nullptr)) {busy=false;buttons();error(L"Не удалось запустить таймер.");return;}
        try {
            worker=std::thread([this,cmd]{
                try {output=command(root,cmd,stop);}
                catch(const Error& e){output=e.text;}
                catch(...){output=L"Ошибка запуска команды. Проверьте папку и права доступа.";}
                complete.store(true);
            });
        } catch(...) {
            KillTimer(window,1);busy=false;buttons();hint(L"Не удалось запустить команду.");
        }
    }
    void poll() {
        if(!busy || !complete.load())return;
        KillTimer(window,1);worker.join();
        busy=false;append(output+L"\r\n");output.clear();
        buttons();hint(L"Готово");
        if(terminal)SetFocus(prompt);
    }
    void previous(bool up) {
        if(index==history.size())draft=ui::textOf(prompt);
        if(up && index) --index;
        if(!up && index<history.size()) ++index;
        SetWindowTextW(prompt,(index==history.size()?draft:history[index]).c_str());
        const auto end=GetWindowTextLengthW(prompt);
        SendMessageW(prompt,EM_SETSEL,end,end);
    }
    void act(int id) {
        switch(id) {
        case Files:case Shell:mode(id==Shell);break;
        case Run:run();break;
        case Clear:SetWindowTextW(console,L"");SetFocus(prompt);break;
        case Save:commit();break;
        case Refresh:
            if(!doc.path.empty())loadFile(doc.path,true);
            refresh();break;
        }
    }
    void mode(bool value) {
        terminal=value;layout();buttons();
        SetFocus(terminal?(busy?get(Run):prompt):doc.path.empty()?tree:editor);
    }
    void layout() {
        RECT r{};GetClientRect(window,&r);
        int w=r.right,h=r.bottom;
        auto move=[&](int id,int x,int y,int width,int height,bool show){
            SetWindowPos(get(id),nullptr,x,y,std::max(width,1),std::max(height,1),
                SWP_NOZORDER|SWP_NOACTIVATE|(show?SWP_SHOWWINDOW:SWP_HIDEWINDOW));
        };
        move(Files,px(16),px(12),px(84),px(32),true);
        move(Shell,px(105),px(12),px(102),px(32),true);
        move(Refresh,w-px(248),px(12),px(117),px(32),!terminal);
        move(Save,w-px(124),px(12),px(108),px(32),!terminal);
        move(Clear,w-px(124),px(12),px(108),px(32),terminal);
        move(Tree,px(10),px(98),px(221),h-px(139),!terminal);
        move(Editor,px(258),px(98),w-px(274),h-px(139),!terminal&&!doc.path.empty());
        move(Console,px(20),px(91),w-px(40),h-px(192),terminal);
        move(Prompt,px(47),h-px(78),w-px(205),px(25),terminal);
        move(Run,w-px(136),h-px(85),px(118),px(36),terminal);
        InvalidateRect(window,nullptr,FALSE);
    }
    bool init() {
        HDC dc=GetDC(window);dpi=GetDeviceCaps(dc,LOGPIXELSY);ReleaseDC(window,dc);
        bg=dark?RGB(30,30,30):RGB(255,255,255);
        pane=dark?RGB(39,39,39):RGB(245,245,245);
        ink=dark?RGB(236,236,236):RGB(28,28,28);
        dim=dark?RGB(166,166,166):RGB(94,94,94);
        line=dark?RGB(62,62,62):RGB(222,222,222);
        accent=dark?RGB(239,239,239):RGB(31,31,31);
        bgBrush=CreateSolidBrush(bg);paneBrush=CreateSolidBrush(pane);
        auto makeFont=[&](int size,const wchar_t* family){
            return CreateFontW(-px(size),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,family);
        };
        font=makeFont(14,L"Segoe UI");small=makeFont(13,L"Segoe UI");mono=makeFont(15,L"Consolas");
        auto create=[&](int id,const wchar_t* type,const wchar_t* title,DWORD style,HFONT face){
            HWND h=CreateWindowExW(0,type,title,WS_CHILD|WS_TABSTOP|style,0,0,0,0,window,
                       (HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
            if(h){SendMessageW(h,WM_SETFONT,(WPARAM)face,0);SetWindowSubclass(h,subclass,1,(DWORD_PTR)this);}
            return h;
        };
        for(auto button:{std::pair<int,const wchar_t*>{Files,L"Файлы"},{Shell,L"Терминал"},
                         {Refresh,L"Перечитать"},{Save,L"Сохранить"},{Run,L"Выполнить"},{Clear,L"Очистить"}}) {
            if(!create(button.first,L"Button",button.second,BS_OWNERDRAW,font))return false;
        }
        tree=create(Tree,WC_TREEVIEWW,L"",TVS_HASBUTTONS|TVS_LINESATROOT|TVS_SHOWSELALWAYS|TVS_NOTOOLTIPS,font);
        DWORD multi=ES_MULTILINE|ES_WANTRETURN|ES_AUTOHSCROLL|ES_AUTOVSCROLL|WS_VSCROLL|WS_HSCROLL|ES_NOHIDESEL;
        editor=create(Editor,L"Edit",L"",multi,mono);
        console=create(Console,L"Edit",L"",multi|ES_READONLY,mono);
        prompt=create(Prompt,L"Edit",L"",ES_AUTOHSCROLL,mono);
        if(!tree||!editor||!console||!prompt)return false;
        SendMessageW(tree,CCM_SETUNICODEFORMAT,TRUE,0);
        TreeView_SetBkColor(tree,pane);TreeView_SetTextColor(tree,ink);TreeView_SetItemHeight(tree,px(26));
        SendMessageW(editor,EM_SETLIMITTEXT,maxBytes*2,0);
        SendMessageW(console,EM_SETLIMITTEXT,2u*1024*1024,0);
        SendMessageW(prompt,EM_SETLIMITTEXT,4000,0);
        int tab=16;SendMessageW(editor,EM_SETTABSTOPS,1,(LPARAM)&tab);
        append(L"cmd.exe   /   "+root+L"\r\nКаждая команда запускается отдельно. История команд — ↑ и ↓.\r\n");
        status=L"Выберите файл в дереве проекта";
        refresh();layout();buttons();return true;
    }
    void draw(HDC dc,RECT r,const wstring& text,COLORREF color,HFONT face,UINT alignment=DT_LEFT) {
        auto old=SelectObject(dc,face);SetTextColor(dc,color);SetBkMode(dc,TRANSPARENT);
        DrawTextW(dc,text.c_str(),-1,&r,alignment|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        SelectObject(dc,old);
    }
    void paint(HDC dc) {
        RECT r{};GetClientRect(window,&r);int w=r.right,h=r.bottom;
        auto fill=[&](int x,int y,int x2,int y2,COLORREF c){
            RECT a{x,y,x2,y2};SetDCBrushColor(dc,c);FillRect(dc,&a,(HBRUSH)GetStockObject(DC_BRUSH));
        };
        fill(0,0,w,h,bg);
        fill(0,px(55),w,px(55)+1,line);fill(0,h-px(34),w,h,pane);
        if(terminal) {
            draw(dc,{px(20),px(56),w-px(20),px(90)},
                 L"Вручную · Без песочницы · Клиент не отправляет вывод модели",dim,small);
            fill(px(16),h-px(87),w-px(147),h-px(47),pane);
            draw(dc,{px(28),h-px(88),px(46),h-px(48)},L">",ink,mono);
        } else {
            fill(0,px(56),px(241),h-px(34),pane);
            draw(dc,{px(19),px(57),px(227),px(96)},root.substr(root.rfind(L'\\')+1),ink,font);
            if(doc.path.empty()) {
                draw(dc,{px(251),0,w-10,h},L"Выберите файл UTF-8 в дереве проекта",dim,font,DT_CENTER);
            } else {
                wstring title=(dirty()?L"●  ":L"")+doc.path.substr(root.size()+1);
                draw(dc,{px(258),px(57),w-px(110),px(96)},title,ink,font);
                auto format=doc.mixed?L"Mixed":doc.line==Document::CRLF?L"CRLF":doc.line==Document::CR?L"CR":L"LF";
                draw(dc,{w-px(112),px(57),w-px(18),px(96)},wstring(L"UTF-8   ")+format,dim,small,DT_RIGHT);
            }
        }
        draw(dc,{px(18),h-px(34),w-px(18),h},terminal&&!busy?
             L"Enter   Выполнить     ·     120 с     ·     до 512 КиБ вывода     ·     без ввода во время работы":status,dim,small);
    }
    void paintButton(const DRAWITEMSTRUCT& di) {
        int id=di.CtlID;
        bool selected=(id==Files&&!terminal)||(id==Shell&&terminal);
        bool enabled=!(di.itemState&ODS_DISABLED),primary=(id==Save||id==Run)&&enabled;
        COLORREF color=primary?bg:enabled?ink:dim;
        COLORREF back=primary?accent:selected||id==Refresh||id==Clear?pane:bg;
        if(di.itemState&ODS_SELECTED)back=primary?dim:line;
        auto dc=di.hDC;RECT r=di.rcItem;
        FillRect(dc,&r,bgBrush);
        auto b=CreateSolidBrush(back);auto old=SelectObject(dc,b);
        auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
        RoundRect(dc,0,0,r.right,r.bottom,px(12),px(12));SelectObject(dc,pen);SelectObject(dc,old);DeleteObject(b);
        draw(dc,r,ui::textOf(di.hwndItem),color,font,DT_CENTER);
        if(di.itemState&ODS_FOCUS){InflateRect(&r,-3,-3);DrawFocusRect(dc,&r);}
    }
};

inline LRESULT CALLBACK subclass(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR ptr) {
    auto& p=*reinterpret_cast<Panel*>(ptr);
    if(msg==WM_KEYDOWN) {
        bool ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0;
        if(ctrl && wp=='S' && !p.terminal){p.commit();return 0;}
        if(ctrl && wp=='A' && w!=p.tree){SendMessageW(w,EM_SETSEL,0,-1);return 0;}
        if(w==p.prompt && (wp==VK_UP||wp==VK_DOWN)){p.previous(wp==VK_UP);return 0;}
        if(wp==VK_ESCAPE && p.busy){p.stop=true;return 0;}
        if(wp==VK_TAB && w!=p.editor) {
            auto next=GetNextDlgTabItem(p.window,w,(GetKeyState(VK_SHIFT)&0x8000)!=0);
            if(next)SetFocus(next);return 0;
        }
        if(wp==VK_RETURN && GetDlgCtrlID(w)>=Files && GetDlgCtrlID(w)<=Clear){
            if(!(lp&(1L<<30)))PostMessageW(p.window,WM_COMMAND,GetDlgCtrlID(w),0);
            return 0;
        }
    }
    if(msg==WM_CHAR) {
        if(wp==1||wp==19||(wp==VK_TAB&&w!=p.editor))return 0;
        if(w==p.prompt && (wp=='\r'||wp=='\n')){
            if(!p.busy && !(lp&(1L<<30)))p.run();return 0;
        }
    }
    return DefSubclassProc(w,msg,wp,lp);
}

inline LRESULT CALLBACK procedure(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    auto p=reinterpret_cast<Panel*>(GetWindowLongPtrW(w,GWLP_USERDATA));
    if(msg==WM_NCCREATE) {
        p=static_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(w,GWLP_USERDATA,(LONG_PTR)p);p->window=w;
    }
    if(!p)return DefWindowProcW(w,msg,wp,lp);
    switch(msg) {
    case WM_CREATE:return p->init()?0:-1;
    case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize={p->px(690),p->px(410)};return 0;
    case WM_SIZE:if(wp!=SIZE_MINIMIZED && p->prompt)p->layout();return 0;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{PAINTSTRUCT ps{};HDC dc=BeginPaint(w,&ps);p->paint(dc);EndPaint(w,&ps);return 0;}
    case WM_DRAWITEM:p->paintButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;
    case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:{
        bool entry=(HWND)lp==p->prompt;
        SetBkColor((HDC)wp,entry?p->pane:p->bg);SetTextColor((HDC)wp,p->ink);
        return (LRESULT)(entry?p->paneBrush:p->bgBrush);
    }
    case WM_NOTIFY:{
        auto note=reinterpret_cast<NMTREEVIEWW*>(lp);
        if(note->hdr.hwndFrom!=p->tree)break;
        if(note->hdr.code==TVN_ITEMEXPANDINGW && note->action==TVE_EXPAND) {
            auto item=reinterpret_cast<Entry*>(note->itemNew.lParam);
            if(item && !item->loaded){item->loaded=true;p->fill(note->itemNew.hItem,item->path);}
        } else if(note->hdr.code==TVN_SELCHANGEDW) {
            auto item=reinterpret_cast<Entry*>(note->itemNew.lParam);
            if(item && !item->directory)p->loadFile(item->path);
        }
        break;
    }
    case WM_COMMAND:
        if(LOWORD(wp)==Editor && HIWORD(wp)==EN_CHANGE && !p->setting) {
            EnableWindow(p->get(Save),!p->doc.locked && p->dirty());
            p->hint(p->dirty()?L"Несохранённые изменения   ·   Ctrl+S":L"Готово");
        } else if(HIWORD(wp)==BN_CLICKED)p->act(LOWORD(wp));
        return 0;
    case WM_TIMER:if(wp==1)p->poll();return 0;
    case WM_CLOSE:if(p->canClose())DestroyWindow(w);return 0;
    case WM_DESTROY:p->stop=true;KillTimer(w,1);if(p->worker.joinable())p->worker.join();return 0;
    case WM_NCDESTROY:p->window=nullptr;SetWindowLongPtrW(w,GWLP_USERDATA,0);break;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
} // namespace detail

inline bool canClose() {
    return !detail::active || !detail::active->window || detail::active->canClose();
}
inline void closeAll() {
    if(detail::active && detail::active->window)DestroyWindow(detail::active->window);
    detail::active.reset();
}
inline void open(HWND owner,const std::wstring& directory,bool terminal,bool dark) {
    using namespace detail;
    wstring root;
    try {
        root=fs::rootDir(u8(directory));
        fs::Directories check;
        check.lock(root,false);
    } catch(...) {
        MessageBoxW(owner,L"Откройте папку проекта на локальном диске. Ссылки и корни дисков не поддерживаются.",
            L"CodeDesk 7",MB_OK|MB_ICONINFORMATION);return;
    }
    if(active && active->window && active->root==root && active->owner==owner && active->dark==dark) {
        ShowWindow(active->window,SW_RESTORE);SetForegroundWindow(active->window);active->mode(terminal);return;
    }
    if(!canClose())return;
    closeAll();
    auto instance=GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);wc.hInstance=instance;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.lpfnWndProc=procedure;wc.lpszClassName=L"CodeDesk7.Workspace";
    wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));wc.style=CS_HREDRAW|CS_VREDRAW;
    if(!RegisterClassExW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return;
    INITCOMMONCONTROLSEX c{sizeof(c),ICC_TREEVIEW_CLASSES};InitCommonControlsEx(&c);
    active=std::make_unique<Panel>();
    auto& p=*active;p.owner=owner;p.root=root;p.terminal=terminal;p.dark=dark;
    auto dc=GetDC(owner);p.dpi=GetDeviceCaps(dc,LOGPIXELSY);ReleaseDC(owner,dc);
    MONITORINFO mi{};mi.cbSize=sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&mi);
    auto r=mi.rcWork;
    int width=std::min(p.px(1030),int(r.right-r.left)-20),height=std::min(p.px(670),int(r.bottom-r.top)-20);
    auto title=root+L"    ·    CodeDesk 7";
    HWND h=CreateWindowExW(0,wc.lpszClassName,title.c_str(),WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
        (r.left+r.right-width)/2,(r.top+r.bottom-height)/2,width,height,owner,nullptr,instance,&p);
    if(!h) {
        active.reset();
        MessageBoxW(owner,L"Не удалось открыть окно проекта.",L"CodeDesk 7",MB_OK|MB_ICONWARNING);return;
    }
    ShowWindow(h,SW_SHOW);p.mode(terminal);
}
} // namespace workspace
