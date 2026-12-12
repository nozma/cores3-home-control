#pragma once
#include <Arduino.h>
#include "auto_model.h"
#include "light_model.h"
void beginAutomation();
void updateAutomation();
const automation::Settings& automationSettings();
bool changeAutomation(int field, int direction);
void applyCurrentAutomation();
String automationStatus();
String automationNext();
void automationManual(light::Id id);

void automationResult(light::Id id, bool success, bool retried);
void automationRetrying(light::Id id);
#ifdef MORNING_DIAGNOSTICS
bool automationDiagnosticCommand(const char* command);
#endif

int64_t nextAutomationMinute(int64_t now);
