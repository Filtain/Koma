"""Windows host for the Koma Agent v1 wire protocol. Runs in isolated CPython."""
import argparse
import ctypes
import hmac
import json
import math
import re
import secrets
import sys
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
from darkroom import Darkroom, Failure

LIMIT = 1024 * 1024
VERSIONS = ["2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"]


def encode(obj):
    return json.dumps(obj, ensure_ascii=False, allow_nan=False, separators=(",", ":"))


def native_api():
    handle = ctypes.windll.kernel32.GetModuleHandleW
    handle.restype = ctypes.c_void_p
    call = ctypes.CDLL(None, handle=handle(None)).KomaAgentCall
    call.argtypes = [ctypes.c_char_p]
    call.restype = ctypes.c_char_p

    def invoke(op, **data):
        result = json.loads(call(encode(dict(op=op, **data)).encode()))
        if "error" in result:
            raise Failure(result["error"]["code"], result["error"]["message"])
        return result
    return invoke


def validate(x, s, path="arguments"):
    t = s["type"]
    valid = False
    if t == "object" and isinstance(x, dict):
        valid = set(s["required"]) <= x.keys() <= s["properties"].keys()
        if valid:
            for k, val in x.items():
                validate(val, s["properties"][k], path + "." + k)
    elif t == "array" and isinstance(x, list):
        valid = s["minItems"] <= len(x) <= s["maxItems"]
        for i, val in enumerate(x):
            validate(val, s["items"], f"{path}[{i}]")
    elif t == "boolean":
        valid = isinstance(x, bool)
    elif t == "string" and isinstance(x, str):
        valid = len(x.encode("utf-16-le")) // 2 <= s.get("maxLength", LIMIT)
    elif t in ("integer", "number") and type(x) in (float, int):
        valid = (math.isfinite(x) and (t == "number" or x == int(x)) and
                 s.get("minimum", -math.inf) <= x <= s.get("maximum", math.inf))
    if not valid or ("enum" in s and x not in s["enum"]):
        raise Failure("invalid_arguments", f"Invalid {path} (expected {t}). See tools/list.")


def clean(x):
    if isinstance(x, dict):
        return {k: clean(v) for k, v in x.items() if v is not None}
    return [clean(v) for v in x] if isinstance(x, list) else x


def platform_text(text):
    return (text.replace("Apple Vision", "local HOG and OkLab").replace("Metal", "OpenCL")
            .replace("Core ML", "ONNX").replace("Vision subject", "ONNX subject"))


