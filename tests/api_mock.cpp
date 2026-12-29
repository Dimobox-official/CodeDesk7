#include <winsock2.h>
#include "../src/common.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
std::vector<json> events;
void emitEvent(json event) { events.emplace_back(std::move(event)); }
bool confirmAction(const std::string&, const std::string&) { return false; }
namespace localtools {
int count = 0;
json definitions(bool writable) {
    assert(!writable);
    return json::array({{{"type","function"}, {"name","read_file"}}});
}
std::string execute(const std::string& name, const json& args, const std::string& cwd, bool writable,
                    std::atomic_bool& flag) {
    ++count;
    assert(!writable && !flag && cwd=="folder" && name=="read_file" && str(args,"path")=="a.txt");
    return "content";
}
}
#include "../src/api.hpp"
using namespace api::detail;

// Exercise the real asynchronous WinHTTP cancellation path against a private
// loopback socket. It never completes the TLS handshake or handles any key.
static void cancelPending() {
    WSADATA data{};
    assert(!WSAStartup(MAKEWORD(2,2),&data));
    SOCKET socketHandle = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    assert(socketHandle != INVALID_SOCKET);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int len = sizeof(local);
    assert(bind(socketHandle,reinterpret_cast<sockaddr*>(&local),len)==0);
    assert(getsockname(socketHandle,reinterpret_cast<sockaddr*>(&local),&len)==0);
    assert(listen(socketHandle,1)==0);
    std::atomic_bool cancelled{false};
    std::thread stop([&]{
        fd_set read;
        FD_ZERO(&read);
        FD_SET(socketHandle,&read);
        timeval timeout{5,0};
        assert(select(0,&read,nullptr,nullptr,&timeout)==1);
        Sleep(100);
        cancelled.store(true);
    });
    bool caught = false;
    try {
        HttpHandle session(WinHttpOpen(L"UnitTest",WINHTTP_ACCESS_TYPE_NO_PROXY,nullptr,nullptr,WINHTTP_FLAG_ASYNC));
        HttpHandle connection(WinHttpConnect(session.h,L"127.0.0.1",ntohs(local.sin_port),0));
        std::wstring header = L"Content-Type: application/json\r\n";
        std::string payload = "{}";
        std::array<char, 32768> buffer;
        Request req(connection.h);
        req.send(header,payload,buffer,cancelled);
    } catch (const Cancel&) { caught = true; }
    stop.join();
    closesocket(socketHandle);
    WSACleanup();
    assert(caught);
}

int main() {
    cancelPending();
    std::atomic_bool cancel{false};
    json history = json::array({{{"role","user"},{"text","Привет"}},{{"role","assistant"},{"text","👩‍🔬"}},
        {{"role","user"},{"text","Файл"}}});
    auto flag = [&](){ return str(events.back(),"type"); };
    cancel = true;
    api::run("dummy","folder","",history,false,{},cancel);
    assert(flag()=="done" && localtools::count == 0);
    // Test WinHTTP's request callback lifecycle without sending any data.
    {
        HttpHandle session(WinHttpOpen(L"UnitTest", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, WINHTTP_FLAG_ASYNC));
        HttpHandle connection(WinHttpConnect(session.h, L"localhost", INTERNET_DEFAULT_HTTPS_PORT, 0));
        Request request(connection.h);
    }
    cancel = false;
    api::run("dummy\r\nheader","folder","",history,false,{},cancel);
    assert(flag()=="error" && events.back().dump().find("dummy")==std::string::npos);
    std::string path = "api_signature.png";
    {
        std::ofstream out(path,std::ios::binary);
        out << "\x89PNG\r\n\x1a\n" << "ABCD";
    }
    auto body = makeBody("",history,false,{path},cancel);
    std::remove(path.c_str());
    assert(body["input"].size()==3 && body["store"]==false && body["stream"]==true);
    assert(body["input"][2]["content"][1]["image_url"]=="data:image/png;base64,iVBORw0KGgpBQkNE");
    int calls = 0;
    dialog("folder", body, false, cancel, [&](const json& request) {
        ++calls;
        Reply r;
        r.response["status"] = "completed";
        if (calls==1) {
            r.response["output"] = json::parse(R"([
                {"type":"reasoning","encrypted_content":"opaque"},
                {"type":"message","phase":"commentary","content":[{"type":"output_text","text":"Читаю"}]},
                {"type":"function_call","call_id":"c1","name":"read_file","arguments":"{\"path\":\"a.txt\"}"},
                {"type":"function_call","call_id":"c2","name":"run_command","arguments":"{}"}
            ])");
        } else {
            assert(calls==2);
            assert(request["input"][3]["encrypted_content"]=="opaque");
            assert(request["input"][4]["phase"]=="commentary");
            assert(request["input"][7]["output"]=="content");
            assert(request["input"][8]["output"]!="content");
            r.response["output"] = json::parse(R"([{"type":"message","content":[{"type":"output_text","text":"OK"}]}])");
        }
        return r;
    });
    assert(localtools::count==1 && calls==2 && events.back()["text"]=="OK");
    assert(!body.contains("reasoning") && body["tools"].size()==1);
    chosenEffort="high";withWeb=true;
    auto web=makeBody("sample",history,false,{},cancel);
    assert(web["reasoning"]["effort"]=="high" && web["tools"].back()["type"]=="web_search");
    dialog("folder",web,false,cancel,[](const json&){
        Reply r;
        r.response=json::parse(R"({"status":"completed","output":[{"type":"message","content":[
          {"type":"output_text","text":"Result","annotations":[
            {"type":"url_citation","url":"https://example.invalid/article"},
            {"type":"url_citation","url":"file:///sample"}
          ]}]}]})");
        return r;
    });
    assert(events.back()["text"]=="\n\nИсточники\nhttps://example.invalid/article");
    chosenEffort.clear();withWeb=false;planTools=true;
    auto grouped=makeBody("sample",history,false,{},cancel);
    assert(grouped["tools"][0]["type"]=="namespace" && grouped["tools"][0]["tools"][0]["name"]=="read_file");
    noTools=true;assert(makeBody("sample",history,false,{},cancel)["tools"].empty());
    noTools=false;planTools=false;
    std::string s = ": keep-alive\r\nevent: response.output_text.delta\r\ndata: {\"type\":\"response.output_text.delta\",\"delta\":\"Привет 🌐\"}\r\n\r\n"
        "data: {\"type\":\"response.completed\",\"response\":{\"status\":\"completed\",\"output\":[]}}\n\n";
    for (size_t step=1;step<=s.size();++step) {
        Stream test;
        size_t initial = events.size();
        for (size_t i=0;i<s.size();i+=step) test.feed(s.data()+i,std::min(step,s.size()-i));
        auto reply = test.finish();
        assert(reply.streamed && reply.response["status"]=="completed" && events.size()==initial+1);
        assert(events.back()["text"]=="Привет 🌐");
    }
    for (const auto& data : std::vector<std::string>{"", "data: broken", "data: {\"type\":\"error\"}",
        "data:{\"type\":\"response.incomplete\"}", "data: {\"type\":\"response.failed\"}"}) {
        try {
            Stream test;
            test.feed(data.data(), data.size());
            test.finish();
            assert(false);
        } catch (const Failure&) {}
    }
    std::cout << "API mock x" << sizeof(void*)*8 << " PASS\n";
}
