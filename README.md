# Si5351 Signal Generator (PlatformIO / Arduino Nano)

![Signal generator in a Motorola Radius case next to an SDR receiver tuned to 100 MHz](docs/1.jpeg)

This project is a three‑output digital signal/clock generator built using an **Arduino Nano** and an **Si5351** module.  
It features a **128x64 OLED display**, **rotary encoder**, multiple function buttons, and EEPROM‑stored frequency memory.

---

## ✨ Features

- ✔️ **Si5351-based** 3 independent clock outputs: CLK0, CLK1, CLK2  
- ✔️ Frequency range: **8 kHz – 300 MHz** (overclocked above 200 MHz, see below)  
- ✔️ Own Si5351 driver that spreads the outputs over both PLLs  
- ✔️ Live PLL lock indicator  
- ✔️ Per-channel menu: output level, AM / FM with an internal 50 Hz – 1 kHz tone  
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
  greiman/SSD1306Ascii
```

Project structure:

```
src/
 ├── main.cpp
 ├── Si5351Synth.h
 ├── Si5351Synth.cpp
 ├── Modulator.h
 ├── Modulator.cpp
 ├── Rotary.h
 └── Rotary.cpp
platformio.ini
README.md
LICENSE
docs/
 ├── 1.jpeg, 2.jpeg, 3.jpeg
 └── setup.jpg
```

---

## 🖥️ Usage

The display calls the outputs `CH1`, `CH2` and `CH3`; these are CLK0, CLK1 and CLK2.

### 1. Controls

| Control                         | Main screen                        | Channel menu                  |
|---------------------------------|------------------------------------|-------------------------------|
| Turn the encoder                | Change the highlighted digit       | Change the selected value     |
| UP                              | Highlight the next digit to the left  | Previous row               |
| DOWN                            | Highlight the next digit to the right | Next row                   |
| CLK button of another output, short press | Select that output       | Select that output            |
| CLK button of the selected output, short press, or press the encoder | Open the menu | Close the menu |
| CLK0 / CLK1 / CLK2, hold 1 s    | Turn that output on or off         | Turn that output on or off    |

Changes apply immediately; there is no confirm button. The controls do not respond during the five-second splash screen, but the outputs already run.

### 2. Main screen
- **Top row:** the outputs. Dashes (`-CH1-`) mark the selected one, inverted text means the output is on.
- **Middle:** the frequency in Hz. The encoder changes the inverted digit.
- **Left of the last three digits:** modulation type, tone and deviation or depth, for example `FM 1000Hz` / `5.0 kHz`. Empty when modulation is off.
- **Bottom row:** the [status line](#4-status-line).

### 3. Channel menu
Short-press the CLK button of the selected output again to open its menu. Pressing the encoder does the same if its switch is wired to D4. Each output has its own settings. `Tone` and the last row show `-` while `Mod` is OFF.

| Row       | Values |
|-----------|--------|
| Output    | ON / OFF |
| Power     | 2 / 4 / 6 / 8 mA, roughly -1 / +5 / +8 / +10 dBm into 50 Ω ([measured at 14 MHz by VK3HN](https://vk3hn.wordpress.com/reference/)) |
| Mod       | OFF / AM / FM |
| Tone      | 50 – 1000 Hz in 50 Hz steps |
| Deviation | FM: ±1 / 2.5 / 5 / 12.5 / 25 / 75 kHz, limited to 2 % of the carrier |
| Depth     | AM: about 15 – 100 %, depending on the power setting |

- **AM** steps the output through its drive levels, so the envelope is a staircase. 8 mA gives up to five levels and the cleanest tone; at 2 mA the carrier is simply switched on and off.
- **FM** moves the PLL, so an FM output needs a PLL of its own. With three active outputs, only one can use FM; a second one shows `NO PLL`.
- The outputs are square waves with strong harmonics. Do not connect an antenna without a proper filter and a licence, and use an attenuator in front of an SDR.

**Example, 100 MHz with an FM tone on CH1:**

1. Short-press CLK0. If `-CH1-` is not inverted, hold CLK0 for one second to turn it on.
2. Set the frequency to `100.000.000` with UP / DOWN and the encoder.
3. Short-press CLK0 again to open the menu.
4. Go to `Mod` and turn the encoder to `FM`.
5. Set `Tone` to 1000 Hz and `Deviation` to 75 kHz.
6. Short-press CLK0 to return to the main screen.

Set `Mod` back to `OFF` for a plain carrier.

### 4. Status line
The bottom row shows the selected output, for example `2mA VCO1200+     LOCK`:

| Text      | Meaning |
|-----------|---------|
| `+`       | VCO is above the 900 MHz datasheet limit |
| `LOCK`    | PLL is locked, the frequency is correct |
| `UNLOCK!` | PLL lost lock, the output frequency is **wrong** |
| `NO PLL`  | The other two outputs occupy both PLLs, so this output is off |
| `OFF`     | Output is disabled |

### 5. EEPROM memory  
Settings are written to EEPROM two seconds after the last change and restored automatically on power‑up.

---

## 🚀 Going up to 300 MHz

The datasheet limit is 200 MHz (900 MHz VCO). Above 150 MHz the chip can only divide the VCO by 4, so 300 MHz needs a 1200 MHz VCO.
The limit in this project comes from sweeping the VCO of one module and reading the chip's loss-of-lock bits:

| Output  | VCO      | Result |
|---------|----------|--------|
| 300 MHz | 1200 MHz | Both PLLs locked for 9 min (300 + 300 + 150 MHz, 8 mA), no lock loss |
| 305 MHz | 1220 MHz | PLLB loses lock once the chip is warm |
| 312 MHz | 1248 MHz | Neither PLL locks reliably |

Other modules may differ; change `MAX_FREQ_HZ` in `main.cpp` and watch the lock indicator. Lock only proves that the frequency is right. Output amplitude at these frequencies was not measured.

There are two PLLs for three outputs:

- One or two active outputs: any frequencies, fully independent.
- Three active outputs: two of them share a PLL. If no valid divider exists (for example 300, 290 and 280 MHz), the output being changed is switched off and shows `NO PLL`.

---

## 🔬 Findings

Notes from testing one unit. Register and lock results were read back from the chip. Reception was checked over the air with an RTL-SDR Blog V3 and a short wire on the output, so levels are impressions, not measurements.

### What you see on an SDR

The outputs are square waves, so a 90 MHz output also appears at its odd multiples. 270, 450 and 630 MHz were all visible:

| Frequency | Harmonic | Ideal level |
|-----------|----------|-------------|
| 90 MHz    | 1st      | 0 dB        |
| 270 MHz   | 3rd      | -10 dB      |
| 450 MHz   | 5th      | -14 dB      |
| 630 MHz   | 7th      | -17 dB      |

- **FM deviation grows with the harmonic.** ±75 kHz at 90 MHz becomes ±225 kHz at 270 MHz.
- **Weak copies near 30 and 60 MHz** are probably not transmitted. RTL-SDR tuners also respond to three times the tuned frequency, and 3 × 30 = 90.
- **Below about 24 MHz an RTL-SDR hears very little.** The Blog V3 bypasses its tuner and amplifier there, and a short wire hardly radiates. A 10 MHz AM signal was practically invisible.

### Drive strength

The setting limits how much current the output can deliver. Into a 50 Ω load, 2 to 8 mA is about 11 dB. With a short open wire there was no visible change at 90 MHz, but a clear one at 630 MHz. Without a filter, **2 mA gives the cleanest signal**; use 8 mA for AM, for high frequencies, or when you want the harmonics.

### Deviation and bandwidth

±75 kHz is the broadcast FM deviation. The often quoted 200 kHz is the channel width, not the deviation. Occupied bandwidth is roughly 2 × (deviation + tone):

| Deviation | Width with a 1 kHz tone | Receiver mode |
|-----------|-------------------------|---------------|
| ±2.5 kHz  | 7 kHz                   | NFM, 12.5 kHz channels |
| ±5 kHz    | 12 kHz                  | NFM, 25 kHz channels |
| ±75 kHz   | 152 kHz                 | WFM           |

### Filtering

A low-pass filter removes the harmonics, but each band needs its own. Calculated (not built) example for outputs around 90 MHz, 50 Ω:

```
CLK ──┬── 100 nH ──┬── 100 nH ──┬── out
    33 pF        56 pF        33 pF
      │            │            │
     GND          GND          GND
