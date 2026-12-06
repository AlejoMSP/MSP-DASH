# Hardware: what to buy

> **As an Amazon Associate I earn from qualifying purchases.** The Amazon links below carry the project's tag
> (alejomsp-20); buying through them costs you nothing extra and helps the project. Links marked *(not Amazon)* go to the
> maker or a distributor and earn nothing.

Links last checked: 2026-12-06. Sellers change listings: if one is gone, buy the same part (the name in **bold**)
anywhere. Cheap modules (GPS, accelerometer, DHT22) come from many sellers and quality varies; the listings below are
the ones picked for this build, not a guarantee.

## Which ESP32 for which job

Each firmware is built for one exact board. The wrong board does not run it.

| Job | Board it needs | Why exactly this one |
|---|---|---|
| **Hub** (CAN, sensors, OLED, GPS, links the screens) | **ESP32 DevKitC, original ESP32** (ESP32-WROOM-32E or -32D module), 38 pins, 4 MB flash or more. Not an S2, S3, C3 or C6. | The hub firmware uses the original ESP32's CAN controller and its GPIO 34-39, built with `esp32:esp32:esp32`. On the hub carrier board (rev D) its sockets are two 19-pin rows **25.4 mm (1.0") apart**: measure before you buy, some 38-pin clones are 22.9 mm. |
| **Screens** (the round gauges) | **Waveshare ESP32-S3-Touch-AMOLED-1.43** (466 x 466, ESP32-S3R8, 8 MB PSRAM, 16 MB flash) | The only screen the firmware runs on today (SH8601 display). Waveshare's 1.75" (CO5300) is the next one being added; other Waveshare AMOLED boards come one at a time as someone tests them. Some newer 1.43" batches ship with a CO5300 display instead of the SH8601: until that board profile exists, ask the seller which display it has. |
| **Nextion screen driver** (optional 5" screen) | **ESP32 DevKitC, original ESP32** (same as the hub) | Talks to the Nextion over serial and to the hub over ESP-NOW. |
| **Stock gauge driver** (the Miata's tach and speedo) | **ESP32-S3 Super Mini** (`build-aircore.ps1 -S3`) or an **ESP32 DevKitC** (`build-aircore.ps1`), each with two **DRV8833** boards | The aircore firmware builds for either. FUTURE gauge board: **ESP32-S3-DevKitC-1 N16R8**. |

## Screens

| Part | Qty | Link |
|---|---|---|
| **Waveshare ESP32-S3-Touch-AMOLED-1.43**, no case | 1-3 | [Amazon](https://www.amazon.com/dp/B0DT9PSDW6?tag=alejomsp-20) |
| same, with metal case | | [Amazon](https://www.amazon.com/dp/B0DT9NRHRZ?tag=alejomsp-20) |
| **Waveshare ESP32-S3-Touch-AMOLED-1.75** (support coming, see above) | | [Amazon](https://www.amazon.com/dp/B0FBVRTBRC?tag=alejomsp-20); with case [Amazon](https://www.amazon.com/dp/B0FBWDL117?tag=alejomsp-20) |
| microSD card, 4-32 GB (center screen, for logging) | 1 | any brand |

## Hub

| Part | Qty | Link |
|---|---|---|
| **ESP32-DevKitC-32E** (Espressif, the reference board) | 1 | [Amazon](https://www.amazon.com/dp/B09MQJWQN2?tag=alejomsp-20) |
| **SN65HVD230 CAN board** (CJMCU-230, 3.3 V; not the 5 V MCP2551) | 1 | [Amazon (5 pack)](https://www.amazon.com/dp/B0D9T9Z5TG?tag=alejomsp-20) |
| **SG-IO-E017 MCP23017 board** (the 45 x 25 mm one, not the smaller SG-IO-E017-**A**) | 1 | [Amazon](https://www.amazon.com/dp/B0FBGDB6FG?tag=alejomsp-20) |
| **Adafruit ADS1115** (4-channel 16-bit ADC) | 1 | [Amazon](https://www.amazon.com/dp/B09BY8R7GC?tag=alejomsp-20) |
| **Adafruit MAX31856** (thermocouple, EGT; hub 81 on) | 1 | [Amazon](https://www.amazon.com/dp/B01LZBBI7D?tag=alejomsp-20) |
| **K-type EGT probe**, 1/8" NPT | 1 | [Amazon](https://www.amazon.com/dp/B00LCWRRE2?tag=alejomsp-20) |
| **Ebyte E07-M1101D-SMA** (CC1101 433 MHz, TPMS; comes with an antenna) | 1 | [Amazon](https://www.amazon.com/dp/B07P8S9M4W?tag=alejomsp-20) |
| **GT-U7 GPS** (NEO-6M compatible; comes with a small antenna) | 1 | [Amazon (2 pack)](https://www.amazon.com/dp/B08ZSMPPP6?tag=alejomsp-20) |
| Active GPS antenna, SMA male, magnetic, 3 m | 1 | [Amazon](https://www.amazon.com/dp/B00LXRQY9A?tag=alejomsp-20) |
| u.FL to SMA female bulkhead pigtail, 15 cm (GPS to the enclosure wall) | 1 | [Amazon (4 pack)](https://www.amazon.com/dp/B01CWJ5JS4?tag=alejomsp-20) |
| **0.96" OLED, SSD1306, 128 x 64, I2C** (warning lamps in the dash) | 1 | [Amazon](https://www.amazon.com/dp/B00O2KDQBE?tag=alejomsp-20) |
| **GY-521 MPU-6050** (accelerometer, 8-pin) | 1 | [Amazon (5 pack)](https://www.amazon.com/dp/B07RXQGGJX?tag=alejomsp-20) |
| **DHT22 / AM2302 on a 3-pin board** (cabin temperature) | 1 | [Amazon (2 pack)](https://www.amazon.com/dp/B096LT84F6?tag=alejomsp-20) |
| **Pololu D36V28F5** (5 V 3.2 A regulator) | 1 | [Amazon](https://www.amazon.com/dp/B0BJKVWR2D?tag=alejomsp-20) |
| **Pololu D36V6F3** (3.3 V 600 mA, the outside 3.3 V on the rev D board) | 1 | [pololu.com](https://www.pololu.com/search?query=D36V6F3) *(not Amazon)* |

## Sensors on the car

| Part | Qty | Link |
|---|---|---|
| **NJK-5002C hall sensor** (vehicle speed, wired to rusEFI) | 1 | [Amazon (4 pack)](https://www.amazon.com/dp/B09B4S1RZC?tag=alejomsp-20) |

## Stock gauge driver

| Part | Qty | Link |
|---|---|---|
| **ESP32-S3 Super Mini** | 1 | [Amazon (5 pack)](https://www.amazon.com/dp/B0FW4X3NRY?tag=alejomsp-20) |
| **DRV8833 dual H-bridge board** | 2 | [Amazon (5 pack)](https://www.amazon.com/dp/B08ZSM5ZC1?tag=alejomsp-20) |
| FUTURE: **ESP32-S3-DevKitC-1 N16R8** | 1 | [Amazon](https://www.amazon.com/dp/B0GVSQXBK3?tag=alejomsp-20) |

## Optional 5" screen

| Part | Qty | Link |
|---|---|---|
| **Nextion NX8048P050-011C** (5" Intelligent, capacitive) | 1 | [Amazon](https://www.amazon.com/dp/B0B95TRTRD?tag=alejomsp-20) |
| ESP32 DevKitC to drive it | 1 | [Amazon](https://www.amazon.com/dp/B09MQJWQN2?tag=alejomsp-20) |

## Wiring, connectors, enclosures

| Part | Qty | Link |
|---|---|---|
| **Molex Mini-Fit Jr** crimp kit (housings 2-24 pin, terminals, ratchet crimper) | 1 | [Amazon](https://www.amazon.com/dp/B0GCGVNK95?tag=alejomsp-20) |
| Mini-Fit Jr right-angle board headers for the rev D board: 5569-02A2, -04A2 (x5), -08A2, -12A2, -18A2, -20A2 | | DigiKey or Mouser *(not Amazon)* |
| Bourns resettable fuses MF-RG300 (1), MF-RHT200 (2), MF-RHT050 (1); Phoenix MKDS 1,5/2-5.08 terminal (1) | | DigiKey or Mouser *(not Amazon)* |
| Female headers 2.54 mm (module sockets) | | any brand |
| **M3 heat-set inserts, M3 x 5.7** (the enclosures' 4.0 mm holes are sized for these) | 1 bag | [Amazon](https://www.amazon.com/dp/B08BCRZZS3?tag=alejomsp-20) |
| Cat5e cable (accelerometer and DHT22 runs: twisted pairs suit I2C) | a few m | any brand |
| PETG or ASA filament (enclosures) | | any brand |

The full board parts list (resistors, diodes, capacitors) is in `hardware/hub-board/README.md`.
