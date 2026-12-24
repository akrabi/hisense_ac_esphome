#pragma once

#include <cstdint>

namespace esphome {
namespace hisense_ac {

// Auto reports as 1 on the captured five-speed unit; 0 is the legacy mapping.
// Preserve other raw values for exact command confirmation.
constexpr uint8_t normalize_fan_status(uint8_t raw) {
    return raw == 1 ? 0 : raw;
}

// Preset codes shared by requests and decoded status.
enum Preset : uint8_t { PRESET_NONE = 0, PRESET_BOOST = 1, PRESET_ECO = 2, PRESET_SLEEP = 3, PRESET_QUIET = 4 };

// Decoded values, not a wire layout. Only fields consumed by this component
// are mapped; unused flags in the former packed struct remain unverified.
struct DeviceStatus {
    uint8_t wind_status{0};
    uint8_t run_status{0};
    uint8_t mode_status{0};
    uint8_t sleep_status{0};
    bool eco{false};
    bool boost{false};
    bool quiet{false};
    uint8_t indoor_temperature_setting{0};
    uint8_t temperature_compensation_raw{0};  // Byte 26; signed upper nibble applies only in Dry.
    uint8_t indoor_temperature_status{0};
    uint8_t indoor_pipe_temperature{0};
    int16_t indoor_humidity_setting{0};
    int16_t indoor_humidity_status{0};
    bool left_right{false};
    bool up_down{false};
    bool back_led{false};
    uint8_t compressor_frequency{0};
    uint8_t compressor_frequency_setting{0};
    uint8_t compressor_frequency_send{0};
    int16_t outdoor_temperature{0};
    int16_t outdoor_condenser_temperature{0};
    int16_t compressor_exhaust_temperature{0};
    int16_t target_exhaust_temperature{0};
};

// The unit can report several at once; a climate entity shows only one.
inline uint8_t reported_preset(const DeviceStatus &status) {
    return status.boost ? PRESET_BOOST : status.eco ? PRESET_ECO : status.quiet ? PRESET_QUIET :
           status.sleep_status != 0 ? PRESET_SLEEP : PRESET_NONE;
}

}  // namespace hisense_ac
}  // namespace esphome
