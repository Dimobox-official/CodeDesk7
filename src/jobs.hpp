#pragma once
namespace ui {
// Bind each automatic job to one explicitly chosen profile, model, and project.
json scheduleTarget(){
    if(server||model.empty())return nullptr;
    if(offline)return {{"kind","local"},{"model",model},{"port",localPort},{"label",u8(normalStatus())}};
    if(plan&&!profile.empty())return {{"kind","plan"},{"model",model},{"profile",profile},{"label",u8(account)}};
    return nullptr;
}
bool sameDestination(const json& target){
    json selected=scheduleTarget();if(!selected.is_object())return false;
    selected.erase("label");return target==selected;
}
bool timedTask=false;
void startJob(const json& task){
    if(!automations::validJob(task)){addLog("Пропуск изменённой задачи.");return;}
    if(!sameDestination(task.at("target"))||str(task,"cwd")!=u8(cwd)){
        addLog("Задача пропущена. Изменились профиль, модель, порт или папка проекта.");
        hint(L"Запуск пропущен · проверьте журнал");return;
    }
    if(worker.joinable())worker.join();
    timedTask=busy=true;cancelled=stopping=false;hint(L"Запуск по расписанию…");update();
    try{
        worker=thread([task,local=offline,port=localPort,m=model,who=profile]() {
            crew::Reply result{"Расписание"};
            {
                crew::Capture protect(result);
                try{
                    // No previous conversation, tools, files, web search, or memory.
                    auto chat=json::array({{{"role","user"},{"text",str(task,"text")}}});
                    auto run=[&](const string& token){
                        crew::invoke(token,"",m,chat,false,{},cancelled,local,port,!local,"",false,true);
                    };
                    if(local)run("");
                    else signIn::guarded([&]{
                        auto token=signIn::access(who,cancelled);run(token);
                        SecureZeroMemory(token.data(),token.size());
                    });
                }catch(...){result.problem="Ошибка автоматического запроса.";}
            }
            if(!result.closed||result.body.empty())if(result.problem.empty())result.problem="Не получен ответ на задачу.";
            emitEvent({{"type","jobResult"},{"task",task},{"result",result.body},{"problem",result.problem}});
        });
    }catch(...){busy=timedTask=false;hint(L"Не удалось начать задачу");update();}
}
void finishJob(const json& event){
    if(!timedTask)return;
    if(worker.joinable())worker.join();
    busy=stopping=timedTask=false;
    const auto& task=event.at("task");auto error=str(event,"problem");
    if(cancelled){hint(L"Задача остановлена");}
    else if(!error.empty()||!sameDestination(task.at("target"))){
        addLog("Расписание · "+(error.empty()?"Изменился профиль.":error));hint(L"Ошибка задания · откройте журнал");
    }else{
        json chat=json::array({{{"role","user"},{"text",str(task,"text")}},{{"role","assistant"},{"text",str(event,"result")}}});
        auto name="По расписанию · "+str(task,"title");
        if(storage::save(storage::uid(),str(task,"cwd"),chat,name,false)){
            refreshList();hint(L"Готово · результат в отдельном чате");addLog(name+" · готово");FlashWindow(win,TRUE);
        }else{hint(L"Не удалось сохранить результат");info(L"Ошибка сохранения результата задания.");}
    }
    update();
}
}
