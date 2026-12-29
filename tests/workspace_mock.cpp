#include "../src/common.hpp"
#include "../src/tools.hpp"
#include "../src/dialogs.hpp"
#include "../src/workspace.hpp"
#include <cassert>
#include <iostream>

int main(){
    using namespace workspace::detail;
    wchar_t cwd[1024]{};
    GetCurrentDirectoryW(1024,cwd);
    std::wstring project=std::wstring(cwd)+L"\\workspace-"+fs::stamp();
    assert(CreateDirectoryW(project.c_str(),nullptr));
    auto path=project+L"\\test.txt";
    fs::newFile(path,"\xEF\xBB\xBFстрока\n");
    auto doc=load(path);
    assert(doc.line==Document::LF && doc.bom && !doc.locked && doc.body==L"строка\r\n");
    save(doc,L"строка\r\n✨\r\n");
    assert(load(path).raw=="\xEF\xBB\xBFстрока\n✨\n");
    auto old=doc;
    save(doc,L"новое\r\n");
    bool locked=false;
    try{save(old,L"old");}catch(const Error&){locked=true;}
    assert(locked && load(path).body==L"новое\r\n");
    auto mixed=project+L"\\more.txt";fs::newFile(mixed,"a\r\nb\nc");
    assert(load(mixed).locked);
    std::atomic_bool stop{false};
    auto reply=command(project,L"echo workspace_test",stop);
    assert(reply.find(L"workspace_test")!=std::wstring::npos);
    INITCOMMONCONTROLSEX c{sizeof(c),ICC_TREEVIEW_CLASSES};InitCommonControlsEx(&c);
    auto h=GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);wc.hInstance=h;
    wc.lpfnWndProc=procedure;wc.lpszClassName=L"workbench-test";
    assert(RegisterClassExW(&wc));
    for(bool dark:{true,false}){
        Panel p;p.root=project;p.dark=dark;
        auto w=CreateWindowExW(0,wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
                               0,0,850,590,nullptr,nullptr,h,&p);
        assert(w);
        assert(TreeView_GetCount(p.tree)==2);
        p.loadFile(path);
        assert(!p.dirty());
        SendMessageW(p.editor,EM_SETSEL,0,-1);
        SendMessageW(p.editor,EM_REPLACESEL,TRUE,(LPARAM)L"изменено\r\n");
        assert(p.dirty() && IsWindowEnabled(p.get(Save)));
        assert(p.commit());
        assert(load(path).body==L"изменено\r\n");
        p.mode(true);
        assert(ui::textOf(p.console).find(L"cmd.exe")!=wstring::npos);
        SendMessageW(p.console,EM_SETSEL,0,4);
        SetWindowTextW(p.prompt,L"echo cmd test");p.run();
        for(int i=0;p.busy && i<300;++i){Sleep(20);p.poll();}
        assert(!p.busy && ui::textOf(p.console).find(L"cmd test")!=wstring::npos);
        assert(ui::textOf(p.console).rfind(L"cmd.exe",0)==0);
        assert(p.canClose());DestroyWindow(w);
    }
    DeleteFileW(path.c_str());DeleteFileW(mixed.c_str());RemoveDirectoryW(project.c_str());
    std::cout << "Workspace x" << sizeof(void*)*8 << " PASS\n";
}
