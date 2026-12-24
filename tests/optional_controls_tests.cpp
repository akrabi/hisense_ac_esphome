// Opt-in controls: Auto, extra fan speeds, Sleep/Quiet, beep and restored settings.
#include "test_support.h"
#include "hisense_ac.h"
#include "commands.h"
#include "command_goldens.h"

uint32_t esphome::test_clock = 0;
using namespace esphome;
using namespace esphome::hisense_ac;

// Simulated unit: applies every control packet and answers every status poll.
struct Unit {
    uart::UARTComponent bus;
    HisenseAC ac{&bus};
    bool reports_presets{true};
    bool resets_on_power{false};
    uint8_t mode{0x28}, fan{10}, sleep{0}, target{22}, room{24}, pipe{12}, compressor{50};
    bool eco{false}, boost{false}, quiet{false};
    std::vector<Bytes> controls;
    size_t seen{0};
    uint32_t reply_at{0};

    void start() {
        ac.set_supported_modes({climate::CLIMATE_MODE_OFF, climate::CLIMATE_MODE_COOL, climate::CLIMATE_MODE_HEAT,
                                climate::CLIMATE_MODE_DRY, climate::CLIMATE_MODE_FAN_ONLY, climate::CLIMATE_MODE_AUTO});
        ac.set_supported_presets({climate::CLIMATE_PRESET_NONE, climate::CLIMATE_PRESET_ECO,
                                  climate::CLIMATE_PRESET_BOOST, climate::CLIMATE_PRESET_SLEEP});
        ac.set_quiet_preset(true);
        ac.set_medium_fan_speeds(true, true);
        ac.set_preset_feedback(true);
        ac.setup();
        run(600);
    }
    Bytes report() const {
        auto frame = synthetic();
        frame[16] = fan; frame[17] = reports_presets ? sleep : 0;
        frame[18] = mode; frame[19] = target; frame[20] = room; frame[21] = pipe;
        if (reports_presets) {
            frame[35] = (eco ? 4 : 0) | (boost ? 2 : 0);
            frame[36] = quiet ? 4 : 0;
        }
        frame[41] = compressor;
        seal(frame);
        return frame;
    }
    void apply(const Bytes &wire_bytes) {
        Bytes p;
        for (size_t i = 0; i < wire_bytes.size(); ++i) {
            p.push_back(wire_bytes[i]);
            if (i >= 2 && i + 2 < wire_bytes.size() && wire_bytes[i] == 0xF4) ++i;
        }
        CHECK(p.size() == 50);
        auto sealed = p;
        seal(sealed);
        CHECK(sealed == p);
        if (p[16] & 1) { const uint8_t code = p[16] >> 1; fan = code == 0 ? 1 : code == 1 ? 2 : code < 5 ? code * 4 + 2 : code * 2; }
        if (p[17] & 1) sleep = p[17] & 0xFE;
        if (p[18] & 0x04) {
            const bool on = (p[18] & 0x08) != 0;
            if (on && !(mode & 0x08) && resets_on_power) { target = 26; fan = 1; }
            mode = (mode & 0xF0) | (on ? 8 : 0);
        }
        if (p[18] & 0x10) mode = (mode & 0x0F) | ((p[18] >> 5) << 4);
        if (p[19] & 1) target = p[19] >> 1;
        if (p[33] & 0x10) eco = (p[33] & 0x20) != 0;
        if (p[33] & 0x04) boost = (p[33] & 0x08) != 0;
        if (p[35] & 0x10) quiet = (p[35] & 0x20) != 0;
        if (boost) { target = 16; fan = 18; }
        controls.push_back(p);
    }
    void run(uint32_t ms) {
        for (const uint32_t end = test_clock + ms; test_clock != end; ++test_clock) {
            ac.loop();
            for (; seen < bus.tx.size(); ++seen) {
                if (bus.tx[seen][13] == 0x66) reply_at = test_clock + 80;
                else apply(bus.tx[seen]);
            }
            if (reply_at != 0 && test_clock == reply_at) {
                const auto bytes = wire(report());
                bus.rx.insert(bus.rx.end(), bytes.begin(), bytes.end());
                reply_at = 0;
            }
        }
    }
    void poll() { ac.update(); run(700); }
    void call(const climate::ClimateCall &request) { controls.clear(); ac.control(request); run(9000); }
};

climate::ClimateCall mode(climate::ClimateMode value) {
    climate::ClimateCall call;
    call.requested_mode = value;
    return call;
}
climate::ClimateCall preset(climate::ClimatePreset value) {
    climate::ClimateCall call;
    call.requested_preset = value;
    return call;
}

