#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <algorithm>
#include <string>
#include <atomic>
#include <cassert>
#include <iostream>
std::wstring wide(const std::string& value){return std::wstring(value.begin(),value.end());}
namespace api { namespace detail {
struct Failure{std::string message;};
struct Cancel{};
void check(const std::atomic_bool& stop){if(stop)throw Cancel{};}
void event(const char*,const std::string&){}
}}
namespace oidc {
std::string randomUrlSafe() {return std::string(43,'a');}
std::string challenge(const std::string&){return std::string(43,'b');}
}
std::string result;
bool firstTime = false;
int launches=0;
HINSTANCE mockBrowser(HWND,LPCWSTR,LPCWSTR url,LPCWSTR,LPCWSTR,int){
    ++launches;
    std::wstring v(url);
    std::string s(v.begin(),v.end());
    assert(s.find("https://auth.openai.com/api/accounts/authorize?client_id=")==0);
    assert((s.find("agent_name_hint=CodeDesk%207")!=std::string::npos)==firstTime);
    assert((s.find("login_hint=a%40b.com")!=std::string::npos)!=firstTime);
    assert(s.find("openid%20profile%20email%20offline_access%20resource.invoke%20chatgpt.tokens.use.direct")!=std::string::npos);
    assert(s.find("code_challenge_method=S256&code_challenge=")!=std::string::npos);
    std::string prefix="redirect_uri=http%3A%2F%2F127.0.0.1%3A";
    auto i=s.find(prefix);
    assert(i!=std::string::npos);
    int port=std::stoi(s.substr(i+prefix.size()));
    assert(port>0&&port<=65535);
    auto state=s.substr(s.find("&state=")+7,43);
    for (auto v:{"stale",state.c_str()}) {
        SOCKET fd=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
        assert(fd!=INVALID_SOCKET);
        sockaddr_in local{};local.sin_family=AF_INET;
        local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        local.sin_port=htons(static_cast<u_short>(port));
        assert(connect(fd,reinterpret_cast<sockaddr*>(&local),sizeof(local))==0);
        std::string req="GET /auth/callback?state="+std::string(v)+result+" HTTP/1.1\r\nHost: 127.0.0.1:"+std::to_string(port)+"\r\n\r\n";
        assert(send(fd,req.data(),static_cast<int>(req.size()),0)==static_cast<int>(req.size()));
        shutdown(fd,SD_SEND);closesocket(fd);
    }
    return reinterpret_cast<HINSTANCE>(42);
}
#define ShellExecuteW mockBrowser
#include "../src/browser.hpp"
#undef ShellExecuteW
int main(){
    using namespace browserauth;
    auto attempt=[](){
        std::atomic_bool stop{false};
        return authorize("urn:uuid:mock",firstTime?"":"oaiapp_mock","a@b.com",stop);
    };
    firstTime=true;
    result="&client_id=oaiapp_mock&code=test%2Btest&scope=openid+profile";
    auto first=attempt();
    assert(first.clientId=="oaiapp_mock" && first.code=="test+test" && first.redirect.rfind("http://127.0.0.1:",0)==0);
    firstTime=false;result="&code=ok";
    assert(attempt().clientId=="oaiapp_mock");
    for(auto invalid:{"&code=abc&client_id=bad","&error=access_denied&code=abc","&code="}){
        result=invalid;
        try {attempt();assert(false);} catch(const api::detail::Failure&){}
    }
    firstTime=true;
    for(auto invalid:{"&code=abc","&code=abc&client_id=dynamic_agent_client"}){
        result=invalid;
        try {attempt();assert(false);} catch(const api::detail::Failure&){}
    }
    std::atomic_bool stop{true};
    try {authorize("x","","",stop);assert(false);} catch(const api::detail::Cancel&){}
    assert(launches==7);
    detail::Fields fields;
    for(auto invalid:{"state=z&state=z","st%61te=z&state=z","state=z&code=%0D","state=z&code=%m","state=other"}){
        assert(!detail::parse(std::string("GET /auth/callback?")+invalid+" HTTP/1.1\r\nHost: 127.0.0.1:99\r\n\r\n","127.0.0.1:99","z",fields));
    }
    std::cout<<"Browser simulation x"<<sizeof(void*)*8<<" PASS\n";
}
