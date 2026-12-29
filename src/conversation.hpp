#pragma once
namespace ui {
wstring normalStatus(){
    if(plan)return profile.empty()?L"ChatGPT · войдите через браузер":L"Используется тариф ChatGPT";
    if(offline)return L"Локальная модель · 127.0.0.1:"+to_wstring(localPort);
    if(server)return ready?L"Codex App Server · локальный процесс":L"Codex App Server · нет подключения";
    return key.empty()?L"OpenAI API · нужен ключ":L"OpenAI API · ключ до выхода";
}
void hint(wstring s){
    status=clean(s);auto r=rect(left,base-31,right-left,30);InvalidateRect(win,&r,FALSE);
}
void append(const wstring& s,C color=ink,bool bold=false,bool fixed=false,int size=15,bool shade=false){
    if(s.empty())return;
    CHARRANGE end{-1,-1};
    SendMessageW(feed,EM_EXSETSEL,0,(LPARAM)&end);
    CHARFORMAT2W fmt{};fmt.cbSize=sizeof(fmt);fmt.dwMask=CFM_COLOR|CFM_FACE|CFM_BOLD|CFM_SIZE|CFM_BACKCOLOR;fmt.crBackColor=shade?subtle:white;
    fmt.crTextColor=color;fmt.dwEffects=bold?CFE_BOLD:0;fmt.yHeight=size*15;
    lstrcpynW(fmt.szFaceName,fixed?L"Consolas":L"Segoe UI",LF_FACESIZE);
    SendMessageW(feed,EM_SETCHARFORMAT,SCF_SELECTION,(LPARAM)&fmt);
    SendMessageW(feed,EM_REPLACESEL,0,(LPARAM)s.c_str());
}
void paragraph(bool user){
    CHARRANGE end{-1,-1};SendMessageW(feed,EM_EXSETSEL,0,(LPARAM)&end);
    PARAFORMAT2 p{};p.cbSize=sizeof(p);p.dwMask=PFM_ALIGNMENT|PFM_STARTINDENT|PFM_RIGHTINDENT|PFM_SPACEAFTER;
    p.wAlignment=user?PFA_RIGHT:PFA_LEFT;p.dxStartIndent=user?(right-left)*3:0;p.dxRightIndent=user?90:0;p.dySpaceAfter=42;
    SendMessageW(feed,EM_SETPARAFORMAT,0,(LPARAM)&p);
}
void markdown(const string& line){
    if(line.size()>4096){append(wide(line)+L"\r");return;}
    size_t i=0;
    while(i<line.size()){
        size_t a=line.find("**",i),b=line.find(char(96),i),p=min(a,b);
        if(p==string::npos)break;
        size_t len=p==a?2:1,stop=line.find(line.substr(p,len),p+len);if(stop==string::npos)break;
        append(wide(line.substr(i,p-i)));
        append(wide(line.substr(p+len,stop-p-len)),ink,p==a,p==b,p==a?15:14,p==b);i=stop+len;
    }
    append(wide(line.substr(i))+L"\r");
}
void writeLines(const string& s,bool code=false,bool isPatch=false) {
    istringstream in(s);string line;bool fence=false;
    for(int count=0;getline(in,line);++count){
        if(!line.empty()&&line.back()=='\r')line.pop_back();
        C color=ink;bool bold=false;
        if(!code&&(line.rfind("~~~",0)==0||line.rfind(string(3,char(96)),0)==0)){
            fence=!fence;
            if(fence)append(wide(line.substr(3).empty()?"Код":line.substr(3))+L"\r",muted,true,false,13);
            else append(L"\r");continue;
        }
        if(!code&&!fence&&line.rfind("#",0)==0){auto i=line.find_first_not_of(char(35));
            if(i<=6&&line[i]==32){bold=true;line.erase(0,i+1);}}
        if(isPatch&&!line.empty()){
            if(line[0]=='+')color=green;else if(line[0]=='-')color=red;else if(line[0]=='@')color=blue;
        }
        if(count>3000){append(wide(line+"\n"+string(istreambuf_iterator<char>(in),{})),color,false,code,14);break;}
        if(!code&&!fence&&!bold){markdown(line);continue;}
        append(wide(line)+L"\r",color,bold,code||fence,code||fence?14:bold?17:15,fence);
    }
}
void title(const string& role){
    bool user=role=="user";paragraph(user);
    append(user?L"Вы\r":server?L"Codex\r":L"Ассистент\r",user?muted:blue,true,false,13);
}
void refreshFeed(){
    SendMessageW(feed,WM_SETREDRAW,FALSE,0);
    SetWindowTextW(feed,L"");paragraph(false);
    if(active==Chat){
        for(const auto& item:items){
            title(str(item,"role"));
            if(str(item,"role")=="user")append(L"  "+wide(str(item,"text"))+L"  \r",ink,false,false,15,true);
            else writeLines(str(item,"text"));
            append(L"\r");
        }
        if(!delta.empty()){title("assistant");append(wide(delta));}
    }else if(active==Journal)writeLines(logbook,true);
    else writeLines(diff,true,true);
    SendMessageW(feed,WM_SETREDRAW,TRUE,0);
    SendMessageW(feed,WM_VSCROLL,active==Changes?SB_TOP:SB_BOTTOM,0);
    layout();InvalidateRect(feed,nullptr,TRUE);
}
void rows(json rows){
    if(server&&!searchQuery.empty()){
        json filtered=json::array();
        for(auto& row:rows)if(StrStrIW(wide(str(row,"title")).c_str(),searchQuery.c_str()))filtered.push_back(row);
        rows=std::move(filtered);
    }
    threadList=std::move(rows);
    SendMessageW(list,WM_SETREDRAW,0,0);
    SendMessageW(list,LB_RESETCONTENT,0,0);
    for(const auto& row:threadList){
        auto name=clean(wide(str(row,"title","Чат"))).substr(0,240);
        auto ix=SendMessageW(list,LB_ADDSTRING,0,(LPARAM)name.c_str());
        if(str(row,"id")==id)SendMessageW(list,LB_SETCURSEL,ix,0);
    }
    SendMessageW(list,WM_SETREDRAW,TRUE,0);
    layout();InvalidateRect(list,nullptr,TRUE);
}
void refreshList(){
    if(plan&&profile.empty())rows(json::array());
    else if(!server)rows(searchQuery.empty()?storage::list(u8(cwd),archived):deskMemory::searchChats(cwd,searchQuery,archived));
    else if(ready&&!cwd.empty())srv::listThreads(u8(cwd));
    else rows(json::array());
}
void checkBinding();
void newChat(){
    checkBinding();
    muteMemory=false;teamMode=0;
    id.clear();delta.clear();items=json::array();logbook.clear();diff.clear();images.clear();
    active=Chat;answering=false;SendMessageW(list,LB_SETCURSEL,-1,0);SetWindowTextW(editor,L"");
    hint(normalStatus());refreshFeed();update();SetFocus(editor);
}
void addLog(const string& s){
    if(s.empty())return;
    SYSTEMTIME now{};GetLocalTime(&now);
    wchar_t t[20]={};swprintf(t,20,L"%02d:%02d:%02d  ",now.wHour,now.wMinute,now.wSecond);
    logbook+=u8(t)+s+"\n";
    if(logbook.size()>2*1024*1024)logbook.erase(0,logbook.size()-1024*1024);
    if(active==Journal){layout();append(wide(u8(t)+s)+L"\r",ink,false,true,14);SendMessageW(feed,WM_VSCROLL,SB_BOTTOM,0);}
}
void chooseThread(const string& next){
    if(busy||loading||next.empty()||next==id)return;
    if(server){
        loading=true;hint(L"Загрузка истории…");update();srv::resume(next,u8(cwd),writable);
    }else{
        auto doc=storage::read(next);
        if(doc.is_null()||str(doc,"cwd")!=u8(cwd)){info(L"Не удалось прочитать локальный чат.",MB_ICONWARNING);return;}
        newChat();items=std::move(doc["items"]);id=next;refreshFeed();refreshList();
    }
}
void openProject(wstring path){
    if(busy||loading||path.empty()||path==cwd)return;
    if(path.size()<=3){info(L"Выберите подпапку проекта, а не весь диск.");return;}
    if(path.rfind(L"\\\\",0)==0||(!path.empty()&&GetDriveTypeW((path.substr(0,3)).c_str())!=DRIVE_FIXED)||!PathIsDirectoryW(path.c_str())){
        info(L"Выберите существующую папку на локальном жёстком диске.",MB_ICONWARNING);return;
    }
    cwd=path;writable=false;archived=false;searchQuery.clear();newChat();rows(json::array());refreshList();
}
void clearKey(){if(!key.empty())SecureZeroMemory(key.data(),key.size());key.clear();}
void clearProfile(){
    webSearch=false;effort=0;searchQuery.clear();archived=false;profile.clear();storage::accountId.clear();modelNames.clear();account.clear();
}
void signInMenu();
void switchPlan(bool login){
    if(!plan){
        srv::stop();clearKey();clearProfile();
        server=ready=offline=writable=storage::localMode=false;plan=true;model.clear();models.clear();
        newChat();refreshList();
    }
    if(login)signInMenu();
}
void loginTask(const string& target,bool force,bool logout=false){
    if(busy||loading)return;
    if(worker.joinable())worker.join();
    authBusy=busy=true;cancelled=stopping=false;update();
    hint(logout?L"Завершение сеанса…":L"Подключение ChatGPT…");
    try {
        worker=thread([target,force,logout]{
            signIn::guarded([&]{
                if(logout)signIn::signOut(target,cancelled);else signIn::authorize(target,force,cancelled);
            });
        });
    }catch(...){authBusy=busy=false;update();info(L"Не удалось начать вход.",MB_ICONWARNING);}
}
bool editKey(){
    Query q{L"Подключение к OpenAI API",
      L"Введите ключ API. Он останется в памяти до выхода. Запросы с текстом чата и выбранными изображениями отправляются в OpenAI. Оплата API отдельная от ChatGPT.",L"",L"Применить",L"Отмена",true};
    if(!query(q))return false;
    auto s=u8(q.value);if(!q.value.empty())SecureZeroMemory(q.value.data(),q.value.size()*sizeof(wchar_t));
    if(s.size()<5 || any_of(s.begin(),s.end(),[](unsigned char ch){return ch<=32||ch>=127;})){info(L"Проверьте ключ. Пробелы и переносы строк не допускаются.",MB_ICONWARNING);return false;}
    clearKey();key=std::move(s);hint(normalStatus());update();return true;
}
void stopped(const string& error){
    if(worker.joinable())worker.join();
    bool wasBusy=busy;
    busy=loading=stopping=answering=false;
    if(!delta.empty())items.push_back({{"role","assistant"},{"text",delta}});
    else if(wasBusy&&(!error.empty()||cancelled)&&!items.empty()&&str(items.back(),"role")=="user"){
        if(!GetWindowTextLengthW(editor))SetWindowTextW(editor,crlf(wide(str(items.back(),"text"))).c_str());
        items.erase(items.end()-1);
    }
    delta.clear();hint(normalStatus());
    if(wasBusy){
        if(!server&&!items.empty()&&!storage::save(id,u8(cwd),items)){
            addLog("Не удалось сохранить историю на диске.");hint(L"Чат открыт только в памяти");
        }
        refreshList();
    }
    if(!error.empty()){addLog(error);hint(L"Ошибка · откройте журнал");}
    if(cancelled&&error.empty()){hint(L"Остановлено");addLog("Выполнение остановлено.");}
    refreshFeed();update();
    if(!error.empty())info(wide(error),MB_ICONWARNING);
}
void incoming(const json& ev){
    string type=str(ev,"type"),s=str(ev,"text");
    if(authBusy && (type=="authorized"||type=="signedOut"||type=="signinCancel"||type=="error")){
        if(worker.joinable())worker.join();
        authBusy=busy=stopping=false;
        if(type=="authorized"&&!cancelled){
            auto draft=textOf(editor);auto attached=images;
            bool carry=profile.empty();
            if(!carry){webSearch=false;effort=0;searchQuery.clear();archived=false;}
            profile=storage::accountId=str(ev,"id");account=clean(wide(str(ev,"label")));
            models=ev.at("items").get<vector<string>>();modelNames=ev.at("labels").get<vector<string>>();
            model=models.at(0);writable=false;
            newChat();refreshList();
            if(carry){SetWindowTextW(editor,draft.c_str());images=std::move(attached);}
            hint(normalStatus());FlashWindow(win,TRUE);
        }else if(type=="signedOut"){
            clearProfile();models.clear();model.clear();writable=false;newChat();refreshList();
            if(!ev.value("revoked",false))info(L"Сеанс удалён на этом ПК. OpenAI не подтвердил отзыв доступа. Проверьте подключения в настройках ChatGPT.",MB_ICONWARNING);
        }else{
            hint(normalStatus());if(type=="error"&&!cancelled)info(wide(s),MB_ICONWARNING);
        }
        update();return;
    }
    if(type=="git"){
        if(worker.joinable())worker.join();
        gitBusy=busy=stopping=false;
        if(!cancelled){
            if(!diff.empty())diff+="\n\n";
            diff+=s;
            active=Changes;refreshFeed();
        }
        hint(normalStatus());update();
    }
    else if(type=="status"){hint(wide(s));addLog(s);}
    else if(type=="error")stopped(s.empty()?"Не удалось завершить запрос.":s);
    else if(type=="done"||type=="signinCancel")stopped({});
    else if(type=="log")addLog(s);
    else if(type=="diff"){
        if(!s.empty()&&diff!=s){if(server)diff=s;else diff+=s+"\n\n";if(active==Changes)refreshFeed();}
    }
    else if(type=="delta"&&busy){
        bool first=delta.empty();delta+=s;
        if(active==Chat){
            if(first){title("assistant");layout();}
            append(wide(s));SendMessageW(feed,EM_SCROLLCARET,0,0);
        }
    }
    else if(server){
        if(type=="ready"){
            ready=true;loading=false;hint(normalStatus());update();srv::listModels();refreshList();
        }else if(type=="offline"){
            ready=false;loading=false;hint(normalStatus());update();
        }else if(type=="thread"){id=str(ev,"id");}
        else if(type=="history"){
            loading=false;newChat();id=str(ev,"id");items=ev.at("items");refreshFeed();refreshList();
        }else if(type=="threads"&&(!ev.contains("cwd")||str(ev,"cwd")==u8(cwd)))rows(ev.at("items"));
        else if(type=="models"){models=ev.at("items").get<vector<string>>();update();}
        else if(type=="account"){account=clean(wide(s));update();}
        else if(type=="browser"){
            auto url=str(ev,"url");
            if(!srv::validBrowserUrl(url)||(INT_PTR)ShellExecuteW(win,L"open",wide(url).c_str(),nullptr,nullptr,SW_SHOWNORMAL)<=32){
                srv::cancelLogin();info(L"Не удалось открыть страницу входа. Проверьте браузер по умолчанию.",MB_ICONWARNING);
            }
        }
        else if(type=="login"){
            auto url=str(ev,"url");auto code=str(ev,"code");
            if(url.rfind("https://auth.openai.com/",0)!=0||code.empty())return;
            Query q{L"Вход в ChatGPT",L"В браузере откройте "+wide(url)+L" и введите этот одноразовый код. Никому не передавайте его.",wide(code),L"Открыть",L"Закрыть"};
            if(query(q))ShellExecuteW(win,L"open",wide(url).c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        }
    }
}
void cancel(){
    if(!busy||stopping)return;
    stopping=true;cancelled=true;hint(L"Остановка…");update();if(server&&!gitBusy)srv::cancel();
}
bool slash(const string& text);
void submit(){
    if(busy){cancel();return;}if(loading)return;
    auto text=u8(textOf(editor));if(slash(text))return;
    if(text.find_first_not_of(" \t\r\n")==string::npos){SetFocus(editor);hint(L"Введите сообщение");return;}
    if(server&&!ready){info(L"Выберите движок и подключите Codex App Server.",MB_ICONWARNING);return;}
    if(server&&cwd.empty()){
        auto path=pickFolder();if(path.empty())return;
        auto attached=images;openProject(path);images=std::move(attached);
        if(cwd.empty())return;
    }
    if(plan&&profile.empty()){signInMenu();return;}
    if(!plan&&!offline&&!server&&key.empty()&&!editKey())return;
    if(!images.empty()){
        wstring confirm=offline?L"Изображения будут переданы серверу модели на этом компьютере.\n":L"Вместе с сообщением в OpenAI будут отправлены выбранные изображения.\n";
        for(auto& path:images)confirm+=L"\n"+wide(path);
        if(!review(L"Отправить изображения?",confirm,L"Отправить",L"Отмена"))return;
    }
    const int mode=server?0:teamMode;
    if(mode&&!review(L"Запустить группу агентов?",L"Будут отправлены история этого чата, активные заметки и вложения. Агенты работают параллельно только на чтение. Число отдельных заданий с учётом итогового отчёта — "+to_wstring(mode+1)+L". Расход лимита и оплата зависят от движка и числа шагов.\n\n"+normalStatus(),L"Запустить",L"Отмена"))return;
    auto memory=server||muteMemory?string{}:deskMemory::context(cwd);
    if(!server&&id.empty())id=storage::uid();
    teamMode=0;
    if(!server&&worker.joinable())worker.join();
    active=Chat;busy=true;cancelled=false;stopping=false;delta.clear();
    items.push_back({{"role","user"},{"text",text}});
    if(!images.empty())addLog("Изображений в запросе · "+to_string(images.size()));
    auto attached=std::move(images);images.clear();SetWindowTextW(editor,L"");hint(L"Подготовка запроса…");
    refreshFeed();update();SetFocus(editor);
    if(server)srv::send(u8(cwd),model,text,id,writable,attached);
    else {
        try{
            worker=thread([k=key,dir=u8(cwd),m=model,chat=items,allow=writable,attached=std::move(attached),local=offline,port=localPort,who=profile,level=effort,web=webSearch,mode,memory=std::move(memory)]()mutable{
                auto run=[&](const string& token){crew::run(mode,token,dir,m,chat,allow,attached,cancelled,local,port,!who.empty(),effortName[level],web,memory);};
                if(!who.empty())signIn::guarded([&]{
                    auto token=signIn::access(who,cancelled);run(token);SecureZeroMemory(token.data(),token.size());
                });else run(k);
                SecureZeroMemory(k.data(),k.size());
            });
        }catch(...){stopped("Не удалось создать поток запроса.");}
    }
}
}
