"""Shortest jal call path: python tools/path.py func_FROM func_TO"""
import pickle, re, sys, os
from collections import deque
F = pickle.load(open(os.path.join(os.path.dirname(__file__), 'asmidx.pkl'), 'rb'))
def calls(n):
    for a, i in F.get(n, []):
        m = re.match(r'jal\s+0x([0-9A-F]+)', i)
        if m: yield 'func_' + m.group(1)
src, dst = sys.argv[1], sys.argv[2]
prev = {src: None}; q = deque([src])
while q:
    n = q.popleft()
    if n == dst: break
    for c in calls(n):
        if c not in prev: prev[c] = n; q.append(c)
if dst not in prev: print('no path')
else:
    p = [dst]
    while prev[p[-1]]: p.append(prev[p[-1]])
    print(' -> '.join(reversed(p)))
