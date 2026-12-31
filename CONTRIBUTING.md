# 贡献指南

## 构建

```bash
bash scripts/build.sh linux
```

Windows 使用 MSYS2 MinGW-w64：

```bash
bash scripts/build.sh windows
```

交叉编译 Windows 版本：

```bash
bash scripts/build-deps.sh windows
bash scripts/build.sh windows
```

## 追上游

```bash
git fetch upstream
git merge upstream/master
```

切换到发布标签：

```bash
git fetch upstream --tags
git checkout -B master OpenHarmony-v6.0-Release
```

## 提交规则

- 一个提交只解决一个主题。
- 提交信息使用中文，格式为 `类型: 中文祈使句`，概括行不加句号并控制在一行内。
- 类型取值为 `build`、`feat`、`docs`、`chore`、`fix`、`refactor`、`test`。
- 示例：`feat: 增加 targets 的 JSON 输出`。
- 需要说明原因、影响或取舍时，在空行之后写中文正文，每段使用完整句子，不写过程记录。
- 不出现期数、阶段、本期、临时、待办或 TODO 这类词。
- 不提交构建产物、签名材料与账号凭据。
- 保留 Apache-2.0 许可证、`NOTICE` 与所有上游版权头。
- 修改命令行为时同时更新 `README.md` 的命令说明。

## 冲突重点

- `BUILD.gn` 与 `bundle.json`：上游构建描述与依赖。
- `src/host/main.cpp`：命令注册与参数切分。
- `src/host/translate.cpp`：命令到协议命令的映射。
- `src/host/server_for_client.cpp`：本地命令与设备命令的分流。
- `src/host/host_app.cpp`：安装结果与退出码。
