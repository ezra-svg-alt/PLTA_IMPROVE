#pragma once

#include <Arduino.h>
#include <math.h>
#include "config.h"

class AdaptiveEMA {
public:
  void init(float aMin, float aMax, float th);
  float update(float x_k);
  void reset();

private:
  float _alphaMin = 0.15f;
  float _alphaMax = 0.75f;
  float _threshold = 0.15f;
  float _estimate = 0.0f;
  bool  _initialized = false;
};

// Manajemen Kalibrasi NVS (Preferences)
void loadCalibrationNVS();
void saveCalibrationNVS();
void updateNoiseDeadband(float maxSigma);

// Komputasi Model Daya, Efisiensi Dual-Channel & Diagnostik Mandiri
void computeTelemetryModel(float vGenFilt, float iInRawFilt,
                           float vOutFilt, float iOutFilt,
                           uint32_t skewUs, uint32_t uptimeSec);

// Akses Circular Log Buffer (Thread-Safe)
void pushLogEntry(const SystemTelemetry& t);
uint16_t getLogCount();
bool getLogEntryAt(uint16_t logicalIndex, LogEntry& outEntry);

// Konversi Kode Diagnostik ke Teks
const char* diagToString(DiagStatus d);