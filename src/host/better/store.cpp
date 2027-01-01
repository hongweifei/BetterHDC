#include "store.h"

#include "json.h"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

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

std::filesystem::path Utf8Path(const std::string &path)
{
#if defined(_WIN32)
    // C++17 起 u8path 把 UTF-8 字节序列转换成宽字符路径，避免落回 ANSI 代码页。
    return std::filesystem::u8path(path);
#else
    return std::filesystem::path(path);
#endif
}

namespace {

// 历史材料里的到期时间可能是毫秒时间戳，统一换算成秒。
long long AgcEpoch(long long value)
{
    return value > 100000000000LL ? value / 1000 : value;
}

constexpr int SchemaVersion = 1;

std::string GetEnv(const char *name)
{
    const char *value = std::getenv(name);
    return value == nullptr ? "" : value;
}

std::string ReadFile(const std::string &path, bool &ok)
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

JsonValue CertificateToJson(const Certificate &certificate)
{
    JsonValue value = JsonValue::Object();
    value["teamId"] = JsonValue(certificate.teamId);
    value["certId"] = JsonValue(certificate.certId);
    value["certName"] = JsonValue(certificate.certName);
    value["keystoreAlias"] = JsonValue(certificate.keystoreAlias.empty() ? "debugKey" : certificate.keystoreAlias);
    value["createdAt"] = JsonValue(certificate.createdAt);
    value["notAfter"] = JsonValue(certificate.notAfter);
    value["notAfterEpoch"] = JsonValue(static_cast<double>(certificate.notAfterEpoch));
    return value;
}

Certificate CertificateFromJson(const JsonValue &value)
{
    Certificate certificate;
    certificate.teamId = value.GetString("teamId");
    certificate.certId = value.GetString("certId");
    certificate.certName = value.GetString("certName");
    certificate.keystoreAlias = value.GetString("keystoreAlias", "debugKey");
    certificate.createdAt = value.GetString("createdAt");
    certificate.notAfter = value.GetString("notAfter");
    const JsonValue &epoch = value.Get("notAfterEpoch");
    if (epoch.GetType() == JsonValue::Type::Number) {
        certificate.notAfterEpoch = AgcEpoch(static_cast<long long>(epoch.AsNumber()));
    }
    if (certificate.notAfter.empty() && certificate.notAfterEpoch > 0) {
        certificate.notAfter = EpochToIso8601(certificate.notAfterEpoch);
    }
    return certificate;
}

JsonValue ProfileToJson(const Profile &profile)
{
    JsonValue value = JsonValue::Object();
    value["bundleName"] = JsonValue(profile.bundleName);
    value["udid"] = JsonValue(profile.udid);
    value["teamId"] = JsonValue(profile.teamId);
    value["certName"] = JsonValue(profile.certName);
    value["createdAt"] = JsonValue(profile.createdAt);
    value["notAfter"] = JsonValue(profile.notAfter);
    value["notAfterEpoch"] = JsonValue(static_cast<double>(profile.notAfterEpoch));
    return value;
}

Profile ProfileFromJson(const JsonValue &value)
{
    Profile profile;
    profile.bundleName = value.GetString("bundleName");
    profile.udid = value.GetString("udid");
    profile.teamId = value.GetString("teamId");
    profile.certName = value.GetString("certName");
    profile.createdAt = value.GetString("createdAt");
    profile.notAfter = value.GetString("notAfter");
    const JsonValue &epoch = value.Get("notAfterEpoch");
    if (epoch.GetType() == JsonValue::Type::Number) {
        profile.notAfterEpoch = AgcEpoch(static_cast<long long>(epoch.AsNumber()));
    }
    if (profile.notAfter.empty() && profile.notAfterEpoch > 0) {
        profile.notAfter = EpochToIso8601(profile.notAfterEpoch);
    }
    return profile;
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
    std::string root = GetEnv("BHDC_HOME");
    if (root.empty()) {
        root = HomeDirectory();
        if (!root.empty()) {
            root += "/.bhdc";
        }
    }
    while (root.size() > 1 && (root.back() == '/' || root.back() == '\\')) {
        root.pop_back();
    }
    paths.root = root;
    if (root.empty()) {
        return paths;
    }
    paths.certificatesDir = root + "/certificates";
    paths.profilesDir = root + "/profiles";
    paths.outputDir = root + "/output";
    paths.credentialsFile = root + "/credentials.json";
    paths.certificatesFile = root + "/certificates.json";
    paths.profilesFile = root + "/profiles.json";
    return paths;
}

std::string CertificateDirectory(const std::string &teamId)
{
    StatePaths paths = GetStatePaths();
    return paths.certificatesDir + "/" + Sanitize(teamId);
}

CertificatePaths GetCertificatePaths(const Certificate &certificate)
{
    CertificatePaths paths;
    paths.directory = CertificateDirectory(certificate.teamId);
    paths.p12 = paths.directory + "/debug.p12";
    paths.csr = paths.directory + "/debug.csr";
    paths.cer = paths.directory + "/debug.cer";
    return paths;
}

std::string ProfileDirectory(const std::string &bundleName, const std::string &udid)
{
    StatePaths paths = GetStatePaths();
    std::string udidPart = udid.substr(0, udid.size() > 16 ? 16 : udid.size());
    return paths.profilesDir + "/" + Sanitize(bundleName) + "_" + Sanitize(udidPart);
}

ProfilePaths GetProfilePaths(const Profile &profile)
{
    ProfilePaths paths;
    paths.directory = ProfileDirectory(profile.bundleName, profile.udid);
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
        // 路径是 UTF-8，必须走宽字符接口，ANSI 版本在非中文代码页下找不到文件。
        const std::wstring wide = Utf8Path(path).wstring();
        std::vector<wchar_t> buffer(wide.begin(), wide.end());
        buffer.push_back(L'\0');
        status = SetNamedSecurityInfoW(buffer.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                       dacl, nullptr);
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
    std::filesystem::create_directories(Utf8Path(path), code);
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
    if (!CreatePrivateDirectory(paths.root, error) || !CreatePrivateDirectory(paths.certificatesDir, error) ||
        !CreatePrivateDirectory(paths.profilesDir, error) || !CreatePrivateDirectory(paths.outputDir, error)) {
        return false;
    }
    return true;
}

bool WritePrivateFileAtomic(const std::string &path, const std::string &content, std::string &error)
{
    std::string temporary = TemporaryPath(path);
    {
        std::ofstream stream(Utf8Path(temporary), std::ios::binary | std::ios::trunc);
        if (!stream) {
            error = "无法写入文件：" + path;
            return false;
        }
        stream.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!stream) {
            error = "无法写入文件：" + path;
            std::error_code code;
            std::filesystem::remove(Utf8Path(temporary), code);
            return false;
        }
    }
    if (!RestrictFilePermissions(temporary, false, error)) {
        std::error_code code;
        std::filesystem::remove(Utf8Path(temporary), code);
        return false;
    }
#ifdef _WIN32
    // 路径是 UTF-8，必须走宽字符接口，ANSI 版本在非中文代码页下找不到文件。
    const std::wstring wideTemporary = Utf8Path(temporary).wstring();
    const std::wstring widePath = Utf8Path(path).wstring();
    std::vector<wchar_t> temporaryBuffer(wideTemporary.begin(), wideTemporary.end());
    temporaryBuffer.push_back(L'\0');
    std::vector<wchar_t> pathBuffer(widePath.begin(), widePath.end());
    pathBuffer.push_back(L'\0');
    if (!MoveFileExW(temporaryBuffer.data(), pathBuffer.data(), MOVEFILE_REPLACE_EXISTING)) {
        error = "无法保存文件：" + path;
        std::error_code code;
        std::filesystem::remove(Utf8Path(temporary), code);
        return false;
    }
#else
    std::error_code code;
    std::filesystem::rename(Utf8Path(temporary), Utf8Path(path), code);
    if (code) {
        std::filesystem::remove(Utf8Path(path), code);
        std::filesystem::rename(Utf8Path(temporary), Utf8Path(path), code);
        if (code) {
            error = "无法保存文件：" + path;
            std::error_code removeCode;
            std::filesystem::remove(Utf8Path(temporary), removeCode);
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
        error = "尚未登录，请先执行 bhdc login";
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
    if (!std::filesystem::exists(Utf8Path(paths.credentialsFile), code)) {
        return true;
    }
    if (!std::filesystem::remove(Utf8Path(paths.credentialsFile), code) || code) {
        error = "无法删除凭据文件";
        return false;
    }
    return true;
}

bool SaveCertificates(const std::vector<Certificate> &certificates, std::string &error)
{
    if (!EnsureStateDirectories(error)) {
        return false;
    }
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    JsonValue array = JsonValue::Array();
    for (const auto &certificate : certificates) {
        array.MutableArray().push_back(CertificateToJson(certificate));
    }
    root["certificates"] = array;
    StatePaths paths = GetStatePaths();
    return WritePrivateFileAtomic(paths.certificatesFile, root.Dump(), error);
}

bool LoadCertificates(std::vector<Certificate> &certificates, std::string &error)
{
    certificates.clear();
    StatePaths paths = GetStatePaths();
    std::error_code code;
    if (paths.certificatesFile.empty() || !std::filesystem::exists(Utf8Path(paths.certificatesFile), code)) {
        return true;
    }
    bool ok = false;
    std::string text = ReadFile(paths.certificatesFile, ok);
    if (!ok) {
        error = "无法读取证书清单";
        return false;
    }
    JsonValue root;
    if (!JsonValue::Parse(text, root)) {
        error = "证书清单格式错误，请删除后重新申请：" + paths.certificatesFile;
        return false;
    }
    const JsonValue &array = root.Get("certificates");
    if (!array.IsArray()) {
        return true;
    }
    for (const auto &item : array.AsArray()) {
        Certificate certificate = CertificateFromJson(item);
        if (!certificate.teamId.empty()) {
            certificates.push_back(certificate);
        }
    }
    return true;
}

const Certificate *FindCertificate(const std::vector<Certificate> &certificates, const std::string &teamId)
{
    for (const auto &certificate : certificates) {
        if (certificate.teamId == teamId) {
            return &certificate;
        }
    }
    return nullptr;
}

bool SaveProfiles(const std::vector<Profile> &profiles, std::string &error)
{
    if (!EnsureStateDirectories(error)) {
        return false;
    }
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(static_cast<double>(SchemaVersion));
    JsonValue array = JsonValue::Array();
    for (const auto &profile : profiles) {
        array.MutableArray().push_back(ProfileToJson(profile));
    }
    root["profiles"] = array;
    StatePaths paths = GetStatePaths();
    return WritePrivateFileAtomic(paths.profilesFile, root.Dump(), error);
}

bool LoadProfiles(std::vector<Profile> &profiles, std::string &error)
{
    profiles.clear();
    StatePaths paths = GetStatePaths();
    std::error_code code;
    if (paths.profilesFile.empty() || !std::filesystem::exists(Utf8Path(paths.profilesFile), code)) {
        return true;
    }
    bool ok = false;
    std::string text = ReadFile(paths.profilesFile, ok);
    if (!ok) {
        error = "无法读取 Profile 清单";
        return false;
    }
    JsonValue root;
    if (!JsonValue::Parse(text, root)) {
        error = "Profile 清单格式错误，请删除后重新申请：" + paths.profilesFile;
        return false;
    }
    const JsonValue &array = root.Get("profiles");
    if (!array.IsArray()) {
        return true;
    }
    for (const auto &item : array.AsArray()) {
        Profile profile = ProfileFromJson(item);
        if (!profile.bundleName.empty() && !profile.udid.empty()) {
            profiles.push_back(profile);
        }
    }
    return true;
}

const Profile *FindProfile(const std::vector<Profile> &profiles, const std::string &bundleName,
                           const std::string &udid)
{
    for (const auto &profile : profiles) {
        if (profile.bundleName == bundleName && profile.udid == udid) {
            return &profile;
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
