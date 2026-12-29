#pragma once
#include <commctrl.h>
#include <richedit.h>
#include <windowsx.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shlwapi.h>
namespace ui {
using namespace std;
using C=COLORREF;
bool dark=true,sidebar=true,suggestions=true,archived=false,webSearch=false;
int effort=0;
wstring searchQuery;
const wchar_t* amounts[]={L"Авто",L"Низкий",L"Средний",L"Высокий",L"Очень высокий",L"Максимальный"};
const char* effortName[]={"","low","medium","high","xhigh","max"};
C white,side,blue,pale,ink,muted,edge,hover,red,green,soft,compose,dim,subtle;
HBRUSH composerBrush{};
void palette(){
    white=dark?RGB(24,24,24):RGB(255,255,255);
    side=dark?RGB(27,32,39):RGB(242,244,247);
    blue=dark?RGB(160,194,249):RGB(34,90,175);
    pale=dark?RGB(54,62,76):RGB(224,233,248);
    ink=dark?RGB(239,239,239):RGB(29,29,30);
    muted=dark?RGB(169,171,175):RGB(98,102,108);
    edge=dark?RGB(51,51,53):RGB(221,222,226);
    hover=dark?RGB(49,54,62):RGB(225,229,234);
    red=dark?RGB(255,148,151):RGB(182,33,45);
    green=dark?RGB(123,218,163):RGB(21,126,91);
    soft=dark?RGB(37,37,38):RGB(245,245,246);
    compose=dark?RGB(31,31,32):RGB(255,255,255);
    subtle=dark?RGB(45,45,46):RGB(240,241,243);
    dim=dark?RGB(129,133,141):RGB(115,119,124);
}
enum Id{New=101,Folder,Engine,Auth,Help,Options,Chat,Changes,Journal,Attach,Model,Perm,Send,Sample1,Sample2,Sample3,Threads,Prompt,Transcript,File,Toggle,Search,Auto,Skills,Settings,Filter,Project,Terminal,Explorer,More,HideCards,Effort,Git,SignBanner,ToolsMenu,MinBtn,MaxBtn,CloseBtn,FileMenu,EditMenu,ViewMenu,WindowMenu,HelpMenu,Cmd,Notes,Agents,MemoryBtn,SyncBtn,Feedback};
int teamMode=0;
bool muteMemory=false,autoExchange=false;
HWND ctl(int id){return GetDlgItem(win,id);}
HWND editor{},feed{},list{};
HFONT regular{},medium{},small{},strong{},heading{},mono{},bodyFont{};
HBRUSH brushed{};
int dpi=96, W=1100,H=720,S=245,left=0,right=0,base=0,heroY=0,active=Chat;
wstring cwd,serverPath,status,account;
string id,key,model="gpt-6.2-sol",delta,logbook,diff;
json items=json::array(),threadList=json::array();
vector<string> models={"gpt-6.2-sol","gpt-6-luna","gpt-6.3-astra"},images;
bool busy=false,server=false,ready=false,writable=false,answering=false,loading=false,stopping=false,gitBusy=false;
atomic_bool cancelled{false};
bool offline=false;
bool plan=true,authBusy=false;
string profile;
vector<string> modelNames;
int localPort=8080;
thread worker;
int px(int n){return MulDiv(n,dpi,96);}
RECT rect(int x,int y,int w,int h){return {px(x),px(y),px(x+w),px(y+h)};}
HFONT makeFont(int size,bool bold=false,bool fixed=false){
    return CreateFontW(-px(size),0,0,0,bold?600:400,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,fixed?L"Consolas":L"Segoe UI");
}
void initFonts(){
    palette();composerBrush=CreateSolidBrush(compose);
    regular=makeFont(14);medium=makeFont(14,true);small=makeFont(13);strong=makeFont(17,true);
    heading=makeFont(27,true);mono=makeFont(14,false,true);bodyFont=makeFont(15);
    brushed=CreateSolidBrush(side);
}
void freeFonts(){for(auto f:{regular,medium,small,strong,heading,mono,bodyFont})DeleteObject(f);DeleteObject(brushed);DeleteObject(composerBrush);}
void fill(HDC dc,RECT r,C c){
    SetDCBrushColor(dc,c);FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
}
void label(HDC dc,RECT r,const wstring& s,HFONT font,C color,UINT align=DT_LEFT) {
    auto before=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,color);
    DrawTextW(dc,s.c_str(),-1,&r,DT_NOPREFIX|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|align);
    SelectObject(dc,before);
}
Gdiplus::Color gc(C c){return Gdiplus::Color(GetRValue(c),GetGValue(c),GetBValue(c));}
void rounded(HDC dc,RECT r,int radius,C bg,C line) {
    using namespace Gdiplus;
    Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);
    float x=(float)r.left+.65f,y=(float)r.top+.65f,w=(float)(r.right-r.left)-1.3f,h=(float)(r.bottom-r.top)-1.3f;
    float d=min(float(px(radius*2)),min(w,h)); if(d<=0)return;
    GraphicsPath path;
    path.AddArc(x,y,d,d,180.f,90.f);path.AddArc(x+w-d,y,d,d,270.f,90.f);
    path.AddArc(x+w-d,y+h-d,d,d,0.f,90.f);path.AddArc(x,y+h-d,d,d,90.f,90.f);path.CloseFigure();
    SolidBrush b(gc(bg));g.FillPath(&b,&path);
    if(bg!=line){Pen p(gc(line),max(1.f,dpi/96.f));g.DrawPath(&p,&path);}
}
void icon(HDC dc,int x,int y,int size,int kind,C color) {
    using namespace Gdiplus;
    Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);g.TranslateTransform(float(x),float(y));g.ScaleTransform(size/24.f,size/24.f);
    Pen p(gc(color),kind==Send?2.45f:1.75f);p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);p.SetLineJoin(LineJoinRound);
    SolidBrush brush(gc(color));
    auto line=[&](int a,int b,int c,int d){g.DrawLine(&p,a,b,c,d);};
    auto dot=[&](int a,int b){g.FillEllipse(&brush,a-2,b-2,4,4);};
    switch(kind){
    case Send:if(busy){g.FillRectangle(&brush,6,6,12,12);}else{line(12,4,12,20);line(4,12,12,4);line(12,4,20,12);}break;
    case New:line(11,4,4,4);line(4,4,4,20);line(4,20,20,20);line(20,20,20,13);line(10,11,18,3);line(18,3,21,6);line(21,6,13,14);line(13,14,9,15);line(9,15,10,11);break;
    case Toggle:g.DrawRectangle(&p,2,4,20,16);line(9,4,9,20);break;
    case Terminal:g.DrawRectangle(&p,2,3,20,18);line(6,8,10,12);line(10,12,6,16);line(13,16,18,16);break;
    case Agents:g.DrawEllipse(&p,6,3,8,8);g.DrawArc(&p,2,14,16,14,180,180);g.DrawArc(&p,14,4,6,7,270,180);g.DrawArc(&p,11,14,11,14,280,80);break;
    case MemoryBtn:g.DrawRectangle(&p,5,3,15,18);line(9,3,9,21);line(3,8,6,8);line(3,15,6,15);line(12,9,17,9);line(12,13,16,13);break;
    case SyncBtn:g.DrawArc(&p,3,3,18,18,205,125);line(20,4,20,9);line(20,9,15,9);g.DrawArc(&p,3,3,18,18,25,125);line(4,20,4,15);line(4,15,9,15);break;
    case Auto:g.DrawEllipse(&p,2,2,20,20);line(12,6,12,12);line(12,12,16,14);break;
    case Skills:for(int u:{3,14})for(int v:{3,14})g.DrawEllipse(&p,u,v,7,7);break;
    case Settings:g.DrawEllipse(&p,4,4,16,16);g.DrawEllipse(&p,9,9,6,6);for(int i=0;i<8;i++){g.TranslateTransform(12.f,12.f);g.RotateTransform(45.f);g.TranslateTransform(-12.f,-12.f);line(12,1,12,4);}break;
    case Cmd:line(5,12,19,12);line(12,5,12,19);break;
    case Search:g.DrawEllipse(&p,3,3,13,13);line(15,15,21,21);break;
    case Filter:line(3,6,21,6);line(6,12,18,12);line(9,18,15,18);break;
    case Git:g.DrawEllipse(&p,3,3,5,5);g.DrawEllipse(&p,3,16,5,5);g.DrawEllipse(&p,16,3,5,5);line(6,8,6,16);line(18,8,18,12);line(18,12,6,15);break;
    case Changes:g.DrawRectangle(&p,3,3,18,18);line(14,3,14,21);line(6,9,11,9);line(8,7,8,11);line(6,15,11,15);break;
    case Chat:g.DrawRectangle(&p,3,4,18,13);line(7,17,7,21);line(7,21,12,17);break;
    case Journal:line(5,5,20,5);line(5,12,15,12);line(5,19,20,19);break;
    case Notes:line(4,6,13,6);line(4,11,11,11);line(4,16,8,16);line(11,18,20,9);line(20,9,22,11);line(22,11,13,20);line(13,20,10,21);line(10,21,11,18);break;
    case Explorer:case ToolsMenu:
    case Folder:line(2,5,9,5);line(9,5,12,8);line(12,8,22,8);line(22,8,22,19);line(22,19,2,19);line(2,19,2,5);line(2,11,22,11);break;
    case Engine:g.DrawRectangle(&p,4,4,16,13);line(2,20,22,20);break;
    case Auth:g.DrawEllipse(&p,8,3,8,8);g.DrawArc(&p,4,14,16,14,180,180);break;
    case Attach:g.DrawRectangle(&p,3,4,18,16);dot(16,9);line(3,17,9,11);line(9,11,17,19);break;
    case Perm:g.DrawRectangle(&p,5,10,14,10);g.DrawArc(&p,8,3,8,13,180,180);line(12,14,12,16);break;
    case Options:dot(4,12);dot(12,12);dot(20,12);break;
    case Help:g.DrawEllipse(&p,2,2,20,20);line(12,11,12,16);line(12,7,12,7);break;
    case Sample1:g.DrawRectangle(&p,5,3,14,18);line(9,8,15,8);line(9,12,15,12);line(9,16,12,16);break;
    case Sample2:g.DrawEllipse(&p,3,3,13,13);line(15,15,21,21);break;
    case Sample3:line(3,12,9,18);line(9,18,21,6);break;
    case HideCards:case CloseBtn:case File:line(6,6,18,18);line(18,6,6,18);break;
    case MinBtn:line(5,12,19,12);break;
    case MaxBtn:g.DrawRectangle(&p,5,5,14,14);break;
    case -1:line(8,10,12,14);line(12,14,16,10);break;
    default:line(5,6,11,12);line(11,12,5,18);line(14,18,20,18);break;
    }
}
wstring basenameOf(const wstring& p) {auto a=p.find_last_of(L"\\/");return a==wstring::npos||a+1>=p.size()?p:p.substr(a+1);}
wstring clean(wstring s){for(auto&c:s)if(c<32)c=L' ';return s;}

