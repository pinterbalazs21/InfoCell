import http.server
import json
import os
import urllib.parse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ARC2_TRAIN = ROOT.parent / "ARC-AGI-2" / "data" / "training"
AUDIT_FILE = ROOT / "build" / "explain-dev-ci_orbit.jsonl"
FALLBACK_DEV = ROOT / "build" / "arc2-relations-dev.jsonl"
NOTIONS_JSON = ROOT / "doc" / "HumanNotions.json"
NOTIONS_MD = ROOT / "doc" / "HumanNotions.md"
HTML_FILE = Path(__file__).resolve().parent / "notions.html"

PORT = int(os.environ.get("NOTIONS_PORT", "8766"))


def load_unsolved_dev():
    src = AUDIT_FILE if AUDIT_FILE.exists() else FALLBACK_DEV
    tasks = []
    if not src.exists():
        return tasks
    for line in src.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line:
            continue
        r = json.loads(line)
        if r.get("test") == "correct":
            continue
        tid = r["task"]
        if (ARC2_TRAIN / f"{tid}.json").exists():
            tasks.append({
                "task": tid,
                "status": r.get("test", "none"),
                "program": r.get("program", ""),
            })
    return tasks


def load_notions():
    if NOTIONS_JSON.exists():
        return json.loads(NOTIONS_JSON.read_text(encoding="utf-8"))
    return {}


def save_notions(data):
    NOTIONS_JSON.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    lines = [
        "# Human Top-Down Notions (Unsolved ARC-2 Dev)",
        "",
        "| Task | Status | Aspects | Human Notion |",
        "|---|---|---|---|",
    ]
    for tid in sorted(data.keys()):
        entry = data[tid]
        notion = entry.get("notion", "").replace("|", "\\|").replace("\n", " ").strip()
        if not notion:
            continue
        aspects = ", ".join(entry.get("aspects", []))
        status = entry.get("status", "none")
        lines.append(f"| `{tid}` | {status} | {aspects} | {notion} |")
    NOTIONS_MD.write_text("\n".join(lines) + "\n", encoding="utf-8")


UNSOLVED = load_unsolved_dev()
UNSOLVED_MAP = {t["task"]: t for t in UNSOLVED}


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def send_json(self, obj, code=200):
        body = json.dumps(obj).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path in ("/", "/index.html"):
            body = HTML_FILE.read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return

        if parsed.path == "/api/tasks":
            notions = load_notions()
            out = []
            for t in UNSOLVED:
                tid = t["task"]
                n = notions.get(tid, {})
                out.append({
                    **t,
                    "notion": n.get("notion", ""),
                    "aspects": n.get("aspects", []),
                })
            self.send_json({"tasks": out, "total": len(out)})
            return

        if parsed.path.startswith("/api/task/"):
            tid = parsed.path.split("/")[-1]
            if tid not in UNSOLVED_MAP:
                self.send_json({"error": "task not in unsolved ARC-2 dev split"}, 404)
                return
            data = json.loads((ARC2_TRAIN / f"{tid}.json").read_text(encoding="utf-8"))
            notions = load_notions()
            n = notions.get(tid, {})
            self.send_json({
                "task": tid,
                "meta": UNSOLVED_MAP[tid],
                "train": data["train"],
                "test": data["test"],
                "notion": n.get("notion", ""),
                "aspects": n.get("aspects", []),
            })
            return

        self.send_json({"error": "not found"}, 404)

    def do_POST(self):
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path == "/api/notion":
            length = int(self.headers.get("Content-Length", "0"))
            payload = json.loads(self.rfile.read(length).decode("utf-8"))
            tid = payload.get("task", "")
            if tid not in UNSOLVED_MAP:
                self.send_json({"error": "task not in unsolved ARC-2 dev split"}, 400)
                return
            notions = load_notions()
            notion_text = payload.get("notion", "").strip()
            aspects = payload.get("aspects", [])
            if notion_text or aspects:
                notions[tid] = {
                    "status": UNSOLVED_MAP[tid]["status"],
                    "notion": notion_text,
                    "aspects": aspects,
                }
            elif tid in notions:
                del notions[tid]
            save_notions(notions)
            self.send_json({"ok": True, "count": len(notions)})
            return
        self.send_json({"error": "not found"}, 404)


def main():
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
    print(f"InfoCell Notion Visualizer running at http://127.0.0.1:{PORT} ({len(UNSOLVED)} unsolved ARC-2-dev tasks)", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
