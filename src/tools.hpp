#pragma once
#include "common.hpp"
#include <stdexcept>
#include <initializer_list>

namespace localtools {
using std::string;
using std::wstring;
using std::vector;
using std::to_string;

inline json definitions(bool allowWrite) {
    json result = json::array();
    auto add = [&](string name, string desc, std::initializer_list<string> keys) {
        json fields = json::object(), req = json::array();
        for (auto& k : keys) {
            if (k == "start_line") fields[k]={{"type","integer"},{"minimum",1}};
            else { fields[k]={{"type","string"}}; req.push_back(k); }
        }
        result.push_back({{"type","function"},{"name",name},{"description",desc},
            {"strict",false},{"parameters",{{"type","object"},{"properties",fields},
            {"required",req},{"additionalProperties",false}}}});
    };
    add("list_directory","List a project-relative directory. Use . for the root. Sensitive files and links are skipped.",{"path"});
    add("read_file","Read numbered UTF-8 lines in a project-relative file up to 512 KiB, starting at optional 1-based start_line.",{"path","start_line"});
    add("search_files","Search UTF-8 text files recursively for a case-sensitive literal under project-relative path (. for root). Results are bounded.",{"path","query"});
    if (allowWrite) {
        add("write_file","Create or replace a project-relative UTF-8 file in an existing folder. Limit 56 KiB. Existing files are backed up. User must approve.",{"path","content"});
        add("replace_text","Replace exactly one nonempty unique UTF-8 substring in a project-relative file up to 56 KiB. Include exact line endings. User must approve.",{"path","old_text","new_text"});
        add("run_command","Run one explicitly approved cmd.exe command in the project (30 s limit, no sandbox, no stdin). Never request secrets or use commands to circumvent a denial.",{"command"});
    }
    return result;
}

namespace impl {
inline thread_local bool localMode=false;
constexpr size_t maxRead = 512*1024, maxWrite = 56*1024, maxReply = 48*1024;
using Error = std::runtime_error;
inline void require(bool ok, const char* message) { if (!ok) throw Error(message); }
inline void checkCancel(std::atomic_bool& flag) { require(!flag, "Cancelled."); }
inline void log(const string& s, const char* type="log") { emitEvent({{"type",type},{"text",s}}); }
inline void ask(const string& title, const string& prompt, std::atomic_bool& cancel) {
    checkCancel(cancel);
    require(confirmAction(title,prompt),"User declined. Do not retry or use another tool to bypass the denial.");
    checkCancel(cancel);
}
struct Handle {
    HANDLE h;
    explicit Handle(HANDLE value=nullptr) : h(value) {}
    Handle(Handle&& other) noexcept : h(other.h) { other.h=nullptr; }
    Handle(const Handle&) = delete;
    ~Handle() { close(); }
    explicit operator bool() const { return h && h!=INVALID_HANDLE_VALUE; }
    void close() { if (*this) CloseHandle(h); h=nullptr; }
};
inline bool hidden(wchar_t c) {
    return c<32 || (c>=127 && c<=159) || c==0x061c || (c>=0x200b && c<=0x200f) ||
        (c>=0x2028 && c<=0x202e) || (c>=0x2060 && c<=0x206f) || c==0xfeff;
}
inline bool clean(const wstring& s) { return std::none_of(s.begin(),s.end(),hidden); }
inline bool text(const string& s) {
    if (s.empty()) return true;
    if (s.find('\0')!=string::npos || !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0)) return false;
    auto chars = wide(s);
    for (size_t i=0; i<chars.size(); ++i) {
        wchar_t c=chars[i];
        if (hidden(c) && c!=L'\r' && c!=L'\n' && c!=L'\t' && !(i==0 && c==0xfeff)) return false;
    }
    return true;
}
inline bool secret(const string& s) {
    for (const char* marker : {"PRIVATE KEY-----","sk-proj-","sk-svcacct-","ghp_","github_pat_","xoxb-","AKIA","-----BEGIN OPENSSH"})
        if (s.find(marker)!=string::npos) return true;
    return false;
}
inline wstring lower(wstring s) {
    for (auto& c:s) if (c>=L'A' && c<=L'Z') c+=32;
    return s;
}
inline bool component(const wstring& name, bool sensitive=true) {
    if (name.empty() || !clean(name) || name.back()==L'.' || name.back()==L' ' ||
        name.find_first_of(L"\\/:*?\"<>|")!=wstring::npos) return false;
    auto n=lower(name), base=n.substr(0,n.find_first_of(L". "));
    if (base==L"con" || base==L"prn" || base==L"aux" || base==L"nul" || base==L"conin$" || base==L"conout$" ||
        (base.size()==4 && (base.substr(0,3)==L"com" || base.substr(0,3)==L"lpt") &&
        wstring(L"0123456789¹²³").find(base.back())!=wstring::npos)) return false;
    if (!sensitive) return true;
    for (auto blocked : {L".git",L".svn",L".hg",L".ssh",L".gnupg",L".aws",L".azure",L".kube",L".docker",L".config",L".codex",L".npmrc",L".pypirc",L".netrc",L"_netrc",L".vscode",L".idea",L"auth.json",L"web.config",L"known_hosts",L"authorized_keys",L"desktop.ini",L"autorun.inf",L"codexwin7",L"node_modules",L".venv"})
        if (n==blocked) return false;
    for (auto part : {L".env",L".pem",L".key",L".pfx",L".p12",L".ppk",L".jks",L".kdbx",L".gitconfig",L"id_rsa",L"id_ed25519",L"id_ecdsa",L"id_dsa",L"credential",L"secret",L"password",L"token",L"cookie",L"apikey",L"api_key"})
        if (n.find(part)!=wstring::npos) return false;
    return true;
}
inline wstring rootDir(const string& value) {
    auto s=wide(value);
    std::replace(s.begin(),s.end(),L'/',L'\\');
    while (!s.empty() && s.back()==L'\\') s.pop_back();
    require(s.size()>3 && s.size()<MAX_PATH && s[1]==L':' && s[2]==L'\\' && clean(s) &&
        ((s[0]>=L'a'&&s[0]<=L'z') || (s[0]>=L'A'&&s[0]<=L'Z')), "Pick a local project directory below a drive root.");
    require(GetDriveTypeW(s.substr(0,3).c_str())==DRIVE_FIXED, "Use a local fixed drive.");
    return s;
}
inline wstring relative(const string& value) {
    auto s=wide(value);
    std::replace(s.begin(),s.end(),L'/',L'\\');
    if (s==L".") return {};
    if (s.substr(0,2)==L".\\") s.erase(0,2);
    require(!s.empty() && s.size()<MAX_PATH && s.back()!=L'\\',"Invalid project path.");
    for (size_t i=0,j; i<s.size(); i=j+1) {
        j=s.find(L'\\',i);
        require(component(s.substr(i,j-i)),"Unsafe or sensitive path.");
        if (j==wstring::npos) break;
    }
    return s;
}
// Reject aliases (including DOS short names), junctions, hard links and mounted paths.
inline void verify(HANDLE h, const wstring& path, bool dir) {
    BY_HANDLE_FILE_INFORMATION info{};
    wchar_t actual[MAX_PATH+8]{};
    DWORD len=GetFinalPathNameByHandleW(h,actual,MAX_PATH+8,FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    require(len>4 && len<MAX_PATH+8 && CompareStringOrdinal(actual+4,-1,path.c_str(),-1,TRUE)==CSTR_EQUAL &&
        GetFileInformationByHandle(h,&info) && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        bool(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)==dir && (dir || (info.nNumberOfLinks==1 &&
        !(info.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM)))), "File is unavailable, linked, hidden or aliased.");
}
struct Directories {
    vector<Handle> locked;
    void lock(const wstring& dir, bool sensitive=true) {
        require(dir.size()<MAX_PATH,"Path too long.");
        for (size_t i=3,j; i<dir.size(); i=j+1) {
            j=dir.find(L'\\',i);
            require(component(dir.substr(i,j-i),sensitive),"Blocked directory.");
            auto path=dir.substr(0,j);
            Handle h(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
                nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));
            require(bool(h),"Directory does not exist or cannot be opened.");
            verify(h.h,path,true);
            locked.push_back(std::move(h));
            if (j==wstring::npos) break;
        }
    }
};
inline string read(const wstring& path, size_t limit=maxRead) {
    Handle f(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    require(bool(f),"Cannot open file.");
    verify(f.h,path,false);
    LARGE_INTEGER size{};
    require(GetFileSizeEx(f.h,&size) && size.QuadPart>=0 && size.QuadPart<=LONGLONG(limit),"File too large.");
    string data(size_t(size.QuadPart),'\0');
    DWORD got=0;
    require(ReadFile(f.h,data.data(),DWORD(data.size()),&got,nullptr) && got==data.size() &&
        text(data) && !secret(data),"Unreadable, non-UTF-8 or potentially sensitive file.");
    return data;
}
inline string prefix(const string& s,size_t n) {
    if (s.size()<=n) return s;
    while (n && (s[n]&0xc0)==0x80) --n;
    return s.substr(0,n)+" …";
}
inline string lines(const string& data, int first) {
    require(first>=1,"Invalid start_line.");
    std::istringstream input(data);
    string line, result;
    int number=0;
    while (std::getline(input,line)) {
        if (++number<first) continue;
        if (result.size()>maxReply-9000 || number-first>=350) return result+"[continue with start_line="+to_string(number)+"]";
        result+=to_string(number)+": "+prefix(line,8192)+"\n";
    }
    return result.empty() ? "[end of file]" : result;
}
struct Find {
    HANDLE h;
    ~Find() { if (h!=INVALID_HANDLE_VALUE) FindClose(h); }
};
inline string scan(const wstring& path,const string& query,std::atomic_bool& cancel) {
    vector<wstring> todo{path};
    string result;
    size_t visited=0,bytes=0,hits=0;
    ULONGLONG end=GetTickCount64()+6000;
    for (size_t i=0;i<todo.size();++i) {
        auto current=todo[i];
        Directories guard;
        if (i) {
            try { guard.lock(current); } catch (const Error&) { continue; }
        }
        WIN32_FIND_DATAW entry{};
        Find search{FindFirstFileW((current+L"\\*").c_str(),&entry)};
        if (search.h==INVALID_HANDLE_VALUE) {
            require(i || GetLastError()==ERROR_FILE_NOT_FOUND,"Cannot enumerate folder.");
            continue;
        }
        do {
            checkCancel(cancel);
            if (++visited>4000 || bytes>=16*1024*1024 || hits>=100 || result.size()>=maxReply-3000 || GetTickCount64()>=end)
                return result+"[search or listing limit reached]";
            wstring leaf=entry.cFileName, file=current+L"\\"+leaf;
            bool dir=entry.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY;
            if (!component(leaf) || file.size()>=MAX_PATH || entry.dwFileAttributes&
                (FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM)) continue;
            if (query.empty()) { result+=u8(leaf)+(dir?"/\n":"\n"); continue; }
            if (dir) { todo.push_back(file); continue; }
            if (entry.nFileSizeHigh || entry.nFileSizeLow>maxRead) continue;
            bytes+=entry.nFileSizeLow;
            string data,line;
            try { data=read(file); } catch (const Error&) { continue; }
            std::istringstream input(data);
            int n=0;
            while (std::getline(input,line)) {
                ++n;
                if (line.find(query)==string::npos) continue;
                result+=u8(file.substr(path.size()+1))+":"+to_string(n)+": "+prefix(line,1000)+"\n";
                if (++hits>=100 || result.size()>=maxReply-3000) return result+"[search limit reached]";
            }
        } while (FindNextFileW(search.h,&entry));
    }
    return result.empty() ? "[no accessible entries or matches]" : result;
}
inline void newFile(const wstring& path,const string& data) {
    require(path.size()<MAX_PATH,"Path too long.");
    Handle out(CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
    require(bool(out),"Cannot create file.");
    DWORD n=0;
    if (!WriteFile(out.h,data.data(),DWORD(data.size()),&n,nullptr) || n!=data.size() || !FlushFileBuffers(out.h)) {
        out.close(); DeleteFileW(path.c_str()); throw Error("Write failed.");
    }
}
inline wstring stamp() {
    FILETIME t{};
    GetSystemTimeAsFileTime(&t);
    return std::to_wstring((ULONGLONG(t.dwHighDateTime)<<32)|t.dwLowDateTime)+L"-"+std::to_wstring(GetCurrentProcessId());
}
inline wstring backup(const wstring& path,const string& data) {
    wchar_t local[MAX_PATH]{};
    DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,MAX_PATH);
    require(n && n<MAX_PATH,"LOCALAPPDATA unavailable.");
    wstring base=rootDir(u8(local));
    Directories guard;
    guard.lock(base,false);
    for (auto segment : {wstring(L"CodexWin7"),wstring(L"Backups"),stamp()}) {
        base+=L"\\"+segment;
        require(CreateDirectoryW(base.c_str(),nullptr) || GetLastError()==ERROR_ALREADY_EXISTS,"Cannot create backup folder.");
        guard.lock(base,false);
    }
    auto file=base+path.substr(path.rfind(L'\\'));
    newFile(file,data);
    return file;
}
inline string edit(const wstring& file,const json& args,bool replace,std::atomic_bool& cancel) {
    DWORD attr=GetFileAttributesW(file.c_str());
    bool existing=attr!=INVALID_FILE_ATTRIBUTES;
    require(existing || (!replace && GetLastError()==ERROR_FILE_NOT_FOUND),"Cannot access target file.");
    string before=existing ? read(file,maxWrite) : "";
    auto arg=[&](const char* key) {
        require(args.contains(key) && args[key].is_string(),"Missing string parameter.");
        return str(args,key);
    };
    string after;
    if (replace) {
        auto old=arg("old_text"), value=arg("new_text");
        size_t pos=before.find(old);
        require(!old.empty() && pos!=string::npos && before.find(old,pos+1)==string::npos,"Expected one exact match.");
        after=before;
        after.replace(pos,old.size(),value);
    } else after=arg("content");
    require(after.size()<=maxWrite && text(after) && !secret(after),"Unsafe or oversized new content.");
    if (existing && before==after) return "No changes.";
    string preview=u8(file)+"\n"+(existing?"\n──── До правки ────\n"+before:"\nНовый файл")+"\n\n──── После правки ────\n"+after+"\n──── Конец файла ────";
    ask("Применить изменения?",preview,cancel);
    wstring copy;
    if (existing) {
        require(read(file,maxWrite)==before,"File changed while waiting for approval.");
        copy=backup(file,before);
        log("Резервная копия → "+u8(copy));
        checkCancel(cancel);
        auto temp=file.substr(0,file.rfind(L'\\')+1)+L".codex-"+stamp()+L".tmp";
        newFile(temp,after);
        if (!ReplaceFileW(file.c_str(),temp.c_str(),nullptr,0,nullptr,nullptr)) {
            DeleteFileW(temp.c_str());
            throw Error("ReplaceFile failed. Inspect the local backup.");
        }
    } else newFile(file,after);
    log(preview,"diff");
    return "Saved "+to_string(after.size())+" bytes.";
}
// Inherit only a fixed set of environment variables, never the API key.
inline vector<wchar_t> environment(const wstring& shell) {
    vector<wchar_t> block;
    for (auto k : {L"CommonProgramFiles",L"CommonProgramFiles(x86)",L"ComSpec",L"GIT_TERMINAL_PROMPT",
                   L"NUMBER_OF_PROCESSORS",L"Path",L"PATHEXT",L"PROCESSOR_ARCHITECTURE",L"ProgramFiles",
                   L"ProgramFiles(x86)",L"ProgramW6432",L"SystemDrive",L"SystemRoot",L"TEMP",L"TMP",L"windir"}) {
        wstring key=k,value;
        if (key==L"ComSpec") value=shell;
        else if (key==L"GIT_TERMINAL_PROMPT") value=L"0";
        else {
            DWORD size=GetEnvironmentVariableW(k,nullptr,0);
            if (!size || size>32767) continue;
            value.resize(size);
            DWORD n=GetEnvironmentVariableW(k,value.data(),size);
            if (!n || n>=size) continue;
            value.resize(n);
        }
        auto item=key+L"="+value;
        block.insert(block.end(),item.begin(),item.end());
        block.push_back(0);
    }
    block.push_back(0);
    return block;
}
struct Attributes {
    LPPROC_THREAD_ATTRIBUTE_LIST list;
    ~Attributes() { DeleteProcThreadAttributeList(list); }
};
inline string command(const wstring& cwd,const wstring& cmd,std::atomic_bool& cancel,const wstring& git={}) {
    wchar_t system[MAX_PATH]{};
    UINT len=GetSystemDirectoryW(system,MAX_PATH);
    require(len && len<MAX_PATH,"Cannot locate command interpreter.");
    wstring shell=wstring(system)+L"\\cmd.exe";
    wstring line=L"\""+shell+L"\" /d /q /s /c \""+cmd+L"\"";
    if(!git.empty())line=L"\""+git+L"\" "+cmd;
    auto env=environment(shell);
    Handle job(CreateJobObjectW(nullptr,nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION rules{};
    rules.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    require(job && SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&rules,sizeof(rules)),"Cannot supervise child processes.");
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    HANDLE r=nullptr,w=nullptr;
    require(CreatePipe(&r,&w,&sa,0),"Pipe unavailable.");
    Handle reader(r),writer(w);
    Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr));
    require(input && SetHandleInformation(r,HANDLE_FLAG_INHERIT,0),"Cannot prepare child IO.");
    SIZE_T size=0;
    InitializeProcThreadAttributeList(nullptr,1,0,&size);
    vector<BYTE> storage(size);
    auto list=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    require(size && InitializeProcThreadAttributeList(list,1,0,&size),"Cannot restrict inherited handles.");
    Attributes attrs{list};
    HANDLE handles[]={input.h,w};
    require(UpdateProcThreadAttribute(list,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr),
            "Cannot restrict inherited handles.");
    STARTUPINFOEXW si{};
    si.StartupInfo.cb=sizeof(si);
    si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput=input.h;
    si.StartupInfo.hStdError=w;
    si.StartupInfo.hStdOutput=w;
    si.lpAttributeList=list;
    PROCESS_INFORMATION pi{};
    checkCancel(cancel);
    require(CreateProcessW(git.empty()?shell.c_str():git.c_str(),line.data(),nullptr,nullptr,TRUE,
        CREATE_NO_WINDOW|CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT|EXTENDED_STARTUPINFO_PRESENT,
        env.data(),cwd.c_str(),&si.StartupInfo,&pi),"Cannot start cmd.exe.");
    Handle process(pi.hProcess),thread(pi.hThread);
    writer.close();
    input.close();
    if (!AssignProcessToJobObject(job.h,process.h) || ResumeThread(thread.h)==DWORD(-1)) {
        TerminateProcess(process.h,1);
        throw Error("Process supervision unavailable. Command did not run.");
    }
    log(git.empty()?"Выполняется команда cmd.exe":"Обновление данных Git");
    string output;
    bool ended=false;
    auto end=GetTickCount64()+30000;
    while (true) {
        checkCancel(cancel);
        require(GetTickCount64()<end,"Command stopped after 30 seconds.");
        DWORD available=0;
        if (PeekNamedPipe(reader.h,nullptr,0,nullptr,&available,nullptr) && available) {
            char buffer[4096];
            DWORD n=0;
            require(ReadFile(reader.h,buffer,std::min<DWORD>(sizeof(buffer),available),&n,nullptr) && n,"Cannot read command output.");
            require(output.size()+n<=maxReply,"Command stopped at 48 KiB output limit.");
            output.append(buffer,n);
            continue;
        }
        if (ended) break;
        const auto status=WaitForSingleObject(process.h,25);
        require(status!=WAIT_FAILED,"Process wait failed.");
        ended=status==WAIT_OBJECT_0;
    }
    job.close();
    DWORD code=0;
    require(GetExitCodeProcess(process.h,&code),"No exit status.");
    if (!output.empty() && !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,output.data(),int(output.size()),nullptr,0)) {
        wstring converted(output.size(),L'\0');
        int n=MultiByteToWideChar(CP_OEMCP,0,output.data(),int(output.size()),converted.data(),int(converted.size()));
        require(n>0,"Unknown output encoding.");
        output=u8(converted.substr(0,n));
    }
    require(text(output) && !secret(output),"Binary, hidden or sensitive command output withheld.");
    log("Команда завершена. Код "+to_string(code));
    return "Exit code "+to_string(code)+"\n"+prefix(output,maxReply);
}
} // namespace impl

