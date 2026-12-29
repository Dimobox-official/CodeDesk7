#pragma once
#include "common.hpp"
#include <bcrypt.h>
#include <wincrypt.h>
#include <array>
#include <cmath>
#include <cstring>
#include <set>
#include <stdexcept>

// OpenAI ID tokens only. The caller supplies the issuer's JWKS over verified
// HTTPS, binds nonce/state to one pending flow and verifies the granted scopes.
// No network requests or key discovery from token-provided URLs here.
namespace oidc {
namespace detail {
using std::string;
using Bytes = std::vector<BYTE>;
inline void require(bool valid) {
    if (!valid) throw std::runtime_error("Не удалось проверить данные входа.");
}
struct Algorithm {
    BCRYPT_ALG_HANDLE handle = nullptr;
    explicit Algorithm(LPCWSTR algorithm) {
        require(BCryptOpenAlgorithmProvider(&handle,algorithm,nullptr,0)==0);
    }
    Algorithm(const Algorithm&) = delete;
    ~Algorithm() { if (handle) BCryptCloseAlgorithmProvider(handle,0); }
};
struct Hash {
    BCRYPT_HASH_HANDLE handle = nullptr;
    Hash() = default;
    Hash(const Hash&) = delete;
    ~Hash() { if (handle) BCryptDestroyHash(handle); }
};
struct PublicKey {
    BCRYPT_KEY_HANDLE handle = nullptr;
    PublicKey() = default;
    PublicKey(const PublicKey&) = delete;
    ~PublicKey() { if (handle) BCryptDestroyKey(handle); }
};
inline std::array<BYTE,32> sha256(const string& value) {
    require(value.size()<=65536);
    Algorithm algorithm(BCRYPT_SHA256_ALGORITHM);
    Hash hash;
    require(BCryptCreateHash(algorithm.handle,&hash.handle,nullptr,0,nullptr,0,0)==0);
    auto bytes=reinterpret_cast<PUCHAR>(const_cast<char*>(value.data()));
    require(BCryptHashData(hash.handle,bytes,ULONG(value.size()),0)==0);
    std::array<BYTE,32> result{};
    require(BCryptFinishHash(hash.handle,result.data(),ULONG(result.size()),0)==0);
    return result;
}
inline string encode(const BYTE* bytes,DWORD count) {
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    DWORD size=0;
    require(CryptBinaryToStringA(bytes,count,flags,nullptr,&size) && size);
    string value(size,'\0');
    require(CryptBinaryToStringA(bytes,count,flags,value.data(),&size));
    value.resize(size);
    while(!value.empty() && value.back()=='=') value.pop_back();
    std::replace(value.begin(),value.end(),'+','-');
    std::replace(value.begin(),value.end(),'/','_');
    return value;
}
constexpr char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
inline Bytes decode(const string& value) {
    require(!value.empty() && value.size()<=65536 && value.size()%4!=1 &&
            value.find_first_not_of(alphabet)==string::npos);
    auto padded=value;
    std::replace(padded.begin(),padded.end(),'-','+');
    std::replace(padded.begin(),padded.end(),'_','/');
    while(padded.size()%4) padded.push_back('=');
    DWORD count=DWORD(padded.size());
    Bytes result(count);
    require(CryptStringToBinaryA(padded.data(),DWORD(padded.size()),CRYPT_STRING_BASE64,
                                 result.data(),&count,nullptr,nullptr) && count>0);
    result.resize(count);
    // CryptStringToBinaryA is permissive. Require canonical unpadded base64url.
    require(encode(result.data(),count)==value);
    return result;
}
inline json parseSegment(const string& segment) {
    auto bytes=decode(segment);
    require(std::find(bytes.begin(),bytes.end(),BYTE(0))==bytes.end());
    std::vector<std::set<string>> names;
    using E = json::parse_event_t;
    auto parsed=json::parse(bytes,[&](int depth,E event,json& item) {
        require(depth<=32);
        if (event==E::object_start) names.emplace_back();
        if (event==E::key) require(!names.empty() && names.back().insert(item.get<string>()).second);
        if (event==E::object_end) { require(!names.empty()); names.pop_back(); }
        return true;
    });
    require(parsed.is_object());
    return parsed;
}
inline bool identifier(const string& value) {
    return !value.empty() && value.size()<=1024 &&
        std::all_of(value.begin(),value.end(),[](unsigned char c){ return c>32 && c<127; });
}
inline bool sameNonce(const string& actual,const string& expected) {
    if (expected.empty() || actual.size()!=expected.size()) return false;
    volatile unsigned mismatch=0;
    for (size_t i=0;i<actual.size();++i)
        mismatch |= static_cast<unsigned char>(actual[i]^expected[i]);
    return mismatch==0;
}
inline const json& selectKey(const json& header,const json& jwks) {
    auto kid=str(header,"kid");
    require(str(header,"alg")=="RS256" && identifier(kid) &&
            !header.contains("crit") && !header.contains("b64") &&
            !header.contains("jku") && !header.contains("jwk") && !header.contains("x5u"));
    const auto& keys=jwks.at("keys");
    require(keys.is_array() && keys.size()<=2048);
    const json* selected=nullptr;
    for (const auto& k : keys) {
        if (!k.is_object() || str(k,"kid")!=kid) continue;
        require(!selected && str(k,"kty")=="RSA" &&
                (!k.contains("alg") || str(k,"alg")=="RS256") &&
                (!k.contains("use") || str(k,"use")=="sig"));
        if (k.contains("key_ops")) {
            const auto& ops=k.at("key_ops");
            require(ops.is_array() && std::find(ops.begin(),ops.end(),"verify")!=ops.end());
        }
        selected=&k;
    }
    require(selected);
    return *selected;
}
inline void checkSignature(const json& jwk,const string& input,Bytes signature) {
    auto n=decode(str(jwk,"n")), e=decode(str(jwk,"e"));
    require(n.size()>=256 && n.size()<=2048 && (n.front()&0x80) &&
            signature.size()==n.size() && e.size()<=4 && e.front()!=0);
    ULONG exponent=0;
    for (BYTE b:e) exponent=(exponent<<8)|b;
    require(exponent>=3 && exponent<=0x7fffffffu && (exponent&1));
    // CNG expects the RSA public exponent and modulus in the JWK byte order.
    BCRYPT_RSAKEY_BLOB info{BCRYPT_RSAPUBLIC_MAGIC,ULONG(n.size()*8),ULONG(e.size()),ULONG(n.size()),0,0};
    Bytes blob(sizeof(info)+e.size()+n.size());
    std::memcpy(blob.data(),&info,sizeof(info));
    std::memcpy(blob.data()+sizeof(info),e.data(),e.size());
    std::memcpy(blob.data()+sizeof(info)+e.size(),n.data(),n.size());
    Algorithm rsa(BCRYPT_RSA_ALGORITHM);
    PublicKey key;
    require(BCryptImportKeyPair(rsa.handle,nullptr,BCRYPT_RSAPUBLIC_BLOB,&key.handle,
                                blob.data(),ULONG(blob.size()),0)==0);
    auto digest=sha256(input);
    BCRYPT_PKCS1_PADDING_INFO padding{BCRYPT_SHA256_ALGORITHM};
    require(BCryptVerifySignature(key.handle,&padding,digest.data(),ULONG(digest.size()),
                                  signature.data(),ULONG(signature.size()),BCRYPT_PAD_PKCS1)==0);
}
inline double numericDate(const json& value) {
    require(value.is_number());
    double seconds=value.get<double>();
    require(std::isfinite(seconds) && seconds>0);
    return seconds;
}
inline void checkClaims(const json& c,const string& clientId,const string& nonce) {
    require(str(c,"iss")=="https://auth.openai.com" && identifier(str(c,"sub")) &&
            (!c.contains("sid") || identifier(str(c,"sid"))) &&
            sameNonce(str(c,"nonce"),nonce));
    const auto& aud=c.at("aud");
    if (aud.is_array()) {
        require(std::all_of(aud.begin(),aud.end(),[](const json& a){return a.is_string();}) &&
                std::find(aud.begin(),aud.end(),clientId)!=aud.end());
        if (aud.size()>1) require(str(c,"azp")==clientId);
    } else require(aud.is_string() && aud==clientId);
    if (c.contains("azp")) require(str(c,"azp")==clientId);
    FILETIME clock{};
    GetSystemTimeAsFileTime(&clock);
    ULARGE_INTEGER ticks{};
    ticks.LowPart=clock.dwLowDateTime;
    ticks.HighPart=clock.dwHighDateTime;
    double now=double(ticks.QuadPart)/10000000.0-11644473600.0;
    double issued=numericDate(c.at("iat")), expires=numericDate(c.at("exp"));
    require(issued<=now+5 && expires>now && expires>issued);
    if (c.contains("nbf")) require(numericDate(c.at("nbf"))<=now+5);
}
} // namespace detail

inline std::string randomUrlSafe() {
    struct RandomBytes {
        BYTE data[32]{};
        ~RandomBytes(){ SecureZeroMemory(data,sizeof(data)); }
    } bytes;
    detail::require(BCryptGenRandom(nullptr,bytes.data,sizeof(bytes.data),BCRYPT_USE_SYSTEM_PREFERRED_RNG)==0);
    return detail::encode(bytes.data,sizeof(bytes.data));
}
inline std::string challenge(const std::string& verifier) {
    detail::require(verifier.size()>=43 && verifier.size()<=128 &&
                    verifier.find_first_not_of(std::string(detail::alphabet)+".~")==std::string::npos);
    auto digest=detail::sha256(verifier);
    return detail::encode(digest.data(),DWORD(digest.size()));
}
inline bool verify(const std::string& idToken,const json& jwks,const std::string& clientId,
                   const std::string& nonce,json& verifiedClaims) noexcept {
    try {
        verifiedClaims=nullptr;
        if (idToken.empty() || idToken.size()>65536 || nonce.empty() ||
            !detail::identifier(clientId) || clientId=="dynamic_agent_client") return false;
        auto first=idToken.find('.'), last=idToken.rfind('.');
        if (first==std::string::npos || first>8192 || first==last || idToken.find('.',first+1)!=last) return false;
        auto header=detail::parseSegment(idToken.substr(0,first));
        const auto& jwk=detail::selectKey(header,jwks);
        detail::checkSignature(jwk,idToken.substr(0,last),detail::decode(idToken.substr(last+1)));
        auto claims=detail::parseSegment(idToken.substr(first+1,last-first-1));
        detail::checkClaims(claims,clientId,nonce);
        verifiedClaims=std::move(claims);
        return true;
    } catch (...) {
        return false;
    }
}
} // namespace oidc
