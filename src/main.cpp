#include <Wire.h>
#include <EEPROM.h>
#include <si5351.h>
#include "Rotary.h"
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
#define CORRECTION_FACTOR 140150

// FREKANS sınırları
#define MIN_FREQ_HZ  8000UL
#define MAX_FREQ_HZ  160000000UL

// EEPROM yerleşimi
#define EEPROM_FREQ0_ADDR 0
#define EEPROM_FREQ1_ADDR (EEPROM_FREQ0_ADDR + sizeof(uint32_t))
#define EEPROM_FREQ2_ADDR (EEPROM_FREQ1_ADDR + sizeof(uint32_t))
#define EEPROM_STATE_ADDR (EEPROM_FREQ2_ADDR + sizeof(uint32_t))
#define EEPROM_MAGIC 0x42

// ileri deklarasyonlar
void rotaryEncoder();
void drawScreen();
void drawFrequency();
void drawClockHeader();
void setSiFreq(uint32_t hz);
void setSiFreqForClock(uint8_t clk, uint32_t hz);
void changeSelectedDigitValue(int dir);
void changeSelectedDigitPos(int dir);
void handleClockButton(uint8_t pin, uint8_t clkIdx);
void saveFreqToEEPROM(uint8_t clk);
void loadFreqsFromEEPROM();
void saveState();
void loadState();

// global
SSD1306AsciiAvrI2c display;
Si5351 si5351;
Rotary encoder(ENCODER_PIN_A, ENCODER_PIN_B);

volatile int encoderMove = 0;

// Her clock için ayrı frekans
uint32_t clkFreqHz[3] = { 1000000UL, 1000000UL, 1000000UL }; // CLK0/1/2 default 1 MHz
uint32_t currentFreqHz = 1000000UL; // ekranda gösterilen (seçili clock’un aynası)
int selectedDigit = 8;              // 0..8 (9 rakam)

// UI durumları (CLK header)
int  selectedClock = 0;                        // 0..2
bool clkEnabled[3]  = { true, false, false };  // şimdilik sadece CLK0 açık

// Font / ekran sabitleri
const uint8_t CHAR_W   = 6;
const uint8_t SCREEN_W = 128;
const uint8_t SCREEN_H = 64;
const uint8_t ROW_H_1X = 8;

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

void saveFreqToEEPROM(uint8_t clk) {
  EEPROM.put(addrForClk(clk), clkFreqHz[clk]);
}

void loadFreqsFromEEPROM() {
  uint32_t f;

  EEPROM.get(EEPROM_FREQ0_ADDR, f);
  clkFreqHz[0] = (f >= MIN_FREQ_HZ && f <= MAX_FREQ_HZ) ? f : 1000000UL;

  EEPROM.get(EEPROM_FREQ1_ADDR, f);
  clkFreqHz[1] = (f >= MIN_FREQ_HZ && f <= MAX_FREQ_HZ) ? f : 1000000UL;

  EEPROM.get(EEPROM_FREQ2_ADDR, f);
  clkFreqHz[2] = (f >= MIN_FREQ_HZ && f <= MAX_FREQ_HZ) ? f : 1000000UL;
}

void saveState() {
  struct State { uint8_t magic; uint8_t selected; uint8_t mask; uint8_t rsv; } st;
  st.magic   = EEPROM_MAGIC;
  st.selected= (uint8_t)selectedClock;
  st.mask    = (clkEnabled[0]?1:0) | (clkEnabled[1]?2:0) | (clkEnabled[2]?4:0);
  st.rsv     = 0;
  EEPROM.put(EEPROM_STATE_ADDR, st);
}

void loadState() {
  struct State { uint8_t magic; uint8_t selected; uint8_t mask; uint8_t rsv; } st;
  EEPROM.get(EEPROM_STATE_ADDR, st);
  if (st.magic == EEPROM_MAGIC) {
    selectedClock = st.selected % 3;
    clkEnabled[0] = st.mask & 0x01;
    clkEnabled[1] = st.mask & 0x02;
    clkEnabled[2] = st.mask & 0x04;
  }
}

