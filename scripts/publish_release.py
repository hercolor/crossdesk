#!/usr/bin/env python3
"""Publish TT远程 desktop installers to the self-hosted download server.

Collects the installers of one build, signs the update metadata with the
release key, merges it into the server's version.json, renders the download
page and uploads everything over SSH. version.json is replaced last, so
clients never see a manifest whose packages are still uploading.

    # From a GitHub release or a CI run (needs the gh CLI):
    scripts/publish_release.py --tag v1.8.0 --ssh root@host --ssh-port 6616
    scripts/publish_release.py --run 123456789 --ssh root@host --ssh-port 6616
    # Preview locally without uploading:
    scripts/publish_release.py --run 123456789 --dry-run --output /tmp/site

See docs/RELEASING.md.
"""

import argparse
import datetime
import html
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True  # keep .github/scripts free of __pycache__
sys.path.insert(0, str(ROOT / ".github" / "scripts"))
import update_version_manifest as manifest  # noqa: E402

DEFAULT_KEY = Path.home() / ".config" / "ttremote" / "update-signing-key.pem"
DEFAULT_REPO = "hercolor/crossdesk"
DEFAULT_REMOTE_DIR = "/var/lib/crossdesk/downloads"
PACKAGE = re.compile(r"ttremote-[a-z0-9-]+-v([0-9][0-9.\-]*)\.(exe|zip|pkg|deb)")
DESKTOP_PREFIXES = ("windows-", "macos-", "linux-")

# Download page rows, in display order.
PLATFORMS = [
    ("windows-x64", "Windows", "安装包，Windows 10/11 64 位"),
    ("windows-x64-portable", "Windows 便携版", "免安装 ZIP，解压即用，不支持自动更新"),
    ("macos-arm64", "macOS（Apple 芯片）", "M1 及更新机型，macOS 14 及以上"),
    ("macos-x64", "macOS（Intel）", "Intel 机型，macOS 14 及以上"),
    ("linux-amd64", "Linux", "deb 包，Ubuntu 22.04 / Debian 12 及以上，x86_64"),
    ("linux-amd64-virtual-desktop-xfce", "Linux 虚拟桌面", "无显示器服务器使用的 Xfce 虚拟桌面版 deb 包"),
    ("linux-arm64", "Linux（ARM64）", "deb 包，ARM64"),
]


def run(command, **kwargs):
    return subprocess.run(command, check=True, **kwargs)


def public_key_from_options():
    text = (ROOT / "apps" / "desktop" / "xmake" / "options.lua").read_text(encoding="utf-8")
    match = re.search(r'option\("CROSSDESK_UPDATE_PUBLIC_KEY"\).*?set_default\("([0-9a-f]{64})"\)',
                      text, re.S)
    if not match:
        sys.exit("CROSSDESK_UPDATE_PUBLIC_KEY has no default in apps/desktop/xmake/options.lua")
    return match[1]


def download_origin_from_options():
    text = (ROOT / "apps" / "desktop" / "xmake" / "options.lua").read_text(encoding="utf-8")
    match = re.search(r'option\("CROSSDESK_DOWNLOAD_URL"\).*?set_default\("([^"]+)"\)', text, re.S)
    return match[1] if match else ""


def collect(args, directory):
    """Places one build's installers directly in directory."""
    staging = directory / "download"
    staging.mkdir()
    if args.artifacts:
        sources = [args.artifacts]
    elif args.tag:
        run(["gh", "release", "download", args.tag, "--repo", args.repo,
             "--dir", str(staging), "--pattern", "ttremote-*"])
        sources = [staging]
    else:
        run(["gh", "run", "download", str(args.run), "--repo", args.repo, "--dir", str(staging)])
        sources = [staging]
    packages = directory / "packages"
    packages.mkdir()
    for source in sources:
        for path in sorted(Path(source).rglob("ttremote-*")):
            if path.is_file() and PACKAGE.fullmatch(path.name):
                if (packages / path.name).exists():
                    sys.exit(f"Duplicate package {path.name}")
                shutil.copy2(path, packages / path.name)
    found = sorted(path.name for path in packages.iterdir())
    if not found:
        sys.exit("No ttremote-* installers found")
    versions = {PACKAGE.fullmatch(name)[1] for name in found}
    if len(versions) != 1:
        sys.exit(f"Installers from different builds: {sorted(versions)}")
    return packages, "v" + versions.pop()


def notes_markdown(path):
    if path:
        return Path(path).read_text(encoding="utf-8").strip()
    notes = json.loads((ROOT / "apps" / "desktop" / "resources" / "release-notes.json")
                       .read_text(encoding="utf-8"))
    return "\n".join(f"- {line}" for line in notes["zh-CN"])


def human_size(size):
    for unit in ("B", "KB", "MB", "GB"):
        if size < 1024 or unit == "GB":
            return f"{size:.0f} {unit}" if unit == "B" else f"{size:.1f} {unit}"
        size /= 1024