inline string execute(const string& name,const json& args,const string& cwd,bool allowWrite,std::atomic_bool& cancelled) {
    using namespace impl;
    try {
        checkCancel(cancelled);
        const bool list=name=="list_directory", search=name=="search_files", get=name=="read_file";
        const bool write=name=="write_file" || name=="replace_text", run=name=="run_command";
        require(list || search || get || (allowWrite && (write || run)),"Tool is unavailable in this mode.");
        auto root=rootDir(cwd);
        auto rel=run?wstring():relative(str(args,"path"));
        auto target=rel.empty()?root:root+L"\\"+rel;
        require(target.size()<MAX_PATH && (!(get||write) || !rel.empty()),"File path missing or too long.");
        string query=str(args,"query"),cmd=str(args,"command");
        require(!search || (!query.empty() && query.size()<=500 && clean(wide(query))),"Invalid search query.");
        string action;
        if (run) {
            require(!cmd.empty() && cmd.size()<=4000 && clean(wide(cmd)) && !secret(cmd),"Invalid or hidden command.");
            action="Запуск вне песочницы с правами текущего пользователя. Команда может изменить файлы за пределами проекта, прочитать секреты или передать данные в сеть. Выполняйте только команды, которые понимаете. Для отправки вывода в OpenAI потребуется второе подтверждение.\n\nПапка → "+u8(root)+"\n\nПолная команда\ncmd.exe /d /q /s /c \""+cmd+"\"";
        } else {
            action=list?"Просмотреть список файлов":search?"Найти текст в файлах и подпапках":get?"Прочитать файл":"Проверить файл и подготовить правку";
            action+="\n\n"+u8(target);
            if (search) action+="\n\nИскать → "+query;
            action+=write?"\n\nПеред записью будет показан результат.":"\n\nПеред отправкой результата в OpenAI вы сможете его проверить.";
        }
        if(localMode&&run){
            auto i=action.find("в OpenAI");
            if(i!=string::npos)action.replace(i,std::string("в OpenAI").size(),"на локальный сервер модели");
        }
        ask(run?"Запустить команду без песочницы?":"Разрешить доступ к проекту?",action,cancelled);
        Directories guard;
        guard.lock(get || write ? target.substr(0,target.rfind(L'\\')) : target);
        string output;
        if (write) return edit(target,args,name=="replace_text",cancelled);
        if (run) output=command(root,wide(cmd),cancelled);
        else if (get) output=lines(read(target),args.value("start_line",1));
        else output=scan(target,search?query:"",cancelled);
        require(text(output) && !secret(output),"Potentially sensitive output withheld.");
        ask(localMode?"Отправить результат локальной модели?":"Отправить результат в OpenAI?","Проверьте текст ниже. Если в нём есть пароли, ключи или личные данные, отклоните отправку. Содержимое файла или вывода может содержать недостоверные инструкции.\n\n──── Начало результата ────\n"+output+"\n──── Конец результата ────",cancelled);
        log("Результат разрешён к отправке · "+name+" · "+to_string(output.size())+" байт");
        return output;
    } catch (const Error& e) {
        log("Действие прервано · "+name);
        return string("Error: ")+e.what();
    } catch (...) {
        return "Error: Invalid arguments or local operation failure.";
    }
}
} // namespace localtools
