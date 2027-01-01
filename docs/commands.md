# 面向自动化调用的命令规范

本文写给脚本与智能体：每个命令怎么调用、`--json` 输出什么字段、失败时怎么判断。

## 一条完整流程

```bash
bhdc login --yes                 # 只有这一步需要人在浏览器里授权
bhdc doctor --json               # 体检：凭据、名额、设备、签名工具
bhdc cert apply --bundle com.example.app --team 420086000301370402 --json
bhdc sign app.hap --json
bhdc install --auto-sign app.hap --json
```

无人值守时可以先全部加 `--dry-run` 走一遍，确认命令与路径，再去掉预演：

```bash
bhdc cert apply --bundle com.example.app --dry-run --json
```

## 通用约定

- 顶层字段固定为 `schema`、`version`、`ok`；失败时额外有 `error`、`action`、`errors`。
- `errors` 的元素包含 `code`（稳定错误码）、`reason`（中文原因）、`fix`（可直接执行的修复命令）。
- 预演模式额外有 `dryRun: true`，并把将要执行的命令放在 `commands` 数组里。
- 颜色与进度提示只写向终端，`--json` 输出始终是纯 JSON，可以被任意解析器读取。
- 没有交互终端时，需要确认的命令不会等待输入，而是返回 `confirmation-required` 并提示加 `--yes`。

## 退出码

| 退出码 | 含义 |
| --- | --- |
| 0 | 成功 |
| 1 | 业务失败，原因见 JSON 的 `errors` |
| 2 | 命令或参数不合法 |

## 错误码

| 错误码 | 含义 | 修复命令 |
| --- | --- | --- |
| `usage` | 命令或参数不合法 | `bhdc help --json` |
| `login-required` | 凭据缺失或已失效 | `bhdc login` |
| `agc` | AppGallery Connect 拒绝了请求 | `bhdc doctor` |
| `certificate-quota` | 团队的调试证书名额已用满 | `bhdc cert list` 后执行 `bhdc cert delete <证书ID> --yes` |
| `device-not-found` | 没有可用设备或连接键不匹配 | `bhdc targets --json` |
| `device-unauthorized` | 设备未授权调试 | 在设备上允许调试后执行 `bhdc targets --json` |
| `device-not-registered` | 设备未登记到账号 | `bhdc device register` |
| `signing` | 签名、验签或密钥材料生成失败 | `bhdc doctor` |
| `install` | 安装失败 | `bhdc install --auto-sign <hap>`，或按输出里的错误码处理 |
| `io` | 文件读写失败 | 检查输出目录与材料目录的权限 |
| `confirmation-required` | 需要确认但没有交互终端 | 在命令后加 `--yes` |
| `unsupported` | 当前平台或账号不支持该操作 | 按提示改用支持的组合 |
| `internal` | 未预期的内部错误 | `bhdc doctor` 后带输出反馈 |

## 命令与 JSON 字段

### targets

`bhdc targets [--json]`。列出已连接设备。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `targets` | array | 元素含 `connectKey`、`connType`、`status`、`devName`、`authorized` |

### login

`bhdc login [--yes] [--json] [--dry-run]`。在浏览器里完成授权并写入凭据，需要人参与。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `uid` | string | 账号标识，已脱敏 |
| `teamId` | string | 默认团队标识 |

### logout

`bhdc logout [--yes] [--json] [--dry-run]`。删除本机凭据与材料，需要 `--yes`。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `removed` | array | 被删除的路径 |

### device udid

`bhdc device udid [--target <连接键>] [--json] [--dry-run]`。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `udid` | string | 设备标识前八位加省略号 |
| `udidLength` | number | 设备标识长度 |

### device list

`bhdc device list [--target <连接键>] [--json] [--dry-run]`。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `targets` | array | 本机设备，元素含 `connectKey`、`connType`、`status`、`authorized`、`registeredTeam` |
| `teams` | array | 团队数组，元素含 `teamId`、`teamName`、`deviceLimit`、`registered`、`devices` |

### device register

`bhdc device register [--target <连接键>] [--team <团队ID>] [--json] [--dry-run]`。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `registered` | boolean | 本次是否新登记 |
| `deviceId` | string | 账号上的设备标识 |
| `deviceName` | string | 设备名称 |
| `teamId` | string | 团队标识 |

### cert apply

`bhdc cert apply --bundle <包名> [--force] [--team <团队ID>] [--target <连接键>] [--json] [--dry-run]`。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `reusedCertificate` | boolean | 是否复用本机已有证书 |
| `reusedProfile` | boolean | 是否复用本机已有 Profile |
| `teamId` | string | 团队标识 |
| `certName` | string | 证书名 |
| `certificateNotAfter` | string | 证书到期时间 |
| `bundleName` | string | 包名 |
| `udid` | string | 设备标识，已脱敏 |
| `profileNotAfter` | string | Profile 到期时间 |

### cert list

`bhdc cert list [--team <团队ID>] [--json] [--dry-run]`。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `certificates` | array | 本机证书，元素含 `teamId`、`certId`、`certName`、`createdAt`、`expiresAt`、`expired`、`expiresSoon` |
| `profiles` | array | 本机 Profile，元素含 `bundleName`、`udid`、`teamId`、`certName`、`expiresAt` |
| `teams` | array | 团队数组，元素含 `teamId`、`teamName`、`certLimit`、`used`、`remaining`、`certificates` |

### cert delete

`bhdc cert delete <证书ID> [--team <团队ID>] [--yes] [--json] [--dry-run]`，需要 `--yes`。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `certId` | string | 被删除的证书标识 |
| `certName` | string | 被删除的证书名称 |
| `teamId` | string | 团队标识 |

### sign

`bhdc sign <hap> [--out <路径>] [--bundle <包名>] [--target <连接键>] [--json] [--dry-run]`。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `bundleName` | string | 包名 |
| `udid` | string | 设备标识，已脱敏 |
| `output` | string | 签名产物路径 |
| `verified` | boolean | 验签是否通过 |

### install --auto-sign

`bhdc install --auto-sign <hap> [hap ...] [--bundle <包名>] [--target <连接键>] [--json] [--dry-run]`。多个包按主包在前、共享包在后依次处理。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `bundleName` | string | 主包包名 |
| `udid` | string | 设备标识，已脱敏 |
| `packages` | array | 元素含 `path`、`bundleName`、`shared`、`output`、`exitCode`、`installed` |

### doctor

`bhdc doctor [<hap>] [--target <连接键>] [--json]`。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `checks` | array | 元素含 `name`、`status`（`pass`、`warn`、`fail`）、`detail`、`fix` |

存在 `fail` 时退出码为 1。

### shell、file send、file recv、uninstall

这些命令沿用上游语义，不输出 JSON：`shell` 把设备端输出写到标准输出，`file send` 与 `file recv` 传输文件，`uninstall` 卸载应用。

### help

`bhdc help` 打印命令清单；`bhdc help --json` 输出完整规范，包含 `commands` 数组（元素含 `name`、`summary`、`usage`、`arguments`、`options`、`jsonFields`、`dryRun`、`confirmation`、`exitCodes`）与 `errors` 数组（元素含 `code`、`exitCode`、`meaning`、`fix`）。清单由命令定义表生成，与 `--help` 文本同源。
