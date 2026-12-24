# Regression tests

Install `requirements-dev.txt` into a virtual environment. The firmware fixtures
are credential-free, use the local component, and require no Wi-Fi.
Never substitute personal configurations or run `upload`/`run` for these tests.

CI runs regression tests and all firmware configurations against both the
ESPHome version pinned in `requirements-dev.txt` (2026.8.2) and the latest stable
release. To reproduce the latest lane locally, install the requirements and then
run `python -m pip install --upgrade esphome` in the same virtual environment.
Each CI job prints the resolved ESPHome version.
Code-generation assertions accept both legacy entity registration/range setters
and newer static entity configuration/flash-backed ranges, checking the same metadata and bounds.
The same workflow runs every Monday at 06:00 UTC on the default branch to catch
upstream compatibility breaks, and can be started manually from the Actions tab.
The schedule takes effect once the workflow is merged into the default branch.

| Configuration | Coverage |
| --- | --- |
| `minimal.yaml` | ESP32 Arduino, Celsius, device-reported defaults |
| `full.yaml` | ESP32 Arduino, Fahrenheit, optimism, all sensors/diagnostics |
| `idf.yaml` | Full configuration on ESP-IDF without Arduino |
| `two_instances.yaml` | Independent UARTs/components with both unit settings |
| `dry_offset.yaml` | Opt-in -7..7 device-reported Dry adjustment number |

```powershell
.venv\Scripts\python.exe -m pip install -r requirements-dev.txt
.venv\Scripts\python.exe -m pytest tests -q
.venv\Scripts\cmake.exe -S tests -B .build\native -DPython3_EXECUTABLE="$PWD\.venv\Scripts\python.exe"
.venv\Scripts\cmake.exe --build .build\native
.venv\Scripts\ctest.exe --test-dir .build\native --output-on-failure
.venv\Scripts\python.exe -m esphome compile tests\minimal.yaml
.venv\Scripts\python.exe -m esphome compile tests\full.yaml
.venv\Scripts\python.exe -m esphome compile tests\idf.yaml
.venv\Scripts\python.exe -m esphome compile tests\two_instances.yaml
.venv\Scripts\python.exe -m esphome compile tests\dry_offset.yaml
```

Select an installed native compiler using CMake's standard generator/toolchain
options. The firmware compile is a separate gate: Python code-generation tests
are not a firmware build.

On the development Windows machine, `.\tests\native-windows.ps1` configures the
installed standalone MSVC 19.12 Scope SDK and runs all native tests. Override
`-Sdk` for another installation of that SDK. It disables executable manifests
because this standalone SDK lacks `mt.exe`; this affects host tests only.

`fixtures/commands.json` is an independent snapshot of every `commands.cpp` array
before refactoring. Do not regenerate it from modified production code. Native
tests link remaining production arrays and the replacement temperature encoder,
comparing every byte (including the 51-byte 16 C command). Native parser tests
compile production `protocol.cpp` with signed and unsigned plain `char`.
Integration tests compile actual `hisense_ac.cpp` and `transport.cpp` with small
ESPHome UART, clock and entity stubs. They exercise the complete component
control/loop/publication path, not a second implementation of that behavior.

Coverage includes every capture fragmentation/truncation position, concatenated
packets, header overlap, noise, payload/checksum stuffing, high-bit data, checksum
and footer errors, accepted lengths from 9–150 decoded bytes and rejection of
larger declared lengths through 264, inconsistent declared lengths, full capacity
with stuffing, timeout boundaries and clock rollover, interleaved
instances, explicit signed decoding, all mode/swing/display masks, and 100,000
deterministic noise bytes. These replace the foundation commit's known-bug
characterization tests. Supported 82- and 150-byte captures are tested at every wire
fragmentation boundary, individually and concatenated. Synthetic nonzero final
payload bytes at lengths 82 and 150 must participate in the checksum;
checksums calculated using the original off-by-one boundary are rejected.
The issue #6 capture is a negative regression: it must not publish status or
advance an operation, and the parser must recover for subsequent supported data.

