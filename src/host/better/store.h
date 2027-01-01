#ifndef BHDC_STORE_H
#define BHDC_STORE_H

#include <filesystem>
#include <string>
#include <vector>

namespace Hdc {
namespace Better {

// 路径在内部一律按 UTF-8 处理，Windows 上调用 Win32 接口前转成宽字符。
std::filesystem::path Utf8Path(const std::string &path);

struct StatePaths {
    std::string root;
    std::string certificatesDir;
    std::string profilesDir;
    std::string outputDir;
    std::string credentialsFile;
    std::string certificatesFile;
    std::string profilesFile;
};

// 调试证书是开发者身份凭证，同一个团队下的多个应用共用一张证书。
struct Certificate {
    std::string teamId;
    std::string certId;
    std::string certName;
    std::string keystoreAlias = "debugKey";
    std::string keystorePassword;
    std::string keyPassword;
    std::string createdAt;
    std::string notAfter;
    long long notAfterEpoch = 0;
    bool operator==(const Certificate &other) const
    {
        return teamId == other.teamId;
    }
};

struct CertificatePaths {
    std::string directory;
    std::string p12;
    std::string csr;
    std::string cer;
};

// Profile 与包名、设备绑定。
struct Profile {
    std::string bundleName;
    std::string udid;
    std::string teamId;
    std::string certName;
    std::string createdAt;
    std::string notAfter;
    long long notAfterEpoch = 0;
    bool operator==(const Profile &other) const
    {
        return bundleName == other.bundleName && udid == other.udid;
    }
};

struct ProfilePaths {
    std::string directory;
    std::string p7b;
};

// 签名所需的证书与 Profile 组合
struct SigningMaterial {
    Certificate certificate;
    Profile profile;
};

StatePaths GetStatePaths();
std::string CertificateDirectory(const std::string &teamId);
CertificatePaths GetCertificatePaths(const Certificate &certificate);
std::string ProfileDirectory(const std::string &bundleName, const std::string &udid);
ProfilePaths GetProfilePaths(const Profile &profile);
bool EnsureStateDirectories(std::string &error);
bool CreatePrivateDirectory(const std::string &path, std::string &error);
bool WritePrivateFileAtomic(const std::string &path, const std::string &content, std::string &error);
bool RestrictFilePermissions(const std::string &path, bool directory, std::string &error);
bool SaveCredentialsText(const std::string &json, std::string &error);
bool LoadCredentialsText(std::string &json, std::string &error);
bool DeleteCredentials(std::string &error);
bool SaveCertificates(const std::vector<Certificate> &certificates, std::string &error);
bool LoadCertificates(std::vector<Certificate> &certificates, std::string &error);
const Certificate *FindCertificate(const std::vector<Certificate> &certificates, const std::string &teamId);
bool SaveProfiles(const std::vector<Profile> &profiles, std::string &error);
bool LoadProfiles(std::vector<Profile> &profiles, std::string &error);
const Profile *FindProfile(const std::vector<Profile> &profiles, const std::string &bundleName,
                           const std::string &udid);
std::string NowIso8601();
std::string EpochToIso8601(long long epoch);
std::string HomeDirectory();

}  // namespace Better
}  // namespace Hdc

#endif  // BHDC_STORE_H
