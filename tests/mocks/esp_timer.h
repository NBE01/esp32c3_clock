#pragma once

#include <cstdint>

constexpr int ESP_OK = 0;
struct esp_timer_create_args_t {
    void (*callback)(void *);
    const char *name;
    bool skip_unhandled_events;
};
using esp_timer_handle_t = const esp_timer_create_args_t *;
int esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out);
int esp_timer_start_periodic(esp_timer_handle_t timer, unsigned us);
int esp_timer_stop(esp_timer_handle_t timer);
int64_t esp_timer_get_time();
