#pragma once
#include <cmath>

#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"
#include "esphome/components/climate/climate.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/number/number.h"
#include "esphome/components/uart/uart.h"
#include "protocol.h"
#include "transport.h"
#include "pending_state.h"

namespace esphome {
namespace hisense_ac {

enum Temperature_Unit {
    CELSIUS = 0,
    FAHRENHEIT = 1,
};

class HisenseACDryOffsetNumber;

class HisenseAC : public PollingComponent, public climate::Climate, public uart::UARTDevice,
                  private transport::Listener {
public:
    HisenseAC(uart::UARTComponent *parent);
    
    void set_temperature_unit(Temperature_Unit unit);
    void set_optimistic(bool optimistic) { optimistic_ = optimistic; }
    void set_supported_modes(climate::ClimateModeMask modes) {
        supported_modes_ = modes;
        transport_.set_auto_mode_enabled(modes.count(climate::CLIMATE_MODE_AUTO) != 0);
    }
    void set_supported_fan_modes(climate::ClimateFanModeMask modes) { supported_fan_modes_ = modes; }
    void set_medium_fan_speeds(bool med_low, bool med_high) {
        med_low_fan_ = med_low;
        med_high_fan_ = med_high;
        transport_.set_five_speed_fan(med_low || med_high);
    }
    void set_quiet_preset(bool supported) { quiet_preset_ = supported; }
    void set_preset_feedback(bool enabled) {
        preset_feedback_ = enabled;
        transport_.set_preset_feedback(enabled);
    }
    void set_restore_last_settings(bool enabled) { restore_last_settings_ = enabled; }
    void set_beep(bool enabled) { transport_.set_beep(enabled); }
    void set_beep_switch(switch_::Switch *beep_switch) { beep_switch_ = beep_switch; }
    void set_supported_swing_modes(climate::ClimateSwingModeMask modes) { supported_swing_modes_ = modes; }
    void set_supported_presets(climate::ClimatePresetMask presets) { supported_presets_ = presets; }
    void set_communication_connected(binary_sensor::BinarySensor *sensor) { communication_connected_ = sensor; }
    void set_last_status_age(sensor::Sensor *sensor) { last_status_age_ = sensor; }
    void set_invalid_frame_count(sensor::Sensor *sensor) { invalid_frame_count_ = sensor; }
    void set_response_timeout_count(sensor::Sensor *sensor) { response_timeout_count_ = sensor; }
    void set_queue_rejection_count(sensor::Sensor *sensor) { queue_rejection_count_ = sensor; }
    void set_compressor_frequency(sensor::Sensor *sensor);
    void set_compressor_frequency_setting(sensor::Sensor *sensor);
    void set_compressor_frequency_send(sensor::Sensor *sensor);
    void set_outdoor_temperature(sensor::Sensor *sensor);
    void set_outdoor_condenser_temperature(sensor::Sensor *sensor);
    void set_compressor_exhaust_temperature(sensor::Sensor *sensor);
    void set_target_exhaust_temperature(sensor::Sensor *sensor);
    void set_indoor_pipe_temperature(sensor::Sensor *sensor);
    void set_indoor_humidity_setting(sensor::Sensor *sensor);
    void set_indoor_humidity_status(sensor::Sensor *sensor);
    void set_display_switch(switch_::Switch *display_switch);
    bool set_display(bool state);
    void set_dry_offset_number(HisenseACDryOffsetNumber *number) {
        dry_offset_number_ = number;
        transport_.set_dry_offset_enabled(number != nullptr);
    }
    bool set_dry_offset(float offset);

    void setup() override;
    void dump_config() override;
    void loop() override;
    void update() override;
    void control(const climate::ClimateCall &call) override;
    void save_target_temperture();
    climate::ClimateTraits traits() override;

    sensor::Sensor *compressor_frequency{nullptr};
    sensor::Sensor *compressor_frequency_setting{nullptr};
    sensor::Sensor *compressor_frequency_send{nullptr};
    sensor::Sensor *outdoor_temperature{nullptr};
    sensor::Sensor *outdoor_condenser_temperature{nullptr};
    sensor::Sensor *compressor_exhaust_temperature{nullptr};
    sensor::Sensor *target_exhaust_temperature{nullptr};
    sensor::Sensor *indoor_pipe_temperature{nullptr};
    sensor::Sensor *indoor_humidity_setting{nullptr};
    sensor::Sensor *indoor_humidity_status{nullptr};

private:
    // Kept in flash. A temperature of zero means nothing has been stored yet.
    struct LastSettings {
        float temperature;
        uint8_t fan;
    };

    Temperature_Unit temp_unit{CELSIUS};
    float heat_tgt_temp = NAN;
    float cool_tgt_temp = NAN;
    protocol::FrameParser parser_;
    DeviceStatus status_{};
    transport::Engine transport_{this};
    bool has_status_{false};
    uint32_t last_status_at_{0};
    uint32_t started_at_{0};
    bool optimistic_{false};
    HisenseACDryOffsetNumber *dry_offset_number_{nullptr};
    PendingState pending_;
    transport::Request confirmed_{};
    float reported_current_{NAN};
    climate::ClimateAction reported_action_{climate::CLIMATE_ACTION_OFF};
    bool has_reported_action_{false};
    bool presentation_dirty_{false};
    bool communication_warning_{true};
    bool operation_warning_{false};
    uint32_t latest_generation_{0};
    uint32_t unknown_warning_at_{0};
    bool has_unknown_warning_{false};
    switch_::Switch *display_switch_{nullptr};
    switch_::Switch *beep_switch_{nullptr};
    climate::ClimateModeMask supported_modes_{climate::CLIMATE_MODE_OFF, climate::CLIMATE_MODE_COOL,
        climate::CLIMATE_MODE_HEAT, climate::CLIMATE_MODE_FAN_ONLY, climate::CLIMATE_MODE_DRY};
    climate::ClimateSwingModeMask supported_swing_modes_{climate::CLIMATE_SWING_OFF, climate::CLIMATE_SWING_BOTH,
        climate::CLIMATE_SWING_VERTICAL, climate::CLIMATE_SWING_HORIZONTAL};
    climate::ClimatePresetMask supported_presets_{climate::CLIMATE_PRESET_NONE, climate::CLIMATE_PRESET_BOOST,
        climate::CLIMATE_PRESET_ECO};
    climate::ClimateFanModeMask supported_fan_modes_{climate::CLIMATE_FAN_AUTO, climate::CLIMATE_FAN_LOW,
        climate::CLIMATE_FAN_MEDIUM, climate::CLIMATE_FAN_HIGH, climate::CLIMATE_FAN_QUIET};
    bool med_low_fan_{false};
    bool med_high_fan_{false};
    bool quiet_preset_{false};
    bool preset_feedback_{false};
    bool restore_last_settings_{false};
    LastSettings last_settings_{};
    ESPPreferenceObject last_settings_pref_;
    binary_sensor::BinarySensor *communication_connected_{nullptr};
    sensor::Sensor *last_status_age_{nullptr};
    sensor::Sensor *invalid_frame_count_{nullptr};
    sensor::Sensor *response_timeout_count_{nullptr};
    sensor::Sensor *queue_rejection_count_{nullptr};
    uint32_t response_timeouts_{0};
    uint32_t queue_rejections_{0};
    uint32_t reported_frame_errors_{0};
    uint32_t frame_error_log_at_{0};
    bool has_frame_error_log_{false};

    bool get_response(uint8_t input);
    bool send_packet(const uint8_t *data, size_t size) override;
    void operation_finished(uint32_t generation, transport::Result result, const transport::Request &request) override;
    void apply_status_();
    void publish_presentation_();
    void publish_fan_(const transport::Request &shown);
    void publish_preset_(const transport::Request &shown);
    bool encode_fan_(const climate::ClimateCall &call, uint8_t &out) const;
    bool encode_preset_(const climate::ClimateCall &call, uint8_t &out) const;
    bool turns_on_(const transport::Request &request) const;
    void add_restored_settings_(transport::Request &request);
    void remember_settings_(float temperature, uint8_t fan);
    void update_warning_();
    void publish_diagnostics_();
    void publish_dry_offset_();
    bool status_stale_() const;
    void accepted_(const transport::Request &request, uint32_t generation);
    void request_update();
    void set_sensor(sensor::Sensor *sensor, float value);
};

class HisenseACDisplaySwitch : public switch_::Switch {
public:
    explicit HisenseACDisplaySwitch(HisenseAC *parent) : parent_(parent) {}

protected:
    void write_state(bool state) override;
    HisenseAC *parent_;
};

class HisenseACBeepSwitch : public switch_::Switch {
public:
    explicit HisenseACBeepSwitch(HisenseAC *parent) : parent_(parent) {}

protected:
    void write_state(bool state) override {
        parent_->set_beep(state);
        publish_state(state);
    }
    HisenseAC *parent_;
};

class HisenseACDryOffsetNumber : public number::Number {
public:
    explicit HisenseACDryOffsetNumber(HisenseAC *parent) : parent_(parent) { state = NAN; }
    void publish_unknown_state();

protected:
    void control(float value) override { parent_->set_dry_offset(value); }
    HisenseAC *parent_;
};

} // namespace hisense_ac
} // namespace esphome
