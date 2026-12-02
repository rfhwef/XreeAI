#!/usr/bin/env python3
"""Reproducible benchmark for XreeAI and any OpenAI-compatible local router.

Measures what a desktop router costs before it touches a provider:
cold start to a live UI, idle private memory, the size of the shipped binary,
and local HTTP round-trip times. No API keys are needed and nothing leaves
the machine.

Usage:
    python bench/bench.py                        # bench ./build/XreeAI.exe
    python bench/bench.py --exe path/to.exe
    python bench/bench.py --runs 7 --json bench/results.json

Every number written to results.json is measured on the machine that ran it;
the GitHub Pages page reads that file.
"""
from __future__ import annotations

import argparse
import json
import os
import platform
import socket
import statistics
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NODE_BASELINE = r"""
const http = require('http');
const body = JSON.stringify({ok: true, app: 'node-baseline'});
http.createServer((req, res) => {
  res.writeHead(200, {'Content-Type': 'application/json', 'Content-Length': body.length});
  res.end(body);
}).listen(PORT, '127.0.0.1');
"""


def free_port() -> int:
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


def http_get(port: int, path: str = "/", timeout: float = 0.25) -> tuple[int, bytes, float]:
    start = time.perf_counter()
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{port}{path}", timeout=timeout) as r:
            body = r.read()
            return r.status, body, (time.perf_counter() - start) * 1000
    except urllib.error.HTTPError as e:
        return e.code, e.read(), (time.perf_counter() - start) * 1000
    except Exception:
        return 0, b"", (time.perf_counter() - start) * 1000


def wait_ready(proc: subprocess.Popen, port: int, deadline_s: float = 30.0) -> float:
    start = time.perf_counter()
    while time.perf_counter() - start < deadline_s:
        if proc.poll() is not None:
            raise RuntimeError("process exited before the UI came up")
        code, _, _ = http_get(port, "/api/state" if port else "/", timeout=0.2)
        if code == 200:
            return (time.perf_counter() - start) * 1000
        time.sleep(0.01)
    raise RuntimeError("timed out waiting for the UI")


def working_set_mb(pid: int) -> float | None:
    try:
        out = subprocess.check_output(
            ["tasklist", "/FI", f"PID eq {pid}", "/FO", "CSV", "/NH"],
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            text=True,
        )
    except Exception:
        return None
    for line in out.splitlines():
        cols = [c.strip('"') for c in line.split('","')]
        if len(cols) >= 5:
            raw = cols[-1].replace(",", "").replace(" K", "")
            try:
                return int(raw) / 1024.0
            except ValueError:
                return None
    return None


def pct(values: list[float], p: float) -> float:
    if not values:
        return 0.0
    values = sorted(values)
    k = max(0, min(len(values) - 1, int(round((p / 100.0) * (len(values) - 1)))))
    return values[k]


def kill(proc: subprocess.Popen) -> None:
    try:
        proc.terminate()
        proc.wait(timeout=5)
    except Exception:
        try:
            proc.kill()
        except Exception:
            pass


