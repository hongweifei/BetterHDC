#include "json.h"
#include "store.h"
#include "tools.h"
#include "runner.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

using namespace Hdc::Better;

namespace {

int failures = 0;

void Check(bool condition, const std::string &message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << std::endl;
        ++failures;
    }
}

std::string GetEnv(const char *name)
{
    const char *value = std::getenv(name);
    return value == nullptr ? "" : value;
}

void SetEnv(const char *name, const std::string &value)
{
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

std::string ProcessId()
{
#ifdef _WIN32
    return std::to_string(_getpid());
#else
    return std::to_string(getpid());
#endif
}

bool FileExists(const std::string &path)
{
    std::error_code code;
    return std::filesystem::is_regular_file(path, code);
}

void CopyFile(const std::string &source, const std::string &destination)
{
    std::error_code code;
    std::filesystem::copy_file(source, destination, std::filesystem::copy_options::overwrite_existing, code);
    Check(!code, "复制测试文件失败：" + source);
}

}  // namespace

int main()
{
    std::string tempRoot = (std::filesystem::temp_directory_path() / ("bhdc-tests-" + ProcessId())).string();
    SetEnv("BHDC_HOME", tempRoot);

    {
#ifdef _WIN32
        ProcessResult probe = RunProcess({"cmd", "/c", "more"}, 10, "hello");
#else
        ProcessResult probe = RunProcess({"cat"}, 10, "hello");
#endif
        Check(probe.exitCode == 0 && probe.output.find("hello") != std::string::npos,
              "子进程标准输入与输出：" + probe.error);
    }

    JsonValue parsed;
    Check(JsonValue::Parse("{\"ok\":true,\"count\":2,\"text\":\"值\"}", parsed), "JSON 解析");
    Check(parsed.Get("ok").IsBool() && parsed.Get("ok").AsBool(), "JSON 布尔值");
    Check(parsed.Get("count").GetType() == JsonValue::Type::Number, "JSON 数字");

    std::string error;
    Check(EnsureStateDirectories(error), "创建状态目录：" + error);
    Check(SaveCredentialsText("{\"accessToken\":\"token\"}", error), "保存凭据：" + error);
    std::string credentials;
    Check(LoadCredentialsText(credentials, error), "读取凭据：" + error);
    Check(credentials.find("token") != std::string::npos, "凭据内容");
#ifndef _WIN32
    std::error_code code;
    auto status = std::filesystem::status(GetStatePaths().credentialsFile, code);
    Check(!code && (status.permissions() & std::filesystem::perms::group_read) == std::filesystem::perms::none,
          "凭据文件权限");
#endif
    Check(DeleteCredentials(error), "删除凭据：" + error);

    std::string udid = "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF";
    Certificate certificate;
    certificate.teamId = "team-1";
    certificate.certId = "cert-1";
    certificate.certName = "bhdc-team-1";
    certificate.createdAt = NowIso8601();
    certificate.notAfter = "2035-01-01T00:00:00Z";
    certificate.notAfterEpoch = 2051222400;
    std::vector<Certificate> certificates = {certificate};
    Check(SaveCertificates(certificates, error), "保存证书清单：" + error);
    std::vector<Certificate> loadedCertificates;
    Check(LoadCertificates(loadedCertificates, error) && loadedCertificates.size() == 1, "读取证书清单：" + error);
    Check(FindCertificate(loadedCertificates, "team-1") != nullptr, "查找证书");

    Profile firstProfile;
    firstProfile.bundleName = "com.example.first";
    firstProfile.udid = udid;
    firstProfile.teamId = "team-1";
    firstProfile.certName = certificate.certName;
    firstProfile.createdAt = NowIso8601();
    firstProfile.notAfter = certificate.notAfter;
    firstProfile.notAfterEpoch = certificate.notAfterEpoch;
    Profile secondProfile = firstProfile;
    secondProfile.bundleName = "com.example.second";
    std::vector<Profile> profiles = {firstProfile, secondProfile};
    Check(SaveProfiles(profiles, error), "保存 Profile 清单：" + error);
    std::vector<Profile> loadedProfiles;
    Check(LoadProfiles(loadedProfiles, error) && loadedProfiles.size() == 2, "读取 Profile 清单：" + error);
    Check(FindProfile(loadedProfiles, "com.example.second", udid) != nullptr, "查找 Profile");
    // 证书按团队复用：两个包名共用同一份证书目录，Profile 目录按包名区分。
    Check(GetCertificatePaths(certificate).directory.find("com.example") == std::string::npos,
          "证书目录与包名无关");
    Check(GetProfilePaths(firstProfile).directory != GetProfilePaths(secondProfile).directory,
          "Profile 目录按包名区分");

    ToolPaths tools = DiscoverTools();
    if (!tools.ok) {
        std::cerr << "SKIP: 未找到 JDK 或 hap-sign-tool，跳过签名测试" << std::endl;
    } else {
        CertificatePaths paths = GetCertificatePaths(certificate);
        Check(CreatePrivateDirectory(paths.directory, error), "创建证书目录：" + error);
        std::vector<std::string> commands;
        Check(GenerateKeyAndCsr(tools, paths.p12, paths.csr, "debugKey", "CN=BetterHDC Test", false, commands, error),
              "生成密钥与证书请求：" + error);
        Check(FileExists(paths.p12) && FileExists(paths.csr), "密钥与证书请求文件");
        std::string csr;
        {
            std::ifstream stream(paths.csr);
            csr.assign(std::istreambuf_iterator<char>(stream), {});
        }
        Check(csr.find("CERTIFICATE REQUEST") != std::string::npos, "证书请求格式");

        std::string fixtureP12 = GetEnv("BHDC_TEST_P12");
        std::string fixtureCer = GetEnv("BHDC_TEST_CER");
        std::string fixtureP7b = GetEnv("BHDC_TEST_P7B");
        std::string fixtureHap = GetEnv("BHDC_TEST_HAP");
        if (!fixtureP12.empty() && !fixtureCer.empty() && !fixtureP7b.empty() && !fixtureHap.empty()) {
            SigningMaterial signing;
            signing.profile = firstProfile;
            signing.certificate.teamId = certificate.teamId;
            signing.certificate.keystoreAlias = GetEnv("BHDC_TEST_KEY_ALIAS");
            if (signing.certificate.keystoreAlias.empty()) {
                signing.certificate.keystoreAlias = "oh-app1-key-v1";
            }
            signing.certificate.keystorePassword = GetEnv("BHDC_TEST_KEYSTORE_PASSWORD");
            signing.certificate.keyPassword = GetEnv("BHDC_TEST_KEY_PASSWORD");
            CertificatePaths signingPaths = GetCertificatePaths(signing.certificate);
            ProfilePaths signingProfilePaths = GetProfilePaths(signing.profile);
            Check(CreatePrivateDirectory(signingPaths.directory, error), "创建签名证书目录：" + error);
            Check(CreatePrivateDirectory(signingProfilePaths.directory, error), "创建签名 Profile 目录：" + error);
            CopyFile(fixtureP12, signingPaths.p12);
            CopyFile(fixtureCer, signingPaths.cer);
            CopyFile(fixtureP7b, signingProfilePaths.p7b);
            std::string signedHap = signingPaths.directory + "/signed.hap";
            bool signedOk = SignHap(tools, signing, fixtureHap, signedHap, "10", false, commands, error);
            Check(signedOk, "签名：" + error);
            bool verifiedOk = VerifyHap(tools, signedHap, false, commands, error);
            Check(verifiedOk, "验签：" + error);

            SigningMaterial wrong = signing;
            wrong.profile.bundleName = "com.OpenHarmony.app.wrong";
            wrong.certificate.certName = "wrong";
            wrong.certificate.teamId = "team-wrong";
            CertificatePaths wrongPaths = GetCertificatePaths(wrong.certificate);
            ProfilePaths wrongProfilePaths = GetProfilePaths(wrong.profile);
            Check(CreatePrivateDirectory(wrongPaths.directory, error), "创建失败用例证书目录：" + error);
            Check(CreatePrivateDirectory(wrongProfilePaths.directory, error), "创建失败用例 Profile 目录：" + error);
            CopyFile(paths.p12, wrongPaths.p12);
            CopyFile(fixtureCer, wrongPaths.cer);
            CopyFile(fixtureP7b, wrongProfilePaths.p7b);
            std::string wrongOutput = wrongPaths.directory + "/wrong.hap";
            std::string wrongError;
            bool wrongSigned = SignHap(tools, wrong, fixtureHap, wrongOutput, "10", false, commands, wrongError);
            Check(!wrongSigned, "密钥与证书不匹配时必须签名失败：" + wrongError);
        } else {
            std::cerr << "SKIP: 未设置 BHDC_TEST_P12/CER/P7B/HAP，跳过真实签名测试" << std::endl;
        }

        std::string fixtureCompressed = GetEnv("BHDC_TEST_HAP_COMPRESSED");
        if (!fixtureCompressed.empty()) {
            HapInfo hapInfo;
            Check(ReadHapInfo(fixtureCompressed, hapInfo, error) && hapInfo.bundleName == "com.example.myapplication",
                  "解析压缩的 module.json：" + error);
        }
        std::string fixtureProfile = GetEnv("BHDC_TEST_P7B");
        if (!fixtureProfile.empty()) {
            ProfileInfo profile;
            Check(ParseProfile(tools, fixtureProfile, profile, error), "解析 Profile：" + error);
            Check(profile.bundleName == "com.OpenHarmony.app.test", "Profile 包名");
            Check(profile.notAfterEpoch > 0, "Profile 有效期");
            Check(profile.deviceIds.size() == 2, "Profile 设备列表");
        }
        std::string missingError;
        ProfileInfo invalidProfile;
        Check(!ParseProfile(tools, tempRoot + "/missing.p7b", invalidProfile, missingError), "无效 Profile 必须失败");
    }

    std::string missingError;
    HapInfo missingHap;
    Check(!ReadHapInfo(tempRoot + "/missing.hap", missingHap, missingError), "缺失 HAP 必须失败");
    ProfileInfo missingProfile;
    Check(!ParseProfile(tools, tempRoot + "/missing-profile.p7b", missingProfile, missingError),
          "缺失 Profile 必须失败");

    // 非 ASCII：状态目录、材料目录、凭据与输出路径都含中文时必须可读可写。
    {
        std::string chineseRoot = (std::filesystem::temp_directory_path() / ("bhdc-中文-" + ProcessId())).string();
        std::error_code code;
        std::filesystem::remove_all(chineseRoot, code);
        SetEnv("BHDC_HOME", chineseRoot);
        Check(EnsureStateDirectories(error), "中文状态目录下创建目录：" + error);
        const StatePaths paths = GetStatePaths();
        Check(SaveCredentialsText("{\"accessToken\":\"token\"}", error), "中文路径写凭据：" + error);
        std::string content;
        Check(LoadCredentialsText(content, error) && content.find("token") != std::string::npos,
              "中文路径读凭据：" + error);
        Check(DeleteCredentials(error), "中文路径删凭据：" + error);

        // 含中文的文件名与目录都要能创建、读写与删除。
        const std::string directory = chineseRoot + "/输出 目录";
        const std::string file = directory + "/安装包 示例.hap";
        Check(CreatePrivateDirectory(directory, error), "中文输出目录：" + error);
        {
            std::ofstream stream(Utf8Path(file), std::ios::binary | std::ios::trunc);
            stream << "hap";
        }
        Check(FileExists(file), "中文文件名写入后存在");
        std::string bytes;
        {
            std::ifstream stream(Utf8Path(file), std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(stream), {});
        }
        Check(bytes == "hap", "中文文件名读取");
        std::error_code removeOne;
        std::filesystem::remove(Utf8Path(file), removeOne);
        std::filesystem::remove_all(chineseRoot, removeOne);
        SetEnv("BHDC_HOME", tempRoot);
    }

    // JSON 输出：非 ASCII 原样输出，控制字符必须转义，整段文本能被解析回来。
    {
        JsonValue value = JsonValue::Object();
        value["deviceName"] = JsonValue("平板 设备");
        value["path"] = JsonValue("/data/中文/路径");
        value["note"] = JsonValue("含\t制表与\u0001控制字符");
        const std::string dumped = value.Dump();
        Check(dumped.find("平板 设备") != std::string::npos, "JSON 保留中文原文");
        Check(dumped.find("\\u0001") != std::string::npos, "JSON 转义控制字符");
        JsonValue roundTrip;
        Check(JsonValue::Parse(dumped, roundTrip), "JSON 回读：" + dumped);
        Check(roundTrip.GetString("deviceName") == "平板 设备", "JSON 中文回读");
        Check(roundTrip.GetString("path") == "/data/中文/路径", "JSON 中文路径回读");
    }

    std::error_code removeCode;
    std::filesystem::remove_all(tempRoot, removeCode);
    if (failures == 0) {
        std::cout << "bhdc tools tests passed" << std::endl;
        return 0;
    }
    std::cerr << failures << " test(s) failed" << std::endl;
    return 1;
}
