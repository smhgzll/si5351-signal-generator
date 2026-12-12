#include "Si5351Synth.h"
#include "Modulator.h"
#include <utility/AvrI2c.h>

static const uint8_t I2C_ADDR = 0x60 << 1;   // 8 bit yazma adresi, +1 = okuma

// register adresleri (AN619)
static const uint8_t REG_STATUS   = 0;
static const uint8_t REG_OEB      = 3;
static const uint8_t REG_PLL_SRC  = 15;
static const uint8_t REG_CLK_CTRL = 16;
static const uint8_t REG_PLL      = 26;   // PLLA, +8 = PLLB
static const uint8_t REG_MS       = 42;   // MS0, +8 = MS1 ...
static const uint8_t REG_RESET    = 177;
static const uint8_t REG_XTAL_CL  = 183;

static const uint32_t DIV4_ABOVE_HZ = 150000000UL;  // üstünde tek seçenek: VCO / 4
static const uint32_t FRAC_MAX      = 1048575UL;    // 20 bit payda
static const uint8_t  INFEASIBLE    = 100;

// Bu VCO'nun üstündeki kanal PLLA'ya alınır: ölçtüğümüz çipte PLLA'nın kilit
// sınırı PLLB'den ~20 MHz yüksek çıktı.
static const uint32_t PREFER_PLLA_ABOVE_HZ = 1100000000UL;

static const uint32_t DEVIATIONS[DEV_COUNT] = { 1000, 2500, 5000, 12500, 25000, 75000 };

// Seviye 0..4 (kapalı, 2, 4, 6, 8 mA) için 50 ohm'da yaklaşık tepe-tepe gerilim, x10 mV.
// VK3HN'in 14 MHz ölçümleri.
static const uint8_t LEVEL_AMPL[5] = { 0, 60, 100, 160, 220 };

// ---------------------------------------------------------------- kanal

uint32_t Channel::deviationHz() const {
  // düşük frekanslarda VCO'yu en fazla %2 oynat
  return min(DEVIATIONS[dev], hz / 50);
}

uint8_t Channel::amMinLevel() const { return drive - min(depth, drive); }

uint8_t Channel::amDepthPct() const {
  uint16_t hi = LEVEL_AMPL[drive + 1], lo = LEVEL_AMPL[amMinLevel()];
  return 100 * (hi - lo) / (hi + lo);
}

// ---------------------------------------------------------------- I2C

// Ekran kütüphanesinin TWI sınıfı: beklemeli, zaman aşımlı, Wire gerektirmez.
static AvrI2c i2c;

static void writeRegs(uint8_t reg, const uint8_t *data, uint8_t len) {
  I2cLock lock;
  bool ok = i2c.start(I2C_ADDR) && i2c.write(reg);
  while (ok && len--) ok = i2c.write(*data++);
  i2c.stop();
}

static void writeReg(uint8_t reg, uint8_t val) { writeRegs(reg, &val, 1); }

static uint8_t readReg(uint8_t reg) {
  I2cLock lock;
  uint8_t val = 0xFF;
  if (!(i2c.start(I2C_ADDR) && i2c.write(reg) &&
        i2c.repeatedStart(I2C_ADDR | 1) && i2c.read(&val, true))) val = 0xFF;
  i2c.stop();
  return val;
}

// ---------------------------------------------------------------- hesap

// num/den (< 1) için paydası 20 bite sığan en iyi b/c (sürekli kesir açılımı).
static void bestFraction(uint32_t num, uint32_t den, uint32_t &b, uint32_t &c) {
  uint32_t p0 = 1, q0 = 0, p1 = 0, q1 = 1;
  while (num != 0) {
    uint32_t a = den / num;
    uint32_t r = den % num;
    uint32_t t = (FRAC_MAX - q0) / q1;
    if (a > t) {
      if (2 * t >= a) { p1 = t * p1 + p0; q1 = t * q1 + q0; }
      break;
    }
    uint32_t p = a * p1 + p0, q = a * q1 + q0;
    p0 = p1; q0 = q1; p1 = p; q1 = q;
    den = num; num = r;
  }
  b = p1; c = q1;
}

