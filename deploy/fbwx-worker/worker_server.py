#!/usr/bin/env python3
"""
FBW-X OS Studio GPU Cluster Worker Agent (v0.25)
Zero-dependency Python 3.10+ HTTP + UDP Beacon service exposing:
  - UDP  :18901            -> LAN auto-discovery beacon ("FBWX-DISCOVER-V1")
  - GET  /health           -> node status & available local engines
  - GET  /api/v1/metrics   -> live GPU model, total/free VRAM (via nvidia-smi), active queue depth
  - POST /api/v1/chat/completions  -> proxy to local Ollama/LM Studio
  - POST /api/v1/images/generations -> proxy to local ComfyUI/Image server
  - POST /api/v1/videos/generations -> proxy to local Tela H3 server
"""

from __future__ import annotations

import argparse
import json
import os
import socket
import subprocess
import threading
import time
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ACTIVE_JOBS = 0
ACTIVE_LOCK = threading.Lock()


def query_gpu_metrics() -> dict:
    try:
        out = subprocess.check_output(
            [
                "nvidia-smi",
                "--query-gpu=name,memory.total,memory.free,utilization.gpu",
                "--format=csv,noheader,nounits",
            ],
            stderr=subprocess.DEVNULL,
            timeout=3,
            text=True,
        ).strip()
        gpus = []
        for line in out.splitlines():
            parts = [p.strip() for p in line.split(",")]
            if len(parts) >= 4:
                gpus.append(
                    {
                        "name": parts[0],
                        "vram_total_mb": int(float(parts[1])),
                        "vram_free_mb": int(float(parts[2])),
                        "utilization_pct": int(float(parts[3])),
                    }
                )
        return {"available": bool(gpus), "gpus": gpus}
    except Exception:
        return {"available": False, "gpus": []}


def probe_http(url: str, timeout: float = 1.5) -> bool:
    try:
        req = urllib.request.Request(url, method="GET")
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return 200 <= resp.status < 500
    except Exception:
        return False


def make_handler(config: dict):
    token = config["token"]

    class WorkerHandler(BaseHTTPRequestHandler):
        def log_message(self, fmt: str, *args) -> None:
            print(f"[FBW-X Worker] {self.address_string()} - {fmt % args}", flush=True)

        def _send_json(self, status: int, payload: dict) -> None:
            raw = json.dumps(payload, ensure_ascii=False).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            self.wfile.write(raw)

        def _authorized(self) -> bool:
            if not token:
                return True
            auth = self.headers.get("Authorization", "")
            return auth == f"Bearer {token}"

        def do_GET(self) -> None:
            if self.path == "/health":
                self._send_json(
                    200,
                    {
                        "schema": "fbwx-worker/1",
                        "status": "ok",
                        "node_name": config["name"],
                        "version": "0.25.0",
                        "timestamp": int(time.time()),
                    },
                )
                return

            if not self._authorized():
                self._send_json(401, {"error": "unauthorized"})
                return

            if self.path == "/api/v1/metrics" or self.path == "/v1/models":
                gpu = query_gpu_metrics()
                engines = {
                    "ollama": probe_http(config["ollama_url"].rstrip("/") + "/api/tags"),
                    "comfyui": probe_http(config["comfy_url"].rstrip("/") + "/system_stats"),
                    "tela": probe_http(config["tela_url"].rstrip("/") + "/"),
                }
                with ACTIVE_LOCK:
                    queue_depth = ACTIVE_JOBS
                if self.path == "/v1/models":
                    models = [{"id": f"worker:{k}", "object": "model"} for k, up in engines.items() if up]
                    self._send_json(200, {"object": "list", "data": models})
                    return
                self._send_json(
                    200,
                    {
                        "schema": "fbwx-worker-metrics/1",
                        "node_name": config["name"],
                        "queue_depth": queue_depth,
                        "gpu": gpu,
                        "engines": engines,
                        "timestamp": int(time.time()),
                    },
                )
                return

            self._send_json(404, {"error": "not_found"})

        def _proxy_post(self, target_url: str) -> None:
            global ACTIVE_JOBS
            length = int(self.headers.get("Content-Length", "0"))
            body = self.rfile.read(length) if length > 0 else b"{}"
            with ACTIVE_LOCK:
                ACTIVE_JOBS += 1
            try:
                req = urllib.request.Request(
                    target_url,
                    data=body,
                    headers={"Content-Type": "application/json"},
                    method="POST",
                )
                with urllib.request.urlopen(req, timeout=300) as resp:
                    data = resp.read()
                    self.send_response(resp.status)
                    self.send_header("Content-Type", resp.headers.get("Content-Type", "application/json"))
                    self.send_header("Content-Length", str(len(data)))
                    self.end_headers()
                    self.wfile.write(data)
            except urllib.error.HTTPError as e:
                err_body = e.read()
                self.send_response(e.code)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(err_body)))
                self.end_headers()
                self.wfile.write(err_body)
            except Exception as exc:
                self._send_json(502, {"error": f"upstream_unreachable: {exc}"})
            finally:
                with ACTIVE_LOCK:
                    ACTIVE_JOBS = max(0, ACTIVE_JOBS - 1)

        def do_POST(self) -> None:
            if not self._authorized():
                self._send_json(401, {"error": "unauthorized"})
                return
            if self.path in ("/api/v1/chat/completions", "/v1/chat/completions"):
                self._proxy_post(config["ollama_url"].rstrip("/") + "/v1/chat/completions")
                return
            if self.path in ("/api/v1/images/generations", "/v1/images/generations"):
                self._proxy_post(config["comfy_url"].rstrip("/") + "/prompt")
                return
            if self.path in ("/api/v1/videos/generations", "/v1/videos/generations"):
                self._proxy_post(config["tela_url"].rstrip("/") + "/api/generate")
                return
            self._send_json(404, {"error": "unsupported_route"})

    return WorkerHandler


