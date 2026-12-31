#include "commands.h"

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
    std::vector<std::string> positional;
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
            if (!commands.empty()) {
                JsonValue list = JsonValue::Array();
                for (const auto &command : commands) {
                    list.MutableArray().push_back(JsonValue(command));
                }
                root["commands"] = list;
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

    void Failure(const std::string &message, const std::string &action = "")
    {
        if (json) {
            JsonValue root = JsonValue::Object();
            root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
            root["ok"] = JsonValue(false);
            root["error"] = JsonValue(message);
            root["action"] = JsonValue(action);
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
        }
    }

    bool IsJson() const { return json; }

private:
    bool json;
    std::vector<std::string> commands;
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
    return argv0 == nullptr ? "betterhdc" : argv0;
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
    return std::filesystem::path(path).stem().string();
}

std::string Extension(const std::string &path)
{
    return std::filesystem::path(path).extension().string();
}

std::string ReadAll(const std::string &path, bool &ok)
{
    std::ifstream stream(path, std::ios::binary);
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
    return std::filesystem::is_regular_file(path, code);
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

bool GetTargetKey(const std::string &self, const Options &options, std::string &target, std::string &error)
{
    if (options.dryRun) {
        target = options.target;
        return true;
    }
    struct TargetEntry {
        std::string key;
        std::string status;
        bool authorized = true;
    };
    std::vector<TargetEntry> entries;
    ProcessResult result = RunProcess({self, "targets", "--json"}, 30);
    JsonValue root;
    bool parsed = false;
    if (result.started && result.exitCode == 0 && JsonValue::Parse(result.output, root)) {
        const JsonValue &targets = root.Get("targets");
        if (targets.IsArray()) {
            parsed = true;
            for (const auto &item : targets.AsArray()) {
                if (!item.IsObject()) {
                    continue;
                }
                TargetEntry entry;
                entry.key = item.GetString("connectKey");
                entry.status = item.GetString("status");
                if (item.Get("authorized").IsBool()) {
                    entry.authorized = item.Get("authorized").AsBool();
                }
                if (!entry.key.empty()) {
                    entries.push_back(entry);
                }
            }
        }
    }
    if (!parsed) {
        ProcessResult listResult = RunProcess({self, "list", "targets", "-v"}, 30);
        if (!listResult.started || listResult.exitCode != 0) {
            error = "无法获取设备列表，请确认 hdc 服务可以启动";
            return false;
        }
        std::istringstream stream(listResult.output + listResult.error);
        std::string line;
        while (std::getline(stream, line)) {
            std::istringstream fields(line);
            std::vector<std::string> parts;
            std::string part;
            while (fields >> part) {
                parts.push_back(part);
            }
            if (parts.size() < 3 || parts[0] == "[Empty]") {
                continue;
            }
            TargetEntry entry;
            entry.key = parts[0];
            entry.status = parts[2];
            entry.authorized = entry.status == "Connected";
            entries.push_back(entry);
        }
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

bool ReadDeviceUdid(const std::string &self, const Options &options, Output &output, std::string &udid,
                    std::string &error)
{
    std::string target;
    if (!GetTargetKey(self, options, target, error)) {
        return false;
    }
    std::vector<std::string> arguments = TargetArguments(self, target);
    arguments.push_back("shell");
    arguments.push_back("bm");
    arguments.push_back("get");
    arguments.push_back("-u");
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
    std::string text = result.output + result.error;
    std::istringstream stream(text);
    std::string line;
    std::string candidate;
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
            candidate = trimmed;
            break;
        }
    }
    if (candidate.size() != 64) {
        error = "设备未返回有效 UDID，请确认设备已解锁并允许 USB 调试";
        return false;
    }
    std::transform(candidate.begin(), candidate.end(), candidate.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    udid = candidate;
    return true;
}

bool IsMaterialUsable(const Material &material)
{
    if (material.notAfterEpoch <= 0) {
        return false;
    }
    if (material.notAfterEpoch <= static_cast<long long>(std::time(nullptr))) {
        return false;
    }
    MaterialPaths paths = GetMaterialPaths(material);
    return FileExists(paths.p12) && FileExists(paths.cer) && FileExists(paths.p7b);
}

bool SelectTeam(const Credentials &credentials, const Options &options, std::string &teamId, std::string &error)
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
    if (teams.size() == 1) {
        teamId = teams.front().id;
        return true;
    }
    std::string ids;
    for (const auto &team : teams) {
        if (!ids.empty()) {
            ids += "、";
        }
        ids += team.id;
    }
    error = "账号下有多个团队，请用 --team <团队ID> 指定目标团队";
    teamId = ids;
    return false;
}

bool ApplyMaterial(const Options &options, const std::string &self, const std::string &bundleName,
                   const std::string &udid, Output &output, Material &result, bool &reused, int &exitCode)
{
    reused = false;
    exitCode = 0;
    std::string error;
    std::vector<Material> materials;
    if (!LoadMaterials(materials, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    const Material *existing = FindMaterial(materials, bundleName, udid);
    if (existing != nullptr && !options.force && IsMaterialUsable(*existing)) {
        result = *existing;
        reused = true;
        return true;
    }

    ToolPaths tools = DiscoverTools();
    if (!tools.ok) {
        output.Failure(tools.error, "安装 HarmonyOS SDK 后重试");
        exitCode = 1;
        return false;
    }

    Material draft;
    draft.bundleName = bundleName;
    draft.udid = udid;
    draft.teamId = options.team;
    draft.keystoreAlias = "debugKey";
    MaterialPaths paths = GetMaterialPaths(draft);

    if (options.dryRun) {
        if (!HasCredentials()) {
            output.Command("betterhdc login");
        }
        std::vector<std::string> commands;
        if (!GenerateKeyAndCsr(tools, paths.p12, paths.csr, "debugKey",
                               "C=CN,O=BetterHDC,OU=BetterHDC,CN=BetterHDC Debug", true, commands, error)) {
            output.Failure(error);
            exitCode = 1;
            return false;
        }
        for (const auto &command : commands) {
            output.Command(command);
        }
        output.Command("AGC GET /api/ups/user-permission-service/v1/user-team-list");
        output.Command("AGC GET /api/cps/device-manage/v1/device/list?start=1&pageSize=100&encodeFlag=0");
        output.Command("AGC POST /api/cps/device-manage/v1/device/add");
        output.Command("AGC POST /api/cps/harmony-cert-manage/v1/cert/add");
        output.Command("AGC POST /api/amis/app-manage/v1/objects/url/reapply");
        output.Command("AGC POST /api/cps/provision-manage/v1/ide/test/provision/add");
        result = draft;
        return true;
    }

    Credentials credentials;
    if (!LoadStoredCredentials(credentials, error)) {
        output.Failure(error, "请先执行 betterhdc login");
        exitCode = 1;
        return false;
    }
    if (credentials.site != "CN") {
        output.Failure("当前版本只支持中国区账号", "请使用中国区华为账号登录");
        exitCode = 1;
        return false;
    }
    std::string teamId;
    if (!SelectTeam(credentials, options, teamId, error)) {
        output.Failure(error, "请用 --team <团队ID> 指定团队后重试");
        exitCode = 1;
        return false;
    }
    credentials.teamId = teamId;
    if (!StoreCredentials(credentials, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }

    if (options.force) {
        std::error_code code;
        std::filesystem::remove(paths.p12, code);
        std::filesystem::remove(paths.csr, code);
        std::filesystem::remove(paths.cer, code);
        std::filesystem::remove(paths.p7b, code);
    }
    if (!CreatePrivateDirectory(paths.directory, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    std::vector<std::string> generatedCommands;
    if (!GenerateKeyAndCsr(tools, paths.p12, paths.csr, "debugKey",
                           "C=CN,O=BetterHDC,OU=BetterHDC,CN=BetterHDC Debug", false, generatedCommands, error)) {
        output.Failure(error);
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

    DeviceInfo device;
    std::string deviceName = "betterhdc-" + udid.substr(0, 8);
    if (!EnsureDevice(credentials, teamId, udid, deviceName, device, error)) {
        output.Failure(error, "请在 AGC 设备列表检查设备配额后重试");
        exitCode = 1;
        return false;
    }
    CertInfo cert;
    std::string certName = "betterhdc-" + bundleName + "-" + RandomHex(4);
    if (!ApplyCert(credentials, teamId, csr, certName, cert, error)) {
        output.Failure(error, "请在 AGC 调试证书页面检查配额");
        exitCode = 1;
        return false;
    }
    if (cert.objectId.empty()) {
        output.Failure("AGC 未返回证书对象标识");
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

    ProfileInfoAgc profile;
    std::string profileName = "betterhdc-" + bundleName + "-" + std::to_string(
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    if (!ApplyProfile(credentials, teamId, bundleName, cert.id, device.id, profileName, profile, error)) {
        output.Failure(error, "请在 AGC 检查 Profile 配额与设备登记状态");
        exitCode = 1;
        return false;
    }
    if (!DownloadFile(profile.fileUrl, paths.p7b, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    if (!RestrictFilePermissions(paths.p7b, false, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    ProfileInfo profileInfo;
    if (!ParseProfile(tools, paths.p7b, profileInfo, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }

    Material material;
    material.bundleName = bundleName;
    material.udid = udid;
    material.teamId = teamId;
    material.certId = cert.id;
    material.certName = cert.name.empty() ? certName : cert.name;
    material.keystoreAlias = "debugKey";
    material.createdAt = NowIso8601();
    material.notAfter = profileInfo.notAfter;
    material.notAfterEpoch = profileInfo.notAfterEpoch;
    materials.erase(std::remove_if(materials.begin(), materials.end(),
                                   [&](const Material &item) { return item == material; }),
                    materials.end());
    materials.push_back(material);
    if (!SaveMaterials(materials, error)) {
        output.Failure(error);
        exitCode = 1;
        return false;
    }
    result = material;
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
    std::cerr << "betterhdc login 复刻 DevEco Studio 自动签名的行为，使用未公开接口。" << std::endl;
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
                       "请重新执行 betterhdc login，并确认浏览器可以访问本地回调地址");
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
        output.Failure(error, "请重新执行 betterhdc login");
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

bool Logout(const Options &options, Output &output, int &exitCode)
{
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
        output.Failure(error, "请确认设备已连接、已解锁并允许 USB 调试");
        exitCode = 1;
        return true;
    }
    output.Text(udid);
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(true);
    root["udid"] = JsonValue(udid);
    root["target"] = JsonValue(options.target);
    output.Success(root);
    exitCode = 0;
    return true;
}

bool CertApply(const Options &options, const std::string &self, Output &output, int &exitCode)
{
    std::string error;
    std::string bundle = options.bundle;
    if (bundle.empty() && options.positional.size() > 1) {
        bundle = options.positional[1];
    }
    if (bundle.empty()) {
        output.Failure("缺少包名", "用法：betterhdc cert apply --bundle <包名>");
        exitCode = 2;
        return true;
    }
    std::string udid;
    if (!ReadDeviceUdid(self, options, output, udid, error)) {
        output.Failure(error, "请确认设备已连接、已解锁并允许 USB 调试");
        exitCode = 1;
        return true;
    }
    Material material;
    bool reused = false;
    if (!ApplyMaterial(options, self, bundle, udid, output, material, reused, exitCode)) {
        return true;
    }
    output.Text(reused ? "已存在有效签名材料，未重复申请。使用 --force 可重新申请。"
                       : "证书与 Profile 已保存到 " + GetMaterialPaths(material).directory);
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(true);
    root["reused"] = JsonValue(reused);
    root["bundleName"] = JsonValue(material.bundleName);
    root["udid"] = JsonValue(material.udid);
    root["materialDir"] = JsonValue(GetMaterialPaths(material).directory);
    root["createdAt"] = JsonValue(material.createdAt);
    root["expiresAt"] = JsonValue(material.notAfter);
    output.Success(root);
    exitCode = 0;
    return true;
}

bool CertList(const Options &options, Output &output, int &exitCode)
{
    std::string error;
    std::vector<Material> materials;
    if (!LoadMaterials(materials, error)) {
        output.Failure(error);
        exitCode = 1;
        return true;
    }
    ToolPaths tools = DiscoverTools();
    long long now = static_cast<long long>(std::time(nullptr));
    JsonValue array = JsonValue::Array();
    if (materials.empty()) {
        output.Text("没有本机签名材料。");
    }
    for (auto &material : materials) {
        bool profileValid = false;
        if (tools.ok && !options.dryRun) {
            ProfileInfo profile;
            MaterialPaths paths = GetMaterialPaths(material);
            if (FileExists(paths.p7b) && ParseProfile(tools, paths.p7b, profile, error)) {
                profileValid = true;
                if (profile.notAfterEpoch > 0) {
                    material.notAfterEpoch = profile.notAfterEpoch;
                    material.notAfter = profile.notAfter;
                }
            }
        }
        bool expired = material.notAfterEpoch > 0 && material.notAfterEpoch <= now;
        bool soon = material.notAfterEpoch > 0 && !expired && material.notAfterEpoch - now <= 30LL * 86400;
        MaterialPaths paths = GetMaterialPaths(material);
        std::string status = expired ? "已过期" : (soon ? "即将过期" : "有效");
        if (material.notAfterEpoch == 0) {
            status = "有效期未知";
        }
        output.Text(material.bundleName + "  " + material.udid + "  " +
                    (material.notAfter.empty() ? "未知" : material.notAfter) + "  " + status);
        if (expired || soon) {
            output.Text("续期：betterhdc cert apply --bundle " + material.bundleName);
        }
        JsonValue item = JsonValue::Object();
        item["bundleName"] = JsonValue(material.bundleName);
        item["udid"] = JsonValue(material.udid);
        item["teamId"] = JsonValue(material.teamId);
        item["certName"] = JsonValue(material.certName);
        item["createdAt"] = JsonValue(material.createdAt);
        item["expiresAt"] = JsonValue(material.notAfter);
        item["expired"] = JsonValue(expired);
        item["expiresSoon"] = JsonValue(soon);
        item["profileValid"] = JsonValue(profileValid);
        item["materialDir"] = JsonValue(paths.directory);
        if (expired || soon) {
            item["renewCommand"] = JsonValue("betterhdc cert apply --bundle " + material.bundleName);
        }
        array.MutableArray().push_back(item);
    }
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(true);
    if (options.dryRun) {
        root["dryRun"] = JsonValue(true);
    }
    root["materials"] = array;
    output.Success(root);
    exitCode = 0;
    return true;
}

bool Sign(const Options &options, const std::string &self, Output &output, int &exitCode)
{
    std::string error;
    if (options.hap.empty()) {
        output.Failure("缺少 HAP 路径", "用法：betterhdc sign <hap> [--out <路径>]");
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
    std::vector<Material> materials;
    if (!LoadMaterials(materials, error)) {
        output.Failure(error);
        exitCode = 1;
        return true;
    }
    Material material;
    const Material *found = FindMaterial(materials, bundle, udid);
    if (found != nullptr) {
        material = *found;
        if (!options.dryRun && !IsMaterialUsable(material)) {
            output.Failure("签名材料已过期或文件不完整", "请执行 betterhdc cert apply --bundle " + bundle);
            exitCode = 1;
            return true;
        }
    } else if (options.dryRun) {
        material.bundleName = bundle;
        material.udid = udid;
        material.keystoreAlias = "debugKey";
    } else {
        output.Failure("缺少该包名与设备的签名材料", "请执行 betterhdc cert apply --bundle " + bundle);
        exitCode = 1;
        return true;
    }
    std::string outputPath = options.output;
    if (outputPath.empty()) {
        StatePaths state = GetStatePaths();
        outputPath = state.outputDir + "/" + Stem(options.hap) + "-signed.hap";
    }
    std::error_code code;
    if (std::filesystem::exists(outputPath, code) &&
        std::filesystem::equivalent(options.hap, outputPath, code)) {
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

std::string TranslateBmError(const std::string &text, const std::string &bundle)
{
    if (text.find("9568322") != std::string::npos) {
        return "Profile 未包含当前设备；请执行 betterhdc cert apply --bundle " + bundle + " --force 重新申请。";
    }
    if (text.find("9568332") != std::string::npos) {
        return "设备已安装应用与新包签名不一致；请执行 betterhdc uninstall " + bundle + " 卸载旧版本后重试。";
    }
    if (text.find("9568289") != std::string::npos) {
        return "应用申请了未授权的权限；请调整模块权限并重新申请 Profile。";
    }
    if (text.find("9568320") != std::string::npos || text.find("9568319") != std::string::npos ||
        text.find("9568321") != std::string::npos || text.find("9568324") != std::string::npos) {
        return "安装包未签名或签名无效；请重新签名后再安装。";
    }
    if (text.find("9568263") != std::string::npos) {
        return "设备已安装更高版本；请先执行 betterhdc uninstall " + bundle + " 卸载旧版本后重试。";
    }
    if (text.find("9568386") != std::string::npos) {
        return "应用未安装，无法卸载。";
    }
    return "";
}

bool InstallAutoSign(const Options &options, const std::string &self, Output &output, int &exitCode)
{
    std::string error;
    if (options.hap.empty()) {
        output.Failure("缺少 HAP 路径", "用法：betterhdc install --auto-sign <hap>");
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
    Material material;
    bool reused = false;
    if (!ApplyMaterial(options, self, bundle, udid, output, material, reused, exitCode)) {
        return true;
    }
    StatePaths state = GetStatePaths();
    std::string signedPath = state.outputDir + "/" + Stem(options.hap) + "-signed.hap";
    std::vector<std::string> commands;
    if (!SignHap(tools, material, options.hap, signedPath, options.compatibleVersion, options.dryRun, commands,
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
        root["output"] = JsonValue(signedPath);
        output.Success(root);
        exitCode = 0;
        return true;
    }
    for (const auto &command : commands) {
        output.Command(command);
    }
    ProcessResult installResult = RunProcess(installArguments, 300);
    if (!installResult.started) {
        output.Failure("无法启动安装命令");
        exitCode = 1;
        return true;
    }
    std::string installOutput = installResult.output + installResult.error;
    if (!options.json && !installOutput.empty()) {
        std::cerr << installOutput;
        if (!installOutput.empty() && installOutput.back() != '\n') {
            std::cerr << std::endl;
        }
    }
    bool ok = installResult.exitCode == 0;
    std::string action;
    if (!ok) {
        action = TranslateBmError(installOutput, bundle);
        if (action.empty()) {
            action = "请检查设备状态、签名材料与安装包版本。";
        }
    }
    output.Text(ok ? "安装成功。" : action);
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    root["ok"] = JsonValue(ok);
    root["bundleName"] = JsonValue(bundle);
    root["udid"] = JsonValue(udid);
    root["output"] = JsonValue(signedPath);
    root["verified"] = JsonValue(true);
    root["exitCode"] = JsonValue(static_cast<double>(installResult.exitCode));
    if (!ok) {
        root["error"] = JsonValue("安装失败");
        root["action"] = JsonValue(action);
    }
    output.Success(root);
    exitCode = ok ? 0 : 1;
    return true;
}

}  // namespace

bool TryRun(int argc, const char **argv, int &exitCode)
{
    if (argc < 2) {
        return false;
    }
    std::string command = argv[1];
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
    } else if (command != "login" && command != "logout" && command != "device" && command != "cert" &&
               command != "sign") {
        return false;
    }

    Options options;
    std::string error;
    if (!ParseOptions(argc, argv, options, error)) {
        Output output(false);
        output.Failure(error);
        exitCode = 2;
        return true;
    }
    if (command == "sign" || command == "install") {
        if (options.hap.empty() && !options.positional.empty()) {
            options.hap = options.positional.front();
        }
    }
    Output output(options.json);
    std::string self = ExecutablePath(argv[0]);
    if (options.help) {
        output.Info("用法：");
        if (command == "login") {
            output.Info("  betterhdc login [--yes] [--json] [--dry-run]");
        } else if (command == "logout") {
            output.Info("  betterhdc logout [--json] [--dry-run]");
        } else if (command == "device") {
            output.Info("  betterhdc device udid [--target <设备>] [--json] [--dry-run]");
        } else if (command == "cert") {
            output.Info("  betterhdc cert apply --bundle <包名> [--force] [--team <团队ID>] [--target <设备>] [--json] [--dry-run]");
            output.Info("  betterhdc cert list [--json] [--dry-run]");
        } else if (command == "sign") {
            output.Info("  betterhdc sign <hap> [--out <路径>] [--bundle <包名>] [--target <设备>] [--json] [--dry-run]");
        } else if (command == "install") {
            output.Info("  betterhdc install --auto-sign <hap> [--bundle <包名>] [--target <设备>] [--json] [--dry-run]");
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
        if (options.positional.empty() || options.positional.front() != "udid") {
            output.Failure("用法：betterhdc device udid [--target <设备>]", "查看设备：betterhdc targets");
            exitCode = 2;
            return true;
        }
        return DeviceUdid(options, self, output, exitCode);
    }
    if (command == "cert") {
        if (options.positional.empty()) {
            output.Failure("用法：betterhdc cert apply|list", "查看材料：betterhdc cert list");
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
        output.Failure("未知 cert 子命令：" + sub);
        exitCode = 2;
        return true;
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
