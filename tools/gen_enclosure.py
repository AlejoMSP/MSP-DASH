#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
"""Printable enclosure for the hub carrier board (rev D), made from the board file so every opening lines up.

Reads hardware/hub-board/hub-board.kicad_pcb (KiCad's Python, pcbnew), writes hardware/enclosure/hub-enclosure.scad,
then OpenSCAD makes hub-case.stl and hub-lid.stl:
    python3 tools/gen_enclosure.py           (needs openscad on the PATH for the STLs)
Print in PETG or ASA (PLA goes soft in a hot car), no supports: the case opening up, the lid top down.
- Plug openings are slots from the top of the wall (nothing to bridge); tongues on the lid close them above the plugs.
- Board on four standoffs with M3 heat-set inserts; lid on four corner bosses with M3 heat-set inserts.
- Four mounting tabs at the floor, each with a slot for an M4 screw or a zip tie.
- Lid: holes over the three lights, a pin hole over the reset button (a paper clip presses it), vents over the
  regulator. Labels raised on the walls next to each opening, engraved on the lid.
"""
import os, sys, subprocess
import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
PCB = os.path.join(HERE, "..", "hardware", "hub-board", "hub-board.kicad_pcb")
OUT = os.path.join(HERE, "..", "hardware", "enclosure")
OX, OY = 50.0, 50.0              # the board's corner on the KiCad page (as in gen_hub_board.py)

# ---- sizes, mm ----
T = 2.5          # wall, floor and lid thickness
GAP = 1.0        # board edge to the inside of the wall
STAND = 6.0      # standoff height: floor to the board's underside (room for the solder side)
PCB_T = 1.6
INNER_H = 29.5   # floor top to lid underside
PLUG_TOP = 16.0  # plug openings: from the board's top surface up to here (Mini-Fit Jr housing + latch)

b = pcbnew.LoadBoard(PCB)
def mmv(v): return pcbnew.ToMM(v)
bb = b.GetBoardEdgesBoundingBox()
BW, BH = round(mmv(bb.GetWidth()), 2), round(mmv(bb.GetHeight()), 2)
IW, IH = BW + 2 * GAP, BH + 2 * GAP                 # inside of the case
BOARD_TOP = STAND + PCB_T                            # from the floor's top surface

def X(x): return GAP + x                             # board x -> case X (left to right)
def Y(y): return GAP + (BH - y)                      # board y (down) -> case Y (front to back)

def fp(ref): return b.FindFootprintByReference(ref)
def cy(ref):
    f = fp(ref); f.BuildCourtyardCaches(); c = f.GetCourtyard(pcbnew.F_CrtYd).BBox()
    return mmv(c.GetLeft()) - OX, mmv(c.GetTop()) - OY, mmv(c.GetRight()) - OX, mmv(c.GetBottom()) - OY
def pos(ref): p = fp(ref).GetPosition(); return mmv(p.x) - OX, mmv(p.y) - OY
def pad(ref, num):
    for p in fp(ref).Pads():
        if p.GetNumber() == num: q = p.GetPosition(); return mmv(q.x) - OX, mmv(q.y) - OY

SHORT = {"J10": "MCP", "J11": "INPUTS", "J12": "ADS", "J20": "12V IN", "J21": "POWER OUT",
         "J22": "CAN 1", "J23": "CAN 2", "J24": "OLED", "J25": "MPU", "J26": "DHT22"}
# wall openings: (wall, start along wall, end along wall, z bottom, z top, label, slot from the top?)
# walls: F front (board's bottom edge), R right, B back (board's top edge), L left; "along" = case X for F/B, case Y for L/R
holes = []
for ref, name in SHORT.items():
    l, t, r, btm = cy(ref)
    if btm > BH - 1:   # bottom edge of the board -> front wall
        holes.append(("F", X(l), X(r), BOARD_TOP - 1, BOARD_TOP + PLUG_TOP, name))
    else:              # right edge -> right wall
        holes.append(("R", Y(btm), Y(t), BOARD_TOP - 1, BOARD_TOP + PLUG_TOP, name))
