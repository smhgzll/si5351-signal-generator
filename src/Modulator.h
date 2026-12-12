// Dahili tonla AM / FM. Timer1 her tıkta bir kanalın sıradaki örneğini seçer,
// byte'ları TWI kesmesi gönderir; işlemci hattı beklemez. Ton tablosu önceden
// hesaplanır. (TWI kesmesini kullandığı için Wire kütüphanesiyle birlikte olmaz.)
#pragma once
#include <Arduino.h>

// I2C hattını ana program kullanırken (Si5351 ayarı, ekran) modülasyon araya girmesin.
// Süren gönderimin bitmesini bekler ve hattı 400 kHz'e alır; iç içe kullanılabilir.
struct I2cLock {
  I2cLock();
  ~I2cLock() { depth = depth - 1; }
  static volatile uint8_t depth;
};

class Modulator {
 public:
  // Bütün modüleli kanalların toplam örnek hızı. En uzun gönderim (7 byte, ~126 us)
  // bir tıka sığmalı; sığmazsa örnekler atlanır ve ton bozulur.
  static const uint16_t TICK_HZ = 7000;
  static const uint8_t  POINTS  = 32;     // ton tablosunun uzunluğu
  static const int8_t   SINE[POINTS];     // -127..127

  struct Slot {
    uint16_t phase, step;
    uint8_t  reg;               // ilk register
    uint8_t  len;               // FM: en fazla gönderilecek byte sayısı, 0 ise AM
    uint8_t  oebBit;            // AM: kanalın OEB biti
    uint8_t  ctrl;              // AM: güç bitleri 0 olan CLKx_CTRL
    uint8_t  last;              // son gönderilen: FM nokta no, AM seviye; 0xFF = bilinmiyor
    uint8_t  data[POINTS][5];   // FM: register'lar; AM: [i][0] = seviye (0 kapalı, 1..4 = 2..8 mA)
  };

  static void begin();
  static void stop();                             // bütün slotları siler
  static Slot &add(uint16_t toneHz);              // start()'tan önce doldurulur
  static void start(uint8_t oeb);                 // oeb: normal durumdaki OEB register'ı
  static bool active() { return count != 0; }

  static uint8_t count;
};
