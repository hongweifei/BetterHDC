#include "store.h"

#include "json.h"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#else
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#endif

namespace Hdc {
namespace Better {

namespace {

constexpr int SchemaVersion = 1;

std::string GetEnv(const char *name)
{
    const char *value = std::getenv(name);
    return value == nullptr ? "" : value;
}

std::string ReadFile(const std::string &path, bool &ok)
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

std::string TemporaryPath(const std::string &path)
{
#ifdef _WIN32
    return path + ".tmp." + std::to_string(GetCurrentProcessId());
#else
    return path + ".tmp." + std::to_string(getpid());
#endif
}

std::string Sanitize(const std::string &value)
{
    std::string out;
    for (char ch : value) {
        if ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '-' ||
            ch == '_' || ch == '.') {
            out.push_back(ch);
        } else {
            out.push_back('_');
        }
    }
    return out;
}

JsonValue MaterialToJson(const Material &material)
{
    JsonValue value = JsonValue::Object();
    value["bundleName"] = JsonValue(material.bundleName);
    value["udid"] = JsonValue(material.udid);
    value["teamId"] = JsonValue(material.teamId);
    value["certId"] = JsonValue(material.certId);
    value["certName"] = JsonValue(material.certName);
    value["keystoreAlias"] = JsonValue(material.keystoreAlias.empty() ? "debugKey" : material.keystoreAlias);
    value["createdAt"] = JsonValue(material.createdAt);
    value["notAfter"] = JsonValue(material.notAfter);
    value["notAfterEpoch"] = JsonValue(static_cast<double>(material.notAfterEpoch));
    return value;
}

Material MaterialFromJson(const JsonValue &value)
{
    Material material;
    material.bundleName = value.GetString("bundleName");
    material.udid = value.GetString("udid");
    material.teamId = value.GetString("teamId");
    material.certId = value.GetString("certId");
    material.certName = value.GetString("certName");
    material.keystoreAlias = value.GetString("keystoreAlias", "debugKey");
    material.createdAt = value.GetString("createdAt");
    material.notAfter = value.GetString("notAfter");
    const JsonValue &epoch = value.Get("notAfterEpoch");
    if (epoch.GetType() == JsonValue::Type::Number) {
        material.notAfterEpoch = static_cast<long long>(epoch.AsNumber());
    }
    if (material.notAfter.empty() && material.notAfterEpoch > 0) {
        material.notAfter = EpochToIso8601(material.notAfterEpoch);
    }
    return material;
}

}  // namespace

std::string HomeDirectory()
{
#ifdef _WIN32
    std::string home = GetEnv("USERPROFILE");
    if (home.empty()) {
        home = GetEnv("HOMEDRIVE") + GetEnv("HOMEPATH");
    }
    return home;
#else
    return GetEnv("HOME");
#endif
}

StatePaths GetStatePaths()
{
    StatePaths paths;
    std::string root = GetEnv("BETTERHDC_HOME");
    if (root.empty()) {
        root = HomeDirectory();
        if (!root.empty()) {
            root += "/.betterhdc";
        }
    }
    while (root.size() > 1 && (root.back() == '/' || root.back() == '\\')) {
        root.pop_back();
    }
    paths.root = root;
    if (root.empty()) {
        return paths;
    }
    paths.materialsDir = root + "/materials";
    paths.outputDir = root + "/output";
    paths.credentialsFile = root + "/credentials.json";
    paths.materialsFile = paths.materialsDir + "/materials.json";
    return paths;
}

std::string MaterialDirectory(const std::string &bundleName, const std::string &udid)
{
    StatePaths paths = GetStatePaths();
    std::string udidPart = udid.substr(0, udid.size() > 16 ? 16 : udid.size());
    return paths.materialsDir + "/" + Sanitize(bundleName) + "_" + Sanitize(udidPart);
}

MaterialPaths GetMaterialPaths(const Material &material)
{
    MaterialPaths paths;
    paths.directory = MaterialDirectory(material.bundleName, material.udid);
    paths.p12 = paths.directory + "/debug.p12";
    paths.csr = paths.directory + "/debug.csr";
    paths.cer = paths.directory + "/debug.cer";
    paths.p7b = paths.directory + "/debug.p7b";
    return paths;
}

bool RestrictFilePermissions(const std::string &path, bool directory, std::string &error)
{
#ifdef _WIN32
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA("D:(A;;FA;;;OW)", SDDL_REVISION_1, &descriptor,
                                                             nullptr)) {
        error = "无法设置文件访问权限";
        return false;
    }
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    PACL dacl = nullptr;
    BOOL ok = GetSecurityDescriptorDacl(descriptor, &present, &dacl, &defaulted);
    DWORD status = ERROR_SUCCESS;
    if (ok && present && dacl != nullptr) {
        status = SetNamedSecurityInfoA(const_cast<char *>(path.c_str()), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                       nullptr, nullptr, dacl, nullptr);
    } else {
        status = ERROR_INVALID_PARAMETER;
    }
    LocalFree(descriptor);
    if (status != ERROR_SUCCESS) {
        error = directory ? "无法设置材料目录访问权限" : "无法设置文件访问权限";
        return false;
    }
    return true;
#else
    mode_t mode = directory ? 0700 : 0600;
    if (chmod(path.c_str(), mode) != 0) {
        error = directory ? "无法设置材料目录访问权限" : "无法设置文件访问权限";
        return false;
    }
    return true;
#endif
}

