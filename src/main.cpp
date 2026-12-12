#include <EEPROM.h>
#include "Modulator.h"
#include "Rotary.h"
#include "Si5351Synth.h"
#include "SSD1306Ascii.h"
#include "SSD1306AsciiAvrI2c.h"

// PINLER
#define ENCODER_PIN_A 3
#define ENCODER_PIN_B 2
#define SWITCH_CMD    4
#define BUTTON_UP     6
#define BUTTON_DOWN   5

// YENİ: CLK seçim/toggle butonları (mevcut ayakları değiştirmeden D7-D8-D9)
#define BUTTON_CLK0   7
#define BUTTON_CLK1   8
#define BUTTON_CLK2   9

// I2C
#define I2C_ADDRESS 0x3C

// Si5351
#define CORRECTION_PPB 140150L   // kristal sapması (milyarda bir)
#define XTAL_HZ (25000000UL + 25L * CORRECTION_PPB / 1000L)

// FREKANS sınırları
#define MIN_FREQ_HZ  8000UL
// Datasheet 200 MHz der. Bu çipte PLL kilidi 305-312 MHz'de kopuyor ve çip
// ısındıkça sınır düşüyor; 300 MHz iki PLL yüklüyken de kilitli kalıyor.
#define MAX_FREQ_HZ  300000000UL

// Son değişiklikten bu kadar sonra EEPROM'a yazılır (her tıkta yazıp aşındırmamak için)
#define SAVE_DELAY_MS 2000UL

// EEPROM yerleşimi
#define EEPROM_FREQ0_ADDR 0
#define EEPROM_FREQ1_ADDR (EEPROM_FREQ0_ADDR + sizeof(uint32_t))
#define EEPROM_FREQ2_ADDR (EEPROM_FREQ1_ADDR + sizeof(uint32_t))
#define EEPROM_STATE_ADDR (EEPROM_FREQ2_ADDR + sizeof(uint32_t))
#define EEPROM_MAGIC 0x42
#define EEPROM_MOD_ADDR (EEPROM_STATE_ADDR + 4)   // modülasyon ayarları
#define EEPROM_MOD_MAGIC 0x4D

// ileri deklarasyonlar
void rotaryEncoder();
void drawScreen();
void drawFrequency();
void drawClockHeader();
void drawModulation();
void drawMenu();
void drawStatus();
void applyClocks();
void markDirty();
void changeSelectedDigitValue(int dir);
void changeSelectedDigitPos(int dir);
void toggleMenu();
void changeMenuItem(int dir);
void changeMenuValue(int dir);
void handleClockButton(uint8_t pin, uint8_t clkIdx);
void loadFreqsFromEEPROM();
void saveToEEPROM();
void loadState();

// global
SSD1306AsciiAvrI2c display;
Si5351Synth synth;
Rotary encoder(ENCODER_PIN_A, ENCODER_PIN_B);

volatile int8_t encoderMove = 0;   // birikmiş adım sayısı

// CLK0/1/2: frekans, açık/kapalı, güç, modülasyon, ton (x50 Hz), FM sapma, AM derinlik
Channel clk[3] = {
  { 1000000UL, true,  0, MOD_OFF, TONE_MAX, 2, 3 },
  { 1000000UL, false, 0, MOD_OFF, TONE_MAX, 2, 3 },
  { 1000000UL, false, 0, MOD_OFF, TONE_MAX, 2, 3 },
};
int selectedDigit = 8;              // 0..8 (9 rakam)

// UI durumları (CLK header)
int  selectedClock = 0;                        // 0..2

// Kanal menüsü
enum MenuItem : uint8_t { ITEM_OUTPUT, ITEM_POWER, ITEM_MOD, ITEM_TONE, ITEM_RANGE, ITEM_COUNT };
bool    menuOpen = false;
uint8_t menuItem = ITEM_POWER;

// EEPROM'a yazılmayı bekleyen değişiklik
bool          dirty = false;
unsigned long dirtySince = 0;

