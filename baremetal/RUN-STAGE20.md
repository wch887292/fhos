# Fhzfhos Stage2.0 运行说明

Stage2.0 在 Stage1.9 桌面之下补齐了文件系统命名空间操作：子目录、路径、
删除、改名、截断、追加、当前目录与可区分错误码。默认数据盘不放
`BOOT.CFG`，开机停在文本控制台 `Fhzfhos>`；`gui=1` 时仍自动进桌面。

## 1. QEMU 手动运行

```bash
# 系统盘（含内核）
qemu-system-x86_64 -M pc -m 512 \
  -drive file=build/fhos.img,format=raw,if=ide \
  -device ich9-ahci,id=ahci \
  -drive file=fs-data.img,if=none,id=hd1,format=raw \
  -device ide-hd,drive=hd1,bus=ahci.0 \
  -serial stdio
```

制作一张干净数据盘（64MB，根目录放一个 README）：

```bash
echo "hello" > README.TXT
python3 tools/mkfat32.py --out fs-data.img --size-mb 64 \
  --file README.TXT:README.TXT
```

> 注意：QEMU 会对系统盘加写锁，重复启动前先关掉旧 QEMU；自动化脚本会把
> 系统盘复制到临时目录再启动。

## 2. 控制台命令

| 命令 | 作用 | 示例 |
|---|---|---|
| `pwd` | 打印当前目录 | `pwd` → `\DIR1` |
| `cd [PATH]` | 切换目录（支持 `..`、`/`、`\`） | `cd ../DIR2` |
| `ls [PATH]` | 列目录，缺省列当前目录 | `ls DIR2` |
| `mkdir PATH` | 建目录（别名 `md`） | `mkdir A/B`（B 的父必须存在） |
| `rmdir PATH` | 删空目录（别名 `rd`） | `rmdir DIR2` |
| `del PATH` | 删文件（别名 `rm`） | `del DIR2/A.TXT` |
| `ren OLD NEW` | 改名/同卷移动（别名 `mv`） | `ren A.TXT B.TXT` |
| `write PATH TEXT` | 覆盖写文本 | `write DIR/A.TXT hello` |
| `add PATH TEXT` | 末尾追加（不存在则新建） | `add A.TXT -more` |
| `cat PATH` | 读文件 | `cat DIR/A.TXT` |
| `trunc PATH N` | 截断/扩展到 N 字节 | `trunc BIG.TXT 5` |

路径规则：

- 以 `\` 或 `/` 开头是绝对路径（相对 FAT 根），否则相对当前目录；
- `.` 是当前目录，`..` 是父目录（根的 `..` 仍是根）；
- 本阶段只支持 **8.3 短名**（主名 ≤8、扩展名 ≤3），不支持长名和中文，
  非法名返回 `invalid 8.3 name`，不会写出乱码目录项。

## 3. 错误码（串口可见）

| 英文提示 | 含义 |
|---|---|
| `no such file or directory` | 路径或最后一段不存在 |
| `target already exists` | 新建/改名目标已存在 |
| `a path component is not a directory` | 路径中间段是文件 |
| `is a directory` / `not a directory` | 对目录做文件操作 / 反之 |
| `directory not empty` | `rmdir` 的目录里还有文件 |
| `file is open (fd busy)` | 文件仍被打开的 fd 占用 |
| `no space / directory full` | 数据簇或目录槽耗尽 |
| `invalid 8.3 name ...` | 名字非法或为长名/中文 |
| `I/O or FAT chain error` | 块设备或 FAT 链结构错误 |

## 4. 自动化验证

```bash
make                         # 构建 build/fhos.img
python3 tools/qfs.py         # 两轮 QEMU：操作 + 重启持久化
make check                   # 350/350 静态断言与宿主测试
```

`qfs.py` 会在 `/tmp/fswork/` 生成数据盘、两轮串口日志与每轮系统盘副本。
通过时输出：

```
[qfs] PASS stage2.0 filesystem verification (2 boots, 25 commands)
```

第二轮重启专门确认：截断后的文件大小、已删除的文件与目录不会复活。

## 5. 已知边界

- 暂无长文件名（LFN）、权限位、多用户与块缓存；
- `file is open` 是内核单会话 fd 占用检查，不是多进程文件锁；
- 这些能力尚未暴露为用户态系统调用，PE 程序暂不能直接 `DeleteFileA`；
  计划在 Stage2.1 接系统调用号与 Win32 文件 API。
