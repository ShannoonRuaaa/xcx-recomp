"""Smoke test for build/xlate/xcx_xlate(.exe): no game files needed.

Sends one hand-assembled Maxwell fragment shader (writes the constant colour 1.0, 0.5, 0.25, 1.0 to render target 0)
through --serve, checks the reply, validates the SPIR-V with spirv-val, then sends a malformed line and checks the
service survives and still answers. The same job inline (code in the request, output in the reply: runtime/gfx_shader.c
translate_inline) must give the same bytes as the files, a failing inline job a plain "fail" line, and a file job after
them on the same process must still work.

  python tools/xlate_smoke.py
"""

import base64
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / "build" / "xlate" / ("xcx_xlate.exe" if os.name == "nt" else "xcx_xlate")
SPIRV_VAL = next((p for p in ((Path(r"C:\msys64\ucrt64\bin\spirv-val.exe") if os.name == "nt" else None),
                               (Path(os.environ["VULKAN_SDK"]) / "Bin" / "spirv-val.exe")
                               if os.name == "nt" and os.environ.get("VULKAN_SDK") else None,
                               Path(shutil.which("spirv-val")) if shutil.which("spirv-val") else None)
                  if p and p.is_file()), Path("/usr/bin/spirv-val"))

PT = 7 << 16  # predicate "always"


def mov32i(dest: int, value: float) -> int:
    imm = struct.unpack("<I", struct.pack("<f", value))[0]
    return 0x0100000000000000 | (imm << 20) | (0xF << 12) | PT | dest


EXIT = 0xE30000000000000F | PT
SCHED = 0x001F8000FC0007E0  # scheduling control word; the decoder skips it


def fragment_code() -> bytes:
    header = [0] * 20
    header[0] = 2 | (3 << 5) | (5 << 10)  # SPH type 2, version 3, stage fragment
    header[18] = 0xF  # OMAP: render target 0, components xyzw
    words = [SCHED, mov32i(0, 1.0), mov32i(1, 0.5), mov32i(2, 0.25),
             SCHED, mov32i(3, 1.0), EXIT, 0]
    return struct.pack("<20I", *header) + struct.pack(f"<{len(words)}Q", *words)


def main() -> int:
    if not EXE.is_file():
        print(f"missing {EXE}; run tools/build_xlate.py", file=sys.stderr)
        return 2
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        code = tmp / "ps.bin"
        code.write_bytes(fragment_code())
        out = tmp / "out"
        job = {"key": "const_ps", "stage": "ps", "code": str(code), "debug": False, "fout": {"0": "float"}}
        inline = {k: v for k, v in job.items() if k != "code"}
        inline["code_b64"] = base64.b64encode(fragment_code()).decode()
        lines = [
            json.dumps({"job": job, "out": str(out)}),
            "this is not json",
            json.dumps({"job": inline, "reply": "inline"}),
            json.dumps({"job": dict(inline, code_b64="not base64!"), "reply": "inline"}),
            json.dumps({"job": dict(job, key="again"), "out": str(out)}),
        ]
        r = subprocess.run([str(EXE), "--serve"], input=("\n".join(lines) + "\n").encode(), capture_output=True, timeout=60)
        replies, payloads, rest = [], {}, r.stdout
        while rest:   # reply lines; an inline "ok <key> <a> <b>" is followed by a + b bytes
            line, _, rest = rest.partition(b"\n")
            text = line.decode().rstrip("\r")
            replies.append(text)
            f = text.split()
            if f[0] == "ok" and len(f) == 4:
                a, b = int(f[2]), int(f[3])
                payloads[len(replies) - 1], rest = (rest[:a], rest[a:a + b]), rest[a + b:]
        print("replies:", replies)
        if (len(replies) != 5 or replies[0] != "ok const_ps" or not replies[1].startswith("fail ")
                or not replies[2].startswith("ok const_ps ") or not replies[3].startswith("fail const_ps ")
                or replies[4] != "ok again"):
            print("unexpected replies; stderr:", r.stderr.decode(errors="replace"), file=sys.stderr)
            return 1
        spv = out / "const_ps.spv"
        data = spv.read_bytes()
        if payloads.get(2) != (data, (out / "const_ps.res.json").read_bytes()):
            print("the inline reply differs from the files", file=sys.stderr)
            return 1
        if len(data) < 20 or struct.unpack("<I", data[:4])[0] != 0x07230203:
            print("reply is not SPIR-V", file=sys.stderr)
            return 1
        v = subprocess.run([str(SPIRV_VAL), "--target-env", "vulkan1.3", str(spv)], capture_output=True, text=True)
        print(f"spirv-val exit {v.returncode} ({len(data)} bytes) {v.stdout}{v.stderr}")
        return v.returncode


if __name__ == "__main__":
    sys.exit(main())
