# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the cap service on temporary policy files only."""
import pathlib
import shlex
import subprocess
import tempfile

unit=(pathlib.Path(__file__).resolve().parents[1]/'aorus-base-cap.service').read_text()
line=[s for s in unit.replace('\\\n',' ').splitlines() if s.startswith('ExecStart=:')][0]
cmd=shlex.split(line.removeprefix('ExecStart=:'))
assert cmd[:2]==['/usr/bin/sh','-ec'] and len(cmd)==3
with tempfile.TemporaryDirectory() as d:
 root=pathlib.Path(d)
 (root/'online').write_text('0-31\n')
 targets=(2,3,14,15)
 p=root/'cpufreq'
 p.mkdir()
 for i in range(32):
  folder=p/f'policy{i}'
  folder.mkdir()
  topology=root/f'cpu{i}'/'topology'
  topology.mkdir(parents=True)
  (topology/'thread_siblings_list').write_text(f'{i&~1}-{i|1}\n')
  for name,value in [('affected_cpus',i),('base_frequency',2200000),
                     ('cpuinfo_max_freq',5800000 if i in targets else 5600000),
                     ('scaling_driver','intel_pstate'),('scaling_max_freq',2000000 if i==3 else 2300000)]:
   (folder/name).write_text(str(value)+'\n')
 original='cd /sys/devices/system/cpu/cpufreq;'
 if not cmd[-1].startswith(original):
  raise RuntimeError("Unknown CPU policy directory")
 cmd[-1]='cd "$1";'+cmd[-1][len(original):]
 if '/sys/' in cmd[-1]:
  raise RuntimeError("Expected fixture paths only")
 cmd.extend(['cap-fixture', str(p)])
 for path,bad in [(p/'policy15/affected_cpus','12'),(p/'policy15/cpuinfo_max_freq','5600000'),
                  (root/'cpu14/topology/thread_siblings_list','14'),(root/'online','0-23')]:
  saved=path.read_text()
  path.write_text(bad+'\n')
  assert subprocess.run(cmd).returncode!=0
  assert (p/'policy2/scaling_max_freq').read_text()=='2300000\n'
  path.write_text(saved)
 subprocess.run(cmd,check=True)
 subprocess.run(cmd,check=True)
 for i in range(32):
  assert int((p/f'policy{i}/scaling_max_freq').read_text())==(2000000 if i==3 else 2200000 if i in targets else 2300000)
 print('Cap fixture passed. Invalid topology rejected. Stricter limits retained.')
