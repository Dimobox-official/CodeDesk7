#pragma once
// OpenAI public-client registration and reauthorization for open-source clients.
// Include after api.hpp and oidc::randomUrlSafe()/challenge(). Link ws2_32,
// shell32 and ole32. winsock2.h must precede windows.h in the translation unit.
#include <winsock2.h>
#include <shellapi.h>
#include <objbase.h>
#include <map>

namespace browserauth {
struct Code {
    std::string code, clientId, nonce, verifier, redirect;
};

inline std::string encode(const std::string& value) {
    constexpr char digits[]="0123456789ABCDEF";
    std::string result;
    for (unsigned char ch:value) {
        if ((ch>='a'&&ch<='z') || (ch>='A'&&ch<='Z') || (ch>='0'&&ch<='9') ||
            ch=='-' || ch=='_' || ch=='.' || ch=='~') result.push_back(static_cast<char>(ch));
        else {
            result.push_back('%');
            result.push_back(digits[ch>>4]);
            result.push_back(digits[ch&15]);
        }
    }
    return result;
}

namespace detail {
using api::detail::check;
using api::detail::Failure;
using Fields=std::map<std::string,std::string>;

struct Runtime {
    Runtime() {
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2,2),&data)!=0)
            throw Failure{"Не удалось запустить сетевую службу Windows для входа в ChatGPT."};
    }
    Runtime(const Runtime&)=delete;
    ~Runtime() { WSACleanup(); }
};
struct Socket {
    SOCKET value;
    explicit Socket(SOCKET socketValue):value(socketValue) {}
    Socket(const Socket&)=delete;
    ~Socket() { if (value!=INVALID_SOCKET) closesocket(value); }
};
struct Com {
    HRESULT status=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    ~Com() { if (SUCCEEDED(status)) CoUninitialize(); }
};

inline int hexDigit(char c) {
    if (c>='0' && c<='9') return c-'0';
    if (c>='A' && c<='F') return c-'A'+10;
    if (c>='a' && c<='f') return c-'a'+10;
    return -1;
}
inline bool decode(const std::string& value,std::string& out) {
    for (size_t i=0;i<value.size();++i) {
        unsigned char c=value[i];
        if (c=='%') {
            if (i+2>=value.size()) return false;
            int hi=hexDigit(value[i+1]),lo=hexDigit(value[i+2]);
            if (hi<0 || lo<0) return false;
            c=static_cast<unsigned char>(hi*16+lo);
            i+=2;
        } else if (c=='+') c=' ';
        if (c<32 || c==127) return false;
        out.push_back(static_cast<char>(c));
    }
    return true;
}

// Reject requests with a different Host header, duplicate fields, malformed
// escapes, or a stale state. Ignore unrelated browser traffic (e.g. favicon).
inline bool parse(const std::string& raw,const std::string& authority,const std::string& state,Fields& fields) {
    constexpr char prefix[]="GET /auth/callback?";
    if (raw.compare(0,sizeof(prefix)-1,prefix)!=0) return false;
    const auto space=raw.find(' ',sizeof(prefix)-1), eol=raw.find("\r\n");
    if (space==std::string::npos || eol==std::string::npos || space>=eol) return false;
    const auto proto=raw.substr(space+1,eol-space-1);
    if (proto!="HTTP/1.1" && proto!="HTTP/1.0") return false;
    bool host=false;
    for (size_t pos=eol+2;;) {
        auto end=raw.find("\r\n",pos);
        if (end==std::string::npos) return false;
        if (end==pos) break;
        auto line=raw.substr(pos,end-pos);
        if (line[0]==' ' || line[0]=='\t' || line.find('\0')!=std::string::npos) return false;
        if (line.size()>=5 && _strnicmp(line.c_str(),"Host:",5)==0) {
            auto start=line.find_first_not_of(" \t",5);
            if (host || start==std::string::npos || line.substr(start)!=authority) return false;
            host=true;
        }
        pos=end+2;
    }
    if (!host) return false;
    fields.clear();
    auto query=raw.substr(sizeof(prefix)-1,space-(sizeof(prefix)-1));
    for (size_t pos=0;pos<query.size();) {
        auto end=query.find('&',pos);
        auto pair=query.substr(pos,end-pos);
        auto equal=pair.find('=');
        std::string key,value;
        if (equal==std::string::npos || !equal || !decode(pair.substr(0,equal),key) ||
            !decode(pair.substr(equal+1),value) || !fields.emplace(key,value).second) return false;
        if (end==std::string::npos) break;
        pos=end+1;
    }
    return !state.empty() && fields.count("state") && fields.at("state")==state;
}

inline Code complete(Code pending, const Fields& fields) {
    auto error=fields.find("error");
    if (error!=fields.end()) {
        if (error->second=="access_denied") throw Failure{"Вход отменён. Разрешение ChatGPT не предоставлено."};
        throw Failure{"ChatGPT отклонил запрос на вход. Начните вход заново."};
    }
    auto id=fields.find("client_id"), code=fields.find("code");
    if (pending.clientId.empty()) {
        if (id==fields.end() || id->second.empty() || id->second=="dynamic_agent_client")
            throw Failure{"ChatGPT не выдал идентификатор приложения. Повторите регистрацию."};
        pending.clientId=id->second;
    } else if (id!=fields.end() && id->second!=pending.clientId)
        throw Failure{"Идентификатор приложения не совпадает с выбранной регистрацией ChatGPT."};
    if (code==fields.end() || code->second.empty()) throw Failure{"ChatGPT не вернул код входа."};
    pending.code=code->second;
    return pending;
}

