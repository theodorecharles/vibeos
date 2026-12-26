"""Exercise LibJS evaluation through the protected worker's real display records."""
from pathlib import Path
import struct
import subprocess
import sys

runner = Path(sys.argv[1])


def render(source, *clicks):
    proc = subprocess.run([runner, "https://example.org/", "840", "1", *map(str, clicks)],
                          input=source.encode(), capture_output=True, timeout=4, check=True)
    raw = proc.stdout
    assert raw.startswith(b"VBL1")
    title_length, = struct.unpack_from("<I", raw, 4)
    pos = 8 + title_length
    text = []
    actions = []
    colors = []
    while pos < len(raw):
        kind, flags, font, radius, x, y, width, height, fg, bg, link, field, action, size = struct.unpack_from(
            "<4B4iIIHHII", raw, pos)
        pos += 40
        if action:
            actions.append(action)
        if kind == 2:
            text.append(raw[pos:pos+size].decode())
            colors.append(fg)
        pos += size
    assert pos == len(raw)
    return " ".join(text), actions, colors, raw[8:8+title_length].decode()


def check(script, target, html="<p id=x>initial</p>"):
    result = render(html + "<script>" + script + "</script>")
    assert target in result[0], (script, result)
    return result


def click(script, html, expected):
    page = html + "<script>" + script + "</script>"
    first = render(page)
    assert first[1], first
    result = render(page, *([first[1][0]]*4))
    assert expected in result[0], (first, result)


check("document.querySelector('p').textContent='x'+6*7;", "x42")
check("document.getElementById('x').textContent='x'+6*7;", "x42")
check("const x=document.getElementById('x');x.innerText='answer '+ f(6,7);function f(a,b){return a*b}", "answer 42")
check("let n=0;for(let i=0;i<10;i++) n+=i;document.querySelector('#x').textContent=n", "45")
styled = check("let x=document.getElementById('x');x.style.textTransform='uppercase';x.style.color='#146abc'", "INITIAL")
assert 0x146abc in styled[2], styled
check("const x=document.querySelector('#x');let c=0;while(c<10){++c} x.textContent=`result ${c}`", "result 10")
check("const x=document.querySelector('#x'); const a=n=>n+2; x.textContent=a(40)", "42")
check("const x=document.getElementById('x');document.addEventListener('DOMContentLoaded',function(){x.textContent='load'});", "load")
assert check("document.title='Updated';", "initial")[3] == "Updated"
check("var d=document.createElement('div'); d.textContent='hello'; document.body.appendChild(d);", "hello")
check("document.write('<b>answer ',6*7,'</b>')", "answer 42")
check("let x=document.querySelector('p');x.innerHTML='<b id=y>one &amp; two</b>';document.querySelector('#y').textContent+='!'", "one & two!")
inert = check("""document.querySelector('p').innerHTML='<strong>ok</strong><script>document.body.textContent="oops"<'+ '/script>'""", "ok")
assert "oops" not in inert[0], inert
malformed = render("""<p id=x>initial</p><button onclick="}); document.getElementById('x').textContent='bad'; (function(){">Click</button>""")
assert "initial" in malformed[0] and not malformed[1], malformed
check("let one=0;function change(){one=42} change(); document.querySelector('p').textContent=one", "42")
check("const state={hits:1, add(n){this.hits+=n}}; state.add(41);document.querySelector('p').textContent=state.hits", "42")
check("let n=42; const obj={n};document.querySelector('p').textContent=obj.n", "42")
check("const a=[2,3];a.push(4);a[0]=1;document.querySelector('p').textContent=a.filter(x=>x>1).map(n=>n*2).join('-')", "6-8")
check("let sum=0;for (const n of [10,15,17]) { sum+=n; }document.querySelector('p').textContent=sum", "42")
check("document.querySelectorAll('p').forEach((el,i)=>el.textContent='row'+(i+1));", "row1 row2", "<p>old</p><p>old</p>")
check("let tags=[];for(const node of document.querySelectorAll('.entry')){tags.push(node.id)}document.querySelector('p').textContent=tags.join('/')", "a/b", "<p></p><div class=entry id=a></div><div class=entry id=b></div>")
hidden = check("document.querySelector('p').classList.add('hide')", "pass", "<style>.hide{display:none}</style><p>old</p>pass")
assert "old" not in hidden[0], hidden
check("for(;;){}", "initial")
check("function f(){ f() } f();", "initial")
check("let s='x';while(s.length<16384){s+=s}const a=[];for(let i=0;i<200;i++){a.push(s+'')}document.body.textContent='overrun'", "initial")
check("const a=[];a.push(a);const b={};b.self=b;document.querySelector('p').textContent=a===a[0]&&b.self===b", "true")
check("let field=document.querySelector('input');field.value='42';document.querySelector('p').textContent=field.value", "42", "<input><p>initial</p>")
check("document.body.textContent='after error'", "after error", "<script>let broken = ;</script>")
check("document.querySelector('p').textContent+=1", "ok1", "<p>ok</p><script type='application/json'>document.body.textContent='bad'</script>")
check("var x=1; if(x===1) document.getElementById('x').textContent='yes'", "yes")
check("var x=1;var y=x===1?'yes':'no'; document.getElementById('x').textContent=y", "yes")
click("var clicks=0;", """<button onclick="clicks=clicks+1;document.getElementById('reply').textContent='Times clicked: '+clicks;">Click</button><p id=reply>pending</p>""","Times clicked: 4")
click("let n=0;document.querySelector('button').addEventListener('click',e=>{document.getElementById('out').innerText='Count '+(++n)})",'<button>Click</button><p id=out>initial</p>', "Count 4")
click("const el=document.getElementById('x'); var n=1;el.onclick=function(){this.textContent='n='+(n*=2)};",'<p id=x>Click</p>',"n=16")
print("PASS bounded JS evaluation, DOM updates, script callbacks, event replay, CSS and loop limits")