def render_page(result):
    rows = []
    downloads = result["downloads"]
    for key, title, detail in PLATFORMS:
        download = downloads.get(key)
        if not download or not download.get("filename"):
            continue
        rows.append(f"""
      <li class="row">
        <div class="meta">
          <h2>{html.escape(title)}</h2>
          <p>{html.escape(detail)}</p>
          <p class="file">{html.escape(download["filename"])} · {human_size(download.get("size", 0))}</p>
          <p class="hash" title="SHA-256">SHA-256 {html.escape(download.get("sha256", ""))}</p>
        </div>
        <a class="button" href="{html.escape(download["filename"])}" download>下载</a>
      </li>""")
    notes = "".join(
        f"<li>{html.escape(line[2:] if line.startswith('- ') else line)}</li>"
        for line in result.get("releaseNotes", "").splitlines() if line.strip())
    version = html.escape(result.get("version", ""))
    date = html.escape(result.get("releaseDate", ""))
    return f"""<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>TT远程 下载</title>
<style>
  :root {{ --bg: #f6f7fb; --card: #fff; --text: #1b2333; --muted: #5d6779; --line: #e3e7ef;
           --accent: #2f5fe0; --accent-text: #fff; }}
  @media (prefers-color-scheme: dark) {{
    :root {{ --bg: #10141c; --card: #181e29; --text: #e7ebf3; --muted: #9aa4b5; --line: #273041;
             --accent: #5b84f2; --accent-text: #fff; }}
  }}
  * {{ box-sizing: border-box; }}
  body {{ margin: 0; background: var(--bg); color: var(--text);
         font: 15px/1.6 -apple-system, "Segoe UI", "PingFang SC", "Microsoft YaHei", sans-serif; }}
  main {{ max-width: 760px; margin: 0 auto; padding: 40px 16px 64px; }}
  header {{ display: flex; align-items: center; gap: 14px; margin-bottom: 8px; }}
  .logo {{ width: 44px; height: 44px; border-radius: 11px; display: grid; place-items: center;
          background: linear-gradient(135deg, #4b7bf5, #1f45b5); color: #fff; font-weight: 700; }}
  h1 {{ font-size: 26px; margin: 0; }}
  .version {{ color: var(--muted); margin: 0 0 24px; }}
  ul.list {{ list-style: none; margin: 0; padding: 0; background: var(--card);
            border: 1px solid var(--line); border-radius: 12px; }}
  .row {{ display: flex; gap: 16px; align-items: center; padding: 16px 18px; }}
  .row + .row {{ border-top: 1px solid var(--line); }}
  .meta {{ flex: 1; min-width: 0; }}
  h2 {{ font-size: 16px; margin: 0; }}
  .meta p {{ margin: 2px 0 0; color: var(--muted); font-size: 13px; }}
  .file, .hash {{ overflow-wrap: anywhere; }}
  .hash {{ font: 11px/1.4 ui-monospace, Menlo, Consolas, monospace; }}
  .button {{ flex: none; background: var(--accent); color: var(--accent-text); text-decoration: none;
            padding: 8px 18px; border-radius: 8px; font-weight: 600; }}
  section {{ margin-top: 28px; }}
  h3 {{ font-size: 16px; margin: 0 0 8px; }}
  section ul {{ margin: 0; padding-left: 20px; color: var(--muted); }}
  @media (max-width: 520px) {{ .row {{ flex-direction: column; align-items: stretch; }}
                              .button {{ text-align: center; }} }}
</style>
</head>
<body>
<main>
  <header><div class="logo">TT</div><h1>TT远程</h1></header>
  <p class="version">最新版本 {version} · {date}</p>
  <ul class="list">{"".join(rows)}
  </ul>
  <section>
    <h3>本版更新</h3>
    <ul>{notes}</ul>
  </section>
  <section>
    <h3>安装提示</h3>
    <ul>
      <li>安装包暂未做代码签名。Windows 若出现 SmartScreen 提示，点“更多信息”→“仍要运行”。</li>
      <li>macOS 若提示无法验证开发者，在“系统设置 → 隐私与安全性”中点“仍要打开”。</li>
      <li>发起远程控制需要登录审核通过的账号；被控端无需登录。</li>
      <li>已安装的客户端会自动检查更新，无需重新下载。</li>
    </ul>
  </section>
</main>
</body>
</html>
"""