// encoder interrupt
void rotaryEncoder() {
  uint8_t r = encoder.process();
  if (r == DIR_CW) encoderMove = 1;
  else if (r == DIR_CCW) encoderMove = -1;
}

// Merkeze yazdırma yardımcı fonksiyonu (1X/2X + invert)
void centerPrint(const char* txt, uint8_t row, uint8_t scale = 1, bool invert = false) {
  int wpx = (int)strlen(txt) * CHAR_W * (scale == 2 ? 2 : 1);
  int x   = (SCREEN_W - wpx) / 2;
  if (x < 0) x = 0; // taşarsa en sola yasla

  if (scale == 2) display.set2X(); else display.set1X();
  display.setCursor(x, row);
  if (invert) display.setInvertMode(true);
  display.print(txt);
  if (invert) display.setInvertMode(false);
  display.set1X(); // geri dön
}

// Açılış splash (logo gibi metin)
void showSplash(uint16_t ms = 1200, uint8_t gapRows1x = 1) {
  display.clear();

  const uint8_t titleRow = 2;   // 2X başlığın başlangıç satırı
  centerPrint("SG-5351", titleRow, /*scale=*/2, /*invert=*/true);

  // 2X yazı 2 satır kaplar → alt satırı hesapla + boşluk ekle
  uint8_t textRow = titleRow + 2 + gapRows1x; // +2 (2X yüksekliği) + gap
  if (textRow > 7) textRow = 7;               // güvenlik

  centerPrint("Semih Guzelel", textRow, /*scale=*/1, /*invert=*/false);

  delay(ms);
  display.clear();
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

  showSplash(5000);

  // EEPROM'dan yükle
  loadFreqsFromEEPROM();
  loadState();

  // Seçili clock’un frekansını currentFreqHz olarak yansıt
  currentFreqHz = clkFreqHz[selectedClock];

  // si5351 başlat
  si5351.init(SI5351_CRYSTAL_LOAD_8PF, 25000000UL, 0);
  si5351.set_correction(CORRECTION_FACTOR, SI5351_PLL_INPUT_XO);

  // Tüm clock’ların frekansını yaz ve enable durumunu uygula
  setSiFreqForClock(0, clkFreqHz[0]);
  setSiFreqForClock(1, clkFreqHz[1]);
  setSiFreqForClock(2, clkFreqHz[2]);
  si5351.output_enable(SI5351_CLK0, clkEnabled[0]);
  si5351.output_enable(SI5351_CLK1, clkEnabled[1]);
  si5351.output_enable(SI5351_CLK2, clkEnabled[2]);

  // encoder interrupt
  attachInterrupt(digitalPinToInterrupt(ENCODER_PIN_A), rotaryEncoder, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENCODER_PIN_B), rotaryEncoder, CHANGE);

  drawScreen();
}

// --- SADECE HEADERI ÇİZER (1X, row=0) ---
void drawClockHeader() {
  const uint8_t row = 0;
  display.set1X();

  const char* labels[3] = { "CH1", "CH2", "CH3" };

  // 1X fontta her karakter 6px (CHAR_W). Slot metni 5 karakter: " CHx " veya "-CHx-"
  const int slotChars   = 5;
  const int slotW       = slotChars * CHAR_W;  // 5 * 6 = 30 px
  const int gapPx       = 6;                   // segmentler arası boşluk (ayarla)
  const int totalW      = 3 * slotW + 2 * gapPx; // 3 slot + 2 boşluk
  const int x0          = (SCREEN_W - totalW) / 2; // EKRANIN TAM ORTASINA

  auto printSeg = [&](int xpx, uint8_t idx) {
    bool enabled  = clkEnabled[idx];
    bool selected = (selectedClock == (int)idx);

    // 5 KARAKTER SABİT SLOT
    char slot[6];
    if (selected) { // "-CHx-"
      slot[0]='-'; slot[1]='C'; slot[2]='H'; slot[3]='1'+idx; slot[4]='-'; slot[5]='\0';
    } else {        // " CHx "
      slot[0]=' '; slot[1]='C'; slot[2]='H'; slot[3]='1'+idx; slot[4]=' '; slot[5]='\0';
    }

    display.setCursor(xpx, row);
    if (enabled) display.setInvertMode(true);
    display.print(slot);
    if (enabled) display.setInvertMode(false);
  };

  // X pozisyonları: x0, x0 + (slotW+gapPx), x0 + 2*(slotW+gapPx)
  printSeg(x0 + 0 * (slotW + gapPx), 0);
  printSeg(x0 + 1 * (slotW + gapPx), 1);
  printSeg(x0 + 2 * (slotW + gapPx), 2);
}