Transport/component coverage includes queue acceptance and exhaustion, safe
coalescing, response timing, prerequisite failures, all 16 swing transitions,
rapid reversals, physical-remote changes, missing/stale responses, independent
instances, clock rollover, optimistic generations/expiry, Celsius/Fahrenheit
quantization and remembered setpoints. Diagnostics are exercised through the
actual component; unknown startup readings remain unpublished. Python tests
validate metadata defaults/overrides, capability restrictions, unsafe UART
configurations, visual limits, and documentation examples with dummy secrets.
Diagnostic trace tests reconstruct complete TX wire and RX decoded packets from
bounded log chunks, including stuffing, unsupported classes, short frames and
the maximum supported frame length. They verify that rejected frames do not
publish status and that request normalization, confirmation and expiry appear
in DEBUG traces without changing command bytes or state behavior. Operation
traces omit absent controls while retaining explicitly requested zero/off
values, including combined calls and display requests.
Dry number tests verify exact command bytes and checksums for all 15 offsets,
default-disabled/invalid-call rejection, fresh Dry-mode prerequisites,
readback-only confirmation, class-0x65 rejection, unknown startup/non-Dry/stale
states, remote feedback, no optimistic number state, signed confirmation,
all 225 baseline/desired combinations, direct nonzero transitions, queue
coalescing, instance isolation and no setter retries after timeout/expiry.
Absolute-temperature gating is checked at both climate acceptance and fresh
transport status, without changing behavior for configurations without the number.
Synthetic cases are not hardware validation.

Swing regressions cover all 16 Off/Vertical/Horizontal/Both transitions using
explicit value/update bits, not a simulated toggle. All four per-axis packets
are checked against independent historical goldens (including the formerly
unused `vert_dir`/`hor_dir` OFF variants), wire length, checksum and unchanged
auxiliary fields. Tests cover no-op requests, axis order, per-step polling,
queued reversals, remote changes, timeout/mismatched-readback failures without
later-axis writes or retries, and packet lifetime across combined requests and
instances. Component tests repeat the matrix in optimistic and device-reported
modes, checking ESPHome enum mapping and rejection of class-`65` confirmation.

GCC/Clang hosts can configure with `-DENABLE_SANITIZERS=ON` to run AddressSanitizer
and UndefinedBehaviorSanitizer; CI uses this configuration. The installed MSVC
19.12 host toolchain does not support these sanitizers, so local Windows tests
run without them. See the [protocol reference](../doc/protocol.md).

