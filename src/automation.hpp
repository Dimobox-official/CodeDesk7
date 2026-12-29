#pragma once
#include "common.hpp"
#include <wincrypt.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <cwchar>
#include <stdexcept>

// Timers emit drafts or explicitly opted-in, profile-bound text requests. This module
// has no command runner, network client or access to model credentials.
namespace automations {
namespace detail {
using std::wstring;
using std::string;
using std::to_wstring;
using Seconds = ULONGLONG; // FILETIME epoch, UTC seconds
inline void check(bool result) {
    if (!result) throw std::runtime_error("Local schedule unavailable");
}
inline Seconds seconds(FILETIME value) {
    return ((Seconds(value.dwHighDateTime)<<32)|value.dwLowDateTime)/10000000;
}
inline Seconds now() {
    FILETIME value{};
    GetSystemTimeAsFileTime(&value);
    return seconds(value);
}
inline const Seconds openedAt=now();
inline bool editing=false;
inline SYSTEMTIME asTime(Seconds value) {
    auto ticks=value*10000000;
    FILETIME file{DWORD(ticks),DWORD(ticks>>32)};
    SYSTEMTIME result{};
    check(FileTimeToSystemTime(&file,&result));
    return result;
}
inline Seconds asSeconds(const SYSTEMTIME& value) {
    FILETIME f{};
    check(SystemTimeToFileTime(&value,&f));
    return seconds(f);
}
inline SYSTEMTIME localTime(Seconds utc) {
    auto asUtc=asTime(utc);
    SYSTEMTIME local{};
    check(SystemTimeToTzSpecificLocalTime(nullptr,&asUtc,&local));
    return local;
}
enum Period { Daily,Weekly,Interval };
inline Seconds upcoming(int period,int minute,int day,Seconds current,Seconds prior=0) {
    // Intervals retain their original cadence. Never queue a backlog.
    if (period==Interval) {
        check(minute>0 && minute<=10080);
        const Seconds step=Seconds(minute)*60;
        if (!prior || prior>current) return current+step;
        return prior+((current-prior)/step+1)*step;
    }
    check((period==Daily || period==Weekly) && day>=0 && day<=6 && minute>=0 && minute<1440);
    auto local=localTime(current);
    local.wHour=WORD(minute/60);
    local.wMinute=WORD(minute%60);
    local.wSecond=local.wMilliseconds=0;
    // Advance the calendar in local wall time, then apply the offset for
    // that date. Skip non-existent local times at spring clock changes.
    Seconds base=asSeconds(local);
    for (int i=0;i<16;++i) {
        auto candidate=asTime(base+i*86400);
        if (period==Weekly && (candidate.wDayOfWeek+6)%7!=day) continue;
        SYSTEMTIME utc{};
        if (!TzSpecificLocalTimeToSystemTime(nullptr,&candidate,&utc)) continue;
        Seconds result=asSeconds(utc);
        if (result>current && asSeconds(localTime(result))==base+i*86400) return result;
    }
    throw std::runtime_error("No valid local time.");
}
inline wstring two(int n) { return (n<10?L"0":L"")+to_wstring(n); }
inline wstring when(Seconds t) {
    if (!t) return L"Приостановлено";
    auto x=localTime(t);
    return two(x.wDay)+L"."+two(x.wMonth)+L"."+to_wstring(x.wYear)+L"   "+two(x.wHour)+L":"+two(x.wMinute);
}
inline int number(const wstring& s) {
    if (s.empty() || s.size()>5 || s.find_first_not_of(L"0123456789")!=wstring::npos) return -1;
    return std::stoi(s);
}
inline int minutes(const wstring& s,int period) {
    if (period==Interval) { int n=number(s); return n>=1 && n<=10080?n:-1; }
    size_t pos=s.find(L':');
    if ((pos!=1 && pos!=2) || s.size()!=pos+3) return -1;
    int hour=number(s.substr(0,pos)),minute=number(s.substr(pos+1));
    return hour>=0 && hour<24 && minute>=0 && minute<60?hour*60+minute:-1;
}
inline bool present(const string& s,size_t maxBytes) {
    return s.size()<=maxBytes && s.find('\0')==string::npos && s.find_first_not_of(" \t\r\n")!=string::npos;
}
inline void validate(const json& row) {
    check(row.is_object() && present(str(row,"title"),480) && present(str(row,"text"),60000) &&
          row.at("cwd").is_string() && str(row,"cwd").size()<=100000 &&
          str(row,"cwd").find('\0')==string::npos && row.at("enabled").is_boolean() &&
          row.at("period").is_number_integer() && row.at("minute").is_number_integer() &&
          row.at("day").is_number_integer() && row.at("next").is_number_unsigned());
    int p=row.at("period"),m=row.at("minute"),d=row.at("day");
    Seconds next=row.at("next");
    check(p>=Daily && p<=Interval && d>=0 && d<=6 && (p==Interval?m>=1 && m<=10080:m>=0 && m<1440) &&
          (row.at("enabled").get<bool>()?next>0 && next<265046774400ULL:next==0));
}
inline wstring folder() {
#ifdef TEST_UI
    return storage::scratch;
#else
    wchar_t base[MAX_PATH]{};
    check(SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,0,base)));
    return wstring(base)+L"\\CodexWin7";
#endif
}
inline wstring file() { auto path=folder();check(!path.empty());return path+L"\\Automations.dat"; }
struct LocalBytes {
    DATA_BLOB value{};
    ~LocalBytes(){if(value.pbData){SecureZeroMemory(value.pbData,value.cbData);LocalFree(value.pbData);}}
};
struct LockedFile {
    HANDLE h=INVALID_HANDLE_VALUE;
    explicit LockedFile(const wstring& path,bool lock=false) {
        h=CreateFileW(path.c_str(),lock?GENERIC_WRITE:GENERIC_READ,lock?0:FILE_SHARE_READ,nullptr,
            lock?OPEN_ALWAYS:OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_ATTRIBUTE_NORMAL,nullptr);
        check(h!=INVALID_HANDLE_VALUE);
    }
    LockedFile(const LockedFile&)=delete;
    ~LockedFile(){ CloseHandle(h); }
};
inline json load() {
    auto name=file();
    auto attributes=GetFileAttributesW(name.c_str());
    if (attributes==INVALID_FILE_ATTRIBUTES) {
        DWORD err=GetLastError();
        check(err==ERROR_FILE_NOT_FOUND || err==ERROR_PATH_NOT_FOUND);
        return json::array();
    }
    check(!(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)));
    LockedFile input(name);
    LARGE_INTEGER size{};
    check(GetFileSizeEx(input.h,&size) && size.QuadPart>0 && size.QuadPart<=9*1024*1024);
    std::vector<BYTE> bytes(size_t(size.QuadPart));
    DWORD got=0;
    check(ReadFile(input.h,bytes.data(),DWORD(bytes.size()),&got,nullptr) && got==bytes.size());
    DATA_BLOB in{got,bytes.data()};LocalBytes out;
    check(CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out.value));
    auto doc=json::parse(out.value.pbData,out.value.pbData+out.value.cbData);
    check(doc.at("version")==1 && doc.at("tasks").is_array() && doc.at("tasks").size()<=100);
    for (const auto& row:doc.at("tasks")) validate(row);
    return std::move(doc.at("tasks"));
}
inline void store(const json& records) {
    check(records.is_array() && records.size()<=100);
    for (const auto& row:records) validate(row);
    check(storage::makeDir(folder()));
    string raw=json{{"version",1},{"tasks",records}}.dump();
    check(raw.size()<=8*1024*1024);
    DATA_BLOB clear{DWORD(raw.size()),reinterpret_cast<BYTE*>(raw.data())};
    LocalBytes cipher;
    BOOL ok=CryptProtectData(&clear,L"CodeDesk 7 · Расписание",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&cipher.value);
    SecureZeroMemory(raw.data(),raw.size());
    check(ok && storage::writeText(file(),string(reinterpret_cast<char*>(cipher.value.pbData),cipher.value.cbData)));
}
inline void post(const json& row) {
    json event={{"type","scheduled"},{"title",row.at("title")},{"cwd",row.at("cwd")},{"text",row.at("text")}};
    if(row.contains("target")&&row.at("target").is_object()){event["target"]=row.at("target");event["schedule"]=row;}
    emitEvent(std::move(event));
}
inline void process(Seconds time,Seconds began,json profile=nullptr,const wstring& project={}) {
    if(profile.is_object())profile.erase("label");
    if (editing || GetFileAttributesW(file().c_str())==INVALID_FILE_ATTRIBUTES) return;
    json due=json::array();
    {
        // All windows share one short-lived exclusive write lock. Commit the
        // advanced deadlines before handing any scheduled draft to the UI.
        LockedFile access(file()+L".lock",true);
        auto records=load();
        bool changed=false;
        for (auto& row:records) {
            Seconds prior=row.at("next");
            if (!prior || prior>time) continue;
            if(row.contains("target")&&(row.at("target")!=profile||str(row,"cwd")!=u8(project)))continue;
            bool send=prior>=began&&(!row.contains("target")||time-prior<=90);
            row["next"]=upcoming(row.at("period"),row.at("minute"),row.at("day"),time,prior);
            if(send)due.push_back(row);
            changed=true;
        }
        if (changed) store(records);
    }
    for (const auto& row:due) post(row);
}