void auto_mode() {
    test_flash.clear();
    Unit unit;
    unit.start();
    unit.call(mode(climate::CLIMATE_MODE_AUTO));
    CHECK(unit.controls.size() == 1 && unit.controls[0][18] == 0x90);
    CHECK(unit.ac.mode == climate::CLIMATE_MODE_AUTO && !unit.ac.warning);
    CHECK(unit.ac.action == climate::CLIMATE_ACTION_COOLING);
    unit.pipe = 40;
    unit.poll();
    CHECK(unit.ac.action == climate::CLIMATE_ACTION_HEATING);
    unit.compressor = 0;
    unit.poll();
    CHECK(unit.ac.action == climate::CLIMATE_ACTION_IDLE);
    for (uint8_t raw = 4; raw <= 7; ++raw) {  // Remote offsets are still Auto.
        unit.mode = static_cast<uint8_t>(raw << 4 | 8);
        unit.poll();
        CHECK(unit.ac.mode == climate::CLIMATE_MODE_AUTO);
    }

    uart::UARTComponent bus;
    HisenseAC plain(&bus);  // Not offered unless it is configured.
    plain.control(mode(climate::CLIMATE_MODE_AUTO));
    plain.loop();
    CHECK(bus.tx.size() == 0 || bus.tx.back()[13] == 0x66);
    CHECK(plain.warning);
}

void five_fan_speeds() {
    test_flash.clear();
    Unit unit;
    unit.start();
    CHECK(unit.ac.custom_fans == std::vector<std::string>({"Med-Low", "Med-High"}));
    struct Case { const char *custom; climate::ClimateFanMode standard; uint8_t command, status; };
    const Case cases[] = {
        {"", climate::CLIMATE_FAN_AUTO, 0x01, 1}, {"", climate::CLIMATE_FAN_QUIET, 0x03, 2},
        {"", climate::CLIMATE_FAN_LOW, 0x0B, 10}, {"Med-Low", climate::CLIMATE_FAN_AUTO, 0x0D, 12},
        {"", climate::CLIMATE_FAN_MEDIUM, 0x0F, 14}, {"Med-High", climate::CLIMATE_FAN_AUTO, 0x11, 16},
        {"", climate::CLIMATE_FAN_HIGH, 0x13, 18}};
    unit.fan = 14;
    for (const auto &test : cases) {
        climate::ClimateCall call;
        if (*test.custom) call.requested_custom_fan = test.custom;
        else call.requested_fan = test.standard;
        unit.call(call);
        CHECK(unit.controls.size() == 1 && unit.controls[0][16] == test.command);
        CHECK(unit.fan == test.status && !unit.ac.warning);
        CHECK(unit.ac.custom_fan == test.custom);
        CHECK(*test.custom ? !unit.ac.fan_mode.has_value() : unit.ac.fan_mode == test.standard);
    }
    climate::ClimateCall invalid;
    invalid.requested_custom_fan = "Hurricane";
    unit.call(invalid);
    CHECK(unit.controls.empty() && unit.ac.warning);
}

void presets_with_feedback() {
    test_flash.clear();
    Unit unit;
    unit.start();
    CHECK(unit.ac.preset == climate::CLIMATE_PRESET_NONE);
    unit.call(preset(climate::CLIMATE_PRESET_SLEEP));
    CHECK(unit.sleep == 2 && unit.ac.preset == climate::CLIMATE_PRESET_SLEEP && !unit.ac.warning);
    climate::ClimateCall quiet;
    quiet.requested_custom_preset = "Quiet";
    unit.call(quiet);
    CHECK(unit.quiet && unit.sleep == 0 && unit.ac.custom_preset == "Quiet" && !unit.ac.preset.has_value());
    unit.call(preset(climate::CLIMATE_PRESET_ECO));
    CHECK(unit.eco && !unit.quiet && unit.ac.preset == climate::CLIMATE_PRESET_ECO && unit.ac.custom_preset.empty());
    CHECK(unit.fan == 10 && unit.target == 22);  // Presets leave the other settings alone.
    unit.call(preset(climate::CLIMATE_PRESET_NONE));
    CHECK(!unit.eco && unit.ac.preset == climate::CLIMATE_PRESET_NONE && !unit.ac.warning);

    unit.sleep = 6;  // Another sleep profile, chosen on the remote.
    unit.poll();
    CHECK(unit.ac.preset == climate::CLIMATE_PRESET_SLEEP);
    unit.call(preset(climate::CLIMATE_PRESET_SLEEP));
    CHECK(unit.controls.empty() && unit.sleep == 6);
    unit.call(preset(climate::CLIMATE_PRESET_NONE));
    CHECK(unit.sleep == 0);

    // A unit without preset bits: the packet goes out, the request ends with a
    // warning instead of blocking the queue, and the preset is not invented.
    Unit mute;
    mute.reports_presets = false;
    mute.start();
    mute.call(preset(climate::CLIMATE_PRESET_ECO));
    CHECK(mute.eco && mute.ac.preset == climate::CLIMATE_PRESET_NONE && mute.ac.warning);
    mute.call(preset(climate::CLIMATE_PRESET_NONE));
    CHECK(!mute.eco);
    mute.call(mode(climate::CLIMATE_MODE_DRY));
    CHECK(mute.ac.mode == climate::CLIMATE_MODE_DRY && !mute.ac.warning);
}

