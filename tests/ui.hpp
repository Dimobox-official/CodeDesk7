#pragma once
namespace ui {
bool capture(const wstring& tag){
    RECT r{};GetClientRect(win,&r);HDC dc=GetDC(win);HDC mem=CreateCompatibleDC(dc);
    HBITMAP image=CreateCompatibleBitmap(dc,r.right,r.bottom);auto old=SelectObject(mem,image);
    paint(mem);
    for(HWND c=GetWindow(win,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT)){
        if(!(GetWindowLongW(c,GWL_STYLE)&WS_VISIBLE))continue;
        RECT b{};GetWindowRect(c,&b);MapWindowPoints(HWND_DESKTOP,win,(POINT*)&b,2);int save=SaveDC(mem);
        IntersectClipRect(mem,b.left,b.top,b.right,b.bottom);SetViewportOrgEx(mem,b.left,b.top,nullptr);
        SendMessageW(c,WM_PRINT,(WPARAM)mem,PRF_CLIENT|PRF_NONCLIENT|PRF_ERASEBKGND|PRF_CHILDREN);
        RestoreDC(mem,save);
    }
    SelectObject(mem,old);
    bool ok=false;
    {
        Gdiplus::Bitmap bmp(image,nullptr);
        CLSID png{};CLSIDFromString(L"{557cf406-1a04-11d3-9a73-0000f81ef32e}",&png);
        ok=bmp.Save((exeDir()+L"\\"+tag+L".png").c_str(),&png,nullptr)==Gdiplus::Ok;
    }
    DeleteObject(image);DeleteDC(mem);ReleaseDC(win,dc);return ok;
}
int runTests(){
    int code=0;
    if(!capture(L"start")||!ctl(Agents)||!ctl(MemoryBtn)||!ctl(SyncBtn))code=20;
    theme();if(dark||!capture(L"light"))code=36;theme();
    action(Toggle);if(S!=0)code=37;action(Toggle);
    SetWindowTextW(editor,L"/diff");submit();if(active!=Changes)code=38;action(Chat);
    try {
        signIn::Lock lock;
        auto db=signIn::load();
        auto host=str(db,"host");
        if(host.size()!=45)code=31;
        auto profileId=storage::uid();
        json p={{"client","simulated"},{"email","sample@example.invalid"}};
        signIn::tokens(p,{{"access_token","demo"},{"refresh_token","test"},{"scope","chatgpt.tokens.use.direct resource.invoke"},{"token_type","Bearer"},{"expires_in",3600}},false);
        db["profiles"][profileId]=p;
        signIn::save(db);
        if(signIn::load()!=db)code=32;
        if(signIn::scoped("chatgpt.tokens.use.directly"))code=33;
        authBusy=busy=true;
        incoming({{"type","authorized"},{"id",profileId},{"label","sample@example.invalid"},{"items",{"test-model"}},{"labels",{"Test model"}}});
        if(profile!=profileId||model!="test-model")code=34;
        clearProfile();DeleteFileW(signIn::path().c_str());
    }catch(...){code=35;}
    DeleteFileW((signIn::dir()+L"\\session.lock").c_str());RemoveDirectoryW(signIn::dir().c_str());
    plan=false;
    action(Sample2);if(textOf(editor).empty())code=21;
    newChat();cwd=exeDir();
    items=json::array({{{"role","user"},{"text","Привет, как устроен проект?"}},{{"role","assistant"},{"text","Код интерфейса лежит в папке **src**. Для сборки запустите скрипт из PowerShell.\n\n~~~powershell\n.\\src\\build.ps1 -Arch x64\n~~~\nВ папке **tests** есть отдельные проверки для обеих архитектур."}}});
    id=storage::uid();
    if(!storage::save(id,u8(cwd),items)||storage::read(id)["items"]!=items) code=22;
    string first=id;newChat();refreshList();
    if(threadList.size()!=1)code=23;
    chooseThread(first);if(items.size()!=2||textOf(feed).find(L"Привет")==wstring::npos)code=24;
    localMeta("title","Мой чат");if(caption()!=L"Мой чат")code=39;
    searchQuery=L"PowerShell";refreshList();if(threadList.size()!=1)code=42;
    searchQuery=L"Другое";refreshList();if(!threadList.empty())code=40;searchQuery.clear();
    localMeta("archived",true);if(!threadList.empty()||storage::list(u8(cwd),true).size()!=1)code=41;
    archived=true;chooseThread(first);localMeta("archived",false);archived=false;chooseThread(first);
    if(!capture(L"chat"))code=25;
    busy=true;items.push_back({{"role","user"},{"text","Проверь код"}});
    incoming({{"type","status"},{"text","Проверка"}});
    incoming({{"type","delta"},{"text","Потоковый "}});
    incoming({{"type","delta"},{"text","ответ"}});
    incoming({{"type","diff"},{"text","@@ -1 +1 @@\n-old\n+new\n"}});
    incoming({{"type","done"}});
    if(busy||items.size()!=4||str(items.back(),"text")!="Потоковый ответ")code=26;
    action(Changes);if(textOf(feed).find(L"+new")==wstring::npos)code=27;
    action(Journal);if(textOf(feed).find(L"Проверка")==wstring::npos)code=28;
    newChat();SetWindowPos(win,nullptr,0,0,px(775),px(546),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    if(!capture(L"compact"))code=29;
    DeleteFileW(storage::file(first).c_str());
    wchar_t port[12]{};
    if(GetEnvironmentVariableW(L"CD7_TEST_PORT",port,12)&&code==0){
        newChat();offline=true;localPort=_wtoi(port);model="test-model";cwd.clear();
        SetWindowTextW(editor,L"Тест интерфейса");submit();
        auto until=GetTickCount64()+10000;
        while(busy&&GetTickCount64()<until){
            MSG msg{};
            while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
                TranslateMessage(&msg);DispatchMessageW(&msg);
            }
            Sleep(12);
        }
        if(busy||items.size()!=2||str(items.back(),"text")!="Тест пройден")code=30;
        DeleteFileW(storage::file(id).c_str());
        auto pump=[](){
            auto end=GetTickCount64()+12000;
            while(busy&&GetTickCount64()<end){
                MSG x{};while(PeekMessageW(&x,nullptr,0,0,PM_REMOVE)){TranslateMessage(&x);DispatchMessageW(&x);}Sleep(4);
            }return !busy;
        };
        if(code)return code;
        newChat();cwd=exeDir();id=storage::uid();items=json::array({{{"role","user"},{"text","Группа агентов"}}});
        auto encoded=crew::prepared(items,"memory-fixture");if(encoded==items||str(items[0],"text")!="Группа агентов")return 43;
        busy=true;cancelled=false;
        worker=thread([m=model,p=localPort,h=items,d=u8(cwd)]{crew::run(3,"",d,m,h,true,{},cancelled,true,p,false,"",false,"memory-fixture");});
        if(!pump()||items.size()!=2||str(items[1],"text").find("Итог готов")==string::npos||items.dump().find("memory-fixture")!=string::npos)return 44;
        auto prior=items;auto original=id;
        SetWindowTextW(editor,L"Черновик");
        auto target=scheduleTarget();target.erase("label");
        json job={{"target",target},{"cwd",u8(cwd)},{"title","Проверка таймера"},{"text","Задача по расписанию"}};
        json row=job;row["enabled"]=true;row["period"]=int(automations::detail::Interval);row["minute"]=20;row["day"]=0;
        row["next"]=automations::detail::now()+1200;job["schedule"]=row;
        startJob(job);if(busy)return 48;
        automations::detail::store(json::array({row}));
        job["target"]["port"]=0;startJob(job);if(busy)return 45;
        job["target"]=target;due.push_back(job);scheduled();
        DeleteFileW(automations::detail::file().c_str());
        if(!pump()||timedTask||id!=original||prior!=items||textOf(editor)!=L"Черновик"||threadList.size()!=2)return 46;
        for(auto& row:threadList){auto disk=storage::read(str(row,"id"));
            if(str(row,"id")!=original&&str(disk["items"][1],"text")!="Ответ на задачу")return 47;
            DeleteFileW(storage::file(str(row,"id")).c_str());}
    }
    RemoveDirectoryW(storage::scratch.c_str());
    return code;
}
}