enum Control { List=4301,Add,Name,Project,SelectProject,Frequency,WeekDay,ClockLabel,Clock,Preview,Prompt,
               Toggle,Remove,Run,Save,Headline,Note,Mode };
inline constexpr const wchar_t* periods[]={L"Ежедневно",L"Еженедельно",L"Интервал"};
inline constexpr const wchar_t* days[]={L"Понедельник",L"Вторник",L"Среда",L"Четверг",L"Пятница",L"Суббота",L"Воскресенье"};
inline wstring readText(HWND h) {
    wstring s(size_t(GetWindowTextLengthW(h))+1,0);
    s.resize(GetWindowTextW(h,s.data(),int(s.size())));
    return s;
}
struct Panel {
    HWND dialog=nullptr;
    wstring project,current;
    json records=json::array(),draft=nullptr;
    int index=-1,scale=96,period=Daily,day=0;
    bool dark=true,loading=false,dirty=false,automatic=false;
    json destination=nullptr;
    HFONT normal=nullptr,bold=nullptr,small=nullptr;
    HBRUSH background=nullptr,surface=nullptr;
    COLORREF bg{},panel{},fg{},dim{},accent{},highlight{},warning{};
    ~Panel(){for(auto f:{normal,bold,small})if(f)DeleteObject(f);if(background)DeleteObject(background);if(surface)DeleteObject(surface);}
    int px(int n) const {return MulDiv(n,scale,96);}
    HWND control(int id) const {return GetDlgItem(dialog,id);}
    void set(int id,const wstring& s){SetWindowTextW(control(id),s.c_str());InvalidateRect(control(id),nullptr,TRUE);}
    wstring get(int id) const {return readText(control(id));}
    bool ask(const wchar_t* msg) const {return MessageBoxW(dialog,msg,L"Автоматизации",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES;}
    void warn(const wchar_t* msg) const {MessageBoxW(dialog,msg,L"Автоматизации",MB_OK|MB_ICONWARNING);}
    bool discard() const {return !dirty || ask(L"Отменить несохранённые изменения?");}
    void button(int id,const wchar_t* title,int x,int y,int w,int h) {
        add(L"BUTTON",id,title,WS_TABSTOP|BS_OWNERDRAW,x,y,w,h,normal);
    }
    void label(int id,const wchar_t* title,int x,int y,int w,int h,HFONT font=nullptr,DWORD more=0) {
        add(L"STATIC",id,title,SS_NOPREFIX|SS_CENTERIMAGE|more,x,y,w,h,font?font:normal);
    }
    HWND add(const wchar_t* cls,int id,const wchar_t* title,DWORD flags,int x,int y,int w,int h,HFONT font) {
        auto ctrl=CreateWindowExW(0,cls,title,WS_CHILD|WS_VISIBLE|flags,px(x),px(y),px(w),px(h),
                dialog,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);
        check(ctrl!=nullptr);
        SendMessageW(ctrl,WM_SETFONT,(WPARAM)font,FALSE);
        return ctrl;
    }
    void editBox(int id,int x,int y,int w,int h,int limit,bool multi=false) {
        auto field=add(L"EDIT",id,L"",WS_TABSTOP|WS_BORDER|(multi?
               (ES_MULTILINE|ES_WANTRETURN|ES_AUTOVSCROLL|WS_VSCROLL):ES_AUTOHSCROLL),x,y,w,h,normal);
        SendMessageW(field,EM_SETLIMITTEXT,limit,0);
        SendMessageW(field,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(px(6),px(6)));
        if(multi){RECT area{px(7),px(6),px(w-27),px(h-6)};SendMessageW(field,EM_SETRECTNP,0,(LPARAM)&area);}
    }
    void init(HWND h) {
        dialog=h;loading=true;
        SetWindowTextW(h,L"Автоматизации  ·  CodeDesk 7");
        MONITORINFO mon{sizeof(mon)};check(GetMonitorInfoW(MonitorFromWindow(GetParent(h),MONITOR_DEFAULTTONEAREST),&mon));
        RECT area=mon.rcWork;
        HDC dc=GetDC(h);scale=GetDeviceCaps(dc,LOGPIXELSY);ReleaseDC(h,dc);
        int width=area.right-area.left,height=area.bottom-area.top;
        scale=std::min({scale,(width-24)*96/748,(height-62)*96/488});
        scale=std::max(scale,72);
        RECT outer{0,0,px(748),px(488)};
        AdjustWindowRectEx(&outer,GetWindowLongW(h,GWL_STYLE),FALSE,GetWindowLongW(h,GWL_EXSTYLE));
        int ww=outer.right-outer.left,hh=outer.bottom-outer.top;
        SetWindowPos(h,nullptr,area.left+(width-ww)/2,area.top+(height-hh)/2,ww,hh,SWP_NOZORDER|SWP_NOACTIVATE);
        auto font=[&](int size,int weight){
            return CreateFontW(-px(size),0,0,0,weight,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        };
        normal=font(15,400);bold=font(17,600);small=font(13,400);
        bg=dark?RGB(30,30,30):RGB(250,250,250);panel=dark?RGB(46,46,46):RGB(235,236,239);
        fg=dark?RGB(244,244,244):RGB(25,27,30);dim=dark?RGB(182,182,182):RGB(87,92,100);
        accent=dark?RGB(245,245,245):RGB(27,30,35);highlight=dark?RGB(63,68,76):RGB(212,224,242);
        warning=dark?RGB(255,154,149):RGB(161,36,32);
        background=CreateSolidBrush(bg);surface=CreateSolidBrush(panel);
        label(Headline,L"Расписание",18,13,214,28,bold);
        button(Add,L"+  Новая задача",18,52,216,34);
        auto list=add(L"LISTBOX",List,L"",WS_TABSTOP|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT|LBS_OWNERDRAWFIXED|
            LBS_HASSTRINGS|WS_VSCROLL,18,96,216,294,normal);
        SendMessageW(list,LB_SETITEMHEIGHT,0,px(55));
        button(Toggle,L"Пауза",18,403,104,34);button(Remove,L"Удалить",130,403,104,34);
        label(-1,L"Название",254,13,410,28,bold);
        editBox(Name,254,51,476,29,100);
        label(Project,L"",254,88,356,28,small,SS_PATHELLIPSIS);
        button(SelectProject,L"Папка…",620,88,110,28);
        label(-1,L"Повтор",254,127,162,20,small);
        label(ClockLabel,L"Время",582,127,148,20,small);
        button(Frequency,L"",254,151,154,31);
        button(WeekDay,L"",417,151,155,31);
        editBox(Clock,582,151,148,31,5);
        label(Preview,L"",254,190,476,23,small);
        label(-1,L"Текст запроса",254,218,192,26,bold);
        button(Mode,L"",453,216,277,29);
        editBox(Prompt,254,251,476,139,16000,true);
        button(Run,L"Запустить сейчас",254,403,166,34);
        button(Save,L"Сохранить",488,403,126,34);
        button(IDCANCEL,L"Закрыть",622,403,108,34);
        label(Note,L"",18,446,712,28,small);
        populate(records.empty()?-1:0);
        SetFocus(control(records.empty()?Name:List));
    }
    void draw(DRAWITEMSTRUCT& item) {
        HDC dc=item.hDC;RECT r=item.rcItem;
        bool list=item.CtlID==List,primary=item.CtlID==Save;
        bool active=(item.itemState&ODS_SELECTED)!=0,disabled=(item.itemState&ODS_DISABLED)!=0;
        COLORREF color=active?highlight:primary?accent:panel;
        SetDCBrushColor(dc,color);
        FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
        SetBkMode(dc,TRANSPARENT);
        auto font=SelectObject(dc,normal);
        if(list && item.itemID<records.size()){
            const auto& row=records.at(item.itemID);
            auto name=wide(str(row,"title")), run=when(row.at("next"));
            RECT upper{r.left+px(10),r.top+px(4),r.right-px(6),r.top+px(28)};
            RECT lower{upper.left,r.top+px(28),upper.right,r.bottom-px(4)};
            SetTextColor(dc,fg);
            DrawTextW(dc,name.c_str(),-1,&upper,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX|DT_VCENTER);
            SelectObject(dc,small);SetTextColor(dc,dim);
            DrawTextW(dc,run.c_str(),-1,&lower,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX|DT_VCENTER);
        } else if(!list) {
            auto title=readText(item.hwndItem);
            SetTextColor(dc,disabled?dim:primary&&!active?bg:item.CtlID==Remove?warning:fg);
            DrawTextW(dc,title.c_str(),-1,&r,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
        }
        if(item.itemState&ODS_FOCUS){InflateRect(&r,-2,-2);DrawFocusRect(dc,&r);}
        SelectObject(dc,font);
    }
    void preview() {
        if(loading) return;
        int min=minutes(get(Clock),period);
        wstring s;
        if(min<0) s=period==Interval?L"Допустимый интервал от 1 до 10 080 минут":L"Укажите время в формате ЧЧ:ММ";
        else if(index>=0 && !records.at(index).at("enabled").get<bool>()) s=L"Расписание на паузе";
        else {
            Seconds due=index>=0 && !dirty?records.at(index).at("next").get<Seconds>():upcoming(period,min,day,now());
            s=L"Следующий запуск   ·   "+when(due)+L"   ·   местное время";
        }
        set(Preview,s);
    }
    void refresh() {
        set(Mode,automatic?L"Отправлять по расписанию  ▾":L"Черновик с подтверждением  ▾");
        set(Note,automatic?L"При открытом приложении отправляется только текст задачи. Инструменты и память отключены.":L"Когда придёт время, приложение предложит открыть черновик. Отправку подтверждаете вы.");
        set(Project,current.empty()?L"Без проекта":current);
        set(Frequency,wstring(periods[period])+L"  ▾");
        set(WeekDay,wstring(days[day])+L"  ▾");
        ShowWindow(control(WeekDay),period==Weekly?SW_SHOW:SW_HIDE);
        set(ClockLabel,period==Interval?L"Минуты":L"Местное время");
        preview();
    }
    void populate(int selected) {
        loading=true;
        index=selected;dirty=false;
        HWND list=control(List);
        SendMessageW(list,LB_RESETCONTENT,0,0);
        for (const auto& row:records)
            SendMessageW(list,LB_ADDSTRING,0,(LPARAM)wide(str(row,"title")).c_str());
        SendMessageW(list,LB_SETCURSEL,index,0);
        current=project;period=Daily;day=0;automatic=index>=0&&records.at(index).contains("target");
        int min=9*60;
        bool enabled=true;
        if (index>=0) {
            const auto& row=records.at(index);
            current=wide(str(row,"cwd"));period=row.at("period");day=row.at("day");min=row.at("minute");
            enabled=row.at("enabled");
            set(Name,wide(str(row,"title")));set(Prompt,wide(str(row,"text")));
        } else {set(Name,L"");set(Prompt,L"");}
        set(Clock,period==Interval?to_wstring(min):two(min/60)+L":"+two(min%60));
        set(Toggle,enabled?L"На паузу":L"Включить");
        for(auto id:{Toggle,Remove}) EnableWindow(control(id),index>=0);
        loading=false;
        refresh();
    }
    int menu(int id,const wchar_t* const* names,int count,int selected) {
        HMENU options=CreatePopupMenu();
        if(!options)return -1;
        for(int i=0;i<count;++i)AppendMenuW(options,MF_STRING|(i==selected?MF_CHECKED:0),i+1,names[i]);
        RECT anchor{};GetWindowRect(control(id),&anchor);
        int answer=TrackPopupMenu(options,TPM_NONOTIFY|TPM_RETURNCMD|TPM_LEFTALIGN,anchor.left,anchor.bottom,0,dialog,nullptr);
        DestroyMenu(options);
        return answer-1;
    }
    void chooseFolder() {
        const wchar_t* options[]={L"Выбрать папку…",L"Использовать текущий проект",L"Без проекта"};
        int choice=menu(SelectProject,options,3,-1);
        if(choice<0)return;
        wstring value=choice==1?project:L"";
        if(choice==0) {
            IFileOpenDialog* fd=nullptr;
            if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&fd)))){
                warn(L"Не удалось открыть список папок.");return;
            }
            DWORD flags=0;fd->GetOptions(&flags);
            fd->SetOptions(flags|FOS_NOCHANGEDIR|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_DONTADDTORECENT);
            fd->SetTitle(L"Рабочая папка задачи");
            if(SUCCEEDED(fd->Show(dialog))){
                IShellItem* item=nullptr;
                if(SUCCEEDED(fd->GetResult(&item))){
                    LPWSTR raw=nullptr;
                    if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&raw))){value=raw;CoTaskMemFree(raw);}
                    item->Release();
                }
            }
            fd->Release();
            if(value.empty())return;
        }
        if(value!=current){current=value;dirty=true;refresh();}
    }
    void persist(json changes,int select) {
        try {
            check(storage::makeDir(folder()));
            LockedFile access(file()+L".lock",true);
            check(load()==records);
            store(changes);
        } catch(...) {
            warn(L"Не удалось сохранить расписание. Возможно, оно изменилось в другом окне. Скопируйте несохранённый текст и откройте расписание заново.");
            return;
        }
        records=std::move(changes);populate(select);
    }
    void save() {
        auto title=u8(get(Name)),prompt=u8(get(Prompt));
        if(!present(title,480)){warn(L"Укажите название задачи.");SetFocus(control(Name));return;}
        if(!present(prompt,60000)){warn(L"Добавьте текст запроса.");SetFocus(control(Prompt));return;}
        int min=minutes(get(Clock),period);
        if(min<0){warn(get(Preview).c_str());SetFocus(control(Clock));return;}
        if(index<0 && records.size()>=100){warn(L"Можно сохранить до 100 задач.");return;}
        bool enable=index<0 || records.at(index).at("enabled").get<bool>();
        Seconds next=enable?upcoming(period,min,day,now()):0;
        json row={{"title",title},{"text",prompt},{"cwd",u8(current)},{"period",period},
                  {"minute",min},{"day",day},{"next",next},{"enabled",enable}};
        if(automatic){
            if(!destination.is_object()){warn(L"Сначала подключите профиль ChatGPT или локальную модель. Либо смените режим на черновик.");return;}
            if(period==Interval&&min<15&&str(destination,"kind")=="plan"){warn(L"Для автоматической отправки в ChatGPT задайте интервал от 15 минут.");return;}
            auto summary=L"Разрешить повторную отправку текста задачи без запроса при каждом запуске?\n\n"+wide(str(destination,"label"))+
                L"\nМодель · "+wide(str(destination,"model"))+L"\n"+periods[period]+L" · "+get(Clock)+
                L"\n\nЗапросы к ChatGPT расходуют лимит и могут использовать кредиты. Файлы, инструменты, вложения, память и другие чаты не передаются. Результат сохраняется в новом чате. Проверьте текст задачи перед включением.";
            if(!ask(summary.c_str()))return;
            row["target"]=destination;row["target"].erase("label");
        }
        auto changes=records;
        int i=index;
        if(i<0){i=int(changes.size());changes.push_back(row);}else changes.at(i)=row;
        persist(std::move(changes),i);
    }
    void action(int id,int code) {
        if(loading)return;
        if((id==Name||id==Clock||id==Prompt) && code==EN_CHANGE){dirty=true;preview();return;}
        if(id==List && code==LBN_SELCHANGE) {
            int choice=int(SendMessageW(control(List),LB_GETCURSEL,0,0));
            if(choice<0 || choice==index)return;
            if(discard())populate(choice);else SendMessageW(control(List),LB_SETCURSEL,index,0);
            return;
        }
        if(code!=BN_CLICKED)return;
        if(id==IDCANCEL){if(discard())EndDialog(dialog,IDCANCEL);return;}
        if(id==Add){if(discard()){populate(-1);SetFocus(control(Name));}return;}
        if(id==SelectProject){chooseFolder();return;}
        if(id==Mode){
            const wchar_t* labels[]={L"Черновик с подтверждением",L"Отправлять автоматически без инструментов"};
            int option=menu(Mode,labels,2,automatic?1:0);if(option<0)return;
            if(option==1&&!destination.is_object()){warn(L"Подключите ChatGPT или выберите локальную модель и укажите её имя.");return;}
            automatic=option==1;dirty=true;refresh();return;
        }
        if(id==Frequency || id==WeekDay) {
            bool kind=id==Frequency;
            int choice=kind?menu(id,periods,3,period):menu(id,days,7,day);
            if(choice==-1 || choice==(kind?period:day))return;
            if(kind){
                bool changingFormat=(period==Interval)!=(choice==Interval);
                period=choice;
                if(changingFormat)set(Clock,period==Interval?L"60":L"09:00");
            } else day=choice;
            dirty=true;refresh();return;
        }
        if(id==Save || id==IDOK){save();return;}
        if(id==Run) {
            if(index<0 || dirty){warn(L"Сначала сохраните задачу.");return;}
            if(automatic&&!records.at(index).at("enabled").get<bool>()){warn(L"Сначала возобновите задачу.");return;}
            draft=records.at(index);EndDialog(dialog,IDOK);return;
        }
        if(index<0)return;
        if(id==Toggle){
            if(automatic&&!records.at(index).at("enabled").get<bool>()&&!ask(L"Возобновить автоматические запросы с сохранённым профилем и моделью? Может расходоваться лимит."))return;
            if(dirty){warn(L"Сохраните изменения перед переключением расписания.");return;}
            auto changes=records;
            auto& row=changes.at(index);
            bool enabled=!row.at("enabled").get<bool>();
            row["enabled"]=enabled;
            row["next"]=enabled?upcoming(period,row.at("minute"),day,now()):Seconds(0);
            persist(std::move(changes),index);
        } else if(id==Remove && ask(L"Удалить задачу и её расписание?")) {
            auto changes=records;
            changes.erase(changes.begin()+index);
            int select=std::min(index,int(changes.size())-1);
            persist(std::move(changes),select);
        }
    }
};
inline INT_PTR CALLBACK procedure(HWND dialog,UINT msg,WPARAM wp,LPARAM lp) {
    auto panel=reinterpret_cast<Panel*>(GetWindowLongPtrW(dialog,DWLP_USER));
    try {
        if(msg==WM_INITDIALOG){
            panel=reinterpret_cast<Panel*>(lp);
            SetWindowLongPtrW(dialog,DWLP_USER,lp);
            panel->init(dialog);
            return FALSE;
        }
        if(!panel)return FALSE;
        switch(msg){
        case WM_CLOSE:panel->action(IDCANCEL,0);return TRUE;
        case WM_COMMAND:panel->action(LOWORD(wp),HIWORD(wp));return TRUE;
        case WM_MEASUREITEM:reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=panel->px(55);return TRUE;
        case WM_DRAWITEM:panel->draw(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;
        case WM_CTLCOLORDLG:return (INT_PTR)panel->background;
        case WM_CTLCOLORSTATIC:{
            auto dc=(HDC)wp;
            SetTextColor(dc,GetDlgCtrlID((HWND)lp)==Headline?panel->fg:panel->dim);
            SetBkColor(dc,panel->bg);return (INT_PTR)panel->background;}
        case WM_CTLCOLOREDIT:case WM_CTLCOLORLISTBOX:{
            auto dc=(HDC)wp;
            SetTextColor(dc,panel->fg);SetBkColor(dc,panel->panel);return (INT_PTR)panel->surface;}
        }
    }catch(...){EndDialog(dialog,-1);return TRUE;}
    return FALSE;
}
} // namespace detail
inline bool validJob(const json& task){
    if(!task.contains("schedule"))return false;
    try{
        auto records=detail::load();
        for(auto& row:records)if(row==task.at("schedule")&&row.at("enabled")==true)return true;
    }catch(...){}
    return false;
}
inline void tick(const json& target=nullptr,const std::wstring& cwd={}) {
    try {detail::process(detail::now(),detail::openedAt,target,cwd);}
    catch(...) { /* Leave encrypted data intact. Retry on the next timer tick. */ }
}
inline void manage(HWND owner,const std::wstring& cwd,bool dark,const json& target=nullptr) {
    using namespace detail;
    if(editing)return;
    tick(target,cwd);
    editing=true;
    try {
        Panel panel;
        panel.project=cwd;panel.dark=dark;panel.records=load();panel.destination=target;
        // Empty native dialog template. All controls are created in WM_INITDIALOG.
        alignas(DWORD) WORD buffer[32]{};
        auto layout=reinterpret_cast<DLGTEMPLATE*>(buffer);
        layout->style=WS_CAPTION|WS_SYSMENU|WS_POPUP|DS_MODALFRAME|DS_CENTER;
        layout->cx=400;layout->cy=260;
        INT_PTR result=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),layout,owner,procedure,(LPARAM)&panel);
        check(result!=-1);
        if(result==IDOK && panel.draft.is_object())post(panel.draft);
    } catch(...) {
        MessageBoxW(owner,L"Не удалось открыть расписание. Проверьте доступ к локальным данным и учётную запись Windows.",
                    L"Автоматизации",MB_OK|MB_ICONWARNING);
    }
    editing=false;
    tick(target,cwd);
}
} // namespace automations
