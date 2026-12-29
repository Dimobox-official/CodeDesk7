#define TEST_UI
#include "../src/common.hpp"
#include "../src/storage.hpp"
#include "../src/automation.hpp"
#include <iostream>
json events=json::array();
void emitEvent(json event){events.push_back(event);}
void expect(bool ok,const char* note) {
    std::cout<<(ok?"ok ":"FAIL ")<<note<<std::endl;
    if(!ok)std::exit(1);
}
int main() {
    using namespace automations::detail;
    storage::scratch=exeDir()+L"\\automation-"+wide(storage::uid());
    expect(!storage::scratch.empty() && load().empty(),"isolated clean store");
    Seconds base=now();
    expect(minutes(L"2:05",Daily)==125 && minutes(L"23:59",Daily)==1439 && minutes(L"24:00",Daily)==-1,"time parser");
    expect(minutes(L"1",Interval)==1 && minutes(L"10081",Interval)==-1 && minutes(L"0",Interval)==-1,"interval parser");
    auto daily=upcoming(Daily,17*60+38,0,base);
    auto d=localTime(daily);
    expect(daily>base && d.wHour==17 && d.wMinute==38 && daily-base<=25*3600,"daily calendar");
    auto weekly=upcoming(Weekly,9*60,4,base);
    auto w=localTime(weekly);
    expect(weekly>base && w.wDayOfWeek==5 && w.wHour==9 && weekly-base<=7*86400+3600,"weekly calendar");
    expect(upcoming(Interval,5,0,base+960,base)==base+1200,"skip missed cycles");
    json row={{"title","test-schedule-12345"},{"text","hello"},{"period",Interval},{"minute",5},{"day",0},
              {"enabled",true},{"next",base+60},{"cwd","C:\\mock"}};
    store(json::array({row}));
    expect(load().at(0)==row,"DPAPI roundtrip");
    {
        LockedFile source(file());
        std::string raw(100000,' ');DWORD n{};
        expect(ReadFile(source.h,raw.data(),DWORD(raw.size()),&n,nullptr) && n>0 &&
               raw.find("test-schedule-12345")==std::string::npos,"no plaintext data");
    }
    process(base,base);
    expect(events.empty(),"no early prompt");
    process(base+60,base);
    process(base+60,base);
    expect(events.size()==1 && events[0]["type"]=="scheduled" && events[0]["text"]=="hello" &&
        events[0]["cwd"]=="C:\\mock" && load()[0]["next"]==base+360,"single dispatch and advance");
    process(base+600,base+500);
    expect(events.size()==1 && load()[0]["next"]==base+660,"skip closed-app interval");
    {
        LockedFile exclusive(file()+L".lock",true);
        bool blocked=false;
        try{process(base+660,base);}catch(...){blocked=true;}
        expect(blocked && events.size()==1,"concurrent window lock");
    }
    for (bool dark:{true,false}) {
        Panel p;p.dark=dark;p.records=load();p.project=L"C:\\Mock";
        alignas(DWORD) WORD buffer[32]{};
        auto layout=reinterpret_cast<DLGTEMPLATE*>(buffer);
        layout->style=WS_CAPTION|WS_SYSMENU|WS_POPUP|DS_MODALFRAME;
        layout->cx=400;layout->cy=260;
        HWND wnd=CreateDialogIndirectParamW(GetModuleHandleW(nullptr),layout,nullptr,procedure,(LPARAM)&p);
        expect(wnd && IsWindow(wnd) && !IsWindowVisible(wnd) && p.index==0 && p.get(Name)==L"test-schedule-12345","hidden manager load");
        p.action(Toggle,0);
        expect(!load()[0]["enabled"].get<bool>() && load()[0]["next"]==0,"pause");
        p.action(Toggle,0);
        expect(load()[0]["enabled"].get<bool>() && load()[0]["next"]>base,"resume");
        p.action(Add,0);
        p.set(Name,L"Проверить сборку");
        p.set(Prompt,L"Собери отчёт.");
        p.save();
        expect(p.index==1 && load().size()==2,"save new");
        p.set(Prompt,L"Изменённый текст");
        p.save();
        expect(str(load()[1],"text")=="Изменённый текст","edit task");
#ifdef TEST_AUTOMATION_PAINT
        RECT screen{};GetWindowRect(GetDesktopWindow(),&screen);
        SetWindowPos(wnd,nullptr,GetSystemMetrics(SM_XVIRTUALSCREEN)-3000,screen.top-3000,0,0,
                     SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOSIZE|SWP_SHOWWINDOW);
        UpdateWindow(wnd);
        RECT area{};GetWindowRect(wnd,&area);area.right-=area.left;area.bottom-=area.top;
        HDC desktop=GetDC(nullptr),dc=CreateCompatibleDC(desktop);
        BITMAPINFO info{};auto& hdr=info.bmiHeader;hdr.biSize=sizeof(hdr);
        hdr.biWidth=area.right;hdr.biHeight=-area.bottom;hdr.biPlanes=1;hdr.biBitCount=32;
        BYTE* pixels=nullptr;
        auto image=CreateDIBSection(desktop,&info,DIB_RGB_COLORS,(void**)&pixels,nullptr,0);
        auto previous=SelectObject(dc,image);
        SendMessageW(wnd,WM_PRINT,(WPARAM)dc,PRF_NONCLIENT|PRF_CLIENT|PRF_ERASEBKGND|PRF_CHILDREN);
        for(int i:{Name,Clock}) {
            HWND field=p.control(i);
            expect(readText(field).size()>0 && (GetWindowLongW(field,GWL_STYLE)&WS_VISIBLE),"visible populated edit");
            RECT r{};GetWindowRect(field,&r);int save=SaveDC(dc);
            SetViewportOrgEx(dc,r.left-area.left,r.top-area.top,nullptr);
            SendMessageW(field,WM_PRINT,(WPARAM)dc,PRF_CLIENT|PRF_ERASEBKGND|PRF_NONCLIENT);
            RestoreDC(dc,save);
        }
        GdiFlush();
        BITMAPFILEHEADER head{};head.bfType=0x4D42;head.bfOffBits=sizeof(head)+sizeof(hdr);
        DWORD amount=4*area.right*area.bottom;head.bfSize=head.bfOffBits+amount;
        auto blob=std::string((char*)&head,sizeof(head))+std::string((char*)&hdr,sizeof(hdr))+std::string((char*)pixels,amount);
        storage::writeText(exeDir()+(dark?L"\\automation-dark.bmp":L"\\automation-light.bmp"),blob);
        SelectObject(dc,previous);DeleteObject(image);DeleteDC(dc);ReleaseDC(nullptr,desktop);
        ShowWindow(wnd,SW_HIDE);
#endif
        post(p.records.at(1));
        expect(events.back()["text"]=="Изменённый текст","draft event");
        p.persist(json::array({p.records.at(0)}),0);
        expect(load().size()==1,"delete data");
        DestroyWindow(wnd);
    }
    expect(storage::writeText(file(),"not protected"),"corrupt isolated fixture");
    bool invalid=false;
    try {load();} catch(...) {invalid=true;}
    expect(invalid,"corrupt file rejected");
    std::cout<<sizeof(void*)*8<<"-bit checks passed."<<std::endl;
}