// a + b/c oranını P1/P2/P3 register düzenine yerleştirir.
static void packRatio(uint32_t a, uint32_t b, uint32_t c, uint8_t *out) {
  uint32_t f  = 128UL * b / c;
  uint32_t p1 = 128UL * a + f - 512UL;
  uint32_t p2 = 128UL * b - c * f;
  out[0] = c >> 8;
  out[1] = c;
  out[2] = (p1 >> 16) & 0x03;
  out[3] = p1 >> 8;
  out[4] = p1;
  out[5] = ((c >> 12) & 0xF0) | ((p2 >> 16) & 0x0F);
  out[6] = p2 >> 8;
  out[7] = p2;
}

// hi/lo oranını en iyi kesirle kodlar. Tam sayı oranda true döner.
static bool encodeRatio(uint32_t hi, uint32_t lo, uint8_t *out) {
  uint32_t a = hi / lo, b, c;
  bestFraction(hi % lo, lo, b, c);
  if (b == c) { a++; b = 0; c = 1; }   // 1'e yuvarlandı
  packRatio(a, b, c, out);
  return b == 0;
}

// Sabit paydalı kodlama: FM sırasında yalnızca P1/P2'nin alt byte'ları değişsin.
static void encodeFixed(uint32_t hi, uint32_t lo, uint8_t *out) {
  uint32_t b = (uint64_t)(hi % lo) * FRAC_MAX / lo;
  packRatio(hi / lo, b, FRAC_MAX, out);
}

// Düşük frekansları R bölücüyle 1 MHz üstüne taşır, R üssünü döner.
static uint8_t scaleByR(uint32_t &hz) {
  uint8_t r = 0;
  while (hz < 1000000UL && r < 7) { hz <<= 1; r++; }
  return r;
}

// PLL'i tek başına kullanan kanalın VCO'su: çift tam sayı bölücü = en düşük jitter.
static uint32_t soloVco(uint32_t hz) {
  if (hz > DIV4_ABOVE_HZ) return hz * 4;
  scaleByR(hz);
  return ((Si5351Synth::VCO_SPEC_MAX / hz) & ~1UL) * hz;
}

// Bir PLL'e düşen kanalların VCO'su ve maliyeti (küçük = iyi).
static uint8_t groupCost(const Channel *ch, uint8_t members, uint32_t &vco) {
  uint32_t hi = 0, lo = 0;
  uint8_t n = 0;
  bool fm = false;
  for (uint8_t i = 0; i < Si5351Synth::CHANNELS; i++) {
    if (!(members & (1 << i))) continue;
    n++;
    if (ch[i].mod == MOD_FM) fm = true;
    if (ch[i].hz > hi) { lo = hi; hi = ch[i].hz; }
    else               { lo = ch[i].hz; }
  }

  vco = 0;
  if (n == 0) return 0;
  if (n == 1) { vco = soloVco(hi); return 0; }
  if (n > 2 || fm) return INFEASIBLE;

  // İkisi de yavaş: VCO sabit kalır, birini ayarlamak diğerini etkilemez.
  if (hi <= Si5351Synth::VCO_SPEC_MAX / 8) { vco = Si5351Synth::VCO_SPEC_MAX; return 1; }

  // Hızlı olan VCO'yu belirler, diğeri kesirli bölücüyle uyar.
  vco = soloVco(hi);
  if (hi == lo) return 1;
  scaleByR(lo);
  uint32_t ratio = vco / lo;
  if (ratio < 6) return INFEASIBLE;
  return 2 + (vco > Si5351Synth::VCO_SPEC_MAX ? 1 : 0) + (ratio < 8 ? 2 : 0);
}

// ---------------------------------------------------------------- sınıf

