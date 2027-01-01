# BetterHDC

BetterHDC 是 OpenHarmony `developtools_hdc` 的源码 fork。它保留官方设备连接、文件传输、端口转发与 shell 能力，并增加华为账号登录、调试证书申请、HAP 签名与一键安装，供开发者和自动化脚本直接调用。

基线提交：`openharmony/developtools_hdc` 的 `8efffcf2fa2f5d4f997f2de8eb287432959417c8`。

## 功能

官方 hdc 的 `install`、`uninstall`、`shell`、`file send`、`file recv`、`fport` 等命令保持原有参数与行为。

新增命令：

| 命令 | 作用 |
| --- | --- |
| `bhdc targets [--json]` | 列出已连接设备，输出连接键、类型、状态与授权状态 |
| `bhdc login [--yes]` | 打开浏览器登录华为账号，通过本地回环地址接收授权结果 |
| `bhdc logout` | 删除本地凭据，并说明远端会话的处理方式 |
| `bhdc device udid [--target <设备>]` | 读取设备 UDID，多设备时必须指定目标 |
| `bhdc device list [--target <设备>]` | 同时列出本机连接设备与账号下已登记设备 |
| `bhdc device register [--target <设备>]` | 把当前设备登记到账号，已登记的设备不重复占用名额 |
| `bhdc cert apply --bundle <包名>` | 复用本机调试证书，只为新包名申请 Profile |
| `bhdc cert list [--team <团队ID>]` | 列出本机证书与 Profile，以及账号上的调试证书与名额 |
| `bhdc cert delete <证书ID>` | 删除账号上的一张调试证书，删除前要求确认 |
| `bhdc sign <hap> [--out <路径>]` | 使用本机材料签名并立即验签 |
| `bhdc install --auto-sign <hap> [hap ...]` | 检查材料、按主包在前的顺序签名、验签并安装 |
| `bhdc doctor [<hap>]` | 逐项体检凭据、实名、名额、设备、工具链、材料与安装包 |

`login`、`logout`、`device`、`cert`、`sign` 与 `install --auto-sign` 支持 `--json` 与 `--dry-run`。`--dry-run` 输出将要执行的命令，不写入状态文件，不访问登录与 AGC 接口，不安装应用。

### 登录

```bash
bhdc login
bhdc login --yes
bhdc logout
```

`login` 复刻 DevEco Studio 自动签名的登录流程，使用未公开接口，账号存在被风控的可能。首次登录前会显示风险提示；脚本使用时追加 `--yes` 明确接受该风险。

授权结果通过 `127.0.0.1` 的本地端口接收。浏览器完成登录后，页面会跳转到华为的登录成功页面。BetterHDC 不读取用户输入的密码，也不在进程参数、日志或错误信息中输出访问令牌。

凭据保存在用户目录下的 `~/.bhdc/credentials.json`，文件权限收敛为当前用户可读写。`logout` 删除该文件；DevEco 登录会话没有公开的远端注销接口，浏览器中的华为账号会话需要由用户在华为账号侧退出。

### 设备与证书

```bash
bhdc device udid
bhdc device udid --target <设备连接键>
bhdc cert apply --bundle com.example.app
bhdc cert apply --bundle com.example.app --force
bhdc cert list
```

设备存在多个时，`device udid`、`cert apply`、`sign` 与 `install --auto-sign` 都要求使用 `--target` 指定设备，不会自动选择第一台设备。设备连接键从 `bhdc targets --json` 的 `connectKey` 获取。

`cert apply` 依次完成以下工作：

1. 生成 ECC 密钥对与证书请求。
2. 读取 AppGallery Connect 团队列表。
3. 登记当前设备 UDID。
4. 申请调试证书并下载证书文件。
5. 申请绑定包名、证书与设备的调试 Profile 并下载 Profile 文件。
6. 校验 Profile，记录颁发时间与有效期。

调试证书是开发者身份凭证，与包名无关：本地已有可用证书时直接复用，只为新包名申请 Profile。只有本地没有可用证书时才会生成密钥并申请新证书。证书过期时命令会提示重新申请，并说明这会占用一个新的证书名额。

账号规则：

- 每个账号最多 3 张调试证书，每个应用最多 100 个 Profile，每个账号最多登记 100 台设备。
- 调试证书有效期取决于实名认证状态：已实名账号 1 年，未实名账号 14 天。
- 证书过期、丢失或被删除之后才需要重新申请，重新申请会占用新的名额。

材料保存在两处：

```text
~/.bhdc/certificates/<团队ID>/     debug.p12、debug.csr、debug.cer
~/.bhdc/profiles/<包名>_<设备UDID前缀>/debug.p7b
```

