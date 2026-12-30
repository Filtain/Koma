"""Regenerate/check the Windows wire contract against a built macOS Koma."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("app", type=Path)
parser.add_argument("--check", action="store_true")
opts = parser.parse_args()
target = Path(__file__).resolve().parents[1] / "apps/windows/agent/contract.json"
exe = opts.app / "Contents/MacOS/Koma"
contract = {"tools": {}, "sets": {}, "prompts": {}, "instructions": {}, "templates": {}, "schemas": {},
            "visionGuidance": {}}
with tempfile.TemporaryDirectory() as root:
    for editor in (False, True):
        flags = ["--editor"] if editor else []
        for subset in ("all", "essential", "catalog"):
            for images in (False, True) if subset == "all" else (True,):
                cmd = [exe, "--mcp", root, root, "--toolset", subset, *flags]
                if images:
                    cmd.append("--include-images")
                requests = [("initialize", {"protocolVersion": "2025-11-25"}),
                            ("tools/list", {}), ("prompts/list", {}),
                            ("tools/call", {"name":"koma_describe", "arguments":{}})]
                samples = {"darkroom_grade": {"input":"{input}", "style":"{style}"},
                           "reference_match":{"input":"{input}", "reference":"{reference}"},
                           "export_lut_and_hdr":{"mode":"lut"}}
                if editor:
                    samples.update(cull_and_pick={"apply_ratings":"{apply_ratings}"},
                                   batch_harmonize={"format":"{format}", "color_space":"{color_space}"})
                requests.extend(("prompts/get", dict(name=name, arguments=args)) for name,args in samples.items())
                requests.append(("prompts/get", dict(name="export_lut_and_hdr", arguments={"mode":"hdr"})))
                requests.append(("prompts/get", dict(name="reference_match", arguments={"reference":"{reference}"})))
                data = "".join(json.dumps(dict(jsonrpc="2.0", id=i, method=m, params=p))+"\n"
                               for i, (m, p) in enumerate(requests))
                init, listing, prompts, description, *examples = [json.loads(x)["result"] for x in
                    subprocess.check_output(cmd, input=data, text=True).splitlines()]
                key = "editor" if editor else "folder"
                contract["templates"][key] = dict(zip(samples, examples))
                contract["templates"][key]["export_hdr"] = examples[-2]
                contract["templates"][key]["reference_unspecified"] = examples[-1]
                contract["prompts"][key] = prompts["prompts"]
                mode = "vision" if images else "data"
                contract["instructions"][mode] = init["instructions"]
                contract["visionGuidance"][mode] = json.loads(description["content"][0]["text"])["visionGuidance"]
                tools = listing["tools"]
                contract["sets"][key+"_"+subset] = [t["name"] for t in tools]
                for tool in tools:
                    name = tool["name"]
                    if mode == "data":
                        contract["tools"][name] = tool
                    elif tool != contract["tools"][name]:
                        contract["tools"][name+"_vision"] = tool
# Keep large repeated object schemas in a single reviewable location.
for tool in contract["tools"].values():
    props = tool["inputSchema"]["properties"]
    for key in ("edit", "exportOptions", "mask", "changes"):
        if key not in props:
            continue
        schema = props[key]
        label = "patch" if key == "edit" and "mount" in schema["properties"] else key
        if key == "edit" and tool["name"] == "koma_editor_preview":
            label = "trial"
        if contract["schemas"].setdefault(label, schema) != schema:
            raise SystemExit(f"Schema diverged for {tool['name']}.{key}")
        props[key] = {"schemaRef":label}
out = json.dumps(contract, sort_keys=True, ensure_ascii=False, indent=2)+"\n"
if opts.check:
    if target.read_text(encoding="utf-8") != out:
        raise SystemExit("Windows Agent contract drifted from macOS")
else:
    target.write_text(out, encoding="utf-8")