bool Si5351Synth::begin(uint32_t xtalHz) {
  xtal_ = xtalHz;
  pinMode(SDA, INPUT_PULLUP);
  pinMode(SCL, INPUT_PULLUP);
  i2c.begin(true);

  uint32_t t0 = millis();
  while (readReg(REG_STATUS) & 0x80) {   // SYS_INIT (cevap yoksa 0xFF)
    if (millis() - t0 > 200) return false;
  }

  oeb_ = 0xFF;
  writeReg(REG_OEB, oeb_);
  for (uint8_t i = 0; i < 8; i++) writeReg(REG_CLK_CTRL + i, 0x80);
  writeReg(REG_PLL_SRC, 0);              // iki PLL de kristalden
  writeReg(REG_XTAL_CL, 0x92);           // 8 pF

  // Kullanılmayan PLL de kilitli dursun: fişe yeni takılan çipte ayarsız PLL
  // ~340 MHz'de başıboş salınıyor ve durum bitlerini oynatıyor (sahte UNLOCK!).
  uint8_t regs[8];
  encodeRatio(VCO_SPEC_MAX, xtal_, regs);
  for (uint8_t p = 0; p < 2; p++) writeRegs(REG_PLL + 8 * p, regs, 8);
  writeReg(REG_RESET, 0xA0);

  // geçersiz önbellek: ilk apply() her şeyi yazar
  memset(pllRegs_, 0xFF, sizeof(pllRegs_));
  memset(msRegs_, 0xFF, sizeof(msRegs_));
  memset(ctrl_, 0x80, sizeof(ctrl_));
  Modulator::begin();
  return true;
}

bool Si5351Synth::writeIfChanged(uint8_t reg, const uint8_t *data, uint8_t *cache, uint8_t len) {
  if (memcmp(data, cache, len) == 0) return false;
  memcpy(cache, data, len);
  writeRegs(reg, data, len);
  return true;
}

// Açık kanalları iki PLL'e dağıtır. Dönen maske: bit n = CLKn PLLB'de.
uint8_t Si5351Synth::choosePlls(const Channel *ch, uint8_t active, uint32_t *vco) const {
  uint8_t best = NONE, bestCost = INFEASIBLE;
  for (uint8_t mask = 0; mask < (1 << CHANNELS); mask++) {
    if (mask & ~active) continue;
    uint32_t v[2];
    uint8_t cost = groupCost(ch, active & ~mask, v[0]) + groupCost(ch, mask, v[1]);
    if (v[1] > PREFER_PLLA_ABOVE_HZ && v[1] > v[0]) cost++;
    // eşitlikte mevcut dağılım kalsın ki çalışan kanallar kesilmesin
    if (cost < bestCost || (cost == bestCost && best != NONE && mask == (pllB_ & active))) {
      best = mask; bestCost = cost;
      vco[0] = v[0]; vco[1] = v[1];
    }
  }
  return best;
}

void Si5351Synth::apply(const Channel *ch, uint8_t changed) {
  Modulator::stop();
  // kesmenin yazdığı PLL register'ları önbellekle uyuşmuyor
  for (uint8_t p = 0; p < 2; p++) if (fmPll_ & (1 << p)) memset(pllRegs_[p], 0xFF, 8);

  uint8_t active = 0;
  for (uint8_t i = 0; i < CHANNELS; i++) if (ch[i].on) active |= 1 << i;

  uint32_t vco[2] = {0, 0};
  uint8_t mask = choosePlls(ch, active, vco);
  if (mask == NONE) {
    // zaten bekleyen bir kanal varsa o beklemeye devam eder
    if (blocked_ == NONE || !(active & (1 << blocked_))) blocked_ = changed;
    active &= ~(1 << blocked_);
    mask = choosePlls(ch, active, vco);
  } else {
    blocked_ = NONE;
  }

  active_ = active;
  pllB_   = mask;
  fmPll_  = 0;
  for (uint8_t i = 0; i < CHANNELS; i++) {
    if ((active & (1 << i)) && ch[i].mod == MOD_FM) fmPll_ |= 1 << ((mask >> i) & 1);
  }

  // kapanan çıkışlar önce sussun
  uint8_t oeb = ~active;
  if (amCh_ || (oeb_ | oeb) != oeb_) { oeb_ |= oeb; writeReg(REG_OEB, oeb_); }

  bool pllChanged[2], needReset[2] = {false, false};
  uint8_t regs[8];
  for (uint8_t p = 0; p < 2; p++) {
    pllChanged[p] = false;
    vco_[p] = vco[p];
    if (vco[p] == 0) continue;
    if (fmPll_ & (1 << p)) encodeFixed(vco[p], xtal_, regs);
    else                   encodeRatio(vco[p], xtal_, regs);
    pllChanged[p] = writeIfChanged(REG_PLL + 8 * p, regs, pllRegs_[p], 8);
  }

  for (uint8_t i = 0; i < CHANNELS; i++) {
    uint8_t p = (mask >> i) & 1;
    uint8_t ctrl = 0x80;                          // kapalı: güç kesik
    if (active & (1 << i)) {
      uint32_t hz = ch[i].hz;
      uint8_t  r  = scaleByR(hz);
      bool     integer = encodeRatio(vco[p], hz, regs);
      uint16_t ratio   = vco[p] / hz;
      regs[2] |= r << 4;
      if (ratio == 4) regs[2] |= 0x0C;            // DIVBY4 (P1=P2=0, P3=1)
      bool msChanged = writeIfChanged(REG_MS + 8 * i, regs, msRegs_[i], 8);

      ctrl = 0x0C | (ch[i].drive & 0x03) | (p ? 0x20 : 0);
      if (integer && !(ratio & 1)) ctrl |= 0x40;  // MS_INT
      // bölücü ve VCO birlikte değiştiyse ya da kanal PLL'e yeni bağlandıysa
      if ((msChanged && pllChanged[p]) || ((ctrl ^ ctrl_[i]) & 0xA0)) needReset[p] = true;
    }
    if (ctrl != ctrl_[i] || (amCh_ & (1 << i))) { ctrl_[i] = ctrl; writeReg(REG_CLK_CTRL + i, ctrl); }
  }

  uint8_t reset = (needReset[0] ? 0x20 : 0) | (needReset[1] ? 0x80 : 0);
  if (reset) writeReg(REG_RESET, reset);

  if (oeb != oeb_) { oeb_ = oeb; writeReg(REG_OEB, oeb_); }

  startModulation(ch);
}

