#include <winsock2.h>
#include "../src/common.hpp"
#include <cassert>
#include <iostream>
std::vector<json> events;
void emitEvent(json event) { events.emplace_back(std::move(event)); }
bool confirmAction(const std::string&, const std::string&) { return false; }
namespace localtools {
int count = 0;
json definitions(bool writable) {
    assert(!writable);
    return json::array({{{"type","function"}, {"name","list_directory"},{"strict",false}}});
}
std::string execute(const std::string& name,const json& args,const std::string& cwd,bool writable,
                    std::atomic_bool& flag) {
    ++count;
    assert(!writable && !flag && cwd=="folder" && name=="list_directory" && str(args,"path")==".");
    return "a.txt";
}
}
#include "../src/api.hpp"
#include "../src/loopback.hpp"
int main() {
    WSADATA data{};
    assert(!WSAStartup(MAKEWORD(2,2),&data));
    SOCKET listening=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    sockaddr_in local{};
    local.sin_family=AF_INET;
    local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    int len=sizeof(local);
    assert(bind(listening,reinterpret_cast<sockaddr*>(&local),len)==0);
    assert(getsockname(listening,reinterpret_cast<sockaddr*>(&local),&len)==0);
    assert(listen(listening,1)==0);
    int port=ntohs(local.sin_port);
    std::atomic_bool stop{false};
    std::thread mock([&]{
        for(int i=0;i<5;++i){
            fd_set read; FD_ZERO(&read);FD_SET(listening,&read);
            timeval timeout{8,0};
            assert(select(0,&read,nullptr,nullptr,&timeout)==1);
            SOCKET client=accept(listening,nullptr,nullptr);
            assert(client!=INVALID_SOCKET);
            std::string input;
            size_t sep;
            for(;;){
                char buffer[8192];
                int n=recv(client,buffer,sizeof(buffer),0);
                assert(n>0);
                input.append(buffer,n);
                sep=input.find("\r\n\r\n");
                if(sep!=std::string::npos){
                    auto start=input.find("Content-Length: ");
                    assert(start!=std::string::npos);
                    if(input.size()>=sep+4+std::stoul(input.substr(start+16)))break;
                }
            }
            assert(input.find("POST /v1/chat/completions HTTP/1.1")==0);
            assert(input.find("Authorization")==std::string::npos);
            assert(input.find("Cookie")==std::string::npos);
            auto body=json::parse(input.substr(sep+4));
            assert(body["model"]=="mock" && body["stream"]==false && body.contains("tools")== (i<2));
            std::string text=R"({"choices":[{"message":{"role":"assistant","content":"Привет"},"finish_reason":"stop"}]})";
            if(i==0){
                assert(body["tools"][0]["function"]["name"]=="list_directory");
                text=R"({"choices":[{"message":{"role":"assistant","content":null,"tool_calls":[{"id":"c1","type":"function","function":{"name":"list_directory","arguments":"{\"path\":\".\"}"}}]},"finish_reason":"tool_calls"}]})";
            }
            if(i==1)assert(body["messages"].back()["content"]=="a.txt");
            if(i==4){stop=true;Sleep(250);closesocket(client);break;}
            std::string reply="HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "+std::to_string(text.size())+"\r\n\r\n"+text;
            if(i==3)reply="HTTP/1.1 307 Temporary Redirect\r\nLocation: http://127.0.0.1:"+std::to_string(port)+"/ignored\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            assert(send(client,reply.data(),int(reply.size()),0)==int(reply.size()));
            closesocket(client);
        }
    });
    auto history=json::array({{{"role","user"},{"text","Тест"}}});
    for(int i=0;i<4;++i){
        events.clear();
        loopback::run(port,i==0?"folder":"","mock",history,false,{},stop);
        assert(!events.empty());
        if(i==2)assert(events.back()["type"]=="error" && str(events.back(),"text").find("307")!=std::string::npos);
        else assert(events.back()["type"]=="done");
        if(i<2)assert(events.size()>=2 && events[events.size()-2]["text"]=="Привет");
        assert(localtools::count==1);
    }
    mock.join();closesocket(listening);WSACleanup();
    std::cout << "Loopback x" << sizeof(void*)*8 << " PASS\n";
}