// Font / ekran sabitleri
const uint8_t CHAR_W   = 6;
const uint8_t SCREEN_W = 128;
const uint8_t LINE_CHARS = 21;

// Ekranda şu an ne olduğu: yalnızca değişen yerler çizilir
char    shownLine[8][LINE_CHARS + 1];
uint8_t shownInvert = 0;       // bit n: satır n ters
char    shownDigits[10];
int8_t  shownDigit;
uint8_t shownHeader;

// 10^n tablosu
const uint32_t pow10table[9] = {
  100000000UL,10000000UL,1000000UL,100000UL,10000UL,1000UL,100UL,10UL,1UL
};

// --- EEPROM yardımcıları ---
static inline uint16_t addrForClk(uint8_t clk) {
  switch (clk) {
    case 0: return EEPROM_FREQ0_ADDR;
    case 1: return EEPROM_FREQ1_ADDR;
    default: return EEPROM_FREQ2_ADDR;
  }
}

void loadFreqsFromEEPROM() {
  for (uint8_t i = 0; i < 3; i++) {
    uint32_t f;
    EEPROM.get(addrForClk(i), f);
    clk[i].hz = (f >= MIN_FREQ_HZ && f <= MAX_FREQ_HZ) ? f : 1000000UL;
  }
}

// drive: kanal başına 2 bit (eski sürümde hep 0 = 2 mA yazılıyordu, uyumlu)
struct State { uint8_t magic; uint8_t selected; uint8_t mask; uint8_t drive; };
struct ModState { uint8_t mod, tone, dev, depth; };

// EEPROM.put yalnızca değişen byte'ları yazar
void saveToEEPROM() {
  State st = { EEPROM_MAGIC, (uint8_t)selectedClock, 0, 0 };
  for (uint8_t i = 0; i < 3; i++) {
    EEPROM.put(addrForClk(i), clk[i].hz);
    if (clk[i].on) st.mask |= 1 << i;
    st.drive |= clk[i].drive << (2 * i);
  }
  EEPROM.put(EEPROM_STATE_ADDR, st);

  EEPROM.update(EEPROM_MOD_ADDR, EEPROM_MOD_MAGIC);
  for (uint8_t i = 0; i < 3; i++) {
    ModState m = { clk[i].mod, clk[i].tone, clk[i].dev, clk[i].depth };
    EEPROM.put(EEPROM_MOD_ADDR + 1 + i * sizeof(m), m);
  }
  dirty = false;
}

void markDirty() {
  dirty = true;
  dirtySince = millis();
}

void loadState() {
  State st;
  EEPROM.get(EEPROM_STATE_ADDR, st);
  if (st.magic == EEPROM_MAGIC) {
    selectedClock = st.selected % 3;
    for (uint8_t i = 0; i < 3; i++) {
      clk[i].on    = st.mask & (1 << i);
      clk[i].drive = (st.drive >> (2 * i)) & 0x03;
    }
  }

  if (EEPROM.read(EEPROM_MOD_ADDR) != EEPROM_MOD_MAGIC) return;   // eski sürümden geçiş
  for (uint8_t i = 0; i < 3; i++) {
    ModState m;
    EEPROM.get(EEPROM_MOD_ADDR + 1 + i * sizeof(m), m);
    if (m.mod >= MOD_COUNT || m.tone < 1 || m.tone > TONE_MAX || m.dev >= DEV_COUNT || m.depth > 3) continue;
    clk[i].mod   = m.mod;
    clk[i].tone  = m.tone;
    clk[i].dev   = m.dev;
    clk[i].depth = m.depth;
  }
}

// encoder interrupt
void rotaryEncoder() {
  uint8_t r = encoder.process();
  if (r == DIR_CW && encoderMove < 100) encoderMove++;
  else if (r == DIR_CCW && encoderMove > -100) encoderMove--;
}

// --- Ekran yardımcıları ---
void clearScreen() {
  I2cLock lock;
  display.clear();
  memset(shownLine, 0, sizeof(shownLine));
  memset(shownDigits, 0, sizeof(shownDigits));
  shownDigit  = -1;
  shownHeader = 0xFF;
}

