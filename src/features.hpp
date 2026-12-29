#pragma once
namespace ui {
void agentMenu(){
    if(server){
        info(L"Codex App Server управляет собственными агентами. В режиме ChatGPT, OpenAI API или локальной модели можно запустить группу CodeDesk.");return;
    }
    int a=menu(Agents,{L"Один агент",L"Два агента · архитектор и ревьюер",L"Три агента · добавить тестировщика",L"Три агента и итог координатора",L"",L"Как работает группа?"},teamMode+1);
    if(a==6)info(L"Укажите задачу в поле ввода и отправьте сообщение. Агенты параллельно изучают один вопрос в режиме чтения. Отчёты появятся в этом чате. Координатор сопоставляет их отдельным запросом.\n\nГруппа действует на одно сообщение. Каждый запрос и использование инструментов могут расходовать лимит. Остановка прерывает всю группу.");
    if(a>=1&&a<=4){teamMode=a-1;update();SetFocus(editor);}
}
bool profileReady(){
    if(plan&&profile.empty()){info(L"Сначала подключите профиль ChatGPT или выберите другой движок под полем сообщения.");return false;}
    if(server&&!ready){info(L"Подключите совместимый сервер Codex.");return false;}
    return true;
}
void memoryMenu(){
    if(!profileReady())return;
    if(server){
        int a=menu(MemoryBtn,{L"Состояние памяти Codex",L"Сводка памяти открытого чата",L"Разрешить память для чата…",L"Отключить память для чата…"},-1);
        if(!a)return;
        if(a>1&&id.empty()){info(L"Сначала откройте существующий чат Codex.");return;}
        if(a==1)srv::control("memory/status",json::object());
        else if(a==2)srv::control("thread/memory/read",{{"threadId",id}});
        else if(review(L"Изменить память Codex?",a==3?
            L"Разрешить серверу использовать память и сохранять сведения из этого чата в соответствии с настройками Codex?":
            L"Отключить память для текущего чата? Существующие записи останутся на сервере.",L"Применить",L"Отмена"))
            srv::control("thread/memoryMode/set",{{"threadId",id},{"mode",a==3?"enabled":"disabled"}});
        return;
    }
    int a=menu(MemoryBtn,{L"Управление памятью…",L"Запомнить текст из поля ввода…",L"Запомнить выделенный фрагмент чата…",L"Запомнить последний ответ…",L"Просмотреть контекст следующего сообщения",muteMemory?L"Возобновить память в этом чате":L"Приостановить память в этом чате"},-1);
    if(!a)return;
    if(a==1)deskMemory::manage(win,cwd,dark);
    if(a>=2&&a<=4){
        wstring s;
        if(a==2)s=textOf(editor);
        if(a==3&&active==Chat){
            CHARRANGE range{};SendMessageW(feed,EM_EXGETSEL,0,(LPARAM)&range);
            if(range.cpMax-range.cpMin>32768){info(L"Выделите фрагмент короче 32 768 символов.");return;}
            if(range.cpMax>range.cpMin){
                s.resize((range.cpMax-range.cpMin)*2+4);
                SendMessageW(feed,EM_GETSELTEXT,0,(LPARAM)s.data());s.resize(wcslen(s.c_str()));
            }
        }
        if(a==4)for(auto it=items.rbegin();it!=items.rend();++it)if(str(*it,"role")=="assistant"){s=wide(str(*it,"text"));break;}
        if(s.empty()){info(L"Нет текста для сохранения. Введите или выделите фрагмент.");return;}
        deskMemory::remember(win,cwd,s,dark);
    }
    if(a==5){
        auto mem=muteMemory?string{}:deskMemory::context(cwd);
        review(L"Что будет передано модели вместе с чатом",mem.empty()?L"Нет активных заметок.":wide(mem),L"Готово",L"Закрыть");
    }
    if(a==6)muteMemory=!muteMemory;
    update();
}
void syncMenu(){
    if(!profileReady())return;
    if(server){
        int a=menu(SyncBtn,{L"Обновить список чатов Codex",L"Получить актуальную историю открытого чата",L"Экспорт в Markdown…"},-1);
        if(a==1)refreshList();
        if(a==2){
            if(id.empty()){info(L"Сначала откройте чат.");return;}
            if(!textOf(editor).empty()||!images.empty()){info(L"Сохраните текущий черновик перед обновлением чата.");return;}
            loading=true;update();srv::resume(id,u8(cwd),writable);
        }
        if(a==3)exportChat();return;
    }
    int a=menu(SyncBtn,{L"Синхронизация через папку…",L"Импорт истории ChatGPT или Codex…",L"Экспорт в Markdown…",L"Обновить список чатов",L"",L"Как получить экспорт ChatGPT?",L"",live?L"Остановить автообмен":L"Автообмен до закрытия окна…"},-1);
    if(a==8){bindExchange();return;}
    if(a==6){
        ShellExecuteW(win,L"open",L"https://help.openai.com/en/articles/7260999-exporting-your-chatgpt-history-and-data",nullptr,nullptr,SW_SHOW);return;
    }
    if(a==3){exportChat();return;}
    if(a==1){
        if(!ensureFolder())return;
        if(live){live->next=0;checkExchange();return;}
        syncdesk::manage(win,cwd,dark);
    }
    if(a==2)importchat::manage(win,cwd,dark);
    if(a==1||a==2||a==4){archived=false;searchQuery.clear();refreshList();update();}
}
void codexExtras(int a){
    if(!server||!ready){info(L"Для управления плагинами и MCP выберите подключённый Codex App Server.");return;}
    if(a==8){
        if(review(L"Перезагрузить MCP?",L"Codex перечитает конфигурацию и сможет запустить настроенные серверы MCP с правами текущего пользователя. Продолжайте только для доверенной конфигурации.",L"Обновить",L"Отмена"))
            srv::control("config/mcpServer/reload",json::object());
        return;
    }
    if(a==9||a==10){
        Query q{a==9?L"Установка плагина":L"Удаление плагина",a==9?L"Укажите имя доверенного плагина из каталога Codex.":L"Укажите точный идентификатор установленного плагина, включая имя каталога.",L""};
        if(!query(q)||q.value.empty())return;
        if(q.value.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-@")!=wstring::npos){info(L"Проверьте имя плагина.");return;}
        if(a==9){
            Query catalog{L"Каталог Codex",L"Укажите точное имя удалённого каталога, как в списке плагинов.",L""};
            if(!query(catalog)||catalog.value.empty())return;
            if(!review(L"Установить плагин в Codex?",L"Плагин может запускать код, обращаться к данным и сети. Устанавливайте только доверенные плагины.\n\n"+q.value+L"\nКаталог · "+catalog.value,L"Установить",L"Отмена"))return;
            srv::control("plugin/install",{{"pluginName",u8(q.value)},{"remoteMarketplaceName",u8(catalog.value)}});
        }else if(review(L"Удалить плагин?",L"Изменения затронут профиль Codex на этом компьютере.\n\n"+q.value,L"Удалить",L"Отмена"))
            srv::control("plugin/uninstall",{{"pluginId",u8(q.value)}});
        return;
    }
    if(a==11){
        if(id.empty()){info(L"Откройте существующий чат Codex.");return;}
        Query q{L"Сервер MCP",L"Введите имя сервера из списка MCP.",L""};
        if(!query(q)||q.value.empty())return;
        Query t{L"Инструмент MCP",L"Укажите имя инструмента для вызова на выбранном сервере.",L""};
        if(!query(t)||t.value.empty())return;
        Query p{L"Параметры MCP",L"Введите объект JSON. Не вставляйте секреты.",L"{}"};
        if(!query(p))return;
        auto params=json::parse(u8(p.value),nullptr,false);
        if(!params.is_object()){info(L"Требуется объект JSON.");return;}
        if(!review(L"Вызвать инструмент MCP?",L"Вызов может отправить данные во внешнюю службу или изменить их. Разрешение проекта CodeDesk не ограничивает MCP.\n\nСервер · "+q.value+L"\nИнструмент · "+t.value+L"\n\n"+wide(params.dump(2)),L"Выполнить",L"Отмена"))return;
        srv::control("mcpServer/tool/call",{{"threadId",id},{"server",u8(q.value)},{"tool",u8(t.value)},{"arguments",params}});
    }
}
}
