#pragma once
#include "common.hpp"
#include <condition_variable>
#include <chrono>
#include <deque>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <versionhelpers.h>

// Codex app-server v2. One worker owns all protocol state and the stdin
// writer. A second worker drains stdout even while a confirmation is open.
namespace srv {
namespace detail {
struct Handle {
    HANDLE h = nullptr;
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    void reset() {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
        h = nullptr;
    }
    ~Handle() { reset(); }
};

inline const json& field(const json& obj, const char* key) {
    static const json nil;
    auto it = obj.find(key);
    return it == obj.end() ? nil : *it;
}

// Never print raw messages, subprocess stderr, credentials or login errors.
inline std::string diagnostic(const json& e) {
    auto s = str(e, "message");
    if (s.empty()) return "Сервер не сообщил подробностей.";
    std::string lower = s;
    for (auto& ch : lower) if (ch >= 'A' && ch <= 'Z') ch += 'a'-'A';
    for (auto key : {"sk-", "bearer ", "authorization:", "token=", "api_key=",
                     "access_token", "refresh_token", "usercode", "code=", "password=",
                     "auth.openai.com", "chatgpt.com/", "redirect_uri", "state=", "code_challenge"})
        if (lower.find(key) != std::string::npos)
            return "Проверьте авторизацию и конфигурацию Codex. Подробности скрыты.";
    if (s.size() > 1500) return u8(wide(s).substr(0, 750)) + "…";
    return s;
}

// ShellExecute receives only a validated OAuth URL and no extra arguments.
// The app-server, never this process, listens for the local redirect.
inline bool validBrowserUrl(const std::string& url) {
    if (url.size()>8192) return false;
    auto query=url.find('?');
    if (query==std::string::npos || query+1==url.size()) return false;
    auto endpoint=url.substr(0,query);
    if (endpoint!="https://auth.openai.com/oauth/authorize" &&
        endpoint!="https://chatgpt.com/oauth/authorize") return false;
    auto hex=[](char c)->int {
        if (c>='0' && c<='9') return c-'0';
        if (c>='a' && c<='f') return c-'a'+10;
        if (c>='A' && c<='F') return c-'A'+10;
        return -1;
    };
    bool callback=false;
    for (size_t start=query+1; start<url.size();) {
        size_t end=url.find('&',start);
        if (end==std::string::npos) end=url.size();
        auto eq=url.find('=',start);
        if (eq>=end || eq==start) return false;
        auto name=url.substr(start,eq-start);
        if (name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos)
            return false;
        std::string value;
        for (size_t i=eq+1;i<end;++i) {
            unsigned char ch=url[i];
            if (ch=='%') {
                if (i+2>=end || hex(url[i+1])<0 || hex(url[i+2])<0) return false;
                ch=static_cast<unsigned char>(hex(url[i+1])*16+hex(url[i+2]));
                if (ch<32 || ch==127 || ch=='"' || ch=='\\') return false;
                i+=2;
            } else if (!((ch>='a' && ch<='z') || (ch>='A' && ch<='Z') ||
                         (ch>='0' && ch<='9') || ch=='_' || ch=='-' || ch=='.' ||
                         ch=='~' || ch=='+' || ch=='=' || ch==':' || ch=='/')) return false;
            value+=char(ch);
        }
        if (name=="redirect_uri") {
            if (callback) return false;
            auto colon=value.rfind(':');
            auto slash=value.find('/',colon);
            if (slash==std::string::npos || value.substr(slash)!="/auth/callback" ||
                (value.substr(0,colon)!="http://localhost" && value.substr(0,colon)!="http://127.0.0.1"))
                return false;
            auto port=value.substr(colon+1,slash-colon-1);
            if (port.empty() || port.size()>5 || port.find_first_not_of("0123456789")!=std::string::npos ||
                std::stoi(port)<1 || std::stoi(port)>65535) return false;
            callback=true;
        }
        start=end+1;
    }
    return callback;
}

inline std::string displayChanges(const json& changes) {
    std::string result;
    if (changes.is_array()) for (auto& c : changes) {
        const auto& kind = field(c, "kind");
        result += str(kind, "type") + "  " + str(c,"path");
        if (field(kind, "move_path").is_string()) result += " → " + str(kind,"move_path");
        result += "\n" + str(c, "diff") + "\n";
    }
    return result;
}

// Inventory is a local summary. Never display server configuration, paths,
// URLs, submitted arguments, raw metadata, descriptions or error payloads.
inline std::string inventoryName(const json& item) {
    auto label=str(item,"name");
    const std::string hidden="(имя скрыто)";
    if (label.empty() || label.size()>200) return hidden;
    std::string lower=label;
    for (auto& ch:lower) if (ch>='A' && ch<='Z') ch+='a'-'A';
    for (auto fragment:{"sk-", "bearer ", "token=", "password", "eyj", "api_key"})
        if (lower.find(fragment)!=std::string::npos) return hidden;
    auto name=wide(label);
    if (name.empty()) return hidden;
    for (auto ch:name)
        if (!(ch>=L'a' && ch<=L'z') && !(ch>=L'A' && ch<=L'Z') &&
            !(ch>=L'0' && ch<=L'9') && !(ch>=0x0400 && ch<=0x04ff) &&
            std::wstring_view(L" ._-+()").find(ch)==std::wstring_view::npos) return hidden;
    return label;
}
inline std::string mcpStatus(const json& server) {
    auto runtime=str(server,"runtimeStatus"), auth=str(server,"authStatus");
    std::string status;
    if (runtime=="connected") status="подключён";
    else if (runtime=="starting") status="подключается";
    else if (runtime=="notStarted") status="не запущен";
    else if (runtime=="failed") status="ошибка подключения";
    else if (runtime=="cancelled") status="подключение отменено";
    else if (runtime=="disabled") status="отключён";
    else if (runtime=="authenticationRequired") status="требуется вход";
    else status="состояние неизвестно";
    if (auth=="notLoggedIn" && runtime!="authenticationRequired") status+=" · требуется вход";
    if (auth=="oAuth") status+=" · OAuth";
    if (auth=="bearerToken") status+=" · авторизация по токену";
    if (!field(server,"toolsError").is_null()) status+=" · ошибка загрузки инструментов";
    else status+=" · инструментов "+std::to_string(field(server,"tools").size());
    return status;
}
inline json historyItems(const json& turns) {
    json out = json::array();
    for (auto& turn : turns) for (auto& item : field(turn, "items")) {
        auto kind = str(item, "type");
        std::string text;
        if (kind == "agentMessage") text = str(item, "text");
        else if (kind=="exitedReviewMode") {
            text=str(item,"review");
            if (!out.empty() && str(out.back(),"text")==text) continue;
        }
        else if (kind == "userMessage") {
            for (auto& part : field(item, "content")) {
                if (!text.empty()) text += "\n";
                auto input = str(part, "type");
                if (input == "text") text += str(part, "text");
                else if (input == "image" || input == "localImage") text += "[Изображение]";
                else text += str(part, "name", "[Вложение]");
            }
        }
        if (!text.empty()) out.push_back({{"role",kind == "agentMessage" ? "assistant" : "user"},
                                          {"text",std::move(text)}});
    }
    return out;
}

struct Connection {
    struct Message { bool wire; json data; };
    struct Pending { std::string method; json context; ULONGLONG due; };
    std::mutex guard;
    std::condition_variable changed;
    std::deque<Message> queue;
    std::atomic<bool> closing{false}, finished{false}, cancelRequested{false};
    Handle child, job, input, output;
    std::map<int,Pending> waiting;
    std::deque<json> early;
    int serial = 0, lastLists[2] = {};
    bool ready = false, busy = false, writing = false, interruptSent = false;
    bool loginPending = false, cancelLoginPending = false, logoutPending = false;
    std::string current, folder, turn, priorItem, loginId;
    std::set<std::string> streamed;
    std::map<std::string,std::string> patches;