```

In theory it attenuates 180 MHz by about 24 dB and 270 MHz by about 45 dB.

### Chip and firmware

- **VCO range:** this chip locks from about 342 MHz up to 1220 – 1250 MHz, far beyond the 600 – 900 MHz in the datasheet. The upper limit differs between the two PLLs and drops as the chip warms up.
- **An unconfigured PLL is not idle.** After power-up, the unused PLL ran unlocked and disturbed the status bits, which showed up as a false `UNLOCK!`. The firmware now locks both PLLs at startup.
- **Modulation and CPU load:** tones are sent at 7000 updates per second over 800 kHz I2C (1 MHz failed on this wiring). Waiting for each byte used 96 % of the CPU; sending from the TWI interrupt brought that down to 14 – 36 %.
- **Serial debugging:** 115200 baud is 2.1 % off on a 16 MHz AVR and lost characters in continuous output. 500000 baud is exact and lost none.
- **Encoder switch:** on the unit in the photos it is soldered to RST instead of D4, so pressing it restarts the board. That is why the CLK buttons can open the menu too.

---

## 💾 EEPROM Addresses

```cpp
#define EEPROM_FREQ0_ADDR 0
#define EEPROM_FREQ1_ADDR 4
#define EEPROM_FREQ2_ADDR 8
#define EEPROM_STATE_ADDR 12  // magic, selected output, enable mask, drive strength
#define EEPROM_MOD_ADDR   16  // magic, then mod / tone / deviation / depth per output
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

## 📸 Gallery

<table>
  <tr>
    <td width="50%" valign="top"><img src="docs/1.jpeg" alt="Generator and SDR receiver side by side"><br>100 MHz output received over the air on an RTL-SDR. The generator lives in an old Motorola Radius radio case.</td>
    <td width="50%" valign="top"><img src="docs/2.jpeg" alt="Channel menu on the OLED"><br>Channel menu: 8 mA, FM, ±12.5 kHz deviation, PLL locked.</td>
  </tr>
  <tr>
    <td width="50%" valign="top"><img src="docs/3.jpeg" alt="FM signal on the SDR waterfall"><br>The FM signal in WFM mode, next to broadcast stations.</td>
    <td width="50%" valign="top"><img src="docs/setup.jpg" width="50%" alt="First prototype with loose wires"><br>The first prototype, before it got a case.</td>
  </tr>
</table>

---

## 📝 License

This project is released under the **MIT License**.  
See the `LICENSE` file for details.

---
