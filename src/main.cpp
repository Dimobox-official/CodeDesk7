#include "includes.hpp"
#include <deque>
#include "workspace.hpp"
#include "automation.hpp"
#include "gittools.hpp"
#include "conversation.hpp"
#include "jobs.hpp"
#include "navigation.hpp"
#include "sync.hpp"
#include "exchange.hpp"
#include "importchat.hpp"
#include "features.hpp"
#include "actions.hpp"
namespace ui {
LRESULT CALLBACK buttonProc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(msg==WM_MOUSEMOVE&&!GetPropW(w,L"cd.hot")){
        SetPropW(w,L"cd.hot",(HANDLE)1);
        TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,w,0};TrackMouseEvent(&t);InvalidateRect(w,nullptr,FALSE);
    }
    if(msg==WM_MOUSELEAVE||msg==WM_NCDESTROY){RemovePropW(w,L"cd.hot");if(msg==WM_MOUSELEAVE)InvalidateRect(w,nullptr,FALSE);}
    if(msg==WM_SETCURSOR){SetCursor(LoadCursorW(nullptr,IDC_HAND));return TRUE;}
    return DefSubclassProc(w,msg,wp,lp);
}
LRESULT CALLBACK editProc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(msg==WM_CHAR&&wp==1){SendMessageW(w,EM_SETSEL,0,-1);return 0;}
    if(w==editor){
        if(msg==WM_CHAR&&(wp=='\r'||wp=='\n')&&!(GetKeyState(VK_SHIFT)&0x8000)){
            if(!busy&&!loading&&!(lp&(1L<<30)))PostMessageW(win,WM_COMMAND,Send,0);return 0;
        }
        if(msg==WM_SETFOCUS||msg==WM_KILLFOCUS){auto r=rect(left,base,right-left,131);InvalidateRect(win,&r,FALSE);InvalidateRect(w,nullptr,TRUE);}
        if((msg==WM_PAINT||msg==WM_PRINTCLIENT)&&GetWindowTextLengthW(w)==0){
            LRESULT res=DefSubclassProc(w,msg,wp,lp);
            HDC dc=msg==WM_PAINT?GetDC(w):(HDC)wp;RECT r{};GetClientRect(w,&r);r.bottom=px(21);r.left+=px(1);
            label(dc,r,L"Спросите что-нибудь, + для файлов, / для команд",bodyFont,muted);if(msg==WM_PAINT)ReleaseDC(w,dc);return res;
        }
    }
    return DefSubclassProc(w,msg,wp,lp);
}
HWND make(int n,const wchar_t* cls,const wchar_t* title,DWORD style,HFONT font){
    auto w=CreateWindowExW(0,cls,title,WS_TABSTOP|WS_CHILD|style,0,0,10,10,win,(HMENU)(INT_PTR)n,app,nullptr);
    if(w)SendMessageW(w,WM_SETFONT,(WPARAM)font,FALSE);return w;
}
void tips(){
    HWND t=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,
        CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,win,nullptr,app,nullptr);
    if(!t)return;
    pair<int,const wchar_t*> tags[]={
        {Toggle,L"Боковая панель  (Ctrl+B)"},{Cmd,L"Добавить файл или навык, выбрать команду или включить веб-поиск"},
        {Filter,L"Поиск и архив чатов"},{Notes,L"Действия с чатом"},{Options,L"Другие действия"},
        {Model,L"Модель"},{Perm,L"Разрешения проекта"},{Engine,L"Выбор движка"},{Git,L"Ветки, история и изменения"},
        {Chat,L"Чат  (Ctrl+1)"},{Terminal,L"Терминал  (Ctrl+J)"},{Explorer,L"Файлы проекта  (Ctrl+E)"},
        {Changes,L"Изменения  (Ctrl+2)"},{Journal,L"Журнал  (Ctrl+3)"},{Effort,L"Уровень рассуждения модели"},
        {Attach,L"Прикрепить изображение  (Ctrl+I)"},{Send,L"Отправить  (Enter) или прервать  (Esc)"},
        {HideCards,L"Скрыть идеи"},{File,L"Убрать все вложения"}};
    for(auto& tag:tags){TOOLINFOW ti{sizeof(ti)};ti.hwnd=win;ti.uFlags=TTF_IDISHWND|TTF_SUBCLASS;
        ti.uId=(UINT_PTR)ctl(tag.first);ti.lpszText=const_cast<wchar_t*>(tag.second);
        SendMessageW(t,TTM_ADDTOOLW,0,(LPARAM)&ti);}
}
bool controls(){
    editor=make(Prompt,L"Edit",L"",ES_MULTILINE|ES_WANTRETURN|ES_AUTOVSCROLL|ES_NOHIDESEL,bodyFont);
    feed=make(Transcript,L"RICHEDIT50W",L"",ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|ES_NOHIDESEL|WS_VSCROLL,bodyFont);
    list=make(Threads,L"ListBox",L"",LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT|WS_VSCROLL,regular);
    if(!editor||!feed||!list)return false;
    SendMessageW(editor,EM_LIMITTEXT,100000,0);
    SendMessageW(feed,EM_EXLIMITTEXT,0,16*1024*1024);SendMessageW(feed,EM_SETBKGNDCOLOR,0,white);
    SendMessageW(feed,EM_SETUNDOLIMIT,0,0);
    SendMessageW(feed,EM_AUTOURLDETECT,TRUE,0);
    SendMessageW(feed,EM_SETEVENTMASK,0,SendMessageW(feed,EM_GETEVENTMASK,0,0)|ENM_LINK);
    SendMessageW(list,LB_SETITEMHEIGHT,0,px(34));
    SetWindowSubclass(editor,editProc,1,0);SetWindowSubclass(feed,editProc,1,0);
    pair<int,const wchar_t*> buttons[]={
        {Agents,L"Агенты"},{MemoryBtn,L"Память"},{SyncBtn,L"Синхронизация"},
        {Toggle,L"Боковая панель"},{Search,L"Поиск"},{Auto,L"Автоматизации"},{Skills,L"Навыки и плагины"},
        {Settings,L"Настройки"},{Filter,L"Управление чатами"},{Project,L"Выберите проект"},{Terminal,L"Терминал"},
        {Explorer,L"Файлы проекта"},{More,L"Ещё идеи"},{HideCards,L"Скрыть"},{Effort,L"Авто"},{Git,L"Git"},
        {SignBanner,L"Войти в ChatGPT"},{MinBtn,L"Свернуть"},{MaxBtn,L"Развернуть"},{CloseBtn,L"Закрыть"},
        {FileMenu,L"Файл"},{EditMenu,L"Правка"},{ViewMenu,L"Вид"},{WindowMenu,L"Окно"},{HelpMenu,L"Справка"},
        {Cmd,L"Добавить"},{Notes,L"Действия с чатом"},{New,L"Новый чат"},{Folder,L"Открыть папку"},{Engine,L"OpenAI API"},{Auth,L"Ввести ключ API"},{Help,L"Справка"},
        {Chat,L"Чат"},{Changes,L"Изменения"},{Journal,L"Журнал"},{Options,L"Другие действия"},{Attach,L"Изображение"},
        {Model,L"Модель"},{Perm,L"Только чтение"},{Send,L"Отправить"},{Sample1,L"Разобрать проект"},{Sample2,L"Найти ошибку"},
        {Sample3,L"Написать тесты"},{File,L"Убрать вложения"}};
    for(auto& btn:buttons){
        HWND w=make(btn.first,L"Button",btn.second,BS_OWNERDRAW,regular);
        if(!w)return false;
        SetWindowSubclass(w,buttonProc,2,0);
    }
    tips();DragAcceptFiles(win,TRUE);hint(normalStatus());update();refreshList();
    return true;
}
LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_CREATE:win=w;return controls()?0:-1;
    case WM_TIMER:if(wp==1&&!quitting){try{if(!loading&&!timedTask&&due.empty()&&IsWindowEnabled(win))automations::tick(scheduleTarget(),cwd);scheduled();checkExchange();}catch(...){hint(L"Ошибка расписания");}}return 0;
    case CheckSchedule:scheduled();return 0;
    case WM_NCCALCSIZE:return 0;
    case WM_NCACTIVATE:return DefWindowProcW(w,msg,wp,-1);
    case WM_NCHITTEST:{
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ScreenToClient(w,&p);
        RECT box{};GetClientRect(w,&box);int d=px(5);
        if(!IsZoomed(w)){
            bool l=p.x<d,r=p.x>=box.right-d,t=p.y<d,b=p.y>=box.bottom-d;
            if(t)return l?HTTOPLEFT:r?HTTOPRIGHT:HTTOP;
            if(b)return l?HTBOTTOMLEFT:r?HTBOTTOMRIGHT:HTBOTTOM;
            if(l||r)return l?HTLEFT:HTRIGHT;
        }
        if(p.y<px(34)&&ChildWindowFromPointEx(w,p,CWP_SKIPINVISIBLE|CWP_SKIPTRANSPARENT)==w)return HTCAPTION;
        return HTCLIENT;}
    case WM_GETMINMAXINFO:{
        auto mm=(MINMAXINFO*)lp;mm->ptMinTrackSize={px(766),px(538)};
        MONITORINFO m{sizeof(m)};
        if(GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&m)){
            mm->ptMaxSize={m.rcWork.right-m.rcWork.left,m.rcWork.bottom-m.rcWork.top};
            mm->ptMaxPosition={m.rcWork.left-m.rcMonitor.left,m.rcWork.top-m.rcMonitor.top};
        }return 0;}
    case WM_SIZE:if(wp!=SIZE_MINIMIZED&&editor)layout();return 0;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{PAINTSTRUCT ps{};auto dc=BeginPaint(w,&ps);paint(dc);EndPaint(w,&ps);return 0;}
    case WM_PRINTCLIENT:paint((HDC)wp);return 0;
    case WM_CTLCOLORLISTBOX:SetBkColor((HDC)wp,side);return (LRESULT)brushed;
    case WM_CTLCOLOREDIT:SetBkColor((HDC)wp,compose);SetTextColor((HDC)wp,ink);return (LRESULT)composerBrush;
    case WM_MEASUREITEM:((MEASUREITEMSTRUCT*)lp)->itemHeight=px(34);return TRUE;
    case WM_DRAWITEM:{auto& di=*(DRAWITEMSTRUCT*)lp;if(di.CtlID==Threads)drawList(di);else drawButton(di);return TRUE;}
    case WM_NOTIFY:{
        auto notice=(NMHDR*)lp;
        if(notice&&notice->hwndFrom==feed&&notice->code==EN_LINK){
            auto link=(ENLINK*)lp;auto span=link->chrg;
            if(link->msg==WM_LBUTTONUP&&span.cpMin>=0&&span.cpMax>span.cpMin&&span.cpMax-span.cpMin<=2048){
                wchar_t url[2050]{};TEXTRANGEW tr{span,url};SendMessageW(feed,EM_GETTEXTRANGE,0,(LPARAM)&tr);
                wstring u=url;
                if(u.rfind(L"https://",0)==0&&u.find_first_of(L"\r\n\t \"\\")==wstring::npos&&
                    review(L"Открыть ссылку в браузере?",u,L"Открыть",L"Отмена"))ShellExecuteW(w,L"open",url,nullptr,nullptr,SW_SHOW);
            }
        }return 0;}
    case WM_COMMAND:{
        int n=LOWORD(wp);int code=HIWORD(wp);
        if((n==Threads&&code==LBN_SELCHANGE)||(n!=Threads&&code==BN_CLICKED))action(n);
        if(n==Prompt&&code==EN_CHANGE){InvalidateRect(editor,nullptr,TRUE);if(ctl(Send))InvalidateRect(ctl(Send),nullptr,FALSE);}
        return 0;}
    case WM_DROPFILES:{
        auto h=(HDROP)wp;UINT count=DragQueryFileW(h,0xffffffff,nullptr,0);
        for(UINT i=0;i<min(count,4u);++i){wchar_t file[32768]{};if(DragQueryFileW(h,i,file,32768))attach(file);}
        DragFinish(h);return 0;}
    case Signal:{
        unique_ptr<json> ev((json*)lp);
        if(!quitting){try{
            auto type=str(*ev,"type");
            if(type=="transferResult")finishExchange(*ev);
            else if(type=="jobResult")finishJob(*ev);
            else if(type=="scheduled"){if(due.size()<100)due.push_back(*ev);else addLog("Очередь расписания заполнена.");}
            else if(type=="modified"){loading=false;if(str(*ev,"op")=="archive")newChat();refreshList();update();}
            else if(type=="inventory")review(L"Расширения Codex",wide(str(*ev,"text")),L"Готово",L"Закрыть");
            else incoming(*ev);
            if(!due.empty()&&!busy&&!loading)PostMessageW(win,CheckSchedule,0,0);
        }catch(...){stopped("Не удалось обработать сообщение.");}}
        return 0;}
    case Ask:{
        unique_ptr<shared_ptr<Request>> holder((shared_ptr<Request>*)lp);
        auto req=*holder;
        req->answer=!quitting&&!stopping&&busy&&review(req->title,req->body);
        SetEvent(req->event);return 0;}
    case WM_CLOSE:
        if(busy&&MessageBoxW(w,L"Остановить текущую задачу и закрыть окно?",L"CodeDesk 7",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)return 0;
        if(!workspace::canClose())return 0;
        quitting=true;cancelled=true;KillTimer(w,1);workspace::closeAll();
        {
            auto connection=srv::detail::active;
            srv::stop();
            if(worker.joinable())worker.join();
            if(connection)for(int i=0;i<42&&!connection->finished;++i)Sleep(50);
        }
        live.reset();clearKey();DestroyWindow(w);return 0;
    case WM_DESTROY:PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
bool keyboard(const MSG& m){
    if((m.hwnd!=win&&!IsChild(win,m.hwnd))||m.message!=WM_KEYDOWN)return false;
    if(m.wParam==VK_ESCAPE&&busy){cancel();return true;}
    if(m.wParam==VK_TAB){HWND next=GetNextDlgTabItem(win,GetFocus(),(GetKeyState(VK_SHIFT)&0x8000)!=0);if(next)SetFocus(next);return true;}
    if(m.wParam==VK_RETURN&&GetFocus()!=editor&&GetFocus()!=feed){
        auto n=GetDlgCtrlID(GetFocus());if(n>=New&&n<=Feedback){action(n);return true;}
    }
    if(GetKeyState(VK_CONTROL)&0x8000){
        switch(m.wParam){
        case 'N':if(GetKeyState(VK_SHIFT)&0x8000)newWindow();else action(New);return true;case 'O':if(!busy&&!loading)openProject(pickFolder());return true;
        case 'M':action(MemoryBtn);return true;case 'G':action(Agents);return true;case 'R':action(SyncBtn);return true;
        case 'K':action(Search);return true;case 'B':action(Toggle);return true;
        case 'J':action(Terminal);return true;case 'E':action(Explorer);return true;
        case 'I':action(Attach);return true;case 'S':exportChat();return true;
        case '1':case '2':case '3':action(Chat+int(m.wParam-'1'));return true;
        }
    }
    return false;
}
}
#ifdef TEST_UI
#include "../tests/ui.hpp"
#endif
int WINAPI wWinMain(HINSTANCE h,HINSTANCE,PWSTR cmd,int show){
    using namespace ui;
    app=h;uiThread=GetCurrentThreadId();
    SetDllDirectoryW(L"");
    if(FAILED(OleInitialize(nullptr)))return 2;
    Gdiplus::GdiplusStartupInput input;ULONG_PTR token{};
    if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok)return 3;
    INITCOMMONCONTROLSEX c{sizeof(c),ICC_STANDARD_CLASSES|ICC_WIN95_CLASSES};InitCommonControlsEx(&c);
    wchar_t sys[MAX_PATH]{};GetSystemDirectoryW(sys,MAX_PATH);
    auto rich=LoadLibraryW((wstring(sys)+L"\\msftedit.dll").c_str());
    if(!rich){info(L"Не удалось загрузить системную библиотеку msftedit.dll.",MB_ICONERROR);return 4;}
    auto dc=GetDC(nullptr);dpi=GetDeviceCaps(dc,LOGPIXELSY);ReleaseDC(nullptr,dc);if(wcscmp(cmd,L"--self-test")!=0)settings(false);initFonts();
    WNDCLASSEXW wc{sizeof(wc)};wc.hInstance=h;wc.lpfnWndProc=proc;
    wc.hIcon=LoadIconW(h,MAKEINTRESOURCEW(1));wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.lpszClassName=L"CodeDesk7Native";wc.style=CS_VREDRAW|CS_HREDRAW;
    if(!RegisterClassExW(&wc))return 5;
    RECT screen{};SystemParametersInfoW(SPI_GETWORKAREA,0,&screen,0);
    int w=min(px(1120),int(screen.right-screen.left)-px(24));
    int ht=min(px(750),int(screen.bottom-screen.top)-px(24));
    bool test=wcscmp(cmd,L"--self-test")==0;
