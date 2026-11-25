// Simulasi deteksi gempa: MPU9265 (accelerometer) -> TFT ST7735 1,8"
// Wiring sama dengan diagram sebelumnya: SCK 18, SDA/MOSI 23, A0/DC 16 | I2C SDA 21, SCL 22
// Library: Adafruit GFX Library + Adafruit ST7735 and ST7789 Library
// Buzzer aktif: kaki + ke GPIO12, kaki - ke GND
// Catatan: ini simulasi buat belajar, bukan alat peringatan gempa sungguhan.

#include <Wire.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

#define TFT_CS  5   // kalau layar gelap/putih, colok CS ke GPIO5 lalu ganti jadi 5
#define TFT_DC  16
#define TFT_RST 17
#define SDA_PIN 21
#define SCL_PIN 22
#define MPU_ADDR 0x68

#define BUZZER_PIN 12   // GPIO12 pin strapping, kalau ESP32 gagal boot pindah ke GPIO25
#define BEEP_MS    150  // lama nyala dan mati saat bunyi putus-putus

// ambang simpangan dari kondisi diam (satuan g), setel sambil nguji
#define TH_RINGAN 0.05
#define TH_SEDANG 0.20
#define TH_KUAT   0.50

#define JENDELA_MS     100   // puncak guncangan dihitung tiap 100 ms
#define HIT_MASUK      3     // 3 jendela beruntun (0,3 detik) baru dianggap gempa
#define TENANG_KELUAR  20    // 20 jendela tenang (2 detik) baru status gempa padam

Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);

enum Status { S_AMAN, S_GETAR, S_SEDANG, S_KUAT };
int tampilan = -1;
uint16_t bgSekarang = ST77XX_BLACK;
float dasar = 1.0;   // besar tarikan saat diam, diukur waktu kalibrasi

// ---------- I2C ----------

void tulis(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg);
  Wire.write(val);
  Wire.endTransmission();
}

uint8_t baca1(uint8_t reg) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return 0xFF;
  if (Wire.requestFrom((uint8_t)MPU_ADDR, (uint8_t)1) != 1) return 0xFF;
  return Wire.read();
}

// besar total percepatan tiga sumbu, dalam g
bool bacaG(float &g) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)MPU_ADDR, (uint8_t)6) != 6) return false;
  uint8_t b[6];
  for (int i = 0; i < 6; i++) b[i] = Wire.read();
  float x = (int16_t)((b[0] << 8) | b[1]) / 8192.0;   // range +-4 g
  float y = (int16_t)((b[2] << 8) | b[3]) / 8192.0;
  float z = (int16_t)((b[4] << 8) | b[5]) / 8192.0;
  g = sqrt(x * x + y * y + z * z);
  return true;
}

// ---------- tampilan ----------

void gambar(int s) {
  if (s == tampilan) return;
  tampilan = s;
  const char *nama[] = {"AMAN", "GETARAN RINGAN", "GEMPA SEDANG", "GEMPA KUAT"};
  Serial.printf("Status: %s\n", nama[s]);

  tft.setTextWrap(false);
  if (s == S_AMAN) {
    bgSekarang = ST77XX_BLACK;
    tft.fillScreen(bgSekarang);
    tft.setTextColor(ST77XX_GREEN, bgSekarang);
    tft.setTextSize(3);  tft.setCursor(44, 36);  tft.print("AMAN");
    tft.setTextSize(1);  tft.setCursor(29, 76);  tft.print("Tidak ada getaran");
  } else if (s == S_GETAR) {
    bgSekarang = ST77XX_BLACK;
    tft.fillScreen(bgSekarang);
    tft.setTextColor(ST77XX_YELLOW, bgSekarang);
    tft.setTextSize(3);  tft.setCursor(17, 36);  tft.print("GETARAN");
    tft.setTextSize(1);  tft.setCursor(20, 76);  tft.print("Ringan, belum gempa");
  } else {
    bgSekarang = ST77XX_RED;
    tft.fillScreen(bgSekarang);
    tft.setTextColor(ST77XX_WHITE, bgSekarang);
    tft.setTextSize(3);  tft.setCursor(17, 12);  tft.print("BENCANA");
    tft.setCursor(35, 42);  tft.print("GEMPA");
    tft.setTextSize(2);
    if (s == S_SEDANG) { tft.setCursor(44, 80); tft.print("SEDANG"); }
    else               { tft.setCursor(56, 80); tft.print("KUAT"); }
  }
}

// ---------- buzzer ----------

int modeBuzzer = 0;   // 0 mati, 1 putus-putus, 2 bunyi terus

void updateBuzzer() {
  if (modeBuzzer == 0)      digitalWrite(BUZZER_PIN, LOW);
  else if (modeBuzzer == 2) digitalWrite(BUZZER_PIN, HIGH);
  else                      digitalWrite(BUZZER_PIN, ((millis() / BEEP_MS) % 2) ? LOW : HIGH);
}

