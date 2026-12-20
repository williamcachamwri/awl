#!/usr/bin/env python3
"""Reproducible Swift 6.4 baseline benchmark runner for Awl comparisons.

Measures:
- Clean compile wall time (median, p95, stdev) and peak RSS (/usr/bin/time -l)
- Output binary size
- Runtime execution time (median, p95, stdev)
- Static retain/release call site counts in compiled binaries (otool -tV)
- Constraint-solver scaling across expression term counts (N = 4..16)
- Multi-file clean vs incremental single-file rebuild latency
"""

from __future__ import annotations

import json
import os
import re
import statistics
import subprocess
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SWIFT_DIR = ROOT / "swift-baseline"
RESULTS_PATH = ROOT / "results" / "swift-6.4-baseline.json"

WARMUPS = 2
SAMPLES = 5


def run_timed(cmd: list[str], cwd: Path | None = None, timeout: float = 30.0) -> dict:
    t0 = time.perf_counter()
    proc = subprocess.run(
        ["/usr/bin/time", "-l", *cmd],
        cwd=cwd,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        timeout=timeout,
    )
    wall_ms = (time.perf_counter() - t0) * 1000.0
    rss_match = re.search(r"(\d+)\s+maximum resident set size", proc.stderr)
    peak_rss_bytes = int(rss_match.group(1)) if rss_match else None
    return {
        "returncode": proc.returncode,
        "wall_ms": wall_ms,
        "peak_rss_bytes": peak_rss_bytes,
        "stderr": proc.stderr[-800:],
    }


def summarize(values: list[float]) -> dict:
    s = sorted(values)
    p95_idx = min(len(s) - 1, int(round(0.95 * (len(s) - 1))))
    return {
        "samples": [round(v, 3) for v in values],
        "median_ms": round(statistics.median(s), 3),
        "mean_ms": round(statistics.mean(s), 3),
        "min_ms": round(s[0], 3),
        "max_ms": round(s[-1], 3),
        "p95_ms": round(s[p95_idx], 3),
        "stdev_ms": round(statistics.stdev(s), 3) if len(s) > 1 else 0.0,
    }


def count_arc_calls(binary: Path) -> dict[str, int]:
    proc = subprocess.run(
        ["otool", "-tV", str(binary)],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        check=True,
    )
    text = proc.stdout
    return {
        "swift_retain": len(re.findall(r"\b_?swift_retain\b", text)),
        "swift_release": len(re.findall(r"\b_?swift_release\b", text)),
        "swift_bridgeObjectRetain": len(re.findall(r"\b_?swift_bridgeObjectRetain\b", text)),
        "swift_bridgeObjectRelease": len(re.findall(r"\b_?swift_bridgeObjectRelease\b", text)),
        "objc_retain": len(re.findall(r"\b_?objc_retain\b", text)),
        "objc_release": len(re.findall(r"\b_?objc_release\b", text)),
        "objc_msgSend": len(re.findall(r"\b_?objc_msgSend\b", text)),
    }


