"""Run the compiled Milestone 2 harness against a loopback-only HTTP fixture."""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import base64
from collections import Counter
from email import policy
from email.parser import BytesParser
import os
from pathlib import Path
import subprocess
import struct
import threading
import time
from urllib.parse import parse_qsl, urlsplit
import zlib


MIB = 1024 * 1024

# Encoded size and expected requests per run, including user-initiated retries.
IMAGE_CASES = {
    "denied": (0, 0),
    "automatic": (16 * MIB, 1),
    "linked": (16 * MIB + 1, 2),
    "stream": (16 * MIB + 1, 2),
    "enter": (32 * MIB, 2),
    "space": (17 * MIB, 2),
    "file": (32 * MIB + 1, 1),
    "axis": (0, 1),
    "pixels": (0, 1),
    "document": (16 * MIB + 1, 1),
    "retained": (16 * MIB, 1),
    "shared": (8 * MIB + 1, 2),
}


def png(count, width=240, height=80):
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))

    header = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
    raw = b'\0' + b'\x24\xb5\x52' * width
    codec = zlib.compressobj(1)
    image = chunk(b'IDAT', b''.join(codec.compress(raw) for _ in range(height)) + codec.flush())
    end = chunk(b'IEND', b'')
    if count:
        # A private ancillary chunk sets the exact encoded length without
        # increasing the raster, corrupting IDAT or appending trailing bytes.
        header += chunk(b'paDd', bytes(count - len(header) - len(image) - len(end) - 12))
    result = header + image + end
    assert not count or len(result) == count
    return result


def make_woff(font):
    flavor, count = struct.unpack_from(">IH", font)
    entries = bytearray()
    compressed_data = bytearray()
    sfnt_size = 12 + 16 * count
    for i in range(count):
        tag, checksum, offset, length = struct.unpack_from(">4sIII", font, 12 + i * 16)
        table = font[offset:offset + length]
        compressed = zlib.compress(table)
        payload = min((table, compressed), key=len)
        entries.extend(struct.pack(">4sIIII", tag, 44 + count * 20 + len(compressed_data), len(payload), length, checksum))
        compressed_data.extend(payload)
        compressed_data.extend(b"\0" * (-len(payload) % 4))
        sfnt_size += (length + 3) & ~3
    header = struct.pack(">4sIIHHIHHIIIII", b"wOFF", flavor, 44 + len(entries) + len(compressed_data),
                         count, 0, sfnt_size, 1, 0, 0, 0, 0, 0, 0)
    return header + entries + compressed_data


