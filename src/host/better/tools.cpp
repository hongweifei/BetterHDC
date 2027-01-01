#include "tools.h"

#include "json.h"
#include "runner.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <zlib.h>

namespace Hdc {
namespace Better {

namespace {

const JsonValue *FindObject(const JsonValue &value, const std::string &key)
{
    if (value.IsObject()) {
        const JsonValue &child = value.Get(key);
        if (!child.IsNull()) {
            return &child;
        }
        for (const auto &item : value.AsObject()) {
            const JsonValue *found = FindObject(item.second, key);
            if (found != nullptr) {
                return found;
            }
        }
    } else if (value.IsArray()) {
        for (const auto &item : value.AsArray()) {
            const JsonValue *found = FindObject(item, key);
            if (found != nullptr) {
                return found;
            }
        }
    }
    return nullptr;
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

// 版本号字段可能是数字，也可能是数字字符串。
long long ValueOf(const JsonValue &value)
{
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

uint32_t ReadU32(const std::string &data, size_t offset)
{
    return static_cast<uint32_t>(static_cast<unsigned char>(data[offset])) |
           (static_cast<uint32_t>(static_cast<unsigned char>(data[offset + 1])) << 8) |
           (static_cast<uint32_t>(static_cast<unsigned char>(data[offset + 2])) << 16) |
           (static_cast<uint32_t>(static_cast<unsigned char>(data[offset + 3])) << 24);
}

uint16_t ReadU16(const std::string &data, size_t offset)
{
    return static_cast<uint16_t>(static_cast<unsigned char>(data[offset])) |
           static_cast<uint16_t>(static_cast<unsigned char>(data[offset + 1]) << 8);
}

bool InflateRaw(const std::string &input, size_t uncompressedSize, std::string &output, std::string &error)
{
    if (uncompressedSize == 0 || uncompressedSize > 64 * 1024 * 1024) {
        error = "HAP 中 module.json 的大小无效";
        return false;
    }
    z_stream stream = {};
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
        error = "无法初始化解压模块";
        return false;
    }
    output.assign(uncompressedSize, '\0');
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.data()));
    stream.avail_in = static_cast<uInt>(input.size());
    stream.next_out = reinterpret_cast<Bytef *>(output.data());
    stream.avail_out = static_cast<uInt>(output.size());
    int result = inflate(&stream, Z_FINISH);
    size_t produced = stream.total_out;
    inflateEnd(&stream);
    if (result != Z_STREAM_END || produced != uncompressedSize) {
        error = "HAP 中的 module.json 解压失败";
        return false;
    }
    output.resize(produced);
    return true;
}

bool FindZipEntry(const std::string &data, const std::string &wanted, std::string &content, std::string &error)
{
    if (data.size() < 22) {
        error = "HAP 文件过小";
        return false;
    }
    size_t eocd = std::string::npos;
    size_t begin = data.size() > 65557 ? data.size() - 65557 : 0;
    for (size_t i = data.size() - 22; i >= begin; --i) {
        if (ReadU32(data, i) == 0x06054b50) {
            eocd = i;
            break;
        }
        if (i == 0) {
            break;
        }
    }
    if (eocd == std::string::npos) {
        error = "HAP 不是有效的 ZIP 包";
        return false;
    }
    uint16_t entries = ReadU16(data, eocd + 10);
    uint32_t centralOffset = ReadU32(data, eocd + 16);
    size_t position = centralOffset;
    for (uint16_t index = 0; index < entries && position + 46 <= data.size(); ++index) {
        if (ReadU32(data, position) != 0x02014b50) {
            break;
        }
        uint16_t method = ReadU16(data, position + 10);
        uint32_t compressedSize = ReadU32(data, position + 20);
        uint32_t uncompressedSize = ReadU32(data, position + 24);
        uint16_t nameLength = ReadU16(data, position + 28);
        uint16_t extraLength = ReadU16(data, position + 30);
        uint16_t commentLength = ReadU16(data, position + 32);
        uint32_t localOffset = ReadU32(data, position + 42);
        if (position + 46 + nameLength > data.size()) {
            break;
        }
        std::string name = data.substr(position + 46, nameLength);
        position += 46 + nameLength + extraLength + commentLength;
        if (name != wanted) {
            continue;
        }
        if (localOffset + 30 > data.size() || ReadU32(data, localOffset) != 0x04034b50) {
            error = "HAP 中的 module.json 位置无效";
            return false;
        }
        uint16_t localName = ReadU16(data, localOffset + 26);
        uint16_t localExtra = ReadU16(data, localOffset + 28);
        size_t dataOffset = static_cast<size_t>(localOffset) + 30 + localName + localExtra;
        if (dataOffset + compressedSize > data.size()) {
            error = "HAP 中的 module.json 数据不完整";
            return false;
        }
        std::string raw = data.substr(dataOffset, compressedSize);
        if (method == 0) {
            content = raw;
            return true;
        }
        if (method == 8) {
            return InflateRaw(raw, uncompressedSize, content, error);
        }
        error = "HAP 中的 module.json 使用了不支持的压缩方式";
        return false;
    }
    error = "HAP 中缺少 module.json";
    return false;
}

std::string RedactCommand(const std::vector<std::string> &arguments)
{
    std::vector<std::string> display = arguments;
    for (size_t i = 0; i + 1 < display.size(); ++i) {
        if (display[i] == "-keyPwd" || display[i] == "-keystorePwd") {
            display[i + 1] = "<redacted>";
        }
    }
    return FormatCommand(display);
}

std::string UniqueTempPath(const std::string &suffix)
{
    std::error_code code;
    auto directory = std::filesystem::temp_directory_path(code);
    if (code) {
        directory = std::filesystem::current_path(code);
    }
    auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    return (directory / ("bhdc-" + std::to_string(stamp) + suffix)).string();
}

}  // namespace

std::string FormatCommand(const std::vector<std::string> &arguments)
{
    std::string out;
    for (const auto &argument : arguments) {
        if (!out.empty()) {
            out += " ";
        }
        bool quote = argument.empty() || argument.find(' ') != std::string::npos ||
                     argument.find('\t') != std::string::npos || argument.find('"') != std::string::npos;
        if (quote) {
            out += "\"";
            for (char ch : argument) {
                if (ch == '"') {
                    out += "\\\"";
                } else {
                    out += ch;
                }
            }
            out += "\"";
        } else {
            out += argument;
        }
    }
    return out;
}

ToolPaths DiscoverTools()
{
    ToolPaths tools;
    auto isFile = [](const std::string &path) {
        std::error_code code;
        return std::filesystem::is_regular_file(Utf8Path(path), code);
    };

    tools.java = std::getenv("BHDC_JAVA") ? std::getenv("BHDC_JAVA") : "";
    if (tools.java.empty() && std::getenv("JAVA_HOME")) {
        std::string home = std::getenv("JAVA_HOME");
        while (!home.empty() && (home.back() == '/' || home.back() == '\\')) {
            home.pop_back();
        }
#ifdef _WIN32
        tools.java = home + "/bin/java.exe";
        if (!isFile(tools.java)) {
            tools.java = home + "/bin/java";
        }
#else
        tools.java = home + "/bin/java";
#endif
    }
    if (tools.java.empty() || !isFile(tools.java)) {
        tools.java = "java";
    }
    ProcessResult version = RunProcess({tools.java, "-version"}, 15);
    if (!version.started || version.exitCode != 0) {
        tools.error = "未找到可用的 Java，请安装 JDK 17 或更高版本，或设置 JAVA_HOME";
        return tools;
    }

    std::string explicitTool = std::getenv("BHDC_HAP_SIGN_TOOL") ? std::getenv("BHDC_HAP_SIGN_TOOL") : "";
    if (!explicitTool.empty()) {
        if (isFile(explicitTool)) {
            tools.hapSignTool = explicitTool;
            tools.ok = true;
            return tools;
        }
        tools.error = "BHDC_HAP_SIGN_TOOL 指向的文件不存在";
        return tools;
    }

    std::vector<std::string> roots;
    for (const char *name : {"DEVECO_SDK_HOME", "OHOS_SDK_HOME", "HOS_SDK_HOME", "HARMONY_SDK_HOME",
                             "BHDC_SDK_HOME"}) {
        if (std::getenv(name)) {
            roots.push_back(std::getenv(name));
        }
    }
#ifdef _WIN32
    for (const char *variable : {"ProgramFiles", "ProgramFiles(x86)"}) {
        if (std::getenv(variable)) {
            roots.push_back(std::string(std::getenv(variable)) + "/Huawei/DevEco Studio/sdk");
        }
    }
    if (std::getenv("LOCALAPPDATA")) {
        roots.push_back(std::string(std::getenv("LOCALAPPDATA")) + "/Huawei/Sdk");
    }
#else
    if (std::getenv("HOME")) {
        roots.push_back(std::string(std::getenv("HOME")) + "/Library/Huawei/Sdk");
    }
#endif

    for (const auto &root : roots) {
        std::vector<std::string> candidates = {
            root + "/default/openharmony/toolchains/lib/hap-sign-tool.jar",
            root + "/openharmony/toolchains/lib/hap-sign-tool.jar",
            root + "/toolchains/lib/hap-sign-tool.jar",
            root + "/lib/hap-sign-tool.jar",
        };
        for (const auto &candidate : candidates) {
            if (isFile(candidate)) {
                tools.hapSignTool = candidate;
                tools.ok = true;
                return tools;
            }
        }
    }
    tools.error = "未找到 hap-sign-tool.jar。请安装 HarmonyOS SDK 或 DevEco Studio，并设置 DEVECO_SDK_HOME；"
                  "也可以设置 BHDC_HAP_SIGN_TOOL 指向 hap-sign-tool.jar";
    return tools;
}

bool GenerateKeyAndCsr(const ToolPaths &tools, const std::string &p12Path, const std::string &csrPath,
                       const std::string &alias, const std::string &subject, bool dryRun,
                       std::vector<std::string> &commands, std::string &error)
{
    if (!tools.ok) {
        error = tools.error;
        return false;
    }
    std::error_code code;
    bool hasP12 = std::filesystem::is_regular_file(Utf8Path(p12Path), code);
    bool hasCsr = std::filesystem::is_regular_file(Utf8Path(csrPath), code);
    std::vector<std::vector<std::string>> pending;
    if (!hasP12) {
        pending.push_back({tools.java, "-jar", tools.hapSignTool, "generate-keypair", "-keyAlias", alias,
                           "-keyAlg", "ECC", "-keySize", "NIST-P-256", "-keystoreFile", p12Path});
    }
    if (!hasP12 || !hasCsr) {
        pending.push_back({tools.java, "-jar", tools.hapSignTool, "generate-csr", "-keyAlias", alias,
                           "-signAlg", "SHA256withECDSA", "-subject", subject, "-keystoreFile", p12Path,
                           "-outFile", csrPath});
    }
    for (const auto &command : pending) {
        if (dryRun) {
            commands.push_back(FormatCommand(command));
            continue;
        }
        ProcessResult result = RunProcess(command, 120);
        if (!result.started || result.exitCode != 0) {
            error = "生成密钥或证书请求失败，请检查 Java 与 hap-sign-tool 后重试";
            return false;
        }
    }
    return true;
}

bool SignHap(const ToolPaths &tools, const SigningMaterial &material, const std::string &input,
             const std::string &output, const std::string &compatibleVersion, bool dryRun,
             std::vector<std::string> &commands, std::string &error)
{
    if (!tools.ok) {
        error = tools.error;
        return false;
    }
    std::error_code code;
    if (!std::filesystem::is_regular_file(Utf8Path(input), code)) {
        error = "找不到要签名的 HAP：" + input;
        return false;
    }
    CertificatePaths certificatePaths = GetCertificatePaths(material.certificate);
    ProfilePaths profilePaths = GetProfilePaths(material.profile);
    if (!dryRun && (!std::filesystem::is_regular_file(Utf8Path(certificatePaths.p12), code) ||
                    !std::filesystem::is_regular_file(Utf8Path(certificatePaths.cer), code) ||
                    !std::filesystem::is_regular_file(Utf8Path(profilePaths.p7b), code))) {
        error = "签名材料不完整，请执行 bhdc cert apply --bundle " + material.profile.bundleName;
        return false;
    }
    if (std::filesystem::exists(Utf8Path(output), code) &&
        std::filesystem::equivalent(Utf8Path(input), Utf8Path(output), code)) {
        error = "签名输出不能覆盖原始 HAP";
        return false;
    }
    const Certificate &certificate = material.certificate;
    std::vector<std::string> command = {
        tools.java, "-jar", tools.hapSignTool, "sign-app", "-mode", "localSign",
        "-keyAlias", certificate.keystoreAlias.empty() ? "debugKey" : certificate.keystoreAlias,
    };
    if (!certificate.keystorePassword.empty()) {
        command.push_back("-keystorePwd");
        command.push_back(certificate.keystorePassword);
    }
    if (!certificate.keyPassword.empty()) {
        command.push_back("-keyPwd");
        command.push_back(certificate.keyPassword);
    }
    command.insert(command.end(), {"-appCertFile", certificatePaths.cer, "-profileFile", profilePaths.p7b,
                                   "-profileSigned", "1",
                                   "-keystoreFile", certificatePaths.p12, "-inFile", input, "-outFile", output,
                                   "-signAlg", "SHA256withECDSA", "-compatibleVersion",
                                   compatibleVersion.empty() ? "10" : compatibleVersion, "-signCode", "1"});
    if (dryRun) {
        commands.push_back(RedactCommand(command));
        return true;
    }
    std::filesystem::path outputPath(output);
    if (outputPath.has_parent_path()) {
        std::filesystem::create_directories(outputPath.parent_path(), code);
        if (code) {
            error = "无法创建签名输出目录";
            return false;
        }
    }
    std::filesystem::remove(output, code);
    ProcessResult result = RunProcess(command, 180);
    if (!result.started || result.exitCode != 0 ||
        (result.output + result.error).find("sign-app success") == std::string::npos) {
        error = "签名失败，请检查密钥、证书与 Profile 是否匹配";
        return false;
    }
    return true;
}

bool VerifyHap(const ToolPaths &tools, const std::string &hap, bool dryRun, std::vector<std::string> &commands,
               std::string &error)
{
    if (!tools.ok) {
        error = tools.error;
        return false;
    }
    std::string certOutput = UniqueTempPath("-cert.cer");
    std::string profileOutput = UniqueTempPath("-profile.p7b");
    if (dryRun) {
        commands.push_back(FormatCommand({tools.java, "-jar", tools.hapSignTool, "verify-app", "-inFile", hap,
                                          "-outCertChain", "<outCertChain>", "-outProfile", "<outProfile>"}));
        return true;
    }
    std::vector<std::string> command = {tools.java, "-jar", tools.hapSignTool, "verify-app", "-inFile", hap,
                                        "-outCertChain", certOutput, "-outProfile", profileOutput};
    ProcessResult result = RunProcess(command, 120);
    std::error_code code;
    std::filesystem::remove(certOutput, code);
    std::filesystem::remove(profileOutput, code);
    std::string text = result.output + result.error;
    if (!result.started || result.exitCode != 0 || text.find("Verify success") == std::string::npos) {
        error = "验签失败，签名块、证书链或 Profile 无效";
        return false;
    }
    return true;
}

bool ParseProfile(const ToolPaths &tools, const std::string &profilePath, ProfileInfo &info, std::string &error)
{
    info = ProfileInfo();
    if (!tools.ok) {
        error = tools.error;
        return false;
    }
    std::string resultPath = UniqueTempPath("-profile.json");
    std::vector<std::string> command = {tools.java, "-jar", tools.hapSignTool, "verify-profile", "-inFile",
                                        profilePath, "-outFile", resultPath};
    ProcessResult result = RunProcess(command, 60);
    bool ok = false;
    std::string text = ReadAll(resultPath, ok);
    std::error_code code;
    std::filesystem::remove(resultPath, code);
    if (!result.started || result.exitCode != 0 || !ok) {
        error = "Profile 校验失败，文件可能损坏或与签名证书不匹配";
        return false;
    }
    JsonValue root;
    if (!JsonValue::Parse(text, root) || !root.Get("verifiedPassed").AsBool()) {
        error = "Profile 校验未通过";
        return false;
    }
    const JsonValue *bundle = FindObject(root, "bundle-info");
    if (bundle != nullptr) {
        info.bundleName = bundle->GetString("bundle-name");
        info.type = bundle->GetString("type");
    }
    const JsonValue *validity = FindObject(root, "validity");
    if (validity != nullptr) {
        const JsonValue &before = validity->Get("not-before");
        const JsonValue &after = validity->Get("not-after");
        if (before.GetType() == JsonValue::Type::Number) {
            info.notBefore = EpochToIso8601(static_cast<long long>(before.AsNumber()));
        }
        if (after.GetType() == JsonValue::Type::Number) {
            info.notAfterEpoch = static_cast<long long>(after.AsNumber());
            info.notAfter = EpochToIso8601(info.notAfterEpoch);
        }
    }
    const JsonValue *debug = FindObject(root, "debug-info");
    if (debug != nullptr) {
        const JsonValue &devices = debug->Get("device-ids");
        if (devices.IsArray()) {
            for (const auto &device : devices.AsArray()) {
                if (device.IsString()) {
                    info.deviceIds.push_back(device.AsString());
                }
            }
        }
    }
    return true;
}

bool ReadHapInfo(const std::string &hapPath, HapInfo &info, std::string &error)
{
    bool ok = false;
    std::string data = ReadAll(hapPath, ok);
    if (!ok) {
        error = "无法读取 HAP 文件：" + hapPath;
        return false;
    }
    std::string content;
    if (!FindZipEntry(data, "module.json", content, error)) {
        std::string secondError;
        if (!FindZipEntry(data, "app.json5", content, secondError)) {
            return false;
        }
    }
    JsonValue root;
    if (!JsonValue::Parse(content, root)) {
        error = "HAP 中的 module.json 解析失败";
        return false;
    }
    const JsonValue *app = FindObject(root, "app");
    if (app != nullptr) {
        info.bundleName = app->GetString("bundleName");
        info.versionName = app->GetString("versionName");
        info.versionCode = ValueOf(app->Get("versionCode"));
        info.minApiVersion = ValueOf(app->Get("minAPIVersion"));
        info.targetApiVersion = ValueOf(app->Get("targetAPIVersion"));
    }
    if (info.bundleName.empty()) {
        error = "HAP 中缺少 bundleName";
        return false;
    }
    const JsonValue *module = FindObject(root, "module");
    if (module != nullptr) {
        info.moduleName = module->GetString("name");
        info.moduleType = module->GetString("type");
    }
    return true;
}

}  // namespace Better
}  // namespace Hdc