def bench_single_file(src: Path, opt_flag: str, sdk: str, tmp: Path) -> dict:
    out_bin = tmp / f"{src.stem}_{opt_flag.lstrip('-')}"
    extra = ["-parse-as-library"] if src.name == "01_minimal.swift" else []
    cmd = ["swiftc", opt_flag, "-sdk", sdk, *extra, str(src), "-o", str(out_bin)]

    for _ in range(WARMUPS):
        if out_bin.exists():
            out_bin.unlink()
        r = run_timed(cmd)
        if r["returncode"] != 0:
            return {"error": r["stderr"], "returncode": r["returncode"]}

    compile_ms: list[float] = []
    compile_rss: list[int] = []
    for _ in range(SAMPLES):
        if out_bin.exists():
            out_bin.unlink()
        r = run_timed(cmd)
        if r["returncode"] != 0:
            return {"error": r["stderr"], "returncode": r["returncode"]}
        compile_ms.append(r["wall_ms"])
        if r["peak_rss_bytes"] is not None:
            compile_rss.append(r["peak_rss_bytes"])

    bin_size = out_bin.stat().st_size
    arc_counts = count_arc_calls(out_bin)

    run_ms: list[float] = []
    run_rss: list[int] = []
    for _ in range(WARMUPS):
        r = run_timed([str(out_bin)])
        if r["returncode"] != 0:
            return {"error": f"runtime exit {r['returncode']}: {r['stderr']}"}
    for _ in range(SAMPLES):
        r = run_timed([str(out_bin)])
        if r["returncode"] != 0:
            return {"error": f"runtime exit {r['returncode']}: {r['stderr']}"}
        run_ms.append(r["wall_ms"])
        if r["peak_rss_bytes"] is not None:
            run_rss.append(r["peak_rss_bytes"])

    return {
        "opt": opt_flag,
        "compile": summarize(compile_ms),
        "compile_peak_rss_mb": round(statistics.median(compile_rss) / (1024 * 1024), 2) if compile_rss else None,
        "binary_size_bytes": bin_size,
        "arc_call_sites": arc_counts,
        "runtime": summarize(run_ms),
        "runtime_peak_rss_mb": round(statistics.median(run_rss) / (1024 * 1024), 2) if run_rss else None,
    }


def bench_typecheck_scaling(sdk: str, tmp: Path) -> list[dict]:
    """Measure Swift 6.4 constraint-solver scaling on chained nil-coalescing + addition."""
    results = []
    for n in (4, 6, 8, 10, 12, 14, 16):
        src = tmp / f"tc_scale_{n}.swift"
        terms = " + ".join(f"(a ?? {i})" for i in range(1, n + 1))
        src.write_text(
            f"func f(a: Int?) -> Int {{\n    return {terms}\n}}\nlet _ = f(a: 1)\n",
            encoding="utf-8",
        )
        cmd = ["swiftc", "-typecheck", "-sdk", sdk, str(src)]
        try:
            r = run_timed(cmd, timeout=20.0)
            results.append({
                "terms": n,
                "returncode": r["returncode"],
                "wall_ms": round(r["wall_ms"], 3),
                "peak_rss_mb": round(r["peak_rss_bytes"] / (1024 * 1024), 2) if r["peak_rss_bytes"] else None,
                "timed_out": False,
                "diagnostic": r["stderr"].strip().splitlines()[-1] if r["returncode"] != 0 else "",
            })
        except subprocess.TimeoutExpired:
            results.append({
                "terms": n,
                "returncode": -1,
                "wall_ms": 20000.0,
                "peak_rss_mb": None,
                "timed_out": True,
                "diagnostic": "timeout > 20s",
            })
            break
    return results


def bench_overload_scaling(sdk: str, tmp: Path) -> list[dict]:
    """Reproduce Swift 6.4 exponential constraint-solver growth on custom overloaded '+'."""
    header = (
        "struct Vec { var x: Double; var y: Double }\n"
        "func + (a: Vec, b: Vec) -> Vec { Vec(x: a.x + b.x, y: a.y + b.y) }\n"
        "func + (a: Vec, b: Double) -> Vec { Vec(x: a.x + b, y: a.y + b) }\n"
        "func + (a: Double, b: Vec) -> Vec { Vec(x: a + b.x, y: a + b.y) }\n"
        "func + (a: Vec, b: Int) -> Vec { Vec(x: a.x + Double(b), y: a.y + Double(b)) }\n"
        "func + (a: Int, b: Vec) -> Vec { Vec(x: Double(a) + b.x, y: Double(a) + b.y) }\n"
    )
    results = []
    for n in (4, 6, 8, 10, 12, 14, 16):
        src = tmp / f"ov_scale_{n}.swift"
        terms = " + ".join("1" for _ in range(n))
        src.write_text(f"{header}let v: Vec = Vec(x: 1, y: 2) + {terms}\n", encoding="utf-8")
        cmd = ["swiftc", "-typecheck", "-sdk", sdk, str(src)]
        try:
            r = run_timed(cmd, timeout=20.0)
            results.append({
                "terms": n,
                "returncode": r["returncode"],
                "wall_ms": round(r["wall_ms"], 3),
                "peak_rss_mb": round(r["peak_rss_bytes"] / (1024 * 1024), 2) if r["peak_rss_bytes"] else None,
                "timed_out": False,
                "diagnostic": r["stderr"].strip().splitlines()[-1] if r["returncode"] != 0 else "",
            })
        except subprocess.TimeoutExpired:
            results.append({
                "terms": n,
                "returncode": -1,
                "wall_ms": 20000.0,
                "peak_rss_mb": None,
                "timed_out": True,
                "diagnostic": "timeout > 20s",
            })
            break
    return results


