#pragma once
#include "identity.hpp"
#include "browser.hpp"
#include <ctime>
namespace signIn {
using namespace std;
using api::detail::Failure;
using api::detail::check;
using api::detail::HttpHandle;
using browserauth::encode;

inline void need(bool good,const char* why){if(!good)throw Failure{why};}
inline bool scoped(const string& s){
    istringstream words(s);string w;
    while(words>>w)if(w=="chatgpt.tokens.use.direct")return true;
    return false;
}
inline wstring dir(){
#ifdef TEST_UI
    return storage::scratch+L"\\SignIn";
#else
    wchar_t p[MAX_PATH]={};
    need(SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA|CSIDL_FLAG_CREATE,nullptr,0,p)),"Не удалось открыть каталог профиля.");
    return wstring(p)+L"\\CodexWin7\\SignIn";
#endif
}
struct Lock{
    HANDLE f=INVALID_HANDLE_VALUE;
    Lock(){
        auto d=dir();need(storage::makeDir(d),"Не удалось открыть каталог входа.");
        f=CreateFileW((d+L"\\session.lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,
                      OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        need(f!=INVALID_HANDLE_VALUE,"Профиль занят другим окном или недоступен. Повторите позже.");
    }
    Lock(const Lock&)=delete;
    ~Lock(){CloseHandle(f);}
};
inline wstring path(){return dir()+L"\\profiles.bin";}
inline json load(){
    auto file=path();
    HANDLE h=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(h==INVALID_HANDLE_VALUE){
        need(GetLastError()==ERROR_FILE_NOT_FOUND,"Профили входа недоступны.");
        auto uid=storage::uid();need(!uid.empty(),"Не удалось создать идентификатор установки.");
        return {{"host","urn:uuid:"+uid},{"profiles",json::object()}};
    }
    DWORD size=GetFileSize(h,nullptr),n=0;
    vector<BYTE> bytes(size>0&&size<=4*1024*1024?size:0);
    bool ok=!bytes.empty()&&ReadFile(h,bytes.data(),size,&n,nullptr)&&n==size;CloseHandle(h);
    need(ok,"Не удалось прочитать профили входа.");
    DATA_BLOB in{n,bytes.data()},out{};
    need(CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out),"Не удалось открыть защищённый профиль Windows.");
    auto db=json::parse(out.pbData,out.pbData+out.cbData,nullptr,false);
    SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);
    need(db.is_object()&&db["profiles"].is_object()&&str(db,"host").rfind("urn:uuid:",0)==0,"Неверный формат профилей входа.");
    return db;
}
inline void save(const json& db){
    string s=db.dump();
    need(s.size()<3900000,"Недостаточно места в хранилище профилей.");
    DATA_BLOB in{DWORD(s.size()),(BYTE*)s.data()},out{};
    auto ok=CryptProtectData(&in,L"CodeDesk 7",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out);
    SecureZeroMemory(s.data(),s.size());need(ok,"Не удалось защитить данные входа через Windows DPAPI.");
    string bytes((char*)out.pbData,out.cbData);LocalFree(out.pbData);
    need(storage::writeText(path(),bytes),"Не удалось сохранить зашифрованные данные входа.");
}
// List non-secret labels only. The GUI never receives any token.
inline vector<pair<string,wstring>> profiles(){
    Lock lock;auto db=load();vector<pair<string,wstring>> out;
    for(auto& [id,p]:db["profiles"].items()){
        auto label=wide(str(p,"email","Регистрация"));
        label.erase(remove_if(label.begin(),label.end(),[](wchar_t c){return c<32||c=='&';}),label.end());
        out.emplace_back(id,label+L" · "+wide(id.substr(0,5))+(p.contains("refresh_token")?L"":L" · войти"));
    }
    return out;
}
enum class Endpoint { Token, Keys, Revoke, Models };
inline json fetch(Endpoint ep, const string& data,atomic_bool& stop){
    check(stop);
    bool catalog=ep==Endpoint::Models,post=ep==Endpoint::Token||ep==Endpoint::Revoke;
    const auto target=ep==Endpoint::Token?L"/api/accounts/oauth/token":ep==Endpoint::Keys?L"/.well-known/jwks.json":
        ep==Endpoint::Revoke?L"/api/accounts/oauth/revoke":L"/v1/models";
    HttpHandle session(WinHttpOpen(L"CodeDesk7/0.2.0",WINHTTP_ACCESS_TYPE_NO_PROXY,nullptr,nullptr,0));
    DWORD tls=WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
    need(WinHttpSetOption(session.h,WINHTTP_OPTION_SECURE_PROTOCOLS,&tls,sizeof(tls))&&
        WinHttpSetTimeouts(session.h,7000,10000,15000,17000),"Для входа нужен WinHTTP с поддержкой TLS 1.2.");
    HttpHandle conn(WinHttpConnect(session.h,catalog?L"api.openai.com":L"auth.openai.com",INTERNET_DEFAULT_HTTPS_PORT,0));
    HttpHandle request(WinHttpOpenRequest(conn.h,post?L"POST":L"GET",target,nullptr,nullptr,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE));
    DWORD flags=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
    need(WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&flags,sizeof(flags)),"Ошибка параметров WinHTTP.");
    wstring headers=L"Accept: application/json\r\n";
    if(post)headers+=L"Content-Type: application/x-www-form-urlencoded\r\n";
    if(catalog){
        need(!data.empty()&&data.find_first_of("\r\n ")==string::npos,"Сеанс недействителен.");
        headers+=L"Authorization: Bearer "+wide(data)+L"\r\n";
    }
    check(stop);
    DWORD size=post?DWORD(data.size()):0;
    if(!WinHttpSendRequest(request.h,headers.c_str(),(DWORD)headers.size(),size?(void*)data.data():nullptr,size,size,0)
         ||!WinHttpReceiveResponse(request.h,nullptr))api::detail::networkError();
    DWORD code=0,n=sizeof(code);
    if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&code,&n,nullptr))
        api::detail::networkError();
    if(code!=200){
        if(code==400||code==401)throw Failure{"Сеанс истёк или код входа отклонён. Откройте меню аккаунта и повторите вход."};
        throw Failure{"OpenAI не завершил запрос. HTTP "+to_string(code)+". Проверьте доступность входа и разрешения вашего тарифа."};
    }
    if(ep==Endpoint::Revoke)return json::object();
    string s;char buf[8192];
    do{
        if(!WinHttpReadData(request.h,buf,sizeof(buf),&n))api::detail::networkError();
        s.append(buf,n);need(s.size()<=8*1024*1024,"Слишком большой ответ службы входа.");
    }while(n);
    auto j=json::parse(s,nullptr,false);SecureZeroMemory(s.data(),s.size());
    need(j.is_object(),"Служба входа вернула неожиданный ответ.");return j;
}
inline void tokens(json& p,const json& data,bool refresh){
    auto scope=str(data,"scope",refresh?str(p,"scope"):"");
    need(scoped(scope),"Не разрешено использование тарифа ChatGPT. Проверьте доступность функции и настройки использования в ChatGPT.");
    auto token=str(data,"access_token");auto rt=str(data,"refresh_token",refresh?str(p,"refresh_token"):"");
    need(!token.empty()&&!rt.empty()&&_stricmp(str(data,"token_type").c_str(),"bearer")==0,"Служба входа не вернула полный набор разрешений.");
    auto ttl=data.value("expires_in",0LL);
    need(ttl>0&&ttl<366LL*24*3600,"Неизвестный срок сеанса.");
    p["access_token"]=token;p["refresh_token"]=rt;
    p["until"]=(long long)time(nullptr)+ttl;p["scope"]=scope;
}
inline string access(const string& id,atomic_bool& stop){
    Lock lock;auto db=load();auto& p=db.at("profiles").at(id);
    need(scoped(str(p,"scope"))&&!str(p,"access_token").empty(),"Повторите вход в ChatGPT.");
    if(p.value("until",0LL)<time(nullptr)+90){
        auto data=fetch(Endpoint::Token,"grant_type=refresh_token&client_id="+encode(str(p,"client"))+"&refresh_token="+
            encode(str(p,"refresh_token"))+"&resource=https%3A%2F%2Fapi.openai.com%2Fv1",stop);
        tokens(p,data,true);save(db);
    }
    return str(p,"access_token");
}
inline void signOut(const string& id,atomic_bool& stop){
    Lock lock;auto db=load();auto& p=db.at("profiles").at(id);
    auto rt=str(p,"refresh_token");
    bool revoked=rt.empty();
    for(int attempt=0;!revoked&&attempt<2&&!stop;++attempt){
        try{
            fetch(Endpoint::Revoke,"token_type_hint=refresh_token&client_id="+encode(str(p,"client"))+"&token="+encode(rt),stop);
            revoked=true;
        }catch(...){if(!attempt&&!stop)Sleep(650);}
    }
    for(auto name:{"access_token","refresh_token","scope","until","id_token"})p.erase(name);
    save(db);emitEvent({{"type","signedOut"},{"revoked",revoked}});
}
inline void authorize(string id,bool force,atomic_bool& stop){
    json p;string host;
    {
        Lock lock;auto db=load();host=str(db,"host");
        if(id.empty()){id=storage::uid();need(!id.empty(),"Не удалось создать профиль входа.");save(db);}
        else p=db.at("profiles").at(id);
    }
    if(force||!p.contains("refresh_token")){
        api::detail::event("status","Завершите вход в браузере · Esc для отмены");
        auto result=browserauth::authorize(host,str(p,"client"),str(p,"email"),stop);
        check(stop);
        Lock lock;auto db=load();auto& saved=db["profiles"][id];
        need(host==str(db,"host")&&saved==p,"Профиль уже изменился в другом окне. Повторите вход.");
        need(!result.clientId.empty()&&result.clientId!="dynamic_agent_client"&&
            (str(p,"client").empty()||str(p,"client")==result.clientId),"Регистрация ChatGPT не совпадает с выбранным профилем.");
        for(auto& [other,entry]:db["profiles"].items())
            need(other==id||str(entry,"client")!=result.clientId,"Этот аккаунт уже зарегистрирован. Выберите его в меню входа.");
        if(str(p,"client").empty()){saved={{"client",result.clientId}};save(db);}
        api::detail::event("status","Проверка ответа OpenAI…");
        auto data=fetch(Endpoint::Token,"grant_type=authorization_code&client_id="+encode(result.clientId)+"&code="+
            encode(result.code)+"&code_verifier="+encode(result.verifier)+"&redirect_uri="+encode(result.redirect)+
            "&resource=https%3A%2F%2Fapi.openai.com%2Fv1",stop);
        auto keys=fetch(Endpoint::Keys,"",stop);
        json claims;
        need(oidc::verify(str(data,"id_token"),keys,result.clientId,result.nonce,claims),"Проверка входа не пройдена. Проверьте время Windows и повторите попытку.");
        auto sub=str(claims,"sub");
        need(!sub.empty()&&(str(p,"sub").empty()||str(p,"sub")==sub),"Выбран другой аккаунт. Добавьте отдельный профиль.");
        saved["sub"]=sub;saved["email"]=str(claims,"email","ChatGPT");saved["id_token"]=str(data,"id_token");
        tokens(saved,data,false);save(db);p=saved;
    }
    auto token=access(id,stop);
    api::detail::event("status","Получение списка моделей ChatGPT…");
    auto catalog=fetch(Endpoint::Models,token,stop);check(stop);
    json choices=json::array(),labels=json::array();
    for(auto& m:catalog["models"]){
        auto slug=str(m,"slug");
        if(str(m,"visibility")=="list"&&!slug.empty()){
            choices.push_back(slug);labels.push_back(str(m,"display_name",slug));
        }
    }
    need(!choices.empty(),"В этом профиле нет доступных моделей. Проверьте разрешения и тариф в ChatGPT.");
    emitEvent({{"type","authorized"},{"id",id},{"label",str(p,"email","ChatGPT")},{"items",choices},{"labels",labels}});
}
template<typename F> inline void guarded(F fn) noexcept {
    try{fn();}
    catch(const api::detail::Cancel&){emitEvent({{"type","signinCancel"}});}
    catch(const Failure& e){emitEvent({{"type","error"},{"text",e.message}});}
    catch(...){emitEvent({{"type","error"},{"text","Не удалось подключить профиль ChatGPT. Повторите вход."}});}
}
}
