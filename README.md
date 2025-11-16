# Si5351 Signal Generator (PlatformIO / Arduino Nano)

![Device Photo](docs/setup.jpg)

This project is a three‑output digital signal/clock generator built using an **Arduino Nano** and an **Si5351** module.  
It features a **128x64 OLED display**, **rotary encoder**, multiple function buttons, and EEPROM‑stored frequency memory.

---

## ✨ Features

- ✔️ **Si5351-based** 3 independent clock outputs: CLK0, CLK1, CLK2  
- ✔️ Software frequency range: **8 kHz – 160 MHz**  
- ✔️ Digit-by-digit frequency editing with rotary encoder  
- ✔️ Individual **enable/disable** control per clock output  
- ✔️ Frequencies automatically saved to **EEPROM** and restored at boot  
- ✔️ 128×64 OLED display (SSD1306/SH1106 via SSD1306Ascii library)  
- ✔️ Built using **PlatformIO**  
- ✔️ Lightweight, modular, fully open-source

---

## 📦 Hardware Components

- Arduino Nano (ATmega328P)
- Si5351A Clock Generator module (25 MHz crystal)
- 128×64 I2C OLED display (address 0x3C)
- Rotary Encoder (with push)
- 3× clock selection buttons (CLK0 / CLK1 / CLK2)
- UP / DOWN buttons  
- 5V power supply

---

## 🧩 Pin Connections (Arduino Nano)

| Component / Function | Arduino Pin |
|---------------------|-------------|
| Rotary Encoder A    | D3 (INT1)   |
| Rotary Encoder B    | D2 (INT0)   |
| Encoder Push        | D4          |
| Button UP           | D6          |
| Button DOWN         | D5          |
| Button CLK0         | D7          |
| Button CLK1         | D8          |
| Button CLK2         | D9          |
| OLED SDA            | A4          |
| OLED SCL            | A5          |
| Si5351 SDA          | A4          |
| Si5351 SCL          | A5          |
| Power               | 5V / GND    |

---

## 🔧 Software Setup (PlatformIO)

`platformio.ini`:

```ini
[env:nanoatmega328]
platform = atmelavr
board = nanoatmega328
framework = arduino

lib_deps =
  etherkit/Etherkit Si5351 @ 2.2.0
  greiman/SSD1306Ascii
```

Project structure:

```
src/
 ├── main.cpp
 ├── Rotary.h
 └── Rotary.cpp
platformio.ini
README.md
LICENSE
docs/
 └── front.jpg
```

---

## 🖥️ Usage

### 1. Select clock output  
Press CLK0 / CLK1 / CLK2 to select which output you want to edit.

### 2. Adjust frequency  
- Turning the rotary encoder changes the frequency value.  
- Pressing the encoder switches between digits (1 Hz, 10 Hz, 100 Hz, kHz, MHz, etc.)

### 3. Enable / Disable output  
Each clock output can be toggled independently.

### 4. EEPROM memory  
Frequencies are written to EEPROM and restored automatically on power‑up.

---

## 💾 EEPROM Addresses

```cpp
#define EEPROM_FREQ0_ADDR 0
#define EEPROM_FREQ1_ADDR 4
#define EEPROM_FREQ2_ADDR 8
```

Each frequency is a 32‑bit unsigned integer (4 bytes).

---

## ⚙️ Build & Upload

```bash
pio run
pio run --target upload
```

Optional serial monitor:

```bash
pio device monitor
```

---

## 📸 Project Images

Store images inside a `docs` folder.

Example reference:

```markdown
![Device Photo](docs/setup.jpg)
```

---

## 📝 License

This project is released under the **MIT License**.  
See the `LICENSE` file for details.

---