    void post(json e) {
        if (!closing.load()) emitEvent(std::move(e));
    }
    void info(const char* type, const std::string& text) {
        post({{"type",type},{"text",text}});
    }
    void enqueue(bool wire, json data) {
        std::unique_lock<std::mutex> lock(guard);
        if (wire) changed.wait(lock,[&]{return closing || queue.size()<1024;});
        if (closing) return;
        queue.push_back({wire,std::move(data)});
        changed.notify_all();
    }
    void halt() {
        closing = true;
        changed.notify_all();
    }
    static void require(BOOL ok, const char* where) {
        if (!ok) {
            DWORD err = GetLastError();
            throw std::runtime_error(std::string(where)+" (Win32 "+std::to_string(err)+")");
        }
    }
    void launch(const std::wstring& path) {
        if (path.empty() || path.find(L'"') != std::wstring::npos ||
            path.find_first_of(L"\\/") == std::wstring::npos)
            throw std::runtime_error("Укажите полный путь к исполняемому файлу сервера.");
        Handle rd, wr, err, mainThread;
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        require(CreatePipe(&rd.h, &input.h, &sa, 65536), "CreatePipe(stdin)");
        require(CreatePipe(&output.h, &wr.h, &sa, 65536), "CreatePipe(stdout)");
        require(SetHandleInformation(input.h,HANDLE_FLAG_INHERIT,0),"SetHandleInformation");
        require(SetHandleInformation(output.h,HANDLE_FLAG_INHERIT,0),"SetHandleInformation");
        err.h = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ|FILE_SHARE_WRITE,
                            &sa, OPEN_EXISTING, 0, nullptr);
        require(err.h != INVALID_HANDLE_VALUE, "stderr");
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(si);
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = rd.h;
        si.StartupInfo.hStdOutput = wr.h;
        si.StartupInfo.hStdError = err.h;
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
        std::vector<unsigned char> mem(bytes);
        si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(mem.data());
        require(InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&bytes),"Список дескрипторов");
        struct Attributes {
            LPPROC_THREAD_ATTRIBUTE_LIST list;
            ~Attributes(){ DeleteProcThreadAttributeList(list); }
        } cleanup{si.lpAttributeList};
        HANDLE inherit[] = {rd.h,wr.h,err.h};
        require(UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                          inherit,sizeof(inherit),nullptr,nullptr),"Передача каналов");
        // Windows 7 has no nested jobs. Leave the job slot available to the
        // server's own sandbox. The outer job is used only for process cleanup.
        if (IsWindows8OrGreater()) {
            job.h = CreateJobObjectW(nullptr,nullptr);
            require(job.h != nullptr,"CreateJobObject");
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
            lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            require(SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&lim,sizeof(lim)),
                    "SetInformationJobObject");
        }
        auto slash = path.find_last_of(L"\\/");
        auto name = path.substr(slash+1);
        bool standalone = _wcsicmp(name.c_str(),L"codex-app-server.exe")==0;
        std::wstring cmd = L"\"" + path + (standalone ? L"\"" : L"\" app-server") + L" --listen stdio://";
        // An arbitrary project directory must not control DLL or config lookup at startup.
        auto dir = path.substr(0,slash+1);
        PROCESS_INFORMATION pi{};
        require(CreateProcessW(path.c_str(),cmd.data(),nullptr,nullptr,TRUE,
                 EXTENDED_STARTUPINFO_PRESENT|CREATE_SUSPENDED|CREATE_NO_WINDOW,
                 nullptr,dir.c_str(),&si.StartupInfo,&pi),"Не удалось запустить Codex");
        child.h = pi.hProcess;
        mainThread.h = pi.hThread;
        if ((job.h && !AssignProcessToJobObject(job.h,child.h)) || ResumeThread(mainThread.h) == DWORD(-1)) {
            TerminateProcess(child.h,1);
            throw std::runtime_error("Не удалось запустить сервер в отдельной группе процессов Windows.");
        }
    }
    void readLoop() noexcept {
        try {
            char chunk[16384];
            std::string line;
            DWORD n;
            while (!closing && ReadFile(output.h,chunk,sizeof(chunk),&n,nullptr) && n) {
                size_t start = 0;
                for (size_t i=0; i<n; ++i) if (chunk[i]=='\n') {
                    line.append(chunk+start,i-start);
                    start = i+1;
                    if (!line.empty() && line.back()=='\r') line.pop_back();
                    if (!line.empty()) {
                        auto data = json::parse(line,nullptr,false);
                        if (!data.is_object()) throw std::runtime_error("invalid protocol");
                        enqueue(true,std::move(data));
                        line.clear();
                    }
                }
                line.append(chunk+start,n-start);
                if (line.size() > 64*1024*1024) throw std::runtime_error("oversize line");
            }
            if (!closing) enqueue(false,{{"op","eof"}});
        } catch (...) {
            if (!closing) enqueue(false,{{"op","invalid"}});
        }
    }
    void write(const json& value) {
        auto bytes = value.dump() + "\n";
        size_t pos = 0;
        while (pos < bytes.size() && !closing) {
            DWORD n = 0;
            if (!WriteFile(input.h,bytes.data()+pos,DWORD(std::min<size_t>(32768,bytes.size()-pos)),&n,nullptr) || !n)
                throw std::runtime_error("Сервер закрыл канал ввода.");
            pos += n;
        }
    }
    int request(const std::string& method, json params, json context = nullptr) {
        int id = ++serial;
        waiting.emplace(id,Pending{method,std::move(context),GetTickCount64()+90000});
        json rpc={{"id",id},{"method",method}};
        if (!params.is_null()) rpc["params"]=std::move(params);
        write(rpc);
        return id;
    }
    void account() {
        request("account/read",{{"refreshToken",false}});
    }
    void finishLogin() {
        loginPending=false;
        cancelLoginPending=false;
        loginId.clear();
        if (logoutPending) request("account/logout",nullptr);
    }
    void cancelSignIn() {
        if (!loginPending) { info("status","Сейчас нет ожидающего входа."); return; }
        if (cancelLoginPending) return;
        cancelLoginPending=true;
        // A cancellation before the start response must suppress the browser.
        if (!loginId.empty()) request("account/login/cancel",{{"loginId",loginId}},loginId);
    }
    void loginResponse(const json& r, bool browser) {
        if (!loginPending) return;
        loginId=str(r,"loginId");
        if (loginId.empty()) {
            finishLogin();
            info("status","Codex не подтвердил начало входа.");
            return;
        }
        if (cancelLoginPending) {
            request("account/login/cancel",{{"loginId",loginId}},loginId);
            return;
        }
        if (browser && str(r,"type")=="chatgpt" && validBrowserUrl(str(r,"authUrl"))) {
            info("status","Завершите вход в браузере на этом компьютере.");
            post({{"type","browser"},{"url",str(r,"authUrl")}});
            return;
        }
        if (!browser && str(r,"type")=="chatgptDeviceCode") {
            auto url=str(r,"verificationUrl"), code=str(r,"userCode");
            if (url=="https://auth.openai.com/codex/device" && !code.empty() && code.size()<=64 &&
                code.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-")==std::string::npos) {
                post({{"type","login"},{"url",url},{"code",code}});
                return;
            }
        }
        info("status","Не удалось проверить адрес входа OpenAI. Попробуйте другой способ входа.");
        cancelSignIn();
    }
    void list(bool models, json state) {
        json p = {{"limit",100}};
        if (!models) {
            if (!str(state,"cwd").empty()) p["cwd"] = str(state,"cwd");
            p["sourceKinds"] = json::array({"cli","vscode","appServer"});
        }
        if (!str(state,"cursor").empty()) p["cursor"] = str(state,"cursor");
        lastLists[models] = request(models ? "model/list" : "thread/list",p,std::move(state));
    }
    void listResult(int id, bool models, const json& r, json state) {
        if (lastLists[models] != id) return;
        if (!state.contains("items")) state["items"]=json::array();
        auto& items = state["items"];
        for (auto& d : field(r,"data")) {
            auto key = str(d,"id");
            if (models) {
                auto model = str(d,"model",key);
                if (!model.empty() && field(d,"hidden")!=true) items.push_back(model);
            } else if (!key.empty()) {
                auto title = str(d,"name");
                if (title.empty()) title = str(d,"preview");
                if (title.empty()) title = key;
                items.push_back({{"id",key},{"title",std::move(title)}});
            }
        }
        auto next = str(r,"nextCursor");
        if (!next.empty() && next!=str(state,"cursor") && items.size()<1000 && !field(r,"data").empty()) {
            state["cursor"] = next;
            list(models,std::move(state));
            return;
        }
        json event={{"type",models ? "models" : "threads"},{"items",std::move(items)}};
        if (!models) event["cwd"]=str(state,"cwd");
        post(std::move(event));
    }
    void inventoryResult(const std::string& kind, const std::string& text) {
        post({{"type","inventory"},{"kind",kind},{"text",text}});
    }
    void inventoryRequest(json a) {
        auto kind=str(a,"kind"), cwd=str(a,"cwd");
        json params=json::object();
        if (kind=="mcp") {
            params["limit"]=100;
            params["detail"]="toolsAndAuthOnly";
            if (a.contains("cursor")) params["cursor"]=a["cursor"];
            if (a.contains("threadId")) params["threadId"]=a["threadId"];
            else if (!a.contains("cursor") && !current.empty() && folder==cwd)
                params["threadId"]=a["threadId"]=current;
            request("mcpServerStatus/list",std::move(params),std::move(a));
        } else if (kind=="skills" || kind=="plugins") {
            if (!cwd.empty()) params["cwds"]=json::array({cwd});
            request(kind=="skills"?"skills/list":"plugin/list",std::move(params),std::move(a));
        } else inventoryResult(kind,"Неизвестный раздел.");
    }
    void inventoryReply(const json& r, json state) {
        auto kind=str(state,"kind");
        auto& data=field(r,kind=="plugins"?"marketplaces":"data");
        if (!data.is_array()) { inventoryResult(kind,"Сервер не вернул список."); return; }
        std::string lines=str(state,"lines"), more;
        size_t count=state.value("count",size_t(0)), errors=0, installed=0;
        const size_t maxItems=1000;
        if (kind=="skills") {
            for (auto& group:data) {
                errors+=field(group,"errors").size();
                for (auto& skill:field(group,"skills")) {
                    if (count++>=maxItems) break;
                    auto scope=str(skill,"scope");
                    lines+="\n"+inventoryName(skill)+" · "+
                        (scope=="repo"?"проект":scope=="user"?"пользователь":
                         scope=="admin"?"администратор":"система")+
                        (field(skill,"enabled")==false?" · отключён":"");
                }
            }
        } else if (kind=="plugins") {
            errors=field(r,"marketplaceLoadErrors").size();
            for (auto& group:data) for (auto& plugin:field(group,"plugins")) {
                bool local=field(plugin,"installed")==true;
                if (local) ++installed;
                if (count++>=maxItems && !local) continue;
                if (installed>maxItems && local) continue;
                auto label=inventoryName(plugin)+" · "+inventoryName(group);
                auto pid=str(plugin,"id");if(local&&!pid.empty()&&pid.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-@")==std::string::npos)label+=" · "+pid.substr(0,160);
                if (local) lines+="\n"+label+(field(plugin,"enabled")==true?" · включён":" · отключён");
                else more+="\n"+label;
            }
            if (!lines.empty()) lines="Установленные плагины · "+std::to_string(installed)+"\n"+lines;
            if (!more.empty()) lines+=(lines.empty()?"":"\n\n")+std::string("Другие плагины в каталогах\n")+more;
        } else {
            for (auto& server:data) {
                if (count++>=maxItems) break;
                lines+="\n"+inventoryName(server)+" · "+mcpStatus(server);
                const auto& toolList=field(server,"tools");int listed=0;
                if(toolList.is_object())for(auto it=toolList.begin();it!=toolList.end()&&listed<60;++it){
                    auto name=it.key();if(name.size()<=100&&name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.")==std::string::npos){lines+="\n  • "+name;listed++;}
                }
            }
            auto next=str(r,"nextCursor");
            if (!next.empty() && next!=str(state,"cursor") && !data.empty() && count<maxItems) {
                state["lines"]=std::move(lines);
                state["cursor"]=next;
                state["count"]=count;
                inventoryRequest(std::move(state));
                return;
            }
            if (!next.empty()) count=maxItems+1;
        }
        if (lines.empty()) lines=kind=="skills"?"Навыки не найдены.":
                                 kind=="mcp"?"Серверы MCP не найдены.":"Плагины не найдены.";
        else if (lines.front()=='\n') lines.erase(0,1);
        if (errors) lines+="\n\nОшибок загрузки · "+std::to_string(errors);
        if (count>maxItems) lines+="\n\nОткрыта только часть списка.";
        inventoryResult(kind,lines);
    }
    void modifyThread(json a) {
        if (busy) { info("status","Сначала дождитесь окончания текущей операции."); return; }
        auto id=str(a,"id"), op=str(a,"op");
        if (id.empty()) { info("error","Сначала выберите чат."); return; }
        json params={{"threadId",id}};
        if (op=="rename") {
            auto name=str(a,"name");
            if (name.find_first_not_of(" \t\r\n")==std::string::npos ||
                name.find_first_of("\r\n")!=std::string::npos || name.find('\0')!=std::string::npos) {
                info("error","Введите название чата в одну строку."); return;
            }
            params["name"]=name;
        }
        busy=true;
        request(op=="archive"?"thread/archive":"thread/name/set",std::move(params),std::move(a));
    }
    void end(const std::string& error = {}) {
        busy = interruptSent = false;
        cancelRequested = false;
        turn.clear();
        streamed.clear();
        patches.clear();
        priorItem.clear();
        if (error.empty()) post({{"type","done"}});
        else info("error",error);
    }
    void interrupt() {
        if (!busy || interruptSent || turn.empty()) return;
        interruptSent = true;
        request("turn/interrupt",{{"threadId",current},{"turnId",turn}});
        info("status","Остановка…");
    }
    void startTurn(const json& a) {
        if (cancelRequested) { end(); return; }
        if (str(a,"op")=="review") {
            request("review/start",{{"threadId",current},{"target",{{"type","uncommittedChanges"}}},
                                    {"delivery","inline"}});
            return;
        }
        json in = json::array();
        if (!str(a,"text").empty())
            in.push_back({{"type","text"},{"text",str(a,"text")},{"text_elements",json::array()}});
        for (auto& file : field(a,"images")) in.push_back({{"type","localImage"},{"path",file}});
        json policy = {{"type",writing ? "workspaceWrite" : "readOnly"},{"networkAccess",false}};
        if (writing) {
            policy["excludeSlashTmp"] = true;
            policy["excludeTmpdirEnvVar"] = true;
        }
        json params = {{"threadId",current},{"input",std::move(in)},{"cwd",folder},
                       {"approvalPolicy","on-request"},{"approvalsReviewer","user"},
                       {"sandboxPolicy",std::move(policy)}};
        if (!str(a,"model").empty()) params["model"] = str(a,"model");
        request("turn/start",std::move(params));
    }
    void begin(json a) {
        if (busy) { info("status","Сначала дождитесь окончания текущей операции."); return; }
        auto cwd = str(a,"cwd"), id = str(a,"id");
        bool fork=str(a,"op")=="fork";
        if (fork && id.empty()) { info("error","Сначала выберите чат."); return; }
        bool allow = field(a,"write")==true;
        if (cwd.empty()) { info("error","Выберите папку проекта."); return; }
        busy = true;
        if (!id.empty() && current == id && folder == cwd && allow == writing && str(a,"op")=="send") {
            startTurn(a);
            return;
        }
        current.clear();
        folder = cwd;
        writing = allow;
        json params = {{"cwd",cwd},{"sandbox",writing ? "workspace-write" : "read-only"},
                       {"approvalPolicy","on-request"},{"approvalsReviewer","user"}};
        if (!str(a,"model").empty()) params["model"] = str(a,"model");
        if (!id.empty()) params["threadId"] = id;
        request(fork?"thread/fork":id.empty()?"thread/start":"thread/resume",std::move(params),std::move(a));
    }
    void opened(const json& r, const json& a) {
        auto& t = field(r,"thread");
        auto id = str(t,"id");
        bool fork=str(a,"op")=="fork";
        if (id.empty() || (fork ? id==str(a,"id") : !str(a,"id").empty() && id!=str(a,"id"))) {
            end("Сервер вернул неверный идентификатор чата."); return;
        }
        auto& sb = field(r,"sandbox");
        // Resume can restore an older, less restrictive profile. Do not send
        // the prompt until the app-server acknowledges the requested policy.
        if (str(sb,"type") != (writing?"workspaceWrite":"readOnly") ||
            field(sb,"networkAccess")==true || str(r,"approvalPolicy")!="on-request" ||
            str(r,"approvalsReviewer","user")!="user") {
            end("Codex не подтвердил выбранные ограничения доступа. Запрос не отправлен. Проверьте конфигурацию песочницы или выберите режим «Только чтение»."); return;
        }
        current = id;
        if (str(a,"op")=="resume" || fork) {
            busy = false;
            cancelRequested = false;
            post({{"type","history"},{"id",id},{"items",historyItems(field(t,"turns"))}});
        } else {
            post({{"type","thread"},{"id",id}});
            startTurn(a);
        }
    }
    void action(json a) {
        auto op = str(a,"op");
        if (op=="invalid") throw std::runtime_error("Не удалось прочитать ответ Codex по протоколу JSONL.");
        if (op=="eof") {
            DWORD code = 0;
            WaitForSingleObject(child.h,250);
            GetExitCodeProcess(child.h,&code);
            throw std::runtime_error("Codex завершил работу. Проверьте совместимость сборки и путь к серверу. Код "+std::to_string(code));
        }
        if (!ready) { early.push_back(std::move(a)); return; }
        if (op=="models" || op=="threads") list(op=="models",std::move(a));
        else if (op=="login" || op=="browserLogin") {
            if (logoutPending) { info("status","Дождитесь выхода из аккаунта."); return; }
            if (loginPending) { info("status","Вход уже начат. Завершите или отмените его."); return; }
            loginPending = true;
            bool browser=op=="browserLogin";
            info("status",browser?"Получение адреса для входа…":"Запрос кода устройства…");
            request("account/login/start",{{"type",browser?"chatgpt":"chatgptDeviceCode"}},browser);
        } else if (op=="cancelLogin") {
            cancelSignIn();
        } else if (op=="logout") {
            if (logoutPending) return;
            if (busy) { info("status","Завершите текущую операцию перед выходом."); return; }
            logoutPending=true;
            if (loginPending) cancelSignIn();
            else request("account/logout",nullptr);
        } else if (op=="send" || op=="resume" || op=="review" || op=="fork") begin(std::move(a));
        else if (op=="inventory") inventoryRequest(std::move(a));
        else if (op=="control") {
            auto method=str(a,"method");
            if (method=="thread/memory/read"||method=="thread/memoryMode/set"||method=="memory/status"||
                method=="plugin/install"||method=="plugin/uninstall"||method=="mcpServer/tool/call"||method=="config/mcpServer/reload"){
                json params=a.at("params");request(method,std::move(params),{{"op","control"},{"kind",method}});
            }
        }
        else if (op=="rename" || op=="archive") modifyThread(std::move(a));
        else if (op=="cancel") {
            if (busy) interrupt();
            else cancelRequested = false;
        }
    }
    void response(const json& msg) {
        if (!field(msg,"id").is_number_integer()) return;
        int id = msg.at("id").get<int>();
        auto it = waiting.find(id);
        if (it == waiting.end()) return;
        auto pending = std::move(it->second);
        waiting.erase(it);
        auto& method = pending.method;
        auto& r = field(msg,"result");
        if (str(pending.context,"op")=="control"){
            std::string message;
            if(!field(msg,"error").is_null())message="Сервер отклонил запрос. Проверьте конфигурацию, права и версию Codex.";
            else if(method=="thread/memory/read") {
                message=str(r,"summary");if(message.empty())message="Сводка недоступна. Возможно, память выключена или ещё не сформирована.";
            }else if(method=="memory/status"){
                message=field(r,"v2Ready")==true?"Память Codex v2 готова.":"Память Codex v2 пока не готова.";
                if(field(r,"v2ConsolidatedThreads").is_number_unsigned())message+="\nОбработано чатов · "+r.at("v2ConsolidatedThreads").dump();
            }else if(method=="thread/memoryMode/set")message="Выбор режима памяти сохранён сервером.";
            else if(method=="plugin/install")message=field(r,"appsNeedingAuth").empty()?"Плагин установлен.":"Плагин установлен. Потребуется дополнительный вход через Codex.";
            else if(method=="plugin/uninstall")message="Плагин удалён.";
            else if(method=="config/mcpServer/reload")message="Сервер принял запрос на обновление конфигурации MCP.";
            else if(method=="mcpServer/tool/call"){
                message=field(r,"isError")==true?"Ошибка MCP":"Ответ MCP";
                for(auto& part:field(r,"content")){if(str(part,"type")=="text")message+="\n"+str(part,"text");if(message.size()>100000)break;}
                if(!field(r,"structuredContent").is_null()&&message.size()<100000)message+="\n"+r.at("structuredContent").dump(2);
            }
            inventoryResult(method,method+"\n\n"+message.substr(0,100000));return;
        }
        if (str(pending.context,"op")=="inventory") {
            if (!field(msg,"error").is_null())
                inventoryResult(str(pending.context,"kind"),"Не удалось получить список. Проверьте подключение и версию сервера Codex.");
            else inventoryReply(r,std::move(pending.context));
            return;
        }
        if (!field(msg,"error").is_null()) {
            if (method=="initialize") throw std::runtime_error("Сервер отклонил протокол Codex.");
            if (method=="account/login/start") {
                finishLogin();
                info("status",pending.context==true ?
                     "Не удалось начать вход через браузер. Проверьте сеть или используйте код устройства." :
                     "Не удалось получить код. Проверьте доступ к сети и поддержку входа по коду устройства.");
            } else if (method=="account/login/cancel") {
                if (pending.context==loginId) {
                    cancelLoginPending=false;
                    logoutPending=false;
                    info("status","Отмена входа не подтверждена. Повторите отмену или отключите сервер.");
                }
            } else if (method=="account/logout") {
                logoutPending=false;
                info("status","Сервер не подтвердил выход из аккаунта.");
                account();
            } else if (method=="account/read") info("account","Проверить вход");
            else if (method=="turn/interrupt") {
                interruptSent = false;
                info("status","Остановка не подтверждена сервером.");
            } else if (method=="model/list" || method=="thread/list")
                info("log",method+" — "+diagnostic(field(msg,"error")));
            else end(method+" — "+diagnostic(field(msg,"error")));
            return;
        }
        if (method=="initialize") {
            write({{"method","initialized"},{"params",json::object()}});
            ready = true;
            post({{"type","ready"}});
            account();
            while (!early.empty()) {
                auto a = std::move(early.front()); early.pop_front();
                action(std::move(a));
            }
        } else if (method=="account/read") {
            auto& acc = field(r,"account");
            auto type = str(acc,"type");
            if (type=="chatgpt") info("account","ChatGPT");
            else if (type=="apiKey") info("account","API");
            else info("account",type.empty() ? "Войти в ChatGPT" : "Подключено");
        } else if (method=="account/login/start") {
            loginResponse(r,pending.context==true);
        } else if (method=="account/login/cancel") {
            if (loginPending && pending.context==loginId) {
                finishLogin();
                info("status",str(r,"status")=="canceled"?"Вход отменён.":"Попытка входа уже завершена.");
                account();
            }
        } else if (method=="account/logout") {
            logoutPending=false;
            current.clear();
            info("status","Выход из аккаунта выполнен.");
            account();
            list(true,json::object());
        } else if (method=="model/list" || method=="thread/list")
            listResult(id,method=="model/list",r,std::move(pending.context));
        else if (method=="thread/start" || method=="thread/resume" || method=="thread/fork") opened(r,pending.context);
        else if (method=="thread/name/set" || method=="thread/archive") {
            auto changedId=str(pending.context,"id");
            if (method=="thread/archive" && current==changedId) current.clear();
            busy=false;
            cancelRequested=false;
            post({{"type","modified"},{"op",str(pending.context,"op")},{"id",changedId}});
        } else if ((method=="turn/start" || method=="review/start") && busy) {
            if (method=="review/start" && str(r,"reviewThreadId")!=current)
                throw std::runtime_error("Codex не подтвердил проверку в текущем чате.");
            turn = str(field(r,"turn"),"id");
            if (turn.empty()) throw std::runtime_error("Сервер не подтвердил начало запроса.");
            if (cancelRequested) interrupt();
        }
    }
    bool matches(const json& params) const {
        return busy && !current.empty() && current == str(params,"threadId") &&
               !turn.empty() && turn == str(params,"turnId");
    }
    bool ask(const json& p, const std::string& title, const std::string& body) {
        // Never elide the end of a proposed command/patch in a yes/no question.
        if (!matches(p) || !writing || closing || cancelRequested || body.empty() ||
            body.size()>6000 || body.find('\0')!=std::string::npos) return false;
        if (!confirmAction(title,body)) return false;
        return !closing && !cancelRequested;
    }
    void serverRequest(const json& msg) {
        const auto& id = field(msg,"id");
        auto method = str(msg,"method");
        auto& p = field(msg,"params");
        json result;
        if (method=="item/commandExecution/requestApproval" || method=="item/fileChange/requestApproval") {
            std::string body = str(p,"reason");
            if (!body.empty()) body += "\n\n";
            bool command = method=="item/commandExecution/requestApproval";
            bool known = false;
            if (command) {
                auto cmd = str(p,"command");
                known = !cmd.empty();
                body += "Папка: "+str(p,"cwd",folder)+"\nКоманда: "+cmd;
                if (!field(p,"networkApprovalContext").is_null())
                    body += "\nСеть: "+field(p,"networkApprovalContext").dump(2);
            } else {
                auto patch = patches.find(str(p,"itemId"));
                if (patch != patches.end() && !patch->second.empty()) {
                    known = true;
                    body += patch->second;
                }
                // This GUI never grants access for the entire session.
                if (!str(p,"grantRoot").empty()) known = false;
            }
            auto& available = field(p,"availableDecisions");
            if (available.is_array() && std::find(available.begin(),available.end(),"accept")==available.end())
                known = false;
            bool yes = known && ask(p,command ? "Разрешить команду с расширенным доступом один раз?"
                                              : "Разрешить эти изменения один раз?",body);
            result = {{"decision",yes ? "accept" : "decline"}};
            if (!yes) info("log","Расширение доступа отклонено.");
        } else if (method=="item/permissions/requestApproval") {
            auto& rights = field(p,"permissions");
            bool yes = rights.is_object() && !rights.empty() &&
                ask(p,"Разрешить дополнительные права до конца этого запроса?",
                    str(p,"reason")+"\n"+str(p,"cwd",folder)+"\n"+rights.dump(2));
            result = {{"permissions",yes ? rights : json::object()},{"scope","turn"}};
            if (!yes) info("log","Дополнительные права не предоставлены.");
        } else if (method=="mcpServer/elicitation/request") {
            result = {{"action","decline"},{"content",nullptr}};
            info("log","Ввод данных в форму MCP не поддерживается. Запрос отклонён.");
        } else if (method=="item/tool/requestUserInput") {
            result = {{"answers",json::object()}};
            info("log","Интерактивная форма не поддерживается. Уточните задачу в чате.");
        } else if (method=="execCommandApproval" || method=="applyPatchApproval") {
            result = {{"decision","abort"}};
            info("log","Запрос устаревшего протокола отклонён.");
        } else {
            write({{"id",id},{"error",{{"code",-32601},{"message","Unsupported client request"}}}});
            return;
        }
        write({{"id",id},{"result",std::move(result)}});
    }
    void textPart(const std::string& id, const std::string& text) {
        if (text.empty()) return;
        std::string prefix = (!priorItem.empty() && priorItem!=id) ? "\n\n" : "";
        priorItem = id;
        streamed.insert(id);
        info("delta",prefix+text);
    }
    void notification(const json& msg) {
        auto method = str(msg,"method");
        auto& p = field(msg,"params");
        if (method=="account/updated") { account(); return; }
        if (method=="account/login/completed") {
            if (!loginPending || loginId.empty() || loginId!=str(p,"loginId")) return;
            bool canceled=cancelLoginPending;
            finishLogin();
            if (field(p,"success")==true) {
                info("status","Вход выполнен.");
                account();
                list(true,json::object());
            } else info("status",canceled ? "Вход отменён." : "Вход не выполнен. Повторите попытку или выберите другой способ.");
            return;
        }
        if (!busy || current.empty() || current!=str(p,"threadId")) return;
        if (method=="turn/started" || method=="turn/completed") {
            auto& t = field(p,"turn");
            auto tid = str(t,"id");
            if (tid.empty() || (!turn.empty() && tid!=turn)) return;
            if (method=="turn/started") {
                turn = tid;
                if (cancelRequested) interrupt();
                return;
            }
            if (turn.empty()) return;
            if (str(t,"status")=="failed") end(diagnostic(field(t,"error")));
            else {
                if (str(t,"status")=="interrupted") info("log","Выполнение остановлено.");
                end();
            }
            return;
        }
        if (!matches(p)) return;
        auto itemId = str(p,"itemId");
        if (method=="item/agentMessage/delta") textPart(itemId,str(p,"delta"));
        else if (method=="turn/diff/updated") info("diff",str(p,"diff"));
        else if (method=="item/fileChange/patchUpdated")
            patches[itemId] = displayChanges(field(p,"changes"));
        else if (method=="error") {
            info("log",diagnostic(field(p,"error")));
            if (field(p,"willRetry")==true) info("status","Сервер повторяет запрос…");
        } else if (method=="item/started" || method=="item/completed") {
            auto& item = field(p,"item");
            auto kind = str(item,"type"), key = str(item,"id");
            bool done = method=="item/completed";
            if (kind=="agentMessage" && done && !streamed.count(key)) textPart(key,str(item,"text"));
            else if (kind=="exitedReviewMode" && done && streamed.empty()) textPart(key,str(item,"review"));
            else if (kind=="fileChange") {
                auto patch = displayChanges(field(item,"changes"));
                if (!done) patches[key] = std::move(patch);
                else {
                    patches.erase(key);
                    if (!patch.empty()) info("diff",patch);
                    info("log","Изменения файлов · "+str(item,"status"));
                }
            } else if (kind=="commandExecution") {
                if (done) info("log","Команда · "+str(item,"status")+
                    (field(item,"exitCode").is_number_integer()?" · "+field(item,"exitCode").dump():""));
                else info("status","Выполнение команды…");
            } else if (kind=="mcpToolCall" && !done) info("log","MCP · "+str(item,"tool"));
            else if (kind=="webSearch" && !done) info("status","Поиск в интернете…");
            else if (kind=="plan" && done) info("log",str(item,"text"));
        }
    }
    void dispatch(Message msg) {
        auto& data = msg.data;
        if (!msg.wire) action(std::move(data));
        else if (!data.contains("method")) response(data);
        else if (data.contains("id")) serverRequest(data);
        else notification(data);
    }
    void pump() {
        request("initialize",{{"clientInfo",{{"name","win7_native_client"},{"version","0.3.0"}}},{"capabilities",{{"experimentalApi",true}}}});
        while (!closing) {
            {
                std::unique_lock<std::mutex> lock(guard);
                changed.wait_for(lock,std::chrono::milliseconds(500),[&]{return closing || !queue.empty();});
                if (closing) break;
                if (!queue.empty()) {
                    auto msg = std::move(queue.front());
                    queue.pop_front();
                    changed.notify_all();
                    lock.unlock();
                    dispatch(std::move(msg));
                }
            }
            auto now = GetTickCount64();
            for (auto it=waiting.begin();it!=waiting.end();) {
                if (it->second.due>now) {++it; continue;}
                auto m = it->second.method;
                if (str(it->second.context,"op")=="control") {inventoryResult(m,"Сервер не подтвердил операцию. Проверьте её состояние перед повтором.");it=waiting.erase(it);continue;}
                if (str(it->second.context,"op")=="inventory") {
                    inventoryResult(str(it->second.context,"kind"),"Истекло время ожидания списка.");
                    it=waiting.erase(it);
                    continue;
                }
                if (m=="initialize" || m=="thread/start" || m=="thread/resume" ||
                    m=="thread/fork" || m=="thread/name/set" || m=="thread/archive" || m=="review/start" ||
                    m=="turn/start" || m=="turn/interrupt")
                    throw std::runtime_error("Истекло время ожидания Codex · "+m);
                if (m=="account/login/start" || m=="account/login/cancel" || m=="account/logout")
                    throw std::runtime_error("Истекло время ожидания ответа о входе. Подключите Codex заново.");
                info("log","Нет ответа на "+m);
                it=waiting.erase(it);
            }
        }
    }
    void run(const std::wstring& path) noexcept {
        std::thread reader;
        try {
            if (!closing) {
                launch(path);
                reader = std::thread([this]{readLoop();});
                pump();
            }
        } catch (const std::runtime_error& e) {
            post({{"type","offline"}});
            info("error",e.what());
        } catch (...) {
            post({{"type","offline"}});
            info("error","Ошибка обмена данными с Codex. Проверьте версию app-server.");
        }
        halt();
        input.reset();
        if (child.h && WaitForSingleObject(child.h,1200)==WAIT_TIMEOUT && !job.h)
            TerminateProcess(child.h,1);
        job.reset();
        if (reader.joinable()) reader.join();
        output.reset();
        child.reset();
        finished = true;
    }
};

// All calls below come from the UI thread. The receiver never waits on the
// worker while a modal approval may be running on that same UI thread.
inline std::shared_ptr<Connection> active;
inline void push(json data) {
    if (!active || active->closing) {
        emitEvent({{"type","error"},{"text","Сервер Codex не запущен. Подключите его заново."}});
        return;
    }
    active->enqueue(false,std::move(data));
}
} // namespace detail

