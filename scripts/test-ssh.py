#!/usr/bin/env python3
"""Automated end-to-end QEMU verification suite for the VibeOS SSH-2 server.

Boots a disposable copy of the VibeOS disk image in qemu-system-x86_64 with
e1000 user-mode networking forwarding a free local TCP port to guest port 22,
logs in through the real login screen (`testuser` / `vibetest1`), ensures
`sshd` is listening on port 22, and exercises the server using the real Linux
host OpenSSH `/usr/bin/ssh` client with non-interactive `SSH_ASKPASS`
(`SSH_ASKPASS_REQUIRE=force`, zero `sshpass` dependency):

  1. Wrong password rejected cleanly without crashing or wedging sshd.
  2. Non-interactive `exec`: `echo ssh-exec-ok` returns exact stdout & exit 0.
  3. Multi-command `exec`: `uname; ls /bin; cat /proc/telemetry` returns real
     VibeOS kernel/AppFS/telemetry output & exit 0.
  4. Interactive PTY shell session: verifies prompt, executes `echo ssh-pty-ok`
     (verifying executed output, not merely PTY echo), and cleanly disconnects
     on `exit`.
  5. Serial log & telemetry audit: zero `KERNEL FAULT` and verified
     `ssh_connects >= 3`, `ssh_auth_ok >= 3`, `ssh_auth_fail >= 1`.

Never modifies the supplied disk image.
"""

import argparse
import errno
import json
import os
from pathlib import Path
import pty
import re
import runpy
import select
import shlex
import shutil
import socket
import subprocess
import sys
import tempfile
import time

DEFAULT_IMAGE = "build/antigravity/vibeos.img"
DEFAULT_OUTPUT = "build/antigravity/ssh-tests"
DEFAULT_MEMORY_MIB = 512
DEFAULT_TIMEOUT_S = 35.0
SSH_BIN = "/usr/bin/ssh"

ANSI_CSI_RE = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]")
ANSI_OSC_RE = re.compile(r"\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)")
FATAL_LOG_MARKERS = ("KERNEL FAULT", "PANIC:", "Triple fault")

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


def step(msg: str) -> None:
    print(f"[test-ssh] {msg}", flush=True)


def strip_ansi(text: str) -> str:
    text = ANSI_OSC_RE.sub("", text)
    text = ANSI_CSI_RE.sub("", text)
    return text


def pick_free_port() -> int:
    """Bind an ephemeral loopback socket to pick an unused local TCP port."""
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.bind(("127.0.0.1", 0))
        return int(sock.getsockname()[1])


def verify_openssh_client() -> str:
    """Verify /usr/bin/ssh exists and return its version string."""
    ssh_path = Path(SSH_BIN)
    if not ssh_path.is_file() or not os.access(ssh_path, os.X_OK):
        raise SystemExit(f"ERROR: real OpenSSH client not found or not executable: {SSH_BIN}")
    res = subprocess.run([SSH_BIN, "-V"], capture_output=True, text=True, timeout=10)
    version = (res.stderr or res.stdout).strip()
    if not version:
        raise SystemExit(f"ERROR: `{SSH_BIN} -V` produced empty output (rc={res.returncode})")
    return version


def make_askpass_script(directory: Path, name: str, password: str) -> Path:
    """Create a private 0700 SSH_ASKPASS helper that prints `password`."""
    script = directory / name
    script.write_text(
        f"#!/bin/sh\nprintf '%s\\n' {shlex.quote(password)}\n",
        encoding="utf-8",
    )
    script.chmod(0o700)
    # Smoke-test the askpass helper directly before invoking OpenSSH.
    check = subprocess.run([str(script)], capture_output=True, text=True, timeout=5)
    if check.returncode != 0 or check.stdout != password + "\n":
        raise RuntimeError(
            f"SSH_ASKPASS helper {script} self-check failed (rc={check.returncode})"
        )
    return script


