// Si5351A (3 çıkış) için küçük sürücü.
//
// Etherkit kütüphanesi VCO'yu 900 MHz'de (çıkış <= 225 MHz) kesiyor ve bütün
// kanalları tek PLL'den sürdüğü için aynı anda yalnızca bir kanal 100 MHz'i
// geçebiliyordu. Bu sürücü iki PLL'i açık kanallara dağıtır ve VCO'yu datasheet
// sınırının üstüne çıkarabilir.
#pragma once
#include <Arduino.h>

enum Mod : uint8_t { MOD_OFF, MOD_AM, MOD_FM, MOD_COUNT };

static const uint8_t TONE_STEP_HZ = 50;
static const uint8_t TONE_MAX     = 20;   // x50 Hz = 1 kHz; üç kanal birden modüleliyken de örnekleme yeter
static const uint8_t DEV_COUNT    = 6;    // FM sapma seçenekleri

struct Channel {
  uint32_t hz;
  bool     on;
  uint8_t  drive;   // 0..3 -> 2/4/6/8 mA (AM'de tepe seviye)
  uint8_t  mod;     // Mod
  uint8_t  tone;    // 1..TONE_MAX, x50 Hz
  uint8_t  dev;     // 0..DEV_COUNT-1
  uint8_t  depth;   // AM: tepeden kaç kademe aşağı inileceği - 1 (0..3)

  uint32_t deviationHz() const;   // uygulanan FM sapması (±)
  uint8_t  amMinLevel() const;    // AM'in en düşük seviyesi (0 = kapalı)
  uint8_t  amDepthPct() const;    // yaklaşık AM derinliği
};

class Si5351Synth {
 public:
  static const uint8_t  CHANNELS     = 3;
  static const uint32_t VCO_SPEC_MAX = 900000000UL;  // datasheet üst sınırı

  enum Status : uint8_t {
    OFF,       // kanal kapalı
    LOCKED,    // PLL kilitli, frekans doğru
    UNLOCKED,  // PLL kilitlenemedi: çıkıştaki frekans YANLIŞ
    NO_PLL     // diğer iki kanal PLL'leri tutuyor, çıkış kapatıldı
  };

  // xtalHz: kalibre edilmiş gerçek kristal frekansı. Çip yoksa false döner.
  bool begin(uint32_t xtalHz);

  // Kanalları çipe uygular; yalnızca değişen register'lar yazılır.
  // FM'li kanal bir PLL'i tek başına tutar (yoksa ortağı da modüle olurdu).
  // Üç kanal iki PLL'e sığmazsa 'changed' kanalı kapatılır, diğerleri bozulmaz.
  void apply(const Channel *ch, uint8_t changed);

  Status   status(uint8_t ch);
  uint32_t vcoHz(uint8_t ch) const;

 private:
  static const uint8_t NONE = 0xFF;

  uint8_t choosePlls(const Channel *ch, uint8_t active, uint32_t *vco) const;
  void    startModulation(const Channel *ch);
  bool    writeIfChanged(uint8_t reg, const uint8_t *data, uint8_t *cache, uint8_t len);

  uint32_t xtal_    = 25000000UL;
  uint32_t vco_[2]  = {0, 0};
  uint8_t  active_  = 0;      // bit n: CLKn çalışıyor
  uint8_t  pllB_    = 0;      // bit n: CLKn PLLB'de
  uint8_t  blocked_ = NONE;   // PLL bulamayan kanal
  uint8_t  fmPll_   = 0;      // bit p: PLL p'yi FM kesmesi yazıyor
  uint8_t  amCh_    = 0;      // bit n: CLKn gücünü AM kesmesi yazıyor

  // çipteki son değerler
  uint8_t pllRegs_[2][8];
  uint8_t msRegs_[CHANNELS][8];
  uint8_t ctrl_[CHANNELS];
  uint8_t oeb_;
};
