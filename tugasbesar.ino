// Smart Komplek: deteksi gempa (MPU9265) + TFT ST7735 + RFID RC522 + servo gerbang + 3 button
// Board: ESP32 DevKit biasa
//
// Wiring TFT   : SCK 18, SDA/MOSI 23, A0/DC 16, RST 17, CS 5
// Wiring MPU   : SDA 21, SCL 22
// Wiring RC522 : SS 4, RST 27, SCK 18, MOSI 23, MISO 19 (3.3V, jangan 5V)
// Servo        : sinyal GPIO13, merah 5V, coklat GND
// Buzzer aktif : + ke GPIO12, - ke GND (kalau ESP32 gagal boot pindah ke GPIO25)
// Button       : BTN1 GPIO32, BTN2 GPIO33, BTN3 GPIO26, kaki satunya ke GND
//
// Library: Adafruit GFX, Adafruit ST7735 and ST7789, MFRC522, ESP32Servo
// Catatan: ini simulasi buat belajar, bukan alat peringatan gempa sungguhan.

#include <Wire.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <MFRC522.h>
#include <ESP32Servo.h>

#define TFT_CS  5
#define TFT_DC  16
#define TFT_RST 17
#define SDA_PIN 21
#define SCL_PIN 22
#define MPU_ADDR 0x68

#define BUZZER_PIN 25
#define BEEP_MS    150

#define RFID_SS   4
#define RFID_RST  27
#define SERVO_PIN 13

#define BTN1 32
#define BTN2 33
#define BTN3 26

#define SERVO_TUTUP     0      // sudut gerbang tertutup, setel sesuai miniatur
#define SERVO_BUKA      90     // sudut gerbang terbuka
#define GERBANG_BUKA_MS 3000   // gerbang menahan buka selama 3 detik

// ambang simpangan dari kondisi diam (satuan g), setel sambil nguji
#define TH_RINGAN 0.05
#define TH_SEDANG 0.20
#define TH_KUAT   0.50

#define JENDELA_MS     100   // puncak guncangan dihitung tiap 100 ms
#define HIT_MASUK      3     // 3 jendela beruntun (0,3 detik) baru dianggap gempa
#define TENANG_KELUAR  20    // 20 jendela tenang (2 detik) baru status gempa padam

Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
MFRC522 rfid(RFID_SS, RFID_RST);
Servo servoGerbang;

enum Status { S_AMAN, S_GETAR, S_SEDANG, S_KUAT };
int tampilan = -1;
uint16_t bgSekarang = ST77XX_BLACK;
float dasar = 1.0;   // besar tarikan saat diam, diukur waktu kalibrasi

// isi dengan UID kartu kamu, lihat di Serial Monitor waktu kartu ditempel
const byte KARTU_OK[][4] = {
  {0xDE, 0xAD, 0xBE, 0xEF},
  {0x12, 0x34, 0x56, 0x78}
};
const int JML_KARTU = sizeof(KARTU_OK) / sizeof(KARTU_OK[0]);

bool gerbangBuka = false;
bool modeGempa = false;          // dipakai buat buka gerbang otomatis saat gempa
uint32_t gerbangTutupAt = 0;
uint32_t tolakSampai = 0;
int gateTampil = -1;             // 0 tutup, 1 buka, 2 ditolak

bool mute = false;
uint32_t simSampai = 0;          // simulasi gempa aktif sampai waktu ini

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
  gateTampil = -1;   // tulisan gerbang digambar ulang setelah layar berganti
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

void gambarGerbang(int st) {
  if (st == gateTampil) return;
  gateTampil = st;
  tft.setTextSize(1);
  tft.setTextColor(ST77XX_WHITE, bgSekarang);
  tft.setCursor(20, 98);
  if (st == 1)      tft.print("Gerbang: BUKA    ");
  else if (st == 2) tft.print("Kartu ditolak   ");
  else              tft.print("Gerbang: TUTUP  ");
}

// ---------- buzzer ----------

int modeBuzzer = 0;   // 0 mati, 1 putus-putus, 2 bunyi terus

void updateBuzzer() {
  if (mute || modeBuzzer == 0) digitalWrite(BUZZER_PIN, LOW);
  else if (modeBuzzer == 2)    digitalWrite(BUZZER_PIN, HIGH);
  else                         digitalWrite(BUZZER_PIN, ((millis() / BEEP_MS) % 2) ? LOW : HIGH);
}

// ---------- RFID & gerbang ----------

void bukaGerbang() {
  servoGerbang.write(SERVO_BUKA);
  gerbangBuka = true;
  Serial.println("Gerbang: BUKA");
}

