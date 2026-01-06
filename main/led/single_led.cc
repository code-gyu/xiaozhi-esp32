#include "single_led.h"
#include "application.h"
#include <esp_log.h> 

#define TAG "SingleLed"

#define DEFAULT_BRIGHTNESS 4
#define HIGH_BRIGHTNESS 16
#define LOW_BRIGHTNESS 2

#define BLINK_INFINITE -1


SingleLed::SingleLed(gpio_num_t gpio) {
    // If the gpio is not connected, you should use NoLed class
    assert(gpio != GPIO_NUM_NC);

    led_strip_config_t strip_config = {};
    strip_config.strip_gpio_num = gpio;
    strip_config.max_leds = 1;
    strip_config.color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB;
    strip_config.led_model = LED_MODEL_WS2812;

    led_strip_rmt_config_t rmt_config = {};
    rmt_config.resolution_hz = 10 * 1000 * 1000; // 10MHz

  ESP_ERROR_CHECK(
      led_strip_new_rmt_device(&strip_config, &rmt_config, &led_strip_));
    led_strip_clear(led_strip_);

    // ==================== 闪烁定时器 ====================
    esp_timer_create_args_t blink_timer_args = {
      .callback =
          [](void *arg) {
            auto led = static_cast<SingleLed *>(arg);
            led->OnBlinkTimer();
        },
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "blink_timer",
        .skip_unhandled_events = false,
    };
    ESP_ERROR_CHECK(esp_timer_create(&blink_timer_args, &blink_timer_));
    
    // ==================== 预警超时定时器 ====================
    // 当预警模式设置了持续时间时，此定时器到期后自动退出预警模式
    esp_timer_create_args_t warning_timer_args = {
        .callback = [](void *arg) {
            auto led = static_cast<SingleLed*>(arg);
            led->OnWarningTimeout();
        },
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "warning_timer",
        .skip_unhandled_events = false,
    };
    ESP_ERROR_CHECK(esp_timer_create(&warning_timer_args, &warning_timer_));
}

SingleLed::~SingleLed() {
    esp_timer_stop(blink_timer_);
    esp_timer_stop(warning_timer_);  // 停止预警定时器
    if (led_strip_ != nullptr) {
        led_strip_del(led_strip_);
    }
}


void SingleLed::SetColor(uint8_t r, uint8_t g, uint8_t b) {
    r_ = r;
    g_ = g;
    b_ = b;
}

void SingleLed::TurnOn() {
    if (led_strip_ == nullptr) {
        return;
    }
    
    std::lock_guard<std::mutex> lock(mutex_);
    esp_timer_stop(blink_timer_);
    led_strip_set_pixel(led_strip_, 0, r_, g_, b_);
    led_strip_refresh(led_strip_);
}

void SingleLed::TurnOff() {
    if (led_strip_ == nullptr) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    esp_timer_stop(blink_timer_);
    led_strip_clear(led_strip_);
}

void SingleLed::BlinkOnce() { Blink(1, 100); }

void SingleLed::Blink(int times, int interval_ms) {
    StartBlinkTask(times, interval_ms);
}

void SingleLed::StartContinuousBlink(int interval_ms) {
    StartBlinkTask(BLINK_INFINITE, interval_ms);
}

void SingleLed::StartBlinkTask(int times, int interval_ms) {
    if (led_strip_ == nullptr) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    esp_timer_stop(blink_timer_);
    
    blink_counter_ = times * 2;
    blink_interval_ms_ = interval_ms;
    esp_timer_start_periodic(blink_timer_, interval_ms * 1000);
}

void SingleLed::OnBlinkTimer() {
    std::lock_guard<std::mutex> lock(mutex_);
    blink_counter_--;
    if (blink_counter_ & 1) {
        led_strip_set_pixel(led_strip_, 0, r_, g_, b_);
        led_strip_refresh(led_strip_);
    } else {
        led_strip_clear(led_strip_);

        if (blink_counter_ == 0) {
            esp_timer_stop(blink_timer_);
        }
    }
}