void printAt(uint8_t x, uint8_t row, const char* txt, uint8_t scale = 1, bool invert = false) {
  I2cLock lock;
  if (scale == 2) display.set2X(); else display.set1X();
  display.setCursor(x, row);
  display.setInvertMode(invert);
  display.print(txt);
  display.setInvertMode(false);
}

// Merkeze yazdırma (1X/2X + invert)
void centerPrint(const char* txt, uint8_t row, uint8_t scale = 1, bool invert = false) {
  int x = (SCREEN_W - (int)strlen(txt) * CHAR_W * scale) / 2;
  printAt(x < 0 ? 0 : x, row, txt, scale, invert);   // taşarsa en sola yasla
}

// Satırın ilk 'width' karakterini yazar, kalanı boşlukla doldurur; aynısı zaten
// ekrandaysa dokunmaz.
void printLine(uint8_t row, const char* txt, bool invert = false, uint8_t width = LINE_CHARS) {
  char line[LINE_CHARS + 1];
  uint8_t n = 0;
  while (n < width && txt[n]) { line[n] = txt[n]; n++; }
  while (n < width) line[n++] = ' ';
  line[n] = '\0';
  bool wasInvert = shownInvert & (1 << row);
  if (wasInvert == invert && strcmp(line, shownLine[row]) == 0) return;

  strcpy(shownLine[row], line);
  if (invert) shownInvert |= 1 << row; else shownInvert &= ~(1 << row);
  printAt(1, row, line, 1, invert);
}

// Açılış splash (logo gibi metin)
void showSplash(uint16_t ms = 1200, uint8_t gapRows1x = 1) {
  clearScreen();

  const uint8_t titleRow = 2;   // 2X başlığın başlangıç satırı
  centerPrint("SG-5351", titleRow, /*scale=*/2, /*invert=*/true);

  // 2X yazı 2 satır kaplar → alt satırı hesapla + boşluk ekle
  uint8_t textRow = titleRow + 2 + gapRows1x; // +2 (2X yüksekliği) + gap
  if (textRow > 7) textRow = 7;               // güvenlik

  centerPrint("Semih Guzelel", textRow, /*scale=*/1, /*invert=*/false);

  delay(ms);
  clearScreen();
}

void setup() {
  pinMode(ENCODER_PIN_A, INPUT_PULLUP);
  pinMode(ENCODER_PIN_B, INPUT_PULLUP);
  pinMode(SWITCH_CMD,   INPUT_PULLUP);
  pinMode(BUTTON_UP,    INPUT_PULLUP);
  pinMode(BUTTON_DOWN,  INPUT_PULLUP);

  // CLK buton pinleri
  pinMode(BUTTON_CLK0,  INPUT_PULLUP);
  pinMode(BUTTON_CLK1,  INPUT_PULLUP);
  pinMode(BUTTON_CLK2,  INPUT_PULLUP);

  display.begin(&SH1106_128x64, I2C_ADDRESS);
  display.setFont(Adafruit5x7);
  display.clear();

  // EEPROM'dan yükle
  loadFreqsFromEEPROM();
  loadState();

  // si5351 başlat (splash'ten önce: çıkışlar beklemesin)
  while (!synth.begin(XTAL_HZ)) {
    centerPrint("No Si5351!", 3);
    delay(500);
  }
  applyClocks();

  showSplash(5000);

  // encoder interrupt
  attachInterrupt(digitalPinToInterrupt(ENCODER_PIN_A), rotaryEncoder, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENCODER_PIN_B), rotaryEncoder, CHANGE);

  drawScreen();
}

