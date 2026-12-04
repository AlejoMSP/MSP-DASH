# Hub enclosure (for the hub carrier board rev C)

A printable case and lid made from the board file by `tools/gen_enclosure.py`, so every opening lines up with its
plug, port or terminal. Outside 207 x 147 x 34.5 mm with the lid (plus the corner bosses and mounting tabs).

Files: `hub-case.stl`, `hub-lid.stl`, `hub-enclosure.scad` (OpenSCAD, generated), `hub-enclosure-preview.png`.

## Printing

- **PETG or ASA.** PLA goes soft in a car parked in the sun.
- **No supports.** The case prints opening up. The lid prints top down (the STL is already flipped).
- 3 walls (or 1.2 mm), 25 % infill, 0.2 mm layers.

## What is where

- **Front wall:** MCP, INPUTS, ADS, CC1101 and GAUGES plugs. **Right wall:** 12V IN, POWER OUT, CAN 1, CAN 2, OLED,
  MPU, DHT22. The plug openings are slots open at the top, so nothing has to bridge; tongues on the lid close each
  slot above its plug. Labels are raised under each opening.
- **Back wall:** the hub's and the gauge S3's USB-C ports (flash with the lid off or through the slot), the thermocouple
  terminal (EGT), and a 6.6 mm hole for the GPS antenna's SMA bulkhead jack.
- **Lid:** holes over the four lights (12V, 5V, CAN, GAUGES), pin holes over the two reset buttons (press with a paper
  clip, so they cannot be pressed by accident), vents over the 5 V regulator.

## Hardware

| What | How many |
|---|---|
| M3 heat-set inserts (M3 x 5.7, 4.0 mm hole) | 8: four in the board standoffs, four in the corner bosses |
| M3 x 6 screws (board to standoffs) | 4 |
| M3 x 10 screws (lid, into the corner bosses) | 4 |
| M4 screws or zip ties (mounting tabs, slotted) | 4 |

Board standoffs are 6 mm tall (room for the solder side). The board's top sits 7.6 mm above the floor and the lid's
lip leaves about 19 mm above the board: enough for the DevKitC on its socket, the Mini-Fit housings and the 470 uF
capacitor.

## Changing it

Edit `tools/gen_enclosure.py` (wall, gap, heights, which openings) and run it with KiCad's Python and OpenSCAD:

```
python3 tools/gen_enclosure.py
```

It reads `hardware/hub-board/hub-board.kicad_pcb`, so after a board change the openings follow by themselves.
Check before printing: the USB-C slots assume the ESP32s sit on 8.5 mm sockets with their usual 2.5 mm header spacers.