inline bool readable(SOCKET fd,ULONGLONG until,std::atomic_bool& stop) {
    while (GetTickCount64()<until) {
        check(stop);
        fd_set read;
        FD_ZERO(&read); FD_SET(fd,&read);
        timeval interval{0,100000};
        int ready=select(0,&read,nullptr,nullptr,&interval);
        if (ready==SOCKET_ERROR) throw Failure{"Не удалось дождаться ответа браузера."};
        if (ready>0) return true;
    }
    return false;
}

inline void respond(SOCKET client,bool success) {
    std::string body="<!doctype html><html lang=ru><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width, initial-scale=1'>"
        "<title>CodeDesk 7</title><body><h1>CodeDesk 7</h1><p>";
    body+=success ? "Ответ получен. Вернитесь в CodeDesk 7 для завершения входа."
                  : "Не удалось подтвердить вход. Вернитесь в CodeDesk 7.";
    body+="</p></body></html>";
    std::string answer=success?"HTTP/1.1 200 OK\r\n":"HTTP/1.1 400 Bad Request\r\n";
    answer+="Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\n"
            "Referrer-Policy: no-referrer\r\nContent-Security-Policy: default-src 'none'; frame-ancestors 'none'\r\n"
            "X-Content-Type-Options: nosniff\r\nConnection: close\r\nContent-Length: "+
            std::to_string(body.size())+"\r\n\r\n"+body;
    DWORD timeout=1000;
    if (setsockopt(client,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout))!=0) return;
    size_t pos=0;
    while (pos<answer.size()) {
        int n=send(client,answer.data()+pos,static_cast<int>(answer.size()-pos),0);
        if (n<=0) break;
        pos+=n;
    }
    shutdown(client,SD_SEND);
}

inline std::string authorizeURL(const std::string& hostId,const std::string& email,
                                const std::string& state,const Code& pending) {
    std::string url="https://auth.openai.com/api/accounts/authorize?client_id=";
    if (pending.clientId.empty()) url+="dynamic_agent_client&agent_name_hint="+encode("CodeDesk 7");
    else {
        url+=encode(pending.clientId);
        if (!email.empty()) url+="&login_hint="+encode(email);
    }
    url+="&ext_agent_host_id="+encode(hostId)+"&response_type=code&redirect_uri="+encode(pending.redirect)+
        "&scope="+encode("openid profile email offline_access resource.invoke chatgpt.tokens.use.direct")+
        "&resource="+encode("https://api.openai.com/v1")+"&state="+encode(state)+"&nonce="+encode(pending.nonce)+
        "&code_challenge_method=S256&code_challenge="+encode(oidc::challenge(pending.verifier));
    return url;
}
} // namespace detail

inline Code authorize(const std::string& hostId,const std::string& clientId,const std::string& email,
                      std::atomic_bool& stop) {
    using namespace detail;
    check(stop);
    if (hostId.empty() || clientId=="dynamic_agent_client")
        throw Failure{"Проверьте идентификаторы приложения и компьютера."};
    Runtime runtime;
    Socket server(socket(AF_INET,SOCK_STREAM,IPPROTO_TCP));
    sockaddr_in local{};
    local.sin_family=AF_INET;
    local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    BOOL exclusive=TRUE;
    int len=sizeof(local);
    if (server.value==INVALID_SOCKET ||
        setsockopt(server.value,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive))!=0 ||
        bind(server.value,reinterpret_cast<sockaddr*>(&local),len)!=0 ||
        getsockname(server.value,reinterpret_cast<sockaddr*>(&local),&len)!=0 || listen(server.value,8)!=0)
        throw Failure{"Не удалось открыть локальный порт для ответа ChatGPT."};
    std::string authority="127.0.0.1:"+std::to_string(ntohs(local.sin_port));
    std::string state=oidc::randomUrlSafe();
    Code pending{"",clientId,oidc::randomUrlSafe(),oidc::randomUrlSafe(),"http://"+authority+"/auth/callback"};
    if (state.empty() || pending.nonce.empty() || pending.verifier.size()<43 || pending.verifier.size()>128)
        throw Failure{"Не удалось подготовить безопасный сеанс входа."};
    auto url=wide(authorizeURL(hostId,email,state,pending));
    check(stop);
    {
        Com com;
        auto result=ShellExecuteW(nullptr,L"open",url.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(result)<=32)
            throw Failure{"Не удалось открыть браузер для входа в ChatGPT."};
    }
    api::detail::event("status","Завершите вход в ChatGPT в браузере на этом компьютере.");
    auto until=GetTickCount64()+300000;
    while (readable(server.value,until,stop)) {
        Socket client(accept(server.value,nullptr,nullptr));
        if (client.value==INVALID_SOCKET) continue;
        std::string raw;
        auto deadline=std::min(until,GetTickCount64()+2000);
        while (raw.size()<32768 && raw.find("\r\n\r\n")==std::string::npos &&
               readable(client.value,deadline,stop)) {
            char buffer[2048];
            int n=recv(client.value,buffer,sizeof(buffer),0);
            if (n<=0) break;
            raw.append(buffer,n);
        }
        Fields fields;
        if (!parse(raw,authority,state,fields)) { respond(client.value,false); continue; }
        check(stop);
        try {
            auto result=complete(std::move(pending),fields);
            respond(client.value,true);
            return result;
        } catch (const Failure&) {
            respond(client.value,false);
            throw;
        }
    }
    check(stop);
    throw Failure{"Истекли пять минут ожидания браузера. Начните вход заново."};
}
} // namespace browserauth