inline void stop() {
    auto old = std::move(detail::active);
    if (old) old->halt();
}
inline void start(const std::wstring& exePath) {
    stop();
    try {
        auto c = std::make_shared<detail::Connection>();
        detail::active = c;
        std::thread([c,exePath]{ c->run(exePath); }).detach();
    } catch (...) {
        stop();
        emitEvent({{"type","offline"}});
        emitEvent({{"type","error"},{"text","Не удалось создать поток для Codex."}});
    }
}
inline void send(const std::string& cwd, const std::string& model, const std::string& text,
                 const std::string& resumeId, bool allowWrite, const std::vector<std::string>& images) {
    detail::push({{"op","send"},{"cwd",cwd},{"model",model},{"text",text},
                  {"id",resumeId},{"write",allowWrite},{"images",images}});
}
inline void cancel() {
    if (!detail::active || detail::active->closing) return;
    detail::active->cancelRequested = true;
    detail::push({{"op","cancel"}});
}
inline void login() { detail::push({{"op","login"}}); }
inline void browserLogin() { detail::push({{"op","browserLogin"}}); }
inline void cancelLogin() { detail::push({{"op","cancelLogin"}}); }
inline void logout() { detail::push({{"op","logout"}}); }
inline bool validBrowserUrl(const std::string& url) { return detail::validBrowserUrl(url); }
inline void listThreads(const std::string& cwd) { detail::push({{"op","threads"},{"cwd",cwd}}); }
inline void resume(const std::string& id, const std::string& cwd, bool allowWrite) {
    detail::push({{"op","resume"},{"id",id},{"cwd",cwd},{"write",allowWrite}});
}
inline void listModels() { detail::push({{"op","models"}}); }
inline void renameThread(const std::string& id,const std::string& name) {
    detail::push({{"op","rename"},{"id",id},{"name",name}});
}
inline void archiveThread(const std::string& id) {
    detail::push({{"op","archive"},{"id",id}});
}
inline void forkThread(const std::string& id,const std::string& cwd,bool allowWrite) {
    detail::push({{"op","fork"},{"id",id},{"cwd",cwd},{"write",allowWrite}});
}
inline void control(const std::string& method,json params){detail::push({{"op","control"},{"method",method},{"params",std::move(params)}});}
inline void inventory(const std::string& kind,const std::string& cwd) {
    detail::push({{"op","inventory"},{"kind",kind},{"cwd",cwd}});
}
inline void review(const std::string& id,const std::string& cwd) {
    detail::push({{"op","review"},{"id",id},{"cwd",cwd},{"write",false}});
}
} // namespace srv
