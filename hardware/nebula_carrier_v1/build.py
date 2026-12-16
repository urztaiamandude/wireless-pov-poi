import sys, pcbnew
import design as D, place, router

OUT = "/home/claude/carrier/nebula_carrier.kicad_pcb"
mm = pcbnew.FromMM

board = pcbnew.BOARD()
ds = board.GetDesignSettings()
ds.SetCopperLayerCount(2)
nc = ds.m_NetSettings.m_DefaultNetClass
nc.SetTrackWidth(mm(D.DEFAULT_W)); nc.SetClearance(mm(D.CLEAR))
nc.SetViaDiameter(mm(router.VIA_D)); nc.SetViaDrill(mm(router.VIA_DRILL))
ds.m_MinThroughDrill = mm(0.3); ds.m_TrackMinWidth = mm(0.2); ds.m_ViasMinSize = mm(0.5)
ds.m_CopperEdgeClearance = mm(0.3)

place.build(board)
R = router.Router(board, D.W, D.H, D.CLEAR, D.KEEPOUT)

order = ["BATP", "VIN_B", "SDA", "SCL", "+5V", "+3V3", "TX1", "RX1", "LED_DAT", "LED_CLK", "DA", "CA", "DB", "CB",
         "BUCK_P2", "EN", "L_B1", "L_B2", "L_Q2C", "MIC_A0"]
allnets = sorted({n for p in D.PARTS.values() for n in p[5].values()} - {"GND"})
assert set(order) == set(allnets), set(allnets) ^ set(order)
fails = {}
pre = R.gnd_stubs(only=("U4.3",))
print("pre gnd stubs fail:", pre)
for n in order:
    thin = {"BATP": ["U4.1"], "VIN_B": ["U4.2", "Q2.2", "R4.1", "C6.1"]}.get(n, [])
    f = R.route_net(n, D.WIDTH.get(n, D.DEFAULT_W), thin)
    if f: fails[n] = f
    print("routed", n, "fail:" if f else "", f if f else "", flush=True)
g = R.gnd_stubs()
print("gnd stub fails:", g)

# GND pours both layers (top pour avoids the antenna keep-out)
def zone(layer, poly):
    z = pcbnew.ZONE(board); z.SetLayer(layer); z.SetNet(board.FindNet("GND"))
    z.SetLocalClearance(mm(0.3)); z.SetMinThickness(mm(0.25))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL if layer == pcbnew.F_Cu else pcbnew.ZONE_CONNECTION_THERMAL)
    z.SetThermalReliefSpokeWidth(mm(0.4))
    ol = z.Outline(); ol.NewOutline()
    for x, y in poly: ol.Append(mm(x), mm(y))
    board.Add(z)
ko = D.KEEPOUT[0]
outline = [(0.3, 0.3), (D.W - 0.3, 0.3), (D.W - 0.3, D.H - 0.3), (0.3, D.H - 0.3)]
cut = [(0.3, 0.3), (ko[0], 0.3), (ko[0], ko[3]), (D.W - 0.3, ko[3]), (D.W - 0.3, D.H - 0.3), (0.3, D.H - 0.3)]
zone(pcbnew.F_Cu, cut)
zone(pcbnew.B_Cu, cut)
# antenna keep-out rule area (no copper, both layers)
ka = pcbnew.ZONE(board); ka.SetIsRuleArea(True); ka.SetDoNotAllowCopperPour(True)
ka.SetDoNotAllowTracks(True); ka.SetDoNotAllowVias(True); ka.SetDoNotAllowPads(False)
ls = pcbnew.LSET(); ls.AddLayer(pcbnew.F_Cu); ls.AddLayer(pcbnew.B_Cu); ka.SetLayerSet(ls)
ol = ka.Outline(); ol.NewOutline()
for x, y in [(ko[0], 0), (ko[2], 0), (ko[2], ko[3]), (ko[0], ko[3])]: ol.Append(mm(x), mm(y))
board.Add(ka)


# ---- silkscreen ----
def text(s, x, y, size=0.8, layer=pcbnew.F_SilkS, rot=0, mirror=False):
    t = pcbnew.PCB_TEXT(board); t.SetText(s); t.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
    t.SetLayer(layer); t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size))); t.SetTextThickness(mm(0.13 if size < 1 else 0.17))
    if rot: t.SetTextAngleDegrees(rot)
    if mirror: t.SetMirrored(True)
    board.Add(t)
def rect(x0, y0, x1, y1, layer=pcbnew.F_SilkS, w=0.12):
    for a, c in [((x0, y0), (x1, y0)), ((x1, y0), (x1, y1)), ((x1, y1), (x0, y1)), ((x0, y1), (x0, y0))]:
        s = pcbnew.PCB_SHAPE(board); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetLayer(layer); s.SetWidth(mm(w))
        s.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1]))); s.SetEnd(pcbnew.VECTOR2I(mm(c[0]), mm(c[1]))); board.Add(s)
# LED header J1
for x, s in [(3.8, "G"), (6.34, "CK"), (8.88, "DI")]:
    text(s, x, 1.25, 0.8)
text("B", 10.7, 3.26, 0.8); text("A", 10.7, 5.8, 0.8)
text("LED", 14.6, 4.5, 0.9)
# wire pads
for x, s in [(4.0, "BAT+"), (9.4, "BAT-"), (23.0, "BUCK IN"), (28.4, "GND"), (33.8, "5V OUT"), (37.9, "EN")]:
    text(s, x, 88.6, 0.8)
for x, s in [(42.0, "3V3"), (44.74, "G"), (47.5, "MIC")]:
    text(s, x, 88.6, 0.8)
# module outlines and orientation
rect(2.17, 10.66, 20.07, 71.76)
text("TEENSY 4.1", 11.12, 33.0, 1.0, rot=90)
text("USB END", 11.12, 69.5, 0.8)
rect(22.93, 10.73, 48.33, 73.47)
text("ESP32-S3-DevKitC-1", 37.5, 44.3, 0.9)
text("ANTENNA THIS END", 35.2, 13.0, 0.8)
rect(29.3, 20.6, 44.8, 41.2)
text("GY-521", 38.6, 29.0, 0.9); text("CHIP UP", 38.6, 30.6, 0.8)
# bottom side notes (mirrored so they read from below)
B = pcbnew.B_SilkS
text("NEBULA POI CARRIER v1", 25.0, 4.0, 1.2, B, mirror=True)
text("CUT TEENSY VIN-VUSB", 36.0, 43.4, 0.8, B, mirror=True)
text("NO ESP32 USB ON PACK", 36.0, 45.2, 0.8, B, mirror=True)
text("SOLDER WIRES FROM THIS SIDE", 25.0, 80.0, 0.8, B, mirror=True)

board.Save(OUT)
print("saved; failures:", fails, g)