// Ton tablolarını hazırlar ve kesmeyi başlatır.
void Si5351Synth::startModulation(const Channel *ch) {
  amCh_ = 0;
  for (uint8_t i = 0; i < CHANNELS; i++) {
    if (!(active_ & (1 << i)) || ch[i].mod == MOD_OFF) continue;
    Modulator::Slot &s = Modulator::add((uint16_t)ch[i].tone * TONE_STEP_HZ);

    if (ch[i].mod == MOD_FM) {
      uint8_t  p   = (pllB_ >> i) & 1;
      uint32_t dev = (uint64_t)ch[i].deviationHz() * vco_[p] / ch[i].hz;   // VCO'daki sapma
      uint8_t  first = 7;   // merkezden farklı ilk byte; öncesini göndermeye gerek yok
      for (uint8_t k = 0; k < Modulator::POINTS; k++) {
        uint8_t regs[8];
        encodeFixed(vco_[p] + (int32_t)((int64_t)dev * Modulator::SINE[k] / 127), xtal_, regs);
        memcpy(s.data[k], regs + 3, 5);
        for (uint8_t b = 3; b < first; b++) if (regs[b] != pllRegs_[p][b]) first = b;
      }
      s.reg = REG_PLL + 8 * p + first;
      s.len = 8 - first;
    } else {
      uint8_t lo = ch[i].amMinLevel(), hi = ch[i].drive + 1;
      int16_t mid  = LEVEL_AMPL[hi] + LEVEL_AMPL[lo];   // x2
      int16_t half = LEVEL_AMPL[hi] - LEVEL_AMPL[lo];
      for (uint8_t k = 0; k < Modulator::POINTS; k++) {
        int16_t want = mid + (int32_t)half * Modulator::SINE[k] / 127;
        uint8_t level = lo;
        while (level < hi && want > LEVEL_AMPL[level] + LEVEL_AMPL[level + 1]) level++;
        s.data[k][0] = level;
      }
      s.reg    = REG_CLK_CTRL + i;
      s.len    = 0;
      s.ctrl   = ctrl_[i] & ~0x03;
      s.oebBit = 1 << i;
      amCh_   |= 1 << i;
    }
  }
  Modulator::start(oeb_);
}

Si5351Synth::Status Si5351Synth::status(uint8_t ch) {
  if (ch == blocked_) return NO_PLL;
  if (!(active_ & (1 << ch))) return OFF;
  uint8_t lol = (pllB_ & (1 << ch)) ? 0x40 : 0x20;
  return (readReg(REG_STATUS) & (0x80 | lol)) ? UNLOCKED : LOCKED;
}

uint32_t Si5351Synth::vcoHz(uint8_t ch) const {
  return (active_ & (1 << ch)) ? vco_[(pllB_ >> ch) & 1] : 0;
}
