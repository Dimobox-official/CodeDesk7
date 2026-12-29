#define TEST_UI
#include "../src/common.hpp"
#include "../src/tools.hpp"
#include "../src/storage.hpp"
#include "../src/sync.hpp"
#include <iostream>
void emitEvent(json) {}
bool confirmAction(const std::string&,const std::string&){return false;}
static void expect(bool ok,const char* note){
    if(!ok){std::cerr<<"FAIL "<<note<<"\n";std::exit(1);}
    std::cout<<"ok "<<note<<std::endl;
}
int main(){
    using namespace syncdesk::detail;
    try {
        auto root=exeDir()+L"\\sync-"+fs::stamp();
        auto a=root+L"\\a",b=root+L"\\b",share=root+L"\\share";
        auto projectA=root+L"\\first",projectB=root+L"\\second";
        auto vault=share+L"\\CodeDesk7.sync";
        for(auto path:{root,a,b,share,projectA,projectB})
            expect(CreateDirectoryW(path.c_str(),nullptr)!=FALSE,"isolated folder");
        storage::scratch=a;
        auto id=uid();
        string pass="local test only 12345";
        auto history=json::array({{{"role","user"},{"text","Текст проверки"},{"access_token","fake-only"}},
                                 {{"role","assistant"},{"text","Reply in history"}}});
        expect(storage::save(id,u8(projectA),history,"private title",false),"seed history");
        auto different=uid(),archived=uid(),sensitiveId=uid();
        expect(storage::save(different,u8(projectB),history,"different project",false),"different project");
        auto risk=json::array({{{"role","user"},{"text","Authorization: Bearer synthetic-only"}}});
        expect(storage::save(sensitiveId,u8(projectA),risk,"skip",false),"sensitive message");
        expect(storage::save(archived,u8(projectA),history,"archived",true),"archived conversation");
        auto old=memo::read(memo::location()),book=old;
        auto add=[&](wstring dir,bool global,bool active,string note){
            book["rows"].push_back({{"text",note},{"all",global},{"active",active},{"cwd",u8(dir)}});
        };
        add(projectA,false,true,"publish one");
        add(projectA,false,true,"keep here");
        add(projectA,false,false,"paused");
        add(projectB,false,true,"different folder");
        add(L"",true,true,"common");
        memo::write(memo::location(),old,book);
        auto s=synchronize(projectA,share,pass);
        expect(s.added==2 && !s.received && s.skipped==1,"export matching profile and project");
        expect(names(vault,L".cd7note").empty(),"chats only by default");
        s=synchronize(projectA,share,pass,[](Notes& options){
            expect(options.size()==2,"only active notes for this project");
            for(auto& note:options){
                expect(!note.selected && !note.incoming,"explicit opt-in");
                if(note.text=="publish one")note.selected=true;
            }
        });
        expect(s.notesOut==1 && names(vault,L".cd7note").size()==1,"only approved export");
        expect(read(vault+L"\\"+names(vault,L".cd7note")[0],16384).find("publish one")==string::npos,
               "no plaintext notes in shared folder");
        auto files=names(vault,L".cd7");expect(files.size()==2,"append-only snapshots");
        auto header=read(vault+L"\\vault.bin",4096);
        Vault key(pass,header.substr(8,16));
        bool wrongVault=false;try{synchronize(projectA,share,pass,{},"bad");}catch(const Error&){wrongVault=true;}
        expect(wrongVault,"auto sync rejects a replaced archive");
        expect(!synchronize(projectA,share,pass,{},fingerprint(header)).added,"same archive bound to session");
        for(auto file:files){
            auto blob=read(vault+L"\\"+file,limit+64);
            expect(blob.find("Reply in history")==string::npos && blob.find("private title")==string::npos,
                   "no plaintext conversation on disk");
            auto raw=key.open(blob,"CD7CHAT1");
            expect(raw.find("fake-only")==string::npos && raw.find("access_token")==string::npos &&
                   raw.find("\"cwd\"")==string::npos,"no token fields or paths exported");
        }
        storage::scratch=b;
        auto rejected=[&](const wstring& project,const string& phrase){
            try{synchronize(project,share,phrase);return false;}catch(const Error&){return true;}
        };
        expect(rejected(projectB,"wrong passphrase 321") && storage::list(u8(projectB)).empty(),"wrong password");
        storage::localMode=true;
        expect(rejected(projectB,pass),"reject a different local mode");
        storage::localMode=false;
        s=synchronize(projectB,share,pass);
        expect(s.received==2 && !s.added && storage::list(u8(projectB),true).size()==1 &&
               storage::list(u8(projectB)).size()==1 && str(storage::read(id),"cwd")==u8(projectB),
               "import to a different project path");
        expect(memo::read(memo::location())["rows"].empty(),"default sync ignores notes");
        expect(rejected(projectA,pass),"reject other project on same machine");
        s=synchronize(projectB,share,pass,[](Notes& options){
            expect(options.size()==1 && options.front().incoming && options.front().text=="publish one" &&
                   !options.front().selected,"review incoming content first");
            options.front().selected=true;
        });
        auto imported=memo::read(memo::location());
        expect(s.notesIn==1 && imported["rows"].size()==1 && !imported["rows"][0]["active"].get<bool>() &&
               !imported["rows"][0]["all"].get<bool>() && str(imported["rows"][0],"cwd")==u8(projectB) &&
               deskMemory::context(projectB).empty(),"incoming notes paused and scoped to project");
        expect(!s.received && !s.added,"repeat is idempotent");
        auto changed=history;changed[1]["text"]="Second local edit";
        expect(storage::save(id,u8(projectB),changed),"edit on second PC");
        s=synchronize(projectB,share,pass,[](Notes&){expect(false,"no duplicate note");});
        expect(!s.received && s.added==1,"do not restore own older version");
        storage::scratch=a;
        changed[1]["text"]="First local edit";
        expect(storage::save(id,u8(projectA),changed),"edit on first PC");
        s=synchronize(projectA,share,pass);
        expect(s.added==1&&s.received==1&&s.conflicts==1 &&
               storage::read(id)["items"][1]["text"]=="First local edit","preserve both conflict versions");
        s=synchronize(projectA,share,pass);
        expect(!s.received&&!s.added,"repeat after conflict");
        storage::scratch=b;
        s=synchronize(projectB,share,pass);
        expect(s.received==1&&!s.added&&s.conflicts==1 &&
               storage::read(id)["items"][1]["text"]=="Second local edit","other direction");
        expect(DeleteFileW(storage::file(id).c_str())!=FALSE,"remove scratch copy only");
        s=synchronize(projectB,share,pass);
        expect(!s.received && !s.added && !exists(storage::file(id)),"no resurrection of deleted local copy");
        auto blob=read(vault+L"\\"+files[0],limit+64);
        blob.back()^=1;
        publish(vault+L"\\incomplete.cd7",blob);
        expect(rejected(projectB,pass),"reject damaged snapshot");
        std::cout<<"Sync x"<<sizeof(void*)*8<<" PASS\n";
    }catch(const Error& e){std::cerr<<u8(e.text)<<"\n";return 1;}
    catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 2;}
}