`cert list` 同时列出本机证书与 Profile，以及账号上每个团队的调试证书名额、已用数量、剩余数量与每张证书的颁发与到期时间，并标记哪张证书已被本机引用。`cert delete <证书ID>` 删除账号上的一张证书，删除前要求显式确认，并同步清理本机对应的证书材料与需要重新申请的 Profile。接口只提供删除证书，没有删除 Profile 的公开入口，Profile 需要重新申请覆盖。

账号下有多个团队时使用 `--team <团队ID>` 指定。当前版本只支持中国区华为账号。

### 设备与名额

```bash
bhdc device list
bhdc device register
bhdc device list --target <设备连接键>
```

`device list` 同时显示本机连接设备与账号下已登记设备，标记每台本机设备是否已登记到某个团队，并给出账号的设备名额、已登记数量与登记时间。`device register` 把当前设备登记到账号；设备已经登记过时直接说明并跳过，不重复占用名额。

### 签名与自动安装

```bash
bhdc sign app.hap
bhdc sign app.hap --out build/app-signed.hap
bhdc install --auto-sign app.hap
bhdc install --auto-sign app.hap --target <设备连接键>
```

`sign` 使用 `bhdc cert apply` 保存的材料生成签名，调用 HarmonyOS SDK 中的 `hap-sign-tool.jar`，随后执行 `verify-app` 验签。签名产物默认写入 `~/.bhdc/output/`，不覆盖原始 HAP。

`install --auto-sign` 读取 HAP 的包名，检查当前设备的材料。材料缺失或过期时先申请材料，再签名、验签，最后调用官方 `install -r` 安装。安装失败时读取 bundle manager 的输出并转换为中文处理建议，进程以非零退出码结束。

同一个应用同时有主包与共享包时，可以一次传入多个安装包，命令按主包在前、共享包在后的顺序依次签名与安装：

```bash
bhdc install --auto-sign entry-default.hap entry_shared.hap
```

顺序不能反过来：共享包的权限依赖主包声明，先装共享包会出现权限缺失。模块类型从 `module.json` 的 `module.type` 读取，`entry` 为主包，`hsp` 与 `shared` 为共享包；同一类内部保持命令行给出的顺序。某个包安装失败时命令立即停止，不再安装后面的包，并以非零退出码结束。

签名工具优先从 `DEVECO_SDK_HOME`、`OHOS_SDK_HOME` 等环境变量指向的 SDK 中查找 `hap-sign-tool.jar`。也可以设置 `BHDC_HAP_SIGN_TOOL` 指向该文件。找不到工具时会输出获取方式，不会静默失败。

### 体检

```bash
bhdc doctor
bhdc doctor app.hap
bhdc doctor app.hap --json
```

`doctor` 逐项检查并输出结果表：凭据是否存在、账号实名状态、账号调试证书名额、设备连接与授权、设备是否已登记到账号、签名工具与 Java 是否可用、本机证书与 Profile 是否在有效期内、安装包解析结果（包名、版本、模块、最低 API）。

每一项给出通过、警告或失败，失败项紧跟修复命令；`--json` 输出同样的结构化结果，`checks` 数组的元素包含 `name`、`status`、`detail` 与 `fix`。存在失败项时进程以非零退出码结束。

### JSON 输出

所有新增命令的 `--json` 输出顶层固定包含 `schema`、`version` 与 `ok`。成功示例：

```json
{
  "schema": 1,
  "version": "0.1.0",
  "ok": true,
  "bundleName": "com.example.app",
  "udid": "0123456789ABCDEF",
  "output": "/home/user/.bhdc/output/app-signed.hap",
  "verified": true
}
```

失败示例：

```json
{
  "schema": 1,
  "version": "0.1.0",
  "ok": false,
  "error": "签名材料已过期或文件不完整",
  "action": "请执行 bhdc cert apply --bundle com.example.app",
  "errors": [
    {
      "code": "signing",
      "reason": "签名材料已过期或文件不完整",
      "fix": "请执行 bhdc cert apply --bundle com.example.app"
    }
  ]
}
```

`errors` 数组的元素由稳定错误码 `code`、中文原因 `reason` 与可直接执行的修复命令 `fix` 组成，失败路径与成功路径都输出合法 JSON，不混入自由文本。完整错误码表见 `docs/commands.md`。

`bhdc help --json` 输出命令清单本身：每个命令的用途、用法、位置参数、选项、`--json` 字段、退出码，以及全部错误码。清单由命令定义表生成，与 `--help` 文本同源。

