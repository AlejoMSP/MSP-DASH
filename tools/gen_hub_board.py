#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
"""Hub carrier board (rev C): one parts list -> KiCad PCB (placed), schematic, and a DSN for routing.

The ESP32 DevKitC plugs into two 19-pin sockets; every module plugs into a header socket; car wiring goes to 5.08 mm
screw terminals. Pins follow docs/HUB_PINS.md (defaults). Run with KiCad's Python (pcbnew), from the repo root:
    python3 tools/gen_hub_board.py place      -> hardware/hub-board/hub-board.kicad_pcb (placed, unrouted) + .dsn
    (route the .dsn with Freerouting -> .ses)
    python3 tools/gen_hub_board.py finish     -> imports the .ses, adds ground pours, fills, runs DRC, writes Gerbers
Board 120 x 95 mm, 2 layers, THT only (hand soldering).
"""
import os, sys, math
import pcbnew

def _fpdir():   # KiCad's footprint libraries: KICAD8/7_FOOTPRINT_DIR, else the usual install folders
    for v in ("KICAD8_FOOTPRINT_DIR", "KICAD7_FOOTPRINT_DIR", "KICAD_FOOTPRINT_DIR"):
        if os.environ.get(v) and os.path.isdir(os.environ[v]): return os.environ[v]
    for d in ("/usr/share/kicad/footprints", r"C:\Program Files\KiCad\8.0\share\kicad\footprints",
              r"C:\Program Files\KiCad\7.0\share\kicad\footprints", "/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints"):
        if os.path.isdir(d): return d
    raise SystemExit("KiCad footprints not found: set KICAD8_FOOTPRINT_DIR")
FPDIR = _fpdir()
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "hardware", "hub-board")
OX, OY = 50.0, 50.0          # board's top-left corner on the KiCad page, mm
W, H = 200.0, 140.0

def mm(v): return pcbnew.FromMM(v)
def P(x, y): return pcbnew.VECTOR2I(mm(OX + x), mm(OY + y))

# ---- the DevKitC pinout (top view, pin 1 at the antenna end). J2 = left column (Freenove L6-L24), J3 = right (R6-R24)
DEVKIT_J2 = ["3V3", "EN", "IO36", "IO39", "IO34", "IO35", "IO32", "IO33", "IO25", "IO26", "IO27", "IO14", "IO12", "GND", "IO13", "SD2", "SD3", "CMD", "5V"]
DEVKIT_J3 = ["GND", "IO23", "IO22", "TX0", "RX0", "IO21", "GND", "IO19", "IO18", "IO5", "IO17", "IO16", "IO4", "IO0", "IO2", "IO15", "SD1", "SD0", "CLK"]
GPIO_NET = {   # docs/HUB_PINS.md defaults
    "3V3": "+3V3", "GND": "GND", "5V": "+5V_ESP",
    "IO36": "FUEL", "IO39": "RF_MISO", "IO34": "KNOB", "IO35": "LIGHTS", "IO32": "DIMMER", "IO33": "RF_GDO0",
    "IO25": "BTN_NEXT", "IO26": "BTN_PREV", "IO27": "RF_CSN", "IO14": "RF_SCK", "IO13": "RF_MOSI",
    "IO23": "EGT_CS", "IO22": "CAN_RX", "IO21": "CAN_TX", "IO19": "EGT_SO", "IO18": "EGT_SCK", "IO5": "I2C_SDA",
    "IO17": "GPS_RXD", "IO16": "GPS_TXD", "IO4": "DHT_DATA", "IO2": "CAN_LED", "IO0": "HUB_RST", "IO15": "I2C_SCL",
}

# ---- footprints from KiCad's standard libraries
def load_fp(spec):
    lib, name = spec.split(":", 1)
    fp = pcbnew.FootprintLoad(os.path.join(FPDIR, lib + ".pretty"), name)
    if fp is None: raise SystemExit(f"footprint not found: {spec}")
    return fp

# ---- parts: ref, value, footprint "Lib:Name", {pad: (pin name, net)}, x, y (mm on the board), rotation (deg)
PARTS = []
def part(ref, value, fp, pads, x, y, rot=0): PARTS.append(dict(ref=ref, value=value, fp=fp, pads=pads, x=x, y=y, rot=rot))
def seq(names_nets): return {str(i + 1): nn for i, nn in enumerate(names_nets)}

SOCK = "Connector_PinSocket_2.54mm:PinSocket_1x%02d_P2.54mm_Vertical"
TB = "TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-%d-5.08_1x%02d_P5.08mm_Horizontal"
RES = "Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P10.16mm_Horizontal"
CAP = "Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm"
ZEN = "Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal"

