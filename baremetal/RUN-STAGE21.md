# Fhzfhos Stage2.1 实机运行说明（用户态命名空间 ABI）

Stage2.1 把 Stage2.0 的内核文件系统能力开放给真实 PE 程序：新增 65-72 号
系统调用，fhcrt 承接 Win32 目录/删除/改名/截断/当前目录 API。

## 一键复现

```bash
cd baremetal            # 仓库实际构建目录（Makefile 所在层）
make                    # 构建 fhos.img / kernel64.bin / fhcrt.bin
make check              # 383/383 静态与宿主单元断言

# 真实 PE 掉电回环（三轮：fsops 新增，stdio/win32 回归）
make fsops-test
make pe-persist-test
make w32-persist-test

# 控制台命名空间回归（两轮 25 条命令）
python3 tools/qfs.py
```

> 环境依赖：`qemu-system-x86_64`、`x86_64-w64-mingw32-gcc`。
> Ubuntu 源故障时可换阿里云镜像后安装：
> `sudo apt-get install -y qemu-system-x86 gcc-mingw-w64-x86-64 binutils-mingw-w64-x86-64`

## fsops 验收程序做了什么

`user/fsops_demo.c` 编译为 `FSOPS.EXE`，由 `BOOT.CFG` 的 `autorun=` 自动执行。

第一次启动（看到 `FS_WRITE_OK` 后测试框架直接 SIGKILL 模拟掉电）：

1. `CreateDirectoryA("OPSDIR")`，重复创建断言 `GetLastError()==183`；
2. 建 `OPSDIR/EMPTY`；
3. `SetCurrentDirectoryA("OPSDIR")` 后用相对名写 `F.TXT`（16 字节）并关闭落盘；
4. 只读重开 → `SetFilePointer(...,5,FILE_BEGIN)` → `SetEndOfFile()` 截断到 5；
5. `MoveFileA("F.TXT","G.TXT")`；
6. 建 `DEL.ME` 后 `DeleteFileA`，`RemoveDirectoryA("EMPTY")`；
7. 写 `DONE` 标记。

第二次启动（重新挂载 FAT32，靠 `DONE` 进入校验分支，输出 `FS_REBOOT_OK`）：

- `G.TXT` 长度恰为 5、内容为 `01234`；
- `DEL.ME` 不存在、`EMPTY` 已删除（再删返回 `ERROR_FILE_NOT_FOUND=2`）。

## 关键设计：为什么需要 72 号 ftruncate

`SetEndOfFile` 在 Win32 语义里要求句柄保持打开，而 Stage2.0 的**按路径**
截断会因 fd 占用保护（`vfs_name_busy`）返回 `BUSY(32)`。二者冲突。

因此新增按 fd 的 `SYS_FS_FTRUNCATE(72)`：直接对该打开文件的目录项截断，
豁免自身占用检查，并同步 `vnode.size` 与文件偏移。fhcrt 对持有内核 fd 的
读句柄走 72；写缓冲流必须先 `CloseHandle` 落盘再重开截断，否则关闭时的整文件
回写会覆盖截断结果。

## 产物

- 系统盘：`build/fhos.img`（327680 字节）
- 内核：`build/kernel64.bin`（约 104 KB，上限 256 KB）
- 用户 CRT：`build/fhcrt.bin`（约 13 KB，85 个导出符号）
- 验收 PE：`build/FSOPS.EXE`

## 仍未做

8.3 短名之外的长名/中文、文件权限、块缓存（M3）；`g_fs_last_err` 与 cwd
仍是内核单会话全局，多进程并发前需移入 PCB/TEB。