预演模式下增加 `dryRun: true` 与 `commands` 数组。

各命令的 JSON 字段：

- `targets`：`targets` 数组，元素包含 `connectKey`、`connType`、`status`、`devName` 与 `authorized`。
- `cert apply`：`reusedCertificate`、`reusedProfile`、`teamId`、`certName`、`certificateNotAfter`、`bundleName`、`udid`、`profileNotAfter`、`certificateDir`、`profileDir`。
- `cert list`：`certificates` 数组（`teamId`、`certId`、`certName`、`keystoreAlias`、`createdAt`、`expiresAt`、`expired`、`expiresSoon`、`bundleCount`、`directory`）、`profiles` 数组（`bundleName`、`udid`、`teamId`、`certName`、`createdAt`、`expiresAt`、`expired`、`expiresSoon`、`directory`）与 `teams` 数组（`teamId`、`teamName`、`certLimit`、`used`、`remaining`、`certificates`）。
- `cert delete`：`certId`、`certName`、`teamId`。
- `device list`：`targets` 数组（`connectKey`、`connType`、`status`、`authorized`、`registeredTeam`）与 `teams` 数组（`teamId`、`teamName`、`deviceLimit`、`registered`、`devices`）。
- `device register`：`registered`、`deviceId`、`deviceName`、`teamId`。
- `sign`：`bundleName`、`udid`、`output`、`verified`。
- `install --auto-sign`：`bundleName`、`udid` 与 `packages` 数组，元素包含 `path`、`bundleName`、`shared`、`output`、`exitCode`、`installed`。
- `doctor`：`checks` 数组，元素包含 `name`、`status`、`detail` 与 `fix`。

账号接口排查：设置 `BHDC_DEBUG_AGC=1` 会输出 AppGallery Connect 的原始响应，便于确认接口字段变化。

## 下载与使用

