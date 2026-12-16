import pcbnew, design as D, modfp
mm = pcbnew.FromMM
def pt(x, y): return pcbnew.VECTOR2I(mm(x), mm(y))
def tomm(v): return (round(pcbnew.ToMM(v.x), 3), round(pcbnew.ToMM(v.y), 3))

def teensy_rotation():
    fp = modfp.teensy(pcbnew.BOARD())
    for rot in (0, 90, 180, 270):
        fp.SetPosition(pt(0, 0)); fp.SetOrientationDegrees(rot)
        p1 = [p for p in fp.Pads() if p.GetNumber() == "1"][0].GetPosition()
        x, y = pcbnew.ToMM(p1.x), pcbnew.ToMM(p1.y)
        if y > 20 and x > 0:   # pad 1 (GND, USB end) at bottom, on the right-hand row
            return rot
    raise SystemExit("no rotation")

def build(board):
    nets = {}
    allnets = sorted({n for p in D.PARTS.values() for n in p[5].values()})
    for n in allnets:
        ni = pcbnew.NETINFO_ITEM(board, n); board.Add(ni); nets[n] = ni
    trot = teensy_rotation()
    for ref, (fpdef, val, x, y, rot, padnets) in D.PARTS.items():
        if ref == "U1":
            fp = modfp.teensy(board); rot = trot
        elif ref == "U2":
            fp = modfp.esp32(board)
        else:
            fp = pcbnew.FootprintLoad(*fpdef)
        fp.SetReference(ref); fp.SetValue(val)
        fp.SetPosition(pt(x, y)); fp.SetOrientationDegrees(rot)
        for p in fp.Pads():
            n = padnets.get(p.GetNumber())
            if n: p.SetNet(nets[n])
        fp.Value().SetVisible(False)
        fp.Reference().SetVisible(False)
        board.Add(fp)
    # outline
    c = [(0, 0), (D.W, 0), (D.W, D.H), (0, D.H)]
    for i in range(4):
        s = pcbnew.PCB_SHAPE(board); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(mm(0.1)); s.SetStart(pt(*c[i])); s.SetEnd(pt(*c[(i + 1) % 4])); board.Add(s)
    return nets

if __name__ == "__main__":
    b = pcbnew.BOARD()
    build(b)
    for fp in sorted(b.GetFootprints(), key=lambda f: f.GetReference()):
        bb = fp.GetBoundingBox(False, False)
        print(fp.GetReference(), "bbox", tomm(bb.GetOrigin()), tomm(bb.GetEnd()))
    for fp in b.GetFootprints():
        if fp.GetReference() in ("U1", "U2"):
            for p in fp.Pads():
                if p.GetNetname():
                    print(fp.GetReference(), p.GetNumber(), p.GetNetname(), tomm(p.GetPosition()))
    b.Save("/home/claude/carrier/placed.kicad_pcb")