# back wall: the hub's USB-C, the thermocouple terminal (J5), the CC1101's SMA (straight through, in a slot from the top
# so the module can be plugged in from above; the lid's tongue closes it), and a round hole for the GPS antenna's SMA
# bulkhead jack (u.FL-to-SMA pigtail from the GT-U7)
usb_z = BOARD_TOP + 11 + PCB_T + 1.6                  # socket 8.5 + header spacer 2.5, module board, half the USB-C
hub_x = (pad("J1", "19")[0] + pad("J2", "19")[0]) / 2
holes.append(("B", X(hub_x) - 7, X(hub_x) + 7, usb_z - 6, usb_z + 6, "HUB USB"))
el, et, er, eb = cy("J5")
holes.append(("B", X(el), X(er), BOARD_TOP + 1, BOARD_TOP + 13, "EGT"))           # the screw terminal, wire entry at the wall
rf_x = pad("U4", "1")[0] + 3.81                                                  # the E07 module's SMA (centre of its 15 mm side)
rf_z = BOARD_TOP + 11 + 0.8                                                      # on the module board's mid-plane
holes.append(("B", X(rf_x) - 3.4, X(rf_x) + 3.4, rf_z, rf_z + 3.4, "433 ANT"))
SMA = (X(140.0), BOARD_TOP + 14, 6.6)                                            # GPS: round hole in the back wall: x, z, diameter

mount = [pos(f"H{i}") for i in range(1, 5)]
leds = [(pad(f"LED{i}", "1")[0] + 1.27, pad(f"LED{i}", "1")[1], n) for i, n in ((1, "12V"), (2, "5V"), (3, "CAN"))]
btns = [(pad(r, "1")[0] + 3.25, pad(r, "1")[1] + 2.25, n) for r, n in (("SW1", "HUB RESET"),)]
vent = (147.5, 39.0, 165.3, 63.4)   # over the Pololu regulator

