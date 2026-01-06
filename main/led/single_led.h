#ifndef _SINGLE_LED_H_
#define _SINGLE_LED_H_

#include "led.h"
#include <driver/gpio.h>
#include <led_strip.h>
#include <esp_timer.h>
#include <atomic>
#include <mutex>

class SingleLed : public Led {
public:
    SingleLed(gpio_num_t gpio);
    virtual ~SingleLed();

    // ==================== 状态机驱动(override) ====================
    void OnStateChanged() override;
    
    // ==================== 预警模式控制(override) ====================
    // 设置预警模式：预警模式下LED不会被设备状态机覆盖
    // enabled: 是否开启预警模式
    // duration_ms: 预警持续时间(毫秒)，0表示无限持续，需手动关闭
    void SetWarningMode(bool enabled, int duration_ms = 0) override;
    bool IsWarningMode() const override { return warning_mode_; }
    
    // ==================== 基础LED控制(override) ====================
    // 这些方法供MCP工具和预警模式使用
    void SetColor(uint8_t r, uint8_t g, uint8_t b) override;
    void TurnOn() override;
    void TurnOff() override;
    void StartContinuousBlink(int interval_ms) override;

private:
    std::mutex mutex_;
    TaskHandle_t blink_task_ = nullptr;
    led_strip_handle_t led_strip_ = nullptr;
    uint8_t r_ = 0, g_ = 0, b_ = 0;
    int blink_counter_ = 0;
    int blink_interval_ms_ = 0;
    esp_timer_handle_t blink_timer_ = nullptr;
    
    // ==================== 预警模式成员变量 ====================
    bool warning_mode_ = false;                    // 预警模式标志位
    esp_timer_handle_t warning_timer_ = nullptr;   // 预警超时定时器
    void OnWarningTimeout();                       // 预警超时回调
    // =========================================================

    void StartBlinkTask(int times, int interval_ms);
    void OnBlinkTimer();
    void BlinkOnce();
    void Blink(int times, int interval_ms);
};

#endif // _SINGLE_LED_H_
