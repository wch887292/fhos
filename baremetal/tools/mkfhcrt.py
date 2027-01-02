#!/usr/bin/env python3
"""从 fhcrt 的 nm 输出生成内核用的符号偏移表（Stage1.8.4）

fhcrt 被装载到固定的 FHCRT_BASE，所以符号的"值"就是它在 blob 里的偏移。
函数和全局变量在这个模型下没有区别：IAT 里填 FHCRT_BASE + off，
程序 call [IAT] 就跳进 fhcrt 的函数，读 [IAT] 就拿到变量地址。
"""
import re
import subprocess
import sys

# fhcrt 以 . = 0 链接，nm 给的地址就是 blob 内偏移，内核填 IAT 时用
# FHCRT_BASE + off。库内绝对指针一律不存 RVA，见 user/fhcrt.c 的 fc_init_ptrs。

# 只导出这些符号（对应普通 main() 程序的导入表），其余内部符号不暴露
EXPORT_NAMES = [
    # ---- msvcrt ----
    "__C_specific_handler", "___lc_codepage_func", "___mb_cur_max_func",
    "__getmainargs", "__initenv", "__iob_func", "__lconv_init",
    "__set_app_type", "__setusermatherr", "_acmdln", "_amsg_exit",
    "_cexit", "_commode", "_errno", "_fmode", "_initterm", "_lock",
    "_onexit", "_unlock", "abort", "calloc", "exit", "fprintf", "fputc",
    "free", "fwrite", "localeconv", "malloc", "memcpy", "memmove", "signal",
    "strerror", "strlen", "strncmp", "vfprintf", "wcslen",
    # ---- 文件 I/O（Stage1.8.6）----
    "fopen", "fclose", "fread", "fseek", "ftell", "fflush", "rewind",
    "fgetc", "fgets", "fputs", "opendir", "readdir", "closedir",
    "_findfirst64", "_findnext64", "_findclose", "_fullpath", "strcpy", "strncpy", "puts", "putchar", "feof", "ferror",
    "clearerr", "remove",
    # ---- kernel32 ----
    # Stage1.11：文件句柄 API 在 fhcrt 用户态复用 stdio 缓冲实现
    "CloseHandle", "CreateFileA", "ReadFile", "WriteFile",
    "DeleteCriticalSection", "EnterCriticalSection", "GetLastError",
    "GetStartupInfoA", "InitializeCriticalSection", "IsDBCSLeadByteEx",
    "LeaveCriticalSection", "MultiByteToWideChar", "SetUnhandledExceptionFilter",
    "Sleep", "TlsGetValue", "VirtualProtect", "VirtualQuery",
    "WideCharToMultiByte",
    # Stage2.1：命名空间 / 截断 / 当前目录
    "CreateDirectoryA", "RemoveDirectoryA", "DeleteFileA", "MoveFileA",
    "SetCurrentDirectoryA", "SetFilePointer", "SetEndOfFile",
    # Stage2.2c：最小消息循环（user32 名，IAT 先解析 fhcrt）
    "GetMessageA", "PeekMessageA",
]


def main():
    if len(sys.argv) < 3:
        sys.stderr.write("usage: mkfhcrt.py <obj> <out.h> [NM]\n")
        return 2
    obj, out = sys.argv[1], sys.argv[2]
    nm = sys.argv[3] if len(sys.argv) > 3 else "x86_64-w64-mingw32-nm"

    text = subprocess.check_output([nm, "-g", "--defined-only", obj], text=True)
    table = {}
    for line in text.splitlines():
        parts = line.split()
        if len(parts) < 3:
            continue
        addr, _typ, name = parts[0], parts[1], parts[2]
        if re.fullmatch(r"[0-9a-fA-F]+", addr):
            table[name] = int(addr, 16)

    missing = [n for n in EXPORT_NAMES if n not in table]
    if missing:
        sys.stderr.write("ERROR: fhcrt 缺少符号: %s\n" % ", ".join(missing))
        return 1

    with open(out, "w") as f:
        f.write("/* 由 tools/mkfhcrt.py 自动生成，勿手改 */\n")
        f.write("static const struct fhcrt_sym fhcrt_syms[] = {\n")
        for n in EXPORT_NAMES:
            f.write('    { "%s", 0x%x },\n' % (n, table[n]))
        f.write("};\n")
        f.write("#define FHCRT_SYM_COUNT (sizeof(fhcrt_syms) / sizeof(fhcrt_syms[0]))\n")
    print("[ok] %s  %d symbols" % (out, len(EXPORT_NAMES)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
