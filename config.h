#pragma once

#include <Arduino.h>

// ============================================================================
// 1. KONFIGURASI PIN & ALAMAT I2C
// ============================================================================
#define I2C_SDA_PIN         21
#define I2C_SCL_PIN         22
#define I2C_CLOCK_HZ        100000UL

#define INA219_ADDR_IN      0x40    // Kanal A: Sisi Generator (A0=GND, A1=GND)
#define INA219_ADDR_OUT     0x41    // Kanal B: Sisi Output Step-Up (A0=VCC, A1=GND)
#define LCD_I2C_ADDR        0x27    // Layar LCD Karakter 16x2
#define CAL_BUTTON_PIN      0       // Tombol BOOT ESP32 untuk kalibrasi 3*sigma

// ============================================================================
// 2. KONSTANTA TIMING & TAPIS ADAPTIVE EMA
// ============================================================================
#define TS_SAMPLE_MS        100     // Siklus pencuplikan serempak (10 Hz)
#define TPUB_CYCLE_COUNT    5       // Publikasi setiap 5 x 100 ms = 500 ms

#define EMA_ALPHA_MIN       0.15f   // Bobot kondisi tunak (steady-state)
#define EMA_ALPHA_MAX       0.75f   // Bobot kondisi transien cepat
#define TH_VGEN_TRANSIENT   0.15f   // Ambang transien V_gen (V)
#define TH_VOUT_TRANSIENT   0.15f   // Ambang transien V_out (V)
#define TH_IIN_TRANSIENT    2.00f   // Ambang transien I_in (mA)
#define TH_IOUT_TRANSIENT   1.50f   // Ambang transien I_out (mA)

// ============================================================================
// 3. PARAMETER MODEL POLINOMIAL QUIESCENT & HIDROLIK DEFAULT
// ============================================================================
// I_offset(V_gen) = a*V_gen^2 + b*V_gen + c
#define DEFAULT_POLY_A      0.078f
#define DEFAULT_POLY_B     -3.720f
#define DEFAULT_POLY_C      39.000f
#define DEFAULT_DEADBAND_3S 0.240f  // Batas mati dinamis 3*sigma (mA)

#define WATER_DENSITY       997.0f  // kg/m^3
#define GRAVITY_ACCEL       9.81f   // m/s^2
#define DEFAULT_HEAD_M      1.20f   // Tinggi jatuh efektif (m)
#define DEFAULT_FLOW_LPM    6.50f   // Debit bukaan penuh (L/menit)

// ============================================================================
// 4. KONFIGURASI WI-FI ACCESS POINT & LOG BUFFER
// ============================================================================
#define AP_SSID             "PLTA-Monitor"
#define AP_PASS             " "
#define LOG_CAPACITY        1200    // Log 10 menit (1200 sampel @ 500 ms)

// ============================================================================
// 5. STRUKTUR DATA TELEMETRI & STATUS DIAGNOSTIK
// ============================================================================
enum DiagStatus : uint8_t {
  DIAG_NORMAL = 0,
  DIAG_CONVERTER_DROPOUT = 1,
  DIAG_IMPEDANCE_COLLAPSE = 2,
  DIAG_SENSOR_ERROR = 3
};

struct SystemTelemetry {
  float vGen, iInRaw, iOffset, iInClean, pIn;
  float vOut, iOut, pOut;
  float pHid, pLoss, etaTurbin, etaConv, etaTotal;
  uint32_t skewUs, inaErrCount, uptimeSec;
  DiagStatus diag;
  bool inaAOnline, inaBOnline;
  float polyA, polyB, polyC, deadband3Sigma, flowLpm, headM;
};

struct LogEntry {
  uint32_t timeMs;
  float vGen, iInClean, pIn, vOut, iOut, pOut, etaConv, pLoss;
  uint8_t diag;
};

// Deklarasi variabel sinkronisasi global (didefinisikan di plta_monitoring.ino)
extern SemaphoreHandle_t xDataMutex;
extern SystemTelemetry g_tel;
extern volatile bool g_triggerCalibrate;