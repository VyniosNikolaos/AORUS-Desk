#!/usr/bin/python3 -IBS
# SPDX-License-Identifier: GPL-3.0-only
"""Local pacman hook. Only registered, changed bundle readers can be upgraded."""
import os
from pathlib import Path
import runpy
import fcntl
import json
import sys

BASE=Path("/usr/lib/aorus-desk-management")


def upgrade(m,state,version):
    errors=0
    for path in sorted(state.glob("aorus-desk-*.service.json")):
        try:
            m["trusted"](path)
            old=json.loads(path.read_bytes())
            key,uid=old["key"],old["uid"]
            if key not in m["FILES"] or type(uid)!=int or uid<=0:raise ValueError
            instance=m["Manager"](uid)
            if path.name!=instance.scan["unit"](key,uid)+".json":raise ValueError
            if version!=instance.scan["VERSION"]:raise ValueError
            if not instance.scan["needs_update"](old,instance.release(key)):continue
            result=instance.batch("update",[key])[key]
            print(key,result["message"])
            errors+=int(not result["ok"])
        except (ValueError,OSError,TypeError,KeyError):
            print("Reader upgrade deferred. Check Components.")
            errors+=1
    return int(bool(errors))


if __name__=="__main__":
    if os.geteuid()!=0 or len(sys.argv)!=1 or Path(__file__).resolve()!=BASE/"upgrade":sys.exit(1)
    m=runpy.run_path(str(BASE/"manage"))
    state=m["STATE"]
    if not state.exists():sys.exit(0)
    m["trusted"](state,True)
    with (state/".lock").open("a") as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        sys.exit(upgrade(m,state,runpy.run_path(str(BASE/"components.py"))["VERSION"]))
