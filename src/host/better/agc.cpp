#include "agc.h"

#include "http.h"
#include "json.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <sstream>

namespace Hdc {
namespace Better {

namespace {

constexpr const char *AgcBase = "https://connect-api.cloud.huawei.com";

// AGC 的时间字段有的是毫秒时间戳，统一换算成秒。
long long AgcEpoch(long long value)
{
    return value > 100000000000LL ? value / 1000 : value;
}

// 设置 BHDC_DEBUG_AGC 时输出 AGC 原始响应，用于排查接口字段变化。
void DebugResponse(const char *name, const HttpResult &response)
{
    if (std::getenv("BHDC_DEBUG_AGC") != nullptr) {
        std::cerr << "[AGC " << name << "] " << response.body << std::endl;
    }
}

// AGC 的访问令牌会过期。遇到 401 或 403 时用登录态刷新一次，刷新成功就重发请求。
using AgcRequest = std::function<HttpResult(const Credentials &)>;

HttpResult AgcSend(const Credentials &credentials, const AgcRequest &request)
{
    HttpResult response = request(credentials);
    if (response.httpCode != 401 && response.httpCode != 403) {
        return response;
    }
    Credentials refreshed = credentials;
    std::string error;
    if (!RefreshAccessToken(refreshed, error) || !StoreCredentials(refreshed, error)) {
        // 令牌仍然有效，失败原因在刷新这一环，不能笼统说成登录失效。
        response.error = "刷新访问令牌失败：" + error;
        return response;
    }
    HttpResult retried = request(refreshed);
    if (retried.httpCode == 401 || retried.httpCode == 403) {
        // 账号接口返回的仍是同一个令牌，说明它没被轮换，自动刷新无法恢复。
        if (refreshed.accessToken == credentials.accessToken) {
            retried.error = "AppGallery Connect 拒绝了访问令牌，华为账号接口返回的仍是同一个令牌，"
                            "自动刷新无法恢复，请执行 bhdc login 重新授权";
        } else {
            retried.error = "AppGallery Connect 拒绝了刷新后的访问令牌，请执行 bhdc login 重新授权";
        }
    }
    return retried;
}

std::map<std::string, std::string> AgcHeaders(const Credentials &credentials, const std::string &teamId)
{
    std::map<std::string, std::string> headers = {
        {"uid", credentials.uid},
        {"oauth2Token", credentials.accessToken},
        {"Accept", "application/json"},
        {"source", "ide"},
        {"lang", "EN_GB"},
        {"User-Agent", "BetterHDC/1.0"},
    };
    if (!teamId.empty()) {
        headers["teamId"] = teamId;
    }
    return headers;
}

const JsonValue *FindValue(const JsonValue &value, const std::string &key)
{
    if (value.IsObject()) {
        const JsonValue &child = value.Get(key);
        if (!child.IsNull()) {
            return &child;
        }
        for (const auto &item : value.AsObject()) {
            const JsonValue *found = FindValue(item.second, key);
            if (found != nullptr) {
                return found;
            }
        }
    } else if (value.IsArray()) {
        for (const auto &item : value.AsArray()) {
            const JsonValue *found = FindValue(item, key);
            if (found != nullptr) {
                return found;
            }
        }
    }
    return nullptr;
}

std::string NumberToString(double value)
{
    if (std::isfinite(value) && std::floor(value) == value) {
        return std::to_string(static_cast<long long>(value));
    }
    std::ostringstream stream;
    stream << value;
    return stream.str();
}

std::string StringValue(const JsonValue &object, const std::string &key)
{
    const JsonValue &value = object.Get(key);
    if (value.IsString()) {
        return value.AsString();
    }
    if (value.GetType() == JsonValue::Type::Number) {
        return NumberToString(value.AsNumber());
    }
    return "";
}

std::string ScalarString(const JsonValue &value)
{
    if (value.IsString()) {
        return value.AsString();
    }
    if (value.GetType() == JsonValue::Type::Number) {
        return NumberToString(value.AsNumber());
    }
    return "";
}

std::string FirstString(const JsonValue &object, const std::vector<std::string> &keys)
{
    for (const auto &key : keys) {
        std::string value = StringValue(object, key);
        if (!value.empty()) {
            return value;
        }
    }
    return "";
}

long long LongValue(const JsonValue &object, const std::string &key)
{
    const JsonValue &value = object.Get(key);
    if (value.GetType() == JsonValue::Type::Number) {
        return static_cast<long long>(value.AsNumber());
    }
    if (value.IsString()) {
        try {
            return std::stoll(value.AsString());
        } catch (...) {
            return 0;
        }
    }
    return 0;
}

std::string AgcErrorReason(const std::string &code)
{
    if (code == "205389872") {
        return "调试证书数量已达上限，每个账号最多申请 3 个调试证书，请在 AGC 删除不再使用的调试证书后重试";
    }
    if (code == "205389904") {
        return "账号未开通 HarmonyOS 服务或未完成实名认证，请先在 AppGallery Connect 完成实名认证";
    }
    if (code == "205389859") {
        return "设备数量已达上限，每个账号最多登记 100 台设备，请删除不再使用的设备";
    }
    if (code == "205389857") {
        return "设备名称重复，请更换设备名称后重试";
    }
    if (code == "205389938") {
        return "Profile 数量已达上限，每个应用最多 100 个 Profile";
    }
    if (code == "205389830") {
        return "Profile 名称重复，请重试";
    }
    return "";
}

std::string AgcErrorText(const std::string &code, const JsonValue &root, const JsonValue &ret)
{
    std::string text = "AGC 返回错误码 " + code;
    std::string reason = AgcErrorReason(code);
    if (!reason.empty()) {
        text += "，" + reason;
    }
    std::string message;
    if (ret.IsObject()) {
        message = FirstString(ret, {"msg", "message", "errMsg", "errorMsg"});
    }
    if (message.empty()) {
        message = FirstString(root, {"msg", "message", "errMsg", "errorMsg"});
    }
    if (!message.empty()) {
        text += "，服务器提示：" + message;
    }
    return text;
}

bool ParseApi(const HttpResult &response, JsonValue &root, std::string &error)
{
    if (!response.ok) {
        error = response.error;
        return false;
    }
    if (!JsonValue::Parse(response.body, root)) {
        error = "AGC 响应格式异常";
        return false;
    }
    const JsonValue &ret = root.Get("ret");
    const JsonValue &code = ret.IsObject() ? ret.Get("code") : root.Get("code");
    if (code.GetType() == JsonValue::Type::Number && static_cast<long long>(code.AsNumber()) != 0) {
        error = AgcErrorText(NumberToString(code.AsNumber()), root, ret);
        return false;
    }
    if (code.IsString() && !code.AsString().empty() && code.AsString() != "0") {
        error = AgcErrorText(code.AsString(), root, ret);
        return false;
    }
    return true;
}

bool FindDevice(const JsonValue &root, const std::string &udid, DeviceInfo &device)
{
    const JsonValue *list = FindValue(root, "list");
    if (list == nullptr || !list->IsArray()) {
        return false;
    }
    for (const auto &item : list->AsArray()) {
        if (!item.IsObject()) {
            continue;
        }
        if (NormalizeUdid(FirstString(item, {"udid", "deviceUdid"})) == NormalizeUdid(udid)) {
            device.id = FirstString(item, {"id", "deviceId"});
            device.name = FirstString(item, {"deviceName", "name"});
            device.udid = NormalizeUdid(udid);
            return !device.id.empty();
        }
    }
    return false;
}

}  // namespace

std::string NormalizeUdid(const std::string &udid)
{
    std::string result = udid;
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    return result;
}

bool GetTeams(const Credentials &credentials, std::vector<TeamInfo> &teams, std::string &error)
{
    teams.clear();
    HttpResult response = AgcSend(credentials, [&](const Credentials &current) {
        return HttpGet(std::string(AgcBase) + "/api/ups/user-permission-service/v1/user-team-list",
                       AgcHeaders(current, ""));
    });
    DebugResponse("user-team-list", response);
    JsonValue root;
    if (!ParseApi(response, root, error)) {
        return false;
    }
    const JsonValue *list = FindValue(root, "teams");
    if (list == nullptr || !list->IsArray()) {
        list = FindValue(root, "teamList");
    }
    if (list == nullptr || !list->IsArray()) {
        list = FindValue(root, "data");
    }
    if (list == nullptr || !list->IsArray()) {
        error = "AGC 未返回团队列表，请确认账号已开通 AppGallery Connect";
        return false;
    }
    for (const auto &item : list->AsArray()) {
        if (!item.IsObject()) {
            continue;
        }
        TeamInfo team;
        team.id = FirstString(item, {"id", "teamId", "teamID"});
        team.name = FirstString(item, {"name", "teamName"});
        if (!team.id.empty()) {
            teams.push_back(team);
        }
    }
    if (teams.empty()) {
        error = "AGC 账号下没有可用团队";
        return false;
    }
    return true;
}

bool ListCerts(const Credentials &credentials, const std::string &teamId, std::vector<CertInfo> &certs,
               std::string &error)
{
    certs.clear();
    HttpResult response = AgcSend(credentials, [&](const Credentials &current) {
        return HttpPostJson(std::string(AgcBase) + "/api/cps/harmony-cert-manage/v1/cert/list",
                            AgcHeaders(current, teamId), "{}");
    });
    DebugResponse("cert/list", response);
    JsonValue root;
    if (!ParseApi(response, root, error)) {
        return false;
    }
    const JsonValue *list = FindValue(root, "certList");
    if (list == nullptr || !list->IsArray()) {
        list = FindValue(root, "data");
    }
    if (list == nullptr || !list->IsArray()) {
        return true;
    }
    for (const auto &item : list->AsArray()) {
        if (!item.IsObject()) {
            continue;
        }
        CertInfo cert;
        cert.id = FirstString(item, {"id", "certId"});
        cert.name = FirstString(item, {"certName", "name"});
        cert.objectId = FirstString(item, {"certObjectId", "objectId"});
        cert.certType = FirstString(item, {"certType", "type"});
        cert.createTime = AgcEpoch(LongValue(item, "createTime"));
        cert.expireTime = AgcEpoch(LongValue(item, "expireTime"));
        if (!cert.id.empty()) {
            certs.push_back(cert);
        }
    }
    return true;
}

bool ApplyCert(const Credentials &credentials, const std::string &teamId, const std::string &csrPem,
               const std::string &certName, CertInfo &cert, std::string &error)
{
    std::map<std::string, std::string> fields = {
        {"certType", "1"},
        {"csr", csrPem},
        {"certName", certName},
    };
    HttpResult response = AgcSend(credentials, [&](const Credentials &current) {
        return HttpPostForm(std::string(AgcBase) + "/api/cps/harmony-cert-manage/v1/cert/add",
                            AgcHeaders(current, teamId), fields);
    });
    JsonValue root;
    if (!ParseApi(response, root, error)) {
        return false;
    }
    const JsonValue *certificate = FindValue(root, "harmonyCert");
    if (certificate != nullptr && certificate->IsObject()) {
        cert.id = FirstString(*certificate, {"id", "certId"});
        cert.name = FirstString(*certificate, {"certName", "name"});
        cert.objectId = FirstString(*certificate, {"certObjectId", "objectId"});
        cert.certType = FirstString(*certificate, {"certType", "type"});
        cert.createTime = AgcEpoch(LongValue(*certificate, "createTime"));
        cert.expireTime = AgcEpoch(LongValue(*certificate, "expireTime"));
        if (!cert.id.empty()) {
            return true;
        }
    }
    std::vector<CertInfo> certs;
    if (!ListCerts(credentials, teamId, certs, error)) {
        return false;
    }
    for (const auto &item : certs) {
        if (item.name == certName) {
            cert = item;
            return true;
        }
    }
    error = "AGC 未返回证书信息，请检查调试证书配额";
    return false;
}

bool DeleteCert(const Credentials &credentials, const std::string &teamId, const std::string &certId,
                std::string &error)
{
    JsonValue body = JsonValue::Object();
    JsonValue ids = JsonValue::Array();
    ids.MutableArray().push_back(JsonValue(certId));
    body["certIds"] = ids;
    HttpResult response = AgcSend(credentials, [&](const Credentials &current) {
        return HttpDeleteJson(std::string(AgcBase) + "/api/cps/harmony-cert-manage/v1/cert/delete",
                              AgcHeaders(current, teamId), body.Dump());
    });
    JsonValue root;
    return ParseApi(response, root, error);
}

bool ListDevices(const Credentials &credentials, const std::string &teamId, std::vector<DeviceInfo> &devices,
                 std::string &error)
{
    devices.clear();
    for (int page = 1; page <= 20; ++page) {
        std::string url = std::string(AgcBase) + "/api/cps/device-manage/v1/device/list?start=" +
                          std::to_string(page) + "&pageSize=100&encodeFlag=0";
        HttpResult response = AgcSend(credentials, [&](const Credentials &current) {
            return HttpGet(url, AgcHeaders(current, teamId));
        });
        DebugResponse("device/list", response);
        JsonValue root;
        if (!ParseApi(response, root, error)) {
            return false;
        }
        const JsonValue *list = FindValue(root, "list");
        if (list == nullptr || !list->IsArray()) {
            break;
        }
        for (const auto &item : list->AsArray()) {
            if (!item.IsObject()) {
                continue;
            }
            DeviceInfo itemInfo;
            itemInfo.id = FirstString(item, {"id", "deviceId"});
            itemInfo.name = FirstString(item, {"deviceName", "name"});
            itemInfo.udid = NormalizeUdid(FirstString(item, {"udid", "deviceUdid"}));
            const JsonValue &created = item.Get("createTime");
            if (created.GetType() == JsonValue::Type::Number) {
                itemInfo.createTime = static_cast<long long>(created.AsNumber());
            } else if (created.IsString()) {
                itemInfo.registeredAt = created.AsString();
            }
            if (!itemInfo.id.empty()) {
                devices.push_back(itemInfo);
            }
        }
        const JsonValue *total = FindValue(root, "totalCount");
        long long totalCount = total != nullptr ? static_cast<long long>(total->AsNumber()) : 0;
        if (totalCount > 0 && static_cast<long long>(devices.size()) >= totalCount) {
            break;
        }
        if (list->AsArray().size() < 100) {
            break;
        }
    }
    return true;
}

bool EnsureDevice(const Credentials &credentials, const std::string &teamId, const std::string &udid,
                  const std::string &deviceName, DeviceInfo &device, std::string &error)
{
    std::vector<DeviceInfo> devices;
    if (!ListDevices(credentials, teamId, devices, error)) {
        return false;
    }
    for (const auto &item : devices) {
        if (item.udid == NormalizeUdid(udid)) {
            device = item;
            return true;
        }
    }

    JsonValue body = JsonValue::Object();
    body["deviceName"] = JsonValue(deviceName.empty() ? ("bhdc-" + NormalizeUdid(udid).substr(0, 8)) : deviceName);
    body["udid"] = JsonValue(NormalizeUdid(udid));
    body["deviceType"] = JsonValue(4.0);
    HttpResult response = AgcSend(credentials, [&](const Credentials &current) {
        return HttpPostJson(std::string(AgcBase) + "/api/cps/device-manage/v1/device/add",
                            AgcHeaders(current, teamId), body.Dump());
    });
    JsonValue root;
    if (!ParseApi(response, root, error)) {
        return false;
    }
    if (!ListDevices(credentials, teamId, devices, error)) {
        return false;
    }
    for (const auto &item : devices) {
        if (item.udid == NormalizeUdid(udid)) {
            device = item;
            return true;
        }
    }
    error = "设备登记后仍未出现在 AGC 设备列表中";
    return false;
}

bool ApplyProfile(const Credentials &credentials, const std::string &teamId, const std::string &bundleName,
                  const std::string &certId, const std::string &deviceId, const std::string &profileName,
                  ProfileInfoAgc &profile, std::string &error)
{
    JsonValue body = JsonValue::Object();
    body["provisionName"] = JsonValue(profileName);
    body["aclPermissionList"] = JsonValue::Array();
    JsonValue devices = JsonValue::Array();
    devices.MutableArray().push_back(JsonValue(deviceId));
    body["deviceList"] = devices;
    JsonValue certs = JsonValue::Array();
    certs.MutableArray().push_back(JsonValue(certId));
    body["certList"] = certs;
    body["packageName"] = JsonValue(bundleName);
    HttpResult response = AgcSend(credentials, [&](const Credentials &current) {
        return HttpPostJson(std::string(AgcBase) + "/api/cps/provision-manage/v1/ide/test/provision/add",
                            AgcHeaders(current, teamId), body.Dump());
    });
    JsonValue root;
    if (!ParseApi(response, root, error)) {
        return false;
    }
    const JsonValue *provisionId = FindValue(root, "provisionId");
    if (provisionId != nullptr) {
        profile.id = ScalarString(*provisionId);
    }
    if (profile.id.empty()) {
        const JsonValue *id = FindValue(root, "id");
        if (id != nullptr) {
            profile.id = ScalarString(*id);
        }
    }
    const JsonValue *name = FindValue(root, "provisionName");
    if (name != nullptr) {
        profile.name = ScalarString(*name);
    }
    const JsonValue *url = FindValue(root, "provisionFileUrl");
    if (url != nullptr) {
        profile.fileUrl = ScalarString(*url);
    }
    if (profile.fileUrl.empty()) {
        error = "AGC 未返回 Profile 下载地址";
        return false;
    }
    return true;
}

bool DownloadObject(const Credentials &credentials, const std::string &teamId, const std::string &source,
                    const std::string &destination, std::string &error)
{
    HttpResult response = AgcSend(credentials, [&](const Credentials &current) {
        return HttpPostForm(std::string(AgcBase) + "/api/amis/app-manage/v1/objects/url/reapply",
                            AgcHeaders(current, teamId), {{"sourceUrls", source}});
    });
    JsonValue root;
    if (!ParseApi(response, root, error)) {
        return false;
    }
    std::string url;
    const JsonValue *urls = FindValue(root, "urlsInfo");
    if (urls != nullptr && urls->IsArray() && !urls->AsArray().empty()) {
        const JsonValue &first = urls->AsArray().front();
        url = FirstString(first, {"newUrl", "url"});
    }
    if (url.empty()) {
        url = FirstString(root, {"newUrl", "url"});
    }
    if (url.empty()) {
        error = "AGC 未返回文件下载地址";
        return false;
    }
    return DownloadFile(url, destination, error);
}

bool DownloadFile(const std::string &url, const std::string &destination, std::string &error)
{
    HttpResult response = HttpDownload(url, destination);
    if (!response.ok) {
        error = "下载证书或 Profile 失败";
        return false;
    }
    return true;
}

}  // namespace Better
}  // namespace Hdc