# ======== rev C parts ========
# Inside the box, on this board: the hub DevKitC and the gauge ESP32-S3 Super Mini (both on sockets: swappable), and,
# soldered on, the GPS, ADS1115, MCP23017, MAX6675, CAN transceiver, both DRV8833 gauge drivers and the Pololu
# D36V28F5 5 V regulator. Every outside device on its own right-angle Mini-Fit Jr (one plug per device), except the
# thermocouple, which screws into the MAX6675 module's own terminal (no extra metal in the thermocouple circuit).
# Mini-Fit Jr comes in even sizes only: the plugs that could do harm in the wrong socket all have their own size;
# the 4-pin ones (CAN x2, OLED, MPU6050, DHT22) share one layout (pin 1 = 3.3 V or empty, pin 2 = GND) so a mix-up
# swaps signals and harms nothing.
LBL = {}
def label(ref, text): LBL[ref] = text
RV = "Resistor_THT:R_Axial_DIN0204_L3.6mm_D1.6mm_P2.54mm_Vertical"
ZV = "Diode_THT:D_DO-35_SOD27_P2.54mm_Vertical_KathodeUp"
CV = "Capacitor_THT:C_Disc_D3.0mm_W1.6mm_P2.50mm"
HDR = "Connector_PinHeader_2.54mm:PinHeader_1x%02d_P2.54mm_Vertical"     # modules soldered straight on
MFJ = "Connector_Molex:Molex_Mini-Fit_Jr_5569-%02dA2_2x%02d_P4.20mm_Horizontal"
LED = "LED_THT:LED_D3.0mm"
_n = {"R": 9, "D": 9, "C": 9}   # auto refs from R10 / D10 / C10
def nref(k): _n[k] += 1; return f"{k}{_n[k]}"
def R(val, a, b, x, y, rot=90): ref = nref("R"); part(ref, val, RV, {"1": ("1", a), "2": ("2", b)}, x, y, rot); return ref
def Z(k, x, y, rot=90): ref = nref("D"); part(ref, "BZX79-C3V3", ZV, {"1": ("K", k), "2": ("A", "GND")}, x, y, rot); return ref
def Cc(a, x, y, rot=90): ref = nref("C"); part(ref, "100nF", CV, {"1": ("1", a), "2": ("2", "GND")}, x, y, rot); return ref

# placing a right-angle Mini-Fit Jr flush with an edge, mating face out: edge "B" (bottom), "R" (right), "T" (top);
# at = where its courtyard starts along that edge (mm from the left / top)
_EXT = {}
def _extent(spec, rot):
    if (spec, rot) not in _EXT:
        bb_ = pcbnew.BOARD(); fp = load_fp(spec); bb_.Add(fp); fp.SetPosition(pcbnew.VECTOR2I(0, 0)); fp.SetOrientationDegrees(rot)
        fp.BuildCourtyardCaches(); c = fp.GetCourtyard(pcbnew.F_CrtYd).BBox()
        _EXT[(spec, rot)] = (pcbnew.ToMM(c.GetLeft()), pcbnew.ToMM(c.GetTop()), pcbnew.ToMM(c.GetRight()), pcbnew.ToMM(c.GetBottom()))
    return _EXT[(spec, rot)]