def scad():
    L = []
    w = L.append
    w("// MSP-DASH hub enclosure: generated by tools/gen_enclosure.py from the board file. Edit the script, not this file.")
    w(f"T={T}; IW={IW}; IH={IH}; INNER_H={INNER_H}; BOARD_TOP={BOARD_TOP}; STAND={STAND};")
    w("$fn=48; part=\"case\";   // openscad -D part=\\\"lid\\\" for the lid")
    w("OW=IW+2*T; OH=IH+2*T; CASE_H=T+INNER_H; BOSS=10;")
    w("module label(s, h=4) { text(s, size=h, font=\"Liberation Sans:style=Bold\", halign=\"center\", valign=\"center\"); }")
    # wall cut-outs (positions in inner coordinates, walls from -T to 0 / IW to IW+T ...)
    w("module cutouts() {")
    for wall, a, b_, z0, z1, name in holes:
        top = "CASE_H+1"
        if wall == "F": w(f"  translate([{a:.2f}, -T-1, T+{z0:.2f}]) cube([{b_ - a:.2f}, T+2, {top}]);")
        if wall == "R": w(f"  translate([IW-1, {a:.2f}, T+{z0:.2f}]) cube([T+2, {b_ - a:.2f}, {top}]);")
        if wall == "B":
            if name == "433 ANT":   # round bottom for the SMA, open to the top
                w(f"  translate([{(a + b_) / 2:.2f}, IH-1, T+{z0:.2f}]) rotate([-90,0,0]) cylinder(d={b_ - a:.2f}, h=T+2);")
                w(f"  translate([{a:.2f}, IH-1, T+{z0:.2f}]) cube([{b_ - a:.2f}, T+2, {top}]);")
            else: w(f"  translate([{a:.2f}, IH-1, T+{z0:.2f}]) cube([{b_ - a:.2f}, T+2, {top}]);")
    w(f"  translate([{SMA[0]:.2f}, IH-1, T+{SMA[1]:.2f}]) rotate([-90,0,0]) cylinder(d={SMA[2]}, h=T+2);   // GPS antenna SMA jack")
    w("}")
    # tongues on the lid: fill each slot from the top of its opening up to the case top
    w("module tongues() {")
    for wall, a, b_, z0, z1, name in holes:
        h = f"(CASE_H-(T+{z1:.2f}))"
        if wall == "F": w(f"  translate([{a + 0.25:.2f}, -T, T+{z1:.2f}]) cube([{b_ - a - 0.5:.2f}, T, {h}]);")
        if wall == "R": w(f"  translate([IW, {a + 0.25:.2f}, T+{z1:.2f}]) cube([T, {b_ - a - 0.5:.2f}, {h}]);")
        if wall == "B": w(f"  translate([{a + 0.25:.2f}, IH, T+{z1:.2f}]) cube([{b_ - a - 0.5:.2f}, T, {h}]);")
    w("}")
    # raised labels on the outside of the walls, below each opening
    w("module wall_labels() {")
    for wall, a, b_, z0, z1, name in holes:
        c = (a + b_) / 2; z = min(z0 - 3.2, 6) if wall != "B" else (z0 - 3.5 if name != "433 ANT" else z0 - 7)
        hs = 3.2 if b_ - a < 16 else 4
        if wall == "F": w(f"  translate([{c:.2f}, -T, T+{z:.2f}]) rotate([90,0,0]) linear_extrude(0.6) label(\"{name}\", {hs});")
        if wall == "R": w(f"  translate([IW+T, {c:.2f}, T+{z:.2f}]) rotate([90,0,90]) linear_extrude(0.6) label(\"{name}\", {hs});")
        if wall == "B": w(f"  translate([{c:.2f}, IH+T, T+{z:.2f}]) rotate([90,0,180]) linear_extrude(0.6) label(\"{name}\", 3);")
    w(f"  translate([{SMA[0]:.2f}, IH+T, T+{SMA[1] - 6:.2f}]) rotate([90,0,180]) linear_extrude(0.6) label(\"GPS ANT\", 3);")
    w("}")
    w("module corner_bosses(h) { for (p=[[-T,-T],[IW+T,-T],[-T,IH+T],[IW+T,IH+T]]) translate([p[0],p[1],0]) cylinder(d=BOSS, h=h); }")
    w("module tabs() {")
    tabs = [("L", IH * 0.2), ("L", IH * 0.8), ("B", IW - 12), ("F", IW - 12)]
    for side, at in tabs:
        if side == "L": w(f"  translate([-T-14, {at - 10:.2f}, 0]) difference() {{ cube([14.5, 20, 3]); translate([5.5, 5, -1]) hull() {{ cylinder(d=4.5, h=5); translate([0,10,0]) cylinder(d=4.5, h=5); }} }}")
        if side == "B": w(f"  translate([{at - 10:.2f}, IH+T-0.5, 0]) difference() {{ cube([20, 14.5, 3]); translate([5, 9, -1]) hull() {{ cylinder(d=4.5, h=5); translate([10,0,0]) cylinder(d=4.5, h=5); }} }}")
        if side == "F": w(f"  translate([{at - 10:.2f}, -T-14, 0]) difference() {{ cube([20, 14.5, 3]); translate([5, 5.5, -1]) hull() {{ cylinder(d=4.5, h=5); translate([10,0,0]) cylinder(d=4.5, h=5); }} }}")
    w("}")
    # the case
    w("module case() {")
    w("  difference() {")
    w("    union() {")
    w("      translate([-T,-T,0]) cube([OW, OH, CASE_H]);")
    w("      corner_bosses(CASE_H); tabs(); wall_labels();")
    w("    }")
    w("    translate([0,0,T]) cube([IW, IH, INNER_H+1]);   // inside")
    w("    cutouts();")
    w("    for (p=[[-T,-T],[IW+T,-T],[-T,IH+T],[IW+T,IH+T]]) translate([p[0],p[1],CASE_H-6]) cylinder(d=4.0, h=7);   // lid inserts (M3 heat-set)")
    w("  }")
    for x, y in mount:
        w(f"  translate([{X(x):.2f}, {Y(y):.2f}, T]) difference() {{ cylinder(d=7, h=STAND); translate([0,0,1]) cylinder(d=4.0, h=STAND); }}   // board standoff, M3 heat-set insert")
    w("}")
    # the lid (modelled in place, flipped for printing)
    w("module lid() {")
    w("  difference() {")
    w("    union() {")
    w("      translate([-T,-T,CASE_H]) cube([OW, OH, T]);")
    w("      corner_bosses_lid();")
    w("      translate([0.3,0.3,CASE_H-3]) difference() { cube([IW-0.6, IH-0.6, 3]); translate([1.5,1.5,-1]) cube([IW-3.6, IH-3.6, 5]); }   // lip inside the walls")
    w("      tongues();")
    w("    }")
    w("    for (p=[[-T,-T],[IW+T,-T],[-T,IH+T],[IW+T,IH+T]]) translate([p[0],p[1],CASE_H-1]) { cylinder(d=3.4, h=T+2); translate([0,0,T-0.5]) cylinder(d=6.2, h=3); }")
    for x, y, n in leds:
        w(f"    translate([{X(x):.2f}, {Y(y):.2f}, CASE_H-1]) cylinder(d=4, h=T+2);   // light {n}")
        w(f"    translate([{X(x):.2f}, {Y(y) - 5:.2f}, CASE_H+T-0.6]) linear_extrude(1) label(\"{n}\", 2.2);")
    for x, y, n in btns:
        w(f"    translate([{X(x):.2f}, {Y(y):.2f}, CASE_H-1]) cylinder(d=2.5, h=T+2);   // {n}: press with a paper clip")
        w(f"    translate([{X(x):.2f}, {Y(y) - 4.5:.2f}, CASE_H+T-0.6]) linear_extrude(1) label(\"{n}\", 2.2);")
    vx0, vy0, vx1, vy1 = vent
    w(f"    for (k=[0:5]) translate([{X(vx0) + 2:.2f}+k*3, {Y(vy1) + 2:.2f}, CASE_H-1]) cube([1.6, {(vy1 - vy0) - 4:.2f}, T+2]);   // vents over the regulator")
    w(f"    translate([{IW / 2:.2f}, {IH / 2:.2f}, CASE_H+T-0.6]) linear_extrude(1) label(\"MSP-DASH HUB\", 9);")
    w("  }")
    w("}")
    w("module corner_bosses_lid() { for (p=[[-T,-T],[IW+T,-T],[-T,IH+T],[IW+T,IH+T]]) translate([p[0],p[1],CASE_H]) cylinder(d=BOSS, h=T); }")
    w("if (part==\"case\") case();")
    w("if (part==\"lid\") translate([0,0,CASE_H+T]) rotate([180,0,0]) lid();   // top down on the bed")
    w("if (part==\"both\") { color(\"gray\") case(); color(\"white\", 0.6) translate([0,0,25]) lid(); }")
    return "\n".join(L) + "\n"

os.makedirs(OUT, exist_ok=True)
path = os.path.join(OUT, "hub-enclosure.scad")
open(path, "w").write(scad())
print(f"board {BW} x {BH} mm -> case outside {IW + 2 * T:.1f} x {IH + 2 * T:.1f} x {T + INNER_H + T:.1f} mm (with lid), {len(holes)} openings")
print("saved", path)
if "--no-stl" not in sys.argv:
    for part in ("case", "lid"):
        out = os.path.join(OUT, f"hub-{part}.stl")
        r = subprocess.run(["openscad", "-o", out, "-D", f'part="{part}"', path], capture_output=True, text=True)
        print(part, "->", out if r.returncode == 0 else "FAILED\n" + r.stderr[-800:])