void beep() {
    test_flash.clear();
    Unit unit;
    HisenseACBeepSwitch beep_switch(&unit.ac);
    unit.ac.set_beep_switch(&beep_switch);
    beep_switch.initial_state = false;
    unit.start();
    CHECK(!beep_switch.state && beep_switch.publications.size() == 1);
    for (int target = 16; target <= 32; ++target) {
        climate::ClimateCall call;
        call.requested_temperature = static_cast<float>(target);
        unit.call(call);
        CHECK(unit.target == target && (unit.controls.empty() || unit.controls[0][23] == 0));
    }
    unit.call(mode(climate::CLIMATE_MODE_HEAT));
    CHECK(!unit.controls.empty());
    for (const auto &packet : unit.controls) CHECK((packet[23] & 0x04) == 0);
    beep_switch.control(true);
    CHECK(beep_switch.state);
    unit.call(mode(climate::CLIMATE_MODE_OFF));
    CHECK(unit.controls.size() == 1 && (unit.controls[0][23] & 0x04) != 0);
    CHECK(unit.controls[0] == Bytes(golden::off, golden::off + sizeof(golden::off)));

    // Every captured packet keeps its remaining bytes. Dry adjustment keeps all of them.
    CommandPacket silent, dry;
    CHECK(encode_without_beep(golden::mode_heat, sizeof(golden::mode_heat), silent) && silent.data[19] == 0x2F);
    CHECK(encode_dry_offset(-4, dry) && encode_without_beep(dry.data, dry.size, silent));
    CHECK(Bytes(silent.data, silent.data + silent.size) == Bytes(dry.data, dry.data + dry.size));
}

void restored_settings() {
    test_flash.clear();
    {
        Unit unit;
        unit.ac.set_restore_last_settings(true);
        unit.resets_on_power = true;
        unit.target = 20;
        unit.start();
        unit.call(mode(climate::CLIMATE_MODE_OFF));
        unit.target = 25;  // Reported while off: not a running setting.
        unit.poll();
        unit.call(mode(climate::CLIMATE_MODE_HEAT));
        CHECK(unit.target == 20 && unit.fan == 10 && !unit.ac.warning);
        CHECK(unit.ac.target_temperature == 20 && unit.ac.fan_mode == climate::CLIMATE_FAN_LOW);

        unit.call(mode(climate::CLIMATE_MODE_OFF));
        auto explicit_target = mode(climate::CLIMATE_MODE_COOL);
        explicit_target.requested_temperature = 24;
        unit.call(explicit_target);
        CHECK(unit.target == 24 && unit.fan == 10);

        unit.call(preset(climate::CLIMATE_PRESET_BOOST));  // Forces 16 C and High.
        CHECK(unit.boost && unit.target == 16 && !unit.ac.warning);
        unit.call(preset(climate::CLIMATE_PRESET_NONE));
        CHECK(!unit.boost && unit.target == 24 && unit.fan == 10);
        unit.call(mode(climate::CLIMATE_MODE_OFF));
        unit.call(mode(climate::CLIMATE_MODE_DRY));  // Dry picks its own target.
        for (const auto &packet : unit.controls) CHECK((packet[19] & 1) == 0 || packet[18] != 0);
        unit.call(mode(climate::CLIMATE_MODE_OFF));
    }
    Unit rebooted;  // The settings survive a restart of the ESP32.
    rebooted.ac.set_restore_last_settings(true);
    rebooted.resets_on_power = true;
    rebooted.mode = 0x20;
    rebooted.target = 30;
    rebooted.start();
    rebooted.call(mode(climate::CLIMATE_MODE_COOL));
    CHECK(rebooted.target == 24 && rebooted.fan == 10);

    Unit disabled;
    disabled.resets_on_power = true;
    disabled.mode = 0x20;
    disabled.start();
    disabled.call(mode(climate::CLIMATE_MODE_COOL));
    CHECK(disabled.target == 26);  // The unit's own default.
}

int main() {
    auto_mode();
    five_fan_speeds();
    presets_with_feedback();
    beep();
    restored_settings();
    return 0;
}