EDGE_PARTS = set()
def plug(ref, title, pins, edge, at):
    n = len(pins); n += n % 2
    pins = list(pins) + [("NC", None)] * (n - len(pins))
    spec = MFJ % (n, n // 2)
    rot = {"T": 0, "B": 180, "R": 270, "L": 90}[edge]
    l, t, r, bt = _extent(spec, rot)
    if edge == "B": x, y = at - l, H + 0.5 - bt
    elif edge == "T": x, y = at - l, -0.5 - t
    elif edge == "R": x, y = W + 0.5 - r, at - t
    else: x, y = -0.5 - l, at - t
    part(ref, title, spec, seq(pins), x, y, rot); EDGE_PARTS.add(ref)
    label(ref, title)

# ---- the hub's ESP32 DevKitC (USB-C at the top edge, antenna inward over a copper-free area) ----
# Seen from above with USB up: right column = J2 (3V3 ... 5V, pin 1 at the antenna end), left = J3 (GND ... CLK).
part("J1", "DevKitC J3 (GND..CLK)", SOCK % 19, seq([(n, GPIO_NET.get(n)) for n in DEVKIT_J3]), 14, 54, 180); label("J1", "HUB DevKitC")
part("J2", "DevKitC J2 (3V3..5V)", SOCK % 19, seq([(n, GPIO_NET.get(n)) for n in DEVKIT_J2]), 14 + 25.4, 54, 180)
# ---- the gauge ESP32-S3 Super Mini (USB-C at the top edge) ----
S3_L = [("TX43", None), ("RX44", None), ("GP1", "T_IN1"), ("GP2", "T_IN2"), ("GP3", "T_IN3"), ("GP4", "T_IN4"), ("GP5", "S_IN1"), ("GP6", "S_IN2"), ("GP7", "S_IN3")]
S3_R = [("5V", "+5V_S3"), ("GND", "GND"), ("3V3", None), ("GP13", None), ("GP12", None), ("GP11", None), ("GP10", "GAUGE_RST"), ("GP9", "GAUGE_LED"), ("GP8", "S_IN4")]
part("J3", "S3 Super Mini left (TX..GP7)", "Connector_PinSocket_2.54mm:PinSocket_1x09_P2.54mm_Vertical", seq(S3_L), 52, 6, 0); label("J3", "GAUGES S3")
part("J4", "S3 Super Mini right (5V..GP8)", "Connector_PinSocket_2.54mm:PinSocket_1x09_P2.54mm_Vertical", seq(S3_R), 52 + 15.24, 6, 0)

# ---- lights and the two factory reset buttons (seen and pressed through the lid) ----
for k, (ref, col, net, rv, rnet) in enumerate((("LED1", "red 12V", "+12V", "4k7", "L1A"), ("LED2", "green 5V", "+5V", "1k", "L2A"),
                                             ("LED3", "yellow CAN", "CAN_LED", "330R", "L3A"), ("LED4", "blue GAUGES", "GAUGE_LED", "150R", "L4A"))):
    x = 76 + 6.5 * k
    part(ref, col, LED, {"1": ("K", "GND"), "2": ("A", rnet)}, x, 6, 0); label(ref, col.split()[1])
    R(rv, net, rnet, x + 1.27, 12, 0)
part("SW1", "HUB RESET", "Button_Switch_THT:SW_PUSH_6mm", {"1": ("1", "HUB_RST"), "2": ("2", "GND")}, 76, 17, 0); label("SW1", "HUB RESET")
part("SW2", "GAUGE RESET", "Button_Switch_THT:SW_PUSH_6mm", {"1": ("1", "GAUGE_RST"), "2": ("2", "GND")}, 89, 17, 0); label("SW2", "GAUGE RESET")

# ---- EGT: MAX6675 module, its thermocouple screw terminal at the top edge (module body above its header) ----
part("U5", "MAX6675 module (GND VCC SCK CS SO)", HDR % 5, seq([("GND", "GND"), ("VCC", "+3V3"), ("SCK", "EGT_SCK"), ("CS", "EGT_CS"), ("SO", "EGT_SO")]), 104, 28, 90); label("U5", "EGT: thermocouple on the module")
# ---- GPS module (GY-GPS6MV2 type, header VCC RX TX GND) ----
part("U6", "GPS module (VCC RX TX GND)", HDR % 4, seq([("VCC", "+5V"), ("RX", "GPS_RXD"), ("TX", "GPS_TXD"), ("GND", "GND")]), 127, 42, 90); label("U6", "GPS")
# the GPS antenna: SMA bulkhead jack in the enclosure's top wall above the module, u.FL-to-SMA pigtail from the module

# ---- power: 12 V in, PTC fuse, reverse diode, TVS, bulk cap, Pololu D36V28F5 (5 V 3.2 A, 50 V in), 5 V to each ESP32
# through a diode (USB and car power never feed each other) ----
part("F1", "MF-RG300 PTC 3A", "Fuse:Fuse_Bourns_MF-RG300", {"1": ("1", "12V_IN"), "2": ("2", "12V_F")}, 160, 14, 0)
part("D1", "1N5822", "Diode_THT:D_DO-201AD_P15.24mm_Horizontal", {"1": ("K", "+12V"), "2": ("A", "12V_F")}, 172, 22, 180)
part("D2", "P6KE20A TVS", "Diode_THT:D_DO-15_P10.16mm_Horizontal", {"1": ("K", "+12V"), "2": ("A", "GND")}, 158, 28, 0)
part("C1", "470uF 35V", "Capacitor_THT:CP_Radial_D8.0mm_P3.50mm", {"1": ("+", "+12V"), "2": ("-", "GND")}, 169, 38, 0)
part("U2", "Pololu D36V28F5 (EN VIN GND GND VOUT PG)", HDR % 6, seq([("EN", None), ("VIN", "+12V"), ("GND", "GND"), ("GND", "GND"), ("VOUT", "+5V"), ("PG", None)]), 150, 62, 90); label("U2", "POLOLU D36V28F5")
part("C2", "100uF 10V", "Capacitor_THT:CP_Radial_D6.3mm_P2.50mm", {"1": ("+", "+5V"), "2": ("-", "GND")}, 170, 48, 0)
part("D3", "1N5819 (hub 5V)", "Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal", {"1": ("K", "+5V_ESP"), "2": ("A", "+5V")}, 158, 68, 0)
part("D4", "1N5819 (S3 5V)", "Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal", {"1": ("K", "+5V_S3"), "2": ("A", "+5V")}, 158, 74, 0)
# sensor ground: its own traces, joined to GND at one point next to the hub's ground pin
part("R2", "0R (sensor ground to ground)", "Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P7.62mm_Horizontal", {"1": ("1", "SGND"), "2": ("2", "GND")}, 4, 40, 90); label("R2", "SGND")

# ---- CAN transceiver (SN65HVD230 module) + optional 120 ohm ----
part("U7", "SN65HVD230 (3V3 GND CTX CRX)", HDR % 4, seq([("3V3", "+3V3"), ("GND", "GND"), ("CTX", "CAN_TX"), ("CRX", "CAN_RX")]), 160, 84, 90); label("U7", "CAN")
part("U8", "SN65HVD230 (CANH CANL)", HDR % 2, seq([("CANH", "CANH"), ("CANL", "CANL")]), 160, 92, 90)
part("R1", "120R", RES, {"1": ("1", "CANH"), "2": ("2", "CAN_T")}, 150, 100, 0)
part("JP1", "CAN 120R", "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical", {"1": ("1", "CAN_T"), "2": ("2", "CANL")}, 166, 100, 90); label("JP1", "CAN 120R")

# ---- gauge drivers: two DRV8833 modules (IN side: IN1 IN2 IN3 IN4 GND VCC; OUT side: OUT1 OUT2 OUT3 OUT4 nFAULT nSLEEP) ----
def drv(refA, refB, title, pre, x):
    part(refA, title + " IN", HDR % 6, seq([("IN1", pre + "_IN1"), ("IN2", pre + "_IN2"), ("IN3", pre + "_IN3"), ("IN4", pre + "_IN4"), ("GND", "GND"), ("VCC", "+5V")]), x, 78, 90)
    part(refB, title + " OUT", HDR % 6, seq([("OUT1", pre + "_A1"), ("OUT2", pre + "_A2"), ("OUT3", pre + "_B1"), ("OUT4", pre + "_B2"), ("FAULT", None), ("SLEEP", "+5V")]), x, 78 + 15.24, 90)
    label(refA, title)
drv("U9", "U10", "DRV8833 TACH", "T", 98)
drv("U11", "U12", "DRV8833 SPEEDO", "S", 120)
Cc("+5V", 139, 80)

# ---- MCP23017 (DIP-28, 0x27), 16 pins as inputs or outputs, each through 2.2k (12 V-safe in, 1.5 mA out) ----
mcp = {"9": ("VDD", "+3V3"), "10": ("VSS", "GND"), "11": ("NC", None), "12": ("SCL", "I2C_SCL"), "13": ("SDA", "I2C_SDA"), "14": ("NC", None),
       "15": ("A0", "+3V3"), "16": ("A1", "+3V3"), "17": ("A2", "+3V3"), "18": ("RESET", "+3V3"), "19": ("INTB", None), "20": ("INTA", None)}
for i in range(8): mcp[str(1 + i)] = (f"GPB{i}", f"MCP_B{i}"); mcp[str(21 + i)] = (f"GPA{i}", f"MCP_A{i}")
part("U1", "MCP23017 (DIP-28)", "Package_DIP:DIP-28_W7.62mm_Socket", mcp, 8, 98, 90); label("U1", "MCP23017")
Cc("+3V3", 46, 92)
for i in range(8):
    R("2k2", f"MCP_A{i}_IN", f"MCP_A{i}", 5 + 3.0 * i, 106)
    R("2k2", f"MCP_B{i}_IN", f"MCP_B{i}", 29 + 3.0 * i, 106)

# ---- ADS1115 module (header VDD GND SCL SDA ADDR ALRT A0-A3), each channel: series (1k fitted), to ground and
# pull-up to 3.3 V (fit as needed: 5 V sensors, resistive senders) ----
part("U13", "ADS1115 module", HDR % 10, seq([("VDD", "+3V3"), ("GND", "GND"), ("SCL", "I2C_SCL"), ("SDA", "I2C_SDA"), ("ADDR", "GND"), ("ALRT", None),
     ("A0", "ADS_A0"), ("A1", "ADS_A1"), ("A2", "ADS_A2"), ("A3", "ADS_A3")]), 66, 98, 90); label("U13", "ADS1115")
for i in range(4):
    x = 86 + 5.5 * i
    R("1k", f"ADS_IN{i}", f"ADS_A{i}", x, 106)
    R("DNP", f"ADS_A{i}", "SGND", x, 111.2)
    R("DNP", "+3V3", f"ADS_IN{i}", x + 2.6, 111.2)

# ---- the hub's own inputs: series resistor + 3.3 V clamp; 12 V ones with a divider and filter ----
x0, y0 = 48, 66
def inp(net, rs, rd=None, clamp=True, cap=False):
    global x0
    R(rs, f"{net}_IN", net, x0, y0); x0 += 2.6
    if rd: R(rd, net, "SGND", x0, y0); x0 += 2.6
    if clamp: Z(net, x0, y0); x0 += 2.6
    if cap: Cc(net, x0, y0); x0 += 3.5
    x0 += 0.6
inp("FUEL", "1k"); R("DNP", "+3V3", "FUEL_IN", x0, y0); x0 += 3.2
inp("KNOB", "1k")
x0, y0 = 48, 72
inp("LIGHTS", "47k", "10k", cap=True)
inp("DIMMER", "47k", "10k", cap=True)
x0, y0 = 48, 78
inp("BTN_NEXT", "1k", clamp=False)
inp("BTN_PREV", "1k", clamp=False)

# ---- outside modules: 100 ohm on each line (fast buses), pull-ups on the board ----
for k, net in enumerate(("RF_SCK", "RF_MOSI", "RF_MISO", "RF_CSN", "RF_GDO0")):
    R("100R", net, net + "_X", 112 + 3.0 * k, 112, 90)
for k, net in enumerate(("I2C_SDA", "I2C_SCL", "DHT_DATA")):
    R("100R", net, net + "_X", 174, 58 + 4.5 * k, 0)
R("2k2", "+3V3", "I2C_SDA", 140, 102); R("2k2", "+3V3", "I2C_SCL", 142.6, 102); R("10k", "+3V3", "DHT_DATA", 145.2, 102)

# ---- the plugs: bottom edge (left to right), right edge (top to bottom) ----
plug("J10", "MCP A0-A7 B0-B7", [(f"A{i}", f"MCP_A{i}_IN") for i in range(8)] + [("GND", "GND"), ("GND", "GND")]
     + [(f"B{i}", f"MCP_B{i}_IN") for i in range(8)] + [("3V3", "+3V3"), ("GND", "GND")], "B", 3)
plug("J11", "INPUTS", [("FUEL", "FUEL_IN"), ("KNOB", "KNOB_IN"), ("LIGHTS", "LIGHTS_IN"), ("DIMMER", "DIMMER_IN"), ("NEXT", "BTN_NEXT_IN"), ("PREV", "BTN_PREV_IN"),
     ("3V3", "+3V3"), ("5V", "+5V"), ("SGND", "SGND"), ("SGND", "SGND"), ("GND", "GND"), ("GND", "GND")], "B", 52)
plug("J12", "ADS1115 A0-A3", [("A0", "ADS_IN0"), ("A1", "ADS_IN1"), ("A2", "ADS_IN2"), ("A3", "ADS_IN3"), ("5V", "+5V"), ("3V3", "+3V3"), ("SGND", "SGND"), ("SGND", "SGND")], "B", 84)
plug("J13", "CC1101", [("3V3", "+3V3"), ("GND", "GND"), ("SCK", "RF_SCK_X"), ("MOSI", "RF_MOSI_X"), ("MISO", "RF_MISO_X"), ("CSN", "RF_CSN_X"), ("GDO0", "RF_GDO0_X"), ("GND", "GND")]
     + [("NC", None)] * 6, "B", 108)
plug("J14", "GAUGES (tach + speedo coils)", [("TACH A+", "T_A1"), ("TACH A-", "T_A2"), ("TACH B+", "T_B1"), ("TACH B-", "T_B2"),
     ("SPEEDO A+", "S_A1"), ("SPEEDO A-", "S_A2"), ("SPEEDO B+", "S_B1"), ("SPEEDO B-", "S_B2"), ("NC", None), ("NC", None)], "B", 145)
plug("J20", "12V IN", [("+12V", "12V_IN"), ("GND", "GND")], "R", 10)
plug("J21", "POWER OUT 12V 5V 3V3", [("+12V", "+12V"), ("+5V", "+5V"), ("+3V3", "+3V3"), ("GND", "GND"), ("SGND", "SGND"), ("GND", "GND")], "R", 21)
plug("J22", "CAN 1", [("NC", None), ("GND", "GND"), ("CANH", "CANH"), ("CANL", "CANL")], "R", 40)
plug("J23", "CAN 2", [("NC", None), ("GND", "GND"), ("CANH", "CANH"), ("CANL", "CANL")], "R", 54)
plug("J24", "OLED", [("3V3", "+3V3"), ("GND", "GND"), ("SDA", "I2C_SDA_X"), ("SCL", "I2C_SCL_X")], "R", 68)
plug("J25", "MPU6050", [("3V3", "+3V3"), ("GND", "GND"), ("SDA", "I2C_SDA_X"), ("SCL", "I2C_SCL_X")], "R", 82)
plug("J26", "DHT22", [("3V3", "+3V3"), ("GND", "GND"), ("DATA", "DHT_DATA_X"), ("NC", None)], "R", 96)

for i, (x, y) in enumerate(((4, 4), (194, 4), (4, 114), (193, 133))):
    part(f"H{i + 1}", "M3", "MountingHole:MountingHole_3.2mm_M3", {}, x, y, 0)
# Module bodies above their pin rows (mm on the board): nothing else may sit under them. Drawn on the silkscreen.
MODULES = [
    ("U5", 101.5, 3, 116.7, 29.5, "MAX6675 module, terminal to the top edge"),
    ("U6", 118, 7, 143.5, 43.5, "GPS module (36 x 25)"),
    ("U13", 64, 81, 91.5, 99.5, "ADS1115 module"),
    ("U9", 95.3, 76.2, 113.4, 95, "DRV8833 tach"),
    ("U11", 117.3, 76.2, 135.4, 95, "DRV8833 speedo"),
    ("U2", 147.5, 39, 165.3, 63.4, "Pololu D36V28F5"),
    ("U7", 157.5, 82.5, 170.5, 93.5, "SN65HVD230"),
]
POWER_NETS = ("12V_IN", "12V_F", "+12V", "+5V", "+5V_ESP", "+5V_S3")
COIL_NETS = ("T_A1", "T_A2", "T_B1", "T_B2", "S_A1", "S_A2", "S_B1", "S_B2")

# ----------------------------------------------------------------------------------------------------------------

def build():
    b = pcbnew.BOARD()
    ds = b.GetDesignSettings()
    ds.SetCopperLayerCount(2)
    nc = ds.m_NetSettings.m_DefaultNetClass
    nc.SetTrackWidth(mm(0.5)); nc.SetClearance(mm(0.25)); nc.SetViaDiameter(mm(0.9)); nc.SetViaDrill(mm(0.45))
    nets = {}
    def net(name):
        if name not in nets:
            n = pcbnew.NETINFO_ITEM(b, name); b.Add(n); nets[name] = n
        return nets[name]
    for p in PARTS:
        fp = load_fp(p["fp"])
        lib, name = p["fp"].split(":", 1); fp.SetFPID(pcbnew.LIB_ID(lib, name))   # library link (KiCad's standard libraries)
        fp.SetReference(p["ref"]); fp.SetValue(p["value"])
        fp.SetPath(pcbnew.KIID_PATH("/" + sym_uuid(p["ref"])))   # linked to its schematic symbol
        fp.SetPosition(P(p["x"], p["y"])); fp.SetOrientationDegrees(p["rot"])
        b.Add(fp)
        for pad in fp.Pads():
            spec = p["pads"].get(pad.GetNumber())
            if spec and spec[1]: pad.SetNet(net(spec[1]))
    # outline
    pts = [(0, 0), (W, 0), (W, H), (0, H)]
    for i in range(4):
        s = pcbnew.PCB_SHAPE(b); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        s.SetStart(P(*pts[i])); s.SetEnd(P(*pts[(i + 1) % 4])); b.Add(s)
    for mref, x0_, y0_, x1_, y1_, txt in MODULES:   # where each module's board sits
        for (ax, ay), (bx, by) in (((x0_, y0_), (x1_, y0_)), ((x1_, y0_), (x1_, y1_)), ((x1_, y1_), (x0_, y1_)), ((x0_, y1_), (x0_, y0_))):
            sh = pcbnew.PCB_SHAPE(b); sh.SetShape(pcbnew.SHAPE_T_SEGMENT); sh.SetLayer(pcbnew.F_SilkS); sh.SetWidth(mm(0.15))
            sh.SetStart(P(ax, ay)); sh.SetEnd(P(bx, by)); b.Add(sh)
        tx = pcbnew.PCB_TEXT(b); tx.SetText(txt); tx.SetLayer(pcbnew.F_SilkS); tx.SetTextSize(pcbnew.VECTOR2I(mm(0.9), mm(0.9)))
        tx.SetTextThickness(mm(0.15)); tx.SetPosition(P((x0_ + x1_) / 2, y0_ + 2.5)); b.Add(tx)
    # no copper under the ESP32's antenna (left end, past pin 1)
    ko = pcbnew.ZONE(b); ko.SetIsRuleArea(True); ko.SetDoNotAllowCopperPour(True); ko.SetDoNotAllowTracks(True); ko.SetDoNotAllowVias(True)
    ls = pcbnew.LSET(); ls.AddLayer(pcbnew.F_Cu); ls.AddLayer(pcbnew.B_Cu); ko.SetLayerSet(ls)
    ol = ko.Outline(); ol.NewOutline()
    for x, y in ((11, 56), (43, 56), (43, 64), (11, 64)): ol.Append(mm(OX + x), mm(OY + y))   # the DevKitC's antenna, past its pin 1
    b.Add(ko)
    ko2 = pcbnew.ZONE(b); ko2.SetIsRuleArea(True); ko2.SetDoNotAllowCopperPour(True); ko2.SetDoNotAllowTracks(True); ko2.SetDoNotAllowVias(True)
    ko2.SetLayerSet(ls); ol2 = ko2.Outline(); ol2.NewOutline()
    for x, y in ((50, 28), (70, 28), (70, 33), (50, 33)): ol2.Append(mm(OX + x), mm(OY + y))      # the S3's chip antenna, below its pins
    b.Add(ko2)
    return b

def courtyard_overlaps(b):
    fps = [f for f in b.GetFootprints()]
    bad = []
    own = {"U9": ("U9", "U10"), "U11": ("U11", "U12"), "U7": ("U7", "U8")}
    for mref, x0_, y0_, x1_, y1_, _ in MODULES:   # nothing under a module's body but its own pins
        mb = pcbnew.BOX2I(P(x0_, y0_), pcbnew.VECTOR2I(mm(x1_ - x0_), mm(y1_ - y0_)))
        for f in fps:
            if f.GetReference() in own.get(mref, (mref,)): continue
            cy = f.GetCourtyard(pcbnew.F_CrtYd); bf = cy.BBox() if cy.OutlineCount() else f.GetBoundingBox(False, False)
            if mb.Intersects(bf): bad.append((mref + " body", f.GetReference()))
    for i, a in enumerate(fps):
        ba = a.GetCourtyard(pcbnew.F_CrtYd).BBox() if a.GetCourtyard(pcbnew.F_CrtYd).OutlineCount() else a.GetBoundingBox(False, False)
        for c in fps[i + 1:]:
            bc = c.GetCourtyard(pcbnew.F_CrtYd).BBox() if c.GetCourtyard(pcbnew.F_CrtYd).OutlineCount() else c.GetBoundingBox(False, False)
            if ba.Intersects(bc): bad.append((a.GetReference(), c.GetReference()))
    return bad

def outside(b):
    out = []
    for f in b.GetFootprints():
        if f.GetReference() in ("J1", "J2") or f.GetReference() in EDGE_PARTS: continue   # the DevKitC's overhang; plug faces flush with the edge
        cy = f.GetCourtyard(pcbnew.F_CrtYd)
        bb = cy.BBox() if cy.OutlineCount() else f.GetBoundingBox(False, False)
        if bb.GetLeft() < mm(OX) or bb.GetTop() < mm(OY) or bb.GetRight() > mm(OX + W) or bb.GetBottom() > mm(OY + H): out.append(f.GetReference())
    return out


# ---- schematic: the same parts and nets as hub-board.kicad_sch, linked to the PCB footprints (same UUID paths), so
# "Update PCB from Schematic" matches every part and a footprint can be swapped (another plug) in the schematic.
import uuid as _uuid
ROOT_UUID = str(_uuid.uuid5(_uuid.NAMESPACE_URL, "msp-dash/hub-board/root"))
def sym_uuid(ref): return str(_uuid.uuid5(_uuid.NAMESPACE_URL, "msp-dash/hub-board/sym/" + ref))
def write_schematic(path):
    G = 1.27
    _n = [0]
    def uid():
        _n[0] += 1; return str(_uuid.uuid5(_uuid.NAMESPACE_URL, f"msp-dash/hub-board/sch/{_n[0]}"))
    def q(t): return '"' + str(t).replace('\\', '\\\\').replace('"', '\\"') + '"'
    def f(v): return f"{v * G:.2f}".rstrip('0').rstrip('.')
    FONT = "(effects (font (size 1.27 1.27)))"
    HIDE = "(effects (font (size 1.27 1.27)) hide)"
    libs, body = [], []
    col_x, y, col_w, top_margin, bottom = 32, 30, 110, 30, 450   # grid steps; A2 = 467 x 330 steps
    for p in PARTS:
        pins = sorted(p["pads"].items(), key=lambda kv: (len(kv[0]), kv[0]))
        half = (len(pins) + 1) // 2
        left, right = pins[:half], pins[half:]
        nl = max(len(left), len(right), 1)
        wn = max([len(v[0]) for _, v in pins] + [4])
        hw = max(6, (wn + 3) if right else (wn // 2 + 3))   # body half width, steps: room for names on both sides
        hgt = 2 * nl + 2
        if y + hgt + 12 > bottom: col_x += col_w; y = top_margin
        x0, y0 = col_x, y + 4
        name = "hub:" + p["ref"]
        pin_txt = []
        for side, lst in ((-1, left), (1, right)):
            for i, (num, (pname, net)) in enumerate(lst):
                pin_txt.append(f'(pin passive line (at {f(side * (hw + 2))} {f(-2 * i)} {0 if side < 0 else 180}) (length 2.54) (name {q(pname)} {FONT}) (number {q(num)} {FONT}))')
        libs.append(f'(symbol {q(name)} (in_bom yes) (on_board yes)\n'
                    f'  (property "Reference" "U" (at 0 {f(2)} 0) {FONT})\n  (property "Value" {q(p["ref"])} (at 0 0 0) {FONT})\n'
                    f'  (property "Footprint" "" (at 0 0 0) {HIDE})\n  (property "Datasheet" "" (at 0 0 0) {HIDE})\n'
                    f'  (symbol {q(p["ref"] + "_0_1")} (rectangle (start {f(-hw)} {f(1)}) (end {f(hw)} {f(-2 * nl + 1)}) (stroke (width 0.254) (type default)) (fill (type background))))\n'
                    f'  (symbol {q(p["ref"] + "_1_1")} ' + " ".join(pin_txt) + '))')
        su = sym_uuid(p["ref"])
        pu = " ".join(f'(pin {q(num)} (uuid {uid()}))' for num, _ in pins)
        body.append(f'(symbol (lib_id {q(name)}) (at {f(x0)} {f(y0)} 0) (unit 1) (in_bom yes) (on_board yes) (dnp no) (uuid {su})\n'
                    f'  (property "Reference" {q(p["ref"])} (at {f(x0)} {f(y0 - 3)} 0) {FONT})\n'
                    f'  (property "Value" {q(p["value"])} (at {f(x0)} {f(y0 + 2 * nl + 1)} 0) {FONT})\n'
                    f'  (property "Footprint" {q(p["fp"])} (at {f(x0)} {f(y0)} 0) {HIDE})\n'
                    f'  (property "Datasheet" "" (at {f(x0)} {f(y0)} 0) {HIDE})\n  {pu}\n'
                    f'  (instances (project "hub-board" (path {q("/" + ROOT_UUID)} (reference {q(p["ref"])}) (unit 1)))))')
        for side, lst in ((-1, left), (1, right)):
            for i, (num, (pname, net)) in enumerate(lst):
                px, py = x0 + side * (hw + 2), y0 + 2 * i
                if not net:
                    body.append(f'(no_connect (at {f(px)} {f(py)}) (uuid {uid()}))'); continue
                ex = px + side * 3
                body.append(f'(wire (pts (xy {f(px)} {f(py)}) (xy {f(ex)} {f(py)})) (stroke (width 0) (type default)) (uuid {uid()}))')
                body.append(f'(label {q(net)} (at {f(ex)} {f(py)} {0 if side > 0 else 180}) (fields_autoplaced) (effects (font (size 1.27 1.27)) (justify {"left" if side > 0 else "right"} bottom)) (uuid {uid()}))')
        y += hgt + 10
    body.append(f'(text "MSP-DASH hub carrier rev C: generated by tools/gen_hub_board.py. Pins with the same label are connected." (at {f(20)} {f(18)} 0) (effects (font (size 2 2)) (justify left bottom)) (uuid {uid()}))')
    sch = (f'(kicad_sch (version 20230121) (generator eeschema)\n  (uuid {ROOT_UUID})\n  (paper "A1")\n'
           f'  (title_block (title "MSP-DASH hub carrier") (rev "C") (comment 1 "Generated by tools/gen_hub_board.py"))\n'
           '  (lib_symbols\n' + "\n".join(libs) + '\n  )\n' + "\n".join(body) + '\n  (sheet_instances (path "/" (page "1")))\n)\n')
    open(path, "w").write(sch)
    if col_x * G > 841: raise SystemExit("schematic wider than the A1 sheet")

# ---- routing in: Freerouting's .ses (coordinates in 0.1 um, y up) -> tracks and vias
def sexp(text):
    tokens, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c in "()": tokens.append(c); i += 1
        elif c.isspace(): i += 1
        elif c == '"':
            j = text.index('"', i + 1); tokens.append(text[i + 1:j]); i = j + 1
        else:
            j = i
            while j < n and not text[j].isspace() and text[j] not in "()": j += 1
            tokens.append(text[i:j]); i = j
    def parse(k):
        out = []
        while k < len(tokens):
            t = tokens[k]
            if t == "(": sub, k = parse(k + 1); out.append(sub)
            elif t == ")": return out, k + 1
            else: out.append(t); k += 1
        return out, k
    return parse(0)[0][0]
def find(node, name):
    return [c for c in node if isinstance(c, list) and c and c[0] == name]
def import_ses(b, path):
    ses = sexp(open(path).read())
    routes = find(ses, "routes")[0]
    res = find(routes, "resolution")[0]; scale = float(res[2]) * (1000 if res[1] == "um" else 1)   # units per mm
    nets = {b.FindNet(n).GetNetname(): b.FindNet(n) for n in []}
    tw = {}
    for ps in find(find(routes, "library_out")[0], "padstack") if find(routes, "library_out") else []:
        pass
    ntr = nvia = 0
    for net in find(find(routes, "network_out")[0], "net"):
        ni = b.FindNet(net[1])
        for w in find(net, "wire"):
            path_ = find(w, "path")[0]
            layer = pcbnew.F_Cu if path_[1] == "F.Cu" else pcbnew.B_Cu
            width = float(path_[2]) / scale
            pts = [float(v) for v in path_[3:]]
            for k in range(0, len(pts) - 2, 2):
                t = pcbnew.PCB_TRACK(b); t.SetLayer(layer); t.SetWidth(mm(width)); t.SetNet(ni)
                t.SetStart(pcbnew.VECTOR2I(mm(pts[k] / scale), mm(-pts[k + 1] / scale)))
                t.SetEnd(pcbnew.VECTOR2I(mm(pts[k + 2] / scale), mm(-pts[k + 3] / scale)))
                b.Add(t); ntr += 1
        for v in find(net, "via"):
            via = pcbnew.PCB_VIA(b); via.SetPosition(pcbnew.VECTOR2I(mm(float(v[2]) / scale), mm(-float(v[3]) / scale)))
            via.SetWidth(mm(0.9)); via.SetDrill(mm(0.45)); via.SetNet(ni); b.Add(via); nvia += 1
    return ntr, nvia

def finish(pcb, ses):
    b = pcbnew.LoadBoard(pcb)
    ntr, nvia = import_ses(b, ses)
    print(f"routing in: {ntr} track segments, {nvia} vias")
    # ground on both layers
    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
        z = pcbnew.ZONE(b); z.SetLayer(layer); z.SetNet(b.FindNet("GND"))
        z.SetLocalClearance(mm(0.4)); z.SetMinThickness(mm(0.3))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL); z.SetThermalReliefGap(mm(0.5)); z.SetThermalReliefSpokeWidth(mm(0.5))
        ol = z.Outline(); ol.NewOutline()
        for x, y in ((0.5, 0.5), (W - 0.5, 0.5), (W - 0.5, H - 0.5), (0.5, H - 0.5)): ol.Append(mm(OX + x), mm(OY + y))
        b.Add(z)
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())
    # labels: what plugs in where, on the silkscreen
    SHORT = LBL
    for f in b.GetFootprints():
        if f.GetReference() in SHORT:   # a short label on the silkscreen: what plugs in where
            v = f.Value(); v.SetText(SHORT[f.GetReference()]); v.SetLayer(pcbnew.F_SilkS); v.SetVisible(True)
            v.SetTextSize(pcbnew.VECTOR2I(mm(0.9), mm(0.9))); v.SetTextThickness(mm(0.15))
    t = pcbnew.PCB_TEXT(b); t.SetText("MSP-DASH hub carrier rev C"); t.SetLayer(pcbnew.F_SilkS)
    t.SetTextSize(pcbnew.VECTOR2I(mm(1.5), mm(1.5))); t.SetTextThickness(mm(0.25)); t.SetPosition(P(40, 4)); b.Add(t)
    b.SetFileName(pcb); pcbnew.SaveBoard(pcb, b)
    rpt = os.path.join(OUT, "drc.rpt")
    pcbnew.WriteDRCReport(b, rpt, pcbnew.EDA_UNITS_MILLIMETRES, True)
    print("saved", pcb, "| DRC report", rpt)

def dsn_classes(path):
    """Wider tracks for the router: power 1.5 mm (about 3 A), gauge coil wires 0.8 mm; the rest stays 0.5 mm."""
    import re
    t = open(path).read()
    m = re.search(r'\(class kicad_default "" (.*?)\n\s*\(circuit', t, re.S)
    names = re.findall(r'"[^"]*"|\S+', m.group(1))
    def keep(n): return n.strip('"') not in POWER_NETS + COIL_NETS
    rest = " ".join(n for n in names if keep(n))
    t = t[:m.start(1)] + rest + t[m.end(1):]
    extra = ""
    for cname, nets, w in (("power", POWER_NETS, 1500), ("coils", COIL_NETS, 800)):
        extra += (f'    (class {cname} ' + " ".join(nets) + '\n      (circuit\n        (use_via Via[0-1]_900:450_um)\n      )\n'
                  f'      (rule\n        (width {w})\n        (clearance 400)\n      )\n    )\n')
    i = t.index('(class kicad_default')
    t = t[:i] + extra.lstrip() + '    ' + t[i:]
    open(path, "w").write(t)

if __name__ == "__main__":
    if sys.argv[1:2] == ["finish"]:
        finish(os.path.join(OUT, "hub-board.kicad_pcb"), sys.argv[2] if len(sys.argv) > 2 else os.path.join(OUT, "hub-board.ses")); sys.exit(0)
    os.makedirs(OUT, exist_ok=True)
    pcb = os.path.join(OUT, "hub-board.kicad_pcb")
    if sys.argv[1:] == ["place"]:
        b = build()
        for f in b.GetFootprints(): f.BuildCourtyardCaches()
        ov, off = courtyard_overlaps(b), outside(b)
        print(f"{len(PARTS)} parts, {b.GetNetCount() - 1} nets")
        if ov: print("COURTYARD OVERLAPS:", ov)
        if off: print("OUTSIDE THE BOARD:", off)
        b.SetFileName(pcb); pcbnew.SaveBoard(pcb, b)
        dsn = os.path.join(OUT, "hub-board.dsn")
        pcbnew.ExportSpecctraDSN(b, dsn)
        dsn_classes(dsn)
        write_schematic(os.path.join(OUT, "hub-board.kicad_sch"))
        print("saved", pcb)
        if ov or off: sys.exit(1)
