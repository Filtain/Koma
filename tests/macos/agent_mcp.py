"""Run against a signed Koma bundle with the official MCP Python client."""
import asyncio
import base64
import json
import plistlib
from pathlib import Path
import subprocess
import sys
import tempfile

from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client


async def check(app, root):
    source, output = root / "原片", root / "Output folder"
    source.mkdir()
    output.mkdir()
    subprocess.run(["sips", "-s", "format", "png", app / "Resources/Koma.icns",
                    "--out", source / "样张.png"], check=True, stdout=subprocess.DEVNULL)
    generate = [app / "MacOS/Koma", "--mcp-config", source, output]
    default = json.loads(subprocess.check_output(generate))["mcpServers"]["koma"]
    assert len(default["args"]) == 3 and default["args"][0] == "--mcp"
    # Foundation may return /var while Python resolves the same folder as /private/var.
    assert Path(default["args"][1]).samefile(source) and Path(default["args"][2]).samefile(output)
    env = {"CHROMAFILM_LIBRARY_DIR": str(root / "no-library")}
    async with stdio_client(StdioServerParameters(**default, env=env)) as streams, ClientSession(*streams) as client:
        await client.initialize()
        response = await client.call_tool("koma_preview", {"input": "样张.png"})
        assert not response.isError and len(response.content) == 1 and response.content[0].type == "text"
        schema = next(t.inputSchema for t in (await client.list_tools()).tools if t.name == "koma_preview")
        assert "samples" not in schema["properties"]
        denied = await client.call_tool("koma_preview", {"input": "样张.png", "samples": [{"x": .5, "y": .5}]})
        assert denied.isError and len(denied.content) == 1
        assert json.loads(denied.content[0].text)["error"]["code"] == "invalid_arguments"
    config = json.loads(subprocess.check_output(generate + ["--include-images"]))["mcpServers"]["koma"]
    server = StdioServerParameters(**config, env=env)
    async with stdio_client(server) as streams, ClientSession(*streams) as client:
        info = await client.initialize()
        assert info.serverInfo.name == "koma"
        meta = plistlib.loads((app / "Info.plist").read_bytes())
        assert info.serverInfo.version == meta["CFBundleShortVersionString"]
        await client.send_ping()
        tools = await client.list_tools()
        assert {t.name for t in tools.tools} == {"koma_describe", "koma_list_photos", "koma_analyze", "koma_cull", "koma_auto_grade", "koma_cluster", "koma_export_lut", "koma_preview", "koma_export"}

        async def call(name, args, error=False):
            result = await client.call_tool(name, args)
            assert result.isError == error, result.content[0].text
            return json.loads(result.content[0].text), result.content[1:]

        description, _ = await call("koma_describe", {})
        assert len(description["profiles"]) == 35 and description["includeImages"]
        assert description["maxColorSamples"] == 8 and not description["previewEdit"]
        assert description["appVersion"] == info.serverInfo.version
        assert description["build"] == meta["CFBundleVersion"]
        files, _ = await call("koma_list_photos", {})
        assert files["photos"] == ["样张.png"]
        args = {"input": "样张.png", "edit": {"recipeId": "portra400_documentary",
                "scannerHead": "portraScan1", "grading": {"exposureEv": .25}}}
        invalid, images = await call("koma_preview", dict(args, input="../outside.png"), True)
        assert not images and invalid["error"]["code"] == "invalid_input"
        stats, images = await call("koma_preview", args)
        assert stats["ok"] and len(images) == 1 and images[0].mimeType == "image/jpeg"
        assert base64.b64decode(images[0].data, validate=True).startswith(b"\xff\xd8")
        assert not list(output.iterdir())
        point = {"x": .5, "y": .5}
        for bad in ([], [point] * 9, [{}], [{"x": False, "y": .2}], [dict(point, radius=0)],
                    [dict(point, radius=.101)], [dict(point, x=-.1)], [dict(point, y=1.1)], [dict(point, tag="x")]):
            invalid, images = await call("koma_preview", dict(args, samples=bad, output="invalid.jpg"), True)
            assert not images and invalid["error"]["code"] == "invalid_arguments"
        assert not list(output.iterdir())
        proof, images = await call("koma_preview", dict(args, samples=[point] * 8, output="proof.jpg"))
        assert len(proof["samples"]) == 8 and proof["samples"][0]["sourceXY"] == [.5, .5]
        assert all(s == proof["samples"][0] and s["pixels"] > 0 for s in proof["samples"])
        assert base64.b64decode(images[0].data, validate=True) == (output / proof["output"]).read_bytes()
        saved, images = await call("koma_export", dict(args, output="成片.tiff"))
        assert not images and (output / saved["output"]).stat().st_size > 1000
        assert saved["bitsPerChannel"] == 16 and saved["colorSpace"] == "sRGB"
        print("PASS MCP", info.protocolVersion, "permissions, sample validation, inline/local JPEG parity, TIFF")
    assert not (root / "no-library").exists()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        asyncio.run(check(Path(sys.argv[1]).resolve() / "Contents", Path(folder)))
