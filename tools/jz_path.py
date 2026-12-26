#!/usr/bin/env python3
"""Pathfind a JJ1 level (runtime solidity semantics) and emit an
opera-test-harness input script that walks Jazz from the spawn to an
exit sign — optionally touring the level's gem spots first.

Movement model (matches src/player.c tuning at ~4 px/f with the
input debounce):
  walk   one tile left/right on standing ground
  jump   up to 6 tiles up combined with up to 3 across
  hop    flat 2-3 tile floor gaps
  fall   off a ledge, landing on the first standing tile below

Usage:
  jz_path.py <flat-level-index> nearest [out.inputs]
  jz_path.py <flat-level-index> gems [out.inputs]   # gem tour + exit
  jz_path.py <flat-level-index> <exit-ordinal> [out.inputs]
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import jz_convert as C

LW = 256
LH = 64


def solidity(lv):
    grid = lv.grid_tile
    mask = lv.mask_data

    def solid_px(px, py):
        col, row = px >> 5, py >> 5
        if px < 0 or py < 0 or col >= LW or row >= LH:
            return 1
        tile = grid[row * LW + col]
        if tile == 0:
            return 0
        bits = mask[(tile << 3) + ((py >> 2) & 7)]
        return (bits >> ((px >> 2) & 7)) & 1

    def solid_tile(x, y):
        if x < 0 or x >= LW or y < 0 or y >= LH:
            return 1
        return any(solid_px(x * 32 + dx, y * 32 + dy)
                   for dx in (4, 12, 20, 28) for dy in (4, 12, 20, 28))

    return solid_tile


def standing(solid, x, y):
    """Jazz fits and can stand: floor below, body and head clear."""
    return (not solid(x, y) and not solid(x, y - 1)
            and solid(x, y + 1))


def exits(lv):
    out = []
    for i, v in enumerate(lv.grid_event):
        if v and v < len(lv.events) and lv.events[v].movement == 26:
            out.append((i % LW, i // LW))
    return out


def successors(solid, x, y):
    """Standing tiles reachable in one move from (x, y)."""
    succ = []
    for dx in (-1, 1):
        # walk
        if standing(solid, x + dx, y):
            succ.append((x + dx, y))
        # flat hop over a 1-2 tile floor gap
        for gx in (2, 3):
            if standing(solid, x + dx * gx, y) \
                    and not solid(x + dx, y) \
                    and not solid(x + dx, y - 1):
                succ.append((x + dx * gx, y))
        # jump up (A held climbs ~20 tiles; model up to 6 up,
        # up to 3 across)
        for dy in range(1, 7):
            for jx in (-3, -2, -1, 1, 2, 3):
                tx, ty = x + jx, y - dy
                if not standing(solid, tx, ty):
                    continue
                if (tx, ty) in succ:
                    continue
                if all(not solid(tx, yy) for yy in range(ty, y)):
                    succ.append((tx, ty))
        # walk off the ledge and fall to the first standing tile
        if not solid(x + dx, y):
            yy = y
            while yy < LH - 1:
                yy += 1
                if standing(solid, x + dx, yy):
                    succ.append((x + dx, yy))
                    break
    return succ


def bfs(solid, start, goal):
    from collections import deque
    q = deque([start])
    prev = {start: None}
    while q:
        cur = q.popleft()
        if cur == goal:
            break
        for nxt in successors(solid, *cur):
            if nxt not in prev:
                prev[nxt] = cur
                q.append(nxt)
    if goal not in prev:
        return None
    path = []
    node = goal
    while node:
        path.append(node)
        node = prev[node]
    return path[::-1]


def spath(solid, a, b):
    """One BFS leg; None when unreachable."""
    from collections import deque
    q = deque([a])
    prev = {a: None}
    while q:
        cur = q.popleft()
        if cur == b:
            break
        for nxt in successors(solid, *cur):
            if nxt not in prev:
                prev[nxt] = cur
                q.append(nxt)
    if b not in prev:
        return None
    path = []
    node = b
    while node:
        path.append(node)
        node = prev[node]
    return path[::-1]


def gem_spots(lv, solid):
    """Standing tiles carrying any static point event (the level's
    collectibles; movers need interception and are skipped)."""
    out = []
    for i, v in enumerate(lv.grid_event):
        if v and v < len(lv.events):
            ev = lv.events[v]
            if ev.points > 0 and ev.movement == 0:
                x, y = i % LW, i // LW
                if standing(solid, x, y):
                    out.append((x, y))
    return out


def tour(solid, start, gems, goal, cap=520):
    """Greedy nearest-gem tour, then the exit."""
    remaining = set(gems)
    cur = start
    full = [start]
    while remaining and len(full) < cap:
        nearest = min(remaining,
                      key=lambda g: abs(g[0] - cur[0]) + abs(g[1] - cur[1]))
        leg = spath(solid, cur, nearest)
        if leg is None:
            remaining.discard(nearest)
            continue
        full += leg[1:]
        remaining.discard(nearest)
        cur = nearest
    leg = spath(solid, cur, goal)
    if leg:
        full += leg[1:]
    out = [full[0]]
    for t in full[1:]:
        if t != out[-1]:
            out.append(t)
    return out


def emit(path, out_path, t0=8400):
    """Convert the tile path into hold/pulse input lines."""
    lines = []
    t = t0
    for (x0, y0), (x1, y1) in zip(path, path[1:]):
        dx = x1 - x0
        dy = y1 - y0
        if dx == 0:
            continue                      # vertical: handled in passing
        if dy < 0 or abs(dx) >= 2:        # jump up or hop a gap
            lines.append(f"{t}F+10F=A")
        d = "RIGHT" if dx > 0 else "LEFT"
        hold = max(12, abs(dx) * 10)
        lines.append(f"{t}F+{hold}F={d}")
        t += hold + 6
    lines.append(f"{t}F+4F=RIGHT")
    with open(out_path, 'w') as f:
        f.write("\n".join(lines) + "\n")
    return len(lines), t


def main():
    idx = int(sys.argv[1])
    which = sys.argv[2]
    out = sys.argv[3] if len(sys.argv) > 3 else 'build/jzpath.inputs'
    lv = C.discover_levels()[idx]['lv']
    solid = solidity(lv)
    sx, sy = lv.start_x, lv.start_y
    if which not in ('gems', 'nearest'):
        ex, ey = exits(lv)[int(which)]
    else:
        ex, ey = min(exits(lv), key=lambda e: abs(e[0] - sx) + abs(e[1] - sy))

    start = None
    for dy in range(0, LH - sy - 1):
        if standing(solid, sx, sy + dy):
            start = (sx, sy + dy)
            break
    goal = (ex, ey) if standing(solid, ex, ey) else (ex, ey - 1)
    if not standing(solid, *goal):
        goal = (ex, ey + 1)
    print('start', start, 'goal', goal)

    if which == 'gems':
        spots = gem_spots(lv, solid)
        print('gem spots:', len(spots))
        path = tour(solid, start, spots, goal)
    else:
        path = bfs(solid, start, goal)
    if path is None:
        raise SystemExit('no path')
    print('path', len(path), 'tiles:', path[:12], '...')
    n, tend = emit(path, out)
    print(f'{n} input lines, last frame {tend}, wrote {out}')


if __name__ == '__main__':
    main()
