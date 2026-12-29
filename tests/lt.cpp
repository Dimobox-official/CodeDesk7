#include "../src/tools.hpp"
#include <iostream>
std::atomic_bool cancelled{false};
std::string status;
int asks=0, events=0, deny=0;
void emitEvent(json j) { events++; }
bool confirmAction(const std::string&,const std::string& msg) { if (msg.empty()) std::abort(); return (++asks!=deny); }
void check(bool valid,const char* what) {
    std::cout<<(valid?"  ok ":"FAIL ")<<what<<std::endl;
    if (!valid) { std::cout<<"result "<<status<<" asks "<<asks<<std::endl; std::exit(1); }
}
int main() {
    using namespace localtools;
    auto root=exeDir()+L"\\lt-"+impl::stamp();
    check(CreateDirectoryW(root.c_str(),nullptr)!=0,"fixture");
    auto folder=root+L"\\Папка для проекта";
    check(CreateDirectoryW(folder.c_str(),nullptr)!=0,"project");
    SetEnvironmentVariableW(L"LOCALAPPDATA",root.c_str());
    SetEnvironmentVariableW(L"OPENAI_API_KEY",L"do-not-send");
    SetEnvironmentVariableW(L"CODEX_AUTH_TOKEN",L"do-not-send");
    auto invoke=[&](std::string name,json args,bool writable=true,int reject=0){
        asks=0; deny=reject;
        status=execute(name,args,u8(folder),writable,cancelled);
        return status.rfind("Error:",0)!=0;
    };
    check(definitions(false).size()==3 && definitions(true).size()==6,"schemas");
    check(!invoke("write_file",{{"path","file.txt"},{"content","hello"}},false)&&asks==0,"read only");
    check(!invoke("write_file",{{"path","file.txt"},{"content","hello"}},true,2)&&asks==2,"deny preview");
    check(invoke("write_file",{{"path","файл.txt"},{"content","Привет\nworld"}})&&asks==2,"create UTF-8");
    check(invoke("replace_text",{{"path","файл.txt"},{"old_text","world"},{"new_text","земля"}})&&asks==2,"replace with backup");
    check(!invoke("replace_text",{{"path","файл.txt"},{"old_text","world"},{"new_text","земля"}}),"reject stale edit");
    check(invoke("list_directory",{{"path","."}},false)&&status.find("файл.txt")!=string::npos,"list");
    check(invoke("search_files",{{"path","."},{"query","земля"}},false)&&status.find("файл.txt:2")!=string::npos,"search");
    check(invoke("read_file",{{"path","файл.txt"},{"start_line",2}},false)&&status=="2: земля\n","read");
    check(!invoke("read_file",{{"path","файл.txt"}},false,2)&&status.find("земля")==string::npos,"deny transfer");
    for (auto path:{"../oops.txt","C:/oops.txt","a:b",".git/config",".env","config.pem","NUL","lpt1.txt",".. ","auth.json"," /a"}) {
        check(!invoke("read_file",{{"path",path}})&&asks==0,path);
    }
    check(CreateHardLinkW((folder+L"\\link.txt").c_str(),(folder+L"\\файл.txt").c_str(),nullptr)!=0,"create local hard link");
    check(!invoke("read_file",{{"path","link.txt"}}),"reject hard link");
    check(!invoke("run_command",{{"command","echo hello"}},false)&&asks==0,"no shell in read-only");
    check(!invoke("run_command",{{"command","echo hello\nwhoami"}})&&asks==0,"no multiline command");
    check(invoke("run_command",{{"command","echo hello"}})&&asks==2 && status.find("hello")!=string::npos,"shell");
    check(invoke("run_command",{{"command","if defined OPENAI_API_KEY echo leak & if defined CODEX_AUTH_TOKEN echo leak"}})&&status.find("leak")==string::npos,"secrets stripped");
    check(!invoke("run_command",{{"command","echo hello"}},true,2)&&status.find("hello")==string::npos,"deny command transfer");
    std::thread wait([] { Sleep(500); cancelled=true; });
    check(!invoke("run_command",{{"command","ping.exe -n 10 127.0.0.1"}})&&status.find("Cancelled")!=string::npos,"cancel job");
    wait.join();
    check(!invoke("list_directory",{{"path","."}})&&asks==0,"cancel early");
    std::cout<<"Verified "<<sizeof(void*)*8<<" bit. Events "<<events<<std::endl;
}
