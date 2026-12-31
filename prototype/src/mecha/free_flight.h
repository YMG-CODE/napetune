#pragma once

void free_flight_begin(bool demoMode = false);
void free_flight_begin_showcase();
bool free_flight_update();
void free_flight_draw();
void free_flight_end();
void free_flight_request_model_capture(uint8_t mode);
bool free_flight_get_hybrid_render();
void free_flight_set_hybrid_render(bool enabled);
bool free_flight_get_autopilot();
void free_flight_set_autopilot(bool enabled);