// --- SADECE HEADERI ÇİZER (1X, row=0) ---
void drawClockHeader() {
  const uint8_t row = 0;

  uint8_t header = selectedClock;
  for (uint8_t i = 0; i < 3; i++) if (clk[i].on) header |= 4 << i;
  if (header == shownHeader) return;
  shownHeader = header;

  // 1X fontta her karakter 6px (CHAR_W). Slot metni 5 karakter: " CHx " veya "-CHx-"
  const int slotChars   = 5;
  const int slotW       = slotChars * CHAR_W;  // 5 * 6 = 30 px
  const int gapPx       = 6;                   // segmentler arası boşluk (ayarla)
  const int totalW      = 3 * slotW + 2 * gapPx; // 3 slot + 2 boşluk
  const int x0          = (SCREEN_W - totalW) / 2; // EKRANIN TAM ORTASINA

  auto printSeg = [&](int xpx, uint8_t idx) {
    bool enabled  = clk[idx].on;
    bool selected = (selectedClock == (int)idx);

    // 5 KARAKTER SABİT SLOT
    char slot[6];
    if (selected) { // "-CHx-"
      slot[0]='-'; slot[1]='C'; slot[2]='H'; slot[3]='1'+idx; slot[4]='-'; slot[5]='\0';
    } else {        // " CHx "
      slot[0]=' '; slot[1]='C'; slot[2]='H'; slot[3]='1'+idx; slot[4]=' '; slot[5]='\0';
    }

    printAt(xpx, row, slot, 1, enabled);
  };

  // X pozisyonları: x0, x0 + (slotW+gapPx), x0 + 2*(slotW+gapPx)
  printSeg(x0 + 0 * (slotW + gapPx), 0);
  printSeg(x0 + 1 * (slotW + gapPx), 1);
  printSeg(x0 + 2 * (slotW + gapPx), 2);
}

// --- FREKANS GÖRÜNTÜSÜ (2X: üstte "ddd.ddd", altta ".ddd") ---
// Yalnızca değişen haneleri çizer; tam silme yok, titreme yok.
void drawFrequency() {
  const uint8_t charW2x = CHAR_W * 2;
  const uint8_t topX    = (SCREEN_W - 7 * charW2x) / 2;
  const uint8_t botX    = (SCREEN_W - 4 * charW2x) / 2 + charW2x + 6;
  const uint8_t topRow  = 2;
  const uint8_t botRow  = 4;   // iki satır bitişik; 1. ve 6. satır boşluk payı

  char num[10];
  sprintf(num, "%09lu", clk[selectedClock].hz);

  if (shownDigits[0] == '\0') {  // ilk çizim: noktalar
    printAt(topX + 3 * charW2x, topRow, ".", 2);
    printAt(botX, botRow, ".", 2);
  }

  for (int8_t i = 0; i < 9; i++) {
    bool wasSel = (i == shownDigit), isSel = (i == selectedDigit);
    if (num[i] == shownDigits[i] && wasSel == isSel) continue;

    char digit[2] = { num[i], '\0' };
    if (i < 6) printAt(topX + (i + (i >= 3 ? 1 : 0)) * charW2x, topRow, digit, 2, isSel);
    else       printAt(botX + (i - 5) * charW2x, botRow, digit, 2, isSel);
  }

  memcpy(shownDigits, num, sizeof(shownDigits));
  shownDigit = selectedDigit;
}

// "2.5 kHz" / "160 Hz" ya da "57%"; modülasyon kapalıysa "-"
void formatRange(const Channel &c, char* out, uint8_t size) {
  uint32_t dev = c.deviationHz();
  if (c.mod == MOD_AM)      snprintf(out, size, "%u%%", c.amDepthPct());
  else if (c.mod != MOD_FM) snprintf(out, size, "-");
  else if (dev < 1000)      snprintf(out, size, "%lu Hz", dev);
  else                      snprintf(out, size, "%lu.%lu kHz", dev / 1000, dev % 1000 / 100);
}

// --- MODÜLASYON ÖZETİ: alt frekans satırının solundaki boşlukta iki kısa satır ---
void drawModulation() {
  const Channel &c = clk[selectedClock];
  const uint8_t width = 9;   // sağında ".ddd" başlıyor
  char tone[width + 1] = "", range[12] = "";
  if (c.mod != MOD_OFF) {
    snprintf(tone, sizeof(tone), "%s %uHz", c.mod == MOD_AM ? "AM" : "FM", c.tone * TONE_STEP_HZ);
    formatRange(c, range, sizeof(range));
  }
  printLine(4, tone, false, width);
  printLine(5, range, false, width);
}

