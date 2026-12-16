"""Minimal two-layer grid router for the carrier board (own code, A* on a 0.2 mm grid).

Obstacles are other nets' pads, tracks and vias, inflated by clearance + half the track width.
Bottom layer is penalised so it stays mostly a GND pour. GND pads are not routed as a net:
SMD GND pads get a short stub to a via into the pour; through-hole GND pads join the pour directly.
"""
import heapq, math
import numpy as np
import pcbnew

mm = pcbnew.FromMM
RES = 0.2
VIA_D, VIA_DRILL = 0.6, 0.3
EDGE_CLEAR = 0.35
COST_LAYER = (1.0, 2.5)   # top, bottom
COST_VIA = 12.0


class Router:
    def __init__(self, board, W, H, clear, keepouts):
        self.b = board
        self.W, self.H, self.clear = W, H, clear
        self.nx, self.ny = int(round(W / RES)) + 1, int(round(H / RES)) + 1
        self.xs = np.arange(self.nx) * RES
        self.ys = np.arange(self.ny) * RES
        self.keepouts = keepouts
        # copper shapes: (layer_mask(bitset 1=top 2=bottom), net, kind, params)
        self.shapes = []
        for fp in board.GetFootprints():
            for p in fp.Pads():
                bb = p.GetBoundingBox()
                x0, y0 = pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop())
                x1, y1 = pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom())
                lm = 3 if p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH else 1
                self.shapes.append((lm, p.GetNetname(), "rect", (x0, y0, x1, y1)))
        self.tracks = []   # (net, layer, x1,y1,x2,y2,w)
        self.stubbed = set()

    # ---- rasterisation helpers ----
    def _dist_rect(self, x0, y0, x1, y1, X, Y):
        dx = np.maximum(np.maximum(x0 - X, 0), X - x1)
        dy = np.maximum(np.maximum(y0 - Y, 0), Y - y1)
        return np.hypot(dx, dy)

    def _dist_seg(self, ax, ay, bx, by, X, Y):
        vx, vy = bx - ax, by - ay
        L2 = vx * vx + vy * vy
        if L2 == 0:
            return np.hypot(X - ax, Y - ay)
        t = np.clip(((X - ax) * vx + (Y - ay) * vy) / L2, 0, 1)
        return np.hypot(X - (ax + t * vx), Y - (ay + t * vy))

    def blocked(self, net, half):
        """Boolean masks [2, ny, nx]: True where a track of half-width `half` on `net` cannot go."""
        m = np.zeros((2, self.ny, self.nx), bool)
        X, Y = np.meshgrid(self.xs, self.ys)
        r = half + EDGE_CLEAR
        edge = (X < r) | (Y < r) | (X > self.W - r) | (Y > self.H - r)
        m[0] |= edge; m[1] |= edge
        for (x0, y0, x1, y1) in self.keepouts:
            ko = self._dist_rect(x0, y0, x1, y1, X, Y) < half + self.clear
            m[0] |= ko; m[1] |= ko
        inf = half + self.clear + 0.03
        for lm, n, kind, (x0, y0, x1, y1) in self.shapes:
            if n == net and n != "":
                continue
            i0, i1 = max(0, int((y0 - inf) / RES) - 1), min(self.ny, int((y1 + inf) / RES) + 2)
            j0, j1 = max(0, int((x0 - inf) / RES) - 1), min(self.nx, int((x1 + inf) / RES) + 2)
            d = self._dist_rect(x0, y0, x1, y1, X[i0:i1, j0:j1], Y[i0:i1, j0:j1]) < inf
            if lm & 1: m[0, i0:i1, j0:j1] |= d
            if lm & 2: m[1, i0:i1, j0:j1] |= d
        for n, layer, ax, ay, bx, by, w in self.tracks:
            if n == net:
                continue
            rr = half + self.clear + w / 2 + 0.03
            i0, i1 = max(0, int((min(ay, by) - rr) / RES) - 1), min(self.ny, int((max(ay, by) + rr) / RES) + 2)
            j0, j1 = max(0, int((min(ax, bx) - rr) / RES) - 1), min(self.nx, int((max(ax, bx) + rr) / RES) + 2)
            d = self._dist_seg(ax, ay, bx, by, X[i0:i1, j0:j1], Y[i0:i1, j0:j1]) < rr
            if layer == "via":
                m[0, i0:i1, j0:j1] |= d; m[1, i0:i1, j0:j1] |= d
            else:
                m[layer, i0:i1, j0:j1] |= d
        return m

    def cells_in(self, x0, y0, x1, y1, shrink=0.15):
        out = []
        for i in range(int(math.ceil((y0 + shrink) / RES)), int((y1 - shrink) / RES) + 1):
            for j in range(int(math.ceil((x0 + shrink) / RES)), int((x1 - shrink) / RES) + 1):
                out.append((i, j))
        if not out:   # tiny pad: use the centre cell
            out.append((int(round((y0 + y1) / 2 / RES)), int(round((x0 + x1) / 2 / RES))))
        return out

    # ---- A* ----
    def astar(self, sources, targets, blk, viaok):
        tset = set(targets)
        tl = [(l, i, j) for (l, i, j) in targets]
        def h(l, i, j):
            return min(math.hypot(i - ti, j - tj) for (_, ti, tj) in tl[:40]) if tl else 0
        openh, g, came = [], {}, {}
        for s in sources:
            g[s] = 0.0
            heapq.heappush(openh, (h(*s), 0.0, s))
        nb = [(0, 1, 1), (1, 0, 1), (0, -1, 1), (-1, 0, 1), (1, 1, 1.414), (1, -1, 1.414), (-1, 1, 1.414), (-1, -1, 1.414)]
        while openh:
            f, gc, cur = heapq.heappop(openh)
            if gc > g.get(cur, 1e18):
                continue
            if cur in tset:
                path = [cur]
                while path[-1] in came:
                    path.append(came[path[-1]])
                return path[::-1]
            l, i, j = cur
            steps = []
            for di, dj, c in nb:
                ni, nj = i + di, j + dj
                if 0 <= ni < self.ny and 0 <= nj < self.nx and not blk[l, ni, nj]:
                    if di and dj and (blk[l, i, nj] or blk[l, ni, j]):
                        continue
                    steps.append(((l, ni, nj), c * COST_LAYER[l]))
            if viaok[i, j]:
                steps.append(((1 - l, i, j), COST_VIA))
            for nxt, c in steps:
                ng = gc + c
                if ng < g.get(nxt, 1e18):
                    g[nxt] = ng
                    came[nxt] = cur
                    heapq.heappush(openh, (ng + h(*nxt), ng, nxt))
        return None

    # ---- commit ----
    def commit(self, net, path, w, start_xy=None, end_xy=None):
        pts = [(l, j * RES, i * RES) for (l, i, j) in path]
        segs, vias = [], []
        cur = [pts[0]]
        for p in pts[1:]:
            if p[0] != cur[-1][0]:
                vias.append((p[1], p[2]))
                segs.append(cur); cur = [p]
            else:
                cur.append(p)
        segs.append(cur)
        if start_xy:
            segs[0].insert(0, (segs[0][0][0], start_xy[0], start_xy[1]))
        if end_xy:
            segs[-1].append((segs[-1][-1][0], end_xy[0], end_xy[1]))
        for seg in segs:
            # merge collinear points
            simp = [seg[0]]
            for k in range(1, len(seg) - 1):
                a, b, c = simp[-1], seg[k], seg[k + 1]
                if abs((b[1] - a[1]) * (c[2] - b[2]) - (b[2] - a[2]) * (c[1] - b[1])) > 1e-9:
                    simp.append(b)
            if len(seg) > 1:
                simp.append(seg[-1])
            for a, b in zip(simp, simp[1:]):
                if (a[1], a[2]) == (b[1], b[2]):
                    continue
                self.add_track(net, a[0], a[1], a[2], b[1], b[2], w)
        for x, y in vias:
            self.add_via(net, x, y)

    def add_track(self, net, layer, x1, y1, x2, y2, w):
        t = pcbnew.PCB_TRACK(self.b)
        t.SetStart(pcbnew.VECTOR2I(mm(x1), mm(y1))); t.SetEnd(pcbnew.VECTOR2I(mm(x2), mm(y2)))
        t.SetWidth(mm(w)); t.SetLayer(pcbnew.F_Cu if layer == 0 else pcbnew.B_Cu)
        t.SetNet(self.b.FindNet(net)); self.b.Add(t)
        self.tracks.append((net, layer, x1, y1, x2, y2, w))

    def add_via(self, net, x, y):
        v = pcbnew.PCB_VIA(self.b)
        v.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y))); v.SetWidth(mm(VIA_D)); v.SetDrill(mm(VIA_DRILL))
        v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(self.b.FindNet(net)); self.b.Add(v)
        self.tracks.append((net, "via", x, y, x, y, VIA_D))

    # ---- net routing ----
    def pads_of(self, net):
        out = []
        for fp in self.b.GetFootprints():
            for p in fp.Pads():
                if p.GetNetname() == net:
                    bb = p.GetBoundingBox()
                    box = (pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop()), pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom()))
                    c = p.GetPosition()
                    out.append((fp.GetReference() + "." + p.GetNumber(), box,
                                (pcbnew.ToMM(c.x), pcbnew.ToMM(c.y)),
                                p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH))
        return out

    def route_net(self, net, w, thin=(), thin_w=0.2):
        allpads = self.pads_of(net)
        pads = [p for p in allpads if p[0] not in thin]
        failed = []
        if len(pads) >= 2:
            failed += self._route(net, w, pads, [])
        for name in thin:
            pd = [p for p in allpads if p[0] == name]
            if pd:
                failed += self._route(net, thin_w, pads[:1] + pd, pads[1:])
        return failed

    def _route(self, net, w, pads, extra_tree_pads):
        blk = self.blocked(net, w / 2)
        vb = self.blocked(net, VIA_D / 2)
        viaok = ~(vb[0] | vb[1])
        def pad_cells(pd):
            name, box, c, tht = pd
            cells = self.cells_in(*box)
            layers = (0, 1) if tht else (0,)
            return [(l, i, j) for l in layers for (i, j) in cells]
        # order: greedy nearest to the growing tree
        tree = pad_cells(pads[0])
        for q in extra_tree_pads:
            tree += pad_cells(q)
        # existing tracks of this net are part of the tree too
        for n, layer, ax, ay, bx, by, tw in self.tracks:
            if n != net or layer == "via":
                continue
            L = max(1, int(math.hypot(bx - ax, by - ay) / RES))
            for k in range(L + 1):
                x, y = ax + (bx - ax) * k / L, ay + (by - ay) * k / L
                tree.append((layer, int(round(y / RES)), int(round(x / RES))))
        for (l, i, j) in tree:
            blk[l, i, j] = False
        remaining = pads[1:]
        failed = []
        connected_centres = [pads[0][2]]
        while remaining:
            remaining.sort(key=lambda pd: min(math.hypot(pd[2][0] - c[0], pd[2][1] - c[1]) for c in connected_centres))
            pd = remaining.pop(0)
            tcells = pad_cells(pd)
            for (l, i, j) in tcells:
                blk[l, i, j] = False
            path = self.astar(tree, tcells, blk, viaok)
            if not path:
                failed.append(pd[0]); continue
            s = path[0]
            # start: if it begins inside a pad of this net, anchor to that pad centre
            start_xy = None
            for q in pads:
                bx = q[1]
                if bx[0] <= s[2] * RES <= bx[2] and bx[1] <= s[1] * RES <= bx[3]:
                    start_xy = q[2]; break
            self.commit(net, path, w, start_xy, pd[2])
            tree += [c for c in path] + tcells
            connected_centres.append(pd[2])
            # the new copper of this net is free for later branches
            for (l, i, j) in path:
                blk[l, i, j] = False
        return failed

    def gnd_stubs(self, net="GND", w=0.4, only=None):
        """SMD GND pads: short stub to a via into the bottom pour."""
        failed = []
        for name, box, c, tht in self.pads_of(net):
            if tht or (only is not None and name not in only) or name in self.stubbed:
                continue
            self.stubbed.add(name)
            w = 0.2 if min(box[2] - box[0], box[3] - box[1]) < 0.6 else 0.4
            blk = self.blocked(net, w / 2)
            vb = self.blocked(net, VIA_D / 2)
            viaok = ~(vb[0] | vb[1])
            src = [(0, i, j) for (i, j) in self.cells_in(*box)]
            for s in src:
                blk[0, s[1], s[2]] = False
            ci, cj = int(round(c[1] / RES)), int(round(c[0] / RES))
            targets = [(1, i, j) for i in range(ci - 12, ci + 13) for j in range(cj - 12, cj + 13)
                       if 0 <= i < self.ny and 0 <= j < self.nx and viaok[i, j] and not blk[1, i, j]]
            path = self.astar(src, targets, blk, viaok)
            if not path:
                failed.append(name); continue
            self.commit(net, path, w, c, None)
        return failed
