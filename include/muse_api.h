#pragma once
#include "light_model.h"
class WebServer;
void handleMuse(WebServer& server);
void finishMuse(light::Id id, bool success, bool saved);
