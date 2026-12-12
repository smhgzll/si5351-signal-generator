#include "Modulator.h"

static const uint8_t SLOTS    = 3;
static const uint8_t ADDR_W   = 0x60 << 1;
static const uint8_t REG_OEB  = 3;
static const uint8_t FAST_TWBR = 2;    // modülasyon: 800 kHz (1 MHz'de bu kurulum NACK veriyor)
static const uint8_t MAIN_TWBR = 12;   // ana program: 400 kHz

volatile uint8_t I2cLock::depth = 0;
uint8_t Modulator::count = 0;

const int8_t Modulator::SINE[Modulator::POINTS] = {
    0,  25,  49,  71,  90, 106, 117, 125, 127, 125, 117, 106,  90,  71,  49,  25,
    0, -25, -49, -71, -90,-106,-117,-125,-127,-125,-117,-106, -90, -71, -49, -25
};

static Modulator::Slot slots[SLOTS];
static uint8_t turn = 0;
static uint8_t oebShadow = 0xFF;

// ------------------------------------------------ kesmeyle I2C gönderimi

static volatile bool sending = false;
static uint8_t        txReg, txLen;
static const uint8_t *txData;
static bool           txChainOeb;   // ardından OEB register'ı da yazılacak
static uint8_t        amCtrl;
static Modulator::Slot *txSlot;     // gönderilemezse son durumu geçersiz sayılacak slot

static const uint8_t TW_GO    = _BV(TWINT) | _BV(TWEN) | _BV(TWIE);
static const uint8_t TW_START = TW_GO | _BV(TWSTA);
static const uint8_t TW_STOP  = _BV(TWINT) | _BV(TWEN) | _BV(TWSTO);

static inline void beginSend(uint8_t reg, const uint8_t *data, uint8_t len) {
  txReg = reg; txData = data; txLen = len;
  sending = true;
  TWBR = FAST_TWBR;
  TWCR = TW_START;
}

ISR(TWI_vect) {
  switch (TWSR & 0xF8) {
    case 0x08:                        // START
    case 0x10:                        // tekrarlı START
      TWDR = ADDR_W; TWCR = TW_GO; return;
    case 0x18:                        // adres ACK
      TWDR = txReg; TWCR = TW_GO; return;
    case 0x28:                        // veri ACK
      if (txLen) { txLen--; TWDR = *txData++; TWCR = TW_GO; return; }
      if (txChainOeb) {
        txChainOeb = false;
        txReg = REG_OEB; txData = &oebShadow; txLen = 1;
        TWCR = TW_START; return;
      }
      break;
    default:                          // NACK / hat hatası: bırak, sonraki örnek düzeltir
      txSlot->last = 0xFF;
  }
  TWCR = TW_STOP;
  sending = false;
}

ISR(TIMER1_COMPA_vect) {
  // faz her zaman ilerler: hat meşgulken örnek kaçsa da ton kaymaz
  for (uint8_t i = 0; i < Modulator::count; i++) slots[i].phase += slots[i].step;

  // sıra da her tıkta ilerler, yoksa örnekleme tona kilitlenip hep aynı noktaları atlar
  Modulator::Slot &s = slots[turn];
  if (++turn >= Modulator::count) turn = 0;
  if (I2cLock::depth || sending) return;

  uint8_t        point = s.phase >> 11;           // 65536 / POINTS
  const uint8_t *data  = s.data[point];
  txChainOeb = false;
  txSlot     = &s;
  if (s.len) {
    if (point == s.last) return;
    uint8_t reg = s.reg, len = s.len;
    data += 5 - len;
    if (s.last != 0xFF) {                         // baştaki değişmeyen byte'ları atla
      const uint8_t *prev = s.data[s.last] + 5 - len;
      while (len > 1 && *data == *prev) { data++; prev++; reg++; len--; }
    }
    s.last = point;
    beginSend(reg, data, len);
    return;
  }

  uint8_t level = data[0];
  if (level == s.last) return;
  bool resync = s.last == 0xFF;       // önceki gönderim yarım kalmış olabilir
  s.last = level;
  if (level == 0) {
    oebShadow |= s.oebBit;
    beginSend(REG_OEB, &oebShadow, 1);
  } else {
    txChainOeb = resync || (oebShadow & s.oebBit);
    oebShadow &= ~s.oebBit;
    amCtrl = s.ctrl | (level - 1);
    beginSend(s.reg, &amCtrl, 1);
  }
}

I2cLock::I2cLock() {
  depth = depth + 1;
  if (depth > 1) return;
  for (uint16_t n = 0; sending; n++) {
    if (n > 5000) {                   // hat takıldı: TWI'yi sıfırla
      TWCR = 0;
      sending = false;
      TWCR = _BV(TWEN);
    }
  }
  for (uint16_t n = 0; (TWCR & _BV(TWSTO)) && n < 1000; n++) {}
  TWBR = MAIN_TWBR;
}

// ------------------------------------------------ ana program tarafı

void Modulator::begin() {
  TCCR1A = 0;
  TCCR1B = _BV(WGM12) | _BV(CS10);      // CTC, bölücü yok
  OCR1A  = F_CPU / TICK_HZ - 1;
}

void Modulator::stop() {
  TIMSK1 &= ~_BV(OCIE1A);
  I2cLock lock;             // süren gönderim bitsin
  count = 0;
  turn  = 0;
}

Modulator::Slot &Modulator::add(uint16_t toneHz) {
  Slot &s = slots[count < SLOTS ? count++ : SLOTS - 1];
  s.phase = 0;
  s.step  = ((uint32_t)toneHz << 16) / TICK_HZ;
  s.last  = 0xFF;
  return s;
}

void Modulator::start(uint8_t oeb) {
  oebShadow = oeb;
  if (count == 0) return;
  TCNT1 = 0;
  TIFR1 = _BV(OCF1A);
  TIMSK1 |= _BV(OCIE1A);
}
