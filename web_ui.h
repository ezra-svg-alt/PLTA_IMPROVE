#pragma once

#include <Arduino.h>
#include <LiquidCrystal_I2C.h>
#include "config.h"

void initUI(LiquidCrystal_I2C& lcdRef);
void showLCDMessage(const char* line0, const char* line1);
void updateLCDFlickerFree(const SystemTelemetry& t, uint8_t page);
void webServerTask(void* pvParameters);