#include "auth.h"

#include "http.h"
#include "json.h"
#include "store.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace Hdc {
namespace Better {

namespace {

constexpr const char *AuthBase = "https://devecostudio.huawei.com";
constexpr const char *DevEcoVersion = "26.0.0.821";
constexpr const char *DevEcoAppId = "1007";

std::map<std::string, std::string> AuthHeaders()
{
    return {
        {"source", "ide"},
        {"lang", "EN_GB"},
        {"User-Agent", "BetterHDC/1.0"},
        {"Accept", "*/*"},
    };
}

std::string Trim(const std::string &value)
{
    size_t begin = 0;
    while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin]))) {
        ++begin;
    }
    size_t end = value.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return value.substr(begin, end - begin);
}

}  // namespace

bool HasCredentials()
{
    StatePaths paths = GetStatePaths();
    if (paths.credentialsFile.empty()) {
        return false;
    }
    std::error_code code;
    return std::filesystem::is_regular_file(paths.credentialsFile, code);
}

std::string SiteFromCallback(const std::string &siteId)
{
    if (siteId == "5") {
        return "SG";
    }
    if (siteId == "7") {
        return "DE";
    }
    if (siteId == "8") {
        return "RU";
    }
    return "CN";
}

std::string BuildLoginUrl(int port, const std::string &code)
{
    return std::string(AuthBase) + "/console/DevEcoIDE/apply?port=" + std::to_string(port) + "&appid=" +
           DevEcoAppId + "&code=" + code;
}

bool ExchangeTemporaryToken(const std::string &tempToken, const std::string &site, std::string &jwt,
                            std::string &error)
{
    std::string url = std::string(AuthBase) + "/authrouter/auth/api/temptoken/check?tempToken=" +
                      UrlEncode(tempToken) + "&site=" + UrlEncode(site) + "&version=" + DevEcoVersion +
                      "&appid=" + DevEcoAppId;
    HttpResult response = HttpGet(url, AuthHeaders());
    if (!response.ok) {
        error = "换取登录令牌失败，请确认账号可以正常登录 DevEco Studio 后重试";
        return false;
    }
    jwt = Trim(response.body);
    size_t dots = 0;
    for (char ch : jwt) {
        if (ch == '.') {
            ++dots;
        }
    }
    if (dots != 2 || jwt.size() < 40 || jwt.front() == '{') {
        error = "换取登录令牌失败，请重新执行 bhdc login";
        return false;
    }
    return true;
}

bool ExchangeJwtToken(const std::string &jwt, const std::string &site, Credentials &credentials,
                      std::string &error)
{
    auto headers = AuthHeaders();
    headers["jwtToken"] = jwt;
    HttpResult response = HttpGet(std::string(AuthBase) + "/authrouter/auth/api/jwToken/check?refresh=false",
                                  headers);
    if (!response.ok) {
        error = "获取账号信息失败，请重新执行 bhdc login";
        return false;
    }
    JsonValue root;
    if (!JsonValue::Parse(response.body, root)) {
        error = "账号信息响应格式异常，请重新执行 bhdc login";
        return false;
    }
    const JsonValue *user = &root;
    const JsonValue &userInfo = root.Get("userInfo");
    if (userInfo.IsObject()) {
        user = &userInfo;
    }
    credentials.accessToken = user->GetString("accessToken");
    credentials.refreshToken = user->GetString("refreshToken");
    credentials.uid = user->GetString("userId");
    if (credentials.uid.empty()) {
        credentials.uid = user->GetString("uid");
    }
    credentials.realNameKnown = user->Has("realName");
    credentials.realName = user->Get("realName").AsBool();
    credentials.jwtToken = jwt;
    credentials.site = site.empty() ? "CN" : site;
    if (credentials.accessToken.empty() || credentials.uid.empty()) {
        error = "账号信息缺少访问令牌，请确认账号已完成实名认证后重新登录";
        return false;
    }
    return true;
}

bool RefreshAccessToken(Credentials &credentials, std::string &error)
{
    if (credentials.jwtToken.empty()) {
        error = "登录状态已失效，请重新执行 bhdc login";
        return false;
    }
    auto headers = AuthHeaders();
    headers["jwtToken"] = credentials.jwtToken;
    HttpResult response = HttpGet(std::string(AuthBase) + "/authrouter/auth/api/jwToken/check?refresh=true",
                                  headers);
    if (!response.ok) {
        error = "登录状态已失效，请重新执行 bhdc login";
        return false;
    }
    JsonValue root;
    if (!JsonValue::Parse(response.body, root)) {
        error = "登录状态刷新失败，请重新执行 bhdc login";
        return false;
    }
    const JsonValue *user = &root;
    const JsonValue &userInfo = root.Get("userInfo");
    if (userInfo.IsObject()) {
        user = &userInfo;
    }
    std::string token = user->GetString("accessToken");
    std::string uid = user->GetString("userId");
    if (token.empty() || uid.empty()) {
        error = "登录状态已失效，请重新执行 bhdc login";
        return false;
    }
    credentials.accessToken = token;
    credentials.uid = uid;
    credentials.refreshToken = user->GetString("refreshToken");
    credentials.realNameKnown = user->Has("realName");
    credentials.realName = user->Get("realName").AsBool();
    return StoreCredentials(credentials, error);
}

bool LoadStoredCredentials(Credentials &credentials, std::string &error)
{
    std::string text;
    if (!LoadCredentialsText(text, error)) {
        return false;
    }
    JsonValue root;
    if (!JsonValue::Parse(text, root)) {
        error = "本地凭据格式错误，请重新执行 bhdc login";
        return false;
    }
    credentials.accessToken = root.GetString("accessToken");
    credentials.refreshToken = root.GetString("refreshToken");
    credentials.jwtToken = root.GetString("jwtToken");
    credentials.uid = root.GetString("uid");
    credentials.site = root.GetString("site", "CN");
    credentials.teamId = root.GetString("teamId");
    credentials.createdAt = root.GetString("createdAt");
    credentials.realNameKnown = root.Has("realName");
    credentials.realName = root.Get("realName").AsBool();
    if (credentials.accessToken.empty() || credentials.uid.empty()) {
        error = "本地凭据不完整，请重新执行 bhdc login";
        return false;
    }
    return true;
}

bool StoreCredentials(const Credentials &credentials, std::string &error)
{
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(1.0);
    root["accessToken"] = JsonValue(credentials.accessToken);
    root["refreshToken"] = JsonValue(credentials.refreshToken);
    root["jwtToken"] = JsonValue(credentials.jwtToken);
    root["uid"] = JsonValue(credentials.uid);
    root["site"] = JsonValue(credentials.site.empty() ? "CN" : credentials.site);
    root["teamId"] = JsonValue(credentials.teamId);
    root["realName"] = JsonValue(credentials.realName);
    root["createdAt"] = JsonValue(NowIso8601());
    return SaveCredentialsText(root.Dump(), error);
}

}  // namespace Better
}  // namespace Hdc
