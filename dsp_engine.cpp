#include "dsp_engine.h"
#include <Preferences.h>

static Preferences s_prefs;
static LogEntry s_logBuf[LOG_CAPACITY];
static uint16_t s_logHead = 0;
static uint16_t s_logCount = 0;
static float s_prevIOut = 0.0f;
static float s_prevPOut = 0.0f;

// ============================================================================
// IMPLEMENTASI KELAS ADAPTIVE EMA (PERSAMAAN 9 & 10)
// ============================================================================
void AdaptiveEMA::init(float aMin, float aMax, float th) {
  _alphaMin = aMin;
  _alphaMax = aMax;
  _threshold = th;
  _estimate = 0.0f;
  _initialized = false;
}

float AdaptiveEMA::update(float x_k) {
  if (!_initialized) {
    _estimate = x_k;
    _initialized = true;
    return _estimate;
  }
  float delta = fabsf(x_k - _estimate);
  float alpha = (delta > _threshold) ? _alphaMax : _alphaMin;
  _estimate = alpha * x_k + (1.0f - alpha) * _estimate;
  return _estimate;
}

void AdaptiveEMA::reset() {
  _initialized = false;
  _estimate = 0.0f;
}

// ============================================================================
// PENYIMPANAN KALIBRASI NON-VOLATILE STORAGE (NVS)
// ============================================================================
void loadCalibrationNVS() {
  s_prefs.begin("plta_dual", true);
  g_tel.polyA          = s_prefs.getFloat("poly_a", DEFAULT_POLY_A);
  g_tel.polyB          = s_prefs.getFloat("poly_b", DEFAULT_POLY_B);
  g_tel.polyC          = s_prefs.getFloat("poly_c", DEFAULT_POLY_C);
  g_tel.deadband3Sigma = s_prefs.getFloat("db_3s",  DEFAULT_DEADBAND_3S);
  g_tel.flowLpm        = s_prefs.getFloat("q_lpm",  DEFAULT_FLOW_LPM);
  g_tel.headM          = s_prefs.getFloat("head_m", DEFAULT_HEAD_M);
  s_prefs.end();
}

void saveCalibrationNVS() {
  s_prefs.begin("plta_dual", false);
  s_prefs.putFloat("poly_a", g_tel.polyA);
  s_prefs.putFloat("poly_b", g_tel.polyB);
  s_prefs.putFloat("poly_c", g_tel.polyC);
  s_prefs.putFloat("db_3s",  g_tel.deadband3Sigma);
  s_prefs.putFloat("q_lpm",  g_tel.flowLpm);
  s_prefs.putFloat("head_m", g_tel.headM);
  s_prefs.end();
}

