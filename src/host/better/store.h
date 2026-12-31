#ifndef BETTERHDC_STORE_H
#define BETTERHDC_STORE_H

#include <string>
#include <vector>

namespace Hdc {
namespace Better {

struct StatePaths {
    std::string root;
    std::string materialsDir;
    std::string outputDir;
    std::string credentialsFile;
    std::string materialsFile;
};

struct Material {
    std::string bundleName;
    std::string udid;
    std::string teamId;
    std::string certId;
    std::string certName;
    std::string keystoreAlias;
    std::string keystorePassword;
    std::string keyPassword;
    std::string createdAt;
    std::string notAfter;
    long long notAfterEpoch = 0;
    bool operator==(const Material &other) const
    {
        return bundleName == other.bundleName && udid == other.udid;
    }
};

struct MaterialPaths {
    std::string directory;
    std::string p12;
    std::string csr;
    std::string cer;
    std::string p7b;
};

StatePaths GetStatePaths();
MaterialPaths GetMaterialPaths(const Material &material);
std::string MaterialDirectory(const std::string &bundleName, const std::string &udid);
bool EnsureStateDirectories(std::string &error);
bool CreatePrivateDirectory(const std::string &path, std::string &error);
bool WritePrivateFileAtomic(const std::string &path, const std::string &content, std::string &error);
bool RestrictFilePermissions(const std::string &path, bool directory, std::string &error);
bool SaveCredentialsText(const std::string &json, std::string &error);
bool LoadCredentialsText(std::string &json, std::string &error);
bool DeleteCredentials(std::string &error);
bool SaveMaterials(const std::vector<Material> &materials, std::string &error);
bool LoadMaterials(std::vector<Material> &materials, std::string &error);
const Material *FindMaterial(const std::vector<Material> &materials, const std::string &bundleName,
                             const std::string &udid);
std::string NowIso8601();
std::string EpochToIso8601(long long epoch);
std::string HomeDirectory();

}  // namespace Better
}  // namespace Hdc

#endif  // BETTERHDC_STORE_H