def bench_xreeai(exe: Path, runs: int) -> dict:
    if not exe.exists():
        raise SystemExit(f"executable not found: {exe}")
    starts, rams = [], []
    state = None
    for _ in range(runs):
        port = free_port()
        data = Path(tempfile.mkdtemp(prefix="xree-bench-"))
        env = dict(
            os.environ,
            XREE_NO_BROWSER="1",
            # A dead local feed URL keeps the benchmark offline and deterministic.
            XREE_CATALOG_URL="http://127.0.0.1:9/catalog.json",
        )
        env.pop("XREE_DATA", None)
        proc = subprocess.Popen(
            [str(exe), "--no-browser", "--data", str(data), "--port", str(port)],
            env=env,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        try:
            starts.append(wait_ready(proc, port))
            time.sleep(1.0)
            mb = working_set_mb(proc.pid)
            if mb:
                rams.append(mb)
            if state is None:
                code, body, _ = http_get(port, "/api/state", timeout=2)
                state = json.loads(body) if code == 200 else {}
                ui_code, ui_body, _ = http_get(port, "/", timeout=2)
                state["_ui_bytes"] = len(ui_body)
        finally:
            kill(proc)

    # Round-trip cost of the local HTTP layer: 200 serial GETs on a fresh server.
    port = free_port()
    data = Path(tempfile.mkdtemp(prefix="xree-bench-"))
    env = dict(os.environ, XREE_NO_BROWSER="1", XREE_CATALOG_URL="http://127.0.0.1:9/catalog.json")
    env.pop("XREE_DATA", None)
    proc = subprocess.Popen(
        [str(exe), "--no-browser", "--data", str(data), "--port", str(port)],
        env=env,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )
    rtt = []
    try:
        wait_ready(proc, port)
        for _ in range(200):
            _, _, ms = http_get(port, "/api/state", timeout=2)
            rtt.append(ms)
    finally:
        kill(proc)

    return {
        "binary_bytes": exe.stat().st_size,
        "cold_start_ms": {"median": round(statistics.median(starts), 1), "runs": [round(x, 1) for x in starts]},
        "idle_working_set_mb": round(statistics.median(rams), 1) if rams else None,
        "ui_html_bytes": state.get("_ui_bytes") if state else None,
        "local_http_ms": {
            "p50": round(pct(rtt, 50), 2),
            "p95": round(pct(rtt, 95), 2),
            "p99": round(pct(rtt, 99), 2),
        },
        "version": state.get("version") if state else None,
    }


def bench_node(runs: int) -> dict | None:
    try:
        subprocess.check_output(["node", "--version"], text=True)
    except Exception:
        return None
    source = NODE_BASELINE
    starts, rams = [], []
    for _ in range(runs):
        port = free_port()
        proc = subprocess.Popen(
            ["node", "-e", source.replace("PORT", str(port))],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        try:
            starts.append(wait_ready(proc, port, deadline_s=20))
            time.sleep(1.0)
            mb = working_set_mb(proc.pid)
            if mb:
                rams.append(mb)
        finally:
            kill(proc)
    return {
        "cold_start_ms": {"median": round(statistics.median(starts), 1), "runs": [round(x, 1) for x in starts]},
        "idle_working_set_mb": round(statistics.median(rams), 1) if rams else None,
        "note": "Minimal Node 3-line JSON server; the floor an interpreter-based router pays before any routing code.",
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", default=str(ROOT / "build" / "XreeAI.exe"))
    ap.add_argument("--runs", type=int, default=5)
    ap.add_argument("--json", default=str(ROOT / "bench" / "results.json"))
    ap.add_argument("--no-node", action="store_true", help="skip the Node baseline")
    args = ap.parse_args()

    exe = Path(args.exe)
    print(f"benchmarking {exe} ({args.runs} runs)…")
    result = {
        "generated": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "machine": {
            "platform": platform.platform(),
            "processor": platform.processor(),
            "python": platform.python_version(),
        },
        "xreeai": bench_xreeai(exe, args.runs),
    }
    if not args.no_node:
        node = bench_node(args.runs)
        if node:
            result["node_baseline"] = node

    out = Path(args.json)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(result, indent=2) + "\n")

    x = result["xreeai"]
    print(f"  binary            {x['binary_bytes'] / 1048576:.2f} MB")
    print(f"  cold start        {x['cold_start_ms']['median']} ms (median of {args.runs})")
    print(f"  idle memory       {x['idle_working_set_mb']} MB")
    print(f"  local HTTP        p50 {x['local_http_ms']['p50']} ms  p95 {x['local_http_ms']['p95']} ms")
    if "node_baseline" in result:
        n = result["node_baseline"]
        print(f"  node baseline     {n['cold_start_ms']['median']} ms cold, {n['idle_working_set_mb']} MB idle")
    print(f"wrote {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