class SshVM(VM):
    """VM helper with deterministic marker-based shell execution & fault checks."""

    EXTRA_SHIFTED = {
        "{": "bracket_left",
        "}": "bracket_right",
        "~": "grave_accent",
    }

    def __init__(self, *args, **kwargs):
        self._marker_seq = 0
        super().__init__(*args, **kwargs)

    def text(self, value: str, enter: bool = True) -> None:
        for part in re.split(r"([{}~\n])", value):
            if part == "\n":
                self.key("ret", 0.08, 15)
            elif part in self.EXTRA_SHIFTED:
                self.key("shift-" + self.EXTRA_SHIFTED[part], 0.035, 15)
            elif part:
                super().text(part, enter=False)
        if enter:
            self.key("ret", 0.2)

    def run_shell(
        self,
        command: str,
        timeout: float = 15.0,
        allow_unknown: bool = False,
    ) -> str:
        """Execute a synchronous shell command and return its exact captured output."""
        if len(command) >= 127:
            raise ValueError(f"Shell command exceeds INPUT_MAX (127): {command!r}")
        self._marker_seq += 1
        marker = f"SSH_DONE_{self._marker_seq}"
        offset = len(self.log())
        self.text(command, enter=True)
        self.text(f"echo {marker}", enter=True)
        self.wait_text(f"\n{marker}\n", seconds=timeout, start=offset)
        raw = self.log()[offset:]

        # Slice between the echoed command line and the echoed marker command line.
        echo_cmd = f"echo {marker}"
        end_idx = raw.rfind(echo_cmd)
        if end_idx != -1:
            line_start = raw.rfind("\n", 0, end_idx)
            body = raw[: line_start + 1 if line_start != -1 else end_idx]
        else:
            body = raw.split(f"\n{marker}\n", 1)[0]

        # Skip past any stray async serial lines and the echoed prompt line.
        lines = body.splitlines()
        for idx, ln in enumerate(lines):
            if ln.endswith("> " + command) or ln.strip() == command:
                lines = lines[idx + 1 :]
                break
        output = "\n".join(lines).strip()

        if not allow_unknown and "UNKNOWN COMMAND" in output.upper():
            raise AssertionError(f"Guest shell reported UNKNOWN COMMAND for `{command}`:\n{output}")
        self.assert_no_fault(f"shell `{command}`")
        return output

    def assert_no_fault(self, stage: str) -> None:
        log = self.log()
        for marker in FATAL_LOG_MARKERS:
            if marker in log:
                raise AssertionError(
                    f"Fatal kernel marker {marker!r} detected during {stage}:\n{log[-4000:]}"
                )


def ssh_env(askpass: Path, extra: dict[str, str] | None = None) -> dict[str, str]:
    env = os.environ.copy()
    env["SSH_ASKPASS"] = str(askpass)
    env["SSH_ASKPASS_REQUIRE"] = "force"
    env["DISPLAY"] = env.get("DISPLAY") or "vibeos:0"
    env.pop("SSH_AUTH_SOCK", None)
    if extra:
        env.update(extra)
    return env


def ssh_base_cmd(port: int, verbose: bool = False) -> list[str]:
    cmd = [
        SSH_BIN,
        "-F", "/dev/null",
        "-p", str(port),
        "-o", "StrictHostKeyChecking=no",
        "-o", "UserKnownHostsFile=/dev/null",
        "-o", "PreferredAuthentications=password",
        "-o", "PubkeyAuthentication=no",
        "-o", "KbdInteractiveAuthentication=no",
        "-o", "GSSAPIAuthentication=no",
        "-o", "NumberOfPasswordPrompts=1",
        "-o", "ConnectTimeout=20",
        "-o", "ControlMaster=no",
        "-o", "ControlPath=none",
    ]
    if verbose:
        cmd.append("-v")
    return cmd


