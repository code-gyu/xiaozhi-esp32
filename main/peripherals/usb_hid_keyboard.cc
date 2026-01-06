#include "usb_hid_keyboard.h"
#include "application.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <usb/usb_host.h>
#include <usb/hid_host.h>
#include <usb/hid_usage_keyboard.h>

static const char* TAG = "USB_HID";

// Voice input hotkey: Ctrl+Alt+S
#define VOICE_HOTKEY_MODIFIER (HID_LEFT_CONTROL | HID_LEFT_ALT)  // 0x01 | 0x04 = 0x05
#define VOICE_HOTKEY_KEY HID_KEY_S  // 0x16

// HID Host device handle
static hid_host_device_handle_t hid_device_handle = NULL;
static UsbHidKeyboard* keyboard_instance = nullptr;

// Previous key state for detecting key press/release
static uint8_t prev_keys[6] = {0};
static uint8_t prev_modifier = 0;

// Voice hotkey state
static bool voice_hotkey_active = false;

// Keycode to character mapping for logging
static const char* GetKeyName(uint8_t keycode) {
    static char buf[8];
    if (keycode >= HID_KEY_A && keycode <= HID_KEY_Z) {
        buf[0] = 'A' + (keycode - HID_KEY_A);
        buf[1] = '\0';
        return buf;
    }
    if (keycode >= HID_KEY_1 && keycode <= HID_KEY_9) {
        buf[0] = '1' + (keycode - HID_KEY_1);
        buf[1] = '\0';
        return buf;
    }
    if (keycode == HID_KEY_0) return "0";
    if (keycode == HID_KEY_ENTER) return "ENTER";
    if (keycode == HID_KEY_ESC) return "ESC";
    if (keycode == HID_KEY_DEL) return "BACKSPACE";
    if (keycode == HID_KEY_TAB) return "TAB";
    if (keycode == HID_KEY_SPACE) return "SPACE";
    if (keycode == HID_KEY_CAPS_LOCK) return "CAPSLOCK";
    if (keycode == HID_KEY_F1) return "F1";
    if (keycode == HID_KEY_F2) return "F2";
    if (keycode == HID_KEY_F3) return "F3";
    if (keycode == HID_KEY_F4) return "F4";
    if (keycode == HID_KEY_F5) return "F5";
    if (keycode == HID_KEY_F6) return "F6";
    if (keycode == HID_KEY_F7) return "F7";
    if (keycode == HID_KEY_F8) return "F8";
    if (keycode == HID_KEY_F9) return "F9";
    if (keycode == HID_KEY_F10) return "F10";
    if (keycode == HID_KEY_F11) return "F11";
    if (keycode == HID_KEY_F12) return "F12";
    if (keycode == HID_KEY_RIGHT) return "RIGHT";
    if (keycode == HID_KEY_LEFT) return "LEFT";
    if (keycode == HID_KEY_DOWN) return "DOWN";
    if (keycode == HID_KEY_UP) return "UP";
    if (keycode == HID_KEY_DELETE) return "DELETE";
    snprintf(buf, sizeof(buf), "0x%02X", keycode);
    return buf;
}

// Process keyboard report
static void ProcessKeyboardReport(const uint8_t* data, size_t length) {
    if (length < 8) {
        return;
    }
    
    // Standard keyboard report format:
    // Byte 0: Modifier keys (Ctrl, Shift, Alt, GUI)
    // Byte 1: Reserved
    // Bytes 2-7: Key codes (up to 6 simultaneous keys)
    
    uint8_t modifier = data[0];
    const uint8_t* keys = &data[2];
    
    // Log modifier keys
    if (modifier) {
        ESP_LOGI(TAG, "Modifiers: %s%s%s%s",
            (modifier & HID_LEFT_CONTROL) ? "L-CTRL " : "",
            (modifier & HID_LEFT_SHIFT) ? "L-SHIFT " : "",
            (modifier & HID_LEFT_ALT) ? "L-ALT " : "",
            (modifier & HID_LEFT_GUI) ? "L-GUI " : "");
    }
    
    // Check if S key is currently pressed
    bool s_key_pressed = false;
    for (int i = 0; i < 6; i++) {
        if (keys[i] == VOICE_HOTKEY_KEY) {
            s_key_pressed = true;
            break;
        }
    }
    
    // Check for voice hotkey (Ctrl+Alt+S)
    bool hotkey_combo_active = ((modifier & VOICE_HOTKEY_MODIFIER) == VOICE_HOTKEY_MODIFIER) && s_key_pressed;
    
    // Handle voice hotkey state change
    if (hotkey_combo_active && !voice_hotkey_active) {
        // Hotkey just pressed - start listening
        voice_hotkey_active = true;
        ESP_LOGI(TAG, "Voice hotkey PRESSED (Ctrl+Alt+S) - Start listening");
        Application::GetInstance().StartListening();
    } else if (!hotkey_combo_active && voice_hotkey_active) {
        // Hotkey released - stop listening
        voice_hotkey_active = false;
        ESP_LOGI(TAG, "Voice hotkey RELEASED - Stop listening");
        Application::GetInstance().StopListening();
    }
    
    // Check for newly pressed keys (for logging)
    for (int i = 0; i < 6; i++) {
        if (keys[i] != 0) {
            bool was_pressed = false;
            for (int j = 0; j < 6; j++) {
                if (prev_keys[j] == keys[i]) {
                    was_pressed = true;
                    break;
                }
            }
            if (!was_pressed) {
                ESP_LOGI(TAG, "Key PRESSED: %s (0x%02X)", GetKeyName(keys[i]), keys[i]);
            }
        }
    }
    
    // Check for released keys (for logging)
    for (int i = 0; i < 6; i++) {
        if (prev_keys[i] != 0) {
            bool still_pressed = false;
            for (int j = 0; j < 6; j++) {
                if (keys[j] == prev_keys[i]) {
                    still_pressed = true;
                    break;
                }
            }
            if (!still_pressed) {
                ESP_LOGI(TAG, "Key RELEASED: %s (0x%02X)", GetKeyName(prev_keys[i]), prev_keys[i]);
            }
        }
    }
    
    // Save current state
    memcpy(prev_keys, keys, 6);
    prev_modifier = modifier;
}

