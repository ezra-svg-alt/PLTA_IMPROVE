/*
 * ============================================================================
 * TUGAS AKHIR SEMESTER - MONITORING PLTA PICO-HYDRO DUAL-CHANNEL
 * ============================================================================
 * Jalur 1 (Ukur) : Flow Generator -> INA219-A (0x40) -> Step-Up -> INA219-B (0x41) -> Beban
 * Jalur 2 (Catu) : Baterai Mandiri -> ESP32 (VIN) -> LCD I2C (0x27) & Sensor (3V3)
 * ============================================================================
 */

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_INA219.h>
#include <LiquidCrystal_I2C.h>

#include "config.h"
#include "dsp_engine.h"
#include "web_ui.h"

// Instansiasi Variabel Sinkronisasi Global (sesuai extern di config.h)
SemaphoreHandle_t xDataMutex = nullptr;
SystemTelemetry g_tel = {};
volatile bool g_triggerCalibrate = false;

// Instansiasi Driver Perangkat Keras
static Adafruit_INA219 s_inaA(INA219_ADDR_IN);
static Adafruit_INA219 s_inaB(INA219_ADDR_OUT);
static LiquidCrystal_I2C s_lcd(LCD_I2C_ADDR, 16, 2);

static bool checkI2CDevice(uint8_t addr) {
  Wire.beginTransmission(addr);
  return (Wire.endTransmission() == 0);
}

static void runZeroFlowCalibration() {
  const int N = 50;
  float sA[N], sB[N], sumA = 0.0f, sumB = 0.0f;

  showLCDMessage("KALIBRASI 3-SIG", "Tahan Aliran...");

  for (int i = 0; i < N; i++) {
    sA[i] = s_inaA.getCurrent_mA();
    sB[i] = s_inaB.getCurrent_mA();
    sumA += sA[i];
    sumB += sB[i];
    vTaskDelay(pdMS_TO_TICKS(20));
  }

  float meanA = sumA / N, meanB = sumB / N;
  float varA = 0.0f, varB = 0.0f;
  for (int i = 0; i < N; i++) {
    varA += (sA[i] - meanA) * (sA[i] - meanA);
    varB += (sB[i] - meanB) * (sB[i] - meanB);
  }

  float maxSigma = fmaxf(sqrtf(varA / (N - 1)), sqrtf(varB / (N - 1)));
  updateNoiseDeadband(maxSigma);
}

// ============================================================================
// TASK FREERTOS CORE 1: AKUISISI DUAL-CHANNEL & PIPELINE DSP
// ============================================================================
static void samplerTask(void* pvParameters) {
  AdaptiveEMA emaVGen, emaIInRaw, emaVOut, emaIOut;
  emaVGen.init(EMA_ALPHA_MIN, EMA_ALPHA_MAX, TH_VGEN_TRANSIENT);
  emaIInRaw.init(EMA_ALPHA_MIN, EMA_ALPHA_MAX, TH_IIN_TRANSIENT);
  emaVOut.init(EMA_ALPHA_MIN, EMA_ALPHA_MAX, TH_VOUT_TRANSIENT);
  emaIOut.init(EMA_ALPHA_MIN, EMA_ALPHA_MAX, TH_IOUT_TRANSIENT);

  uint8_t sampleCounter = 0, lcdPage = 0, lcdPageTimer = 0;
  TickType_t xLastWakeTime = xTaskGetTickCount();

  for (;;) {
    if (digitalRead(CAL_BUTTON_PIN) == LOW || g_triggerCalibrate) {
      g_triggerCalibrate = false;
      runZeroFlowCalibration();
      emaIInRaw.reset();
      emaIOut.reset();
      xLastWakeTime = xTaskGetTickCount();
    }

    // 1. Pemeriksaan I2C ACK pada INA219-A (0x40) dan INA219-B (0x41)
    bool okA = checkI2CDevice(INA219_ADDR_IN);
    bool okB = checkI2CDevice(INA219_ADDR_OUT);
    if (!okA || !okB) {
      if (!okA) s_inaA.begin();
      if (!okB) s_inaB.begin();
      if (xSemaphoreTake(xDataMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        g_tel.inaAOnline = okA; g_tel.inaBOnline = okB;
        g_tel.inaErrCount++;
        g_tel.diag = DIAG_SENSOR_ERROR;
        g_tel.uptimeSec = millis() / 1000UL;
        updateLCDFlickerFree(g_tel, 0);
        xSemaphoreGive(xDataMutex);
      }
      vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(TS_SAMPLE_MS));
      continue;
    }

    // 2. Synchronized Dual-Channel Burst Sampling (Delta_t_skew < 2 ms)
    uint32_t tStart = micros();
    float vGenInst = s_inaA.getBusVoltage_V() + (s_inaA.getShuntVoltage_mV() / 1000.0f);
    float iRawA    = s_inaA.getCurrent_mA();
    float vOutInst = s_inaB.getBusVoltage_V() + (s_inaB.getShuntVoltage_mV() / 1000.0f);
    float iRawB    = s_inaB.getCurrent_mA();
    uint32_t skewUs = micros() - tStart;

    // 3. Penapisan Adaptive EMA
    float vGenFilt   = emaVGen.update(vGenInst);
    float iInRawFilt = emaIInRaw.update(iRawA);
    float vOutFilt   = emaVOut.update(vOutInst);
    float iOutFilt   = emaIOut.update(iRawB);

    // 4. Evaluasi Model Penuh & Pembaruan LCD setiap 500 ms
    if (++sampleCounter >= TPUB_CYCLE_COUNT) {
      sampleCounter = 0;

      computeTelemetryModel(vGenFilt, iInRawFilt, vOutFilt, iOutFilt,
                            skewUs, millis() / 1000UL);

      if (++lcdPageTimer >= 5) {
        lcdPageTimer = 0;
        lcdPage = (lcdPage + 1) % 2;
      }

      if (xSemaphoreTake(xDataMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        updateLCDFlickerFree(g_tel, lcdPage);
        xSemaphoreGive(xDataMutex);
      }
    }

    vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(TS_SAMPLE_MS));
  }
}

// ============================================================================
// SETUP & LOOP UTAMA
// ============================================================================
void setup() {
  Serial.begin(115200);
  pinMode(CAL_BUTTON_PIN, INPUT_PULLUP);

  xDataMutex = xSemaphoreCreateMutex();
  loadCalibrationNVS();

  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);
  Wire.setClock(I2C_CLOCK_HZ);

  initUI(s_lcd);

  s_inaA.begin();
  s_inaA.setCalibration_16V_400mA();

  s_inaB.begin();
  s_inaB.setCalibration_16V_400mA();

  delay(600);

  xTaskCreatePinnedToCore(samplerTask, "SamplerCore1", 4096, NULL, 2, NULL, 1);
  xTaskCreatePinnedToCore(webServerTask, "WebCore0", 4096, NULL, 1, NULL, 0);
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(1000));
}