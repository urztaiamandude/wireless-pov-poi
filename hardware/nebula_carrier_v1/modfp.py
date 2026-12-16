"""Build socket footprints for the Teensy 4.1 and ESP32-S3-DevKitC-1 from the pad
coordinates in the published KiCad footprints (XenGi teensy.pretty, Espressif kicad-libraries)."""
import re, pcbnew
mm = pcbnew.FromMM

def parse_pads(path):
    s = open(path).read()
    out = []
    for m in re.finditer(r'\(pad "?(\d+)"? thru_hole (\w+) \(at ([-\d.]+) ([-\d.]+)(?: [-\d.]+)?\) \(size ([-\d.]+) ([-\d.]+)\) \(drill ([-\d.]+)\)', s):
        n, shape, x, y, sx, sy, d = m.groups()
        out.append((n, shape, float(x), float(y), float(sx), float(sy), float(d)))
    return out

def make(board, name, pads, keep, outline):
    fp = pcbnew.FOOTPRINT(board)
    fp.SetFPID(pcbnew.LIB_ID("carrier", name))
    for n, shape, x, y, sx, sy, d in pads:
        if not keep(n): continue
        p = pcbnew.PAD(fp)
        p.SetNumber(n)
        p.SetAttribute(pcbnew.PAD_ATTRIB_PTH)
        p.SetLayerSet(p.PTHMask())
        p.SetShape({"rect": pcbnew.PAD_SHAPE_RECT, "circle": pcbnew.PAD_SHAPE_CIRCLE}.get(shape, pcbnew.PAD_SHAPE_CIRCLE))
        size = max(sx, sy) if shape != "rect" else max(sx, sy)
        p.SetSize(pcbnew.VECTOR2I(mm(1.7), mm(1.7)))
        p.SetDrillSize(pcbnew.VECTOR2I(mm(1.0), mm(1.0)))
        fp.Add(p)
        p.SetPos0(pcbnew.VECTOR2I(mm(x), mm(y)))
        p.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
    x0, y0, x1, y1 = outline
    for a, b in [((x0, y0), (x1, y0)), ((x1, y0), (x1, y1)), ((x1, y1), (x0, y1)), ((x0, y1), (x0, y0))]:
        for layer in (pcbnew.F_Fab,):
            s = pcbnew.FP_SHAPE(fp); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetLayer(layer)
            s.SetWidth(mm(0.1 if layer == pcbnew.F_Fab else 0.05))
            s.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1]))); s.SetEnd(pcbnew.VECTOR2I(mm(b[0]), mm(b[1])))
            s.SetLocalCoord()
            fp.Add(s)
    return fp

TEENSY_PADS = parse_pads("/home/claude/ext/teensy.pretty/Teensy41.kicad_mod")
ESP_PADS = parse_pads("/home/claude/ext/kicad-libraries/footprints/Espressif.pretty/ESP32-S3-DevKitC.kicad_mod")

def teensy(board):
    # Teensy 4.1 PCB 61 x 17.8 mm, centred on the 48 edge pins; USB end at -x
    return make(board, "Teensy41_socket", TEENSY_PADS, lambda n: 1 <= int(n) <= 48, (-30.5, -8.9, 30.5, 8.9))

def esp32(board):
    # DevKitC-1 PCB 25.4 x 62.74 mm; pin 1 at (0,0); module antenna overhangs to about y = -7
    return make(board, "ESP32-S3-DevKitC-1_socket", ESP_PADS, lambda n: True, (-1.27, -7.0, 24.13, 61.47))

if __name__ == "__main__":
    print(len(TEENSY_PADS), len(ESP_PADS))
    print([p for p in TEENSY_PADS if p[0] in ("1", "24", "25", "48")])
    print([p for p in ESP_PADS if p[0] in ("1", "22", "23", "44")])
