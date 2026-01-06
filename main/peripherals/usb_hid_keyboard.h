#ifndef USB_HID_KEYBOARD_H
#define USB_HID_KEYBOARD_H

#include <functional>
#include <cstdint>

class UsbHidKeyboard {
public:
    static UsbHidKeyboard& GetInstance();
    
    void Initialize();
    void SetKeyPressCallback(std::function<void(uint8_t keycode, bool pressed)> callback);
    
private:
    UsbHidKeyboard() = default;
    ~UsbHidKeyboard() = default;
    UsbHidKeyboard(const UsbHidKeyboard&) = delete;
    UsbHidKeyboard& operator=(const UsbHidKeyboard&) = delete;
    
    std::function<void(uint8_t keycode, bool pressed)> key_callback_;
    bool initialized_ = false;
};

#endif // USB_HID_KEYBOARD_H
