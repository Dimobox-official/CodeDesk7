#include "../src/common.hpp"
#include "../src/tools.hpp"
#include "../src/dialogs.hpp"
#include "../src/gittools.hpp"
#include <cassert>
#include <iostream>
int wmain(int argc,wchar_t** argv){
    using namespace gittools::detail;
    if(argc!=2){std::cerr<<"Pass the absolute path to Git for Windows.\n";return 2;}
    wchar_t cwd[MAX_PATH]{};
    DWORD len=GetCurrentDirectoryW(MAX_PATH,cwd);
    if(!len || len>=MAX_PATH)return 3;
    auto root=wstring(cwd)+L"\\fixture";
    if(GetFileAttributesW((root+L"\\.git").c_str())==INVALID_FILE_ATTRIBUTES ||
       GetFileAttributesW((root+L"\\.cd7-local-test").c_str())==INVALID_FILE_ATTRIBUTES)return 4;
    std::atomic_bool stop{false};
    const wstring git=argv[1];
    auto go=[&](int op,wstring name=L"",wstring target=L""){
        auto result=execute(op,git,root,name,target,stop);
        std::cout << u8(result) <<std::endl;
        assert(result.rfind(L"Код выхода 0",0)==0);
    };
    assert(!validBranch(L"--force")&&!validBranch(L"../bad")&&!validBranch(L"bad b")&&validBranch(L"test/sub-1"));
    go(List);go(History);go(Create,L"sample/test");go(Switch,L"sample/test");
    go(Worktree,L"trees/one",root+L"-tree");
    bool blocked=false;
    try{checkTarget(root+L"-tree");}catch(const Error&){blocked=true;}
    assert(blocked);
    std::cout<<"Git tests x"<<sizeof(void*)*8<<" PASS\n";
}
