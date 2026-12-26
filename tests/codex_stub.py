#!/usr/bin/env python3
"""Offline app-server fixture for VibeOS integration tests. Uses no account."""
import json
import os
from pathlib import Path
import stat
import sys
import time


def read(method):
    command = json.loads(sys.stdin.readline())
    assert command["method"] == method
    return command["params"]


def emit(**message):
    print(json.dumps(message), flush=True)


def main():
    assert sys.argv[1:3] == ["app-server", "--stdio"]
    for feature in ("hooks", "plugins", "apps", "shell_tool", "computer_use", "browser_use"):
        assert feature in sys.argv
    assert stat.S_IMODE(Path.cwd().stat().st_mode) == 0o500
    assert not list(Path.cwd().iterdir())
    assert read("initialize")["capabilities"]["experimentalApi"]
    emit(id=1, result={})
    read("initialized")
    cfg = read("thread/start")
    assert cfg["ephemeral"] and cfg["isolatedDynamicTools"]
    assert cfg["cwd"] == str(Path.cwd())
    assert cfg["dynamicTools"] == cfg["environments"] == []
    assert cfg["approvalPolicy"] == "never" and cfg["sandbox"] == "read-only"
    assert cfg["modelProvider"] == "openai"
    result = dict(approvalPolicy="never", cwd=cfg["cwd"], modelProvider="openai",
                  thread=dict(id="thread", ephemeral=True, environments=[]),
                  sandbox=dict(type="readOnly", networkAccess=False),
                  instructionSources=[], isolatedDynamicTools=True)
    if os.getenv("STUB_NO_ISOLATION"):
        result.pop("isolatedDynamicTools")
        emit(id=2, result=result)
        if sys.stdin.readline():
            Path(os.environ["STUB_NO_ISOLATION"]).touch()
        return
    emit(id=2, result=result)
    turn = read("turn/start")
    assert turn["environments"] == [] and turn["threadId"] == "thread"
    text = turn["input"][0]["text"]
    if os.getenv("STUB_LOG"):
        with open(os.environ["STUB_LOG"], "a") as log:
            print(json.dumps(text), file=log)
    emit(id=3, result={"turn": {"id": "turn"}})
    if text == "hang":
        if os.getenv("STUB_PID"):
            Path(os.environ["STUB_PID"]).write_text(str(os.getpid()))
        time.sleep(30)
    if text == "fail":
        print("PRIVATE_DIAGNOSTIC", file=sys.stderr)
        emit(method="turn/completed", params={"threadId": "thread",
             "turn": {"id": "turn", "status": "failed", "error": "PRIVATE_DIAGNOSTIC"}})
        return
    if text == "approval":
        emit(id=5, method="item/commandExecution/requestApproval", params={})
        return
    instructions = cfg["developerInstructions"]
    if "VibeOS C program" in instructions:
        assert "color(0x" in instructions and "circle(x,y,r)" in instructions
        if text == "wrong language":
            reply = "fn main() {}"
        elif text == "canvas":
            reply = ("int main(void) { canvas(); while (key() != 'q') { "
                     "color(0xffc040); circle(320, 180, 40); show(); vibe_sleep(16); } return 0; }")
        else:
            reply = '```c\nint main(void) { puts("Hello from VibeOS!"); return 0; }\n```'
    elif "Vibe 0.1 program" in instructions:
        assert "Buffer::new" in instructions and "circle(x,y,r,color)" in instructions
        if text == "wrong language":
            reply = "int main(void) { return 0; }"
        elif text == "canvas":
            reply = ("fn main() { canvas(); while key() != 'q' { clear(0x102030); "
                     "circle(320, 180, 40, 0xffc040); show(); sleep(16); } }")
        else:
            reply = '```vibe\nfn main() { println!("Hello from Vibe!"); }\n```'
    elif text == "long":
        reply = "a" * 64 + "é" * 8
    elif text == "oversized":
        reply = "b" * 16385
    elif text == "controls":
        reply = "Hello\x1b\x00\r\nworld!"
    else:
        reply = "VibeOS bridge online"
    for phase, content in (("commentary", "PRIVATE_NOTE"), ("final_answer", reply)):
        emit(method="item/completed", params={"threadId": "thread", "turnId": "turn",
             "item": {"type": "agentMessage", "text": content, "phase": phase}})
    emit(method="turn/completed", params={"threadId": "thread",
         "turn": {"id": "turn", "status": "completed"}})


if __name__ == "__main__":
    main()