// --- FREKANS GÖRÜNTÜSÜ (MEVCUT METOD) ---
void drawFrequency() {
  char num[10];
  sprintf(num, "%09lu", currentFreqHz);

  const uint8_t kScale  = 2;
  const uint8_t charW2x = CHAR_W * kScale;

  const uint8_t topChars = 7;  // "ddd.ddd"
  const uint8_t botChars = 4;  // ".ddd"

  const uint8_t gapRows1x    = 1;
  const uint8_t botShiftChars = 1;

  int16_t topX = (SCREEN_W - topChars * charW2x) / 2;
  int16_t botX = ((SCREEN_W - botChars * charW2x) / 2 + botShiftChars * charW2x) + 6;

  const uint8_t rowsTotal1x = SCREEN_H / ROW_H_1X;    // 8
  const uint8_t rowsNeed1x  = 2 * kScale + gapRows1x; // 5

  uint8_t startRow = (rowsTotal1x > rowsNeed1x)
                     ? (uint8_t)(((rowsTotal1x - rowsNeed1x) / 2) + 1)
                     : 0;
  if (startRow + rowsNeed1x > rowsTotal1x)
    startRow = rowsTotal1x - rowsNeed1x;

  const uint8_t topRow2x = startRow;
  const uint8_t botRow2x = startRow + kScale + gapRows1x;

  display.clear();
  display.set2X();

  display.setCursor(topX, topRow2x);

  if (selectedDigit == 0) display.setInvertMode(true);
  display.print(num[0]); display.setInvertMode(false);

  if (selectedDigit == 1) display.setInvertMode(true);
  display.print(num[1]); display.setInvertMode(false);

  if (selectedDigit == 2) display.setInvertMode(true);
  display.print(num[2]); display.setInvertMode(false);

  display.print('.');

  if (selectedDigit == 3) display.setInvertMode(true);
  display.print(num[3]); display.setInvertMode(false);

  if (selectedDigit == 4) display.setInvertMode(true);
  display.print(num[4]); display.setInvertMode(false);

  if (selectedDigit == 5) display.setInvertMode(true);
  display.print(num[5]); display.setInvertMode(false);

  display.setCursor(botX, botRow2x);
  display.print('.');

  if (selectedDigit == 6) display.setInvertMode(true);
  display.print(num[6]); display.setInvertMode(false);

  if (selectedDigit == 7) display.setInvertMode(true);
  display.print(num[7]); display.setInvertMode(false);

  if (selectedDigit == 8) display.setInvertMode(true);
  display.print(num[8]); display.setInvertMode(false);

  display.set1X();
}


// ekranı çiz: önce frekans, sonra header
void drawScreen() {
  drawFrequency();
  drawClockHeader();
}

// --- Seçili clock'a frekans yazan sarmalayıcı (artık sadece seçiliye yazıyor) ---
void setSiFreq(uint32_t hz) {
  setSiFreqForClock((uint8_t)selectedClock, hz);
}

void setSiFreqForClock(uint8_t clk, uint32_t hz) {
  uint64_t f100 = (uint64_t)hz * 100ULL;
  switch (clk) {
    case 0: si5351.set_freq(f100, SI5351_CLK0); break;
    case 1: si5351.set_freq(f100, SI5351_CLK1); break;
    case 2: si5351.set_freq(f100, SI5351_CLK2); break;
  }
  si5351.output_enable((si5351_clock)clk, clkEnabled[clk]);
}

