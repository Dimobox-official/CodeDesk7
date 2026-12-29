#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <string>
#include <vector>
#include <algorithm>
#include <thread>
#include <memory>
#include <atomic>
#include <mutex>
#include <sstream>
#include "json.hpp"
using json = nlohmann::json;
inline std::string u8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),nullptr,0,nullptr,nullptr);
    if (n<=0) return {};
    std::string out(n,'\0');
    WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),out.data(),n,nullptr,nullptr);
    return out;
}
inline std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    int n=MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),nullptr,0);
    if (n<=0) return {};
    std::wstring out(n,L'\0');
    MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),out.data(),n);
    return out;
}
inline std::wstring exeDir(){
    wchar_t file[32768]={};
    if (!GetModuleFileNameW(nullptr,file,32768)) return {};
    std::wstring path(file);
    return path.substr(0,path.find_last_of(L"\\/"));
}
inline std::string str(const json& obj,const std::string& key,const std::string& fallback="") {
    auto it=obj.find(key);
    return (it!=obj.end() && it->is_string()) ? it->get<std::string>() : fallback;
}
void emitEvent(json event);
bool confirmAction(const std::string& title,const std::string& text);
