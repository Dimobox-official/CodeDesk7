#include "../src/identity.hpp"
#include <iostream>
int main() {
    auto a=oidc::randomUrlSafe(), b=oidc::randomUrlSafe();
    if (a.size()!=43 || b.size()!=43 || a==b || oidc::challenge(a).size()!=43 ||
        oidc::challenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk")!="E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM")
        return 2;
    std::string line;
    int total=0;
    while (std::getline(std::cin,line)) {
        auto item=json::parse(line);
        json claims={{"sub","old"}};
        bool result=oidc::verify(str(item,"token"),item.at("jwks"),"oaiapp_mock","mock-nonce",claims);
        if (result!=item.at("want").get<bool>() || (result?str(claims,"sub")!="test-user":!claims.is_null())) {
            std::cerr<<"Unexpected result for "<<str(item,"case")<<"\n";
            return 3;
        }
        ++total;
    }
    if (total==0) return 4;
    std::cout<<sizeof(void*)*8<<"-bit CNG. RFC 7636 PKCE and "<<total<<" local OIDC tests passed.\n";
}