class Remote:
    def __init__(self, target, port, directory):
        self.target, self.directory = target, directory
        self.ssh = ["ssh", "-o", "BatchMode=yes"] + (["-p", str(port)] if port else [])
        self.scp = ["scp", "-q", "-o", "BatchMode=yes"] + (["-P", str(port)] if port else [])

    def shell(self, command, **kwargs):
        return run(self.ssh + [self.target, command], **kwargs)

    def read(self, name):
        path = shlex.quote(f"{self.directory}/{name}")
        result = self.shell(f"if [ -f {path} ]; then cat {path}; fi", capture_output=True)
        return result.stdout.decode("utf-8")

    def sha256(self, name):
        path = shlex.quote(f"{self.directory}/{name}")
        result = self.shell(f"if [ -f {path} ]; then sha256sum {path}; fi", capture_output=True, text=True)
        return result.stdout.split(" ")[0]

    def put(self, local, name):
        """Uploads beside the destination, then renames it into place atomically."""
        partial = f"{self.directory}/.{name}.part"
        run(self.scp + [str(local), f"{self.target}:{shlex.quote(partial)}"])
        self.shell(f"chmod 644 {shlex.quote(partial)} && "
                   f"mv -f {shlex.quote(partial)} {shlex.quote(f'{self.directory}/{name}')}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--tag", help="GitHub release tag, e.g. v1.8.0")
    source.add_argument("--run", type=int, help="GitHub Actions run ID of a desktop build")
    source.add_argument("--artifacts", type=Path, help="Local directory containing the installers")
    parser.add_argument("--repo", default=DEFAULT_REPO)
    parser.add_argument("--ssh", help="SSH target of the download server, e.g. root@host")
    parser.add_argument("--ssh-port", type=int)
    parser.add_argument("--remote-dir", default=DEFAULT_REMOTE_DIR)
    parser.add_argument("--key", type=Path, default=DEFAULT_KEY, help="Ed25519 private key (PEM)")
    parser.add_argument("--base", default=os.environ.get("TTREMOTE_DOWNLOAD_URL") or download_origin_from_options(),
                        help="Download origin built into the clients")
    parser.add_argument("--notes", type=Path, help="Markdown release notes (default: release-notes.json zh-CN)")
    parser.add_argument("--dry-run", action="store_true", help="Build the site locally without uploading")
    parser.add_argument("--output", type=Path, help="Also write version.json and index.html here")
    args = parser.parse_args()
    if not args.dry_run and not args.ssh:
        parser.error("--ssh is required unless --dry-run is given")
    if not re.fullmatch(r"https://[^/\s?@]+", args.base.rstrip("/")):
        parser.error("--base must be https://host[:port]")
    if not args.key.is_file():
        parser.error(f"Signing key not found: {args.key}")

    os.environ["CROSSDESK_UPDATE_PRIVATE_KEY"] = args.key.read_text(encoding="utf-8")
    os.environ["CROSSDESK_UPDATE_PUBLIC_KEY"] = public_key_from_options()
    remote = Remote(args.ssh, args.ssh_port, args.remote_dir.rstrip("/")) if args.ssh else None

    with tempfile.TemporaryDirectory(prefix="ttremote-publish-") as temporary:
        work = Path(temporary)
        packages, tag = collect(args, work)
        downloads = manifest.artifact_downloads(packages, args.base.rstrip("/") + "/")
        unsigned = [key for key, item in downloads.items()
                    if key.startswith(DESKTOP_PREFIXES) and "portable" not in key and "update" not in item]
        if unsigned:
            sys.exit(f"Missing update signatures for {unsigned}")
        current_text = remote.read("version.json") if remote else ""
        current = json.loads(current_text) if current_text.strip() else {"downloads": {}}
        today = datetime.date.today().isoformat()
        result = manifest.merge_release(current, tag, f"TT远程 {tag}", notes_markdown(args.notes),
                                        downloads, today)
        if result == current:
            print(f"{tag} is not newer than the published version; nothing to do")
            return
        version_json = work / "version.json"
        version_json.write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        page = work / "index.html"
        page.write_text(render_page(result), encoding="utf-8")
        if args.output:
            args.output.mkdir(parents=True, exist_ok=True)
            shutil.copy2(version_json, args.output / "version.json")
            shutil.copy2(page, args.output / "index.html")
        for key, item in sorted(downloads.items()):
            print(f"{key:36} {item['filename']}  {item['size']} bytes  sha256={item['sha256'][:16]}…")
        if args.dry_run:
            print(f"Dry run: {tag} prepared" + (f" in {args.output}" if args.output else ""))
            return

        remote.shell(f"mkdir -p {shlex.quote(remote.directory)}")
        digests = {item["filename"]: item["sha256"] for item in downloads.values()}
        for path in sorted(packages.iterdir()):
            if path.name not in digests:
                continue
            # A rebuild on the same day reuses the file name; compare contents.
            if remote.sha256(path.name) == digests[path.name]:
                print(f"Already uploaded: {path.name}")
                continue
            print(f"Uploading {path.name} ({human_size(path.stat().st_size)})")
            remote.put(path, path.name)
        remote.put(page, "index.html")
        remote.put(version_json, "version.json")
        print(f"Published {tag} to {args.base.rstrip('/')}/")


if __name__ == "__main__":
    main()