// --- KANAL MENÜSÜ (satır 2..6) ---
void drawMenu() {
  static const char* const modText[]   = { "OFF", "AM", "FM" };
  static const char* const powerText[] = { "2mA ~-1dBm", "4mA ~+5dBm", "6mA ~+8dBm", "8mA ~+10dBm" };
  const Channel &c = clk[selectedClock];

  for (uint8_t item = 0; item < ITEM_COUNT; item++) {
    const char* label = "";
    char value[13] = "-";
    switch (item) {
      case ITEM_OUTPUT: label = "Output"; strcpy(value, c.on ? "ON" : "OFF"); break;
      case ITEM_POWER:  label = "Power";  strcpy(value, powerText[c.drive]);  break;
      case ITEM_MOD:    label = "Mod";    strcpy(value, modText[c.mod]);      break;
      case ITEM_TONE:
        label = "Tone";
        if (c.mod != MOD_OFF) snprintf(value, sizeof(value), "%u Hz", c.tone * TONE_STEP_HZ);
        break;
      case ITEM_RANGE:
        label = c.mod == MOD_AM ? "Depth" : "Deviation";
        formatRange(c, value, sizeof(value));
        break;
    }
    char line[LINE_CHARS + 1];
    snprintf(line, sizeof(line), "%-9s%12s", label, value);
    printLine(2 + item, line, item == menuItem);
  }
}

// --- ALT SATIR: sürüş gücü, VCO (MHz) ve PLL durumu ---
void drawStatus() {
  static const char* const text[] = { "OFF", "LOCK", "UNLOCK!", "NO PLL" };

  uint8_t  ch  = (uint8_t)selectedClock;
  uint16_t vco = synth.vcoHz(ch) / 1000000UL;
  char line[LINE_CHARS + 1];
  snprintf(line, sizeof(line), "%umA VCO%4u%c %8s",
           2 * (clk[ch].drive + 1), vco,
           vco > Si5351Synth::VCO_SPEC_MAX / 1000000UL ? '+' : ' ',   // '+' = spec üstü
           text[synth.status(ch)]);
  printLine(7, line);
}

// ekranı çiz
void drawScreen() {
  drawClockHeader();
  if (menuOpen) {
    drawMenu();
  } else {
    drawFrequency();
    drawModulation();
  }
  drawStatus();
}

// --- Kanalları çipe uygula ---
void applyClocks() {
  synth.apply(clk, (uint8_t)selectedClock);
}

void changeSelectedDigitValue(int dir) {
  uint32_t step = pow10table[selectedDigit];
  uint32_t &hz  = clk[selectedClock].hz;
  uint32_t old  = hz;

  if (dir > 0) hz = (MAX_FREQ_HZ - hz > step) ? hz + step : MAX_FREQ_HZ;
  else         hz = (hz - MIN_FREQ_HZ > step) ? hz - step : MIN_FREQ_HZ;

  if (hz != old) {
    applyClocks();
    markDirty();
  }
}

// --- Menü: seçili CLK butonu ya da encoder butonu açar/kapatır, UP/DOWN satır seçer,
//     encoder değeri değiştirir ---
void toggleMenu() {
  menuOpen = !menuOpen;
  clearScreen();
  drawScreen();
}

void changeMenuItem(int dir) {
  menuItem = (menuItem + ITEM_COUNT + dir) % ITEM_COUNT;
  drawScreen();
}

static uint8_t stepValue(uint8_t v, int dir, uint8_t lo, uint8_t hi) {
  return constrain((int)v + dir, (int)lo, (int)hi);
}