// ---------- setup & loop ----------

void setup() {
  Serial.begin(115200);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  tft.initR(INITR_BLACKTAB);   // kalau warna aneh, coba INITR_GREENTAB
  tft.setRotation(1);
  tft.fillScreen(ST77XX_BLACK);
  tft.setTextWrap(false);

  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(400000);
  tulis(0x6B, 0x00);   // bangunin sensor
  delay(100);

  uint8_t who = baca1(0x75);
  if (who == 0x00 || who == 0xFF) {
    tft.setTextColor(ST77XX_RED, ST77XX_BLACK);
    tft.setTextSize(1);
    tft.setCursor(0, 0);
    tft.print("MPU tidak terdeteksi");
    while (true) delay(1000);
  }

  tulis(0x1C, 0x08);   // accel +-4 g, cukup buat guncangan keras
  tulis(0x1A, 0x03);   // filter bawaan chip
  tulis(0x1D, 0x03);

  // kalibrasi 2 detik, sensor harus diam
  tft.setTextColor(ST77XX_CYAN, ST77XX_BLACK);
  tft.setTextSize(1);
  tft.setCursor(20, 40);  tft.print("Kalibrasi 2 detik");
  tft.setCursor(20, 56);  tft.print("Jangan digerakkan");
  float total = 0;
  int n = 0;
  for (int i = 0; i < 200; i++) {
    float g;
    if (bacaG(g)) { total += g; n++; }
    delay(10);
  }
  if (n > 0) dasar = total / n;
  Serial.printf("Dasar: %.3f g\n", dasar);

  digitalWrite(BUZZER_PIN, HIGH);   // bip sekali tanda siap sekaligus tes buzzer
  delay(150);
  digitalWrite(BUZZER_PIN, LOW);
}

void loop() {
  static uint32_t tJendela = millis(), tUI = 0;
  static float puncak = 0, terakhir = 0;4
  static int hit = 0, tenang = 0, levelMax = 0;
  static bool gempa = false;
  static uint32_t getarSampai = 0;   // getaran ringan dianggap masih berlangsung sampai waktu ini
  static float gMin = 9, gMax = 0, gJumlah = 0;   // statistik per jendela buat mendeteksi diam
  static int gN = 0, diam = 0;

  updateBuzzer();

  float g;
  if (!bacaG(g)) { delay(50); return; }

  float simpang = fabs(g - dasar);
  if (simpang > puncak) puncak = simpang;
  if (g < gMin) gMin = g;
  if (g > gMax) gMax = g;
  gJumlah += g;
  gN++;

  if (millis() - tJendela >= JENDELA_MS) {
    tJendela = millis();
    int lv = puncak >= TH_KUAT ? 3 : puncak >= TH_SEDANG ? 2 : puncak >= TH_RINGAN ? 1 : 0;
    terakhir = puncak;
    puncak = 0;
    if (lv >= 1) getarSampai = millis() + 1000;   // tahan 1 detik biar buzzer dan layar nggak kedip-kedip

    // sensor benar-benar diam (jitter kecil) selama 0,5 detik: patokan digeser ke posisi sekarang
    if (gN > 0) {
      float rata = gJumlah / gN;
      diam = ((gMax - gMin) < 0.03) ? diam + 1 : 0;
      if (diam >= 5) dasar += 0.3 * (rata - dasar);
    }
    gMin = 9; gMax = 0; gJumlah = 0; gN = 0;

    if (!gempa) {
      hit = (lv >= 2) ? hit + 1 : 0;
      if (hit >= HIT_MASUK) {
        gempa = true;
        tenang = 0;
        levelMax = lv;
      }
    } else {
      if (lv > levelMax) levelMax = lv;
      tenang = (lv < 2) ? tenang + 1 : 0;
      if (tenang >= TENANG_KELUAR) {
        gempa = false;
        hit = 0;
        levelMax = 0;
      }
    }

    bool getar = millis() < getarSampai;
    if (gempa) gambar(levelMax >= 3 ? S_KUAT : S_SEDANG);
    else       gambar(getar ? S_GETAR : S_AMAN);

    // buzzer: gempa = bunyi terus, getaran = putus-putus, tenang = mati
    modeBuzzer = gempa ? 2 : (getar ? 1 : 0);
  }

  // angka simpangan, diperbarui tiap 200 ms biar layar nggak berat
  if (millis() - tUI > 200 && tampilan >= 0) {
    tUI = millis();
    tft.setTextSize(1);
    tft.setTextColor(ST77XX_WHITE, bgSekarang);
    tft.setCursor(20, 112);
    tft.printf("Simpangan %.2f g  ", terakhir);
  }

  delay(5);
}
