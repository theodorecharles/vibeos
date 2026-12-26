#!/usr/bin/env python3
"""Boot the VibeOS desktop and exercise its isolated Ladybird HTML worker."""

import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import runpy
import threading

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


class Site(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.server.requests.append(self.path)
        if self.path == "/article":
            body = (b"<!doctype html><title>Observatory</title><main>"
                    b"<h1>Night sky &amp; telescope guide</h1><script>hidden_script()</script>"
                    b"<style>hidden_style</style><template>hidden_template</template>"
                    b"<p style='display:none'>hidden_inline</p>"
                    b"<ul><li>Moon<li style='text-transform:uppercase'>Venus<li>Saturn</ul>"
                    b"<a href='/next?x=1&amp;y=2'>Read the next article</a></main>")
        elif self.path == "/big":
            body = b"<!--" + b" " * 70000 + b"--><h1>Across the 64 KiB boundary</h1>"
        else:
            body = b"<p>Followed a LibWeb hyperlink</p>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def exercise(vm, server):
    vm.wait_text("ELF64: ready")
    vm.shell("programs", "/bin/lady")
    vm.shell("run lady", "ELF64: exit 0")
    site = f"http://10.0.2.2:{server.server_port}"
    start = len(vm.log())
    vm.shell(f"browser {site}/article")
    vm.wait_text("LibWeb HTML: ", 35, start=start)
    vm.wait_text(", 1 links")
    vm.screenshot("libweb")
    vm.key("ctrl-c")
    start = len(vm.log())
    vm.key("tab")
    vm.key("ret")
    vm.wait_text("LibWeb HTML:", start=start)
    assert server.requests[-1] == "/next?x=1&y=2", server.requests
    vm.screenshot("followed")
    vm.key("ctrl-p")  # Classic text reader.
    start = len(vm.log())
    vm.key("ctrl-p")  # Reparse locally from the response, without network I/O.
    vm.wait_text("LibWeb HTML:", start=start)
    assert len(server.requests) == 2
    vm.key("esc")
    vm.shell("edit /home/user/parse-check")
    vm.key("ctrl-a")
    vm.key("ctrl-v")
    vm.key("ctrl-s")
    vm.key("esc")
    start = len(vm.log())
    vm.shell("cat /home/user/parse-check", "Read the next article")
    page = vm.log()[start:]
    assert "Night sky & telescope guide" in page and "Saturn" in page and "VENUS" in page, page
    assert "hidden_" not in page
    start = len(vm.log())
    vm.shell(f"browser {site}/big", "LibWeb HTML: ")
    assert ", 0 links" in vm.log()[start:]
    vm.key("ctrl-c")
    vm.key("esc")
    vm.shell("edit /home/user/parse-check")
    vm.key("ctrl-a")
    vm.key("ctrl-v")
    vm.key("ctrl-s")
    vm.key("esc")
    vm.shell("cat /home/user/parse-check", "Across the 64 KiB boundary")
    # Open a saved page through Files, then switch to the local guide without
    # making a network request. Local links cannot confer filesystem access.
    requests = list(server.requests)
    vm.shell('write /demo.html "<h2>Saved page</h2><a href=file:///etc/a.html>local</a>"')
    start = len(vm.log())
    vm.shell("open /demo.html")
    vm.wait_text(", 0 links", start=start)
    start = len(vm.log())
    vm.key("ctrl-h")
    vm.wait_text(", 2 links", start=start)
    vm.screenshot("offline-guide")
    assert requests == server.requests
    assert "KERNEL FAULT" not in vm.log() and "ELF64: fault" not in vm.log(), vm.log()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--output", type=Path, default=Path("build/libweb-test"))
    parser.add_argument("--accel", choices=("kvm", "tcg"),
                        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg")
    args = parser.parse_args()
    with ThreadingHTTPServer(("127.0.0.1", 0), Site) as server:
        server.requests = []
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with VM(args.image, args.output, name=f"libweb-{args.accel}", memory=256,
                    qemu="qemu-system-x86_64", cpu="host" if args.accel == "kvm" else "max",
                    extra_args=["-accel", args.accel, "-nic", "user,model=e1000"]) as vm:
                exercise(vm, server)
        finally:
            server.shutdown()
            thread.join()
    print("PASS LibWeb HTML worker, HTTP, links, CSS, local HTML, guide, large response, engine switching and clipboard")


if __name__ == "__main__":
    main()
