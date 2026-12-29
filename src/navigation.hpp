#pragma once
namespace ui {
void action(int n);
void agentMenu();void memoryMenu();void syncMenu();void codexExtras(int);
void help();
void preview();
void gitStatus();
void exportChat();
void newWindow();
void permissions();
void options();
int menu(int owner,const vector<wstring>& names,int sel);
constexpr UINT CheckSchedule=WM_APP+26;
deque<json> due;
bool showingTask=false;
void scheduled(){
    if(due.empty()||busy||loading||quitting||showingTask||!IsWindowEnabled(win))return;
    showingTask=true;auto reminder=due.front();due.pop_front();
    if(reminder.contains("target")){
        startJob(reminder);showingTask=false;
        if(!busy&&!due.empty())PostMessageW(win,CheckSchedule,0,0);
        return;
    }
    auto task=wide(str(reminder,"text")),folder=wide(str(reminder,"cwd"));
    wstring b=L"Открыть задачу как черновик нового чата? Текст не будет отправлен автоматически.";
    if(GetWindowTextLengthW(editor))b+=L"\nТекущий черновик будет заменён.";
    b+=L"\n\n"+(folder.empty()?wstring(L"Без проекта"):folder)+L"\n\n"+task;
    if(review(L"По расписанию · "+wide(str(reminder,"title")),b,L"Создать черновик",L"Пропустить")){
        if(folder.empty()){cwd.clear();searchQuery.clear();archived=false;newChat();refreshList();}
        else if(folder!=cwd)openProject(folder);else newChat();
        if(cwd==folder){writable=false;SetWindowTextW(editor,crlf(task).c_str());update();SetFocus(editor);}
        else info(L"Не удалось открыть выбранный проект.");
    }
    showingTask=false;
    if(!due.empty())PostMessageW(win,CheckSchedule,0,0);
}
void theme(){
    dark=!dark;palette();
    DeleteObject(brushed);DeleteObject(composerBrush);
    brushed=CreateSolidBrush(side);composerBrush=CreateSolidBrush(compose);
    SendMessageW(feed,EM_SETBKGNDCOLOR,0,white);refreshFeed();update();
    RedrawWindow(win,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
}
void settings(bool save){
#ifndef TEST_UI
    wchar_t p[MAX_PATH]{};
    if(FAILED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA|CSIDL_FLAG_CREATE,nullptr,0,p)))return;
    wstring d=wstring(p)+L"\\CodexWin7",path=d+L"\\display.ini";
    if(save){
        if(!storage::makeDir(d))return;
        storage::writeText(path,string("[Window]\r\nDark=")+(dark?"1":"0")+"\r\nSuggestions="+(suggestions?"1":"0")+"\r\n");
    }else{
        dark=GetPrivateProfileIntW(L"Window",L"Dark",1,path.c_str())!=0;
        suggestions=GetPrivateProfileIntW(L"Window",L"Suggestions",1,path.c_str())!=0;
    }
#else
    (void)save;
#endif
}
void sample(int i){
    const wchar_t* t[9]={
        L"Изучи структуру проекта и расскажи, как он устроен и как его запустить.",
        L"Проверь последние изменения в проекте. Сначала опиши наиболее существенные ошибки и предложи исправления.",
        L"Напиши тесты для проекта. Начни с самых важных сценариев и объясни, что они проверяют.",
        L"Составь короткую инструкцию по установке, настройке и запуску проекта.",
        L"Изучи код и найди узкие места производительности. Объясни, как проверить каждую гипотезу.",
        L"Предложи план рефакторинга с небольшими, независимо проверяемыми шагами.",
        L"Разбери структуру базы данных, связи между моделями и организацию миграций.",
        L"Проверь зависимости проекта и выдели лишние или конфликтующие версии.",
        L"Составь заметки к выпуску по последним изменениям проекта."};
    SetWindowTextW(editor,t[page*3+i]);SetFocus(editor);SendMessageW(editor,EM_SETSEL,-1,-1);
}
bool ensureFolder(){
    if(!cwd.empty())return true;
    if(busy||loading)return false;
    auto p=pickFolder();if(p.empty())return false;
    auto draft=textOf(editor);auto pics=images;openProject(p);
    SetWindowTextW(editor,draft.c_str());images=std::move(pics);update();return !cwd.empty();
}
void pickProject(){
    if(cwd.empty()){ensureFolder();return;}
    int a=menu(Folder,{L"Открыть другой проект…",L"Открыть файлы проекта",L"Показать в Проводнике",L"Закрыть проект"},-1);
    if(a==1)openProject(pickFolder());
    if(a==2)workspace::open(win,cwd,false,dark);
    if(a==3)ShellExecuteW(win,L"open",cwd.c_str(),nullptr,nullptr,SW_SHOW);
    if(a==4){cwd.clear();searchQuery.clear();archived=false;writable=false;newChat();refreshList();}
}
void insertText(const wstring& text){
    SetFocus(editor);SendMessageW(editor,EM_SETSEL,-1,-1);SendMessageW(editor,EM_REPLACESEL,TRUE,(LPARAM)text.c_str());
}
void attachDocument(bool skill=false){
    auto path=pickFile(skill?L"Подключить навык из SKILL.md":L"Вставить файл в сообщение",
        skill?L"Навык Markdown\0SKILL.md\0\0":L"Текст UTF-8\0*.txt;*.md;*.cpp;*.cs;*.py;*.js;*.json;*.ts;*.rs;*.go;*.css;*.html\0Все файлы\0*.*\0\0");
    if(path.empty())return;
    try{
        if(GetDriveTypeW(path.substr(0,3).c_str())!=DRIVE_FIXED||!localtools::impl::component(basenameOf(path)))throw 1;
        auto raw=localtools::impl::read(path,64*1024);
        wstring s=L"\r\n\r\n"+wstring(skill?L"Навык":L"Файл")+L" · "+basenameOf(path)+L"\r\n"+crlf(wide(raw))+L"\r\n";
        if(s.size()+GetWindowTextLengthW(editor)>99000){info(L"Сообщение слишком длинное.");return;}
        if(review(L"Вставить текст в запрос?",L"Проверьте содержимое. После отправки сообщения оно станет доступно модели.\r\n"+s,L"Вставить",L"Отмена"))insertText(s);
    }catch(...){info(L"Выберите доступный локальный файл UTF-8 до 64 КиБ без чувствительных данных.",MB_ICONWARNING);}
}
void searchThreads(){
    Query q{L"Поиск чатов",L"Введите фразу для поиска по сообщениям и названиям. В Codex поиск идёт по названиям. Оставьте поле пустым, чтобы показать все чаты текущего проекта.",searchQuery};
    if(query(q)){searchQuery=q.value;refreshList();}
}
void localMeta(const string& field,const json& value){
    auto doc=storage::read(id);if(doc.is_null()){info(L"История не найдена.");return;}
    auto name=str(doc,"title");bool moved=doc.value("archived",false);
    if(field=="title")name=value.get<string>();else moved=value.get<bool>();
    if(!storage::save(id,u8(cwd),doc["items"],name,moved)){info(L"Не удалось сохранить изменения.");return;}
    if(field=="archived")newChat();
    refreshList();
}
void threadsMenu(int button){
    if(busy||loading)return;
    vector<wstring> choices={L"Обновить список",searchQuery.empty()?L"Поиск по чатам…":L"Сбросить поиск",L"Сохранить вкладку как Markdown…"};
    if(!server)choices.push_back(archived?L"Показать активные чаты":L"Открыть архив");else choices.push_back(L"Проверить изменения в проекте…");
    if(!id.empty()){
        choices.push_back(L"");choices.push_back(L"Переименовать…");choices.push_back(L"Создать ветку чата");
        choices.push_back(archived?L"Вернуть из архива":L"В архив");
        if(!server)choices.push_back(L"Удалить с диска…");
    }
    int a=menu(button,choices,-1);
    if(a==1)refreshList();
    else if(a==2){if(searchQuery.empty())searchThreads();else{searchQuery.clear();refreshList();}}
    else if(a==3)exportChat();
    else if(a==4){
        if(server){
            if(!ensureFolder()||!review(L"Проверить изменения?",L"Codex выполнит ревью незакоммиченных изменений в режиме чтения. Запрос расходует лимит вашего аккаунта.\n\n"+cwd,L"Проверить",L"Отмена"))return;
            busy=true;writable=false;cancelled=stopping=false;active=Chat;delta.clear();
            items.push_back({{"role","user"},{"text","Проверь незакоммиченные изменения."}});
            refreshFeed();update();hint(L"Проверка кода…");srv::review(id,u8(cwd));
        }else{archived=!archived;searchQuery.clear();newChat();refreshList();}
    }else if(a==6){
        Query q{L"Переименовать чат",L"Новое название",caption().substr(0,120)};
        if(query(q)&&!q.value.empty()){
            auto name=u8(clean(q.value.substr(0,160)));
            if(server){loading=true;update();srv::renameThread(id,name);}
            else localMeta("title",name);
        }
    }else if(a==7){
        if(server){loading=true;update();srv::forkThread(id,u8(cwd),writable);}
        else{
            string fork=storage::uid();
            if(!storage::save(fork,u8(cwd),items,u8(L"Ветка · "+caption().substr(0,95)),false)){info(L"Не удалось сохранить ветку.");return;}
            archived=false;searchQuery.clear();chooseThread(fork);
        }
    }else if(a==8){
        if(server){loading=true;update();srv::archiveThread(id);}
        else localMeta("archived",!archived);
    }else if(a==9&&MessageBoxW(win,L"Безвозвратно удалить локальную историю этого чата?",L"Удаление",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)==IDYES){
        if(DeleteFileW(storage::file(id).c_str())){newChat();refreshList();}else info(L"Не удалось удалить чат.");
    }
}
void inspectPlugins(){
    int n=menu(Skills,{L"Добавить навык из SKILL.md…",L"Открыть папку навыков проекта",L"",L"Навыки Codex",L"Плагины Codex",L"Серверы MCP",L"",L"Перезагрузить MCP…",L"Установить плагин…",L"Удалить плагин…",L"Вызвать инструмент MCP…"},-1);
    if(n>=8){codexExtras(n);return;}
    if(n==1)attachDocument(true);
    if(n==2&&ensureFolder()){
        wstring path=cwd+L"\\.agents\\skills";
        if(!PathIsDirectoryW(path.c_str()))info(L"В этом проекте нет папки .agents\\skills.");
        else ShellExecuteW(win,L"open",path.c_str(),nullptr,nullptr,SW_SHOW);
    }
    if(n>=4){
        if(server&&ready)srv::inventory(n==4?"skills":n==5?"plugins":"mcp",u8(cwd));
        else info(L"Для просмотра установленных расширений нужен подключённый Codex App Server. В других режимах можно вставить текст выбранного SKILL.md в сообщение.");
    }
}
void gitMenu(){
    if(!ensureFolder())return;
    int a=menu(Git,{L"Статус и изменения Git",L"Ветки, рабочие деревья и история…",L"Открыть папку проекта"},-1);
    if(a==1)gitStatus();
    if(a==2)gittools::open(win,cwd,dark);
    if(a==3)ShellExecuteW(win,L"open",cwd.c_str(),nullptr,nullptr,SW_SHOW);
}
bool slash(const string& text){
    for(auto& x:vector<pair<string,int>>{{"/agents",Agents},{"/memory",MemoryBtn},{"/memories",MemoryBtn},{"/sync",SyncBtn},{"/new",New},{"/help",Help},{"/diff",Changes},{"/agent",Engine},{"/model",Model},{"/git",Git},{"/skills",Skills},{"/tasks",Auto},{"/terminal",Terminal},{"/files",Explorer},{"/search",Search},{"/permissions",Perm},{"/settings",Settings}}){
        if(text==x.first){SetWindowTextW(editor,L"");action(x.second);return true;}
    }
    return false;
}
void promptMenu(){
    int a=menu(Cmd,{L"Добавить изображение…",L"Вставить текст файла…",L"Использовать SKILL.md…",L"Команды чата",L"Выбрать проект…",L"",webSearch?L"Отключить веб-поиск":L"Разрешить веб-поиск…"},-1);
    if(a==1)action(Attach);
    if(a==2)attachDocument();
    if(a==3)attachDocument(true);
    if(a==4)info(L"/agents     Группа агентов\n/memory     Память\n/sync     Импорт и синхронизация\n/new     Новый чат\n/model     Модели\n/agent     Выбор движка\n/permissions     Разрешения\n/git     Репозиторий\n/skills     Навыки\n/tasks     Автоматизации\n/diff     Изменения\n/terminal     Терминал\n/files     Файлы\n/search     Поиск чатов\n/settings     Настройки\n/help     Справка");
    if(a==5)action(Folder);
    if(a==7){
        if(offline||server){info(L"Веб-поиск управляется сервером. Этот переключатель доступен для режима ChatGPT или OpenAI API.");return;}
        if(!webSearch&&!review(L"Подключить веб-поиск?",L"Модель может передавать поисковые запросы веб-сервису OpenAI. Потребуется поддержка инструмента web_search выбранной моделью. За поиск могут взиматься дополнительные средства API.",L"Включить",L"Отмена"))return;
        webSearch=!webSearch;hint(webSearch?L"Включён веб-поиск":L"Веб-поиск отключён");update();
    }
}
void navigate(int n){
    if(n==MinBtn){ShowWindow(win,SW_MINIMIZE);return;}
    if(n==MaxBtn){ShowWindow(win,IsZoomed(win)?SW_RESTORE:SW_MAXIMIZE);return;}
    if(n==CloseBtn){PostMessageW(win,WM_CLOSE,0,0);return;}
    if(n==Toggle){sidebar=!sidebar;layout();return;}
    if(n==FileMenu){
        int a=menu(n,{L"Новый чат    Ctrl+N",L"Новое окно    Ctrl+Shift+N",L"Открыть папку…    Ctrl+O",L"Просмотреть текстовый файл…",L"Экспорт…    Ctrl+S",L"",L"Выход    Alt+F4"},-1);
        if(a==1)action(New);if(a==2)newWindow();if(a==3&&!busy&&!loading)openProject(pickFolder());if(a==4)preview();if(a==5)exportChat();if(a==7)action(CloseBtn);return;
    }
    if(n==EditMenu){
        int a=menu(n,{L"Отменить    Ctrl+Z",L"Вырезать    Ctrl+X",L"Копировать    Ctrl+C",L"Вставить    Ctrl+V",L"Выделить всё    Ctrl+A",L"Копировать последний ответ"},-1);
        if(a>=1&&a<=5){
            DWORD u,v;SendMessageW(feed,EM_GETSEL,(WPARAM)&u,(LPARAM)&v);
            HWND dest=a==3&&u!=v&&!emptyView()?feed:editor;
            UINT m[]={0,WM_UNDO,WM_CUT,WM_COPY,WM_PASTE,EM_SETSEL};
            SendMessageW(dest,m[a],0,a==5?-1:0);SetFocus(dest);
        }
        if(a==6)for(auto it=items.rbegin();it!=items.rend();++it)if(str(*it,"role")=="assistant"){
            auto s=wide(str(*it,"text"));size_t bytes=(s.size()+1)*sizeof(wchar_t);
            if(OpenClipboard(win)){
                auto h=GlobalAlloc(GMEM_MOVEABLE,bytes);auto p=h?GlobalLock(h):nullptr;
                if(p){memcpy(p,s.c_str(),bytes);GlobalUnlock(h);EmptyClipboard();if(!SetClipboardData(CF_UNICODETEXT,h))GlobalFree(h);}
                else if(h)GlobalFree(h);CloseClipboard();
            }break;
        }
        return;
    }
    if(n==ViewMenu||n==Settings){
        int a=menu(n,{dark?L"Светлая тема":L"Тёмная тема",sidebar?L"Скрыть панель    Ctrl+B":L"Показать панель    Ctrl+B",suggestions?L"Скрыть подсказки":L"Показать подсказки",L"Чат    Ctrl+1",L"Изменения    Ctrl+2",L"Журнал    Ctrl+3",L"",L"Выбор движка…",L"Аккаунт…",L"Справка"},-1);
        if(a==1)theme();if(a==2)action(Toggle);if(a==3){suggestions=!suggestions;layout();}
        if(a>=4&&a<=6)action(Chat+a-4);if(a==8)action(Engine);if(a==9){if(!sidebar)action(Toggle);action(Auth);}if(a==10)help();
        if(a==1||a==3)settings(true);return;
    }
    if(n==WindowMenu){
        int a=menu(n,{L"Новое окно    Ctrl+Shift+N",L"Файлы проекта    Ctrl+E",L"Терминал    Ctrl+J",L"Свернуть",L"Развернуть или восстановить"},-1);
        if(a==1)newWindow();if(a==2)action(Explorer);if(a==3)action(Terminal);if(a==4)action(MinBtn);if(a==5)action(MaxBtn);return;
    }
    if(n==HelpMenu){
        int a=menu(n,{L"Справка",L"Страница проекта на GitHub",L"Управление использованием ChatGPT"},-1);
        if(a==1)help();
        if(a>1)ShellExecuteW(win,L"open",a==2?L"https://github.com/Dimobox-official/CodeDesk7":L"https://chatgpt.com/settings/usage",nullptr,nullptr,SW_SHOW);
        return;
    }
    if(n==Terminal||n==Explorer){if(ensureFolder())workspace::open(win,cwd,n==Terminal,dark);return;}
    if(busy||loading)return;
    switch(n){
    case Agents:agentMenu();break;
    case MemoryBtn:memoryMenu();break;
    case SyncBtn:syncMenu();break;
    case Project:pickProject();break;
    case SignBanner:action(Auth);break;
    case Filter:case Notes:threadsMenu(n);break;
    case Auto:automations::manage(win,cwd,dark,scheduleTarget());break;
    case Skills:inspectPlugins();break;
    case Search:searchThreads();break;
    case More:page=(page+1)%3;update();break;
    case HideCards:suggestions=false;layout();settings(true);break;
    case Cmd:promptMenu();break;
    case Git:gitMenu();break;
    case Effort:{int a=menu(Effort,{L"Авто",L"Низкий",L"Средний",L"Высокий",L"Очень высокий",L"Максимальный"},effort+1);if(a>0){effort=a-1;update();}break;}
    }
}
}