// HID Host interface callback
static void HidHostInterfaceCallback(hid_host_device_handle_t hid_device, 
                                      const hid_host_interface_event_t event, 
                                      void *arg) {
    switch (event) {
        case HID_HOST_INTERFACE_EVENT_INPUT_REPORT: {
            uint8_t data[64];
            size_t data_length = 0;
            hid_host_device_get_raw_input_report_data(hid_device, data, sizeof(data), &data_length);
            ProcessKeyboardReport(data, data_length);
            break;
        }
        case HID_HOST_INTERFACE_EVENT_DISCONNECTED:
            ESP_LOGI(TAG, "Keyboard interface disconnected");
            break;
        case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR:
            ESP_LOGW(TAG, "Keyboard transfer error");
            break;
        default:
            break;
    }
}

// HID Host device callback
static void HidHostDeviceCallback(hid_host_device_handle_t hid_device, 
                                   const hid_host_driver_event_t event, 
                                   void *arg) {
    hid_host_dev_params_t dev_params;
    
    switch (event) {
        case HID_HOST_DRIVER_EVENT_CONNECTED: {
            ESP_LOGI(TAG, "HID device connected");
            
            hid_host_device_get_params(hid_device, &dev_params);
            ESP_LOGI(TAG, "Device: Addr=%d, Iface=%d, SubClass=%d, Protocol=%d", 
                     dev_params.addr, dev_params.iface_num, dev_params.sub_class, dev_params.proto);
            
            // Protocol 1 = Keyboard (Boot protocol)
            if (dev_params.proto == HID_PROTOCOL_KEYBOARD) {
                ESP_LOGI(TAG, "Keyboard detected!");
                hid_device_handle = hid_device;
                
                const hid_host_device_config_t dev_config = {
                    .callback = HidHostInterfaceCallback,
                    .callback_arg = NULL
                };
                hid_host_device_open(hid_device, &dev_config);
                hid_host_device_start(hid_device);
            }
            break;
        }
        default:
            break;
    }
}

// USB Host library task
static void UsbHostTask(void *arg) {
    ESP_LOGI(TAG, "USB Host task started");
    
    while (true) {
        usb_host_lib_handle_events(portMAX_DELAY, NULL);
    }
}

// HID Host task
static void HidHostTask(void *arg) {
    ESP_LOGI(TAG, "HID Host task started");
    
    while (true) {
        hid_host_handle_events(portMAX_DELAY);
    }
}

UsbHidKeyboard& UsbHidKeyboard::GetInstance() {
    static UsbHidKeyboard instance;
    keyboard_instance = &instance;
    return instance;
}

void UsbHidKeyboard::Initialize() {
    if (initialized_) {
        ESP_LOGW(TAG, "USB HID Keyboard already initialized");
        return;
    }
    
    ESP_LOGI(TAG, "Initializing USB Host HID Keyboard...");
    
    // Install USB Host Library
    const usb_host_config_t host_config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    
    esp_err_t err = usb_host_install(&host_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to install USB Host: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "USB Host library installed");
    
    // Create USB Host task
    xTaskCreate(UsbHostTask, "usb_host", 4096, NULL, 5, NULL);
    
    // Install HID Host driver
    const hid_host_driver_config_t hid_host_config = {
        .create_background_task = false,
        .task_priority = 5,
        .stack_size = 4096,
        .core_id = 0,
        .callback = HidHostDeviceCallback,
        .callback_arg = NULL
    };
    
    err = hid_host_install(&hid_host_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to install HID Host: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "HID Host driver installed");
    
    // Create HID Host task
    xTaskCreate(HidHostTask, "hid_host", 4096, NULL, 5, NULL);
    
    initialized_ = true;
    ESP_LOGI(TAG, "USB HID Keyboard initialized successfully");
    ESP_LOGI(TAG, "Waiting for keyboard connection...");
}

void UsbHidKeyboard::SetKeyPressCallback(std::function<void(uint8_t keycode, bool pressed)> callback) {
    key_callback_ = callback;
}