class Handler(BaseHTTPRequestHandler):
    requests = Counter()
    canceled = Counter()
    markers = [("_charset_", "UTF-8")]
    message = ("message", "\u0416 + \U0001f600")
    font = make_woff((Path(os.environ["WINDIR"]) / "Fonts/consola.ttf").read_bytes())
    image = base64.b64decode(
        "iVBORw0KGgoAAAANSUhEUgAAAAIAAAABCAYAAAD0In+KAAAAAXNSR0IArs4c6QAAAARnQU1BAACxjwv8"
        "YQUAAAAJcEhZcwAADsMAAA7DAcdvqGQAAAAOSURBVBhXY/jPwABC/wEP+QP98+IdQAAAAABJRU5ErkJggg=="
    )

    def log_message(self, *args):
        pass

    def form_response(self, kind, received, expected):
        valid = received == expected
        if not valid:
            print(f"{kind} received {received!a}, expected {expected!a}", flush=True)
        document = f"<!doctype html><title>{kind}-{'ok' if valid else 'error'}</title>".encode()
        self.send_response(200 if valid else 400)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(document)))
        self.end_headers()
        self.wfile.write(document)

    def do_POST(self):
        self.requests[self.path] += 1
        body = self.rfile.read(int(self.headers["Content-Length"]))
        content_type = self.headers.get_content_type()
        expected = self.markers + [self.message]
        if self.path == "/form-multipart" and content_type == "multipart/form-data":
            mime = BytesParser(policy=policy.default).parsebytes(
                f"Content-Type: {self.headers['Content-Type']}\r\n\r\n".encode() + body
            )
            received = []
            for part in mime.iter_parts():
                name = part.get_param("name", header="Content-Disposition")
                payload = part.get_payload(decode=True).decode()
                if name == "attachment":
                    received.append((name, part.get_filename(), part.get_content_type(), payload))
                else:
                    received.append((name, payload))
            expected += [("attachment", "", "application/octet-stream", "")]
        elif self.path == "/form-plain" and content_type == "text/plain":
            received = body.decode()
            expected = "".join(f"{name}={value}\r\n" for name, value in expected)
        elif content_type == "application/x-www-form-urlencoded":
            received = parse_qsl(body.decode("ascii"), keep_blank_values=True, errors="strict")
            if self.path == "/iframe-post":
                expected = self.markers + [("field", "child response")]
            if self.path == "/form-post":
                expected += [("dup", "one"), ("dup", "two")]
            if self.path in ("/form-redirect", "/form-preserve") and received == expected:
                preserve = self.path == "/form-preserve"
                self.send_response(307 if preserve else 303)
                self.send_header("Location", "/form-preserved" if preserve else "/form-final")
                self.end_headers()
                return
        else:
            received = content_type
        self.form_response(self.path[1:], received, expected)

    def do_GET(self):
        self.requests[self.path] += 1
        url = urlsplit(self.path)
        if self.path in ("/phase-stalled-headers", "/phase-stalled-body", "/phase-stalled-css", "/phase-stalled-child"):
            if self.path != "/phase-stalled-headers":
                self.send_response(200)
                self.send_header("Content-Type", "text/css" if self.path.endswith("-css") else "text/html")
                self.send_header("Content-Length", "65536")
                self.end_headers()
                self.wfile.write(b" " * 512)
                self.wfile.flush()
            self.connection.settimeout(6)
            try:
                if not self.rfile.read(1):
                    self.canceled[self.path] += 1
            except ConnectionResetError:
                self.canceled[self.path] += 1
            except TimeoutError:
                pass
            return
        if url.path == "/form-get":
            self.requests["form-get"] += 1
            expected = self.markers + [self.message, ("__charset__", "wrong"), ("checked", "on"), ("choice", "b"), ("note", "one\r\ntwo"),
                                       ("send", "yes"), ("extra", "external")]
            self.form_response("form-get", parse_qsl(url.query, keep_blank_values=True, errors="strict"), expected)
            return
        if self.path == "/form-final":
            self.form_response("form-redirect", [], [])
            return
        delay = 0.0
        if self.path in ("/phase-stalled-resource", "/phase-stalled-frame", "/phase-after-stop"):
            payload = {
                "/phase-stalled-resource": b"<!doctype html><link rel='stylesheet' href='/phase-stalled-css'>",
                "/phase-stalled-frame": b"<!doctype html><iframe src='/phase-stalled-child'></iframe>",
                "/phase-after-stop": b"<!doctype html><title>after stop</title>",
            }[self.path]
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)
            return
        if self.path == "/redirect":
            self.send_response(302)
            self.send_header("Location", "/delayed/final")
            self.end_headers()
            return
        if self.path == "/phase-short-body":
            payload = b"<!doctype html><title>uncommitted response</title>"
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(payload) + 8192))
            self.end_headers()
            self.wfile.write(payload)
            return
        if self.path in ("/phase-oversized-header", "/phase-oversized-body"):
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            if self.path == "/phase-oversized-header":
                self.send_header("Content-Length", str(8 * 1024 * 1024 + 1))
                self.end_headers()
                return
            self.end_headers()
            try:
                block = b" " * 65536
                for _ in range(128):
                    self.wfile.write(block)
                self.wfile.write(b" ")
            except (BrokenPipeError, ConnectionResetError):
                pass
            return
        if self.path.startswith("/phase-frame-depth/"):
            depth = int(self.path.rsplit("/", 1)[1])
            document = (
                f'<!doctype html><title>depth-{depth}</title>'
                f'<iframe src="/phase-frame-depth/{depth + 1}"></iframe>'
            ).encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(document)))
            self.end_headers()
            self.wfile.write(document)
            return
        if self.path.startswith("/image-limit/"):
            case = self.path.rsplit("/", 1)[1]
            if case == "axis":
                document = png(0, 8193, 1)
            elif case == "pixels":
                document = png(0, 8192, 4097)
            else:
                document = png(IMAGE_CASES[case][0])
            kind = "image/png"
            code = 200
        elif self.path == "/iframe-top":
            alternate_host = self.headers["Host"].replace("127.0.0.1", "localhost")
            document = (
                '<!doctype html><title>iframe-top</title><style>body{margin:0}</style>'
                '<a href=/iframe-link target=pane>Open link in pane</a><br>'
                '<iframe id=pane-id name=pane width=190 height=96 src=/iframe-pane>Ignored fallback</iframe>'
                f'<iframe id=denied width=10 height=10 src="http://{alternate_host}/iframe-denied"></iframe>'
                '<form action=/iframe-post method=post target=pane><input type=hidden name=field value="child response"></form>'
            ).encode()
            kind = "text/html; charset=utf-8"
            code = 200
        elif self.path == "/iframe-pane":
            document = (
                b'<!doctype html><title>iframe-pane</title><link rel=stylesheet href=/iframe-style>'
                b'<div style="width:340px;height:360px">Independent layout'
                b'<iframe name=nested width=48 height=28 srcdoc="&lt;title&gt;nested-srcdoc&lt;/title&gt;'
                b'&lt;img src=/iframe-image&gt;">fallback</iframe>'
                b'<input style="position:absolute;left:225px;top:258px;width:75px" value="scroll target"></div>'
            )
            kind = "text/html; charset=utf-8"
            code = 200
        elif self.path == "/iframe-style":
            document = b"body {color:#123456}"
            kind = "text/css; charset=utf-8"
            code = 200
            delay = 0.5
        elif self.path == "/iframe-image":
            document = self.image
            kind = "image/png"
            code = 200
        elif self.path == "/iframe-link":
            document = b"<!doctype html><title>iframe-link</title>"
            kind = "text/html; charset=utf-8"
            code = 200
        elif self.path == "/delayed/final":
            document = b"<!doctype html><meta charset=utf-8><base href='../asset/'><title>\xc6</title>"
            kind = "text/html; charset=windows-1251"
            code = 200
            delay = 0.6
        elif self.path == "/phase-resource":
            document = (
                b"<!doctype html><title>ready</title><link rel=stylesheet href=/phase-style>"
                b"<div id=ready>First frame<img src=/phase-image><img src=/phase-svg></div>"
                b"<svg width='20' height='20'><image href='/phase-svg-inline' width='20' height='20'/></svg>"
            )
            kind = "text/html; charset=utf-8"
            code = 200
        elif self.path == "/phase-style":
            document = (
                b"@import url(/phase-import);"
                b"@font-face{font-family:TritonFixture;src:url(/phase-font) format('woff')}"
                b"#ready{font-family:TritonFixture}"
            )
            kind = "text/css; charset=utf-8"
            code = 200
            delay = 0.45
        elif self.path == "/phase-import":
            document = b"#ready{color:#154075;background-image:linear-gradient(red, blue)}"
            kind = "text/css; charset=utf-8"
            code = 200
        elif self.path == "/phase-font":
            document = self.font
            kind = "font/woff"
            code = 200
        elif self.path == "/phase-image":
            document = self.image
            kind = "image/png"
            code = 200
        elif self.path == "/phase-svg-inline":
            document = self.image
            kind = "image/png"
            code = 200
            delay = 0.35
        elif self.path == "/phase-svg":
            document = (
                b'<svg xmlns="http://www.w3.org/2000/svg" width="20" height="20" viewBox="0 0 20 20">'
                b'<path d="M1 1h18v18H1z" fill="#154075"/>'
                b'<image href="/phase-svg-nested" width="10" height="10"/></svg>'
            )
            kind = "image/svg+xml"
            code = 200
        else:
            document = b"<!doctype html><title>not found</title>"
            kind = "text/html; charset=utf-8"
            code = 404
        self.send_response(code)
        self.send_header("Content-Type", kind)
        if self.path != "/image-limit/stream":
            self.send_header("Content-Length", str(len(document)))
        self.end_headers()
        try:
            if delay:
                self.wfile.write(document[:-8])
                self.wfile.flush()
                time.sleep(delay)
                self.wfile.write(document[-8:])
            else:
                self.wfile.write(document)
        except (BrokenPipeError, ConnectionResetError):
            pass