def ssh_exec(
    port: int,
    user: str,
    askpass: Path,
    remote_cmd: str,
    timeout: float,
    verbose: bool = False,
) -> subprocess.CompletedProcess[str]:
    cmd = ssh_base_cmd(port, verbose=verbose) + [
        "-T",
        f"{user}@127.0.0.1",
        remote_cmd,
    ]
    return subprocess.run(
        cmd,
        stdin=subprocess.DEVNULL,
        capture_output=True,
        text=True,
        timeout=timeout,
        env=ssh_env(askpass),
    )


def ssh_interactive_pty(
    port: int,
    user: str,
    askpass: Path,
    timeout: float,
    verbose: bool = False,
) -> tuple[int, str]:
    """Drive a real interactive OpenSSH PTY shell session via pty.openpty()."""
    cmd = ssh_base_cmd(port, verbose=verbose) + [
        "-tt",
        f"{user}@127.0.0.1",
    ]
    master_fd, slave_fd = pty.openpty()
    proc: subprocess.Popen[bytes] | None = None
    chunks: list[bytes] = []

    def read_until(predicate, wait_s: float) -> str:
        deadline = time.monotonic() + wait_s
        while time.monotonic() < deadline:
            remaining = max(0.05, min(0.25, deadline - time.monotonic()))
            rlist, _, _ = select.select([master_fd], [], [], remaining)
            if rlist:
                try:
                    data = os.read(master_fd, 4096)
                except OSError as exc:
                    if exc.errno == errno.EIO:
                        break
                    raise
                if not data:
                    break
                chunks.append(data)
            text_now = strip_ansi(b"".join(chunks).decode("utf-8", errors="replace"))
            if predicate(text_now):
                return text_now
            if proc is not None and proc.poll() is not None:
                # Drain any remaining bytes buffered in PTY before returning.
                while True:
                    r2, _, _ = select.select([master_fd], [], [], 0.05)
                    if not r2:
                        break
                    try:
                        more = os.read(master_fd, 4096)
                    except OSError:
                        break
                    if not more:
                        break
                    chunks.append(more)
                break
        return strip_ansi(b"".join(chunks).decode("utf-8", errors="replace"))

    try:
        proc = subprocess.Popen(
            cmd,
            stdin=slave_fd,
            stdout=slave_fd,
            stderr=slave_fd,
            close_fds=True,
            start_new_session=True,
            env=ssh_env(askpass, {"TERM": "xterm"}),
        )
        os.close(slave_fd)
        slave_fd = -1

        # 1. Wait for interactive remote shell prompt.
        prompt_re = re.compile(r"(?:@vibeos>\s*|^[/>$#].*[>$#]\s*)$", re.MULTILINE)
        transcript = read_until(
            lambda t: bool(prompt_re.search(t)) or "@vibeos>" in t,
            wait_s=min(20.0, timeout),
        )
        if not (prompt_re.search(transcript) or "@vibeos>" in transcript):
            raise AssertionError(
                f"Interactive SSH PTY session did not present a shell prompt:\n{transcript!r}"
            )

        # 2. Send `echo ssh-pty-ok\n` and verify standalone executed output line.
        before_len = len(transcript)
        os.write(master_fd, b"echo ssh-pty-ok\n")

        def saw_executed_pty_output(text_now: str) -> bool:
            delta = text_now[before_len:]
            lines = [ln.strip() for ln in re.split(r"[\r\n]+", delta)]
            return "ssh-pty-ok" in lines

        transcript = read_until(saw_executed_pty_output, wait_s=min(15.0, timeout))
        if not saw_executed_pty_output(transcript):
            raise AssertionError(
                "Interactive SSH PTY did not output standalone `ssh-pty-ok` line "
                f"(echo-only is not accepted):\n{transcript!r}"
            )

        # Brief settle so the next prompt is printed cleanly before sending exit.
        read_until(
            lambda t: t.rstrip().endswith(">") or "@vibeos>" in t[before_len:],
            wait_s=2.0,
        )

        # 3. Send `exit\n` and verify clean remote disconnect.
        os.write(master_fd, b"exit\n")
        deadline = time.monotonic() + min(15.0, timeout)
        while time.monotonic() < deadline:
            rlist, _, _ = select.select([master_fd], [], [], 0.15)
            if rlist:
                try:
                    data = os.read(master_fd, 4096)
                except OSError as exc:
                    if exc.errno == errno.EIO:
                        break
                    raise
                if not data:
                    break
                chunks.append(data)
            if proc.poll() is not None:
                # Drain any trailing output.
                while True:
                    r2, _, _ = select.select([master_fd], [], [], 0.05)
                    if not r2:
                        break
                    try:
                        more = os.read(master_fd, 4096)
                    except OSError:
                        break
                    if not more:
                        break
                    chunks.append(more)
                break

        rc = proc.wait(timeout=5)
        full_transcript = strip_ansi(b"".join(chunks).decode("utf-8", errors="replace"))
        return rc, full_transcript
    finally:
        if slave_fd >= 0:
            try:
                os.close(slave_fd)
            except OSError:
                pass
        try:
            os.close(master_fd)
        except OSError:
            pass
        if proc is not None and proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


