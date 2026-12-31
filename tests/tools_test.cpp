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
    std::string tempRoot = (std::filesystem::temp_directory_path() / ("betterhdc-tests-" + ProcessId())).string();
    SetEnv("BETTERHDC_HOME", tempRoot);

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

    Material material;
    material.bundleName = "com.example.test";
    material.udid = "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF";
    material.teamId = "team-1";
    material.certId = "cert-1";
    material.certName = "betterhdc-test";
    material.createdAt = NowIso8601();
    material.notAfter = "2035-01-01T00:00:00Z";
    material.notAfterEpoch = 2051222400;
    std::vector<Material> materials = {material};
    Check(SaveMaterials(materials, error), "保存材料清单：" + error);
    std::vector<Material> loaded;
    Check(LoadMaterials(loaded, error) && loaded.size() == 1, "读取材料清单：" + error);
    Check(FindMaterial(loaded, material.bundleName, material.udid) != nullptr, "查找材料");

    ToolPaths tools = DiscoverTools();
    if (!tools.ok) {
        std::cerr << "SKIP: 未找到 JDK 或 hap-sign-tool，跳过签名测试" << std::endl;
    } else {
        MaterialPaths paths = GetMaterialPaths(material);
        Check(CreatePrivateDirectory(paths.directory, error), "创建材料目录：" + error);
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

        std::string fixtureP12 = GetEnv("BETTERHDC_TEST_P12");
        std::string fixtureCer = GetEnv("BETTERHDC_TEST_CER");
        std::string fixtureP7b = GetEnv("BETTERHDC_TEST_P7B");
        std::string fixtureHap = GetEnv("BETTERHDC_TEST_HAP");
        if (!fixtureP12.empty() && !fixtureCer.empty() && !fixtureP7b.empty() && !fixtureHap.empty()) {
            Material signing;
            signing.bundleName = "com.OpenHarmony.app.test";
            signing.udid = material.udid;
            signing.keystoreAlias = GetEnv("BETTERHDC_TEST_KEY_ALIAS");
            if (signing.keystoreAlias.empty()) {
                signing.keystoreAlias = "oh-app1-key-v1";
            }
            signing.keystorePassword = GetEnv("BETTERHDC_TEST_KEYSTORE_PASSWORD");
            signing.keyPassword = GetEnv("BETTERHDC_TEST_KEY_PASSWORD");
            MaterialPaths signingPaths = GetMaterialPaths(signing);
            Check(CreatePrivateDirectory(signingPaths.directory, error), "创建签名材料目录：" + error);
            CopyFile(fixtureP12, signingPaths.p12);
            CopyFile(fixtureCer, signingPaths.cer);
            CopyFile(fixtureP7b, signingPaths.p7b);
            std::string signedHap = paths.directory + "/signed.hap";
            bool signedOk = SignHap(tools, signing, fixtureHap, signedHap, "10", false, commands, error);
            Check(signedOk, "签名：" + error);
            bool verifiedOk = VerifyHap(tools, signedHap, false, commands, error);
            Check(verifiedOk, "验签：" + error);

            Material wrong;
            wrong.bundleName = "com.OpenHarmony.app.wrong";
            wrong.udid = material.udid;
            wrong.keystoreAlias = "debugKey";
            MaterialPaths wrongPaths = GetMaterialPaths(wrong);
            Check(CreatePrivateDirectory(wrongPaths.directory, error), "创建失败用例材料目录：" + error);
            CopyFile(paths.p12, wrongPaths.p12);
            CopyFile(fixtureCer, wrongPaths.cer);
            CopyFile(fixtureP7b, wrongPaths.p7b);
            std::string wrongOutput = wrongPaths.directory + "/wrong.hap";
            std::string wrongError;
            bool wrongSigned = SignHap(tools, wrong, fixtureHap, wrongOutput, "10", false, commands, wrongError);
            Check(!wrongSigned, "密钥与证书不匹配时必须签名失败：" + wrongError);
        } else {
            std::cerr << "SKIP: 未设置 BETTERHDC_TEST_P12/CER/P7B/HAP，跳过真实签名测试" << std::endl;
        }

        std::string fixtureCompressed = GetEnv("BETTERHDC_TEST_HAP_COMPRESSED");
        if (!fixtureCompressed.empty()) {
            HapInfo hapInfo;
            Check(ReadHapInfo(fixtureCompressed, hapInfo, error) && hapInfo.bundleName == "com.example.myapplication",
                  "解析压缩的 module.json：" + error);
        }
        std::string fixtureProfile = GetEnv("BETTERHDC_TEST_P7B");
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

    std::error_code removeCode;
    std::filesystem::remove_all(tempRoot, removeCode);
    if (failures == 0) {
        std::cout << "betterhdc tools tests passed" << std::endl;
        return 0;
    }
    std::cerr << failures << " test(s) failed" << std::endl;
    return 1;
}