// ==================== 预警模式实现 ====================

/**
 * @brief 设置预警模式
 * 
 * 预警模式下，LED的颜色和状态不会被设备状态机(OnStateChanged)覆盖，
 * 确保预警灯光能够正常显示。
 * 
 * @param enabled      是否开启预警模式
 * @param duration_ms  预警持续时间(毫秒)，0表示无限持续直到手动关闭
 */
void SingleLed::SetWarningMode(bool enabled, int duration_ms) {
    bool should_restore_state = false;
    
    {  // 锁作用域开始
        std::lock_guard<std::mutex> lock(mutex_);
        
        warning_mode_ = enabled;
        esp_timer_stop(warning_timer_);  // 先停止之前的定时器
        
        if (enabled && duration_ms > 0) {
            // 设置定时器，到期后自动退出预警模式并恢复正常状态
            esp_timer_start_once(warning_timer_, duration_ms * 1000);  // 转换为微秒
            ESP_LOGI(TAG, "Warning mode enabled, duration: %d ms", duration_ms);
        } else if (enabled) {
            ESP_LOGI(TAG, "Warning mode enabled, infinite duration");
        } else {
            ESP_LOGI(TAG, "Warning mode disabled");
            should_restore_state = true;  // 标记需要恢复状态
        }
    }  // 锁作用域结束，释放锁
    
    // 在锁外调用OnStateChanged，避免死锁
    if (should_restore_state) {
        OnStateChanged();
    }
}

/**
 * @brief 预警超时回调
 * 
 * 当预警持续时间到期时，自动退出预警模式并恢复LED到正常设备状态
 */
void SingleLed::OnWarningTimeout() {
    ESP_LOGI(TAG, "Warning timeout, restoring normal LED state");
    
    {  // 锁作用域
        std::lock_guard<std::mutex> lock(mutex_);
        warning_mode_ = false;
    }  // 释放锁
    
    // 在锁外调用OnStateChanged，避免死锁
    OnStateChanged();
}

// =======================================================


void SingleLed::OnStateChanged() {
    // ==================== 预警模式优先级检测 ====================
    // 预警模式优先级最高，当处于预警模式时，不响应设备状态变化
    // 这确保了预警灯光不会被对话状态（如listening/speaking）覆盖
    if (warning_mode_) {
        ESP_LOGD(TAG, "Warning mode active, ignoring state change");
        return;
    }
    // ============================================================
    
    auto& app = Application::GetInstance();
    auto device_state = app.GetDeviceState();
    switch (device_state) {
        case kDeviceStateStarting:
            SetColor(0, 0, DEFAULT_BRIGHTNESS);
            StartContinuousBlink(100);
            break;
        case kDeviceStateWifiConfiguring:
            SetColor(0, 0, DEFAULT_BRIGHTNESS);
            StartContinuousBlink(500);
            break;
        case kDeviceStateIdle:
            TurnOff();
            break;
        case kDeviceStateConnecting:
            SetColor(0, 0, DEFAULT_BRIGHTNESS);
            TurnOn();
            break;
        case kDeviceStateListening:
        case kDeviceStateAudioTesting:
            if (app.IsVoiceDetected()) {
                SetColor(HIGH_BRIGHTNESS, 0, 0);
            } else {
                SetColor(LOW_BRIGHTNESS, 0, 0);
            }
            TurnOn();
            break;
        case kDeviceStateSpeaking:
            SetColor(0, DEFAULT_BRIGHTNESS, 0);
            TurnOn();
            break;
        case kDeviceStateUpgrading:
            SetColor(0, DEFAULT_BRIGHTNESS, 0);
            StartContinuousBlink(100);
            break;
        case kDeviceStateActivating:
            SetColor(0, DEFAULT_BRIGHTNESS, 0);
            StartContinuousBlink(500);
            break;
        default:
            ESP_LOGW(TAG, "Unknown led strip event: %d", device_state);
            return;
    }
}