class Server:
    def __init__(self, options, native, root=None):
        self.opts = options
        contract = json.loads((HERE / "contract.json").read_text(encoding="utf-8"))
        mode = "editor" if options.editor else "folder"
        images = options.include_images
        self.tools = {}
        for name in contract["sets"][mode + "_" + options.toolset]:
            tools = contract["tools"]
            item = tools.get(name + "_vision", tools[name]) if images else tools[name]
            props = item["inputSchema"]["properties"]
            for k, field in props.items():
                if "schemaRef" in field:
                    props[k] = contract["schemas"][field["schemaRef"]]
            item["description"] = platform_text(item["description"])
            self.tools[name] = item
        self.templates = contract["templates"][mode]
        self.prompts = contract["prompts"][mode]
        for p in self.prompts:
            p["description"] = platform_text(p["description"])
        track = "vision" if images else "data"
        self.instructions = platform_text(contract["instructions"][track])
        self.room = Darkroom(root or ROOT, options, native, contract["visionGuidance"][track])
        self.ready = False

    def invoke(self, call, rpc):
        try:
            name = call.get("name")
            args = call.get("arguments", {})
            if rpc:
                args = {} if args is None else clean(args)
            if (not isinstance(name, str) or name not in self.tools or not isinstance(args, dict)
                    or call.keys() - ({"name", "arguments", "_meta"} if rpc else {"name", "arguments"})):
                raise Failure("invalid_call", "Expected a known tool name and an arguments object.")
            validate(args, self.tools[name]["inputSchema"])
            result = self.room.run(name, args)
            if name == "koma_describe" and not rpc:
                result["tools"] = list(self.tools.values())
            return result
        except Failure as err:
            return dict(ok=False, error=dict(code=err.code, message=str(err)))
        except Exception as err:
            return dict(ok=False, error=dict(code="operation_failed", message=str(err)))

    def prompt(self, params):
        name = params.get("name")
        p = next((p for p in self.prompts if p["name"] == name), None)
        supplied = params.get("arguments")
        a = {k:v for k,v in supplied.items() if isinstance(v,str)} if isinstance(supplied,dict) else {}
        if not p or any(x["required"] and not a.get(x["name"]) for x in p["arguments"]):
            return None
        if not a.get("input"):
            a.pop("input", None)
            if name == "reference_match":
                name = "reference_unspecified"
        if name == "export_lut_and_hdr" and a.get("mode") != "lut":
            name = "export_hdr"
        template = self.templates[name]
        defaults = dict(input="the target photo", style="natural film look", apply_ratings="false",
                        format="heic", color_space="displayP3", reference="")
        text = platform_text(template["messages"][0]["content"]["text"])
        text = re.sub(r"\{(\w+)\}", lambda m: str(a.get(m[1],defaults.get(m[1],m[0]))), text)
        return dict(description=platform_text(template["description"]), messages=[dict(role="user",content=dict(type="text",text=text))])

    def route(self, line, http=False):
        rpc = self.opts.mode != "--agent"
        key = None

        def error(code, message):
            return dict(jsonrpc="2.0", id=key, error=dict(code=code, message=message))

        try:
            if len(line) > LIMIT:
                raise ValueError()
            req = json.loads(line.decode("utf-8"), parse_constant=lambda _: float("nan"))
            encode(req).encode()
        except (ValueError, RecursionError, OverflowError):
            return error(-32700, "Invalid JSON") if rpc else dict(ok=False, error=dict(code="invalid_json", message="Invalid JSON"))
        if not isinstance(req, dict):
            return error(-32600, "Expected object") if rpc else self.invoke({}, False)
        if not rpc:
            return self.invoke(req, False)
        method = req.get("method")
        if (req.get("jsonrpc") != "2.0" or not isinstance(method, str)
                or ("id" in req and type(req["id"]) not in (str, int, float))):
            return error(-32600, "Invalid request")
        if "id" not in req:
            return None
        key = req["id"]
        params = req.get("params")
        if params is None:
            params = {}
        if not isinstance(params, dict):
            return error(-32602, "Invalid params")
        if method == "ping":
            result = {}
        elif method == "initialize" and (http or not self.ready):
            version = params.get("protocolVersion")
            if not isinstance(version, str):
                return error(-32602, "Missing protocolVersion")
            self.ready = True
            result = dict(protocolVersion=version if version in VERSIONS else VERSIONS[0],
                          capabilities=dict(tools={}, prompts={}), instructions=self.instructions,
                          serverInfo=dict(name="koma", version=self.room.version))
        elif not self.ready and not http:
            return error(-32002, "Initialize Koma first")
        elif method == "tools/list":
            result = dict(tools=list(self.tools.values()))
        elif method == "prompts/list":
            result = dict(prompts=self.prompts)
        elif method == "prompts/get":
            result = self.prompt(params)
            if not result:
                return error(-32602, "Unknown prompt or missing argument")
        elif method == "resources/list":
            result = dict(resources=[])
        elif method == "resources/templates/list":
            result = dict(resourceTemplates=[])
        elif method == "tools/call":
            reply = self.invoke(params, True)
            image = reply.pop("jpegBase64", None)
            content = [dict(type="text", text=encode(reply))]
            if image:
                content.append(dict(type="image", mimeType="image/jpeg", data=image))
            result = dict(content=content, isError=not reply.get("ok"))
        else:
            return error(-32601, "Method not found")
        return dict(jsonrpc="2.0", id=key, result=result)


