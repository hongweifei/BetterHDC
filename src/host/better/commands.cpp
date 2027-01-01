#include "commands.h"
#include "help.h"

#include "agc.h"
#include "auth.h"
#include "http.h"
#include "json.h"
#include "runner.h"
#include "store.h"
#include "tools.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <tuple>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace Hdc {
namespace Better {

namespace {

constexpr int SchemaVersion = 1;

#ifndef BHDC_VERSION
#define BHDC_VERSION "0.0.0"
#endif
#ifndef BHDC_TARGET
#define BHDC_TARGET "unknown"
#endif

// 版本号来自 CMake 的 project()，构建目标是平台-架构-编译器。
std::string VersionLine()
{
    return std::string("bhdc ") + BHDC_VERSION;
}

std::string TargetLine()
{
    return std::string("target ") + BHDC_TARGET;
}

struct Options {
    bool json = false;
    bool dryRun = false;
    bool yes = false;
    bool force = false;
    bool autoSign = false;
    bool help = false;
    std::string target;
    std::string bundle;
    std::string team;
    std::string hap;
    std::string output;
    std::string compatibleVersion;
    std::vector<std::string> packages;
    std::vector<std::string> positional;
};

// 账号规则：调试证书每个账号最多 3 张，设备每个账号最多 100 台。
constexpr int DebugCertificateLimit = 3;
constexpr int DeviceLimit = 100;
constexpr int CertificateRenewDays = 30;

struct TargetEntry {
    std::string key;
    std::string type;
    std::string status;
    std::string name;
    bool authorized = false;
};

class Output {
public:
    explicit Output(bool jsonMode) : json(jsonMode) {}

    void Info(const std::string &message)
    {
        if (!json) {
            std::cerr << message << std::endl;
        }
    }

    void Command(const std::string &command)
    {
        commands.push_back(command);
        if (!json) {
            std::cerr << "[命令] " << command << std::endl;
        }
    }

    void Success(const JsonValue &value)
    {
        if (json) {
            JsonValue root = value;
            if (!root.Has("version")) {
                root["version"] = JsonValue(BHDC_VERSION);
            }
            if (!commands.empty()) {
                JsonValue list = JsonValue::Array();
                for (const auto &command : commands) {
                    list.MutableArray().push_back(JsonValue(command));
                }
                root["commands"] = list;
            }
            if (!errors.empty()) {
                JsonValue list = JsonValue::Array();
                for (const auto &item : errors) {
                    JsonValue entry = JsonValue::Object();
                    entry["code"] = JsonValue(std::get<0>(item));
                    entry["reason"] = JsonValue(std::get<1>(item));
                    entry["fix"] = JsonValue(std::get<2>(item));
                    list.MutableArray().push_back(entry);
                }
                root["errors"] = list;
            }
            std::cout << root.Dump() << std::endl;
        }
    }

    void Text(const std::string &message)
    {
        if (!json) {
            std::cout << message << std::endl;
        }
    }

    void SetDefaultCode(const std::string &value) { defaultCode = value; }

    // 命令部分成功时记录失败项，JSON 里与错误码一起给出。
    void AddError(const std::string &code, const std::string &reason, const std::string &fix)
    {
        errors.push_back(std::make_tuple(code, reason, fix));
    }

    void Failure(const std::string &message, const std::string &action = "",
                 const std::string &code = "")
    {
        std::string resolved = code.empty() ? defaultCode : code;
        // 提示重新登录的失败统一归到 login-required，调用方不必再猜错误码。
        if (resolved != "login-required" && message.find("请执行 bhdc login") != std::string::npos) {
            resolved = "login-required";
        }
        if (json) {
            JsonValue root = JsonValue::Object();
            root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
            root["ok"] = JsonValue(false);
            root["version"] = JsonValue(BHDC_VERSION);
            root["error"] = JsonValue(message);
            root["action"] = JsonValue(action);
            JsonValue errors = JsonValue::Array();
            JsonValue item = JsonValue::Object();
            item["code"] = JsonValue(resolved);
            item["reason"] = JsonValue(message);
            item["fix"] = JsonValue(action);
            errors.MutableArray().push_back(item);
            root["errors"] = errors;
            if (!commands.empty()) {
                JsonValue list = JsonValue::Array();
                for (const auto &command : commands) {
                    list.MutableArray().push_back(JsonValue(command));
                }
                root["commands"] = list;
            }
            std::cout << root.Dump() << std::endl;
        } else {
            std::cerr << "[失败] " << message << std::endl;
            if (!action.empty()) {
                std::cerr << "[下一步] " << action << std::endl;
            }
            if (resolved != "internal") {
                std::cerr << "[错误码] " << resolved << std::endl;
            }
        }
    }