Fan regressions preserve every historical mapping, recognize raw status `1` as
Auto without changing command bytes, and reject other aliases in confirmation.
They cover already-Auto requests without redundant setters, Low-to-Auto
confirmation through an explicit status poll, ignored class-`65` replies,
optimistic/reported presentation, and expiry-free completion. Temperature-memory
tests cover unknown fan/room readings and invalid mode/target retention.
Five-speed presentation groups speeds 1/2 as Low and 3/4 as Medium without
warnings. Integration tests verify that requesting Low/Medium from speed 2/4
still sends the unchanged speed-1/3 command and waits for exact feedback,
in both optimistic and device-reported modes. Other unknown codes remain unknown.
`fixtures/fan_auto_status_82.hex` is a packet-only maintainer capture dated
2026-09-23 at 14:27:38.396 (82 bytes, checksum `0706`), not synthetic data.
It reports Auto before and after the HA Auto command; the Low-to-Auto transition
in tests is synthetic. The model/module and deployed component revision were
not supplied with that capture. The documented fan mapping is scoped to
Tornado TOP-INV-120A (WIFI) with AEH-W4F1. A separate remote sweep through
Auto, 5, 4, 3, 2, 1, Auto produced 20 complete status frames and 20 queries
with valid lengths/checksums. Auto appeared at 14:19:07.312 and 14:20:22.315.
The HA capture's Auto request at 14:27:37.080 expired at 14:27:47.100 because
the old transport compared raw feedback `1` with internal Auto `0`.
See [fan decoding and confirmation](../doc/protocol.md#fan-status-and-auto-confirmation).

Generated response examples are **synthetic**, not hardware captures.
`fixtures/status_82.hex` is the single sanitized RX frame at `08:57:01.087` in
[this public log](https://github.com/fabiogermann/esphome_hisence_ac/blob/446f25e3f8d9c47cb299414d42b8b31ccd3d01ba/output.txt).
Only frame bytes are retained. The source project targets AEH-W4A1/W4B1, but the
specific indoor unit/module producing this log is not identified: this is
upstream-reported hardware traffic, not validation on our hardware. Independently
checked facts: 82 decoded bytes, length byte `0x49`, response header `01 40`,
class byte 13 `0x66`, and additive checksum `0x04c3`.

Additional packet-only public fixtures (retrieved 2026-09-18 through read-only
`gh api repos/akrabi/hisense_ac_esphome/issues/{number}`):

| Fixture | Source location | Wire / decoded bytes | Checksum |
| --- | --- | --- | --- |
| `fixtures/issue_1_status_82_escaped.hex` | [Issue #1 body](https://github.com/akrabi/hisense_ac_esphome/issues/1), first RX at `19:31:05` | 83 / 82 | `049B` |
| `fixtures/issue_6_status_160.hex` | [Issue #6 body](https://github.com/akrabi/hisense_ac_esphome/issues/6), first two consecutive RX fragments at `18:28:36` | 160 / 160 | `09BA` |

Issue #1 reports a Hisense mini apple pie unit with AEH-W4E1; issue #6 reports
an ADT-09UX4RBL8 ducted unit without identifying its original Wi-Fi module.
These are reporter-provided identifiers, not independently verified hardware.
Issue metadata `updated_at` at retrieval: #1 `2025-05-30T20:31:41Z`, #6
`2025-09-04T13:52:04Z`. Only hexadecimal packet bytes are stored, not complete
logs, configurations, personal identifiers or attachments.

The two captures have identical 16-byte header layouts except the declared
length. Explicit integrity tests independently verify length, stuffing and
`sum(decoded[2:-4])`; native tests exercise the actual production parser and
82-byte decoder. The 160-byte capture's field meanings are unverified, so it is
rejected by the component despite its valid checksum. Retaining it as a test
fixture does not enable that model or establish meanings for the extended tail.

Other frame classes, status variants, unused wire flags, and acknowledgment
correlation require separate evidence. The stubs do not emulate the physical
UART driver or Home Assistant. Firmware compilation verifies the actual ESPHome
API surface; it is not a hardware test or a measured callback-latency guarantee.

## 150-byte status captures

The following packet-only **decoded** frames were retrieved on 2026-10-09.
Neither contains interior `F4` bytes, so their wire and decoded lengths are both
150. Each has declared length `8D`, class/subtype `66/00`, checksum at 146-147
and footer at 148-149.

| Fixture | Source | Checksum |
| --- | --- | --- |
| `fixtures/issue_16_status_150.hex` | [Issue #16 body](https://github.com/akrabi/hisense_ac_esphome/issues/16), all five chunks starting at `19:52:16.770` | `06BB` |
| `fixtures/upstream_pr_3_status_150.hex` | [Druidblack/AC-Hisense#3 body](https://github.com/Druidblack/AC-Hisense/pull/3), idle reference frame | `0768` |

The upstream fixture expands the source's `00 × 64` notation to exactly 64 zero
bytes. Issue #16 does not identify its unit/module; the upstream reporter names
an AEH-W4G1 setup. These are separate sources, not proof of matching hardware.
The issue capture reproduces Low fan, active Dry, room 23 and compressor fields
43/40/41. Python checks independently assert lengths, checksums and selected raw
fields, including the matching candidate power fields; no electrical sensor
semantics are enabled by those assertions.

Native tests cover every split/truncation position, mixed 82/150 streams,
interleaved instances, extended-payload/checksum stuffing, full-tail corruption
and recovery. Both layouts reject all nonzero status subtypes. Signed/unsigned
decoding and all mode/swing/display masks run against both lengths. Component
tests replay the issue capture with paced bytes, verify publication and health,
and exercise a **synthetic** fan baseline/control/confirmation sequence in both
optimistic and device-reported modes. Control replies, capability-like replies,
corruption and the 160-byte fixture cannot advance confirmation or publish
status. Tests check status age, exact poll-deadline boundaries, log reconstruction
and switching back to the 82-byte layout. These tests do not establish hardware
control compatibility; identified on-device acceptance is still required.

## Dry adjustment captures

Dry readback fixtures are packet-only **decoded** frames from maintainer
attachments on 2026-09-23 (unit model unspecified, ESPHome 2026.8.2). They are
not public issue attachments. Tests reapply wire stuffing before feeding the
component; `dry_minus_1.hex` contains a payload `F4` byte.

| Fixture | Source attachment | RX timestamp | Offset | Raw target | Checksum |
| --- | --- | --- | --- | --- | --- |
| `dry_minus_1.hex` | `pasted-text-a4da7110-4a78-44e0-a7f9-80ff45f15360.txt` | 11:41:27.792 | -1 | 28 | `0703` |
| `dry_minus_4.hex` | `pasted-text-b51e80ea-4dff-4e81-b845-afa063d7f439.txt` | 12:18:42.687 | -4 | 23 | `0776` |
| `dry_plus_7.hex` | `pasted-text-25ba35ea-f510-4638-a5e4-94d8b773acc6.txt` | 12:15:01.175 | +7 | 34 | `06E9` |

## Control-response captures

The following packet-only fixtures come from the maintainer's instrumented
2026-09-22 captures, on a unit with unspecified model/module. Firmware reported
ESPHome 2026.8.2 (compiled September 22 at 11:34:37); the log-viewer CLI reported
2026.9.0. These are complete **decoded RX bytes**, reconstructed from the
component's bounded `RX decoded` chunks, not arbitrary UART log fragments.
There are no interior `F4` bytes in these four packets, so wire bytes are
identical. Original private logs and network identifiers are not included.

Across the four original instrumented captures, all 100 complete TX/RX packets
passed envelope, decoded-length and checksum checks: five control transmissions
and five `65` replies, plus 45 polls and 45 `66` replies. All RX frames were
82 decoded bytes. Three control/poll pairs differed only at class offset 13
and checksum offset 79; the power-on pair also differed at fan offset 16.
The Cool-target pair differed only at offsets 13 and 45, with an unchanged
checksum because the changes cancel.

| Fixture | Capture / first chunk timestamp | Class | Checksum |
| --- | --- | --- | --- |
| `cool_control_65.hex` | `cooling-26-27.txt`, `12:08:37.055` | `65` | `0653` |
| `cool_poll_66.hex` | `cooling-26-27.txt`, `12:08:37.581` | `66` | `0653` |
| `dry_control_65.hex` | `dry-change_temp_through_ha.txt`, `12:10:52.037` | `65` | `05A5` |
| `dry_poll_66.hex` | `dry-change_temp_through_ha.txt`, `12:10:52.578` | `66` | `05A6` |

The Cool pair followed a target-27 request; the Dry pair followed a target-26
request but still reports target 27 and neutral adjustment. Python integrity
tests independently assert headers, length, checksums and exact pairwise
differences. Native tests replay every fragmentation boundary with signed and
unsigned `char`: the parser accepts both classes, but only `66` decodes status.
Component diagnostic tests use these replies with synthetic baselines/timing to
check that `65` cannot satisfy baseline polling, publish climate/sensor values,
refresh status age/health, or confirm a command even when its target matches.
Cool confirms only on the matching poll; Dry expires after unchanged polls,
without resending the setter. Unknown classes/lengths and bad checksums retain
their separate diagnostics. See
[control-response handling](../doc/protocol.md#control-responses-class-0x65)
and the [pinned external reference](../doc/protocol.md#references).

The on-device check on 2026-09-23 exercised Cool target 25 -> 24 -> 25 C.
Each request sent one setter and logged the new `65` diagnostic before
confirmation on a matching `66` poll (operations 2 and 3 at 15:24:43.689 and
15:25:09.832). Complete packets passed framing/checksum checks with no timeout
or expiry messages. The separate `fan=1` warnings were still present in that
firmware; this check predates integration of the fan-status fix.

## Hardware acceptance (manual, not run by these tests)

Record the ESPHome version, AC model/module and firmware revision. Confirm normal
mode, setpoint, fan, swing and display controls; verify both device-reported and
optimistic presentation, changes made by the physical remote, rapid requests,
and AC disconnect/reconnect without replaying expired controls. Check UART-write
latency warnings and Home Assistant responsiveness during bursts and silence.
Capture packet-only evidence before adding model-specific fields or fault bits.
Do not mark an untested model supported solely because its packet parses.
For explicit swing, physically verify vertical ON -> OFF, horizontal ON -> OFF
if supported, and transitions to/from Both. Record both louver movement and
class-`66` readback; the 2026-09-25 capture establishes the old OFF defect, not
hardware acceptance of the replacement encoding.
