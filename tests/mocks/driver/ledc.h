#pragma once

enum ledc_mode_t { LEDC_LOW_SPEED_MODE };
enum ledc_timer_bit_t { LEDC_TIMER_10_BIT = 10 };
enum ledc_timer_t { LEDC_TIMER_0 };
enum ledc_clk_cfg_t { LEDC_USE_APB_CLK };
enum ledc_channel_t { LEDC_CHANNEL_0 };

struct ledc_timer_config_t {
    ledc_mode_t speed_mode;
    ledc_timer_bit_t duty_resolution;
    ledc_timer_t timer_num;
    unsigned freq_hz;
    ledc_clk_cfg_t clk_cfg;
};
struct ledc_channel_config_t {
    int gpio_num;
    ledc_mode_t speed_mode;
    ledc_channel_t channel;
    ledc_timer_t timer_sel;
};
int ledc_timer_config(const ledc_timer_config_t *timer);
int ledc_channel_config(const ledc_channel_config_t *channel);
int ledc_set_duty(ledc_mode_t mode, ledc_channel_t channel, unsigned duty);
int ledc_update_duty(ledc_mode_t mode, ledc_channel_t channel);
