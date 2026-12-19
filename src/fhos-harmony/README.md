# fhos-harmony

鸿蒙 OpenHarmony 应用（HAP）解析与 ArkUI 桥接占位组件。

署名：
- 公司：晋江市虹启智信息咨询工作室
- 中心：飞扬研发中心
- 负责人：吴赐虹

## 组件职责

fhos 需要兼容鸿蒙 OpenHarmony 应用。OpenHarmony 应用以 HAP（HarmonyOS
Ability Package）形式分发，HAP 本质是一个 ZIP 容器，内部包含：

- `config.json`：应用配置（包名 bundleName、版本号、模块与 ability 声明等）
- HAP 字节码：应用可执行代码（.abc 文件，ArkCompiler 字节码）
- 资源与 so 库等

本组件提供三部分能力：

1. **HAP 解析（骨架级）**：读取 HAP 文件字节流，校验 ZIP 签名
   （`PK\x03\x04` 魔数在节区内出现），定位第一个 `config.json` 条目
   （仅记录偏移与长度），并填充 `FhosHapInfo`
   元数据（包名、版本、ability 列表占位、模块数）。
   对应接口 `fhos_hap_parse`。
2. **config.json 解压提取**：在骨架解析基础上，通过 ZIP 中央目录
   （EOCD）定位 `config.json` 条目，支持 stored（方式 0）直接拷贝；
   deflate（方式 8）在编译期定义 `FHOS_ENABLE_ZLIB` 并链接 zlib 时
   用 `uncompress` 解压，否则返回 `FHOS_HARMONY_ERR_UNSUPPORTED`。
   对应接口 `fhos_hap_extract_config`。
3. **ArkUI 桥接占位**：当前阶段仅预留公共头与数据结构，后续阶段
   在此之上实现 ArkUI 页面描述到 fhos 内部 UI 树的桥接。
   本组件不替代 OpenHarmony 运行时，也不执行 HAP 字节码。

## 算法说明

HAP 解析采用 ZIP 本地文件头扫描方式：

1. 在字节流中查找 ZIP 本地文件头签名 `PK\x03\x04`
   （小端 32 位值 `0x04034b50`）。若整个字节流中不存在该签名，
   判定为非法 HAP，返回 `FHOS_HARMONY_ERR_BAD_HAP`。
2. 从每个本地文件头读取文件名长度（偏移 26，2 字节）、扩展字段长度
   （偏移 28，2 字节）与压缩后数据大小（偏移 18，4 字节），据此计算
   文件数据区偏移。
3. 若文件名恰为 `config.json`，则记录其数据区偏移与长度，作为
   `FhosHapInfo.config_offset` / `config_length`。
4. 骨架级从 `config.json` 内容中粗提取 `bundleName`、`versionName`、
   `versionCode` 字段；ability 列表填一个占位项，模块数填占位值 1。

`fhos_hap_extract_config` 的解压提取算法：

1. 从字节流末尾逆序扫描 EOCD 记录签名 `PK\x05\x06`（`0x06054b50`），
   校验注释长度与文件大小吻合，定位中央目录起始偏移与条目数。
2. 遍历中央目录条目（签名 `PK\x01\x02`，固定部分 46 字节），读取
   压缩方式、压缩/原始大小、文件名长度与本地头偏移。文件名兼容
   子目录前缀（取最后一个 `/` 之后的部分比对 `config.json`）。
3. stored：从本地头偏移 + 30 + 文件名长 + 扩展长算出数据起点，
   直接拷贝 `comp_size` 字节到输出缓冲，补 `'\0'`。
4. deflate：启用 zlib 时用 `uncompress` 解压；未启用返回 `UNSUPPORTED`。
5. 输出缓冲不足返回 `FHOS_HARMONY_ERR_NO_MEMORY`；无 EOCD 返回
   `FHOS_HARMONY_ERR_BAD_HAP`；未找到条目返回 `FHOS_HARMONY_ERR_NOT_FOUND`。

注意：`fhos_hap_parse` 仍为骨架级，不校验 CRC、不解析完整 JSON 结构；
解压提取由独立的 `fhos_hap_extract_config` 承担。完整 JSON 结构化解析
留待后续阶段。

## 文件结构

```
fhos-harmony/
├── fhos-harmony.h      # 公共头：错误码、FhosHapInfo、接口声明
├── fhos-hap.c          # HAP 骨架解析 + config.json 解压提取实现
├── Makefile            # 构建脚本（all / test / clean）
├── tests/
│   └── test-hap.c      # 单元测试（解析 + 解压提取）
└── README.md           # 本文档
```

## 编译方法

目标平台：Debian 12 / Linux x86_64，编译器 gcc，标准 C99，
仅 C 标准库。deflate 解压需额外定义 `FHOS_ENABLE_ZLIB` 并链接 `-lz`
（stored 方式不需要 zlib）。

```sh
make all    # 编译测试程序 tests/test-hap
make test   # 编译并运行测试，验证 HAP 解析与解压逻辑
make clean  # 清理构建产物
```

测试用例覆盖（6 组）：

- 合法伪 HAP（含 `PK\x03\x04` 节区与伪 `config.json`）解析成功，
  包名字段非空且与预期一致；
- 无 ZIP 签名的字节流返回 `FHOS_HARMONY_ERR_BAD_HAP`；
- 空参数返回 `FHOS_HARMONY_ERR_INVALID_ARG`；
- 完整 ZIP（本地头 + 中央目录 + EOCD）stored 方式提取 `config.json`
  成功，内容与原文一致且含预期包名；
- 输出缓冲不足返回 `FHOS_HARMONY_ERR_NO_MEMORY`；
- 无 EOCD 的字节流提取时返回 `FHOS_HARMONY_ERR_BAD_HAP`。