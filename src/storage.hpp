#pragma once
#include <shlobj.h>
#include <wincrypt.h>
#include <objbase.h>
namespace storage {
using namespace std;
bool localMode=false;
string accountId;
#ifdef TEST_UI
wstring scratch;
#endif
wstring home() {
#ifdef TEST_UI
    return scratch;
#else
    wchar_t p[MAX_PATH]={};
    if (FAILED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA|CSIDL_FLAG_CREATE,nullptr,0,p))) return {};
    if(!accountId.empty())return wstring(p)+L"\\CodexWin7\\AccountChats\\"+wide(accountId);
    return wstring(p)+(localMode?L"\\CodexWin7\\LocalChats":L"\\CodexWin7\\Chats");
#endif
}
bool makeDir(const wstring& d) {
    if (d.empty()) return false;
    auto r=SHCreateDirectoryExW(nullptr,d.c_str(),nullptr);
    return r==ERROR_SUCCESS || r==ERROR_ALREADY_EXISTS;
}
string uid(){
    GUID g{}; wchar_t buf[48]={};
    if (FAILED(CoCreateGuid(&g)) || !StringFromGUID2(g,buf,48)) return {};
    return u8(wstring(buf+1,36));
}
wstring file(const string& id) {
    if (id.size()!=36 || id.find_first_not_of("0123456789ABCDEFabcdef-")!=string::npos || home().empty()) return {};
    return home()+L"\\"+wide(id)+L".chat";
}
bool save(const string& id,const string& cwd,const json& chat,const string& title,bool archived) {
    if (chat.empty()) return false;
    const auto path=file(id);
    if (path.empty() || !makeDir(home())) return false;
    string s=json{{"cwd",cwd},{"title",title},{"archived",archived},{"items",chat},{"id",id}}.dump(-1,' ',false,json::error_handler_t::replace);
    if (s.size()>12*1024*1024) return false;
    DATA_BLOB in{(DWORD)s.size(),(BYTE*)s.data()},out{};
    if (!CryptProtectData(&in,L"CodeDesk 7",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)) return false;
    SecureZeroMemory(s.data(),s.size());
    const auto tmp=path+L"."+wide(uid())+L".tmp";
    HANDLE f=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    bool ok=false;
    if (f!=INVALID_HANDLE_VALUE){
        DWORD n=0;
        ok=WriteFile(f,out.pbData,out.cbData,&n,nullptr)&&n==out.cbData&&FlushFileBuffers(f);
        CloseHandle(f);
        ok=ok&&MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
        if (!ok) DeleteFileW(tmp.c_str());
    }
    LocalFree(out.pbData);
    return ok;
}
json read(const string& id) {
    auto path=file(id);
    if(path.empty()) return nullptr;
    HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (f==INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER size{};
    if(!GetFileSizeEx(f,&size)||size.QuadPart<1||size.QuadPart>13*1024*1024){CloseHandle(f);return nullptr;}
    vector<BYTE> bytes((size_t)size.QuadPart);
    DWORD n=0;
    bool ok=ReadFile(f,bytes.data(),DWORD(bytes.size()),&n,nullptr)&&n==bytes.size();
    CloseHandle(f);
    if(!ok)return nullptr;
    DATA_BLOB in{n,bytes.data()},out{};
    if(!CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)) return nullptr;
    json doc=json::parse(out.pbData,out.pbData+out.cbData,nullptr,false);
    SecureZeroMemory(out.pbData,out.cbData); LocalFree(out.pbData);
    if(!doc.is_object()||str(doc,"id")!=id||!doc["items"].is_array()||doc["items"].empty())return nullptr;
    return doc;
}
bool save(const string& id,const string& cwd,const json& chat){
    auto doc=read(id);return save(id,cwd,chat,str(doc,"title"),doc.is_object()&&doc.value("archived",false));
}
json list(const string& cwd,bool archived=false) {
    json result=json::array();
    auto d=home(); if(d.empty())return result;
    WIN32_FIND_DATAW fd{};
    HANDLE h=FindFirstFileW((d+L"\\*.chat").c_str(),&fd);
    if(h==INVALID_HANDLE_VALUE)return result;
    vector<pair<ULONGLONG,string>> files;
    do{
        if(fd.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))continue;
        auto name=u8(fd.cFileName);
        if(name.size()!=41)continue;
        ULARGE_INTEGER t{};t.LowPart=fd.ftLastWriteTime.dwLowDateTime;t.HighPart=fd.ftLastWriteTime.dwHighDateTime;
        files.emplace_back(t.QuadPart,name.substr(0,36));
    }while(FindNextFileW(h,&fd));
    FindClose(h);
    sort(files.rbegin(),files.rend());
    for(const auto& item:files){
        auto doc=read(item.second);
        if (!doc.is_object()||str(doc,"cwd")!=cwd) continue;
        if(doc.value("archived",false)!=archived)continue;
        auto name=str(doc,"title");
        result.push_back({{"id",item.second},{"title",name.empty()?str(doc["items"][0],"text","Чат"):name}});
        if(result.size()>=100)break;
    }
    return result;
}
bool writeText(const wstring& path,const string& text) {
    auto tmp=path+L"."+wide(uid())+L".tmp";
    HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (h==INVALID_HANDLE_VALUE) return false;
    DWORD n=0; bool ok=WriteFile(h,text.data(),(DWORD)text.size(),&n,nullptr)&&n==text.size()&&FlushFileBuffers(h);
    CloseHandle(h);
    if(ok&&MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(tmp.c_str());return false;
}
}