def bench_empty_startup(sdk: str, tmp: Path) -> dict:
    empty = tmp / "empty.swift"
    empty.write_text("", encoding="utf-8")
    cmd = ["swiftc", "-typecheck", "-sdk", sdk, str(empty)]
    for _ in range(WARMUPS):
        run_timed(cmd)
    ms = []
    rss = []
    for _ in range(SAMPLES):
        r = run_timed(cmd)
        ms.append(r["wall_ms"])
        if r["peak_rss_bytes"]:
            rss.append(r["peak_rss_bytes"])
    return {
        "wall": summarize(ms),
        "peak_rss_mb": round(statistics.median(rss) / (1024 * 1024), 2) if rss else None,
    }


def bench_multifile_incremental(sdk: str, tmp: Path) -> dict:
    """Measure 20-file Swift module clean vs incremental single-file rebuild."""
    proj = tmp / "multifile"
    proj.mkdir(parents=True, exist_ok=True)
    files: list[Path] = []

    shared = proj / "Shared.swift"
    shared.write_text(
        "public struct Item { public var id: Int; public var score: Double }\n"
        "public func combine(_ a: Item, _ b: Item) -> Double { return a.score + b.score }\n",
        encoding="utf-8",
    )
    files.append(shared)

    calls = []
    for i in range(18):
        f = proj / f"Leaf{i:02d}.swift"
        f.write_text(
            f"public func leaf{i:02d}(_ x: Int) -> Double {{\n"
            f"    let a = Item(id: x, score: Double(x) * 1.{i + 1})\n"
            f"    let b = Item(id: x + 1, score: Double(x + 1) * 0.{i + 1})\n"
            f"    return combine(a, b)\n"
            f"}}\n",
            encoding="utf-8",
        )
        files.append(f)
        calls.append(f"leaf{i:02d}(i)")

    main_f = proj / "main.swift"
    main_f.write_text(
        "var acc = 0.0\nfor i in 1...1000 {\n    acc += " + " + ".join(calls) + "\n}\n"
        "if acc <= 0.0 { fatalError() }\n",
        encoding="utf-8",
    )
    files.append(main_f)

    ofm = proj / "output-file-map.json"
    mapping = {"": {"swift-dependencies": str(proj / "master.swiftdeps")}}
    for f in files:
        stem = proj / f.stem
        mapping[str(f)] = {
            "object": f"{stem}.o",
            "dependencies": f"{stem}.d",
            "swift-dependencies": f"{stem}.swiftdeps",
        }
    ofm.write_text(json.dumps(mapping, indent=2), encoding="utf-8")

    out_bin = proj / "multifile_bin"
    base_cmd = [
        "swiftc",
        "-incremental",
        "-output-file-map",
        str(ofm),
        "-module-name",
        "MultiFileBench",
        "-sdk",
        sdk,
        "-Onone",
        "-j",
        "8",
        "-o",
        str(out_bin),
        *[str(f) for f in files],
    ]

    # Clean build (remove artifacts each time)
    clean_ms = []
    for _ in range(3):
        for p in proj.glob("*.o"):
            p.unlink()
        for p in proj.glob("*.swiftdeps"):
            p.unlink()
        for p in proj.glob("*.d"):
            p.unlink()
        if out_bin.exists():
            out_bin.unlink()
        r = run_timed(base_cmd)
        assert r["returncode"] == 0, r["stderr"]
        clean_ms.append(r["wall_ms"])

    # Incremental body-only edit to Leaf00.swift
    incr_body_ms = []
    leaf0 = proj / "Leaf00.swift"
    for k in range(5):
        time.sleep(0.02)
        leaf0.write_text(
            f"public func leaf00(_ x: Int) -> Double {{\n"
            f"    let a = Item(id: x, score: Double(x) * 1.{k + 2})\n"
            f"    let b = Item(id: x + 1, score: Double(x + 1) * 0.1)\n"
            f"    return combine(a, b)\n"
            f"}}\n",
            encoding="utf-8",
        )
        r = run_timed(base_cmd)
        assert r["returncode"] == 0, r["stderr"]
        incr_body_ms.append(r["wall_ms"])

    # Incremental public-struct edit to Shared.swift (invalidates dependents)
    incr_api_ms = []
    for k in range(3):
        time.sleep(0.02)
        shared.write_text(
            f"public struct Item {{ public var id: Int; public var score: Double; public var tag{k}: Int = 0 }}\n"
            "public func combine(_ a: Item, _ b: Item) -> Double { return a.score + b.score }\n",
            encoding="utf-8",
        )
        r = run_timed(base_cmd)
        assert r["returncode"] == 0, r["stderr"]
        incr_api_ms.append(r["wall_ms"])

    return {
        "files": len(files),
        "clean_Onone": summarize(clean_ms),
        "incremental_leaf_body_edit_Onone": summarize(incr_body_ms),
        "incremental_shared_struct_edit_Onone": summarize(incr_api_ms),
    }