def is_sshd_running(status_output: str) -> bool:
    low = status_output.lower()
    if any(tok in low for tok in ("stopped", "not running", "inactive", "offline", "disabled")):
        return False
    return any(tok in low for tok in ("running", "listening", "active", "started", "online"))


def wait_for_guest_network(vm: SshVM, timeout: float = 20.0) -> str:
    """Wait until guest e1000 NIC acquires a DHCP IPv4 address."""
    deadline = time.monotonic() + timeout
    last_out = ""
    while time.monotonic() < deadline:
        last_out = vm.run_shell("net", timeout=10.0)
        if "Waiting for a DHCP address" not in last_out and re.search(
            r"\b\d{1,3}(?:\.\d{1,3}){3}\b", last_out
        ):
            return last_out
        time.sleep(0.8)
    raise AssertionError(f"Guest network failed to acquire DHCP address:\n{last_out}")


def parse_counter(text: str, key: str) -> int | None:
    """Extract an integer counter for `key` from key=val, key: val, or table formats."""
    patterns = (
        rf"\b{re.escape(key)}\s*[:=]\s*(\d+)\b",
        rf"\b{re.escape(key)}\s+(\d+)\b",
    )
    for pat in patterns:
        m = re.search(pat, text, re.IGNORECASE)
        if m:
            return int(m.group(1))
    return None


def parse_ssh_telemetry(*texts: str) -> dict[str, int]:
    """Parse ssh_connects, ssh_auth_ok, and ssh_auth_fail across telemetry outputs."""
    found: dict[str, int] = {}
    for key in ("ssh_connects", "ssh_auth_ok", "ssh_auth_fail"):
        for blob in texts:
            val = parse_counter(blob, key)
            if val is not None:
                found[key] = val
                break
    return found


