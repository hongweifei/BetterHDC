#ifndef BETTERHDC_AUTH_H
#define BETTERHDC_AUTH_H

#include <string>

namespace Hdc {
namespace Better {

struct Credentials {
    std::string accessToken;
    std::string refreshToken;
    std::string jwtToken;
    std::string uid;
    std::string site;
    std::string teamId;
};

bool HasCredentials();
bool LoadStoredCredentials(Credentials &credentials, std::string &error);
bool StoreCredentials(const Credentials &credentials, std::string &error);
std::string BuildLoginUrl(int port, const std::string &code);
std::string SiteFromCallback(const std::string &siteId);
bool ExchangeTemporaryToken(const std::string &tempToken, const std::string &site, std::string &jwt,
                            std::string &error);
bool ExchangeJwtToken(const std::string &jwt, const std::string &site, Credentials &credentials,
                      std::string &error);
bool RefreshAccessToken(Credentials &credentials, std::string &error);

}  // namespace Better
}  // namespace Hdc

#endif  // BETTERHDC_AUTH_H