def start_udp_beacon(config: dict, http_port: int, beacon_port: int) -> None:
    if beacon_port <= 0:
        return

    def _serve() -> None:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            sock.bind(("0.0.0.0", beacon_port))
            print(f"[FBW-X Worker v0.25] UDP LAN beacon listening on :{beacon_port}", flush=True)
        except Exception as exc:
            print(f"[FBW-X Worker v0.25] UDP beacon skipped ({exc})", flush=True)
            sock.close()
            return
        while True:
            try:
                data, addr = sock.recvfrom(1024)
                if not data or not data.startswith(b"FBWX-DISCOVER"):
                    continue
                with ACTIVE_LOCK:
                    queue_depth = ACTIVE_JOBS
                reply = {
                    "schema": "fbwx-worker-beacon/1",
                    "node_name": config["name"],
                    "port": http_port,
                    "version": "0.25.0",
                    "queue_depth": queue_depth,
                    "gpu": query_gpu_metrics(),
                    "timestamp": int(time.time()),
                }
                sock.sendto(json.dumps(reply, ensure_ascii=False).encode("utf-8"), addr)
            except Exception:
                continue

    t = threading.Thread(target=_serve, daemon=True)
    t.start()


def main() -> None:
    parser = argparse.ArgumentParser(description="FBW-X OS Studio GPU Worker Agent")
    parser.add_argument("--host", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=18900)
    parser.add_argument("--beacon-port", type=int, default=18901)
    parser.add_argument("--name", default=os.environ.get("COMPUTERNAME", "fbwx-gpu-node"))
    parser.add_argument("--token", default=os.environ.get("FBWX_WORKER_TOKEN", ""))
    parser.add_argument("--ollama-url", default="http://127.0.0.1:11434")
    parser.add_argument("--comfy-url", default="http://127.0.0.1:8188")
    parser.add_argument("--tela-url", default="http://127.0.0.1:17860")
    args = parser.parse_args()

    cfg = {
        "name": args.name,
        "token": args.token,
        "ollama_url": args.ollama_url,
        "comfy_url": args.comfy_url,
        "tela_url": args.tela_url,
    }
    start_udp_beacon(cfg, args.port, args.beacon_port)
    server = ThreadingHTTPServer((args.host, args.port), make_handler(cfg))
    print(f"[FBW-X Worker v0.25] Listening on http://{args.host}:{args.port} (node={args.name})", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