void changeSelectedDigitValue(int dir) {
  uint32_t step = pow10table[selectedDigit];
  uint32_t oldFreq = currentFreqHz;

  if (dir > 0) {
    uint8_t digitVal = (currentFreqHz / step) % 10;
    digitVal++;
    if (digitVal <= 9) {
      uint32_t newFreq =
        (currentFreqHz / (step * 10)) * (step * 10) +
        (uint32_t)digitVal * step +
        (currentFreqHz % step);
      currentFreqHz = newFreq;
    } else {
      uint32_t newFreq =
        (currentFreqHz / (step * 10)) * (step * 10) +
        (currentFreqHz % step);
      currentFreqHz = newFreq;
      if (currentFreqHz + (step * 10) <= MAX_FREQ_HZ) currentFreqHz += (step * 10);
      else currentFreqHz = MAX_FREQ_HZ;
    }
  } else {
    uint8_t digitVal = (currentFreqHz / step) % 10;
    if (digitVal > 0) {
      digitVal--;
      uint32_t newFreq =
        (currentFreqHz / (step * 10)) * (step * 10) +
        (uint32_t)digitVal * step +
        (currentFreqHz % step);
      currentFreqHz = newFreq;
    } else {
      uint32_t newFreq =
        (currentFreqHz / (step * 10)) * (step * 10) +
        9UL * step +
        (currentFreqHz % step);
      currentFreqHz = newFreq;
      if (currentFreqHz >= (step * 10) + MIN_FREQ_HZ) currentFreqHz -= (step * 10);
      else currentFreqHz = MIN_FREQ_HZ;
    }
  }

  if (currentFreqHz > MAX_FREQ_HZ) currentFreqHz = MAX_FREQ_HZ;
  if (currentFreqHz < MIN_FREQ_HZ) currentFreqHz = MIN_FREQ_HZ;

  if (currentFreqHz != oldFreq) {
    // Seçili clock’un frekansını güncelle + EEPROM’a kaydet
    clkFreqHz[selectedClock] = currentFreqHz;
    setSiFreq(currentFreqHz);
    saveFreqToEEPROM((uint8_t)selectedClock);
  }

  drawScreen();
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

// --- Clock buton davranışı (kısa bas = select, >=1s bas = toggle) ---
void handleClockButton(uint8_t pin, uint8_t clkIdx) {
  if (digitalRead(pin) == LOW) {
    unsigned long t0 = millis();
    while (digitalRead(pin) == LOW) {
      if (millis() - t0 >= 1000UL) {
        // UZUN BASIŞ: toggle enable
        clkEnabled[clkIdx] = !clkEnabled[clkIdx];
        si5351.output_enable((si5351_clock)clkIdx, clkEnabled[clkIdx]);
        saveState();
        drawScreen();
        while (digitalRead(pin) == LOW) { /* bekle */ }
        delay(50);
        return;
      }
    }
    // KISA BASIŞ: seç + o clock’un frekansını ekrana/cihaza uygula
    selectedClock = clkIdx;
    currentFreqHz  = clkFreqHz[selectedClock];  // ekrana bu gelecek
    setSiFreq(currentFreqHz);                   // hemen SI5351’de seçili clock’a uygula
    saveState();
    drawScreen();
    delay(150); // debounce
  }
}

void loop() {
  // encoder
  if (encoderMove != 0) {
    int m = encoderMove;
    encoderMove = 0;
    changeSelectedDigitValue(m);
  }

  // digit seçimi butonları
  if (digitalRead(BUTTON_UP) == LOW) {
    changeSelectedDigitPos(+1);
    delay(150);
  }
  if (digitalRead(BUTTON_DOWN) == LOW) {
    changeSelectedDigitPos(-1);
    delay(150);
  }

  if (digitalRead(SWITCH_CMD) == LOW) {
    // ileride başka iş (menü vs.)
    delay(150);
  }

  // CLK0/1/2 butonları
  handleClockButton(BUTTON_CLK0, 0);
  handleClockButton(BUTTON_CLK1, 1);
  handleClockButton(BUTTON_CLK2, 2);
}
