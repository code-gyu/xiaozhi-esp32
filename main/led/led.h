#ifndef _LED_H_
#define _LED_H_
#include <cstdint>

class Led {
public:
    virtual ~Led() = default;
    
    // ==================== 状态机驱动 ====================
    // 根据设备状态自动设置LED（如录音红色、播放绿色等）
    virtual void OnStateChanged() = 0;
    
    // ==================== 预警模式控制 ====================
    // 设置预警模式：预警模式下LED不会被设备状态机覆盖
    // enabled: 是否开启预警模式
    // duration_ms: 预警持续时间(毫秒)，0表示无限持续
    virtual void SetWarningMode(bool enabled, int duration_ms = 0) {}
    virtual bool IsWarningMode() const { return false; }
    
    // ==================== 基础LED控制 ====================
    // 这些方法供MCP工具和预警模式使用
    virtual void SetColor(uint8_t r, uint8_t g, uint8_t b) {}
    virtual void TurnOn() {}
    virtual void TurnOff() {}
    virtual void StartContinuousBlink(int interval_ms) {}
};


class NoLed : public Led {
public:
    virtual void OnStateChanged() override {}
};

#endif // _LED_H_
