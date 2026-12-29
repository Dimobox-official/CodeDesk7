#pragma once
namespace ui {
int menu(int owner,const vector<wstring>& names,int sel=-1){
    HMENU m=CreatePopupMenu();int i=0;
    for(const auto& name:names){
        i++;
        if(name.empty()){AppendMenuW(m,MF_SEPARATOR,0,nullptr);continue;}
        AppendMenuW(m,MF_STRING|(i==sel?MF_CHECKED:0),i,name.c_str());
    }
    RECT r{};GetWindowRect(ctl(owner),&r);
    bool rightAligned=owner==Options||owner==Notes;
    bool top=rightAligned||owner==Agents||owner==SyncBtn||owner==MemoryBtn||owner==Folder||owner==Filter||owner==Skills||(owner>=FileMenu&&owner<=HelpMenu);
    int a=TrackPopupMenu(m,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON|
        (top?TPM_TOPALIGN:TPM_BOTTOMALIGN)|(rightAligned?TPM_RIGHTALIGN:TPM_LEFTALIGN),
        rightAligned?r.right:r.left,top?r.bottom:r.top,0,win,nullptr);DestroyMenu(m);return a;
}
void signInMenu(){
    if(!plan||busy||loading)return;
    try{
        auto saved=signIn::profiles();
        if(saved.empty()){loginTask("",true);return;}
        vector<wstring> choices;
        for(const auto& item:saved)choices.push_back(item.second);
        int count=int(choices.size()),selected=-1;
        for(int i=0;i<count;++i)if(saved[i].first==profile)selected=i+1;
        choices.push_back(L"Войти с другим аккаунтом…");
        choices.push_back(L"Управление использованием ChatGPT…");
        if(selected>0){
            choices.push_back(L"Повторить вход через браузер");
            choices.push_back(L"Выйти из аккаунта на этом ПК");
        }
        int n=menu(Auth,choices,selected);
        if(n==0||n==selected)return;
        if(n<=count)loginTask(saved[n-1].first,false);
        else if(n==count+1)loginTask("",true);
        else if(n==count+2)ShellExecuteW(win,L"open",L"https://chatgpt.com/settings/usage",nullptr,nullptr,SW_SHOW);
        else if(n==count+3)loginTask(profile,true);
        else if(n==count+4&&MessageBoxW(win,L"Завершить сеанс CodeDesk 7 для этого аккаунта? Локальные чаты останутся на компьютере.",L"Выход",MB_YESNO|MB_DEFBUTTON2)==IDYES)loginTask(profile,false,true);
    }catch(const api::detail::Failure& e){info(wide(e.message),MB_ICONWARNING);}
    catch(...){info(L"Не удалось прочитать список аккаунтов.",MB_ICONWARNING);}
}
void chooseModel(){
    if(plan&&profile.empty()){signInMenu();return;}
    if(plan){
        vector<wstring> names;
        int n=0;
        for(auto& m:modelNames){names.push_back(clean(wide(m)));if(models[names.size()-1]==model)n=int(names.size());}
        int ix=menu(Model,names,n);
        if(ix>0&&ix<=int(models.size())){model=models[ix-1];update();}
        return;
    }
    vector<wstring> choices;
    if(server)choices.push_back(L"По умолчанию");
    int n=server&&model.empty()?1:-1;
    for(const auto& m:models){choices.push_back(clean(wide(m)));if(m==model)n=(int)choices.size();}
    choices.push_back(L"");choices.push_back(L"Указать название…");
    auto ix=menu(Model,choices,n);if(!ix)return;
    if(ix==(int)choices.size()){
        Query q{L"Модель",L"Укажите идентификатор модели, доступной вашему аккаунту.",wide(model)};
        if(!query(q)||q.value.empty())return;
        if(q.value.size()>128||q.value.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.:/")!=wstring::npos){
            info(L"Проверьте название модели.",MB_ICONWARNING);return;
        }
        model=u8(q.value);
    }else if(server&&ix==1)model.clear();
    else model=models.at(ix-1-int(server));
    update();
}
bool x64os(){
#ifdef _WIN64
    return true;
#else
    BOOL yes=FALSE;return IsWow64Process(GetCurrentProcess(),&yes)&&yes;
#endif
}
void connect(wstring path){
    if(path.empty())return;
    if(!PathFileExistsW(path.c_str())||path.rfind(L"\\\\",0)==0){info(L"Укажите локальный исполняемый файл Codex.",MB_ICONWARNING);return;}
    DWORD kind=0;
    if(!x64os()&&GetBinaryTypeW(path.c_str(),&kind)&&kind==SCS_64BIT_BINARY){
        info(L"Этот сервер предназначен для 64-разрядной Windows. В 32-разрядной системе доступен режим OpenAI API.",MB_ICONWARNING);return;
    }
    if(!review(L"Запустить локальный Codex App Server?",
        L"Запускайте только проверенные исполняемые файлы. Сервер работает с правами вашего пользователя и получает доступ к аккаунту Codex, конфигурации и файлам на ПК.\n\n"+path+
        L"\n\nИзоляция проекта в сторонних сборках на Windows 7 не проверена.\n\nВ режиме Codex доступ к файлам и запросы разрешений определяет сам сервер. Запросы к моделям требуют сети.",L"Запустить",L"Отмена"))return;
    srv::stop();clearKey();clearProfile();plan=offline=storage::localMode=false;serverPath=path;server=true;loading=true;ready=false;writable=false;account.clear();models.clear();model.clear();
    newChat();rows(json::array());hint(L"Запуск локального Codex…");srv::start(path);
}
void chooseOffline(){
    Query q{L"Модель на этом компьютере",
        L"Нужен запущенный сервер Chat Completions на 127.0.0.1. Укажите его порт. Используйте доверенный сервер, который сам не пересылает данные в облако.",to_wstring(localPort)};
    if(!query(q))return;
    if(q.value.empty()||q.value.size()>5||q.value.find_first_not_of(L"0123456789")!=wstring::npos||_wtoi(q.value.c_str())<1||_wtoi(q.value.c_str())>65535){
        info(L"Введите номер порта от 1 до 65535.",MB_ICONWARNING);return;
    }
    if(offline&&localPort==_wtoi(q.value.c_str()))return;
    srv::stop();clearKey();clearProfile();plan=false;localPort=_wtoi(q.value.c_str());server=ready=writable=false;
    offline=storage::localMode=true;account.clear();model="local-model";models={model};
    newChat();refreshList();
}
void engine(){
    vector<wstring> entries={L"ChatGPT · вход через браузер",L"OpenAI API · отдельный ключ",L"Модель на этом ПК · порт…",L"Codex App Server · выбрать EXE…"};
    if(!serverPath.empty())entries.push_back(L"Подключить предыдущий сервер");
    int ix=menu(Engine,entries,plan?1:offline?3:server?4:2);
    if(!ix)return;
    if(ix==1){switchPlan(true);return;}
    if(ix==2){
        if(!server&&!offline&&!plan){if(key.empty())editKey();return;}
        clearProfile();plan=offline=storage::localMode=false;
        srv::stop();server=false;ready=false;account.clear();writable=false;models={"gpt-6.2-sol","gpt-6-luna","gpt-6.3-astra"};model=models[0];
        newChat();refreshList();
    }else if(ix==3)chooseOffline();
    else if(ix==4)connect(pickFile(L"Выберите codex-app-server.exe или codex.exe",L"Приложения (*.exe)\0*.exe\0\0"));
    else connect(serverPath);
}
void permissions(){
    int n=menu(Perm,{L"Только чтение",L"Разрешить правки и команды…"},writable?2:1);
    if(!n)return;
    if(n==2&&!writable){
        if(cwd.empty()){info(L"Сначала откройте папку проекта.");return;}
        wstring s=server?L"Codex запросит режим workspace-write. Сервер сам управляет запуском команд и может выполнять действия без отдельных запросов в границах своих разрешений. Работоспособность изоляции на Windows 7 не проверена.":
            L"Перед правками, запуском команд и отправкой вывода в OpenAI появится запрос. Внимательно проверяйте каждое действие.\n\nКоманды выполняются без песочницы с вашими правами. Они могут менять файлы вне проекта и обращаться к сети. Автоматические копии относятся только к встроенным операциям правки.";
        if(offline){
            auto i=s.find(L"в OpenAI");
            if(i!=wstring::npos)s.replace(i,8,L"локальной модели");
        }
        if(!review(L"Разрешить правки и команды?",s+L"\n\nПроект\n"+cwd,L"Включить",L"Отмена"))return;
    }
    writable=n==2;update();
}
void exportChat(){
    if(items.empty()&&diff.empty()&&logbook.empty()){info(L"Пока нечего сохранить.");return;}
    wstring path=pickFile(L"Экспорт текущей вкладки без шифрования",L"Markdown (*.md)\0*.md\0\0",true);if(path.empty())return;
    string s;
    if(active==Chat){
        for(const auto& item:items)s+=(str(item,"role")=="user"?"## Вы\n\n":"## Ассистент\n\n")+str(item,"text")+"\n\n";
        s+=delta;
    }else s=active==Changes?diff:logbook;
    if(!storage::writeText(path,"\xef\xbb\xbf"+u8(crlf(wide(s)))))info(L"Не удалось сохранить файл.",MB_ICONERROR);
    else hint(L"Сохранено в "+path);
}
void newWindow(){
    wchar_t path[32768]{};
    if(GetModuleFileNameW(nullptr,path,32768)&&(INT_PTR)ShellExecuteW(win,L"open",path,nullptr,exeDir().c_str(),SW_SHOW)>32)return;
    info(L"Не удалось открыть второе окно.",MB_ICONWARNING);
}
void preview(){
    auto path=pickFile(L"Просмотр текста UTF-8 на компьютере",L"Текстовые файлы\0*.txt;*.md;*.cpp;*.h;*.rs;*.js;*.ts;*.json;*.py;*.cs;*.css;*.html;*.toml\0Все файлы\0*.*\0\0");
    if(path.empty())return;
    try{
        if(path.rfind(L"\\\\",0)==0||GetDriveTypeW(path.substr(0,3).c_str())!=DRIVE_FIXED)throw std::runtime_error("local files only");
        auto text=localtools::impl::read(path,128*1024);
        review(L"Просмотр UTF-8 · "+basenameOf(path),wide(text),L"Готово",L"Закрыть");
    }catch(...){info(L"Выберите обычный локальный файл UTF-8 до 128 КиБ без чувствительных данных.",MB_ICONWARNING);}
}
void gitStatus(){
    if(busy||loading)return;
    if(cwd.empty()){info(L"Сначала откройте проект.");return;}
    wstring git;
    for(auto id:{CSIDL_PROGRAM_FILES,CSIDL_PROGRAM_FILESX86}){
        wchar_t folder[MAX_PATH]={};
        if(FAILED(SHGetFolderPathW(nullptr,id,nullptr,0,folder)))continue;
        auto p=wstring(folder)+L"\\Git\\cmd\\git.exe";
        if(PathFileExistsW(p.c_str())){git=p;break;}
    }
    if(git.empty())git=pickFile(L"Укажите установленный Git для Windows",L"Git\0git.exe\0\0");
    if(git.empty())return;
    if(git.rfind(L"\\\\",0)==0||GetDriveTypeW(git.substr(0,3).c_str())!=DRIVE_FIXED||_wcsicmp(basenameOf(git).c_str(),L"git.exe")!=0){
        info(L"Укажите локальный git.exe.",MB_ICONWARNING);return;
    }
    if(!review(L"Обновить статус и изменения Git?",
        L"Будут выполнены git status и git diff для рабочей папки. Вывод останется в окне приложения. Запускайте только доверенный Git в доверенном проекте. Конфигурация Git может запускать сторонние программы.\n\n"+git+L"\n"+cwd,L"Выполнить",L"Отмена"))return;
    gitBusy=busy=true;cancelled=stopping=false;update();hint(L"Получение изменений Git…");
    if(worker.joinable())worker.join();
    try{
        worker=thread([dir=cwd,git]{
            string result;
            try{
                wstring flags=L"--no-pager --no-optional-locks -c core.fsmonitor=false -c color.ui=false -c core.quotePath=false ";
                result="git status\n"+localtools::impl::command(dir,flags+L"status --short --branch --ignore-submodules=all",cancelled,git);
                if(result.find("Exit code 0\n")==11)
                    result+="\n\ngit diff HEAD\n"+localtools::impl::command(dir,flags+L"diff --no-ext-diff --no-textconv --ignore-submodules=all HEAD --",cancelled,git);
            }catch(...){result+="\nНе удалось получить данные Git. Проверьте проект, доступность Git, размер и содержимое вывода.";}
            emitEvent({{"type","git"},{"text",result}});
        });
    }catch(...){gitBusy=busy=false;update();info(L"Не удалось запустить Git.",MB_ICONWARNING);}
}
void options(){
    vector<wstring> entries={L"Новое окно    Ctrl+Shift+N",L"Просмотреть текстовый файл…",L"Сохранить вкладку как Markdown…    Ctrl+S",L"Обновить список чатов"};
    if(!cwd.empty()){entries.push_back(L"Открыть папку в Проводнике");entries.push_back(L"Статус и изменения Git…");}
    if(!server&&!id.empty()&&!busy&&!loading){entries.push_back(L"");entries.push_back(L"Удалить этот чат с диска…");}
    switch(menu(Options,entries)){
    case 0:break;
    case 1:newWindow();break;
    case 2:preview();break;
    case 3:exportChat();break;
    case 4:refreshList();break;
    case 5:if(!cwd.empty())ShellExecuteW(win,L"open",cwd.c_str(),nullptr,nullptr,SW_SHOW);break;
    case 6:if(!cwd.empty()){gitStatus();break;}[[fallthrough]];
    default:
        if(!busy&&!loading&&MessageBoxW(win,L"Удалить локальную историю этого чата?",L"CodeDesk 7",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)==IDYES){
            if(DeleteFileW(storage::file(id).c_str())){newChat();refreshList();}else info(L"Файл чата не найден или недоступен.");
        }break;
    }
}
void attach(wstring path){
    if(path.empty()||busy||loading)return;
    if(path.rfind(L"\\\\",0)==0||GetDriveTypeW(path.substr(0,3).c_str())!=DRIVE_FIXED){info(L"Выберите локальный файл.");return;}
    if(PathIsDirectoryW(path.c_str())){openProject(path);return;}
    if(images.size()>=4){info(L"Можно прикрепить до четырёх изображений.");return;}
    auto ext=wstring(PathFindExtensionW(path.c_str()));CharLowerBuffW(ext.data(),(DWORD)ext.size());
    if(ext!=L".jpg"&&ext!=L".jpeg"&&ext!=L".webp"&&ext!=L".png"&&ext!=L".gif"){info(L"Выберите PNG, JPEG, WebP или GIF.");return;}
    if(find(images.begin(),images.end(),u8(path))==images.end())images.push_back(u8(path));
    update();SetFocus(editor);
}
void help(){
    wstring s=L"CodeDesk 7    /    0.3.0    /    ";
    s+=sizeof(void*)==8?L"x64":L"x86";
    s+=L"\nНезависимый клиент Win32 для Codex. Поддержка Windows 7 экспериментальная.\n\n"
        L"Ctrl+B — панель, Ctrl+E — файлы, Ctrl+J — терминал, Ctrl+K — поиск. Нажмите + для списка команд. Расписание работает только при открытом приложении. Терминал выполняет команды с правами вашего пользователя.\n\n"
        L"Ctrl+M — память, Ctrl+G — агенты, Ctrl+R — синхронизация. Импортируйте только доверенные файлы. Содержимое чата и активные заметки могут передаваться модели.\n\n"
        L"Начало работы\nОткройте проект и выберите движок внизу слева. Для вопросов без файлов в режиме API можно пропустить выбор папки.\n\n"
        L"ChatGPT\nНажмите «Войти через браузер». Разрешите приложению использовать доступный тариф. При следующем запуске выберите сохранённый профиль. Отозвать разрешение можно в меню аккаунта.\n\n"
        L"OpenAI API\nНужен отдельный ключ и доступная вашему проекту модель. Оплата по тарифам API. Текст текущего чата передаётся при каждом запросе. История зашифрована через Windows DPAPI в %LOCALAPPDATA%\\CodexWin7\\Chats. Откройте ту же папку, чтобы увидеть её чаты. Вложения не сохраняются.\n\n"
        L"Codex App Server\nВыберите доверенный codex-app-server.exe или codex.exe. Сервер в комплект не входит. Авторизация и история находятся в ведении Codex. Для 32-разрядной Windows совместимый сервер в поставку не входит.\n\n"
        L"Модель на этом ПК\nСовместимый сервер Chat Completions и модель необходимо установить отдельно. Укажите порт и название модели. Если модель не поддерживает вызовы инструментов, начните без папки. У локального режима своя история в LocalChats.\n\n"
        L"Для моделей OpenAI нужен интернет. Запускайте от обычного пользователя. Перед запуском команд проверяйте их текст.\n\n"
        L"Ctrl+O    Открыть папку\nCtrl+N    Новый чат\nCtrl+S    Сохранить вкладку\nCtrl+I     Добавить изображение\nEnter      Отправить\nShift+Enter    Новая строка\nEsc         Остановить";
    review(L"О программе и сочетания клавиш",s,L"Понятно",L"Закрыть");
}
void action(int n){
    if(n>File){navigate(n);return;}
    if(n==Help){help();return;}
    if(n==Options){options();return;}
    if(n==Send){submit();return;}
    if(n>=Chat&&n<=Journal){active=n;refreshFeed();update();return;}
    if(busy||loading)return;
    switch(n){
    case New:searchQuery.clear();archived=false;newChat();refreshList();break;
    case Folder:pickProject();break;
    case Engine:engine();break;
    case Auth:
        if(plan){signInMenu();return;}
        if(offline){chooseOffline();return;}
        if(server){
            if(!ready){engine();return;}
            int a=menu(Auth,{L"Войти через браузер",L"Войти по коду устройства",L"Отменить вход",L"Выйти из общего профиля Codex…"});
            if(a==1)srv::browserLogin();
            if(a==2)srv::login();
            if(a==3)srv::cancelLogin();
            if(a==4&&MessageBoxW(win,L"Выйти из Codex? Это также завершит вход в других клиентах с тем же профилем Codex.",L"Выход из Codex",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)==IDYES)srv::logout();
        }else if(key.empty())editKey();else{
            int a=menu(Auth,{L"Заменить ключ…",L"Забыть ключ"});if(a==1)editKey();else if(a==2){clearKey();hint(normalStatus());update();}
        }
        break;
    case Model:chooseModel();break;
    case Perm:permissions();break;
    case File:images.clear();update();break;
    case Attach:attach(pickFile(L"Добавить изображение",L"Изображения\0*.png;*.jpg;*.jpeg;*.webp;*.gif\0\0"));break;
    case Threads:{int i=(int)SendMessageW(list,LB_GETCURSEL,0,0);if(i>=0&&i<(int)threadList.size())chooseThread(str(threadList[i],"id"));break;}
    case Sample1:case Sample2:case Sample3:sample(n-Sample1);break;
    }
}
}