void tutupGerbang() {
  servoGerbang.write(SERVO_TUTUP);
  gerbangBuka = false;
  Serial.println("Gerbang: TUTUP");
}

bool kartuValid() {
  if (rfid.uid.size != 4) return false;
  for (int k = 0; k < JML_KARTU; k++) {
    bool cocok = true;
    for (int i = 0; i < 4; i++) {
      if (rfid.uid.uidByte[i] != KARTU_OK[k][i]) { cocok = false; break; }
    }
    if (cocok) return true;
  }
  return false;
}

void cekKartu() {
  static uint32_t tBaca = 0;
  if (millis() - tBaca < 150) return;   // cukup 6-7 kali per detik
  tBaca = millis();

  if (!rfid.PICC_IsNewCardPresent()) return;
  if (!rfid.PICC_ReadCardSerial()) return;

  Serial.print("UID:");
  for (byte i = 0; i < rfid.uid.size; i++) Serial.printf(" %02X", rfid.uid.uidByte[i]);
  Serial.println();

  if (kartuValid()) {
    if (!gerbangBuka) bukaGerbang();
    gerbangTutupAt = millis() + GERBANG_BUKA_MS;
  } else {
    tolakSampai = millis() + 1500;
    Serial.println("Kartu tidak dikenal");
  }

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}

void updateGerbang() {
  // saat gempa, gerbang dipaksa buka buat evakuasi
  if (modeGempa) {
    if (!gerbangBuka) bukaGerbang();
    gerbangTutupAt = millis() + GERBANG_BUKA_MS;
  }

  if (gerbangBuka && (int32_t)(millis() - gerbangTutupAt) >= 0) tutupGerbang();

  if (millis() < tolakSampai) gambarGerbang(2);
  else                        gambarGerbang(gerbangBuka ? 1 : 0);
}

// ---------- button ----------

bool tekan(int pin, int idx) {
  static bool lama[3] = {HIGH, HIGH, HIGH};
  static uint32_t t[3] = {0, 0, 0};
  bool now = digitalRead(pin);
  if (now != lama[idx] && millis() - t[idx] > 50) {
    t[idx] = millis();
    lama[idx] = now;
    return now == LOW;   // true cuma saat baru ditekan
  }
  return false;
}

void cekButton() {
  if (tekan(BTN1, 0)) {   // gerbang manual
    if (gerbangBuka) tutupGerbang();
    else { bukaGerbang(); gerbangTutupAt = millis() + GERBANG_BUKA_MS; }
  }
  if (tekan(BTN2, 1)) {   // mute buzzer
    mute = !mute;
    Serial.printf("Buzzer %s\n", mute ? "MUTE" : "AKTIF");
  }
  if (tekan(BTN3, 2)) {   // simulasi gempa 5 detik
    simSampai = millis() + 5000;
    Serial.println("Simulasi gempa 5 detik");
  }
}

// ---------- setup & loop ----------

void setup() {
  Serial.begin(115200);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  pinMode(BTN1, INPUT_PULLUP);
  pinMode(BTN2, INPUT_PULLUP);
  pinMode(BTN3, INPUT_PULLUP);

  tft.initR(INITR_BLACKTAB);   // kalau warna aneh, coba INITR_GREENTAB
  tft.setRotation(1);
  tft.fillScreen(ST77XX_BLACK);
  tft.setTextWrap(false);

  rfid.PCD_Init();

  ESP32PWM::allocateTimer(0);
  servoGerbang.setPeriodHertz(50);
  servoGerbang.attach(SERVO_PIN, 500, 2400);
  servoGerbang.write(SERVO_TUTUP);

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
  static float puncak = 0, terakhir = 0;
  static int hit = 0, tenang = 0, levelMax = 0;
  static bool gempa = false;
  static uint32_t getarSampai = 0;   // getaran ringan dianggap masih berlangsung sampai waktu ini
  static float gMin = 9, gMax = 0, gJumlah = 0;   // statistik per jendela buat mendeteksi diam
  static int gN = 0, diam = 0;

  updateBuzzer();
  cekKartu();
  updateGerbang();
  cekButton();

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

    bool sim = millis() < simSampai;
    bool getar = millis() < getarSampai;
    bool gempaAktif = gempa || sim;
    modeGempa = gempaAktif;

    if (gempaAktif) gambar((sim || levelMax >= 3) ? S_KUAT : S_SEDANG);
    else            gambar(getar ? S_GETAR : S_AMAN);

    // buzzer: gempa = bunyi terus, getaran = putus-putus, tenang = mati
    modeBuzzer = gempaAktif ? 2 : (getar ? 1 : 0);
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