int page=0;
const wchar_t* samples[3][3]={
 {L"Объясни, как устроен этот проект",L"Найди ошибки в последней правке",L"Напиши тесты для важных сценариев"},
 {L"Собери инструкцию по запуску",L"Проверь, что замедляет приложение",L"Составь план рефакторинга"},
 {L"Разбери структуру базы данных",L"Проверь зависимости проекта",L"Подготовь заметки к выпуску"}
};
bool needsSign(){return plan&&profile.empty()&&!busy&&!loading;}
bool emptyView(){
    return (active==Chat&&items.empty()&&delta.empty())||(active==Journal&&logbook.empty())||(active==Changes&&diff.empty());
}
void mark(HDC dc,int x,int y,int size,C color){
    using namespace Gdiplus;
    Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.TranslateTransform(float(x),float(y));g.ScaleTransform(size/40.f,size/40.f);
    GraphicsPath outline;
    const PointF p[]={{19,3},{25,5},{31,6},{35,12},{35.5f,18},{37,24},{33,30},{28,32},{24,37},{17,36},{11,34},{8,29},{4,26},{3,20},{5,15},{6,9},{12,6}};
    outline.AddClosedCurve(p,17,.75f);
    Pen pen(gc(color),2.5f);pen.SetLineCap(LineCapRound,LineCapRound,DashCapRound);pen.SetLineJoin(LineJoinRound);
    g.DrawPath(&pen,&outline);g.DrawLine(&pen,12,15,17,20);g.DrawLine(&pen,17,20,12,25);g.DrawLine(&pen,21,25,28,25);
}
void drawButton(DRAWITEMSTRUCT& item){
    HWND w=item.hwndItem; RECT r=item.rcItem; HDC dc=item.hDC;int n=item.CtlID;
    int h=r.bottom-r.top,width=r.right;
    bool down=item.itemState&ODS_SELECTED,disabled=item.itemState&ODS_DISABLED;
    bool hot=GetPropW(w,L"cd.hot")!=nullptr&&!disabled;
    bool titlebar=n>=MinBtn&&n<=HelpMenu;
    bool sidebarButton=n==New||n==Settings||n==Folder||n==Search||n==Filter||n==Skills||n==Auto||n==Agents||n==MemoryBtn||n==SyncBtn||n==Auth||n==Toggle;
    bool input=n==Model||n==Effort||n==Cmd||n==Send||n==Attach;
    C bg=sidebarButton||titlebar?side:input?compose:white;
    fill(dc,r,bg);
    C color=disabled?dim:ink;
    C f=down?edge:hot?hover:bg,stroke=f;
    bool card=n>=Sample1&&n<=Sample3;
    wstring text=textOf(w);
    HFONT font=regular;UINT align=DT_LEFT;
    bool glyph=false,arrow=false,solo=false;
    if(n==New||n==Folder||n==Search||n==Skills||n==Auto||n==Agents||n==MemoryBtn||n==SyncBtn||n==Settings||n==Auth)glyph=true;
    if(n==Settings||n==Auth||n==New||n==Folder||n==Search||n==Auto||n==Agents||n==MemoryBtn||n==SyncBtn||n==Skills)font=regular;
    if(n==Folder&&cwd.empty())color=muted;
    if(n==Agents&&teamMode){color=blue;f=stroke=hover;}
    if(n==Perm||n==Engine||n==Git||n==Model||n==Effort){
        glyph=n!=Model&&n!=Effort;arrow=n!=Git;font=small;color=n==Perm&&writable?red:muted;
        if(hot)color=ink;
    }
    if(n==Project){color=hot?ink:muted;font=heading;arrow=true;align=DT_CENTER;}
    if(n==File){stroke=f=pale;glyph=true;color=blue;font=small;}
    if(n==More){color=hot?ink:muted;font=small;align=DT_CENTER;}
    if(titlebar){color=hot?ink:muted;font=small;align=DT_CENTER;}
    if(n==CloseBtn&&hot){color=RGB(255,255,255);stroke=f=RGB(199,36,52);}
    if(n==ToolsMenu){glyph=true;arrow=true;font=small;stroke=edge;color=muted;}
    if(n==Send){f=stroke=busy?ink:disabled||!GetWindowTextLengthW(editor)?dim:ink;color=compose;}
    switch(n){
        case Filter:case Cmd:case Options:case Chat:case Journal:case Changes:case HideCards:case CloseBtn:case MaxBtn:case MinBtn:
        case Terminal:case Explorer:case Toggle:case Notes:case Attach:case Send:solo=true;if(n!=Send&&!(n==CloseBtn&&hot))color=hot?ink:muted;break;
    }
    if((n==Changes||n==Journal)&&active==n){f=stroke=subtle;color=ink;}
    if(n==SignBanner){
        rounded(dc,r,14,hot?subtle:soft,edge);
        icon(dc,px(14),(h-px(18))/2,px(18),Perm,muted);
        RECT t=r;t.left+=px(42);t.right-=px(168);
        label(dc,t,width<px(600)?L"Подключить ChatGPT":L"Используйте свой аккаунт ChatGPT",medium,ink);
        RECT pill={r.right-px(160),px(9),r.right-px(10),h-px(9)};
        rounded(dc,pill,19,ink,ink);label(dc,pill,L"Войти через браузер",small,white,DT_CENTER);
    }else if(card){
        rounded(dc,r,16,hot?subtle:soft,hot?edge:soft);
        icon(dc,px(15),px(13),px(20),n,n==Sample1?blue:n==Sample2?red:dark?RGB(243,192,103):RGB(170,108,10));
        r.left+=px(15);r.right-=px(11);r.top+=px(39);r.bottom-=px(5);
        auto before=SelectObject(dc,regular);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ink);
        DrawTextW(dc,text.c_str(),-1,&r,DT_NOPREFIX|DT_WORDBREAK|DT_END_ELLIPSIS);SelectObject(dc,before);
    }else{
        if(f!=bg||stroke!=f)rounded(dc,r,n==Send?22:7,f,stroke);
        if(solo){int a=px(n==Send?18:n==HideCards?14:n>=MinBtn&&n<=CloseBtn?15:18);icon(dc,(width-a)/2,(h-a)/2,a,n,color);}
        else {
            if(glyph){int a=px(sidebarButton?17:16);icon(dc,px(sidebarButton?9:6),(h-a)/2,a,n,color);r.left+=px(sidebarButton?34:27);}
            else if(align==DT_LEFT)r.left+=px(7);
            if(arrow){
                int a=px(n==Project?23:15);
                icon(dc,r.right-a-px(4),(h-a)/2,a,-1,color);r.right-=a+px(6);
            }else if(align==DT_LEFT)r.right-=px(5);
            label(dc,r,text,font,color,align);
        }
    }
    if((item.itemState&ODS_FOCUS)&&!(item.itemState&ODS_NOFOCUSRECT)){r=item.rcItem;InflateRect(&r,-3,-3);DrawFocusRect(dc,&r);}
}
void drawList(DRAWITEMSTRUCT& it) {
    HDC dc=it.hDC;auto r=it.rcItem;fill(dc,r,side);
    if(it.itemID>=threadList.size())return;
    if(it.itemState&ODS_SELECTED){InflateRect(&r,0,-px(1));rounded(dc,r,7,hover,hover);}
    r.left+=px(27);r.right-=px(8);
    auto& row=threadList[it.itemID];auto t=clean(wide(str(row,"title","Чат")));
    label(dc,r,t,regular,(it.itemState&ODS_SELECTED)?ink:muted);
    if((it.itemState&ODS_FOCUS)&&!(it.itemState&ODS_NOFOCUSRECT))DrawFocusRect(dc,&r);
}
bool showCards=false,showBanner=false;
int cardY=0,bannerY=0;
wstring caption(){
    if(active==Changes)return L"Изменения";
    if(active==Journal)return L"Журнал";
    for(auto& row:threadList)if(!id.empty()&&str(row,"id")==id)return clean(wide(str(row,"title")));
    return items.empty()?L"Новый чат":clean(wide(str(items[0],"text","Чат")));
}
void paint(HDC real){
    RECT r{};GetClientRect(win,&r);if(!r.right||!r.bottom)return;
    auto dc=CreateCompatibleDC(real);HBITMAP b=CreateCompatibleBitmap(real,r.right,r.bottom);auto old=SelectObject(dc,b);
    fill(dc,r,side);rounded(dc,rect(S,34,W-S+12,H-20),11,white,white);
    if(!IsZoomed(win)){fill(dc,rect(0,0,W,1),edge);fill(dc,rect(0,H-1,W,1),edge);}
    if(sidebar){
        label(dc,rect(17,284,S-85,30),archived?L"Архив":searchQuery.empty()?L"Проекты":L"Результаты",small,muted);
        if(threadList.empty())label(dc,rect(41,357,S-48,24),archived?L"Архив пуст":searchQuery.empty()?L"Пока нет чатов":L"Ничего не найдено",small,dim);
    }
    label(dc,rect(S+19,40,max(50,W-S-286),33),caption(),medium,ink);
    if(emptyView()){
        int c=(S+W)/2;
        if(active==Chat){
            mark(dc,px(c-21),px(heroY-65),px(42),ink);
            label(dc,rect(S+12,heroY-6,W-S-24,38),L"Над чем поработаем?",heading,ink,DT_CENTER);
        }else{
            label(dc,rect(S+10,heroY-22,W-S-20,35),active==Changes?L"Пока нет изменений":L"Журнал пуст",strong,ink,DT_CENTER);
            label(dc,rect(S+12,heroY+13,W-S-24,28),active==Changes?L"Здесь появятся правки файлов и результаты Git.":L"Здесь появятся действия агента.",regular,muted,DT_CENTER);
        }
    }
    if((webSearch&&!offline&&!server)||!emptyView()||busy||(!status.empty()&&status.find(L"·")==wstring::npos)){
        auto message=busy?L"●   "+status:webSearch&&!server&&!offline?L"Веб-поиск включён   ·   "+status:status;
        if(images.empty()&&!showBanner)label(dc,rect(left+8,base-30,right-left-16,24),message,small,busy?blue:muted);
    }
    rounded(dc,rect(left,base,right-left,106),20,compose,GetFocus()==editor?(dark?RGB(69,69,69):RGB(185,185,185)):edge);
    BitBlt(real,0,0,r.right,r.bottom,dc,0,0,SRCCOPY);SelectObject(dc,old);DeleteObject(b);DeleteDC(dc);
}
void position(int n,int x,int y,int w,int h,bool show=true){
    HWND a=ctl(n);if(!a)return;
    if(!show||w<=0||h<=0){ShowWindow(a,SW_HIDE);return;}
    SetWindowPos(a,nullptr,px(x),px(y),px(w),px(h),SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW);
}
int measured(const wstring& text,HFONT font){
    auto dc=GetDC(win);auto before=SelectObject(dc,font);SIZE s{};
    GetTextExtentPoint32W(dc,text.c_str(),(int)text.size(),&s);
    SelectObject(dc,before);ReleaseDC(win,dc);return MulDiv(s.cx,96,dpi);
}
void layout(){
    RECT r{};GetClientRect(win,&r);
    W=MulDiv(r.right,96,dpi);H=MulDiv(r.bottom,96,dpi);if(W<400||H<280)return;
    S=sidebar?(W<920?204:W<1100?244:277):0;
    int mid=(W+S)/2;
    left=max(S+24,mid-374);right=W-(left-S);
    int width=right-left;
    base=H-150;
    showBanner=needsSign()&&active==Chat&&emptyView()&&images.empty()&&H>538;
    bannerY=base-68;
    int bottom=showBanner?bannerY:base-(images.empty()?32:41);
    showCards=suggestions&&active==Chat&&emptyView()&&bottom>=389;
    cardY=bottom-104;
    heroY=(84+(showCards?cardY-30:bottom))/2;
    position(Toggle,6,2,34,30);
    position(FileMenu,43,3,50,28);position(EditMenu,94,3,65,28);position(ViewMenu,160,3,45,28);
    position(WindowMenu,206,3,53,28);position(HelpMenu,260,3,75,28);
    position(MinBtn,W-138,1,46,31);position(MaxBtn,W-92,1,46,31);position(CloseBtn,W-46,1,46,31);
    position(New,8,42,S-16,32,sidebar);position(Search,8,75,S-16,32,sidebar);
    position(Auto,8,108,S-16,32,sidebar);position(Skills,8,141,S-16,32,sidebar);
    position(Agents,8,174,S-16,32,sidebar);position(MemoryBtn,8,207,S-16,32,sidebar);position(SyncBtn,8,240,S-16,32,sidebar);
    position(Filter,S-41,284,30,30,sidebar);position(Folder,8,318,S-16,33,sidebar);
    position(Threads,10,354,S-20,H-442,sidebar&&!threadList.empty());
    position(Auth,8,H-82,S-16,36,sidebar);position(Settings,8,H-43,S-16,35,sidebar);
    position(Chat,W-252,41,31,31);position(Terminal,W-216,41,32,31);
    position(Explorer,W-179,41,33,31);position(Changes,W-141,41,32,31);
    position(Journal,W-104,41,32,31);position(Notes,W-68,41,30,31);position(Options,W-36,41,31,31);
    int projWidth=min(width-12,measured(textOf(ctl(Project)),heading)+37);
    position(Project,mid-projWidth/2+9,heroY+32,projWidth,40,active==Chat&&emptyView());
    position(More,right-155,cardY-32,121,26,showCards);position(HideCards,right-29,cardY-32,29,26,showCards);
    int each=(width-20)/3;
    for(int i=0;i<3;i++)position(Sample1+i,left+(each+10)*i,cardY,i<2?each:width-2*(each+10),87,showCards);
    position(SignBanner,left,bannerY,width,53,showBanner);
    position(Transcript,left+3,88,width-6,max(30,base-126),!emptyView());
    position(File,left,base-38,min(310,width),30,!images.empty());
    position(Prompt,left+16,base+14,width-32,45);
    position(Cmd,left+7,base+63,32,33);
    int modelW=min(176,max(92,measured(textOf(ctl(Model)),small)+34));
    position(Model,left+42,base+63,modelW,33);
    position(Effort,left+44+modelW,base+63,122,33,!offline&&!server);
    position(Attach,right-81,base+63,33,33);position(Send,right-42,base+63,32,32);
    int engineW=min(width-310,measured(textOf(ctl(Engine)),small)+54);
    position(Engine,left+2,H-40,engineW,32);position(Perm,left+engineW+5,H-40,185,32);
    position(Git,right-118,H-40,116,32);
    InvalidateRect(win,nullptr,FALSE);
}
void changeLabel(int n,const wstring& s){HWND w=ctl(n);if(w&&textOf(w)!=s)SetWindowTextW(w,s.c_str());if(w)InvalidateRect(w,nullptr,FALSE);}
void update(){
    bool lock=busy||loading;
    for(int n:{New,Folder,Engine,Auth,Threads,Attach,Model,Perm,File,Sample1,Sample2,Sample3,Auto,Skills,Agents,MemoryBtn,SyncBtn,Search,Filter,Git,SignBanner,Project,Cmd,Effort,Notes})EnableWindow(ctl(n),!lock);
    EnableWindow(ctl(Send),!loading&&!stopping);
    auto ix=find(models.begin(),models.end(),model)-models.begin();
    changeLabel(Model,plan&&profile.empty()?L"Модель":model.empty()?L"По умолчанию":plan&&size_t(ix)<modelNames.size()?clean(wide(modelNames[ix])):wide(model));
    changeLabel(Effort,amounts[effort]);
    changeLabel(Perm,writable?L"Правки и команды":L"Только чтение");
    changeLabel(Engine,plan?L"ChatGPT":offline?L"Локально":server?L"Codex":L"OpenAI API");
    changeLabel(Auth,plan?(profile.empty()?L"Войти в ChatGPT":account):offline?L"Порт "+to_wstring(localPort):server?(account.empty()?L"Войти в ChatGPT":account):(key.empty()?L"Ввести ключ API":L"Ключ на сеанс"));
    changeLabel(Send,busy?L"Остановить":L"Отправить");
    changeLabel(Folder,cwd.empty()?L"Открыть папку":basenameOf(cwd));
    changeLabel(Project,cwd.empty()?L"Выберите проект":basenameOf(cwd));
    changeLabel(Git,L"Git");
    changeLabel(SyncBtn,autoExchange?L"Автообмен  ·  вкл.":L"Синхронизация");
    changeLabel(Agents,teamMode==1?L"Агенты  ·  2":teamMode==2?L"Агенты  ·  3":teamMode==3?L"Агенты  ·  3 + итог":L"Агенты");
    changeLabel(MemoryBtn,muteMemory?L"Память  ·  пауза":L"Память");
    for(int i=0;i<3;++i)changeLabel(Sample1+i,samples[page][i]);
    if(!images.empty())changeLabel(File,images.size()==1?basenameOf(wide(images[0])):to_wstring(images.size())+L" влож. · убрать все");
    for(int n:{Chat,Changes,Journal})InvalidateRect(ctl(n),nullptr,FALSE);
    layout();
}
}