def run_suite(args: argparse.Namespace) -> None:
    image_path = Path(args.image or args.image_pos or DEFAULT_IMAGE).resolve()
    if not image_path.is_file():
        raise SystemExit(f"ERROR: disk image not found: {image_path}")

    ssh_version = verify_openssh_client()
    output_dir = Path(args.output).resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    ssh_port = pick_free_port()

    step(
        f"Image={image_path} accel={args.accel} hostfwd=127.0.0.1:{ssh_port}->:22 "
        f"client={ssh_version}"
    )

    started = time.monotonic()
    results: dict[str, object] = {
        "image": str(image_path),
        "accel": args.accel,
        "memory_mib": args.memory,
        "ssh_port": ssh_port,
        "ssh_client": ssh_version,
        "tests": {},
    }

    with tempfile.TemporaryDirectory(prefix="vibe-ssh-") as tmp:
        tmp_dir = Path(tmp)
        disk = tmp_dir / "vibeos.img"
        shutil.copyfile(image_path, disk)

        askpass_ok = make_askpass_script(tmp_dir, "askpass-ok.sh", args.password)
        askpass_bad = make_askpass_script(tmp_dir, "askpass-bad.sh", "wrong-pass-999!")

        extra_args = [
            "-accel", args.accel,
            "-nic", f"user,model=e1000,hostfwd=tcp:127.0.0.1:{ssh_port}-:22",
        ]

        with SshVM(
            disk,
            output_dir,
            name="ssh",
            snapshot=False,
            memory=args.memory,
            qemu="qemu-system-x86_64",
            cpu="host" if args.accel == "kvm" else "max",
            extra_args=extra_args,
            login=True,
        ) as vm:
            step("Guest booted & logged in; checking network and sshd status")
            whoami_out = vm.run_shell("whoami")
            if args.user not in whoami_out:
                raise AssertionError(f"Expected logged-in user {args.user!r}, got:\n{whoami_out}")

            net_out = wait_for_guest_network(vm)
            if args.verbose:
                step(f"net: {net_out}")

            sshd_status = vm.run_shell("sshd status")
            if args.verbose:
                step(f"initial sshd status:\n{sshd_status}")
            if not is_sshd_running(sshd_status):
                step("sshd not auto-started; starting via `sshd start`")
                start_out = vm.run_shell("sshd start")
                if args.verbose:
                    step(f"sshd start:\n{start_out}")
                time.sleep(0.4)
                sshd_status = vm.run_shell("sshd status")
            if not is_sshd_running(sshd_status) or "22" not in sshd_status:
                raise AssertionError(
                    f"sshd is not listening on port 22:\n{sshd_status}\n"
                    f"Serial tail:\n{vm.log()[-2500:]}"
                )
            step("sshd confirmed listening on port 22")
            time.sleep(0.3)

            # Test 1: Wrong password rejected cleanly without crashing server.
            step("Test 1/5: Wrong password rejection")
            t1 = ssh_exec(
                ssh_port,
                args.user,
                askpass_bad,
                "echo should-not-run",
                timeout=args.timeout,
                verbose=args.verbose,
            )
            if t1.returncode == 0:
                raise AssertionError(
                    f"Test 1 FAILED: wrong password unexpectedly succeeded!\n"
                    f"stdout={t1.stdout!r}\nstderr={t1.stderr!r}"
                )
            if "should-not-run" in t1.stdout:
                raise AssertionError(
                    f"Test 1 FAILED: remote command executed despite wrong password!\n"
                    f"stdout={t1.stdout!r}"
                )
            err_low = t1.stderr.lower()
            if not any(
                tok in err_low
                for tok in ("permission denied", "authentication", "denied", "closed")
            ):
                raise AssertionError(
                    f"Test 1 FAILED: unexpected SSH error for wrong password (rc={t1.returncode}):\n"
                    f"stderr={t1.stderr!r}\nSerial tail:\n{vm.log()[-2500:]}"
                )
            vm.assert_no_fault("Test 1 (wrong password)")
            post_t1_status = vm.run_shell("sshd status")
            if not is_sshd_running(post_t1_status):
                raise AssertionError(
                    f"Test 1 FAILED: sshd crashed/stopped after wrong password:\n{post_t1_status}"
                )
            results["tests"]["wrong_password_rejected"] = {
                "pass": True,
                "returncode": t1.returncode,
            }
            time.sleep(0.45)

            # Test 2: Non-interactive exec `echo ssh-exec-ok`.
            step("Test 2/5: Non-interactive exec (`echo ssh-exec-ok`)")
            t2 = ssh_exec(
                ssh_port,
                args.user,
                askpass_ok,
                "echo ssh-exec-ok",
                timeout=args.timeout,
                verbose=args.verbose,
            )
            if t2.returncode != 0:
                raise AssertionError(
                    f"Test 2 FAILED: ssh exec returned {t2.returncode}\n"
                    f"stdout={t2.stdout!r}\nstderr={t2.stderr!r}\n"
                    f"Serial tail:\n{vm.log()[-2500:]}"
                )
            t2_lines = [ln.strip() for ln in t2.stdout.splitlines() if ln.strip()]
            if "ssh-exec-ok" not in t2_lines:
                raise AssertionError(
                    f"Test 2 FAILED: expected exact `ssh-exec-ok` in stdout, got:\n"
                    f"stdout={t2.stdout!r}\nstderr={t2.stderr!r}"
                )
            vm.assert_no_fault("Test 2 (exec echo)")
            results["tests"]["exec_echo"] = {
                "pass": True,
                "stdout": t2.stdout.strip(),
            }
            time.sleep(0.45)

            # Test 3: Multi-command exec (`uname; ls /bin; cat /proc/telemetry`).
            step("Test 3/5: Multi-command exec (`uname; ls /bin; cat /proc/telemetry`)")
            t3 = ssh_exec(
                ssh_port,
                args.user,
                askpass_ok,
                "uname; ls /bin; cat /proc/telemetry",
                timeout=args.timeout,
                verbose=args.verbose,
            )
            if t3.returncode != 0:
                raise AssertionError(
                    f"Test 3 FAILED: multi-command ssh exec returned {t3.returncode}\n"
                    f"stdout={t3.stdout!r}\nstderr={t3.stderr!r}\n"
                    f"Serial tail:\n{vm.log()[-2500:]}"
                )
            if "VibeOS" not in t3.stdout:
                raise AssertionError(
                    f"Test 3 FAILED: `uname` output missing 'VibeOS':\n{t3.stdout!r}"
                )
            expected_bins = ("wc", "probe", "file", "calc", "grep", "sort", "sysdiag", "vibemixer")
            matched_bins = [b for b in expected_bins if re.search(rf"\b{b}\b", t3.stdout)]
            if len(matched_bins) < 2:
                raise AssertionError(
                    f"Test 3 FAILED: `ls /bin` did not list expected VibeOS binaries "
                    f"(matched={matched_bins}):\n{t3.stdout!r}"
                )
            if "NOT FOUND" in t3.stdout.upper() or "UNKNOWN COMMAND" in t3.stdout.upper():
                raise AssertionError(
                    f"Test 3 FAILED: error reported during multi-command exec:\n{t3.stdout!r}"
                )
            if not (
                "ssh_connects" in t3.stdout
                or "uptime_ms" in t3.stdout
                or re.search(r"^\w+=\d+", t3.stdout, re.MULTILINE)
            ):
                raise AssertionError(
                    f"Test 3 FAILED: `cat /proc/telemetry` missing telemetry counters:\n{t3.stdout!r}"
                )
            vm.assert_no_fault("Test 3 (multi-command exec)")
            results["tests"]["exec_vibeos_commands"] = {
                "pass": True,
                "matched_bins": matched_bins,
                "stdout_bytes": len(t3.stdout),
            }
            time.sleep(0.45)

            # Test 4: Interactive PTY shell session.
            step("Test 4/5: Interactive PTY shell session (`echo ssh-pty-ok`, `exit`)")
            pty_rc, pty_transcript = ssh_interactive_pty(
                ssh_port,
                args.user,
                askpass_ok,
                timeout=args.timeout,
                verbose=args.verbose,
            )
            if pty_rc != 0:
                raise AssertionError(
                    f"Test 4 FAILED: interactive PTY ssh exited with code {pty_rc}\n"
                    f"transcript={pty_transcript!r}\nSerial tail:\n{vm.log()[-2500:]}"
                )
            vm.assert_no_fault("Test 4 (interactive PTY)")
            results["tests"]["interactive_pty"] = {
                "pass": True,
                "returncode": pty_rc,
                "transcript_bytes": len(pty_transcript),
            }
            time.sleep(0.5)

            # Test 5: Serial log fault check & telemetry counters.
            step("Test 5/5: Telemetry counters and kernel fault audit")
            telem_cmd_out = vm.run_shell("telemetry")
            proc_telem_out = vm.run_shell("cat /proc/telemetry")
            final_sshd_status = vm.run_shell("sshd status")
            vm.screenshot("ssh-verified")

            counters = parse_ssh_telemetry(proc_telem_out, telem_cmd_out)
            missing_keys = [
                k for k in ("ssh_connects", "ssh_auth_ok", "ssh_auth_fail") if k not in counters
            ]
            if missing_keys:
                raise AssertionError(
                    f"Test 5 FAILED: telemetry missing SSH keys {missing_keys}.\n"
                    f"`telemetry`:\n{telem_cmd_out}\n\n"
                    f"`cat /proc/telemetry`:\n{proc_telem_out}\n\n"
                    f"`sshd status`:\n{final_sshd_status}"
                )
            if (
                counters["ssh_connects"] < 3
                or counters["ssh_auth_ok"] < 3
                or counters["ssh_auth_fail"] < 1
            ):
                raise AssertionError(
                    f"Test 5 FAILED: SSH telemetry thresholds not met: {counters} "
                    f"(required ssh_connects>=3, ssh_auth_ok>=3, ssh_auth_fail>=1).\n"
                    f"`telemetry`:\n{telem_cmd_out}\n\n`cat /proc/telemetry`:\n{proc_telem_out}"
                )

            vm.assert_no_fault("Test 5 (final audit)")
            results["tests"]["telemetry_and_fault_audit"] = {
                "pass": True,
                "counters": counters,
            }

    elapsed = round(time.monotonic() - started, 1)
    results["status"] = "PASS"
    results["elapsed_seconds"] = elapsed
    results["output"] = str(output_dir)
    (output_dir / "result.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")

    c = results["tests"]["telemetry_and_fault_audit"]["counters"]
    print(
        f"PASS ({args.accel}, {elapsed}s): Real OpenSSH client -> VibeOS sshd "
        f"(port {ssh_port}->22): wrong-password rejected, exec echo, multi-cmd exec, "
        f"interactive PTY shell, zero faults, telemetry={c}; evidence: {output_dir}"
    )


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument(
        "--image",
        default=None,
        help=f"path to VibeOS raw disk image (default: {DEFAULT_IMAGE}; never modified)",
    )
    parser.add_argument(
        "image_pos",
        nargs="?",
        default=None,
        help="optional positional path to VibeOS disk image (same as --image)",
    )
    parser.add_argument(
        "--output",
        default=DEFAULT_OUTPUT,
        help=f"directory for serial logs, screenshots, and result.json (default: {DEFAULT_OUTPUT})",
    )
    parser.add_argument(
        "--accel",
        choices=("kvm", "tcg"),
        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg",
        help="QEMU accelerator (defaults to kvm when /dev/kvm is accessible, else tcg)",
    )
    parser.add_argument(
        "--memory",
        type=int,
        default=DEFAULT_MEMORY_MIB,
        help=f"guest RAM in MiB (default: {DEFAULT_MEMORY_MIB})",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=DEFAULT_TIMEOUT_S,
        help=f"per-SSH command timeout in seconds (default: {DEFAULT_TIMEOUT_S})",
    )
    parser.add_argument(
        "--user",
        default="testuser",
        help="guest account username created by test_login() (default: testuser)",
    )
    parser.add_argument(
        "--password",
        default="vibetest1",
        help="guest account password created by test_login() (default: vibetest1)",
    )
    parser.add_argument(
        "--verbose",
        action="store_true",
        help="enable OpenSSH -v output and print guest command responses",
    )
    return parser


def main() -> None:
    parser = build_parser()
    args = parser.parse_args()
    run_suite(args)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(130)