void changeMenuValue(int dir) {
  Channel &c = clk[selectedClock];
  switch (menuItem) {
    case ITEM_OUTPUT: c.on    = dir > 0; break;
    case ITEM_POWER:  c.drive = stepValue(c.drive, dir, 0, 3); break;
    case ITEM_MOD:    c.mod   = stepValue(c.mod, dir, 0, MOD_COUNT - 1); break;
    case ITEM_TONE:
      if (c.mod == MOD_OFF) return;
      c.tone = stepValue(c.tone, dir, 1, TONE_MAX);
      break;
    case ITEM_RANGE:
      if (c.mod == MOD_FM) c.dev = stepValue(c.dev, dir, 0, DEV_COUNT - 1);
      // derinlik en fazla güç kademesi kadar inebilir; görünmeyen basamaklarda oyalanma
      else if (c.mod == MOD_AM) c.depth = stepValue(min(c.depth, c.drive), dir, 0, c.drive);
      else return;
      break;
  }
  applyClocks();
  markDirty();
}

void changeSelectedDigitPos(int dir) {
  if (dir > 0) {
    selectedDigit--;
    if (selectedDigit < 0) selectedDigit = 8;
  } else {
    selectedDigit++;
    if (selectedDigit > 8) selectedDigit = 0;
  }
  drawScreen();
}

// Buton basılı mı? Bırakıldı saymak için 20 ms boyunca kesintisiz HIGH ister (sıçrama filtresi).
bool isDown(uint8_t pin) {
  for (uint8_t i = 0; i < 20; i++) {
    if (digitalRead(pin) == LOW) return true;
    delay(1);
  }
  return false;
}

// --- Clock buton davranışı: kısa bas = seç, zaten seçiliyse menüyü aç/kapat; >=1s bas = çıkışı aç/kapat ---
void handleClockButton(uint8_t pin, uint8_t clkIdx) {
  if (digitalRead(pin) == HIGH) return;

  unsigned long t0 = millis();
  while (isDown(pin)) {
    if (millis() - t0 >= 1000UL) {
      // UZUN BASIŞ: toggle enable
      clk[clkIdx].on = !clk[clkIdx].on;
      synth.apply(clk, clkIdx);
      markDirty();
      drawScreen();
      while (isDown(pin)) { /* bırakılmasını bekle */ }
      return;
    }
  }

  // KISA BASIŞ
  if (selectedClock == clkIdx) {
    toggleMenu();
  } else {
    selectedClock = clkIdx;
    markDirty();
    drawScreen();
  }
}

void loop() {
  // encoder
  noInterrupts();
  int8_t moves = encoderMove;
  encoderMove = 0;
  interrupts();
  if (moves != 0) {
    void (*change)(int) = menuOpen ? changeMenuValue : changeSelectedDigitValue;
    for (; moves > 0; moves--) change(+1);
    for (; moves < 0; moves++) change(-1);
    drawScreen();
  }

  // UP/DOWN: hane seçimi, menüde satır seçimi
  if (digitalRead(BUTTON_UP) == LOW) {
    if (menuOpen) changeMenuItem(-1); else changeSelectedDigitPos(+1);
    delay(150);
  }
  if (digitalRead(BUTTON_DOWN) == LOW) {
    if (menuOpen) changeMenuItem(+1); else changeSelectedDigitPos(-1);
    delay(150);
  }

  // encoder butonu: yalnızca basıldığı anda (pin takılı kalsa da program akar)
  static bool swWasDown = true;
  bool swDown = digitalRead(SWITCH_CMD) == LOW;
  if (swDown != swWasDown) {
    swWasDown = swDown;
    if (swDown) toggleMenu();
    delay(50); // debounce
  }

  // CLK0/1/2 butonları
  handleClockButton(BUTTON_CLK0, 0);
  handleClockButton(BUTTON_CLK1, 1);
  handleClockButton(BUTTON_CLK2, 2);

  // PLL kilidini izle (okuma modülasyondan bir örnek çalar, o yüzden modülasyonda seyrek)
  static unsigned long lastStatus = 0;
  if (millis() - lastStatus >= (Modulator::active() ? 1000UL : 250UL)) {
    lastStatus = millis();
    drawStatus();
  }

  if (dirty && millis() - dirtySince >= SAVE_DELAY_MS) saveToEEPROM();
}