发布页在仓库的 [Releases](https://github.com/hongweifei/BetterHDC/releases)。按平台下载对应压缩包，解压后直接运行，不需要安装 HarmonyOS SDK、JDK 或 MSYS2：

```bash
tar xzf bhdc-0.1.0-linux-x86_64.tar.gz
./bhdc-0.1.0-linux-x86_64/bhdc --version
```

Windows 包解压后得到 `bhdc.exe`，macOS 包内附带所需的动态库，放在可执行文件同级的 `lib/` 下。Windows 的产物只依赖系统 DLL，可以独立运行；macOS 的依赖改为相对路径，也随包附带；Linux 的产物在最早的受支持发行版（Ubuntu 20.04，glibc 2.31）上构建，运行时需要系统提供 `libuv`、`openssl`、`libusb`、`liblz4`、`zlib` 与 `libstdc++`，这些库在主流发行版里都有。

校验下载文件：

```bash
sha256sum -c sha256sums.txt
```

签名与安装仍需要 JDK 17 或更高版本，以及 HarmonyOS SDK 中的 `hap-sign-tool.jar`；只查询设备、看体检结果时不需要。

Linux 上如果系统缺少上述运行库，可以用发行版包管理器安装，例如在 Debian 或 Ubuntu 上执行 `sudo apt-get install libuv1 libssl3 libusb-1.0-0 liblz4-1 zlib1g`。

## 非 ASCII 路径与中文

命令行参数、文件路径、输出与 JSON 全部按 UTF-8 处理：

- Windows 上从 `GetCommandLineW` 取宽字符参数再转成 UTF-8，系统代码页不是中文时也不会把中文参数变成问号。
- 打开、创建、删除、重命名文件时走宽字符接口，输出目录、材料目录、凭据文件与临时文件在中文路径下正常工作。
- 控制台输出使用 UTF-8，代码页 936 与 65001 都不乱码；重定向到文件时写出的就是 UTF-8 字节。
- JSON 里的设备名称、包名与路径原样输出 UTF-8，控制字符按 JSON 规范转义。
- 设备端的 `file send`、`file recv` 与 `shell` 使用 UTF-8 路径与参数。

已知限制：设备端路径能否显示为中文取决于设备文件系统与 `bm`/`shell` 的显示环境，本工具只负责按 UTF-8 传输字节。

## 面向自动化调用

完整规范在 [docs/commands.md](docs/commands.md)，包含一条串起登录、体检、申请证书、签名与安装的调用示例、每个命令的 `--json` 字段表、退出码与错误码表。

要点：

- 每个命令都支持 `--json` 与 `--dry-run`，预演输出的结构与真实执行一致，只有 `dryRun` 为真。
- 需要确认的动作（`logout`、`cert delete`、`login`）提供 `--yes`；没有交互终端时不会等待输入，直接以 `confirmation-required` 失败并提示加 `--yes`。
- 退出码只有三种：`0` 成功、`1` 业务失败、`2` 命令或参数不合法。业务失败的稳定原因在 JSON 的 `errors` 里。
- 需要人参与的只有 `login`：它会在浏览器里打开华为账号授权页，其余命令都可以无人值守执行。

## 构建

依赖全部来自系统包管理器，不需要自己编译 libuv、OpenSSL、libusb、lz4 与 zlib。签名与安装还需要 JDK 17 或更高版本，以及 HarmonyOS SDK 中的 `hap-sign-tool.jar`。

| 平台 | 包管理器 | 安装命令 |
| --- | --- | --- |
| Debian 或 Ubuntu | apt | `sudo apt-get install build-essential clang cmake pkg-config libuv1-dev libssl-dev libusb-1.0-0-dev liblz4-dev zlib1g-dev python3 curl` |
| Windows | MSYS2 pacman，UCRT64 终端 | `pacman -S --needed make mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-make mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-libuv mingw-w64-ucrt-x86_64-openssl mingw-w64-ucrt-x86_64-libusb mingw-w64-ucrt-x86_64-lz4 mingw-w64-ucrt-x86_64-zlib mingw-w64-ucrt-x86_64-python` |
| macOS | Homebrew | `brew install cmake pkg-config libuv openssl libusb lz4` |

Windows 使用 MSYS2 的 **UCRT64** 子系统，依赖包名带 `mingw-w64-ucrt-x86_64-` 前缀。在 UCRT64 终端里执行构建命令，`pacman` 与编译器都在该子系统的 `PATH` 中。CMake 需要 Python 解释器生成 `hdc_hash_gen.h`，因此 Python 包也在安装清单里。`libusb` 只存在于 UCRT64 与 CLANG64 仓库，MinGW64 仓库没有这个包，所以 Windows 的 GCC 构建固定使用 UCRT64。

### 工具链选择

```bash
bash scripts/build.sh linux
bash scripts/build.sh linux clang
bash scripts/build.sh windows
bash scripts/build.sh macos
```

第二个参数选择编译器，`default` 使用平台默认编译器（Linux 是 GCC，macOS 是 Apple Clang，Windows 是 UCRT64 的 GCC），`clang` 使用 Clang，Windows 不支持 `clang`。也可以用 `CC` 与 `CXX` 环境变量指定编译器，首次配置时生效。

支持矩阵：

| 平台 | GCC | Clang | Zig |
| --- | --- | --- | --- |
| Linux | 支持 | 支持 | 不支持 |
| Windows | 支持（UCRT64） | 不支持 | 不支持 |
| macOS | 不支持 | 支持（Apple Clang） | 不支持 |

推荐组合：Linux 用 GCC，Windows 用 UCRT64 的 GCC，macOS 用 Apple Clang。

Windows 的 Clang 与 Zig 都不在支持范围：两者都用 libc++，而上游代码在 `src/common/base.cpp` 的 `Fopen` 里使用 `std::wstring_convert`，libc++ 已经移除该部件，编译直接失败。CLANG64 仓库的 libusb 虽可安装，编译仍然过不去，因此不从包管理器另找替代方案，也不把它写进支持矩阵。

C 运行时一致性：Windows 只用 UCRT64 一个子系统，依赖全部来自该子系统，不存在跨子系统混链。UCRT 的 `stdio.h` 自带 `fscanf_s` 等 `*_s` 系列的静态内联实现，与 `third_party/bounds_checking_function` 里的同名实现重复定义；配置阶段会探测当前 C 运行时是否已声明 `fscanf_s`，已声明时不再编译上游 securec 里对应的十八个文件，由 C 运行时提供实现。UCRT 唯一缺的是 `snprintf_s`，由 `src/host/better/crt_compat.cpp` 补上，它直接用 C 运行时的 `vsnprintf` 实现同样的截断行为。

### 产物路径

```text
build/linux/bhdc
build/linux-clang/bhdc
build/windows/bhdc.exe
build/macos/bhdc
```

测试目标随主程序一起构建：

```bash
ctest --test-dir build/windows --output-on-failure
```

### 交叉编译

CMake 是唯一构建入口，Windows 的交叉编译用 `cmake/toolchains/mingw-w64.cmake`，并把 `BHDC_DEPS_PREFIX` 指向目标平台的依赖前缀（libuv、OpenSSL、libusb、lz4、zlib 的头文件与静态库）。

### 持续集成与预编译包

`.github/workflows/build.yml` 在 Linux（GCC 与 Clang）、Windows（UCRT64 的 GCC）与 macOS（Apple Clang）上分别构建并运行测试，每个组合都产出压缩包。推送到 `master` 与标签时触发；推送标签时自动发布 Release，预编译包在仓库的 [Releases](https://github.com/hongweifei/BetterHDC/releases) 页面下载，不需要自己构建。

上游的 `BUILD.gn` 构建保持原样，供 OpenHarmony 整机集成使用。

## 使用示例

```bash
bhdc targets --json
bhdc shell bm get -u
bhdc file send local.hap /data/local/tmp/local.hap
bhdc file recv /data/local/tmp/local.hap local.hap
bhdc login
bhdc device udid
bhdc cert apply --bundle com.example.app
bhdc sign app.hap
bhdc install --auto-sign app.hap
bhdc uninstall com.example.app
```

如果本机已经运行官方 `hdc` 服务，先执行 `hdc kill`，避免旧服务占用端口并拒绝识别新增命令。

未知命令输出中文提示并以退出码 2 结束；命令格式不被服务端接受时输出服务端的失败信息并以退出码 1 结束，两者都可以交给脚本判断。

`install --auto-sign` 失败时输出 bundle manager 的原始错误码与中文处理建议，并返回非零退出码。常见错误码：

| 错误码 | 含义 | 处理方式 |
| --- | --- | --- |
| 9568322 | Profile 未包含当前设备 UDID | 重新申请包含该设备 UDID 的 Profile |
| 9568332 | 已安装应用与新包签名不一致 | 卸载旧版本后重新安装 |
| 9568289 | 申请了未授权的权限 | 调整模块权限并重新申请 Profile |
| 9568320 | 安装包未签名 | 对 HAP 签名后重新安装 |
| 9568324 | 签名校验失败 | 检查证书、Profile 与密钥是否匹配，重新签名 |
| 9568263 | 设备已安装更高版本 | 先卸载旧版本再安装 |

## 测试

构建测试目标并运行本地测试：

```bash
cmake --preset linux -DBHDC_BUILD_TESTS=ON
cmake --build --preset linux
ctest --test-dir build/linux --output-on-failure
```

测试覆盖材料目录、凭据文件权限、材料清单、密钥与证书请求生成、签名、验签、Profile 解析、压缩 HAP 包名读取与失败分支。

签名与 Profile 测试需要本机提供测试材料，通过以下环境变量指定；未设置时测试输出跳过说明：

```text
BHDC_TEST_P12
BHDC_TEST_CER
BHDC_TEST_P7B
BHDC_TEST_HAP
BHDC_TEST_HAP_COMPRESSED
BHDC_TEST_KEY_ALIAS
BHDC_TEST_KEYSTORE_PASSWORD
BHDC_TEST_KEY_PASSWORD
```

登录、证书申请与真机安装需要真实华为账号、已登记设备及开发者模式，无法在离线环境验证。

## 与上游的关系

上游主仓与镜像：

```text
https://gitee.com/openharmony/developtools_hdc.git
https://github.com/openharmony/developtools_hdc.git
```

追上游 master：

```bash
git fetch upstream
git merge upstream/master
```

切换到发布标签：

```bash
git fetch upstream --tags
git checkout -B master OpenHarmony-v6.0-Release
```

上游标签保留在本地。更新后执行 `bash scripts/build.sh linux` 验证构建。

## 限制与安全

- 登录与自动签名复刻 DevEco Studio 自动签名流程，使用未公开接口；账号存在被风控的可能。
- 不实现签名校验绕过，不伪造证书或 Profile，不分发他人的证书与 Profile。
- 不缓存用户明文密码。访问令牌只写入本地凭据文件，文件权限收敛为当前用户可读写。
- 不在日志、进程参数或错误信息中输出访问令牌与证书内容。
- 当前版本只支持中国区华为账号。
- 不修改设备系统分区，不获取 root，不安装系统应用。
- 在 Windows 上使用非 ASCII 路径可能导致文件传输失败，建议使用路径较短的 ASCII 目录。

## 历史中的预编译文件

上游早期提交包含三个预编译可执行文件：

```text
prebuilt/hdc.x86_64.exe
prebuilt/windows/hdc-std.exe
prebuilt/windows/hdc_std.exe
```

这些文件来自 OpenHarmony 上游仓库，遵循 Apache-2.0 许可证，本仓库的 HEAD 中不存在这些路径。它们不是 BetterHDC 的构建产物，也不是签名材料。

## 许可证

Apache-2.0。参见 `LICENSE` 与 `NOTICE`。