bool CreatePrivateDirectory(const std::string &path, std::string &error)
{
    std::error_code code;
    std::filesystem::create_directories(path, code);
    if (code) {
        error = "无法创建目录：" + path;
        return false;
    }
    return RestrictFilePermissions(path, true, error);
}

bool EnsureStateDirectories(std::string &error)
{
    StatePaths paths = GetStatePaths();
    if (paths.root.empty()) {
        error = "无法确定用户目录，请设置 HOME 或 USERPROFILE";
        return false;
    }
    if (!CreatePrivateDirectory(paths.root, error) || !CreatePrivateDirectory(paths.materialsDir, error) ||
        !CreatePrivateDirectory(paths.outputDir, error)) {
        return false;
    }
    return true;
}

bool WritePrivateFileAtomic(const std::string &path, const std::string &content, std::string &error)
{
    std::string temporary = TemporaryPath(path);
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) {
            error = "无法写入文件：" + path;
            return false;
        }
        stream.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!stream) {
            error = "无法写入文件：" + path;
            std::error_code code;
            std::filesystem::remove(temporary, code);
            return false;
        }
    }
    if (!RestrictFilePermissions(temporary, false, error)) {
        std::error_code code;
        std::filesystem::remove(temporary, code);
        return false;
    }
#ifdef _WIN32
    if (!MoveFileExA(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        error = "无法保存文件：" + path;
        std::error_code code;
        std::filesystem::remove(temporary, code);
        return false;
    }
#else
    std::error_code code;
    std::filesystem::rename(temporary, path, code);
    if (code) {
        std::filesystem::remove(path, code);
        std::filesystem::rename(temporary, path, code);
        if (code) {
            error = "无法保存文件：" + path;
            std::error_code removeCode;
            std::filesystem::remove(temporary, removeCode);
            return false;
        }
    }
#endif
    if (!RestrictFilePermissions(path, false, error)) {
        return false;
    }
    return true;
}

bool SaveCredentialsText(const std::string &json, std::string &error)
{
    if (!EnsureStateDirectories(error)) {
        return false;
    }
    StatePaths paths = GetStatePaths();
    return WritePrivateFileAtomic(paths.credentialsFile, json, error);
}

bool LoadCredentialsText(std::string &json, std::string &error)
{
    StatePaths paths = GetStatePaths();
    bool ok = false;
    json = ReadFile(paths.credentialsFile, ok);
    if (!ok) {
        error = "尚未登录，请先执行 betterhdc login";
        return false;
    }
    return true;
}

bool DeleteCredentials(std::string &error)
{
    StatePaths paths = GetStatePaths();
    if (paths.credentialsFile.empty()) {
        return true;
    }
    std::error_code code;
    if (!std::filesystem::exists(paths.credentialsFile, code)) {
        return true;
    }
    if (!std::filesystem::remove(paths.credentialsFile, code) || code) {
        error = "无法删除凭据文件";
        return false;
    }
    return true;
}

bool SaveMaterials(const std::vector<Material> &materials, std::string &error)
{
    if (!EnsureStateDirectories(error)) {
        return false;
    }
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    JsonValue array = JsonValue::Array();
    for (const auto &material : materials) {
        array.MutableArray().push_back(MaterialToJson(material));
    }
    root["materials"] = array;
    StatePaths paths = GetStatePaths();
    return WritePrivateFileAtomic(paths.materialsFile, root.Dump(), error);
}

bool LoadMaterials(std::vector<Material> &materials, std::string &error)
{
    materials.clear();
    StatePaths paths = GetStatePaths();
    std::error_code code;
    if (paths.materialsFile.empty() || !std::filesystem::exists(paths.materialsFile, code)) {
        return true;
    }
    bool ok = false;
    std::string text = ReadFile(paths.materialsFile, ok);
    if (!ok) {
        error = "无法读取材料清单";
        return false;
    }
    JsonValue root;
    if (!JsonValue::Parse(text, root)) {
        error = "材料清单格式错误，请删除后重新申请：" + paths.materialsFile;
        return false;
    }
    const JsonValue &array = root.Get("materials");
    if (!array.IsArray()) {
        return true;
    }
    for (const auto &item : array.AsArray()) {
        Material material = MaterialFromJson(item);
        if (!material.bundleName.empty() && !material.udid.empty()) {
            materials.push_back(material);
        }
    }
    return true;
}

const Material *FindMaterial(const std::vector<Material> &materials, const std::string &bundleName,
                             const std::string &udid)
{
    for (const auto &material : materials) {
        if (material.bundleName == bundleName && material.udid == udid) {
            return &material;
        }
    }
    return nullptr;
}

std::string EpochToIso8601(long long epoch)
{
    if (epoch <= 0) {
        return "";
    }
    std::time_t time = static_cast<std::time_t>(epoch);
    std::tm tmValue = {};
#ifdef _WIN32
    gmtime_s(&tmValue, &time);
#else
    gmtime_r(&time, &tmValue);
#endif
    char buffer[32] = {};
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &tmValue);
    return buffer;
}

std::string NowIso8601()
{
    auto now = std::chrono::system_clock::now();
    return EpochToIso8601(static_cast<long long>(std::chrono::system_clock::to_time_t(now)));
}

}  // namespace Better
}  // namespace Hdc