def serve_http(server, token):
    sessions = set()
    info = dict(ok=True, transport="streamable-http", toolset=server.opts.toolset, tools=len(server.tools),
                editor=server.opts.editor, includeImages=server.opts.include_images)

    class Handler(BaseHTTPRequestHandler):
        timeout = 15

        def log_message(self, *args):
            pass

        def reply(self, status, data=None, sid=None):
            body = encode(data).encode() if data is not None else b""
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            if status == 401:
                self.send_header("WWW-Authenticate", 'Bearer realm="koma-mcp"')
            if status == 405:
                self.send_header("Allow", "POST, DELETE, OPTIONS")
            if getattr(self,"origin",None):
                self.send_header("Access-Control-Allow-Origin", self.origin)
                self.send_header("Access-Control-Allow-Methods", "POST, DELETE, GET, OPTIONS")
                self.send_header("Access-Control-Allow-Headers", "Content-Type, Authorization, Mcp-Session-Id, MCP-Protocol-Version")
                self.send_header("Access-Control-Expose-Headers", "Mcp-Session-Id")
            if sid:
                self.send_header("Mcp-Session-Id", sid)
            self.end_headers()
            self.wfile.write(body)
            if self.command == "POST" and self.unread:
                # Winsock can reset a connection closed with unread POST data,
                # discarding the response. Send the rejection first, then discard
                # only the framed body under a short, absolute time limit.
                deadline = time.monotonic() + 0.25
                try:
                    while self.unread and (timeout := deadline - time.monotonic()) > 0:
                        self.connection.settimeout(timeout)
                        chunk = self.rfile.read1(min(self.unread, 65536))
                        if not chunk:
                            break
                        self.unread -= len(chunk)
                except OSError:
                    pass  # The client may already have closed on receiving the error.

        def do_POST(self):
            lengths = self.headers.get_all("Content-Length", [])
            length = (int(lengths[0]) if len(lengths) == 1 and re.fullmatch("[0-9]{1,8}", lengths[0])
                      and "Transfer-Encoding" not in self.headers else None)
            self.unread = min(length or 0, 2 * LIMIT)
            local = r"(?:localhost|127\.0\.0\.1|\[::1\])(?::[0-9]{1,5})?"
            origin = self.headers.get("Origin","")
            if (len(self.headers.get_all("Host", [])) != 1 or len(self.headers.get_all("Origin", [])) > 1
                    or not re.fullmatch(local, self.headers["Host"].lower()) or
                    (origin and not re.fullmatch(r"null|(?:app|doubao|workbuddy)://[a-z0-9._:-]*|https?://"+local, origin.lower()))):
                return self.reply(403)
            self.origin = origin
            if self.command == "OPTIONS":
                return self.reply(204)
            if self.path == "/health" and self.command == "GET":
                return self.reply(200, dict(info, server="koma", version=server.room.version))
            if self.path not in ("/mcp","/"):
                return self.reply(404)
            scheme, _, value = self.headers.get("Authorization","").partition(" ")
            if scheme.lower() != "bearer" or not hmac.compare_digest(value.strip().encode(), token.encode()):
                return self.reply(401)
            if self.command == "GET":
                return self.reply(405)
            sid = self.headers.get("Mcp-Session-Id")
            if sid is not None and sid not in sessions:
                return self.reply(404)
            if self.command == "DELETE":
                sessions.discard(sid)
                return self.reply(204)
            if self.headers.get_content_type() != "application/json":
                return self.reply(415)
            if length is None or length > LIMIT:
                return self.reply(413)
            data = self.rfile.read(length)
            self.unread = 0
            if len(data) != length:
                return self.reply(400)
            result = server.route(data, True)
            if result is None:
                return self.reply(202)
            if "serverInfo" in result.get("result", {}):
                if len(sessions) >= 256:
                    return self.reply(503)
                sid = secrets.token_hex(24)
                sessions.add(sid)
            self.reply(200, result, sid)

        do_GET = do_DELETE = do_OPTIONS = do_POST

    with HTTPServer(("127.0.0.1", server.opts.port), Handler) as http:
        url = f"http://127.0.0.1:{http.server_port}"
        ready = dict(info, port=http.server_port, url=url+"/mcp", healthUrl=url+"/health")
        if not server.opts.token and not server.opts.token_file:
            ready["token"] = token
        print(encode(ready), flush=True)
        http.serve_forever()