void updateNoiseDeadband(float maxSigma) {
  float newDb = fmaxf(0.10f, 3.0f * maxSigma);
  if (xSemaphoreTake(xDataMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    g_tel.deadband3Sigma = newDb;
    saveCalibrationNVS();
    xSemaphoreGive(xDataMutex);
  }
}

// ============================================================================
// KOMPUTASI DAYA, EFISIENSI DUAL-CHANNEL & DIAGNOSTIK MANDIRI
// ============================================================================
void computeTelemetryModel(float vGenFilt, float iInRawFilt,
                           float vOutFilt, float iOutFilt,
                           uint32_t skewUs, uint32_t uptimeSec) {
  float pA = DEFAULT_POLY_A, pB = DEFAULT_POLY_B, pC = DEFAULT_POLY_C;
  float db3s = DEFAULT_DEADBAND_3S, qLpm = DEFAULT_FLOW_LPM, headM = DEFAULT_HEAD_M;

  if (xSemaphoreTake(xDataMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
    pA = g_tel.polyA; pB = g_tel.polyB; pC = g_tel.polyC;
    db3s = g_tel.deadband3Sigma; qLpm = g_tel.flowLpm; headM = g_tel.headM;
    xSemaphoreGive(xDataMutex);
  }

  // Persamaan (4) & (5): Kompensasi Quiescent Polinomial Orde-2 & Deadband 3*sigma
  float iOffset = fmaxf(0.0f, (pA * vGenFilt * vGenFilt) + (pB * vGenFilt) + pC);
  float iInClean = iInRawFilt - iOffset;
  if (iInClean < db3s) iInClean = 0.0f;
  float iOutClean = (iOutFilt < db3s) ? 0.0f : iOutFilt;

  // Persamaan (1), (6), (7), (8): Daya & Pemisahan Efisiensi
  float pHid      = WATER_DENSITY * GRAVITY_ACCEL * (qLpm / 60000.0f) * headM * 1000.0f;
  float pIn       = vGenFilt * iInClean;
  float pOut      = vOutFilt * iOutClean;
  float pLoss     = fmaxf(0.0f, pIn - pOut);
  float etaConv   = (pIn > 0.5f)  ? constrain((pOut / pIn) * 100.0f, 0.0f, 100.0f) : 0.0f;
  float etaTurbin = (pHid > 0.5f) ? constrain((pIn / pHid) * 100.0f, 0.0f, 100.0f) : 0.0f;
  float etaTotal  = (pHid > 0.5f) ? constrain((pOut / pHid) * 100.0f, 0.0f, 100.0f) : 0.0f;

  // Diagnostik Mandiri (Converter Dropout & Impedance Collapse)
  DiagStatus status = DIAG_NORMAL;
  if (pIn > 5.0f && etaConv < 50.0f) {
    status = DIAG_CONVERTER_DROPOUT;
  } else if ((iOutClean - s_prevIOut) > 0.5f && (pOut - s_prevPOut) < -0.5f) {
    status = DIAG_IMPEDANCE_COLLAPSE;
  }
  s_prevIOut = iOutClean;
  s_prevPOut = pOut;

  if (xSemaphoreTake(xDataMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
    g_tel.vGen = vGenFilt; g_tel.iInRaw = iInRawFilt; g_tel.iOffset = iOffset;
    g_tel.iInClean = iInClean; g_tel.pIn = pIn; g_tel.vOut = vOutFilt;
    g_tel.iOut = iOutClean; g_tel.pOut = pOut; g_tel.pHid = pHid;
    g_tel.pLoss = pLoss; g_tel.etaTurbin = etaTurbin; g_tel.etaConv = etaConv;
    g_tel.etaTotal = etaTotal; g_tel.skewUs = skewUs;
    g_tel.uptimeSec = uptimeSec; g_tel.diag = status;
    g_tel.inaAOnline = true; g_tel.inaBOnline = true;

    pushLogEntry(g_tel);
    xSemaphoreGive(xDataMutex);
  }
}

// ============================================================================
// CIRCULAR LOG BUFFER & HELPER TEKS
// ============================================================================
void pushLogEntry(const SystemTelemetry& t) {
  s_logBuf[s_logHead] = {
    millis(), t.vGen, t.iInClean, t.pIn,
    t.vOut, t.iOut, t.pOut, t.etaConv, t.pLoss, (uint8_t)t.diag
  };
  s_logHead = (s_logHead + 1) % LOG_CAPACITY;
  if (s_logCount < LOG_CAPACITY) s_logCount++;
}

uint16_t getLogCount() {
  return s_logCount;
}

bool getLogEntryAt(uint16_t logicalIndex, LogEntry& outEntry) {
  if (logicalIndex >= s_logCount) return false;
  uint16_t startIdx = (s_logCount < LOG_CAPACITY) ? 0 : s_logHead;
  uint16_t physicalIdx = (startIdx + logicalIndex) % LOG_CAPACITY;
  outEntry = s_logBuf[physicalIdx];
  return true;
}

const char* diagToString(DiagStatus d) {
  switch (d) {
    case DIAG_NORMAL:             return "SISTEM NORMAL";
    case DIAG_CONVERTER_DROPOUT:  return "CONVERTER DROPOUT";
    case DIAG_IMPEDANCE_COLLAPSE: return "IMPEDANCE COLLAPSE";
    case DIAG_SENSOR_ERROR:       return "INA219 ERROR";
    default:                      return "UNKNOWN";
  }
}