    bool IsJson() const { return json; }

private:
    bool json;
    std::string defaultCode = "internal";
    std::vector<std::string> commands;
    std::vector<std::tuple<std::string, std::string, std::string>> errors;
};

std::string ExecutablePath(const char *argv0)
{
#ifdef _WIN32
    char buffer[MAX_PATH] = {};
    DWORD length = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        return std::string(buffer, length);
    }
#elif defined(__linux__)
    char buffer[4096] = {};
    ssize_t length = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (length > 0) {
        return std::string(buffer, static_cast<size_t>(length));
    }
#endif
    return argv0 == nullptr ? "bhdc" : argv0;
}

std::string RandomHex(size_t bytes)
{
    static const char *digits = "0123456789abcdef";
    std::random_device device;
    std::mt19937 generator(device());
    std::uniform_int_distribution<int> distribution(0, 15);
    std::string out;
    for (size_t i = 0; i < bytes * 2; ++i) {
        out.push_back(digits[distribution(generator)]);
    }
    return out;
}

std::string Stem(const std::string &path)
{
    return Utf8Path(path).stem().string();
}

std::string Extension(const std::string &path)
{
    return Utf8Path(path).extension().string();
}

std::string ReadAll(const std::string &path, bool &ok)
{
    std::ifstream stream(Utf8Path(path), std::ios::binary);
    if (!stream) {
        ok = false;
        return "";
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    ok = true;
    return buffer.str();
}

bool FileExists(const std::string &path)
{
    std::error_code code;
    return std::filesystem::is_regular_file(Utf8Path(path), code);
}

bool ParseOptions(int argc, const char **argv, Options &options, std::string &error)
{
    for (int i = 2; i < argc; ++i) {
        std::string argument = argv[i];
        if (argument == "--json") {
            options.json = true;
        } else if (argument == "--dry-run") {
            options.dryRun = true;
        } else if (argument == "--yes" || argument == "-y") {
            options.yes = true;
        } else if (argument == "--force") {
            options.force = true;
        } else if (argument == "--auto-sign") {
            options.autoSign = true;
        } else if (argument == "--help" || argument == "-h") {
            options.help = true;
        } else if (argument == "--target" || argument == "-t") {
            if (i + 1 >= argc) {
                error = "--target 缺少参数";
                return false;
            }
            options.target = argv[++i];
        } else if (argument == "--bundle") {
            if (i + 1 >= argc) {
                error = "--bundle 缺少参数";
                return false;
            }
            options.bundle = argv[++i];
        } else if (argument == "--team") {
            if (i + 1 >= argc) {
                error = "--team 缺少参数";
                return false;
            }
            options.team = argv[++i];
        } else if (argument == "--out") {
            if (i + 1 >= argc) {
                error = "--out 缺少参数";
                return false;
            }
            options.output = argv[++i];
        } else if (argument == "--compatible-version") {
            if (i + 1 >= argc) {
                error = "--compatible-version 缺少参数";
                return false;
            }
            options.compatibleVersion = argv[++i];
        } else if (!argument.empty() && argument[0] == '-') {
            error = "未知参数：" + argument;
            return false;
        } else {
            options.positional.push_back(argument);
        }
    }
    return true;
}

std::vector<std::string> TargetArguments(const std::string &self, const std::string &target)
{
    std::vector<std::string> arguments = {self};
    if (!target.empty()) {
        arguments.push_back("-t");
        arguments.push_back(target);
    }
    return arguments;
}

std::string TargetDescription(const std::string &key)
{
    return key.empty() ? "<target>" : key;
}

// 读取本机连接设备：connection key、类型、状态与授权状态。
bool ReadTargets(const std::string &self, std::vector<TargetEntry> &entries, std::string &error)
{
    entries.clear();
    ProcessResult result = RunProcess({self, "targets", "--json"}, 30);
    JsonValue root;
    if (!result.started || result.exitCode != 0 || !JsonValue::Parse(result.output, root) ||
        !root.Get("targets").IsArray()) {
        error = "无法获取设备列表，请确认 bhdc 服务可以启动，且本机没有其他 hdc 服务占用端口";
        return false;
    }
    for (const auto &item : root.Get("targets").AsArray()) {
        if (!item.IsObject()) {
            continue;
        }
        TargetEntry entry;
        entry.key = item.GetString("connectKey");
        entry.type = item.GetString("connType");
        entry.status = item.GetString("status");
        entry.name = item.GetString("devName");
        entry.authorized = item.Get("authorized").AsBool();
        if (!entry.key.empty()) {
            entries.push_back(entry);
        }
    }
    return true;
}

bool GetTargetKey(const std::string &self, const Options &options, std::string &target, std::string &error)
{
    if (options.dryRun) {
        target = options.target;
        return true;
    }
    std::vector<TargetEntry> entries;
    if (!ReadTargets(self, entries, error)) {
        return false;
    }
    if (entries.empty()) {
        error = "未检测到已连接的设备";
        return false;
    }
    if (!options.target.empty()) {
        for (const auto &entry : entries) {
            if (entry.key == options.target) {
                if (!entry.authorized) {
                    error = "设备未授权 USB 调试，请在设备上允许调试";
                    return false;
                }
                target = entry.key;
                return true;
            }
        }
        error = "找不到指定的设备：" + options.target;
        return false;
    }
    if (entries.size() > 1) {
        std::string keys;
        for (const auto &entry : entries) {
            if (!keys.empty()) {
                keys += "、";
            }
            keys += entry.key;
        }
        error = "检测到多个设备，请用 --target <设备连接键> 指定目标设备；可用设备：" + keys;
        return false;
    }
    if (!entries.front().authorized) {
        error = "设备未授权 USB 调试，请在设备上允许调试";
        return false;
    }
    target = entries.front().key;
    return true;
}

// 从 bm get -u 的输出里取出 64 位设备标识。
bool ParseUdidOutput(const std::string &text, std::string &udid, std::string &error)
{
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        std::string trimmed;
        for (char ch : line) {
            if (!std::isspace(static_cast<unsigned char>(ch))) {
                trimmed.push_back(ch);
            }
        }
        if (trimmed.size() == 64 &&
            std::all_of(trimmed.begin(), trimmed.end(),
                        [](unsigned char ch) { return std::isxdigit(ch) != 0; })) {
            std::transform(trimmed.begin(), trimmed.end(), trimmed.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
            udid = trimmed;
            return true;
        }
    }
    error = "设备未返回有效 UDID，请确认设备已解锁并允许 USB 调试";
    return false;
}

std::vector<std::string> UdidArguments(const std::string &self, const std::string &target)
{
    std::vector<std::string> arguments = TargetArguments(self, target);
    arguments.push_back("shell");
    arguments.push_back("bm");
    arguments.push_back("get");
    arguments.push_back("-u");
    return arguments;
}

bool ReadDeviceUdid(const std::string &self, const Options &options, Output &output, std::string &udid,
                    std::string &error)
{
    std::string target;
    if (!GetTargetKey(self, options, target, error)) {
        return false;
    }
    std::vector<std::string> arguments = UdidArguments(self, target);
    if (options.dryRun) {
        output.Command(FormatCommand(arguments));
        udid = "<udid>";
        return true;
    }
    ProcessResult result = RunProcess(arguments, 60);
    if (!result.started || result.exitCode != 0) {
        error = "无法读取设备 UDID，请确认设备已连接并授权 USB 调试";
        return false;
    }
    return ParseUdidOutput(result.output + result.error, udid, error);
}

// 设备列表与体检静默读取设备标识，失败时由调用方决定如何提示。
bool ReadDeviceUdidQuiet(const std::string &self, const std::string &target, std::string &udid,
                         std::string &error)
{
    ProcessResult result = RunProcess(UdidArguments(self, target), 60);
    if (!result.started || result.exitCode != 0) {
        error = "无法读取设备 UDID，请确认设备已连接并授权 USB 调试";
        return false;
    }
    return ParseUdidOutput(result.output + result.error, udid, error);
}

// 签名结果：证书按团队复用，Profile 按包名与设备申请。
struct SigningResult {
    SigningMaterial signing;
    bool reusedCertificate = false;
    bool reusedProfile = false;
};

std::string ShowTime(const std::string &time)
{
    return time.empty() ? "未知" : time;
}

// 提示里只出现设备标识的前八位。
std::string ShortUdid(const std::string &udid)
{
    return udid.substr(0, udid.size() > 8 ? 8 : udid.size());
}

bool IsCertificateUsable(const Certificate &certificate)
{
    CertificatePaths paths = GetCertificatePaths(certificate);
    if (!FileExists(paths.p12) || !FileExists(paths.cer)) {
        return false;
    }
    // 有效期未知时以文件完整为准，避免重复申请占用账号名额。
    if (certificate.notAfterEpoch <= 0) {
        return true;
    }
    return certificate.notAfterEpoch > static_cast<long long>(std::time(nullptr));
}

bool IsProfileUsable(const Profile &profile)
{
    if (!FileExists(GetProfilePaths(profile).p7b)) {
        return false;
    }
    if (profile.notAfterEpoch <= 0) {
        return true;
    }
    return profile.notAfterEpoch > static_cast<long long>(std::time(nullptr));
}

std::string CertificateUnusableReason(const Certificate &certificate)
{
    if (!FileExists(GetCertificatePaths(certificate).p12) || !FileExists(GetCertificatePaths(certificate).cer)) {
        return "密钥库或证书文件缺失";
    }
    return "已于 " + ShowTime(certificate.notAfter) + " 过期";
}

// 本地已有该应用的签名材料时，材料所在的团队就是目标团队，多团队账号不必每次指定 --team。
std::string LocalTeamHint(const std::string &bundleName, const std::string &udid)
{
    std::string error;
    std::vector<Profile> profiles;
    if (LoadProfiles(profiles, error)) {
        const Profile *profile = FindProfile(profiles, bundleName, udid);
        if (profile != nullptr && !profile->teamId.empty()) {
            return profile->teamId;
        }
    }
    std::vector<Certificate> certificates;
    if (LoadCertificates(certificates, error) && certificates.size() == 1) {
        return certificates.front().teamId;
    }
    return std::string();
}

bool SelectTeam(const Credentials &credentials, const Options &options, const std::string &hint,
                std::string &teamId, std::string &error)
{
    std::vector<TeamInfo> teams;
    if (!GetTeams(credentials, teams, error)) {
        return false;
    }
    auto findTeam = [&](const std::string &id) -> const TeamInfo * {
        for (const auto &team : teams) {
            if (team.id == id) {
                return &team;
            }
        }
        return nullptr;
    };
    if (!options.team.empty()) {
        if (findTeam(options.team) == nullptr) {
            error = "指定的团队不存在或当前账号无权访问";
            return false;
        }
        teamId = options.team;
        return true;
    }
    if (!credentials.teamId.empty() && findTeam(credentials.teamId) != nullptr) {
        teamId = credentials.teamId;
        return true;
    }
    if (!hint.empty() && findTeam(hint) != nullptr) {
        teamId = hint;
        return true;
    }
    if (teams.size() == 1) {
        teamId = teams.front().id;
        return true;
    }
    std::string list;
    for (const auto &team : teams) {
        if (!list.empty()) {
            list += "、";
        }
        list += team.id;
        if (!team.name.empty()) {
            list += "（" + team.name + "）";
        }
    }
    error = "账号下有多个团队，请用 --team <团队ID> 指定目标团队，可选团队：" + list;
    return false;
}

// 调试证书是开发者身份凭证：本地已有可用证书就复用，只有本地没有可用证书时才生成密钥并申请新证书。
bool EnsureCertificate(const Options &options, const ToolPaths &tools, const Credentials &credentials,
                       bool authenticated, const std::string &teamId, Output &output, Certificate &certificate,
                       bool &reused, int &exitCode)
{
    reused = false;
    std::string error;
    std::vector<Certificate> certificates;
    if (!LoadCertificates(certificates, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    const Certificate *existing = teamId.empty() ? nullptr : FindCertificate(certificates, teamId);
    if (existing != nullptr && IsCertificateUsable(*existing)) {
        certificate = *existing;
        reused = true;
        if (!options.dryRun) {
            output.Text("复用调试证书 " + certificate.certName + "（团队 " + teamId + "，到期 " +
                        ShowTime(certificate.notAfter) + "），不为新包名重复申请证书。");
        }
        return true;
    }
    if (existing != nullptr) {
        output.Text("本地调试证书 " + existing->certName + " " + CertificateUnusableReason(*existing) +
                    "，需要重新申请一张调试证书。");
        output.Text("注意：重新申请会占用一个新的调试证书名额，每个账号最多 3 张。");
    }
    // 预演时没有团队就显示占位符，命令里的路径才看得出结构。
    Certificate draft;
    draft.teamId = teamId.empty() ? "<团队ID>" : teamId;
    draft.keystoreAlias = "debugKey";
    CertificatePaths paths = GetCertificatePaths(draft);
    std::vector<std::string> commands;
    // 密钥库与证书请求写入材料目录，目录必须先建好。
    if (!options.dryRun && !CreatePrivateDirectory(paths.directory, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    if (!GenerateKeyAndCsr(tools, paths.p12, paths.csr, "debugKey",
                           "C=CN,O=BetterHDC,OU=BetterHDC,CN=BetterHDC Debug", options.dryRun, commands, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    if (options.dryRun) {
        for (const auto &command : commands) {
            output.Command(command);
        }
        output.Command("AGC GET /api/ups/user-permission-service/v1/user-team-list");
        output.Command("AGC POST /api/cps/harmony-cert-manage/v1/cert/add");
        output.Command("AGC POST /api/amis/app-manage/v1/objects/url/reapply");
        certificate = draft;
        return true;
    }
    if (!authenticated) {
        output.Failure("尚未登录", "请先执行 bhdc login", "login-required");
        exitCode = 1;
        return false;
    }
    bool ok = false;
    std::string csr = ReadAll(paths.csr, ok);
    if (!ok || csr.empty()) {
        output.Failure("无法读取证书请求文件");
        exitCode = 1;
        return false;
    }
    CertInfo cert;
    std::string certName = "bhdc-" + teamId + "-" + RandomHex(4);
    if (!ApplyCert(credentials, teamId, csr, certName, cert, error)) {
        const bool quota = error.find("已达上限") != std::string::npos;
        output.Failure(error, quota ? "用 bhdc cert list 查看后在 AGC 删除不再使用的调试证书"
                                   : "请检查网络、账号的调试证书权限与 AGC 配额后重试",
                       quota ? "certificate-quota" : "agc");
        exitCode = 1;
        return false;
    }
    if (cert.objectId.empty()) {
        output.Failure("AGC 未返回证书对象标识");
        exitCode = 1;
        return false;
    }
    if (!CreatePrivateDirectory(paths.directory, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    if (!DownloadObject(credentials, teamId, cert.objectId, paths.cer, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    if (!RestrictFilePermissions(paths.cer, false, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    certificate.teamId = teamId;
    certificate.certId = cert.id;
    certificate.certName = cert.name.empty() ? certName : cert.name;
    certificate.keystoreAlias = "debugKey";
    certificate.createdAt = NowIso8601();
    if (cert.expireTime > 0) {
        certificate.notAfterEpoch = cert.expireTime;
        certificate.notAfter = EpochToIso8601(cert.expireTime);
    }
    certificates.erase(std::remove_if(certificates.begin(), certificates.end(),
                                      [&](const Certificate &item) { return item == certificate; }),
                       certificates.end());
    certificates.push_back(certificate);
    if (!SaveCertificates(certificates, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    output.Text("调试证书已签发：" + certificate.certName + "（到期 " + ShowTime(certificate.notAfter) + "）。");
    return true;
}

// Profile 与包名、设备绑定，一个应用最多 100 个，需要按包名分别申请。
bool EnsureProfile(const Options &options, const ToolPaths &tools, const Credentials &credentials,
                   const std::string &teamId, const Certificate &certificate, const std::string &bundleName,
                   const std::string &udid, Output &output, Profile &profile, bool &reused, int &exitCode)
{
    reused = false;
    std::string error;
    std::vector<Profile> profiles;
    if (!LoadProfiles(profiles, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    const Profile *existing = FindProfile(profiles, bundleName, udid);
    if (existing != nullptr && existing->teamId == certificate.teamId && !options.force && IsProfileUsable(*existing)) {
        profile = *existing;
        reused = true;
        if (!options.dryRun) {
            output.Text("复用 Profile（包名 " + bundleName + "，绑定设备 " + ShortUdid(udid) + "，到期 " +
                        ShowTime(profile.notAfter) + "）。使用 --force 可重新申请。");
        }
        return true;
    }
    Profile draft;
    draft.bundleName = bundleName;
    draft.udid = udid;
    draft.teamId = teamId;
    draft.certName = certificate.certName;
    ProfilePaths paths = GetProfilePaths(draft);
    if (options.dryRun) {
        output.Command("AGC GET /api/cps/device-manage/v1/device/list?start=1&pageSize=100&encodeFlag=0");
        output.Command("AGC POST /api/cps/device-manage/v1/device/add");
        output.Command("AGC POST /api/cps/provision-manage/v1/ide/test/provision/add");
        profile = draft;
        return true;
    }
    if (certificate.certId.empty()) {
        output.Failure("本地调试证书缺少 AGC 证书标识，无法为它申请 Profile",
                       "请删除 " + GetCertificatePaths(certificate).directory + " 后重新执行本命令");
        exitCode = 1;
        return false;
    }
    DeviceInfo device;
    std::string deviceName = "bhdc-" + ShortUdid(udid);
    if (!EnsureDevice(credentials, teamId, udid, deviceName, device, error)) {
        output.Failure(error, "请在 AGC 设备列表检查设备配额后重试", "agc");
        exitCode = 1;
        return false;
    }
    ProfileInfoAgc info;
    std::string profileName = "bhdc-" + bundleName + "-" + std::to_string(
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    if (!ApplyProfile(credentials, teamId, bundleName, certificate.certId, device.id, profileName, info, error)) {
        output.Failure(error, "请在 AGC 检查 Profile 配额与设备登记状态");
        exitCode = 1;
        return false;
    }
    if (!CreatePrivateDirectory(paths.directory, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    if (!DownloadFile(info.fileUrl, paths.p7b, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    if (!RestrictFilePermissions(paths.p7b, false, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    ProfileInfo parsed;
    if (!ParseProfile(tools, paths.p7b, parsed, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    profile = draft;
    profile.createdAt = NowIso8601();
    profile.notAfter = parsed.notAfter;
    profile.notAfterEpoch = parsed.notAfterEpoch;
    profiles.erase(std::remove_if(profiles.begin(), profiles.end(), [&](const Profile &item) { return item == profile; }),
                   profiles.end());
    profiles.push_back(profile);
    if (!SaveProfiles(profiles, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    output.Text("Profile 已签发：包名 " + bundleName + "，绑定设备 " + ShortUdid(udid) + "，到期 " +
                ShowTime(profile.notAfter) + "。");
    return true;
}

bool ApplySigning(const Options &options, const std::string &bundleName, const std::string &udid, Output &output,
                  SigningResult &result, int &exitCode)
{
    result = SigningResult();
    exitCode = 0;
    std::string error;
    ToolPaths tools = DiscoverTools();
    if (!tools.ok) {
        output.Failure(tools.error, "安装 HarmonyOS SDK 后重试");
        exitCode = 1;
        return false;
    }
    Credentials credentials;
    std::string teamId = options.team;
    const std::string hint = LocalTeamHint(bundleName, udid);
    if (options.dryRun) {
        if (!HasCredentials()) {
            output.Command("bhdc login");
        }
    } else {
        if (!LoadStoredCredentials(credentials, error)) {
            output.Failure(error, "请先执行 bhdc login");
            exitCode = 1;
            return false;
        }
        if (credentials.site != "CN") {
            output.Failure("当前版本只支持中国区账号", "请使用中国区华为账号登录", "unsupported");
            exitCode = 1;
            return false;
        }
        if (!SelectTeam(credentials, options, hint, teamId, error)) {
            output.Failure(error);
            exitCode = 1;
            return false;
        }
        credentials.teamId = teamId;
        if (!StoreCredentials(credentials, error)) {
            output.Failure(error);
            exitCode = 1;
            return false;
        }
    }
    Certificate certificate;
    if (!EnsureCertificate(options, tools, credentials, !options.dryRun, teamId, output, certificate,
                           result.reusedCertificate, exitCode)) {
        return false;
    }
    Profile profile;
    if (!EnsureProfile(options, tools, credentials, teamId, certificate, bundleName, udid, output, profile,
                       result.reusedProfile, exitCode)) {
        return false;
    }
    result.signing.certificate = certificate;
    result.signing.profile = profile;
    return true;
}

bool AskRisk(const Options &options, Output &output, bool &accepted, std::string &error)
{
    if (options.dryRun) {
        accepted = true;
        return true;
    }
    if (options.json && !options.yes) {
        error = "JSON 模式不会交互，首次登录请追加 --yes 明确接受风险";
        return false;
    }
    std::cerr << "bhdc login 复刻 DevEco Studio 自动签名的行为，使用未公开接口。" << std::endl;
    std::cerr << "账号存在被风控的可能；你可以拒绝，改用用户自备的签名材料。" << std::endl;
    if (options.yes) {
        accepted = true;
        return true;
    }
    std::cerr << "继续登录？[y/N] ";
    std::string answer;
    std::getline(std::cin, answer);
    std::transform(answer.begin(), answer.end(), answer.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    accepted = answer == "y" || answer == "yes";
    if (!accepted) {
        error = "已取消登录";
        return false;
    }
    return true;
}

bool Login(const Options &options, Output &output, int &exitCode)
{
    output.SetDefaultCode("login-required");
    std::string error;
    bool accepted = false;
    if (!AskRisk(options, output, accepted, error)) {
        output.Failure(error);
        exitCode = 1;
        return true;
    }
    int port = 0;
    CallbackServer server;
    std::string code = RandomHex(16);
    if (!server.Start(code, port, error)) {
        output.Failure(error, "请关闭占用本地端口的程序后重试");
        exitCode = 1;
        return true;
    }
    std::string url = BuildLoginUrl(port, code);
    if (options.dryRun) {
        server.Close();
        output.Command("open-browser " + url);
        output.Command("wait-loopback-callback 127.0.0.1:" + std::to_string(port));
        JsonValue root = JsonValue::Object();
        root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
        root["ok"] = JsonValue(true);
        root["dryRun"] = JsonValue(true);
        root["loginUrl"] = JsonValue(url);
        root["port"] = JsonValue(static_cast<double>(port));
        output.Success(root);
        exitCode = 0;
        return true;
    }
    output.Info("正在打开浏览器，请登录华为账号并允许授权。");
    if (!OpenBrowser(url)) {
        server.Close();
        output.Failure("无法打开系统浏览器", "请手动访问登录地址：" + url);
        exitCode = 1;
        return true;
    }
    CallbackResult callback = server.Wait(180);
    server.Close();
    if (!callback.ok) {
        output.Failure(callback.error.empty() ? "浏览器授权失败" : callback.error,
                       "请重新执行 bhdc login，并确认浏览器可以访问本地回调地址");
        exitCode = 1;
        return true;
    }
    std::string site = SiteFromCallback(callback.siteId);
    std::string jwt;
    if (!ExchangeTemporaryToken(callback.tempToken, site, jwt, error)) {
        output.Failure(error, "请确认网络可以访问 devecostudio.huawei.com 后重试");
        exitCode = 1;
        return true;
    }
    Credentials credentials;
    if (!ExchangeJwtToken(jwt, site, credentials, error)) {
        output.Failure(error, "请重新执行 bhdc login");
        exitCode = 1;
        return true;
    }
    if (!StoreCredentials(credentials, error)) {
        output.Failure(error);
        exitCode = 1;
        return true;
    }
    output.Text("登录成功。凭据已写入 " + GetStatePaths().credentialsFile);
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(true);
    root["uid"] = JsonValue(credentials.uid);
    root["site"] = JsonValue(credentials.site);
    root["credentialFile"] = JsonValue(GetStatePaths().credentialsFile);
    output.Success(root);
    exitCode = 0;
    return true;
}

// 需要确认的动作：交互终端上询问，非交互环境下直接失败，不等待输入。
enum class Confirmation { Proceeded, Declined, NoTerminal };

Confirmation ConfirmAction(const std::string &question)
{
#ifdef _WIN32
    bool terminal = _isatty(_fileno(stdin)) != 0;
#else
    bool terminal = isatty(STDIN_FILENO) != 0;
#endif
    if (!terminal) {
        return Confirmation::NoTerminal;
    }
    std::cerr << question << " [y/N] ";
    std::string answer;
    std::getline(std::cin, answer);
    std::transform(answer.begin(), answer.end(), answer.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return (answer == "y" || answer == "yes") ? Confirmation::Proceeded : Confirmation::Declined;
}

bool Logout(const Options &options, Output &output, int &exitCode)
{
    output.SetDefaultCode("io");
    std::string error;
    StatePaths paths = GetStatePaths();
    if (options.dryRun) {
        output.Command("delete " + paths.credentialsFile);
        JsonValue root = JsonValue::Object();
        root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
        root["ok"] = JsonValue(true);
        root["dryRun"] = JsonValue(true);
        root["credentialFile"] = JsonValue(paths.credentialsFile);
        root["remoteSessionRevoked"] = JsonValue(false);
        output.Success(root);
        exitCode = 0;
        return true;
    }
    if (!options.yes) {
        Confirmation confirmation = ConfirmAction("确认删除本机登录凭据？");
        if (confirmation == Confirmation::NoTerminal) {
            output.Failure("需要确认但没有交互终端", "在命令后加 --yes 重新执行", "confirmation-required");
            exitCode = 1;
            return true;
        }
        if (confirmation == Confirmation::Declined) {
            output.Failure("已取消退出登录", "确认后请追加 --yes 重新执行", "usage");
            exitCode = 1;
            return true;
        }
    }
    bool hadCredentials = HasCredentials();
    if (!DeleteCredentials(error)) {
        output.Failure(error);
        exitCode = 1;
        return true;
    }
    output.Text(hadCredentials ? "本地凭据已删除。" : "本地没有登录凭据。");
    output.Text("DevEco 登录会话没有公开的远端注销接口，浏览器中的华为账号会话需要由你在账号侧退出。");
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(true);
    root["hadCredentials"] = JsonValue(hadCredentials);
    root["remoteSessionRevoked"] = JsonValue(false);
    output.Success(root);
    exitCode = 0;
    return true;
}

bool DeviceUdid(const Options &options, const std::string &self, Output &output, int &exitCode)
{
    std::string udid;
    std::string error;
    if (!ReadDeviceUdid(self, options, output, udid, error)) {
        output.Failure(error, "请确认设备已连接、已解锁并允许 USB 调试", "device-not-found");
        exitCode = 1;
        return true;
    }
    output.Text(udid);
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(true);
    if (options.dryRun) {
        root["dryRun"] = JsonValue(true);
    }
    root["udid"] = JsonValue(udid);
    root["target"] = JsonValue(options.target);
    output.Success(root);
    exitCode = 0;
    return true;
}

bool CertApply(const Options &options, const std::string &self, Output &output, int &exitCode)
{
    output.SetDefaultCode("agc");
    std::string error;
    std::string bundle = options.bundle;
    if (bundle.empty() && options.positional.size() > 1) {
        bundle = options.positional[1];
    }
    if (bundle.empty()) {
        output.Failure("缺少包名", "用法：bhdc cert apply --bundle <包名>", "usage");
        exitCode = 2;
        return true;
    }
    std::string udid;
    if (!ReadDeviceUdid(self, options, output, udid, error)) {
        output.Failure(error, "请确认设备已连接、已解锁并允许 USB 调试", "device-not-found");
        exitCode = 1;
        return true;
    }
    SigningResult result;
    if (!ApplySigning(options, bundle, udid, output, result, exitCode)) {
        return true;
    }
    if (options.dryRun) {
        output.Text("预演完成，未写入文件。");
    } else if (result.reusedCertificate && result.reusedProfile) {
        output.Text("已存在有效签名材料，未重复申请。使用 --force 可重新申请 Profile。");
    }
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(true);
    if (options.dryRun) {
        root["dryRun"] = JsonValue(true);
    }
    root["reusedCertificate"] = JsonValue(result.reusedCertificate);
    root["reusedProfile"] = JsonValue(result.reusedProfile);
    root["teamId"] = JsonValue(result.signing.certificate.teamId);
    root["certName"] = JsonValue(result.signing.certificate.certName);
    root["certificateNotAfter"] = JsonValue(result.signing.certificate.notAfter);
    root["bundleName"] = JsonValue(result.signing.profile.bundleName);
    root["udid"] = JsonValue(result.signing.profile.udid);
    root["profileNotAfter"] = JsonValue(result.signing.profile.notAfter);
    root["certificateDir"] = JsonValue(GetCertificatePaths(result.signing.certificate).directory);
    root["profileDir"] = JsonValue(GetProfilePaths(result.signing.profile).directory);
    output.Success(root);
    exitCode = 0;
    return true;
}

std::string ShowEpoch(long long epoch)
{
    return epoch > 0 ? EpochToIso8601(epoch) : "未知";
}


// AGC 返回的时间字段是毫秒时间戳。
long long AgcEpoch(long long value)
{
    return value > 100000000000LL ? value / 1000 : value;
}

// 设备登记时间优先用 AGC 返回的日期字符串，其次是毫秒时间戳。
std::string ShowRegisteredAt(const DeviceInfo &device)
{
    if (!device.registeredAt.empty()) {
        return device.registeredAt.size() > 19 ? device.registeredAt.substr(0, 19) : device.registeredAt;
    }
    return ShowEpoch(AgcEpoch(device.createTime));
}


// 账号相关命令的前置检查：登录状态与中国区账号。
bool LoadAccount(Output &output, Credentials &credentials, int &exitCode)
{
    std::string error;
    if (!LoadStoredCredentials(credentials, error)) {
        output.Failure(error, "请先执行 bhdc login");
        exitCode = 1;
        return false;
    }
    if (credentials.site != "CN") {
        output.Failure("当前版本只支持中国区账号", "请使用中国区华为账号登录", "unsupported");
        exitCode = 1;
        return false;
    }
    return true;
}

std::string ExpiryStatus(long long notAfterEpoch, long long now, bool &expired, bool &soon)
{
    expired = notAfterEpoch > 0 && notAfterEpoch <= now;
    soon = notAfterEpoch > 0 && !expired && notAfterEpoch - now <= 30LL * 86400;
    if (notAfterEpoch == 0) {
        return "有效期未知";
    }
    if (expired) {
        return "已过期";
    }
    return soon ? "即将过期" : "有效";
}

bool CertList(const Options &options, Output &output, int &exitCode)
{
    output.SetDefaultCode("agc");
    std::string error;
    std::vector<Certificate> certificates;
    std::vector<Profile> profiles;
    if (!LoadCertificates(certificates, error) || !LoadProfiles(profiles, error)) {
        output.Failure(error);
        exitCode = 1;
        return true;
    }
    long long now = static_cast<long long>(std::time(nullptr));
    JsonValue certificateArray = JsonValue::Array();
    JsonValue profileArray = JsonValue::Array();
    if (certificates.empty() && profiles.empty()) {
        output.Text("本机没有调试证书与 Profile。");
    }
    for (const auto &certificate : certificates) {
        std::vector<std::string> bundles;
        for (const auto &profile : profiles) {
            if (profile.teamId == certificate.teamId &&
                std::find(bundles.begin(), bundles.end(), profile.bundleName) == bundles.end()) {
                bundles.push_back(profile.bundleName);
            }
        }
        bool expired = false;
        bool soon = false;
        std::string status = ExpiryStatus(certificate.notAfterEpoch, now, expired, soon);
        output.Text("证书  " + certificate.certName + "  团队 " + certificate.teamId + "  颁发 " +
                    ShowTime(certificate.createdAt) + "  到期 " + ShowTime(certificate.notAfter) + "  " + status +
                    "  被 " + std::to_string(bundles.size()) + " 个包名复用");
        if (expired || soon) {
            output.Text("重新申请：删除 " + GetCertificatePaths(certificate).directory +
                        " 后执行 bhdc cert apply --bundle <包名>，会占用一个新的证书名额");
        }
        JsonValue item = JsonValue::Object();
        item["teamId"] = JsonValue(certificate.teamId);
        item["certId"] = JsonValue(certificate.certId);
        item["certName"] = JsonValue(certificate.certName);
        item["keystoreAlias"] = JsonValue(certificate.keystoreAlias);
        item["createdAt"] = JsonValue(certificate.createdAt);
        item["expiresAt"] = JsonValue(certificate.notAfter);
        item["expired"] = JsonValue(expired);
        item["expiresSoon"] = JsonValue(soon);
        item["bundleCount"] = JsonValue(static_cast<double>(bundles.size()));
        item["directory"] = JsonValue(GetCertificatePaths(certificate).directory);
        certificateArray.MutableArray().push_back(item);
    }
    for (const auto &profile : profiles) {
        bool expired = false;
        bool soon = false;
        std::string status = ExpiryStatus(profile.notAfterEpoch, now, expired, soon);
        output.Text("Profile  " + profile.bundleName + "  设备 " + ShortUdid(profile.udid) + "  团队 " +
                    profile.teamId + "  证书 " + profile.certName + "  到期 " + ShowTime(profile.notAfter) + "  " +
                    status);
        if (expired || soon) {
            output.Text("重新申请：bhdc cert apply --bundle " + profile.bundleName + " --force");
        }
        JsonValue item = JsonValue::Object();
        item["bundleName"] = JsonValue(profile.bundleName);
        item["udid"] = JsonValue(profile.udid);
        item["teamId"] = JsonValue(profile.teamId);
        item["certName"] = JsonValue(profile.certName);
        item["createdAt"] = JsonValue(profile.createdAt);
        item["expiresAt"] = JsonValue(profile.notAfter);
        item["expired"] = JsonValue(expired);
        item["expiresSoon"] = JsonValue(soon);
        item["directory"] = JsonValue(GetProfilePaths(profile).directory);
        profileArray.MutableArray().push_back(item);
    }
    // 账号上的调试证书：名额、已用数量与每张证书的有效期。
    JsonValue teamArray = JsonValue::Array();
    Credentials credentials;
    std::vector<TeamInfo> teams;
    bool accountFailed = false;
    if (!options.dryRun) {
        std::string accountError;
        if (!LoadStoredCredentials(credentials, accountError)) {
            output.Text("账号证书：" + accountError);
            output.AddError("login-required", accountError, "bhdc login");
            accountFailed = true;
        } else if (credentials.site != "CN") {
            output.Text("账号证书：当前版本只支持中国区账号");
            output.AddError("unsupported", "当前版本只支持中国区账号", "使用中国区华为账号登录");
            accountFailed = true;
        } else if (!GetTeams(credentials, teams, accountError)) {
            output.Text("账号证书：" + accountError);
            output.AddError("agc", accountError, "bhdc doctor 查看体检结果");
            accountFailed = true;
        }
        for (const auto &team : teams) {
            std::vector<CertInfo> accountCerts;
            if (!ListCerts(credentials, team.id, accountCerts, accountError)) {
                output.Text("账号证书（团队 " + team.id + "）：" + accountError);
                accountFailed = true;
                continue;
            }
            int used = static_cast<int>(accountCerts.size());
            int remaining = std::max(0, DebugCertificateLimit - used);
            output.Text("账号调试证书（团队 " + team.id + " " + team.name + "）：名额 " +
                        std::to_string(DebugCertificateLimit) + " 张，已用 " + std::to_string(used) + " 张，剩余 " +
                        std::to_string(remaining) + " 张");
            JsonValue certItems = JsonValue::Array();
            for (const auto &cert : accountCerts) {
                bool referenced = false;
                for (const auto &local : certificates) {
                    if (local.teamId == team.id && !cert.id.empty() && local.certId == cert.id) {
                        referenced = true;
                    }
                }
                output.Text("  " + cert.name + "  颁发 " + ShowEpoch(AgcEpoch(cert.createTime)) + "  到期 " +
                            ShowEpoch(AgcEpoch(cert.expireTime)) + "  本机引用：" + (referenced ? "是" : "否"));
                JsonValue certItem = JsonValue::Object();
                certItem["id"] = JsonValue(cert.id);
                certItem["name"] = JsonValue(cert.name);
                certItem["createdAt"] = JsonValue(ShowEpoch(AgcEpoch(cert.createTime)));
                certItem["expiresAt"] = JsonValue(ShowEpoch(AgcEpoch(cert.expireTime)));
                certItem["referencedByLocal"] = JsonValue(referenced);
                certItems.MutableArray().push_back(certItem);
            }
            if (remaining <= 0) {
                output.Text("名额已用满：申请新证书前先用 bhdc cert delete <证书ID> 删除不再使用的证书。");
            }
            JsonValue teamItem = JsonValue::Object();
            teamItem["teamId"] = JsonValue(team.id);
            teamItem["teamName"] = JsonValue(team.name);
            teamItem["certLimit"] = JsonValue(static_cast<double>(DebugCertificateLimit));
            teamItem["used"] = JsonValue(static_cast<double>(used));
            teamItem["remaining"] = JsonValue(static_cast<double>(remaining));
            teamItem["certificates"] = certItems;
            teamArray.MutableArray().push_back(teamItem);
        }
    }
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(!accountFailed);
    if (options.dryRun) {
        root["dryRun"] = JsonValue(true);
    }
    root["certificates"] = certificateArray;
    root["profiles"] = profileArray;
    root["teams"] = teamArray;
    output.Success(root);
    exitCode = accountFailed ? 1 : 0;
    return true;
}

bool Sign(const Options &options, const std::string &self, Output &output, int &exitCode)
{
    output.SetDefaultCode("signing");
    std::string error;
    if (options.hap.empty()) {
        output.Failure("缺少 HAP 路径", "用法：bhdc sign <hap> [--out <路径>]", "usage");
        exitCode = 2;
        return true;
    }
    if (!FileExists(options.hap)) {
        output.Failure("找不到 HAP 文件：" + options.hap);
        exitCode = 1;
        return true;
    }
    HapInfo info;
    if (!options.bundle.empty()) {
        info.bundleName = options.bundle;
    } else if (!ReadHapInfo(options.hap, info, error)) {
        output.Failure(error, "请确认文件是有效的 HAP，或用 --bundle 指定包名");
        exitCode = 1;
        return true;
    }
    std::string bundle = info.bundleName;
    std::string udid;
    if (!ReadDeviceUdid(self, options, output, udid, error)) {
        output.Failure(error, "签名需要设备 UDID，请连接设备并用 --target 指定目标设备");
        exitCode = 1;
        return true;
    }
    ToolPaths tools = DiscoverTools();
    if (!tools.ok) {
        output.Failure(tools.error, "安装 HarmonyOS SDK 后重试");
        exitCode = 1;
        return true;
    }
    std::vector<Certificate> certificates;
    std::vector<Profile> profiles;
    if (!LoadCertificates(certificates, error) || !LoadProfiles(profiles, error)) {
        output.Failure(error);
        exitCode = 1;
        return true;
    }
    SigningMaterial material;
    const Profile *profile = FindProfile(profiles, bundle, udid);
    const Certificate *certificate = profile == nullptr ? nullptr : FindCertificate(certificates, profile->teamId);
    if (profile != nullptr && certificate != nullptr) {
        material.profile = *profile;
        material.certificate = *certificate;
        if (!options.dryRun && (!IsProfileUsable(material.profile) || !IsCertificateUsable(material.certificate))) {
            output.Failure("签名材料已过期或文件不完整", "请执行 bhdc cert apply --bundle " + bundle);
            exitCode = 1;
            return true;
        }
    } else if (options.dryRun) {
        material.profile.bundleName = bundle;
        material.profile.udid = udid;
        material.certificate.keystoreAlias = "debugKey";
    } else {
        output.Failure("缺少该包名与设备的签名材料", "请执行 bhdc cert apply --bundle " + bundle);
        exitCode = 1;
        return true;
    }
    std::string outputPath = options.output;
    if (outputPath.empty()) {
        StatePaths state = GetStatePaths();
        outputPath = state.outputDir + "/" + Stem(options.hap) + "-signed.hap";
    }
    std::error_code code;
    if (std::filesystem::exists(Utf8Path(outputPath), code) &&
        std::filesystem::equivalent(Utf8Path(options.hap), Utf8Path(outputPath), code)) {
        output.Failure("签名输出不能覆盖原始 HAP", "请用 --out 指定新的输出路径");
        exitCode = 1;
        return true;
    }
    std::vector<std::string> commands;
    if (!SignHap(tools, material, options.hap, outputPath, options.compatibleVersion, options.dryRun, commands,
                 error)) {
        output.Failure(error, "请检查签名材料与 HAP 后重试");
        exitCode = 1;
        return true;
    }
    if (!VerifyHap(tools, outputPath, options.dryRun, commands, error)) {
        output.Failure(error, "请检查签名材料与 HAP 后重试");
        exitCode = 1;
        return true;
    }
    for (const auto &command : commands) {
        output.Command(command);
    }
    output.Text(options.dryRun ? "预演完成，未写入文件。" : "签名并验签成功：" + outputPath);
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(true);
    if (options.dryRun) {
        root["dryRun"] = JsonValue(true);
    }
    root["bundleName"] = JsonValue(bundle);
    root["udid"] = JsonValue(udid);
    root["output"] = JsonValue(outputPath);
    root["verified"] = JsonValue(!options.dryRun);
    output.Success(root);
    exitCode = 0;
    return true;
}

bool CertDelete(const Options &options, Output &output, int &exitCode)
{
    output.SetDefaultCode("agc");
    std::string error;
    std::string certId = options.positional.size() > 1 ? options.positional[1] : "";
    if (certId.empty()) {
        output.Failure("缺少证书 ID", "用法：bhdc cert delete <证书ID> [--team <团队ID>] [--yes]");
        exitCode = 2;
        return true;
    }
    if (!options.dryRun) {
        Credentials credentials;
        if (!LoadAccount(output, credentials, exitCode)) {
            return true;
        }
        std::string teamId;
        const std::string hint;
        if (!SelectTeam(credentials, options, hint, teamId, error)) {
            output.Failure(error);
            exitCode = 1;
            return true;
        }
        std::vector<CertInfo> certs;
        if (!ListCerts(credentials, teamId, certs, error)) {
            output.Failure(error);
            exitCode = 1;
            return true;
        }
        const CertInfo *target = nullptr;
        for (const auto &cert : certs) {
            if (cert.id == certId || cert.name == certId) {
                target = &cert;
                break;
            }
        }
        if (target == nullptr) {
            output.Failure("账号上没有这张调试证书：" + certId, "用 bhdc cert list 查看证书 ID 与名称");
            exitCode = 1;
            return true;
        }
        output.Info("即将删除团队 " + teamId + " 的调试证书 " + target->name + "（颁发 " +
                    ShowEpoch(AgcEpoch(target->createTime)) + "，到期 " + ShowEpoch(AgcEpoch(target->expireTime)) +
                    "）。");
        if (!options.yes) {
            Confirmation confirmation = ConfirmAction("确认删除该调试证书？");
            if (confirmation == Confirmation::NoTerminal) {
                output.Failure("需要确认但没有交互终端", "在命令后加 --yes 重新执行", "confirmation-required");
                exitCode = 1;
                return true;
            }
            if (confirmation == Confirmation::Declined) {
                output.Failure("已取消删除", "确认后请追加 --yes 重新执行", "usage");
                exitCode = 1;
                return true;
            }
        }
        if (!DeleteCert(credentials, teamId, target->id, error)) {
            output.Failure(error, "请检查账号的调试证书权限后重试");
            exitCode = 1;
            return true;
        }
        // 本机材料同步清理：证书被删除后，引用它的 Profile 也需要重新申请。
        std::vector<Certificate> certificates;
        std::vector<Profile> profiles;
        if (LoadCertificates(certificates, error) && LoadProfiles(profiles, error)) {
            std::string removed;
            std::vector<std::string> staleProfiles;
            for (const auto &local : certificates) {
                if (local.teamId != teamId || local.certId != target->id) {
                    continue;
                }
                std::error_code code;
                std::filesystem::remove_all(Utf8Path(GetCertificatePaths(local).directory), code);
                removed = local.certName;
                for (const auto &profile : profiles) {
                    if (profile.teamId == teamId) {
                        staleProfiles.push_back(profile.bundleName);
                    }
                }
            }
            if (!removed.empty()) {
                certificates.erase(std::remove_if(certificates.begin(), certificates.end(),
                                                  [&](const Certificate &item) {
                                                      return item.teamId == teamId && item.certId == target->id;
                                                  }),
                                   certificates.end());
                if (!SaveCertificates(certificates, error)) {
                    output.Failure(error);
                    exitCode = 1;
                    return true;
                }
                output.Text("本机证书材料已删除：" + removed + "。");
                if (!staleProfiles.empty()) {
                    std::string bundles;
                    for (const auto &bundle : staleProfiles) {
                        if (!bundles.empty()) {
                            bundles += "、";
                        }
                        bundles += bundle;
                    }
                    output.Text("该团队下的 Profile 需要重新申请：" + bundles +
                                "；执行 bhdc cert apply --bundle <包名> --force 即可，重新申请 Profile 不占用证书名额。");
                }
            }
        }
        output.Text("调试证书已删除。重新申请会占用一个新的调试证书名额，每个账号最多 3 张。");
        JsonValue root = JsonValue::Object();
        root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
        root["ok"] = JsonValue(true);
        root["certId"] = JsonValue(target->id);
        root["certName"] = JsonValue(target->name);
        root["teamId"] = JsonValue(teamId);
        output.Success(root);
        exitCode = 0;
        return true;
    }
    output.Command("AGC DELETE /api/cps/harmony-cert-manage/v1/cert/delete {\"certIds\":[\"" + certId + "\"]}");
    output.Text("预演完成，未删除证书。");
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(true);
    root["dryRun"] = JsonValue(true);
    root["certId"] = JsonValue(certId);
    output.Success(root);
    exitCode = 0;
    return true;
}

// 账号下某个团队的设备列表：readable 为假表示没有读到，不能据此判断设备未登记。
struct AccountTeam {
    TeamInfo team;
    std::vector<DeviceInfo> devices;
    bool readable = false;
    std::string error;
};

// 读取账号下各团队的设备列表；返回是否有任意一个团队读取成功。
bool ReadAccountTeams(const Credentials &credentials, std::vector<AccountTeam> &accountTeams, std::string &error)
{
    accountTeams.clear();
    std::vector<TeamInfo> teams;
    if (!GetTeams(credentials, teams, error)) {
        return false;
    }
    bool anyReadable = false;
    for (const auto &team : teams) {
        AccountTeam entry;
        entry.team = team;
        entry.readable = ListDevices(credentials, team.id, entry.devices, entry.error);
        anyReadable = anyReadable || entry.readable;
        accountTeams.push_back(entry);
    }
    return anyReadable;
}

// 本机设备登记在哪个团队；账号不可读时返回空字符串，调用方据此区分未登记与读不到。
std::string FindRegisteredTeam(const std::vector<AccountTeam> &accountTeams, const std::string &udid)
{
    for (const auto &entry : accountTeams) {
        if (!entry.readable) {
            continue;
        }
        for (const auto &device : entry.devices) {
            if (device.udid == NormalizeUdid(udid)) {
                return entry.team.id;
            }
        }
    }
    return "";
}

bool DeviceList(const Options &options, const std::string &self, Output &output, int &exitCode)
{
    output.SetDefaultCode("agc");
    std::string error;
    std::vector<TargetEntry> targets;
    if (options.dryRun) {
        output.Command("AGC GET /api/cps/device-manage/v1/device/list?start=1&pageSize=100&encodeFlag=0");
        output.Text("预演完成，未读取账号设备。");
        JsonValue root = JsonValue::Object();
        root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
        root["ok"] = JsonValue(true);
        root["dryRun"] = JsonValue(true);
        output.Success(root);
        exitCode = 0;
        return true;
    }
    if (!ReadTargets(self, targets, error)) {
        output.Failure(error);
        exitCode = 1;
        return true;
    }
    Credentials credentials;
    std::vector<AccountTeam> accountTeams;
    std::string accountError;
    std::string accountMessage;
    bool accountReady = false;
    if (!LoadStoredCredentials(credentials, accountError)) {
        accountMessage = accountError;
        output.AddError("login-required", accountError, "bhdc login");
    } else if (credentials.site != "CN") {
        accountMessage = "当前版本只支持中国区账号";
        output.AddError("unsupported", "当前版本只支持中国区账号", "使用中国区华为账号登录");
    } else if (!ReadAccountTeams(credentials, accountTeams, accountError)) {
        accountMessage = accountError;
        output.AddError("agc", accountError, "bhdc doctor 查看体检结果");
    } else {
        accountReady = true;
    }

    output.Text("本机连接设备：" + std::to_string(targets.size()) + " 台");
    JsonValue targetArray = JsonValue::Array();
    for (const auto &target : targets) {
        std::string registered;
        if (accountReady) {
            std::string udid;
            if (ReadDeviceUdidQuiet(self, target.key, udid, error)) {
                registered = FindRegisteredTeam(accountTeams, udid);
            }
        }
        std::string state = "  账号不可读，无法判断登记状态";
        if (accountReady) {
            state = registered.empty() ? "  未登记到账号" : "  已登记到团队 " + registered;
        }
        output.Text("  " + target.key + "  " + target.type + "  " + target.status +
                    (target.authorized ? "  已授权" : "  未授权") + state);
        JsonValue item = JsonValue::Object();
        item["connectKey"] = JsonValue(target.key);
        item["connType"] = JsonValue(target.type);
        item["status"] = JsonValue(target.status);
        item["authorized"] = JsonValue(target.authorized);
        item["registeredTeam"] = JsonValue(registered);
        targetArray.MutableArray().push_back(item);
    }

    JsonValue teamArray = JsonValue::Array();
    if (!accountMessage.empty()) {
        output.Text("账号设备：" + accountMessage);
    }
    for (const auto &entry : accountTeams) {
        if (!entry.readable) {
            output.Text("账号设备（团队 " + entry.team.id + "）：" + entry.error);
            continue;
        }
        int used = static_cast<int>(entry.devices.size());
        output.Text("账号设备（团队 " + entry.team.id + " " + entry.team.name + "）：名额 " +
                    std::to_string(DeviceLimit) + " 台，已登记 " + std::to_string(used) + " 台，剩余 " +
                    std::to_string(std::max(0, DeviceLimit - used)) + " 台");
        JsonValue deviceItems = JsonValue::Array();
        for (const auto &device : entry.devices) {
            output.Text("  " + ShortUdid(device.udid) + "  " + device.name + "  登记时间 " +
                        ShowRegisteredAt(device));
            JsonValue item = JsonValue::Object();
            item["udid"] = JsonValue(device.udid);
            item["id"] = JsonValue(device.id);
            item["name"] = JsonValue(device.name);
            item["registeredAt"] = JsonValue(ShowRegisteredAt(device));
            deviceItems.MutableArray().push_back(item);
        }
        JsonValue teamItem = JsonValue::Object();
        teamItem["teamId"] = JsonValue(entry.team.id);
        teamItem["teamName"] = JsonValue(entry.team.name);
        teamItem["deviceLimit"] = JsonValue(static_cast<double>(DeviceLimit));
        teamItem["registered"] = JsonValue(static_cast<double>(used));
        teamItem["devices"] = deviceItems;
        teamArray.MutableArray().push_back(teamItem);
    }
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(accountReady);
    root["targets"] = targetArray;
    root["teams"] = teamArray;
    output.Success(root);
    exitCode = accountReady ? 0 : 1;
    return true;
}

bool DeviceRegister(const Options &options, const std::string &self, Output &output, int &exitCode)
{
    output.SetDefaultCode("agc");
    std::string error;
    std::string udid;
    if (!options.dryRun && !ReadDeviceUdid(self, options, output, udid, error)) {
        output.Failure(error, "请确认设备已连接、已解锁并允许 USB 调试", "device-not-found");
        exitCode = 1;
        return true;
    }
    if (options.dryRun) {
        output.Command("AGC GET /api/cps/device-manage/v1/device/list?start=1&pageSize=100&encodeFlag=0");
        output.Command("AGC POST /api/cps/device-manage/v1/device/add");
        output.Text("预演完成，未登记设备。");
        JsonValue root = JsonValue::Object();
        root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
        root["ok"] = JsonValue(true);
        root["dryRun"] = JsonValue(true);
        output.Success(root);
        exitCode = 0;
        return true;
    }
    Credentials credentials;
    if (!LoadAccount(output, credentials, exitCode)) {
        return true;
    }
    std::string teamId;
    const std::string hint;
    if (!SelectTeam(credentials, options, hint, teamId, error)) {
        output.Failure(error);
        exitCode = 1;
        return true;
    }
    std::vector<DeviceInfo> devices;
    if (!ListDevices(credentials, teamId, devices, error)) {
        output.Failure(error);
        exitCode = 1;
        return true;
    }
    bool registered = false;
    for (const auto &device : devices) {
        if (device.udid == NormalizeUdid(udid)) {
            registered = true;
            output.Text("设备已登记到团队 " + teamId + "（" + device.name + "，登记时间 " +
                        ShowRegisteredAt(device) + "），不重复占用名额。");
            JsonValue root = JsonValue::Object();
            root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
            root["ok"] = JsonValue(true);
            root["registered"] = JsonValue(false);
            root["deviceId"] = JsonValue(device.id);
            root["teamId"] = JsonValue(teamId);
            output.Success(root);
            exitCode = 0;
            return true;
        }
    }
    if (static_cast<int>(devices.size()) >= DeviceLimit) {
        output.Failure("账号设备名额已用满：" + std::to_string(DeviceLimit) + " 台",
                       "删除不再使用的设备后重试，或换一个团队");
        exitCode = 1;
        return true;
    }
    DeviceInfo device;
    std::string deviceName = "bhdc-" + ShortUdid(udid);
    if (!EnsureDevice(credentials, teamId, udid, deviceName, device, error)) {
        output.Failure(error, "请在 AGC 设备列表检查设备名额后重试");
        exitCode = 1;
        return true;
    }
    output.Text("设备已登记到团队 " + teamId + "：" + device.name + "。设备登记上限 " +
                std::to_string(DeviceLimit) + " 台。");
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(true);
    root["registered"] = JsonValue(true);
    root["deviceId"] = JsonValue(device.id);
    root["deviceName"] = JsonValue(device.name);
    root["teamId"] = JsonValue(teamId);
    output.Success(root);
    exitCode = 0;
    return true;
}

struct DoctorCheck {
    std::string name;
    std::string status;
    std::string detail;
    std::string fix;
};

const char *StatusLabel(const std::string &status)
{
    if (status == "pass") {
        return "通过";
    }
    if (status == "warn") {
        return "警告";
    }
    return "失败";
}

bool Doctor(const Options &options, const std::string &self, Output &output, int &exitCode)
{
    std::vector<DoctorCheck> checks;
    auto add = [&](const std::string &name, const std::string &status, const std::string &detail,
                   const std::string &fix = "") { checks.push_back({name, status, detail, fix}); };
    std::string error;

    Credentials credentials;
    bool loggedIn = LoadStoredCredentials(credentials, error);
    if (!loggedIn) {
        add("凭据", "fail", error, "bhdc login");
    } else if (credentials.createdAt.empty()) {
        add("凭据", "pass", "已登录", "");
    } else {
        add("凭据", "pass", "已登录，创建于 " + credentials.createdAt, "");
    }

    if (!loggedIn) {
        add("账号实名", "warn", "未登录，无法读取实名状态", "bhdc login");
    } else if (!credentials.realNameKnown) {
        add("账号实名", "warn", "凭据中没有实名状态，重新登录后可知", "bhdc login");
    } else if (credentials.realName) {
        add("账号实名", "pass", "已完成实名认证", "");
    } else {
        add("账号实名", "fail", "账号未完成实名认证，调试证书有效期只有 14 天",
            "在 AppGallery Connect 完成实名认证后执行 bhdc login");
    }

    bool accountReady = loggedIn && credentials.site == "CN";
    std::vector<TeamInfo> teams;
    if (!loggedIn) {
        add("调试证书名额", "warn", "未登录，无法读取账号证书", "bhdc login");
    } else if (credentials.site != "CN") {
        add("调试证书名额", "fail", "当前版本只支持中国区账号", "使用中国区华为账号登录");
    } else if (!GetTeams(credentials, teams, error)) {
        add("调试证书名额", "warn", error, "确认网络可以访问 AppGallery Connect 后重试");
    } else {
        // 名额按团队计算，逐团队判断，某个团队用满不代表其他团队也用满。
        int bestRemaining = -1;
        std::string bestTeam;
        std::string fullTeams;
        for (const auto &team : teams) {
            std::vector<CertInfo> certs;
            if (!ListCerts(credentials, team.id, certs, error)) {
                continue;
            }
            int used = static_cast<int>(certs.size());
            int remaining = std::max(0, DebugCertificateLimit - used);
            if (remaining <= 0) {
                if (!fullTeams.empty()) {
                    fullTeams += "、";
                }
                fullTeams += team.name.empty() ? team.id : team.name;
            }
            if (remaining > bestRemaining) {
                bestRemaining = remaining;
                bestTeam = team.name.empty() ? team.id : team.name;
            }
        }
        if (bestRemaining < 0) {
            add("调试证书名额", "warn", "无法读取账号上的调试证书", "bhdc cert list 查看后由 AGC 确认");
        } else if (bestRemaining <= 0) {
            add("调试证书名额", "fail",
                "所有团队的名额都已用满：每个团队上限 " + std::to_string(DebugCertificateLimit) + " 张",
                "bhdc cert list 查看后在 AGC 删除不再使用的调试证书，或用 bhdc cert delete <证书ID> 删除");
        } else if (!fullTeams.empty()) {
            add("调试证书名额", "warn",
                "团队 " + fullTeams + " 名额已用满；团队 " + bestTeam + " 还有 " + std::to_string(bestRemaining) +
                    " 个名额",
                "申请证书时用 --team 指定还有名额的团队");
        } else {
            add("调试证书名额", "pass",
                "团队 " + bestTeam + " 还有 " + std::to_string(bestRemaining) + " 个名额", "");
        }
    }

    std::vector<TargetEntry> targets;
    bool deviceReady = ReadTargets(self, targets, error);
    if (!deviceReady) {
        add("设备连接", "fail", error, "bhdc kill 后重试");
    } else if (targets.empty()) {
        add("设备连接", "fail", "未检测到已连接的设备", "连接 USB 数据线并在设备上允许 USB 调试");
    } else {
        std::string unauthorized;
        for (const auto &target : targets) {
            if (!target.authorized) {
                unauthorized = target.key;
            }
        }
        if (unauthorized.empty()) {
            add("设备连接", "pass", std::to_string(targets.size()) + " 台设备已连接并授权", "");
        } else {
            add("设备连接", "fail", "设备 " + unauthorized + " 未授权 USB 调试", "在设备上允许 USB 调试后重试");
        }
    }

    if (!accountReady) {
        add("设备登记", "warn", "未登录，无法读取账号设备", "bhdc login");
    } else if (targets.empty()) {
        add("设备登记", "warn", "没有可比对的本机设备", "连接设备后重试");
    } else {
        std::string udid;
        std::string target = options.target.empty() ? targets.front().key : options.target;
        if (!ReadDeviceUdidQuiet(self, target, udid, error)) {
            add("设备登记", "warn", error, "确认设备已解锁并允许 USB 调试");
        } else {
            std::vector<AccountTeam> accountTeams;
            std::string accountError;
            if (!ReadAccountTeams(credentials, accountTeams, accountError)) {
                add("设备登记", "warn", "无法读取账号设备：" + accountError,
                    "确认网络可以访问 AppGallery Connect 后重试");
            } else {
                std::string registeredTeam;
                std::string registeredAt;
                for (const auto &entry : accountTeams) {
                    if (!entry.readable) {
                        continue;
                    }
                    for (const auto &device : entry.devices) {
                        if (device.udid == NormalizeUdid(udid)) {
                            registeredTeam = entry.team.id;
                            registeredAt = ShowRegisteredAt(device);
                        }
                    }
                }
                if (registeredTeam.empty()) {
                    add("设备登记", "fail", "设备未登记到账号，无法申请包含该设备的 Profile", "bhdc device register");
                } else {
                    add("设备登记", "pass", "已登记到团队 " + registeredTeam + "，登记时间 " + registeredAt, "");
                }
            }
        }
    }

    ToolPaths tools = DiscoverTools();
    if (tools.ok) {
        add("签名工具", "pass", "Java 与 hap-sign-tool 可用", "");
    } else {
        add("签名工具", "fail", tools.error,
            "安装 HarmonyOS SDK，或用 BHDC_HAP_SIGN_TOOL 指定 hap-sign-tool.jar");
    }

    std::vector<Certificate> certificates;
    std::vector<Profile> profiles;
    bool materialLoaded = LoadCertificates(certificates, error) && LoadProfiles(profiles, error);
    if (!materialLoaded) {
        add("本机材料", "fail", error, "删除 ~/.bhdc 下的清单文件后重新执行 bhdc cert apply");
    } else if (certificates.empty() && profiles.empty()) {
        add("本机材料", "warn", "本机没有调试证书与 Profile", "bhdc cert apply --bundle <包名>");
    } else {
        long long now = static_cast<long long>(std::time(nullptr));
        std::string expired;
        for (const auto &certificate : certificates) {
            if (certificate.notAfterEpoch > 0 && certificate.notAfterEpoch <= now) {
                expired = certificate.certName;
            }
        }
        if (!expired.empty()) {
            add("本机材料", "fail", "调试证书 " + expired + " 已过期",
                "删除 ~/.bhdc/certificates 下对应目录后执行 bhdc cert apply --bundle <包名>，会占用新的证书名额");
        } else if (profiles.empty()) {
            add("本机材料", "warn", "有调试证书但没有 Profile", "bhdc cert apply --bundle <包名>");
        } else {
            add("本机材料", "pass", std::to_string(certificates.size()) + " 张证书，" +
                                        std::to_string(profiles.size()) + " 个 Profile，均在有效期内", "");
        }
    }

    std::string hap = options.hap;
    if (hap.empty() && !options.positional.empty()) {
        hap = options.positional.front();
    }
    if (hap.empty()) {
        add("安装包", "warn", "未指定安装包", "bhdc doctor <hap>");
    } else if (!FileExists(hap)) {
        add("安装包", "fail", "找不到安装包：" + hap, "");
    } else {
        HapInfo info;
        if (!ReadHapInfo(hap, info, error)) {
            add("安装包", "fail", error, "确认文件是有效的 HAP");
        } else {
            std::string detail = "包名 " + info.bundleName;
            if (!info.versionName.empty()) {
                detail += "，版本 " + info.versionName + "（" + std::to_string(info.versionCode) + "）";
            }
            if (!info.moduleName.empty()) {
                detail += "，模块 " + info.moduleName + "（" + info.moduleType + "）";
            }
            if (info.minApiVersion > 0) {
                detail += "，最低 API " + std::to_string(info.minApiVersion);
            }
            add("安装包", "pass", detail, "");
        }
    }

    bool failed = false;
    JsonValue array = JsonValue::Array();
    for (const auto &check : checks) {
        if (check.status == "fail") {
            failed = true;
        }
        output.Text(check.name + "  " + StatusLabel(check.status) + "  " + check.detail);
        if (check.status == "fail" && !check.fix.empty()) {
            output.Text("  修复：" + check.fix);
        }
        JsonValue item = JsonValue::Object();
        item["name"] = JsonValue(check.name);
        item["status"] = JsonValue(check.status);
        item["detail"] = JsonValue(check.detail);
        if (!check.fix.empty()) {
            item["fix"] = JsonValue(check.fix);
        }
        array.MutableArray().push_back(item);
    }
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(!failed);
    root["checks"] = array;
    output.Success(root);
    exitCode = failed ? 1 : 0;
    return true;
}

std::string TranslateBmError(const std::string &text, const std::string &bundle)
{
    if (text.find("9568322") != std::string::npos) {
        return "Profile 未包含当前设备；请执行 bhdc cert apply --bundle " + bundle + " --force 重新申请。";
    }
    if (text.find("9568332") != std::string::npos) {
        return "设备已安装应用与新包签名不一致；请执行 bhdc uninstall " + bundle + " 卸载旧版本后重试。";
    }
    if (text.find("9568289") != std::string::npos) {
        return "应用申请了未授权的权限；请调整模块权限并重新申请 Profile。";
    }
    if (text.find("9568320") != std::string::npos || text.find("9568319") != std::string::npos ||
        text.find("9568321") != std::string::npos || text.find("9568324") != std::string::npos) {
        return "安装包未签名或签名无效；请重新签名后再安装。";
    }
    if (text.find("9568263") != std::string::npos) {
        return "设备已安装更高版本；请先执行 bhdc uninstall " + bundle + " 卸载旧版本后重试。";
    }
    if (text.find("9568386") != std::string::npos) {
        return "应用未安装，无法卸载。";
    }
    if (text.find("9568393") != std::string::npos) {
        return "代码签名校验失败：构建所用的 SDK 过旧，或与设备系统版本不匹配；请用较新的 SDK 重新构建并重新签名。";
    }
    if (text.find("9568297") != std::string::npos) {
        return "安装包要求的最低系统版本高于设备当前系统版本；请降低兼容版本后重新构建，或换用系统版本更高的设备。";
    }
    if (text.find("9568448") != std::string::npos) {
        return "整包签名不完整：含共享包的安装包需要连同主包一起签名；请按主包在前的顺序重新签名。";
    }
    return "";
}

struct PackagePlan {
    std::string path;
    HapInfo info;
    bool shared = false;
};

// 主包必须先于共享包签名与安装，否则共享包的权限不会随主包生效。
bool OrderPackages(const Options &options, std::vector<PackagePlan> &plans, std::string &error)
{
    std::vector<std::string> paths = options.packages;
    if (paths.empty() && !options.hap.empty()) {
        paths.push_back(options.hap);
    }
    if (paths.empty()) {
        error = "缺少 HAP 路径";
        return false;
    }
    for (const auto &path : paths) {
        if (!FileExists(path)) {
            error = "找不到 HAP 文件：" + path;
            return false;
        }
        PackagePlan plan;
        plan.path = path;
        if (paths.size() == 1 && !options.bundle.empty()) {
            plan.info.bundleName = options.bundle;
        } else if (!ReadHapInfo(path, plan.info, error)) {
            error = "无法读取安装包 " + path + "：" + error;
            return false;
        }
        plan.shared = plan.info.moduleType == "hsp" || plan.info.moduleType == "shared";
        plans.push_back(plan);
    }
    std::stable_sort(plans.begin(), plans.end(), [](const PackagePlan &left, const PackagePlan &right) {
        return !left.shared && right.shared;
    });
    return true;
}

bool InstallAutoSign(const Options &options, const std::string &self, Output &output, int &exitCode)
{
    output.SetDefaultCode("install");
    std::string error;
    std::vector<PackagePlan> plans;
    if (!OrderPackages(options, plans, error)) {
        output.Failure(error, "用法：bhdc install --auto-sign <hap> [hap ...]");
        exitCode = options.packages.empty() && options.hap.empty() ? 2 : 1;
        return true;
    }
    std::string udid;
    if (!ReadDeviceUdid(self, options, output, udid, error)) {
        output.Failure(error, "请确认设备已连接并授权 USB 调试");
        exitCode = 1;
        return true;
    }
    ToolPaths tools = DiscoverTools();
    if (!tools.ok) {
        output.Failure(tools.error, "安装 HarmonyOS SDK 后重试");
        exitCode = 1;
        return true;
    }
    // 签名材料按主包的包名申请，共享包与主包共用同一份证书与 Profile。
    std::string bundle = plans.front().info.bundleName;
    SigningResult result;
    if (!ApplySigning(options, bundle, udid, output, result, exitCode)) {
        return true;
    }
    SigningMaterial material = result.signing;
    StatePaths state = GetStatePaths();
    std::vector<std::string> commands;
    for (const auto &plan : plans) {
        std::string signedPath = state.outputDir + "/" + Stem(plan.path) + "-signed.hap";
        if (!SignHap(tools, material, plan.path, signedPath, options.compatibleVersion, options.dryRun, commands,
                     error)) {
            output.Failure(error, "请检查签名材料与 HAP 后重试");
            exitCode = 1;
            return true;
        }
        if (!VerifyHap(tools, signedPath, options.dryRun, commands, error)) {
            output.Failure(error, "请检查签名材料与 HAP 后重试");
            exitCode = 1;
            return true;
        }
        std::vector<std::string> installArguments = TargetArguments(self, options.target);
        installArguments.push_back("install");
        installArguments.push_back("-r");
        installArguments.push_back(signedPath);
        commands.push_back(FormatCommand(installArguments));
    }
    if (options.dryRun) {
        for (const auto &command : commands) {
            output.Command(command);
        }
        output.Text("预演完成，未写入文件，未安装。");
        JsonValue root = JsonValue::Object();
        root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
        root["ok"] = JsonValue(true);
        root["dryRun"] = JsonValue(true);
        root["bundleName"] = JsonValue(bundle);
        root["udid"] = JsonValue(udid);
        output.Success(root);
        exitCode = 0;
        return true;
    }
    for (const auto &command : commands) {
        output.Command(command);
    }
    JsonValue packageArray = JsonValue::Array();
    bool allInstalled = true;
    for (size_t index = 0; index < plans.size(); ++index) {
        const PackagePlan &plan = plans[index];
        std::string signedPath = state.outputDir + "/" + Stem(plan.path) + "-signed.hap";
        std::vector<std::string> installArguments = TargetArguments(self, options.target);
        installArguments.push_back("install");
        installArguments.push_back("-r");
        installArguments.push_back(signedPath);
        ProcessResult installResult = RunProcess(installArguments, 300);
        if (!installResult.started) {
            output.Failure("无法启动安装命令");
            exitCode = 1;
            return true;
        }
        std::string installOutput = installResult.output + installResult.error;
        if (!options.json && !installOutput.empty()) {
            std::cerr << installOutput;
            if (installOutput.back() != '\n') {
                std::cerr << std::endl;
            }
        }
        bool ok = installResult.exitCode == 0;
        std::string action;
        if (!ok) {
            allInstalled = false;
            action = TranslateBmError(installOutput, plan.info.bundleName);
            if (action.empty()) {
                action = "请检查设备状态、签名材料与安装包版本。";
            }
        }
        output.Text((ok ? "安装成功：" : "安装失败：") + plan.path +
                    (ok ? "" : "  " + action));
        JsonValue item = JsonValue::Object();
        item["path"] = JsonValue(plan.path);
        item["bundleName"] = JsonValue(plan.info.bundleName);
        item["shared"] = JsonValue(plan.shared);
        item["output"] = JsonValue(signedPath);
        item["exitCode"] = JsonValue(static_cast<double>(installResult.exitCode));
        item["installed"] = JsonValue(ok);
        if (!ok) {
            item["action"] = JsonValue(action);
        }
        packageArray.MutableArray().push_back(item);
        if (!ok) {
            break;
        }
    }
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(allInstalled);
    root["bundleName"] = JsonValue(bundle);
    root["udid"] = JsonValue(udid);
    root["packages"] = packageArray;
    output.Success(root);
    exitCode = allInstalled ? 0 : 1;
    return true;
}

}  // namespace

bool TryRun(int argc, const char **argv, int &exitCode)
{
    if (argc < 2) {
        return false;
    }
    std::string command = argv[1];
    if (command == "--version") {
        std::cout << VersionLine() << std::endl;
        std::cout << TargetLine() << std::endl;
        exitCode = 0;
        return true;
    }
    bool autoSign = false;
    if (command == "install") {
        for (int i = 2; i < argc; ++i) {
            if (std::string(argv[i]) == "--auto-sign") {
                autoSign = true;
                break;
            }
        }
        if (!autoSign) {
            return false;
        }
    } else if (command != "help" && command != "login" && command != "logout" && command != "device" &&
               command != "cert" && command != "sign" && command != "doctor") {
        return false;
    }

    Options options;
    std::string error;
    if (!ParseOptions(argc, argv, options, error)) {
        bool jsonRequested = false;
        for (int i = 2; i < argc; ++i) {
            if (std::string(argv[i]) == "--json") {
                jsonRequested = true;
            }
        }
        Output output(jsonRequested);
        output.Failure(error, "bhdc help --json 查看命令与参数", "usage");
        exitCode = 2;
        return true;
    }
    if (command == "sign" || command == "install") {
        if (options.hap.empty() && !options.positional.empty()) {
            options.hap = options.positional.front();
        }
    }
    if (command == "install") {
        options.packages = options.positional;
    }
    Output output(options.json);
    std::string self = ExecutablePath(argv[0]);
    if (command == "help" || options.help) {
        std::string key = command;
        if (command == "device" || command == "cert") {
            key = options.positional.empty() ? command : command + " " + options.positional.front();
        }
        if (command == "install") {
            key = "install --auto-sign";
        }
        const SpecCommand *spec = FindCommand(key);
        if (spec == nullptr) {
            spec = FindCommand(command);
        }
        if (options.json) {
            output.Success(RenderSchema());
        } else if (spec != nullptr && command != "help") {
            std::cout << RenderCommandHelp(*spec);
        } else {
            std::cout << RenderCommandList();
        }
        exitCode = 0;
        return true;
    }
    if (command == "login") {
        return Login(options, output, exitCode);
    }
    if (command == "logout") {
        return Logout(options, output, exitCode);
    }
    if (command == "device") {
        if (options.positional.empty()) {
            output.Failure("用法：bhdc device udid|list|register", "查看设备：bhdc targets");
            exitCode = 2;
            return true;
        }
        const std::string &sub = options.positional.front();
        if (sub == "udid") {
            return DeviceUdid(options, self, output, exitCode);
        }
        if (sub == "list") {
            return DeviceList(options, self, output, exitCode);
        }
        if (sub == "register") {
            return DeviceRegister(options, self, output, exitCode);
        }
        output.Failure("未知 device 子命令：" + sub, "用法：bhdc device udid|list|register");
        exitCode = 2;
        return true;
    }
    if (command == "cert") {
        if (options.positional.empty()) {
            output.Failure("用法：bhdc cert apply|list|delete", "查看材料：bhdc cert list");
            exitCode = 2;
            return true;
        }
        const std::string &sub = options.positional.front();
        if (sub == "list") {
            return CertList(options, output, exitCode);
        }
        if (sub == "apply") {
            return CertApply(options, self, output, exitCode);
        }
        if (sub == "delete") {
            return CertDelete(options, output, exitCode);
        }
        output.Failure("未知 cert 子命令：" + sub, "用法：bhdc cert apply|list|delete");
        exitCode = 2;
        return true;
    }
    if (command == "doctor") {
        return Doctor(options, self, output, exitCode);
    }
    if (command == "sign") {
        return Sign(options, self, output, exitCode);
    }
    if (command == "install") {
        return InstallAutoSign(options, self, output, exitCode);
    }
    return false;
}

}  // namespace Better
}  // namespace Hdc
