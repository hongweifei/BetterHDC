# BetterHDC

BetterHDC 是 OpenHarmony `developtools_hdc` 的源码 fork。它在保留官方设备连接、文件传输、端口转发与 shell 能力的基础上，增加结构化设备列表与安装结果退出码，供脚本、CI 与自动化工具直接调用。

基线提交：`openharmony/developtools_hdc` 的 `8efffcf2fa2f5d4f997f2de8eb287432959417c8`。

## 功能

官方 hdc 的 `install`、`uninstall`、`shell`、`file send`、`file recv`、`fport` 等命令保持原有参数与行为。

新增命令：

```text
betterhdc targets [--json]
```

`targets` 列出已连接设备。`--json` 输出一个 JSON 对象，字段如下：

```json
{
  "schema": 1,
  "targets": [
    {
      "connectKey": "设备连接键",
      "connType": "USB",
      "status": "Connected",
      "devName": "设备名称",
      "authorized": true
    }
  ]
}
```

`install` 与 `uninstall` 解析设备端 bundle manager 的输出，成功返回 `0`，失败返回非零退出码。官方 hdc 的客户端在命令结束后固定退出 `0`，不携带安装失败信息；BetterHDC 修正了这一行为。

## 构建

依赖：CMake 3.20 或更高版本、C++17 编译器、Python 3、libuv、OpenSSL、libusb、lz4。Windows 使用 MinGW-w64，不支持 MSVC。

一条命令完成构建：

```bash
bash scripts/build.sh linux
bash scripts/build.sh windows
bash scripts/build.sh macos
```

产物路径：

```text
build/linux/betterhdc
build/windows/betterhdc.exe
build/macos/betterhdc
```

Linux 依赖示例：

```bash
sudo apt-get install libuv1-dev libssl-dev libusb-1.0-0-dev liblz4-dev python3
```

macOS 依赖示例：

```bash
brew install libuv openssl libusb lz4 pkg-config python3
```

Windows 使用 MSYS2 MinGW-w64 时，安装 `mingw-w64-x86_64-gcc`、`mingw-w64-x86_64-cmake`、`mingw-w64-x86_64-libuv`、`mingw-w64-x86_64-openssl`、`mingw-w64-x86_64-libusb`、`mingw-w64-x86_64-lz4`，然后执行 `bash scripts/build.sh windows`。脚本读取 `MINGW_PREFIX`，直接使用 MSYS2 依赖。

在 Linux 上为 Windows 交叉编译时，先执行 `bash scripts/build-deps.sh windows`。脚本下载并编译 libuv、OpenSSL、libusb、lz4 与 securec，产物写入 `third_party/deps/windows`。

## 使用

```bash
betterhdc targets --json
betterhdc shell bm get -u
betterhdc file send local.hap /data/local/tmp/local.hap
betterhdc file recv /data/local/tmp/local.hap local.hap
betterhdc install -r app.hap
betterhdc uninstall com.example.app
```

`install` 失败时，命令输出 bundle manager 的原始错误码与原因，并返回非零退出码。常见错误码：

| 错误码 | 含义 | 处理方式 |
| --- | --- | --- |
| 9568322 | Profile 未包含当前设备 UDID | 重新申请包含该设备 UDID 的 Profile |
| 9568332 | 已安装应用与新包签名不一致 | 卸载旧版本后重新安装 |
| 9568289 | 申请了未授权的权限 | 调整模块权限并重新申请 Profile |
| 9568320 | 安装包未签名 | 对 HAP 签名后重新安装 |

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

- 本版本不包含华为账号登录、证书申请与自动签名命令。签名材料由用户提供，签名工具由 HarmonyOS SDK 提供。
- 不实现签名校验绕过，不伪造证书或 Profile，不分发他人的证书与 Profile。
- 不缓存用户明文密码或令牌。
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
