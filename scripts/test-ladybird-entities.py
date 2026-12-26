#!/usr/bin/env python3
"""Check the freestanding LibWeb matcher against Ladybird data, then try it in VibeOS."""
import argparse
import http.server
import json
import os
from pathlib import Path
import re
import runpy
import subprocess
import tempfile
import threading

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


def check_object(obj, refs):
    entries = json.loads(refs.read_text())
    cases = []
    for ref, entry in entries.items():
        first, second = map(int, (entry["codepoints"] + [0])[:2])
        name = ref[1:]
        if not re.fullmatch(r"[A-Za-z0-9]+;?", name):
            raise ValueError("Unexpected entity name")
        cases.append((name, 0, len(name), first, second))
        cases.append((name + "=1", 1, len(name) if name.endswith(";") else 0, first, second))
    # Longest match, semicolon-less prefix in an attribute, and truncated input.
    cases.extend([("notit;", 0, 3, 172, 0), ("notit;", 1, 0, 0, 0),
                  ("lt;", 0, 3, 60, 0), ("", 0, 0, 0, 0), ("x", 0, 0, 0, 0)])
    with tempfile.TemporaryDirectory(prefix="vibe-entities-") as tmp:
        binary = Path(tmp) / "check"
        # Test the exact ELF32 matcher linked into the disk. The exit syscall
        # below belongs only to this host harness.
        data = ",\n".join(f'{{"{s}",{len(s)},{a},{n},{x},{y}}}' for s, a, n, x, y in cases)
        code = """
            extern unsigned ladybird_match_entity(const char *, unsigned, unsigned, unsigned *);
            void vibe_ladybird_bounds_fault(void) { __builtin_trap(); }
            static const struct {
                const char *s;
                unsigned length, attr, consumed, first, second;
            } cases[] = {
            """ + data + """
            };
            void _start(void) {
                unsigned failed = 0;
                for (unsigned i = 0; i < sizeof(cases)/sizeof(*cases); i++) {
                    unsigned cp[2];
                    const typeof(*cases) *c = &cases[i];
                    unsigned n = ladybird_match_entity(c->s, c->length, c->attr, cp);
                    if (n != c->consumed || (n && (cp[0] != c->first || cp[1] != c->second))) {
                        failed = 1;
                        break;
                    }
                }
                __asm__ volatile ("int $0x80" : : "a"(1), "b"(failed));
            }
        """
        subprocess.run(["gcc", "-m32", "-Os", "-nostdlib", "-fno-pie", "-no-pie",
                        "-fno-stack-protector", "-o", binary, obj, "-x", "c", "-"],
                       input=code, text=True, check=True)
        subprocess.run([binary], check=True)
    print(f"PASS {len(cases)} ELF32 cases covering {len(entries)} LibWeb references", flush=True)


class Service(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.server.requests.append(self.path)
        data = (b'<p>LibWeb &lpar;&fjlig;&rpar; &equals; &plus; &AMP; &notit;</p>'
                b'<form action="&sol;lookup"><input type="hidden" name="t" '
                b'value="&fjlig;&NotEqualTilde;&copy=2"><input name="q"></form>')
        if self.path == "/a/b":
            data = (b'<base href="../docs/pages/">'
                    b'<a href="http://10.0.2.2:25/">Restricted port</a>'
                    b'<a href="file:///etc/test">Unsupported scheme</a>'
                    b'<a href="%2e%2e/A B?x=1&amp;y=&copy;">Relative link</a>')
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


def check_guest(image, out, with_liburl):
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Service) as server:
        server.requests = []
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with VM(image, out, name="libweb", extra_args=["-nic", "user,model=e1000"]) as vm:
                vm.shell(f"browser http://10.0.2.2:{server.server_port}/")
                vm.wait_text("Browser: HTTP 200", 35)
                vm.screenshot("libweb-references")
                vm.key("ctrl-c")
                vm.key("ctrl-g")
                offset = len(vm.log())
                vm.text("pass")
                vm.wait_text("Browser: HTTP 200", start=offset)
                assert server.requests[-1] == "/lookup?t=fj%E2%89%82%CC%B8%26copy%3D2&q=pass", server.requests
                vm.key("esc")
                vm.shell("edit /home/user/ref-check")
                vm.key("ctrl-a")
                vm.key("ctrl-v")
                vm.key("ctrl-s")
                vm.key("esc")
                vm.shell("cat /home/user/ref-check", "LibWeb (fj) = + & ?it;")
                assert "KERNEL FAULT" not in vm.log()
            print("PASS guest reader decoded named references in page text and a submitted HTTP form")
            if with_liburl:
                with VM(image, out, name="liburl", memory=256, qemu="qemu-system-x86_64", cpu="max",
                        extra_args=["-nic", "user,model=e1000"]) as vm:
                    vm.shell(f"browser http://10.0.2.2:{server.server_port}/a/b")
                    vm.wait_text("LibWeb HTML:", 35)
                    assert "ELF64: started /bin/lady" in vm.log()
                    vm.wait_text(", 1 link")
                    vm.screenshot("liburl-links")
                    offset = len(vm.log())
                    vm.key("tab")
                    vm.key("ret")
                    vm.wait_text("Browser: HTTP 200", 35, start=offset)
                    assert server.requests[-1] == "/docs/A%20B?x=1&y=%C2%A9", server.requests
                    assert "KERNEL FAULT" not in vm.log()
                print("PASS ELF64 LibWeb and LibURL resolved a relative link and filtered two destinations")
        finally:
            server.shutdown()
            thread.join()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="build directory made with LADYBIRD_ENTITIES=1")
    parser.add_argument("--liburl", action="store_true", help="also test the ELF64 build with WITH_LADYBIRD=1")
    parser.add_argument("--source", type=Path, default=os.getenv("LADYBIRD_SRC", "build/ladybird-src"))
    args = parser.parse_args()
    check_object(args.build / "net/ladybird-entities.o", args.source / "Libraries/LibWeb/HTML/Parser/Entities.json")
    check_guest(args.build / "vibeos.img", args.build / "entities-test", args.liburl)


if __name__ == "__main__":
    main()
