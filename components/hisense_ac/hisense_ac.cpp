#include "hisense_ac.h"
#include "temperature.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#if defined(USE_NUMBER) && defined(USE_CONTROLLER_REGISTRY)
#include "esphome/core/controller_registry.h"
#endif
#ifdef USE_ESP32
#include "esphome/components/uart/uart_component_esp_idf.h"
#include "soc/soc_caps.h"
static_assert(SOC_UART_FIFO_LEN >= esphome::hisense_ac::transport::MAX_PACKET_SIZE,
              "Hisense packets must fit the hardware TX FIFO");
#endif

namespace esphome {
namespace hisense_ac {
static const char *const TAG = "hisense_ac";
namespace {
constexpr const char *FAN_MED_LOW = "Med-Low";
constexpr const char *FAN_MED_HIGH = "Med-High";
constexpr const char *PRESET_NAME_QUIET = "Quiet";

const char *result_name(transport::Result result) {
    switch (result) {
        case transport::Result::CONFIRMED: return "CONFIRMED";
        case transport::Result::UNVERIFIED: return "UNVERIFIED";
        case transport::Result::TIMEOUT: return "TIMEOUT";
        case transport::Result::EXPIRED: return "EXPIRED";
        case transport::Result::CANCELLED: return "CANCELLED";
        case transport::Result::SUPERSEDED: return "SUPERSEDED";
        case transport::Result::UNSUPPORTED: return "UNSUPPORTED";
        case transport::Result::PREREQUISITE: return "PREREQUISITE";
        case transport::Result::WRITE_FAILED: return "WRITE_FAILED";
    }
    return "UNKNOWN";
}

void log_request(const void *ac, uint32_t generation, const char *event, const transport::Request &request) {
#ifdef ESPHOME_LOG_HAS_DEBUG
    char values[7][32]{};
    if (request.fields & transport::MODE)
        std::snprintf(values[0], sizeof(values[0]), " mode=%u", static_cast<unsigned>(request.mode));
    if (request.fields & transport::TEMPERATURE)
        std::snprintf(values[1], sizeof(values[1]), " target=%.2fC", request.temperature);
    if (request.fields & transport::FAN)
        std::snprintf(values[2], sizeof(values[2]), " fan=%u", static_cast<unsigned>(request.fan));
    if (request.fields & transport::SWING)
        std::snprintf(values[3], sizeof(values[3]), " swing=%u", static_cast<unsigned>(request.swing));
    if (request.fields & transport::PRESET)
        std::snprintf(values[4], sizeof(values[4]), " preset=%u", static_cast<unsigned>(request.preset));
    if (request.fields & transport::FIELD_DISPLAY)
        std::snprintf(values[5], sizeof(values[5]), " display=%u", static_cast<unsigned>(request.display));
    if (request.fields & transport::DRY_OFFSET)
        std::snprintf(values[6], sizeof(values[6]), " dry_offset=%d", static_cast<int>(request.dry_offset));
    ESP_LOGD(TAG, "AC=%p Operation %u %s: fields=0x%02X%s%s%s%s%s%s%s protocol=%s",
             ac, static_cast<unsigned>(generation), event, static_cast<unsigned>(request.fields),
             values[0], values[1], values[2], values[3], values[4], values[5], values[6], request.fahrenheit ? "F" : "C");
#endif
}

void log_packet(const void *ac, const char *direction, const uint8_t *data, size_t size) {
#ifdef ESPHOME_LOG_HAS_DEBUG
    // Bound each log line so even the largest supported frame is not truncated.
    constexpr size_t CHUNK_SIZE = 32;
    for (size_t offset = 0; offset < size; offset += CHUNK_SIZE) {
        const size_t count = std::min(CHUNK_SIZE, size - offset);
        char hex[CHUNK_SIZE * 3];
        ESP_LOGD("hisense_ac.protocol", "AC=%p %s bytes=%u offset=%u: %s", ac, direction,
                 static_cast<unsigned>(size), static_cast<unsigned>(offset),
                 format_hex_pretty_to(hex, sizeof(hex), data + offset, count, ' '));
    }
#endif
}

bool encode_mode(climate::ClimateMode mode, uint8_t &out) {
    switch (mode) {
        case climate::CLIMATE_MODE_OFF: out = transport::MODE_OFF; return true;
        case climate::CLIMATE_MODE_FAN_ONLY: out = 0; return true;
        case climate::CLIMATE_MODE_HEAT: out = 1; return true;
        case climate::CLIMATE_MODE_COOL: out = 2; return true;
        case climate::CLIMATE_MODE_DRY: out = 3; return true;
        case climate::CLIMATE_MODE_AUTO: out = transport::MODE_AUTO; return true;
        default: return false;
    }
}
bool encode_fan(climate::ClimateFanMode fan, uint8_t &out) {
    switch (fan) {
        case climate::CLIMATE_FAN_AUTO: out = 0; return true;
        case climate::CLIMATE_FAN_QUIET: out = 2; return true;
        case climate::CLIMATE_FAN_LOW: out = 10; return true;
        case climate::CLIMATE_FAN_MEDIUM: out = 14; return true;
        case climate::CLIMATE_FAN_HIGH: out = 18; return true;
        default: return false;
    }
}
bool encode_swing(climate::ClimateSwingMode swing, uint8_t &out) {
    switch (swing) {
        case climate::CLIMATE_SWING_OFF: out = 0; return true;
        case climate::CLIMATE_SWING_HORIZONTAL: out = 1; return true;
        case climate::CLIMATE_SWING_VERTICAL: out = 2; return true;
        case climate::CLIMATE_SWING_BOTH: out = 3; return true;
        default: return false;
    }
}
}  // namespace

HisenseAC::HisenseAC(uart::UARTComponent *parent) : PollingComponent(5000), uart::UARTDevice(parent) {}
void HisenseAC::set_temperature_unit(Temperature_Unit unit) { temp_unit = unit; }
void HisenseAC::set_compressor_frequency(sensor::Sensor *sensor) { compressor_frequency = sensor; }
void HisenseAC::set_compressor_frequency_setting(sensor::Sensor *sensor) { compressor_frequency_setting = sensor; }
void HisenseAC::set_compressor_frequency_send(sensor::Sensor *sensor) { compressor_frequency_send = sensor; }
void HisenseAC::set_outdoor_temperature(sensor::Sensor *sensor) { outdoor_temperature = sensor; }
void HisenseAC::set_outdoor_condenser_temperature(sensor::Sensor *sensor) { outdoor_condenser_temperature = sensor; }
void HisenseAC::set_compressor_exhaust_temperature(sensor::Sensor *sensor) { compressor_exhaust_temperature = sensor; }
void HisenseAC::set_target_exhaust_temperature(sensor::Sensor *sensor) { target_exhaust_temperature = sensor; }
void HisenseAC::set_indoor_pipe_temperature(sensor::Sensor *sensor) { indoor_pipe_temperature = sensor; }
void HisenseAC::set_indoor_humidity_setting(sensor::Sensor *sensor) { indoor_humidity_setting = sensor; }
void HisenseAC::set_indoor_humidity_status(sensor::Sensor *sensor) { indoor_humidity_status = sensor; }
void HisenseAC::set_display_switch(switch_::Switch *display_switch) { display_switch_ = display_switch; }

bool HisenseAC::set_display(bool state) {
    transport::Request request;
    request.fields = transport::FIELD_DISPLAY;
    request.display = state;
    uint32_t generation;
    if (!transport_.enqueue(request, millis(), generation)) {
        if (queue_rejections_ != UINT32_MAX) ++queue_rejections_;
        ESP_LOGW("hisense_ac", "Display request rejected: operation queue full.");
        operation_warning_ = true;
        update_warning_();
        return false;
    }
    accepted_(request, generation);
    return true;
}

void HisenseACDisplaySwitch::write_state(bool state) {
    parent_->set_display(state);
}

void HisenseACDryOffsetNumber::publish_unknown_state() {
    if (!has_state()) return;
    // Number::publish_state() always marks the value present, even for NAN.
    state = NAN;
    set_has_state(false);
    state_callback_.call(state);
#if defined(USE_NUMBER) && defined(USE_CONTROLLER_REGISTRY)
    ControllerRegistry::notify_number_update(this);
#endif
}

bool HisenseAC::set_dry_offset(float offset) {
    if (dry_offset_number_ == nullptr || !std::isfinite(offset) || offset < -7 || offset > 7 ||
        std::trunc(offset) != offset || temp_unit != CELSIUS ||
        !supported_modes_.count(climate::CLIMATE_MODE_DRY)) {
        ESP_LOGW(TAG, "Dry adjustment rejected: configure dry_offset with Celsius/DRY; value must be a whole number from -7 to 7.");
        operation_warning_ = true;
        update_warning_();
        return false;
    }
    const auto context = pending_.present(confirmed_, true);
    if (!has_status_ || communication_warning_ || status_stale_() || status_.run_status == 0 || status_.mode_status != 3 ||
        ((context.fields & transport::MODE) && context.mode != 3)) {
        ESP_LOGW(TAG, "Dry adjustment rejected: active Dry mode with communication is required.");
        operation_warning_ = true;
        update_warning_();
        return false;
    }
    transport::Request request;
    request.fields = transport::DRY_OFFSET;
    request.dry_offset = static_cast<int8_t>(offset);
    uint32_t generation;
    if (!transport_.enqueue(request, millis(), generation)) {
        if (queue_rejections_ != UINT32_MAX) ++queue_rejections_;
        ESP_LOGW(TAG, "Dry adjustment rejected: operation queue full.");
        operation_warning_ = true;
        update_warning_();
        return false;
    }
    accepted_(request, generation);
    return true;
}

void HisenseAC::setup() {
    started_at_ = millis();
    if (med_low_fan_ && med_high_fan_) set_supported_custom_fan_modes({FAN_MED_LOW, FAN_MED_HIGH});
    else if (med_low_fan_) set_supported_custom_fan_modes({FAN_MED_LOW});
    else if (med_high_fan_) set_supported_custom_fan_modes({FAN_MED_HIGH});
    if (quiet_preset_) set_supported_custom_presets({PRESET_NAME_QUIET});
    if (restore_last_settings_) {
        last_settings_pref_ = make_entity_preference<LastSettings>();
        if (!last_settings_pref_.load(&last_settings_)) last_settings_ = {};
    }
    if (beep_switch_ != nullptr) {
        const auto beep = beep_switch_->get_initial_state_with_restore_mode();
        if (beep.has_value()) {
            set_beep(*beep);
            beep_switch_->publish_state(*beep);
        }
    }
    request_update();
    update_warning_();
    publish_diagnostics_();
}

void HisenseAC::dump_config() {
    LOG_CLIMATE("", "Hisense AC", this);
    ESP_LOGCONFIG("hisense_ac", "  Protocol temperatures: %s", temp_unit == FAHRENHEIT ? "Fahrenheit" : "Celsius");
    ESP_LOGCONFIG("hisense_ac", "  State reporting: %s", optimistic_ ? "optimistic with reconciliation" : "device-reported");
    ESP_LOGCONFIG("hisense_ac", "  UART: dedicated ESP32 hardware, 9600 8N1");
    ESP_LOGCONFIG("hisense_ac", "  Poll interval: %u ms; response timeout: %u ms; operation lifetime: %u ms",
                  static_cast<unsigned>(get_update_interval()), static_cast<unsigned>(transport::RESPONSE_TIMEOUT_MS),
                  static_cast<unsigned>(transport::OPERATION_TIMEOUT_MS));
    ESP_LOGCONFIG("hisense_ac", "  Pending operation capacity: %u", static_cast<unsigned>(transport::QUEUE_CAPACITY));
    LOG_NUMBER("  ", "Dry adjustment", dry_offset_number_);
}

void HisenseAC::loop() {
    parser_.expire(millis());
    if (pending_.expire(millis())) {
        presentation_dirty_ = optimistic_;
        operation_warning_ = true;
        request_update();
        ESP_LOGW("hisense_ac", "Pending state expired without confirmation.");
    }
    // Bound RX work so a noisy line cannot starve deadlines or other components.
    for (size_t budget = 0; budget < 512 && available(); ++budget) {
        if (get_response(read())) apply_status_();
    }
    transport_.tick(millis());
    if (parser_.invalid_frames() != reported_frame_errors_ &&
        (!has_frame_error_log_ || millis() - frame_error_log_at_ >= 30000)) {
        reported_frame_errors_ = parser_.invalid_frames();
        frame_error_log_at_ = millis();
        has_frame_error_log_ = true;
        ESP_LOGW(TAG, "Discarded invalid UART frames: %u; last reason: %s",
                 static_cast<unsigned>(reported_frame_errors_), parser_.last_error_name());
    }
    if (status_stale_()) communication_warning_ = true;
    publish_dry_offset_();
    update_warning_();
    publish_diagnostics_();
    if (presentation_dirty_) publish_presentation_();
}

bool HisenseAC::status_stale_() const {
    uint64_t stale = static_cast<uint64_t>(get_update_interval()) * 3;
    if (stale < 10000) stale = 10000;
    if (stale > 0x7FFFFFFF) stale = 0x7FFFFFFF;
    return static_cast<uint32_t>(millis() - (has_status_ ? last_status_at_ : started_at_)) >= stale;
}

bool HisenseAC::get_response(uint8_t input) {
    const size_t size = parser_.feed(input, millis());
    if (size == 0) return false;
    log_packet(this, "RX decoded", parser_.data(), size);
    if (size >= 18) {
        ESP_LOGD("hisense_ac.protocol", "AC=%p RX decoded bytes=%u class=0x%02X", static_cast<const void *>(this),
                 static_cast<unsigned>(size), static_cast<unsigned>(parser_.data()[13]));
    } else {
        ESP_LOGD("hisense_ac.protocol", "AC=%p RX decoded bytes=%u class=n/a", static_cast<const void *>(this),
                 static_cast<unsigned>(size));
    }
    if (!protocol::decode_status(parser_.data(), size, status_)) {
        if (protocol::is_status_frame_size(size) && parser_.data()[13] == 0x65) {
            ESP_LOGD(TAG, "AC=%p Control response (82 bytes, class=0x65); not used for state or command confirmation.",
                     static_cast<const void *>(this));
        } else if (size >= 18) {
            ESP_LOGD(TAG, "AC=%p Ignoring unsupported response (%u bytes, class=0x%02X).",
                     static_cast<const void *>(this), static_cast<unsigned>(size),
                     static_cast<unsigned>(parser_.data()[13]));
        } else {
            ESP_LOGD(TAG, "AC=%p Ignoring unsupported response (%u bytes, class=n/a).",
                     static_cast<const void *>(this), static_cast<unsigned>(size));
        }
        return false;
    }
    has_status_ = true;
    last_status_at_ = millis();
    communication_warning_ = false;
    transport_.receive(status_, last_status_at_);
    return true;
}

bool HisenseAC::send_packet(const uint8_t *data, size_t size) {
    // Final YAML validation requires this backend and exclusive ownership.
    auto *backend = static_cast<uart::IDFUARTComponent *>(parent_);
    if (size > transport::MAX_PACKET_SIZE || backend->is_failed()) return false;
#if defined(USE_ESP32) && SOC_UART_LP_NUM >= 1
    // Some ESP32 variants also expose a smaller LP UART. Do not apply the
    // high-power FIFO assumption to whichever UART ESPHome actually assigned.
    if (backend->get_hw_serial_number() >= SOC_UART_HP_NUM && size > SOC_LP_UART_FIFO_LEN) {
        ESP_LOGW("hisense_ac", "Assigned LP UART FIFO is too small for this packet; transmission refused.");
        return false;
    }
#endif
    const uint32_t started = millis();
    write_array(data, size);
    if (millis() - started >= 10)
        ESP_LOGW("hisense_ac", "UART write exceeded 10 ms; check exclusive bus ownership and backend.");
    log_packet(this, "TX wire", data, size);
    return !backend->is_failed();
}

void HisenseAC::operation_finished(uint32_t generation, transport::Result result,
                                  const transport::Request &request) {
    log_request(this, generation, result_name(result), request);
    if (result == transport::Result::TIMEOUT && response_timeouts_ != UINT32_MAX) ++response_timeouts_;
    const bool changed = pending_.complete(generation);
    presentation_dirty_ |= changed && optimistic_;
    if (result == transport::Result::UNVERIFIED) {
        ESP_LOGW("hisense_ac", "Settings sent, but the AC did not report all of them back.");
        operation_warning_ = true;
    } else if (result == transport::Result::CONFIRMED) {
        if (generation == latest_generation_) operation_warning_ = false;
    } else if (result != transport::Result::SUPERSEDED) {
        ESP_LOGW("hisense_ac", "Operation %u ended without confirmation (reason %u).",
                 static_cast<unsigned>(generation), static_cast<unsigned>(result));
        if (generation == 0) communication_warning_ = true;
        else operation_warning_ = true;
    }
}

void HisenseAC::apply_status_() {
    const float target = status_.indoor_temperature_setting;
    const float current = status_.indoor_temperature_status;
    bool unknown = false;
    const bool valid_target = (temp_unit == CELSIUS && target > 7 && target < 33) ||
                              (temp_unit == FAHRENHEIT && target > 45 && target < 91);
    const bool valid_mode = status_.run_status == 0 || status_.mode_status <= 7;
    const bool offset_mode = dry_offset_number_ != nullptr && status_.mode_status == 3;
    if (offset_mode) {
        // The device's derived Dry target can exceed normal setpoint bounds.
        confirmed_.fields &= ~transport::TEMPERATURE;
        if (status_.run_status != 0 && (status_.temperature_compensation_raw >> 4) == 0x08) {
            unknown = true;
        }
    } else if (valid_target) {
        confirmed_.temperature = temperature::from_device(status_.indoor_temperature_setting, temp_unit == FAHRENHEIT);
        confirmed_.fahrenheit = temp_unit == FAHRENHEIT;
        confirmed_.fields |= transport::TEMPERATURE;
    } else unknown = true;
    if ((temp_unit == CELSIUS && current > 1 && current < 49) ||
        (temp_unit == FAHRENHEIT && current > 34 && current < 120))
        reported_current_ = temperature::from_device(status_.indoor_temperature_status, temp_unit == FAHRENHEIT);
    else unknown = true;
    const bool running = status_.compressor_frequency > 0;
    if (status_.run_status == 0) {
        confirmed_.mode = transport::MODE_OFF;
        confirmed_.fields |= transport::MODE;
        reported_action_ = climate::CLIMATE_ACTION_OFF;
        has_reported_action_ = true;
    } else if (status_.mode_status <= 7) {
        confirmed_.mode = transport::normalize_mode_status(status_.mode_status);
        confirmed_.fields |= transport::MODE;
        has_reported_action_ = true;
        switch (status_.mode_status) {
            case 0: reported_action_ = climate::CLIMATE_ACTION_FAN; break;
            case 1: reported_action_ = running ? climate::CLIMATE_ACTION_HEATING : climate::CLIMATE_ACTION_IDLE; break;
            case 2: reported_action_ = running ? climate::CLIMATE_ACTION_COOLING : climate::CLIMATE_ACTION_IDLE; break;
            case 3: reported_action_ = running ? climate::CLIMATE_ACTION_DRYING : climate::CLIMATE_ACTION_IDLE; break;
            default:  // Auto does not report its direction; the indoor coil shows it.
                reported_action_ = !running ? climate::CLIMATE_ACTION_IDLE :
                                   status_.indoor_pipe_temperature < status_.indoor_temperature_status ?
                                   climate::CLIMATE_ACTION_COOLING : climate::CLIMATE_ACTION_HEATING;
                break;
        }
    } else unknown = true;
    confirmed_.swing = (status_.left_right ? 1 : 0) | (status_.up_down ? 2 : 0);
    confirmed_.display = status_.back_led;
    confirmed_.fields |= transport::SWING | transport::FIELD_DISPLAY;
    const uint8_t fan = normalize_fan_status(status_.wind_status);
    switch (fan) {
        case 0: case 2: case 10: case 12: case 14: case 16: case 18:
            confirmed_.fan = fan;
            confirmed_.fields |= transport::FAN;
            break;
        default: unknown = true; break;
    }
    if (preset_feedback_) {
        confirmed_.preset = reported_preset(status_);
        confirmed_.fields |= transport::PRESET;
    }
    if (unknown && (!has_unknown_warning_ || millis() - unknown_warning_at_ >= 30000)) {
        has_unknown_warning_ = true;
        unknown_warning_at_ = millis();
        ESP_LOGW("hisense_ac", "Unsupported status fields: mode=%u fan=%u target=%u current=%u byte26=0x%02X; retaining known fields.",
                 status_.mode_status, status_.wind_status, status_.indoor_temperature_setting,
                 status_.indoor_temperature_status, static_cast<unsigned>(status_.temperature_compensation_raw));
    }
    if (!offset_mode && valid_target && valid_mode && !transport_.busy() &&
        !(pending_.fields() & (transport::MODE | transport::TEMPERATURE)))
        save_target_temperture();
    // Dry picks its own target and fan; Fan-only has no target. Neither is worth restoring.
    const bool has_setpoint = status_.run_status != 0 && valid_mode && status_.mode_status != 0 && status_.mode_status != 3;
    if (has_setpoint && valid_target && !status_.boost && !transport_.busy() && pending_.fields() == 0)
        remember_settings_(confirmed_.temperature, confirmed_.fan);
    set_sensor(compressor_frequency, status_.compressor_frequency);
    set_sensor(compressor_frequency_setting, status_.compressor_frequency_setting);
    set_sensor(compressor_frequency_send, status_.compressor_frequency_send);
    set_sensor(outdoor_temperature, status_.outdoor_temperature);
    set_sensor(outdoor_condenser_temperature, status_.outdoor_condenser_temperature);
    set_sensor(compressor_exhaust_temperature, status_.compressor_exhaust_temperature);
    set_sensor(target_exhaust_temperature, status_.target_exhaust_temperature);
    set_sensor(indoor_pipe_temperature, status_.indoor_pipe_temperature);
    set_sensor(indoor_humidity_setting, status_.indoor_humidity_setting);
    set_sensor(indoor_humidity_status, status_.indoor_humidity_status);
    publish_presentation_();
}

void HisenseAC::publish_presentation_() {
    presentation_dirty_ = false;
    const auto shown = pending_.present(confirmed_, optimistic_);
    // back_led is verified on the ACOND unit and the maintainer's device; see doc/protocol.md.
    if (display_switch_ != nullptr && (shown.fields & transport::FIELD_DISPLAY))
        display_switch_->publish_state(shown.display);
    if (dry_offset_number_ != nullptr && (shown.fields & transport::MODE) && shown.mode == 3)
        target_temperature = NAN;
    else if (shown.fields & transport::TEMPERATURE) target_temperature = shown.temperature;
    else target_temperature = NAN;
    current_temperature = reported_current_;
    publish_fan_(shown);
    if (shown.fields & transport::SWING) {
        const climate::ClimateSwingMode swings[] = {climate::CLIMATE_SWING_OFF, climate::CLIMATE_SWING_HORIZONTAL,
                                                    climate::CLIMATE_SWING_VERTICAL, climate::CLIMATE_SWING_BOTH};
        swing_mode = swings[shown.swing];
    }
    publish_preset_(shown);
    if (has_reported_action_) action = reported_action_;
    // Climate mode/action have no unknown representation. Before the first
    // report, keep measurements unpublished rather than synthesizing Off.
    if (!(shown.fields & transport::MODE) || !has_reported_action_) return;
    const climate::ClimateMode modes[] = {climate::CLIMATE_MODE_FAN_ONLY, climate::CLIMATE_MODE_HEAT,
                                          climate::CLIMATE_MODE_COOL, climate::CLIMATE_MODE_DRY,
                                          climate::CLIMATE_MODE_OFF, climate::CLIMATE_MODE_AUTO};
    mode = modes[shown.mode];
    publish_state();
}

void HisenseAC::publish_fan_(const transport::Request &shown) {
    fan_mode.reset();
    clear_custom_fan_mode_();
    if (!(shown.fields & transport::FAN)) return;
    switch (shown.fan) {
        case 0: fan_mode = climate::CLIMATE_FAN_AUTO; break;
        case 2: fan_mode = climate::CLIMATE_FAN_QUIET; break;
        // Without their own entries, speeds 2 and 4 are grouped for display only.
        case 12:
            if (med_low_fan_) { set_custom_fan_mode_(FAN_MED_LOW); break; }
            [[fallthrough]];
        case 10: fan_mode = climate::CLIMATE_FAN_LOW; break;
        case 16:
            if (med_high_fan_) { set_custom_fan_mode_(FAN_MED_HIGH); break; }
            [[fallthrough]];
        case 14: fan_mode = climate::CLIMATE_FAN_MEDIUM; break;
        case 18: fan_mode = climate::CLIMATE_FAN_HIGH; break;
    }
}

void HisenseAC::publish_preset_(const transport::Request &shown) {
    preset.reset(); // Never fabricate a confirmed preset from unverified bits.
    clear_custom_preset_();
    if (!(shown.fields & transport::PRESET)) return;
    if (shown.preset == PRESET_QUIET) {
        if (quiet_preset_) set_custom_preset_(PRESET_NAME_QUIET);
        return;
    }
    const climate::ClimatePreset presets[] = {climate::CLIMATE_PRESET_NONE, climate::CLIMATE_PRESET_BOOST,
                                             climate::CLIMATE_PRESET_ECO, climate::CLIMATE_PRESET_SLEEP};
    // The remote can start a preset that this configuration does not offer.
    if (supported_presets_.count(presets[shown.preset])) preset = presets[shown.preset];
}

void HisenseAC::update_warning_() {
    if (operation_warning_) status_set_warning("AC operation not confirmed");
    else if (communication_warning_) status_set_warning("Waiting for valid AC status");
    else status_clear_warning();
}

void HisenseAC::publish_diagnostics_() {
    const bool connected = has_status_ && !communication_warning_;
    if (communication_connected_ != nullptr &&
        (!communication_connected_->has_state() || communication_connected_->state != connected))
        communication_connected_->publish_state(connected);
    if (has_status_)
        set_sensor(last_status_age_, static_cast<uint32_t>(millis() - last_status_at_) / 1000);
    set_sensor(invalid_frame_count_, parser_.invalid_frames());
    set_sensor(response_timeout_count_, response_timeouts_);
    set_sensor(queue_rejection_count_, queue_rejections_);
}

void HisenseAC::publish_dry_offset_() {
    if (dry_offset_number_ == nullptr) return;
    float value = NAN;
    const uint8_t nibble = status_.temperature_compensation_raw >> 4;
    if (has_status_ && !communication_warning_ && status_.run_status != 0 &&
        status_.mode_status == 3 && nibble != 0x08)
        value = nibble & 0x08 ? -static_cast<int>(nibble & 0x07) : nibble;
    if (std::isnan(value))
        dry_offset_number_->publish_unknown_state();
    else if (!dry_offset_number_->has_state() || value != dry_offset_number_->state)
        dry_offset_number_->publish_state(value);
}

void HisenseAC::accepted_(const transport::Request &request, uint32_t generation) {
    log_request(this, generation, "ACCEPTED", request);
    latest_generation_ = generation;
    if (request.fields == transport::DRY_OFFSET) return;  // Never overlay the climate target/mode.
    pending_.accept(request, generation, millis());
    if (optimistic_) publish_presentation_();
}

void HisenseAC::request_update() { transport_.request_poll(); }

void HisenseAC::update() {
    request_update();
}

bool HisenseAC::encode_fan_(const climate::ClimateCall &call, uint8_t &out) const {
    if (call.has_custom_fan_mode()) {
        const auto name = call.get_custom_fan_mode();
        const bool med_low = name == FAN_MED_LOW;
        out = med_low ? 12 : 16;
        return med_low ? med_low_fan_ : name == FAN_MED_HIGH && med_high_fan_;
    }
    return supported_fan_modes_.count(*call.get_fan_mode()) && encode_fan(*call.get_fan_mode(), out);
}

bool HisenseAC::encode_preset_(const climate::ClimateCall &call, uint8_t &out) const {
    if (call.has_custom_preset()) {
        out = PRESET_QUIET;
        return quiet_preset_ && call.get_custom_preset() == PRESET_NAME_QUIET;
    }
    if (!supported_presets_.count(*call.get_preset())) return false;
    switch (*call.get_preset()) {
        case climate::CLIMATE_PRESET_NONE: out = PRESET_NONE; return true;
        case climate::CLIMATE_PRESET_BOOST: out = PRESET_BOOST; return true;
        case climate::CLIMATE_PRESET_ECO: out = PRESET_ECO; return true;
        case climate::CLIMATE_PRESET_SLEEP: out = PRESET_SLEEP; return true;
        default: return false;
    }
}

bool HisenseAC::turns_on_(const transport::Request &request) const {
    const auto shown = pending_.present(confirmed_, true);
    return (shown.fields & transport::MODE) && shown.mode == transport::MODE_OFF &&
           (request.fields & transport::MODE) && request.mode != transport::MODE_OFF;
}

// After power-on and Boost the unit can fall back to its own temperature and
// fan speed. Restored values are best effort, so they cannot fail the request.
void HisenseAC::add_restored_settings_(transport::Request &request) {
    if (!restore_last_settings_ || last_settings_.temperature == 0) return;
    const auto shown = pending_.present(confirmed_, true);
    const uint8_t next_mode = (request.fields & transport::MODE) ? request.mode : shown.mode;
    const bool boost_ends = preset_feedback_ && shown.preset == PRESET_BOOST &&
                            (request.fields & transport::PRESET) && request.preset != PRESET_BOOST;
    if (!turns_on_(request) && !boost_ends) return;
    if (next_mode == 0 || next_mode == 3 || next_mode == transport::MODE_OFF) return;
    uint8_t encoded;
    if (!(request.fields & transport::TEMPERATURE) &&
        temperature::normalize(last_settings_.temperature, request.fahrenheit, request.temperature, encoded)) {
        request.fields |= transport::TEMPERATURE;
        request.best_effort |= transport::TEMPERATURE;
    }
    if (!(request.fields & transport::FAN)) {
        request.fan = last_settings_.fan;
        // The remote can select speeds that the three-speed packets cannot send.
        if (!med_low_fan_ && !med_high_fan_ && (request.fan == 12 || request.fan == 16)) request.fan -= 2;
        request.fields |= transport::FAN;
        request.best_effort |= transport::FAN;
    }
}

void HisenseAC::remember_settings_(float temperature, uint8_t fan) {
    if (!restore_last_settings_ || (last_settings_.temperature == temperature && last_settings_.fan == fan)) return;
    last_settings_ = {temperature, fan};
    last_settings_pref_.save(&last_settings_);
}

void HisenseAC::control(const climate::ClimateCall &call) {
    ESP_LOGD(TAG, "AC=%p Climate request (ESPHome enums; -1=unset): mode=%d target_present=%u target=%.2fC fan=%d swing=%d preset=%d",
             static_cast<const void *>(this), call.get_mode().has_value() ? static_cast<int>(*call.get_mode()) : -1,
             static_cast<unsigned>(call.get_target_temperature().has_value()),
             call.get_target_temperature().has_value() ? *call.get_target_temperature() : NAN,
             call.get_fan_mode().has_value() ? static_cast<int>(*call.get_fan_mode()) : -1,
             call.get_swing_mode().has_value() ? static_cast<int>(*call.get_swing_mode()) : -1,
             call.get_preset().has_value() ? static_cast<int>(*call.get_preset()) : -1);
    transport::Request request;
    request.fahrenheit = temp_unit == FAHRENHEIT;
    bool valid = true;
    if (call.get_mode().has_value()) {
        request.fields |= transport::MODE;
        valid &= supported_modes_.count(*call.get_mode()) && encode_mode(*call.get_mode(), request.mode);
    }
    if (dry_offset_number_ != nullptr && call.get_target_temperature().has_value()) {
        const auto context = pending_.present(confirmed_, true);
        const bool dry = (request.fields & transport::MODE) ? request.mode == 3 :
                         ((context.fields & transport::MODE) && context.mode == 3) ||
                         (has_status_ && status_.mode_status == 3);
        if (dry) {
            ESP_LOGW(TAG, "Climate call rejected: use the Dry adjustment number instead of an absolute target in Dry mode.");
            operation_warning_ = true;
            update_warning_();
            return;
        }
    }
    if (call.get_preset().has_value() || call.has_custom_preset()) {
        request.fields |= transport::PRESET;
        valid &= encode_preset_(call, request.preset);
    }
    const bool restoring = restore_last_settings_ && last_settings_.temperature != 0 && turns_on_(request);
    const float remembered = restoring ? NAN : request.mode == 1 ? heat_tgt_temp : cool_tgt_temp;
    if (call.get_target_temperature().has_value() ||
        ((request.fields & transport::MODE) && (request.mode == 1 || request.mode == 2) && std::isfinite(remembered))) {
        const float target = call.get_target_temperature().has_value() ? *call.get_target_temperature() :
                             remembered;
        uint8_t encoded;
        const bool encodable = temperature::normalize(target, request.fahrenheit, request.temperature, encoded);
        valid &= encodable;
        if (encodable) {
            request.fields |= transport::TEMPERATURE;
        }
    }
    if (call.get_fan_mode().has_value() || call.has_custom_fan_mode()) {
        request.fields |= transport::FAN;
        valid &= encode_fan_(call, request.fan);
    }
    if (call.get_swing_mode().has_value()) {
        request.fields |= transport::SWING;
        valid &= supported_swing_modes_.count(*call.get_swing_mode()) && encode_swing(*call.get_swing_mode(), request.swing);
    }
    if (valid) add_restored_settings_(request);
    uint32_t generation;
    if (!valid || request.fields == 0) {
        ESP_LOGW("hisense_ac", "Climate call rejected: invalid or unsupported controls.");
        operation_warning_ = true;
        update_warning_();
        return;
    }
    if (!transport_.enqueue(request, millis(), generation)) {
        if (queue_rejections_ != UINT32_MAX) ++queue_rejections_;
        ESP_LOGW("hisense_ac", "Climate call rejected: operation queue full.");
        operation_warning_ = true;
        update_warning_();
        return;
    }
    if (call.get_target_temperature().has_value()) {
        const auto context = pending_.present(confirmed_, true);
        const auto memory_mode = (request.fields & transport::MODE) ? request.mode :
                                 (context.fields & transport::MODE) ? context.mode : transport::MODE_OFF;
        if (memory_mode == 1) heat_tgt_temp = request.temperature;
        else if (memory_mode == 2) cool_tgt_temp = request.temperature;
        if (memory_mode != 3)
            remember_settings_(request.temperature, (request.fields & transport::FAN) ? request.fan : last_settings_.fan);
    }
    accepted_(request, generation);
}

void HisenseAC::save_target_temperture() {
    if ((confirmed_.fields & (transport::MODE | transport::TEMPERATURE)) != (transport::MODE | transport::TEMPERATURE))
        return;
    if (confirmed_.mode == 2) cool_tgt_temp = confirmed_.temperature;
    else if (confirmed_.mode == 1) heat_tgt_temp = confirmed_.temperature;
}

void HisenseAC::set_sensor(sensor::Sensor *sensor, float value) {
    if (sensor != nullptr && (!sensor->has_state() || sensor->get_raw_state() != value))
        sensor->publish_state(value);
}

climate::ClimateTraits HisenseAC::traits() {
    climate::ClimateTraits traits;
    traits.add_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE);
    traits.add_feature_flags(climate::CLIMATE_SUPPORTS_ACTION);
    traits.set_visual_min_temperature(temp_unit == FAHRENHEIT ? temperature::from_device(61, true) : 16);
    traits.set_visual_max_temperature(30);
    traits.set_visual_temperature_step(temp_unit == FAHRENHEIT ? 5.0f / 9.0f : 1.0f);
    traits.set_supported_modes(supported_modes_);
    traits.set_supported_swing_modes(supported_swing_modes_);
    traits.set_supported_fan_modes(supported_fan_modes_);
    traits.set_supported_presets(supported_presets_);
    return traits;
}

}  // namespace hisense_ac
}  // namespace esphome