#ifdef TEST_UI
    test=true;w=px(1080);ht=px(710);storage::scratch=exeDir()+L"\\test-chats-"+wide(storage::uid());
#endif
    win=CreateWindowExW(0,wc.lpszClassName,L"CodeDesk 7   ·   Клиент для Codex",WS_POPUP|WS_THICKFRAME|WS_SYSMENU|WS_MINIMIZEBOX|WS_MAXIMIZEBOX|WS_CLIPCHILDREN,
        (screen.left+screen.right-w)/2,(screen.top+screen.bottom-ht)/2,w,ht,nullptr,nullptr,h,nullptr);
    if(!win)return 6;
    int result=0;
    if(test){
        if(!editor||!feed||!list||!ctl(Send)||wide(u8(L"Привет"))!=L"Привет")result=10;
        else {
            action(Sample1);if(textOf(editor).empty())result=11;
            action(New);action(Journal);action(Chat);
#ifdef TEST_UI
            result=runTests();
#endif
        }
        SendMessageW(win,WM_CLOSE,0,0);
    }else{
        SetTimer(win,1,30000,nullptr);ShowWindow(win,show);UpdateWindow(win);SetFocus(editor);MSG m{};
        while(GetMessageW(&m,nullptr,0,0)>0){
            if(keyboard(m))continue;TranslateMessage(&m);DispatchMessageW(&m);
        }
    }
    freeFonts();FreeLibrary(rich);Gdiplus::GdiplusShutdown(token);OleUninitialize();return result;
}
