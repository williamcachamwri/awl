#!/usr/bin/env python3
"""20-file incremental build benchmark: Awl (awlc --incremental-cache) vs Swift 6.4.

Both compilers build an equivalent 20-file program (1 shared type file,
18 leaf files, 1 main file) at -O0 / -Onone in the same session on the same
machine. Three scenarios are measured:

  clean        - empty caches / no build artifacts
  leaf body    - function-body-only edit in one leaf file
  shared type  - add a field to the shared struct (invalidates dependents)
"""

from __future__ import annotations

import importlib.util
import json
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
REPO = ROOT.parent
AWLC = REPO / "build" / "release" / "compiler" / "driver" / "awlc"
RT = REPO / "build" / "release" / "runtime" / "libawl_runtime.a"
OUT_JSON = ROOT / "results" / "incremental-awl-vs-swift-6.4.json"


def timed(cmd: list[str]) -> float:
    t0 = time.perf_counter()
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    ms = (time.perf_counter() - t0) * 1000.0
    if p.returncode != 0:
        sys.stderr.write(p.stderr)
        raise SystemExit(f"command failed: {' '.join(cmd)}")
    return ms


def summarize(xs: list[float]) -> dict:
    return {
        "median_ms": round(statistics.median(xs), 3),
        "min_ms": round(min(xs), 3),
        "max_ms": round(max(xs), 3),
        "samples_ms": [round(x, 3) for x in xs],
    }


def write_shared(d: Path, extra_field: str = "") -> None:
    (d / "Shared.awl").write_text(
        "struct Item {\n"
        "  var id: Int64\n"
        "  var score: Float64\n"
        f"{extra_field}"
        "}\n"
        "func combine(a: Item, b: Item) -> Float64 {\n"
        "  return a.score + b.score\n"
        "}\n",
        encoding="utf-8",
    )


def write_leaf(d: Path, i: int, k: int) -> None:
    (d / f"Leaf{i:02d}.awl").write_text(
        f"func leaf{i:02d}(x: Int64) -> Float64 {{\n"
        f"  let a = Item(id: x, score: Float64(x) * 1.{k})\n"
        f"  let b = Item(id: x + 1, score: Float64(x + 1) * 0.{i + 1})\n"
        f"  return combine(a: a, b: b)\n"
        f"}}\n",
        encoding="utf-8",
    )


def awl_project(d: Path) -> list[Path]:
    write_shared(d)
    for i in range(18):
        write_leaf(d, i, i + 1)
    calls = " + ".join(f"leaf{i:02d}(x: i)" for i in range(18))
    (d / "main.awl").write_text(
        "func main() -> Int32 {\n"
        "  var acc: Float64 = 0.0\n"
        "  for i in 1...1000 {\n"
        f"    acc = acc + {calls}\n"
        "  }\n"
        "  assert acc > 0.0\n"
        "  return 0\n"
        "}\n",
        encoding="utf-8",
    )
    return [d / "Shared.awl"] + [d / f"Leaf{i:02d}.awl" for i in range(18)] + [d / "main.awl"]


def bench_awl(tmp: Path) -> dict:
    proj = tmp / "awl_proj"
    proj.mkdir()
    files = awl_project(proj)
    cache = proj / "cache"
    out = proj / "app"
    cmd = [str(AWLC), "-O0", "-j", "8", "--runtime-lib", str(RT),
           "--incremental-cache", str(cache), *map(str, files), "-o", str(out)]

    clean = []
    for _ in range(3):
        shutil.rmtree(cache, ignore_errors=True)
        out.unlink(missing_ok=True)
        clean.append(timed(cmd))
    subprocess.run([str(out)], check=True)

    leaf = []
    for k in range(5):
        write_leaf(proj, 0, k + 2)
        leaf.append(timed(cmd))
    subprocess.run([str(out)], check=True)

    shared = []
    for k in range(3):
        write_shared(proj, f"  var tag{k}: Int64 = 0\n")
        shared.append(timed(cmd))
    subprocess.run([str(out)], check=True)

    return {
        "files": len(files),
        "clean_O0": summarize(clean),
        "incremental_leaf_body_edit_O0": summarize(leaf),
        "incremental_shared_struct_edit_O0": summarize(shared),
    }


def bench_swift(tmp: Path) -> dict:
    spec = importlib.util.spec_from_file_location("swift_baseline", ROOT / "run-swift-baseline.py")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = mod
    spec.loader.exec_module(mod)
    sdk = subprocess.check_output(["xcrun", "--sdk", "macosx", "--show-sdk-path"], text=True).strip()
    return mod.bench_multifile_incremental(sdk, tmp)


def main() -> int:
    assert AWLC.exists(), f"missing {AWLC}"
    with tempfile.TemporaryDirectory(prefix="awl_incr_") as td:
        tmp = Path(td)
        awl = bench_awl(tmp)
        swift = bench_swift(tmp)
    report = {
        "awlc": subprocess.check_output([str(AWLC), "--version"], text=True).strip(),
        "swiftc": subprocess.check_output(["swiftc", "--version"], text=True).splitlines()[0],
        "awl": awl,
        "swift": swift,
    }
    OUT_JSON.parent.mkdir(parents=True, exist_ok=True)
    OUT_JSON.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {OUT_JSON}")
    for a_key, s_key in [("clean_O0", "clean_Onone"),
                         ("incremental_leaf_body_edit_O0", "incremental_leaf_body_edit_Onone"),
                         ("incremental_shared_struct_edit_O0", "incremental_shared_struct_edit_Onone")]:
        a = awl[a_key]["median_ms"]
        s = swift[s_key]["median_ms"]
        print(f"{a_key:36s} Awl {a:8.1f} ms  Swift {s:8.1f} ms  ({(a - s) / s * 100:+.1f}%)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
