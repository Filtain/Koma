"""Interactive setup is only entered through a desktop menu command."""
import ctypes
import json
import os
from pathlib import Path
import subprocess
from ctypes import wintypes as w

import install_agent_integration as installer


def copy_config(text):
    user, kernel = ctypes.windll.user32, ctypes.windll.kernel32
    user.SetClipboardData.argtypes = [w.UINT, w.HANDLE]
    user.SetClipboardData.restype = w.HANDLE
    kernel.GlobalAlloc.argtypes = [w.UINT, ctypes.c_size_t]
    kernel.GlobalAlloc.restype = w.HANDLE
    kernel.GlobalLock.argtypes = [w.HANDLE]
    kernel.GlobalLock.restype = ctypes.c_void_p
    kernel.GlobalUnlock.argtypes = kernel.GlobalFree.argtypes = [w.HANDLE]
    data = (text+"\0").encode("utf-16-le")
    handle = kernel.GlobalAlloc(2, len(data))
    if not handle:
        raise ctypes.WinError()
    try:
        dest = kernel.GlobalLock(handle)
        if not dest:
            raise ctypes.WinError()
        ctypes.memmove(dest, data, len(data))
        kernel.GlobalUnlock(handle)
        # EmptyClipboard needs a real owner for SetClipboardData.
        user.CreateWindowExW.restype = w.HWND
        user.DestroyWindow.argtypes = user.OpenClipboard.argtypes = [w.HWND]
        owner = user.CreateWindowExW(0, "STATIC", "Koma", 0, 0, 0, 0, 0, None, None, None, None)
        if not owner:
            raise ctypes.WinError()
        try:
            if not user.OpenClipboard(owner):
                raise ctypes.WinError()
            try:
                if not user.EmptyClipboard() or not user.SetClipboardData(13, handle):
                    raise ctypes.WinError()
                handle = None
            finally:
                user.CloseClipboard()
        finally:
            user.DestroyWindow(owner)
    finally:
        if handle:
            kernel.GlobalFree(handle)


def wizard(root, copy, native, options, configuration):
    box = ctypes.windll.user32.MessageBoxW
    home = Path.home()
    source, output = [home/"Pictures"/("Koma-"+s) for s in ("Input", "Output")]
    clients = installer.detect_clients(home, fallback_all=False) if options.client == "auto" else [options.client]
    try:
        if not clients:
            box(None, "未检测到客户端。请选择具体客户端，或在文件菜单复制 MCP 配置。", "Koma Agent", 64)
            return 0
        if options.custom:
            folders = []
            for _ in range(2):
                path = native("chooseFolder")["directory"]
                if not path:
                    return 0
                folders.append(Path(path))
            source, output = folders
        action = ("复制连接配置" if copy else "备份并合并 MCP 配置，安装暗房技能") + " · " + ", ".join(clients)
        scope = "窗口和后台工具" if options.editor else "仅后台工具"
        vision = "图像预览与取色" if options.include_images else "仅返回数据"
        summary = f"{action}？\n输入：{source}\n输出：{output}\n{scope} · {options.toolset} · {vision}"
        if copy and options.client == "doubao":
            summary += "\n剪贴板将包含本机 HTTP 连接凭据，请在使用后清空。"
        if box(None, summary, "Koma Agent", 0x124) != 6:
            return 0
        if copy:
            for p in source, output:
                p.mkdir(exist_ok=True, parents=True)
            options.source, options.output = source, output
            options.port, options.token = 47219, None
            data = configuration(options)
            copy_config(data if isinstance(data, str) else json.dumps(data, ensure_ascii=False, indent=2))
            message = "配置已复制。请粘贴到客户端的 MCP 设置中。"
        else:
            cmd = [root/"runtime/python.exe", "-I", "-B", "-X", "utf8", root/"agent/install_agent_integration.py",
                   "--app", root, "--client", ",".join(clients), "--input", source, "--output", output,
                   "--toolset", options.toolset, "--editor" if options.editor else "--no-editor",
                   "--include-images" if options.include_images else "--no-images"]
            subprocess.run(cmd, creationflags=subprocess.CREATE_NO_WINDOW, check=True, capture_output=True)
            message = "安装完成，请重启相关客户端。"
            if "doubao" in clients:
                message += "\n豆包连接配置及本机启动脚本位于 "+str(home/".koma")
                if box(None, "现在启动豆包本机服务并将连接信息复制到剪贴板？其中包含密钥，请勿分享。关闭服务窗口即可停止。", "Koma Agent", 0x124) == 6:
                    script = home/".koma/Start-Koma-Doubao-MCP.cmd"
                    cmd_exe = Path(os.environ["SystemRoot"])/"System32/cmd.exe"
                    proc = subprocess.Popen([cmd_exe, "/d", "/c", script.name], cwd=script.parent,
                                            creationflags=subprocess.CREATE_NEW_CONSOLE)
                    try:
                        proc.wait(timeout=2)
                        message += "\n服务未能持续运行，请检查端口占用。"
                    except subprocess.TimeoutExpired:
                        cfg = json.loads((script.parent/"doubao-http-mcp.json").read_text(encoding="utf-8"))
                        copy_config(json.dumps(cfg["connectorForm"], ensure_ascii=False, indent=2))
                        message += "\n已复制豆包连接信息，粘贴后请清理剪贴板。"
        box(None, message, "Koma Agent", 64)
        return 0
    except Exception:
        box(None, "连接配置失败。请检查客户端配置与目录权限。", "Koma Agent", 16)
        return 1
