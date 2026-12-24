# Hisense Air Conditioner ESPHome Configuration

Configure the `hisense_ac` external component for local Home Assistant climate
control, optional sensors and diagnostics over an ESP32 RS-485 connection.

For a short setup walkthrough, start with the [quick start](../../README.md#quick-start).
For full multi-room configurations, see the [examples](examples).

[Installation](#installation) | [Configuration variables](#configuration-variables) |
[State reporting](#state-reporting-and-migration) |
[Diagnostics](#optional-diagnostics-and-capabilities) |
[Debug logging](#debug-logging) | [Dry adjustment](#optional-dry-adjustment)

The examples download the component from GitHub, so they do not require a local
checkout. Copy `ac-common.yaml`, a room YAML and `secrets.yaml` into your ESPHome
configuration directory. Replace the example secrets, generate your own API
encryption key, and adjust the board, UART pins and network settings before use.
For local component development, replace the GitHub source with a `type: local`
source pointing to your checkout's `components` directory.

## Installation

Add the external component to your ESPHome configuration:

```yaml
external_components:
  - source: github://akrabi/hisense_ac_esphome
    components: [hisense_ac]
```


## Basic Configuration

```yaml
uart:
  id: uart_bus
  tx_pin: GPIO17
  rx_pin: GPIO16
  baud_rate: 9600

climate:
  - platform: hisense_ac
    name: "Air Conditioner"
    uart_id: uart_bus
    temperature_unit: CELSIUS
    display:
      name: "Display"
```

## Full Configuration with All Sensors

```yaml
climate:
  - platform: hisense_ac
    name: "Air Conditioner"
    temperature_unit: CELSIUS
    uart_id: uart_bus
    display:
      name: "Display"
    # Optional sensor configurations
    compressor_frequency:
      name: "Compressor Frequency"
      unit_of_measurement: "Hz"
    compressor_frequency_setting:
      name: "Compressor Frequency Setting"
      unit_of_measurement: "Hz"
    compressor_frequency_send:
      name: "Compressor Frequency Send"
      unit_of_measurement: "Hz"
    outdoor_temperature:
      name: "Outdoor Temperature"
      unit_of_measurement: "°C"
    outdoor_condenser_temperature:
      name: "Outdoor Condenser Temperature"
      unit_of_measurement: "°C"
    compressor_exhaust_temperature:
      name: "Compressor Exhaust Temperature"
      unit_of_measurement: "°C"
    target_exhaust_temperature:
      name: "Target Exhaust Temperature"
      unit_of_measurement: "°C"
    indoor_pipe_temperature:
      name: "Indoor Evaporator Inlet Temperature"
      unit_of_measurement: "°C"
    indoor_humidity_setting:
      name: "Indoor Humidity Setting"
      unit_of_measurement: "%"
    indoor_humidity_status:
      name: "Indoor Humidity Status"
      unit_of_measurement: "%"
```

## Configuration Variables

### Required Configuration
- **name** (*Required*, string): The name of the climate device
- **temperature_unit** (*Optional*, string): The AC protocol's temperature unit. Can be `CELSIUS` or `FAHRENHEIT`. Defaults to `CELSIUS`. This is not the Home Assistant display-unit preference.
- **display** (*Optional*, switch): Exposes the indoor unit display as a switch. Set `name` to enable it in Home Assistant.
- **optimistic** (*Optional*, boolean): Defaults to `false`. When enabled, accepted climate and display requests appear immediately, then reconcile with device status.
- **uart_id** (*Optional*, ID): Selects the top-level UART bus; required when multiple buses are configured. Each AC needs a dedicated bus.
- **update_interval** (*Optional*, time): Status polling interval. Defaults to `5s`.
- **uart** (*Required*, top-level configuration): UART bus configuration, separate from `climate`
  - **tx_pin** (*Required*, pin): TX pin
  - **rx_pin** (*Required*, pin): RX pin
  - **baud_rate** (*Required*, int): Baud rate (must be 9600)

### Optional Sensor Configuration
All sensor configurations follow the same pattern and are optional:
- **name** (*Required if sensor enabled*, string): Name of the sensor
- **unit_of_measurement** (*Optional*, string): Unit for the sensor
- **device_class** (*Optional*, string): Home Assistant device class

Frequency sensors default to Hz/frequency, temperature sensors to Celsius/
temperature, and humidity sensors to percent/humidity, all with measurement state
class and zero decimal places. Standard ESPHome sensor options, including
metadata overrides and filters, remain available. Metadata overrides alone do
not convert measurement values.

## State reporting and migration

Earlier versions published requested controls immediately. The default is now
**device-reported state**: commands are queued and the displayed state changes
when valid status arrives. Use `optimistic: true` for immediate climate/display
feedback. Measurements and compressor action always come from the AC.

Pending requests have a bounded lifetime and failures raise a component warning.
In optimistic mode, failure removes the pending state and restores the latest
known report; if no report exists, the component does not invent a replacement.
A timeout does not prove that the AC rejected a command. Controls are never
blindly retried. Swing sets explicit ON/OFF values for changed axes, confirming
each step by polling before proceeding; failed confirmation prevents the next
axis command. Physical horizontal swing support depends on the unit, and a
reported flag does not establish motor movement. See
[explicit swing control](../protocol.md#explicit-swing-control).
Preset commands remain available. By default preset status bits are not used: no
confirmed preset is fabricated, and sending a preset raises an
unverified-operation warning. See [preset feedback](#presets-with-feedback).

Each AC requires its own native ESP32 UART, RX and TX, at 9600/8N1.
Do not share the bus with other devices, `uart.write`, UART debug callbacks,
manual lambdas that write to the UART, or UART logger output. For adapters with
DE/RE pins, see [RS485 direction pin](#rs485-direction-pin). These constraints
allow complete short commands to fit the idle hardware FIFO without waiting for
line transmission. No blocking flush is used. Arduino and ESP-IDF ESP32
configurations use the IDF UART backend; other platforms/backends are not covered.

`temperature_unit` must match the device's protocol units. Climate values are
always Celsius internally; Home Assistant performs presentation conversion.
Fahrenheit controls use whole Fahrenheit steps (5/9 C); their default visual
range corresponds to 61-86 F. Celsius defaults remain 16-30 C. Visual overrides
must stay within encodable limits and use whole protocol-degree boundaries and
steps. The component does not change the AC's own display-unit setting.

The display status bit (`back_led`, byte 37, mask `0x80`) is verified on the
ACOND ASTI-09UW4RVEDC00 / AEH-W4B1 and the maintainer's device. This is not a
guarantee that every model supports display control.

## Optional diagnostics and capabilities

Add these under the `hisense_ac` climate entry to expose diagnostic entities:

```yaml
communication_connected:
  name: "AC Communication"
last_status_age:
  name: "AC Last Status Age"
invalid_frame_count:
  name: "AC Invalid Frames"
response_timeout_count:
  name: "AC Response Timeouts"
queue_rejection_count:
  name: "AC Queue Rejections"
```

Communication is false before the first valid report, after a failed standalone
status transaction, or when no status arrives for three polling intervals
(at least 10 seconds). It recovers on a valid status, independently of warnings
about unconfirmed controls. Status age is seconds since the last valid report
and remains unknown until one arrives. Counters reset on reboot: invalid frames
count malformed framed candidates and partial-frame timeouts, response timeouts
count unanswered status transactions, and queue rejections count operations
refused for lack of capacity (not invalid user controls). A valid but unsupported
status layout is logged and ignored, not counted as a checksum error.

Limit advertised controls for a unit with fewer capabilities:

```yaml
supported_modes: ["OFF", COOL, DRY, FAN_ONLY]
supported_swing_modes: ["OFF", VERTICAL]
supported_presets: []
```

Defaults leave out the [optional controls](#optional-controls) below. Mode subsets must
include `"OFF"`; swing and preset lists may be empty. These are restrictions,
not automatic detection or support for new protocol variants. Disabled controls
are rejected even when invoked directly through an automation.
Named hardware faults remain unexposed until
their bit meanings and model applicability are verified.

## Optional controls

These are off unless you configure them. For one AC, start from
[single-ac-basic.yaml](examples/single-ac-basic.yaml) (controls only) or
[single-ac-advanced.yaml](examples/single-ac-advanced.yaml) (controls, sensors and
diagnostics) and remove what you do not need.

```yaml
climate:
  - platform: hisense_ac
    supported_modes: ["OFF", AUTO, COOL, HEAT, DRY, FAN_ONLY]
    supported_fan_modes: [AUTO, QUIET, LOW, MED_LOW, MEDIUM, MED_HIGH, HIGH]
    supported_presets: [NONE, ECO, BOOST, SLEEP, QUIET]
    preset_feedback: true
    restore_last_settings: true
    beep:
      name: "Beep"
```

The command and status codes come from other AEH-W4G2 projects; see
[optional control codes](../protocol.md#optional-control-codes). Other models may
not support them.

### Auto mode

Add `AUTO` to `supported_modes`. The AC does not report whether Auto is heating or
cooling, so the climate action is derived from the indoor pipe temperature while
the compressor runs.

### Five fan speeds

Add `MED_LOW` and/or `MED_HIGH` to `supported_fan_modes`; they appear as `Med-Low`
and `Med-High`. Either one switches **all** fan commands to the five-speed codes.
Without them, the existing three-speed packets are sent unchanged.

### Presets with feedback

`preset_feedback: true` reads Eco, Boost, Quiet and Sleep from the status report,
so presets set on the remote are shown and commands are confirmed. If the AC does
not report a preset, the request ends with a warning after three status reports.
`SLEEP` and `QUIET` require this option. A sleep profile chosen on the remote is
shown as Sleep and kept.

### Restoring the last settings

`restore_last_settings: true` sends the last running temperature and fan speed when
the AC is turned on in Heat, Cool or Auto, unless the same call sets them. With
`preset_feedback`, it also does so when Boost ends. The values are kept in flash and
survive a restart. Missing feedback for a restored value does not fail the request.

### Beep switch

Adds a switch that controls whether commands ask the AC to beep. It starts on and
remembers its state. Dry adjustment commands are not affected.

### RS485 direction pin

For adapters with DE and RE pins, join both and set the pin on the **UART**. The
ESP32 UART hardware then switches the direction:

```yaml
uart:
  id: ac_uart
  tx_pin: GPIO17
  rx_pin: GPIO16
  baud_rate: 9600
  flow_control_pin: GPIO5
```

## Example ESP32 Setup

```yaml
# Basic ESP32 setup
esp32:
  board: esp32dev
  framework:
    type: arduino

# UART Configuration
uart:
  id: uart_bus
  tx_pin: GPIO17
  rx_pin: GPIO16
  baud_rate: 9600
  data_bits: 8
  parity: NONE
  stop_bits: 1
```

## Debug Logging

Enable detailed logging by adding to your configuration:

```yaml
logger:
  level: DEBUG
  baud_rate: 0
```

At DEBUG, `hisense_ac` logs incoming climate requests before validation, accepted
operation IDs with normalized controls, and operation results such as `CONFIRMED`
or `EXPIRED`. Incoming mode/fan/swing/preset numbers are ESPHome enum values;
`-1` means absent, and `target_present` distinguishes an omitted target.
An accepted request is queued, not yet confirmed by the AC.

Operation traces use internal protocol codes and a hexadecimal `fields` mask:
`01` mode, `02` target temperature, `04` fan, `08` swing, `10` preset,
`20` display, `80` Dry adjustment (`40` is an internal power-prerequisite flag). Operation traces
print only controls selected by the mask; an omitted mode is not an Off command.
For example, a temperature-only request logs
`fields=0x02 target=26.00C protocol=C`, without unrelated mode/fan values.
Targets are Celsius even when `protocol=F`; they are normalized to whole device
degrees. Mode codes are 0 fan, 1 heat, 2 cool, 3 dry, 4 off; fan codes are
0 auto, 2 quiet, 10 low, 14 medium, 18 high. Swing codes are 0 off, 1 horizontal,
2 vertical, 3 both; preset codes are 0 none, 1 boost, 2 eco, 3 sleep, 4 quiet.
With the optional controls, mode 5 is auto and fan codes 12 and 16 are the
medium-low and medium-high speeds.
Operation 0 identifies an unassociated poll failure, not a user request.

Raw fan status `1` is also recognized as Auto for reporting and confirmation;
the internal request code remains `0` and transmitted commands are unchanged.
HA still exposes Auto, Low, Medium, High and Quiet, not all five physical speeds.
On the captured five-speed unit, speeds 1/2 display as Low, speeds 3/4 as
Medium, and speed 5 as High. HA commands still request speeds 1/3/5 for
Low/Medium/High. The grouping is display-only: speed 2 does not confirm a
Low command, and speed 4 does not confirm a Medium command. These recognized
intermediate speeds no longer cause unsupported-field warnings. Quiet is
unchanged and was not verified in that capture. See
[fan decoding and confirmation](../protocol.md#fan-status-and-auto-confirmation).

The separate `hisense_ac.protocol` DEBUG tag dumps complete transmitted packets
(`TX wire`, including byte stuffing) and checksum-valid received frames
(`RX decoded`, with stuffing removed), **before** status classification.
This includes frames subsequently logged as unsupported. RX metadata includes
the raw class byte at decoded offset 13, or `n/a` if that position is not payload.
Malformed/incomplete frames are not dumped; existing parser warnings still apply.

Packet dumps use up to 32 bytes per line to avoid logger truncation. Each line
includes total byte count and a zero-based offset; join consecutive chunks for
the same packet. The `AC=` instance identifier distinguishes components during
one boot, and standard ESPHome log timestamps establish the action timeline.
TX traces record bytes handed to the UART, not proof of receipt or execution.

To retain request/result traces but silence packet dumps:

```yaml
logger:
  level: DEBUG
  baud_rate: 0
  logs:
    hisense_ac.protocol: INFO
```

Set that tag to `DEBUG` for a capture, or omit the override. No `uart.debug` or
additional UART reader/writer is needed or supported. Disable packet dumps after
capturing: repeated confirmation polls can generate substantial output.
For protocol investigations, record the physical-remote setting and action
timestamp alongside full logs so changes can be correlated with complete frames.
Tracing does not add support for new controls, response classes, or fan codes.

## Optional Dry adjustment

For units that use a signed adjustment instead of an absolute temperature in
Dry mode, add `dry_offset` under the climate entry:

```yaml
climate:
  - platform: hisense_ac
    name: "Air Conditioner"
    uart_id: uart_bus
    temperature_unit: CELSIUS
    dry_offset:
      name: "Dry adjustment"
```

This creates a separate number entity with a fixed range of **-7 to +7**, step
**1**, and **no temperature unit or device class**. Zero is neutral (`--` on
the tested remote). The adjustment is not an absolute setpoint. Cross-model
support is not assumed; enable it only for a unit with this Dry behavior.
Currently it requires `temperature_unit: CELSIUS` and DRY in `supported_modes`.
Omitting `dry_offset` preserves the existing climate behavior.

The number always reports device feedback, including remote changes, even when
the climate uses `optimistic: true`. It is unknown before valid Dry feedback,
outside active Dry mode, on stale/lost communication, or for an unrecognized
offset encoding. It has no boot-time restore or automatic write. A failed
operation does not publish the requested value; a component warning reports
the failure. Ordinary number metadata and presentation options such as
`mode: BOX` are supported, but range/step, temperature units/classes, restore
and optimism cannot be overridden.

Changing the number queues a direct offset-only write; no intermediate neutral
command is needed. A fresh active-Dry status is required before sending. Mode
or offset changes between the baseline and transmission cancel that command.
Consecutive unsent adjustment requests coalesce to the latest value; in-flight
commands are never rewritten or blindly retried. Confirmation requires
class-`0x66` Dry status with the requested offset. An already matching value
needs no write. Class-`0x65` replies remain ignored.

With this option configured, ordinary target-temperature requests in Dry are
rejected, including combined calls that enter Dry with an absolute target.
The climate target is unknown while in Dry rather than displaying a stale
or derived absolute target (which can exceed normal setpoint limits). Room
temperature and action remain reported. Other modes retain ordinary temperature
control, including a combined request to leave Dry for Cool/Heat and set a target.
The component does not automatically enter Dry when the number is changed.

Remove the temporary `experimental_dry_offset` flag, template selector and test
buttons when migrating from the hardware experiment. Replace them with the
single `dry_offset` entry above. The old flag and test methods are not supported.