def main() -> int:
    sdk = subprocess.check_output(["xcrun", "--sdk", "macosx", "--show-sdk-path"], text=True).strip()
    swift_ver = subprocess.check_output(["swiftc", "--version"], text=True).strip().splitlines()[0]
    os_ver = subprocess.check_output(["sw_vers", "-productVersion"], text=True).strip()
    cpu = subprocess.check_output(["sysctl", "-n", "machdep.cpu.brand_string"], text=True).strip()

    RESULTS_PATH.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="awl_swift_bench_") as tmpdir:
        tmp = Path(tmpdir)
        workloads = {}
        for src in sorted(SWIFT_DIR.glob("*.swift")):
            workloads[src.name] = {
                "Onone": bench_single_file(src, "-Onone", sdk, tmp),
                "O": bench_single_file(src, "-O", sdk, tmp),
            }
        tc_scaling = bench_typecheck_scaling(sdk, tmp)
        ov_scaling = bench_overload_scaling(sdk, tmp)
        empty_startup = bench_empty_startup(sdk, tmp)
        multifile = bench_multifile_incremental(sdk, tmp)

    payload = {
        "environment": {
            "cpu": cpu,
            "macos_version": os_ver,
            "swiftc_version": swift_ver,
            "sdk": sdk,
            "warmups": WARMUPS,
            "samples": SAMPLES,
        },
        "compiler_empty_typecheck_startup": empty_startup,
        "single_file_workloads": workloads,
        "typecheck_nil_coalescing_scaling": tc_scaling,
        "typecheck_overloaded_operator_scaling": ov_scaling,
        "multifile_incremental": multifile,
    }
    RESULTS_PATH.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {RESULTS_PATH}")
    print(json.dumps(payload["typecheck_overloaded_operator_scaling"], indent=2))
    print(json.dumps(payload["multifile_incremental"], indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
