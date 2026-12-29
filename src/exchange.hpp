#pragma once
namespace ui {
struct LiveExchange{
    wstring project,path,home;
    string vault;
    syncdesk::detail::Secret pass;
    ULONGLONG next=0;
};
shared_ptr<LiveExchange> live;
bool transferring=false;
void checkBinding(){
    if(live&&(server||live->project!=cwd||live->home!=storage::home())){live.reset();autoExchange=false;}
    autoExchange=bool(live);
}
void bindExchange(){
    if(live){live.reset();autoExchange=false;hint(L"Автообмен остановлен");update();return;}
    if(!ensureFolder())return;
    if(!review(L"Включить автообмен чатами?",
        L"Сейчас откроется выбор папки. Первый обмен пройдёт сразу. Затем каждые три минуты приложение будет проверять изменения истории проекта в этом профиле.\n\nВ папку попадут зашифрованные копии чатов, включая архив и будущие сообщения. Заметки после первого обмена автоматически не передаются. Парольная фраза остаётся в памяти процесса до остановки, смены проекта, профиля или закрытия окна.\n\nОтключить можно в меню синхронизации.",
        L"Продолжить",L"Отмена"))return;
    auto session=make_shared<LiveExchange>();
    session->project=cwd;
    if(!syncdesk::manage(win,cwd,dark,&session->pass,&session->path))return;
    try{
        session->home=storage::home();
        session->vault=syncdesk::detail::fingerprint(syncdesk::detail::read(session->path+L"\\CodeDesk7.sync\\vault.bin",4096));
        session->next=GetTickCount64()+180000;
        live=session;autoExchange=true;hint(L"Автообмен включён");
    }catch(...){info(L"Первый обмен прошёл, но папка недоступна для автоматического обмена.");}
    refreshList();update();
}
void checkExchange(){
    if(!live||transferring||busy||loading||quitting||!due.empty()||!IsWindowEnabled(win)||GetTickCount64()<live->next)return;
    if(server||live->project!=cwd||live->home!=storage::home()){live.reset();autoExchange=false;update();return;}
    if(worker.joinable())worker.join();
    loading=transferring=true;update();hint(L"Синхронизация чатов…");
    try{
        worker=thread([s=live]{
            json ev={{"type","transferResult"},{"ok",false}};
            try{
                auto counts=syncdesk::detail::synchronize(s->project,s->path,s->pass.value,{},s->vault);
                ev={{"type","transferResult"},{"ok",true},{"added",counts.added},{"received",counts.received},{"skipped",counts.skipped}};
            }catch(...){}
            emitEvent(std::move(ev));
        });
    }catch(...){loading=transferring=false;live.reset();autoExchange=false;update();hint(L"Автообмен остановлен");}
}
void finishExchange(const json& ev){
    if(!transferring)return;
    if(worker.joinable())worker.join();
    loading=transferring=false;
    if(!ev.value("ok",false)||!live){
        live.reset();autoExchange=false;hint(L"Автообмен остановлен · проверьте папку");addLog("Автообмен остановлен. Проверьте доступность папки и повторите обмен вручную.");
    }else{
        live->next=GetTickCount64()+180000;
        if(ev.value("received",0))refreshList();
        if(ev.value("received",0)||ev.value("added",0)||ev.value("skipped",0))
            addLog("Автообмен · получено "+to_string(ev.value("received",0))+", добавлено "+to_string(ev.value("added",0))+", пропущено "+to_string(ev.value("skipped",0)));
        hint(normalStatus());
    }
    update();
}
}