def main():
    root = Path(__file__).resolve().parents[3]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--results", type=Path, default=Path("tests/results/Triton/Milestone2"))
    options = parser.parse_args()
    output = root / options.results
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        env = dict(os.environ, SIMBEY_TRITON_HTTP_FIXTURE=f"http://127.0.0.1:{server.server_port}")
        dlls = root / "target"
        try:
            for config in ("Debug", "Release"):
                previous = Handler.requests.copy()
                process = subprocess.run(
                    [output / "ShellTests.exe", dlls / config / "Triton.dll", output / f"{config}-network.html"],
                    env=env, capture_output=True, text=True, timeout=60,
                )
                log = process.stdout + process.stderr
                (output / f"{config}-network.log").write_text(log, encoding="utf-8")
                print(f"{config}\n{log}", end="")
                process.check_returncode()
                for case, (_, expected) in IMAGE_CASES.items():
                    route = f"/image-limit/{case}"
                    count = Handler.requests[route] - previous[route]
                    if count != expected:
                        raise AssertionError(f"{config} {route} fetched {count} times, expected {expected}")
                print(f"PASS {config} image limits and retry request counts")
            if Handler.requests["/phase-frame-depth/8"] != 2 or Handler.requests["/phase-frame-depth/9"]:
                raise AssertionError("Iframe loading must stop at depth eight")
            for route in ("/phase-stalled-headers", "/phase-stalled-body", "/phase-stalled-css", "/phase-stalled-child"):
                expected = 8 if route == "/phase-stalled-child" else 6
                if Handler.canceled[route] != expected:
                    raise AssertionError(f"{route} closed {Handler.canceled[route]} of {expected} stalled connections")
            print("PASS the loopback server observed all 26 stalled HTTP connections close")
            for resource in ("/phase-style", "/phase-import", "/phase-font", "/phase-image", "/phase-svg", "/phase-svg-inline"):
                if Handler.requests[resource] != 2:
                    raise AssertionError(f"{resource} fetched {Handler.requests[resource]} times, expected two")
            if Handler.requests["/phase-svg-nested"]:
                raise AssertionError("SVG image fetched a nested external resource")
            for route in ("/iframe-top", "/iframe-pane", "/iframe-style", "/iframe-image", "/iframe-link", "/iframe-post"):
                if Handler.requests[route] != 2:
                    raise AssertionError(f"{route} reached {Handler.requests[route]} times, expected two")
            for route in ("/iframe-denied", "/legacy-fetch"):
                if Handler.requests[route]:
                    raise AssertionError(f"{route} unexpectedly fetched")
            for route in ("form-get", "/form-post", "/form-multipart", "/form-plain", "/form-redirect", "/form-final",
                          "/form-preserve", "/form-preserved"):
                if Handler.requests[route] != 2:
                    raise AssertionError(f"{route} reached {Handler.requests[route]} times, expected two")
        finally:
            server.shutdown()
            thread.join()


if __name__ == "__main__":
    main()