def config(opts):
    exe = str(ROOT / "Koma.exe")
    args = ["--mcp", str(opts.source), str(opts.output)]
    if opts.include_images:
        args.append("--include-images")
    if opts.editor:
        args.append("--editor")
    http = ["--mcp-http", *args[1:], "--toolset", "essential" if opts.toolset == "all" else opts.toolset,
            "--port", str(opts.port)]
    if opts.toolset != "all":
        args.extend(["--toolset", opts.toolset])
    normal = dict(mcpServers=dict(koma=dict(command=exe, args=args)))
    wb = dict(mcpServers=dict(koma=dict(command=exe, args=args, type="stdio")))
    toml = f"[mcp_servers.koma]\ncommand = {encode(exe)}\nargs = {encode(args)}"
    yaml = ("# ~/.dsh/profiles/desktop/cordis.patch.yml\n- name: '@deepseek-ai/dsh-mcp-client'\n"
            f"  config:\n    serverName: koma\n    transport: stdio\n    command: {encode(exe)}\n    args: {encode(args)}\n")
    if not opts.include_images:
        yaml += "# Data-Only Fallback\n"
    token = opts.token or secrets.token_hex(24)
    db = dict(transport="streamable-http", connector=dict(url=f"http://127.0.0.1:{opts.port}/mcp",
              headers=dict(Authorization="Bearer "+token)), localServerCommand=dict(command=exe, args=http+["--token", token]))
    all_clients = dict(claude_and_cursor=normal, workbuddy=wb, codex_toml=toml, deepseek_harness_yaml=yaml, doubao_http=db)
    opencode = dict(mcp=dict(koma=dict(type="local", command=[exe, *args])))
    return dict(all=all_clients, workbuddy=wb, codex=toml, dsh=yaml, deepseek=yaml,
                doubao=db, opencode=opencode).get(opts.client, normal)


def main(argv):
    if argv[0] in ("--agent-copy", "--agent-install"):
        from setup_ui import wizard
        from install_agent_integration import ALL_CLIENTS
        copy = argv[0] == "--agent-copy"
        native = native_api()
        if len(argv) == 1:
            chosen = native("setup", copy=copy)
            if not chosen:
                return 0
            selected = argparse.Namespace(**chosen)
        else:
            parser = argparse.ArgumentParser(allow_abbrev=False)
            parser.add_argument("--client", required=True, choices=[*ALL_CLIENTS, "generic" if copy else "auto"])
            parser.add_argument("--toolset", required=True, choices=["all", "essential", "catalog"])
            parser.add_argument("--editor", action="store_true")
            parser.add_argument("--custom", action="store_true")
            parser.add_argument("--include-images", action="store_true")
            selected = parser.parse_args(argv[1:])
        return wizard(ROOT, copy, native, selected, config)
    if argv[0] == "--agent-doubao":
        config_file = Path.home()/".koma/doubao-http-mcp.json"
        argv = json.loads(config_file.read_text(encoding="utf-8"))["args"]
        if argv[0] != "--mcp-http":
            return 2
    parser = argparse.ArgumentParser(allow_abbrev=False)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--include-images", action="store_true")
    parser.add_argument("--editor", action="store_true")
    parser.add_argument("--toolset", choices=["all", "essential", "core", "catalog"], default="all")
    parser.add_argument("--port", type=int, default=47219)
    parser.add_argument("--token")
    parser.add_argument("--token-file", type=Path)
    parser.add_argument("--client", default="generic", choices="generic claude cursor codex workbuddy deepseek dsh doubao gemini opencode all".split())
    opts = parser.parse_args(argv[1:])
    opts.mode = argv[0]
    if opts.toolset == "core":
        opts.toolset = "essential"
    if not opts.source.is_dir() or not opts.output.is_dir() or not 0 <= opts.port <= 65535:
        parser.error("Expected existing directories and a valid port")
    opts.source, opts.output = opts.source.resolve(), opts.output.resolve()
    if opts.mode == "--mcp-config":
        data = config(opts)
        print(data if isinstance(data, str) else encode(data))
        return 0
    server = Server(opts, native_api())
    if opts.mode == "--mcp-http":
        token = json.loads(opts.token_file.read_text(encoding="utf-8"))["token"] if opts.token_file else opts.token
        serve_http(server, token or secrets.token_hex(24))
    status = 0
    stream = sys.stdin.buffer
    while line := stream.readline(LIMIT+2):
        if not line.endswith(b"\n") and len(line) > LIMIT:
            while chunk := stream.readline(LIMIT):
                if chunk.endswith(b"\n"):
                    break
        response = server.route(line.removesuffix(b"\n"))
        if response is not None:
            if response.get("ok") is False:
                status = 1
            print(encode(response), flush=True)
    return status


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
