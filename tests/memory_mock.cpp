#define TEST_UI
#include "../src/common.hpp"
#include "../src/storage.hpp"
#include "../src/memory.hpp"
#include <iostream>
static int countTests=0;
static void checkCase(bool ok,const char* note) {
    if(!ok){std::cerr<<"FAIL "<<note<<"\n";std::exit(1);}
    std::cout<<"ok "<<note<<std::endl;
    ++countTests;
}
int main() {
    using namespace deskMemory;
    using namespace deskMemory::detail;
    const wstring project=L"C:\\Test\\Проект",other=L"C:\\Other";
    storage::scratch=exeDir()+L"\\memory-test-"+wide(storage::uid());
    const auto home=storage::scratch,file=location();
    checkCase(!home.empty() && context(project).empty() && GetFileAttributesW(file.c_str())==INVALID_FILE_ATTRIBUTES,"absent store");
    checkCase(!allowed(L"authorization: bearer dummy") && !allowed(L"sk-proj-0000000000") &&
        !allowed(L"refresh_token=example") && !allowed(wstring(2001,L'A')) && !allowed(L"\n") &&
        !allowed(L"\u202ehidden") && allowed(L"Писать код на C++17"),"manual content validation");
    auto blank=emptyDoc(),notes=blank;
    notes["rows"].push_back({{"text","manual-note-123"},{"active",true},{"all",false},{"cwd",u8(project)}});
    notes["rows"].push_back({{"text","general-note-456"},{"active",true},{"all",true},{"cwd",""}});
    notes["rows"].push_back({{"text","no-project"},{"active",true},{"all",false},{"cwd",""}});
    notes["rows"].push_back({{"text","private-disabled"},{"active",false},{"all",false},{"cwd",u8(project)}});
    write(file,blank,notes);
    checkCase(read(file)==notes,"DPAPI roundtrip");
    {
        File f(file);
        std::string raw(100000,' ');DWORD n{};
        checkCase(ReadFile(f.handle,raw.data(),DWORD(raw.size()),&n,nullptr)&&n && raw.find("manual-note-123")==string::npos,"no plaintext");
    }
    auto textA=context(project),textB=context(other),textC=context(L"");
    checkCase(textA.find("manual-note-123")!=string::npos && textA.find("general-note-456")!=string::npos &&
        textA.find("private-disabled")==string::npos && textA.find("no-project")==string::npos,"project context");
    checkCase(context(L"c:/test/ПРОЕКТ/")==textA && textA.find(u8(project))==string::npos,"canonical paths excluded from prompt");
    checkCase(textB.find("manual-note-123")==string::npos && textB.find("general-note-456")!=string::npos &&
        textB.find("no-project")==string::npos && textC.find("no-project")!=string::npos,"scope isolation");
    storage::scratch=home+L"\\other-profile";
    checkCase(context(project).empty() && storage::makeDir(storage::scratch),"profile separation");
    checkCase(CopyFileW(file.c_str(),location().c_str(),TRUE) && context(project).empty(),"profile binding");
    storage::scratch=home;
    bool conflict=false;
    try {write(file,blank,blank);}catch(...){conflict=true;}
    checkCase(conflict && read(file)==notes,"reject stale update");
    auto huge=notes;
    for(int i=0;i<5;++i)huge["rows"].push_back({{"text",string(2000,'A')},{"active",true},{"all",true},{"cwd",""}});
    bool budget=false;
    try {build(huge,project,true);}catch(const std::length_error&){budget=true;}
    checkCase(budget,"bounded context");
    for(bool dark:{true,false}) {
        Editor p;p.path=file;p.doc=read(file);p.dark=dark;p.project=project;p.initial=L"Из чата";
        alignas(DWORD) WORD buffer[32]{};
        auto layout=reinterpret_cast<DLGTEMPLATE*>(buffer);
        layout->style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME;
        layout->cx=400;layout->cy=260;
        HWND wnd=CreateDialogIndirectParamW(GetModuleHandleW(nullptr),layout,nullptr,procedure,(LPARAM)&p);
        checkCase(wnd && IsWindow(wnd) && !IsWindowVisible(wnd) && p.dirty && p.index==-1 &&
            text(p.ctl(Edit))==L"Из чата" && read(file)==notes && p.visible.size()==3,"manual selection unsaved");
        p.action(Save,0);
        checkCase(!p.dirty && p.index==4 && context(project).find("Из чата")!=string::npos &&
            normalize(text(p.ctl(Output)))==context(project),"save and exact preview");
        p.action(Master,0);
        checkCase(context(project).empty() && context(other).empty() && read(file)["rows"].size()==5,"disable all");
        p.action(Master,0);
        p.set(Edit,L"Изменили заметку");
        p.action(All,0);p.action(Save,0);
        checkCase(context(other).find("Изменили заметку")!=string::npos && context(project).find("Из чата")==string::npos,"edit and scope switch");
        p.action(Active,0);p.action(Save,0);
        checkCase(context(other).find("Изменили заметку")==string::npos,"pause one");
        p.remove();
        checkCase(read(file)==notes && p.index==-1,"delete");
        DestroyWindow(wnd);
    }
    json chat=json::array({{{"role","user"},{"text","Привет"}},{{"role","assistant"},{"text","Многострочный\nУникальный ответ"}}});
    auto active=storage::uid(),archive=storage::uid(),elsewhere=storage::uid();
    checkCase(storage::save(active,u8(project),chat,"Заголовок",false) &&
        storage::save(archive,u8(project),chat,"Архив",true) && storage::save(elsewhere,u8(other),chat,"Другой проект",false),"mock chats");
    auto hits=searchChats(project,L"уникАЛЬНЫЙ");
    checkCase(hits.size()==1 && hits[0]["id"]==active && str(hits[0],"snippet").find("ответ")!=string::npos,"case-insensitive body search");
    checkCase(searchChats(project,L"ЗАГОЛОВОК").size()==1 && searchChats(project,L"ответ",true)[0]["id"]==archive &&
        searchChats(other,L"ответ")[0]["id"]==elsewhere && searchChats(project,L"Привет").size()==1,"archive and project search");
    checkCase(read(file)==notes,"history search never writes memories");
    checkCase(storage::writeText(file,"broken") && context(project).empty(),"invalid store returns no context");
    std::cout<<sizeof(void*)*8<<"-bit checks passed: "<<countTests<<std::endl;
}
