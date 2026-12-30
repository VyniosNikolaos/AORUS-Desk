# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the actual session pipe with an accelerated clock and memory backend."""
import subprocess
import sys
import select


def policy(p,e,hint,cap=2200,slot=0):
    return str(slot)+"".join(f" {cap if i in (2,3,14,15) else p if i<16 else e} {hint}" for i in range(32))


original = policy(5600,4100,2)
comfort = policy(3200,2600,1)
sprint = policy(5000,4100,2,slot=3)


def receive(expected):
    assert select.select([proc.stdout],[],[],4)[0]
    value=proc.stdout.readline().decode().strip()
    assert value==expected,(value,expected)


def submit(data):
    proc.stdin.write((data+"\n").encode())
    proc.stdin.flush()


for mode in ('timer','stop','disconnect','AC changed','limits changed','malformed'):
    with subprocess.Popen([sys.argv[1],"simulate"],bufsize=0,stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE,stderr=subprocess.PIPE) as proc:
        receive("READY")
        prefix="1 "+original+"|"
        if mode=='AC changed':
            prefix="0 "+original+"|"
        if mode=='limits changed':
            prefix="1 "+comfort+"|"
        submit(prefix+"0 "+("invalid" if mode=='malformed' else "1"+comfort[1:]))
        if mode in ('AC changed','limits changed','malformed'):
            assert proc.wait(timeout=4)==1
            assert b'memory writes 0' in proc.stderr.read()
            continue
        receive("ACTIVE 1 0")
        if mode=='timer':
            submit("1 "+comfort+"|1 "+sprint)
            receive("ACTIVE 3 1060")
            receive("RETURN 1")
        if mode=='disconnect':
            proc.stdin.close()
        else:
            submit("STOP")
        receive("RESTORED")
        assert proc.wait(timeout=4)==0
print("Session pipe passed. Timed return, explicit stop, disconnect, stale AC, stale limits, malformed request.")
