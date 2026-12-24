# RPCS3 pad handlers - behaviour notes (facts only, no code copied)

Source: github.com/rpcs3/rpcs3 master, commit 47599599a4cea37f350eb0936d7c5e4de6f7bf57 (2026-11-08, "atomic: Treat EPERM from the futex_waitv probe as unsupported"). RPCS3 is GPL-2.0; this document records protocols/behaviour only.

Files read (all https://raw.githubusercontent.com/rpcs3/rpcs3/master/ + path):
- rpcs3/Input/hid_pad_handler.cpp, hid_pad_handler.h, hid_instance.cpp
- rpcs3/Input/ds4_pad_handler.cpp / .h
- rpcs3/Input/dualsense_pad_handler.cpp / .h
- rpcs3/Input/ds3_pad_handler.cpp / .h
- rpcs3/Input/xinput_pad_handler.cpp / .h
- rpcs3/Input/mm_joystick_handler.cpp / .h
- rpcs3/Input/sdl_pad_handler.cpp / .h
- rpcs3/Input/keyboard_pad_handler.cpp / .h
- rpcs3/Emu/Io/PadHandler.h
- commit lookup: https://api.github.com/repos/rpcs3/rpcs3/commits/master
- NOT readable: wiki.rpcs3.net and rpcs3.net/quickstart returned HTTP 403. Wiki facts in section 4/10 come from a web search summary only (UNVERIFIED in detail).
- NOT read: skateboard_pad_handler (out of scope here), crc table / CRCPP source, buttons names in cfg GUI.

NOTE on method: WebFetch summarises via a small model, so numeric offsets below that I derived from struct field order are marked "derived". Struct field order/sizes were reported from the headers; byte offsets were computed by me. Anything marked UNVERIFIED was not visible in the fetched text.

Common base defaults (PadHandler.h): MAX_GAMEPADS = 7, thumb_max = 255, trigger_min = 0, trigger_max = 255 (each handler overrides), button_press_threshold = 50, touch_threshold = 229 (255*0.9), min_output_interval = 300 ms (output report re-sent at least this often even if unchanged). m_trigger_threshold/m_thumb_threshold are set per handler to max/2. Comment: default anti-deadzone based on "DS3's deadzone, ~13%".

---------------------------------------------------------------------

## 1. HID common (hid_pad_handler)

- Library: hidapi (RPCS3 bundles it; version not visible in these files - UNVERIFIED). hid_instance::initialize() calls hid_init() once; on failure logs fatal. On macOS only, hid_darwin_set_open_exclusive(0) (non-exclusive). No other hidapi flags. hid_exit() in destructor.
- Enumeration: one hid_enumerate(vid, pid) per (vid,pid) pair in the handler's m_ids list. No usage-page / usage filter. Entries with empty path skipped. Only Windows special case: PS Move filters to "&Col01#" paths (not relevant to DS3/4/5).
- Opening: hid_open_path(path) (on Apple via main-thread call), then check_add_device() per handler. Opening stops when no free virtual slot remains.
- Naming/numbering: slot names are m_name_string + number, number 1..MAX_GAMEPADS(7): "DS3 Pad #1", "DS4 Pad #1", "DualSense Pad #1" (DS4/DS3 strings confirmed for DS3 ("DS3 Pad #"); DS4/DualSense prefix strings are by the same pattern - exact string UNVERIFIED). Controllers keep their `config` object across reconnects; new device goes into first free slot.
- Hot-plug/reconnect: a background named_thread "<name> Enumerator" runs enumerate_devices() every 2 s, only while pads are enabled and the emulator is running. update_devices() (called from process()) diffs the path set; vanished paths are closed and replaced with a fresh Device keeping config; new paths are opened. Also update_connection() retries hid_open on a read error.
- Read mode: hid_set_nonblocking(dev, 1) after opening (DS3, DS4, DualSense). A hid_read returning 0 = "no new data", -1 = read error (marks disconnected). Reads are done in process() on the pad thread, not a per-device thread.
- Locks: global g_hid_mutex serialises hid_enumerate/open/close; m_enumeration_mutex guards shared enumeration data.
- Windows: HidDevice also has a bt_device handle but only the PS Move handler uses it.
- Shared calibration struct CalibData {s16 bias; s32 sens_numer; s32 sens_denom}; CalibIndex = gyro PITCH, YAW, ROLL then accel X, Y, Z (6 entries). apply_calibration(raw, calib): biased = raw - bias; result = biased * sens_numer / sens_denom (done with quotient/remainder to avoid overflow), clamped to s16.
- Battery colour (battery-indicator LED): 12-entry colour table indexed by battery level (out of range -> index 0), red and green scaled by brightness/100, packed as (R<<8)|G; blue unused (0). Table contents not visible - UNVERIFIED.
- Generic input rules: sticks converted as centre 127.5, each half-axis = clamp(|v-127.5|*2, 0..255); Y axis inverted (raw up = low value gives positive Y).

---------------------------------------------------------------------

## 2. DualShock 4

### IDs
| Name | VID | PID |
|---|---|---|
| Sony DS4 v1 (CUH-ZCT1x) | 054C | 05C4 |
| Sony DS4 v2 (CUH-ZCT2x) | 054C | 09CC |
| Sony wireless USB dongle | 054C | 0BA0 |
| ZEROPLUS (3rd party) | 0C12 | 0E20 |

### USB vs BT
bt_controller = (hid_device_info.bus_type == HID_API_BUS_BLUETOOTH) at open time. Everything else (USB, dongle) is treated as USB-style reports.

### Enabling BT full reports
Over Bluetooth, a fresh DS4 sends a short report id 0x01. When get_data receives a BT-bus report with id 0x01, the handler issues hid_get_feature_report with id 0x02 (the USB calibration report). That request makes the pad switch to full 0x11 reports (78 bytes). It then returns "no new data" for that packet.

### Input reports (hid_read size: USB 64, BT 78; sizes must match exactly or packet ignored)
Offsets are in the buffer returned by hapi (byte 0 = report id).

USB, id 0x01 (derived from struct order: id, then 32-byte common block):
| Offset | Field |
|---|---|
| 0 | report id 0x01 |
| 1,2,3,4 | LX, LY, RX, RY (u8, 128 centre, Y 0=up) |
| 5 | buttons[0]: low nibble hat, high nibble face buttons |
| 6 | buttons[1] |
| 7 | buttons[2] |
| 8 | L2 analog (z) |
| 9 | R2 analog (rz) |
| 10-11 | sensor timestamp (u16 LE) |
| 12 | sensor temperature |
| 13-18 | gyro x,y,z (s16 LE) |
| 19-24 | accel x,y,z (s16 LE) |
| 25-29 | reserved |
| 30 | status[0]: battery/cable |
| 31 | status[1]: bit 0x04 set = NOT connected (dongle only; connected = !(buf[31] & 0x04)) |
| 32 | reserved |
| 33 | number of touch reports |
| 34.. | 3 touch reports (9 bytes each: timestamp, 2x 4-byte points) |

BT, id 0x11: id at 0, 2 reserved bytes, so the common block starts at 3 (all offsets above +2: LX=3, LY=4, RX=5, RY=6, buttons 7,8,9, L2=10, R2=11, gyro 15-20, accel 21-26, status[0]=32, touch count 35, up to 4 touch reports), last 4 bytes (74-77) CRC32. Report size 78.

Hat (buttons[0] & 0x0F): 0=N(up), 1=NE, 2=E, 3=SE, 4=S, 5=SW, 6=W, 7=NW, 8=released; other values -> all off + warning.
buttons[0] high nibble: Square 0x10, Cross 0x20, Circle 0x40, Triangle 0x80.
buttons[1]: L1 0x01, R1 0x02, (L2 digital 0x04 and R2 digital 0x08 ignored - analog used), Share 0x10, Options 0x20, L3 0x40, R3 0x80.
buttons[2]: PS 0x01, Touchpad click 0x02 (upper 6 bits = frame counter, ignored).
L2 = byte z (0-255), R2 = rz (0-255).
Sticks: LX neg = clamp((127.5 - x)*2), pos = clamp((x-127.5)*2); Y: neg = clamp((y-127.5)*2), pos = clamp((127.5-y)*2) (inverted).

BT CRC check: CRC32 over bytes [0, 74) seeded as if a header byte 0xA1 had been processed first; compared with the u32 at 74 (stored little-endian - UNVERIFIED but standard). Mismatch -> packet dropped with a warning. CRC variant is the standard zlib CRC-32 as used in Linux hid-sony (UNVERIFIED: crcTable not read).

Battery/cable: status byte: cable_state = (status>>4)&1; battery_level = status & 0x0F (0-9 on battery, 0-10 plugged, 11 = charge complete); percent = min(level*10, 100).

Touchpad: pad 1920x942; two points per report; inactive flag 0x80 in contact byte; x = (x_hi<<8)|x_lo (12-bit), y = (y_hi<<4)|y_lo; scaled to 0-255, then exposed as "Touch Left/Right/Up/Down" half-axes from centre like a stick; last active point wins.

Motion: 16 bit gyro/accel; DS4_ACC_RES_PER_G = 8192, DS4_GYRO_RES_PER_DEG_S = 86. Mapped to PS3 sensor 0-1023: accel = -raw/8192*MOTION_ONE_G + 512 (clamped), gyro yaw (gyro Y) = -deg/s*(123/90)+512.

### Calibration feature report
- USB: feature report id 0x02, 37 bytes, no CRC. BT: feature report id 0x05, 41 bytes, CRC32 seeded with 0xA3 header over first 37 bytes, compared with u32 at last 4 bytes; up to 3 tries.
- All values s16 LE at these buffer offsets: gyro bias pitch@1, yaw@3, roll@5. Gyro plus/minus: two layouts, selected by "s16@9 < 0 && s16@7 > 0": layout A (OEM wired): pitch+@7, pitch-@9, yaw+@11, yaw-@13, roll+@15, roll-@17. Layout B (BT/some 3rd-party): pitch+@7, yaw+@9, roll+@11, pitch-@13, yaw-@15, roll-@17. Gyro speed scale = s16@19 + s16@21. Accel: X+@23, X-@25, Y+@27, Y-@29, Z+@31, Z-@33.
- Gyro per axis: bias = value from @1/3/5; sens_numer = speedScale * 86; sens_denom = plus - minus.
- Accel per axis: range = plus - minus; bias = plus - range/2; sens_numer = 2*8192; sens_denom = range. If range == 0 -> bias 0, numer 4*8192, denom 32767.
- Applied in get_data to each raw s16 gyro/accel value via apply_calibration, written back in place.
- Firmware info: feature report 0xA3, 49 bytes; hw_version u32 @35, fw_version u32 @41 (informational).

### Output reports
Rumble + lightbar common block (10 bytes): valid_flag0, valid_flag1, reserved, motor_right (small/high-freq), motor_left (large/low-freq), lightbar R, G, B, blink_on, blink_off.
RPCS3 sets valid_flag0 = 0x07 (rumble | lightbar | flash enable) and leaves valid_flag1 = 0, audio_control = 0.
- USB (id 0x05, 32 bytes, hid_write of whole struct): [0]=0x05, [1]=valid0 (0x07), [2]=valid1 (0), [3]=reserved, [4]=right/small motor, [5]=left/large motor, [6..8]=R,G,B, [9]=flash on, [10]=flash off, rest 0.
- BT (id 0x11, 78 bytes): [0]=0x11, [1]=hw_control 0xC4, [2]=audio_control 0, then the common block at [3..12] (valid0 @3, valid1 @4, reserved @5, right @6, left @7, RGB @8-10, flash on @11, off @12), rest zero, CRC32 at [74..77]. CRC seeded with header byte 0xA2, over bytes [0,74), stored in the last 4 bytes (little-endian, standard).
- Flash: values 0-255 (255 ~ 2 s); both 0 = no blink.
- Output is sent when new_output_data is set or min_output_interval (300 ms) elapsed.

### Battery-LED logic
- led_low_battery_blink (default true): wireless (cable_state==0) and battery_level < 2 -> start flashing with on=100/off=100; stop when that condition ends (both 0).
- led_battery_indicator (default false): recompute colour only when battery_level changes; colour from get_battery_color(level, brightness) (R/G only, B = 0); brightness default 10.
- Default lightbar colour R=0,G=0,B=20.

### Ranges
thumb_max 255, trigger_max 255, thresholds 127; defaults: stick deadzone 40, anti-deadzone 33 (13% of 255), trigger threshold 0.

---------------------------------------------------------------------

## 3. DualSense

### IDs
Sony VID 054C: DualSense PID 0CE6; DualSense Edge PID 0DF2 (feature_set = Edge detected by PID via hid_get_device_info).

### Mode / BT enable
- check_add_device does hid_get_feature_report id 0x09 (pairing info; buffer max(firmware 64, pairing 20)); must return buf[0]==0x09. If result is 21 bytes -> data_mode Enhanced, serial = bytes 1..6 reversed (MAC). Otherwise Simple mode (serial from hid serial string). The source comment states that reading 0x09 over BT is what enables the "enhanced" (0x31) reports. No separate write to enable.
- Per packet in get_data (buffer 128 bytes): report 0x01 with size == 78 (BT struct size) = Bluetooth Simple mode (stripped-down BT report); other 0x01 = USB (64 bytes) Enhanced; report 0x31 = Bluetooth Enhanced (78 bytes). Other ids ignored.
- Also reads feature 0x20 (firmware, 64 bytes, must match exact size) in check_add_device.

### Input report layout (common block; USB offset = block offset + 1, BT 0x31 = block + 2)
| Block off | USB off | BT0x31 off | Field |
|---|---|---|---|
| 0,1,2,3 | 1,2,3,4 | 2,3,4,5 | LX LY RX RY (u8) |
| 4 | 5 | 6 | L2 analog (z) |
| 5 | 6 | 7 | R2 analog (rz) |
| 6 | 7 | 8 | seq number |
| 7 | 8 | 9 | buttons[0]: hat (low nibble) + face (high nibble) |
| 8 | 9 | 10 | buttons[1]: shoulders etc. |
| 9 | 10 | 11 | buttons[2]: PS, touchpad, mic, Edge buttons |
| 10 | 11 | 12 | buttons[3] (unused) |
| 11-14 | 12-15 | 13-16 | reserved |
| 15-20 | 16-21 | 17-22 | gyro x,y,z (s16 LE) |
| 21-26 | 22-27 | 23-28 | accel x,y,z (s16 LE) |
| 27-30 | 28-31 | 29-32 | sensor timestamp u32 |
| 31 | 32 | 33 | reserved |
| 32-39 | 33-40 | 34-41 | 2 touch points (4 bytes each) |
| 52 | 53 | 54 | status (battery) |
Report sizes: USB 64, BT 78 (id, 1 "something" byte, 63-byte common block... then 9 reserved + 4 byte CRC at 74-77).
In Simple BT mode (id 0x01, 78 bytes... compact layout) the same struct is parsed but fields are shifted: L2 comes from buttons[0] byte, R2 from buttons[1], hat/face nibbles from z byte, L1/R1/Share/Options/L3/R3 from rz byte, PS/Touchpad/Mic from seq byte (handler maps these fields; UNVERIFIED against the true Simple report layout).

Hat (low nibble of buttons[0]): 0 up, 1 up-right, 2 right, 3 down-right, 4 down, 5 down-left, 6 left, 7 up-left, 8 none; else cleared + warning.
Face buttons (high nibble of buttons[0]): Square 0x10, Cross 0x20, Circle 0x40, Triangle 0x80 (shown in source as nibble values 1,2,4,8).
buttons[1]: L1 0x01, R1 0x02, L2 digital 0x04 (ignored), R2 digital 0x08 (ignored), Share(Create) 0x10, Options 0x20, L3 0x40, R3 0x80.
buttons[2]: PS 0x01, Touchpad 0x02, Mic 0x04; Edge only (feature_set==Edge): FN L 0x10, FN R 0x20, LB (left paddle) 0x40, RB (right paddle) 0x80.
Triggers 0-255 direct. Sticks same conversion as DS4.
Touchpad 1920x1080; same decode as DS4.
Battery (Enhanced only): status low nibble = level (0-10, step 10%), high nibble = state: 0 discharging (cable 0), 1 charging (cable 1), 2 full (level 10, cable 1), other -> level 0. Percent = min(level*10+5, 100).
Motion: res 8192/G and 86 per deg/s; same mapping as DS4.

### Calibration: feature report 0x05 (41 bytes)
Same offset layout as DS4 BT (s16): gyro bias @1,3,5; gyro plus/minus pitch @7/@9, yaw @11/@13, roll @15/@17 (plus,minus ordered pairs); speed scale @19 + @21; accel X @23/@25, Y @27/@29, Z @31/@33. Formulas identical to DS4. BT: up to 3 tries with CRC32 seed 0xA3 over first 37 bytes vs u32 at end. Wired: single read, check size/id only. Applied to the six IMU s16 values in place before copying report.

### Output reports
Common block (47 bytes) field order: valid_flag_0, valid_flag_1, motor_right (small), motor_left (large), headphone vol, speaker vol, mic vol, audio_enable_bits, mute_button_led, power_save_control, right_trigger_effect[11], left_trigger_effect[11], reserved[6], valid_flag_2, effect_strength(2x4bit), reserved, lightbar_setup, led_brightness, player_leds, lightbar R, G, B.
Block offsets (derived): valid0 0, valid1 1, motor_right 2, motor_left 3, audio 4-7, mute LED 8, power_save 9, R2 effect 10-20, L2 effect 21-31, reserved 32-37, valid2 38, effect strength 39, reserved 40, lightbar_setup 41, led_brightness 42, player_leds 43, R 44, G 45, B 46.
- USB id 0x02, 63 bytes (report size constant 63 incl... "63 (64 with report id)": hid_write uses DUALSENSE_USB_REPORT_SIZE = 63 per source comment; UNVERIFIED whether write length includes the id): [0]=0x02, block at 1..47, 15 reserved bytes.
- BT id 0x31, 78 bytes: [0]=0x31, [1]=seq_tag ((bt_sequence<<4)|0, sequence 0-15 wraps), [2]=tag 0x10, block at 3..49, 24 reserved, CRC32 at 74-77. CRC seed header byte 0xA2, over bytes [0,74), written to last 4 bytes (LE).
Flag values (header): valid_flag_0: COMPATIBLE_VIBRATION 0x01, HAPTICS_SELECT 0x02, SET_LEFT_TRIGGER_MOTOR 0x04, SET_RIGHT_TRIGGER_MOTOR 0x08, SET_AUDIO_VOLUME 0x10, TOGGLE_AUDIO 0x20, SET_MIC_VOLUME 0x40, TOGGLE_MIC 0x80. valid_flag_1: TOGGLE_MIC_BUTTON_LED 0x01, POWER_SAVE_CONTROL_ENABLE 0x02, LIGHTBAR_CONTROL_ENABLE 0x04, RELEASE_LEDS 0x08, PLAYER_INDICATOR_CONTROL_ENABLE 0x10, EFFECT_POWER 0x40. valid_flag_2: SET_PLAYER_LED_BRIGHTNESS 0x01, LIGHTBAR_SETUP_CONTROL_ENABLE 0x02, IMPROVED_RUMBLE_EMULATION 0x04. Lightbar setup: LIGHT_ON 0x01, LIGHT_OFF 0x02. Mic button LED: ON 0x01, PULSE 0x02.
What RPCS3 sends:
- First report after open (init_lightbar): valid_flag_2 = LIGHTBAR_SETUP_CONTROL_ENABLE, lightbar_setup = LIGHT_OFF (no motors).
- release_leds: only valid_flag_1 = RELEASE_LEDS.
- Normal: valid0 = COMPATIBLE_VIBRATION|HAPTICS_SELECT (0x03); valid1 = POWER_SAVE_CONTROL_ENABLE (0x02) | LIGHTBAR_CONTROL_ENABLE (0x04, only when lightbar changed) | PLAYER_INDICATOR_CONTROL_ENABLE (0x10, only when player LEDs changed); valid2 = IMPROVED_RUMBLE_EMULATION (0x04). Rumble: motor_left = large, motor_right = small (0-255). Lightbar RGB from config (0,0,0 when off). No mute LED, no trigger effects, no brightness field set.
- Player LED 5-bit patterns: player 0 = 0b00100, 1 = 0b01010, 2 = 0b10101, 3 = 0b11011, 4 = 0b11111, 5 = 0b10111, 6 = 0b11101; 0 if disabled.
- Low-battery blink: wireless and level <= 1 -> lightbar toggles every 500 ms.
- Destructor zeroes motors and sends one report (LED release commented out).

### Ranges and defaults
thumb_max/trigger_max 255, thresholds 127, stick deadzone 40, anti-deadzone 33, trigger threshold 0, lightbar default (0,0,20), battery-indicator off, brightness 10, low-battery blink on.

---------------------------------------------------------------------

## 4. DualShock 3

- ID: 054C:0268 only. Name "DS3 Pad #n". Capabilities: rumble, motion, deadzones, battery, battery LED, LED, player LED, orientation; no RGB, no pressure-intensity button.
- Driver (from wiki search summary, UNVERIFIED in detail; wiki was HTTP 403): RPCS3 DS3 handler works through HID, so a HID-exposing driver is needed. Recommended: Nefarius DsHidMini (use its SXS mode; "HID mode" variants exist); alternatives: Sony's official Windows DS3 driver (no Bluetooth), or XInput handler + ScpToolkit. Old Zadig/WinUSB/libusb path is from an obsolete 2019 handler (PR #5641) and is no longer how this handler works.
- Windows feature report: in check_add_device the handler calls hid_get_feature_report with report id 0xF2; if that fails or the returned first byte does not match it retries with id 0x00; the id that worked is stored in device->report_id (buffer 0xFF). No 0xF4 / 0x42,0x0C enable sequence is in RPCS3 (the driver does that).
- Reading: Windows = no hid_read; get_data sets buf[0]=report_id and calls hid_get_feature_report on a 64-byte buffer every poll, input struct starts at buf[1] (DS3_HID_OFFSET=1). Other platforms: hid_read, accept only buf[0]==0x01 && buf[1]!=0xFF, offset 0. hid_set_nonblocking(1) on all.
- Input struct (49 bytes) offsets relative to struct start (add 1 on Windows) - derived: 0-1 unknown; 2 buttons[0]; 3 buttons[1]; 4 buttons[2]; 5 unknown; 6 LX; 7 LY; 8 RX; 9 RY; 10-13 unknown; 14-25 pressure bytes (12); 26-29 unknown; 30 battery_status; 31-40 unknown; 41-42 accel X (u16 LE); 43-44 accel Z; 45-46 accel Y; 47-48 gyro (single yaw axis).
  - buttons[0]: Select 0x01, L3 0x02, R3 0x04, Start 0x08, Up 0x10, Right 0x20, Down 0x40, Left 0x80.
  - buttons[1]: L2 0x01, R2 0x02, L1 0x04, R1 0x08, Triangle 0x10, Circle 0x20, Cross 0x40, Square 0x80.
  - buttons[2]: PS 0x01.
  - Pressure bytes [0..11] order: Up, Right, Down, Left, L2, R2, L1, R1, Triangle, Circle, Cross, Square. Non-pressure buttons report 255 when pressed. L2/R2 analog use these bytes.
  - Sticks: u8, centre 127.5, same half-axis x2 clamp; Y inverted.
  - Accel X modified on Windows (Sony driver does the same as PS3); on Linux 512-(u16(x)-512) swap noted.
  - Battery: status 0..5 maps table {0,1,25,50,75,100}; >= 0xEE (0xEE charging, 0xEF full) = 100% with cable_state 1.
- Output struct (Windows: report_id 0x00 then 3 bytes {02,00,00}; other: id 0x01): rumble block 5 bytes {padding 0, small_duration 0xFF, small_on 0/1, large_duration 0xFF, large_force 0-255}; 4 padding bytes; led_enabled bitmask (LED1=0x02, LED2=0x04, LED3=0x08, LED4=0x10); 4 x LED blocks of 5 bytes {duration 0xFF, interval_duration 0xFF (deciseconds), enabled 0x10, portion_off 0x00, portion_on 0xFF}; plus led_5 block. hid_write from &report_id with sizeof struct.
  - LED patterns: battery indicator (if enabled): >=75 -> 0b00011110, >=50 -> 0b00001110, >=25 -> 0b00000110, else 0b00000010. Player LEDs 0-6: 0x02, 0x04, 0x08, 0x10, 0x12, 0x14, 0x18. Else 0.
  - Low-battery blink: LED[3] interval_duration 0x14, on = 0x80, off = 0xFF-on style values.
- Ranges: thumb_max/trigger_max 255 (from base), thresholds 127; defaults stick deadzone 40, anti-deadzone 0, trigger threshold 0. Destructor zeroes motors, sends final report.

---------------------------------------------------------------------

## 5. XInput handler

- DLL probing order: xinput1_3.dll (first, for SCP DS3 support), then xinput1_4.dll, then xinput9_1_0.dll. Loaded dynamically (no import).
- State function: tries ordinal 100 (the undocumented XInputGetStateEx, includes Guide) first, falls back to named XInputGetState. Guide = XINPUT_GAMEPAD bit 0x0400. Also loads XInputSetState, XInputGetBatteryInformation, and SCP extras XInputGetExtended / XInputGetCustomData (optional; SCP pressure buttons, DS3 accel).
- Device names: "XInput Pad #1".. (index-1 must be < XUSER_MAX_COUNT=4).
- button_list (exact): "" (None), "A","B","X","Y","Left","Right","Up","Down","LB","RB","Back","Start","LS","RS","Guide","LT","RT","LT+","LT-","RT+","RT-","LS X-","LS X+","LS Y+","LS Y-","RS X-","RS X+","RS Y+","RS Y-". Enum order: None, A,B,X,Y, Left,Right,Up,Down, LB,RB,LS,RS, Start,Back,Guide, LT,RT, LT_Pos,LT_Neg,RT_Pos,RT_Neg, LSXNeg,LSXPos,LSYNeg,LSYPos, RSXNeg,RSXPos,RSYNeg,RSYPos.
- thumb_max 32767; trigger_min 0, trigger_max 255; thresholds: trigger 127, thumb 16383. Anti-deadzone default 13% of 32767 = 4259. Stick/trigger deadzone defaults use XINPUT_GAMEPAD_*_DEADZONE SDK constants (7849 / 8689 / 30) - UNVERIFIED which.
- Value rules: buttons 255/0; triggers raw 0-255, "LT+/LT-" splits around half (two-directional mode); negative stick axis = abs(value)-1 on Neg key.
- Vibration: motor 0-255 * 257 -> 0-65535; large motor = left, small = right; updates limited to ~20 ms.
- Battery: wired 100%; else empty/low/medium/full -> 0/33/66/100.
- Default map: Cross/Circle/Square/Triangle = A/B/X/Y; dpad = Left/Right/Up/Down; Start=Start; Select=Back; PS=Guide (alt combo Start+Back); L1/R1=LB/RB; L2/R2=LT/RT; L3/R3=LS/RS; sticks LS/RS axes.

---------------------------------------------------------------------

## 6. MMJoystick handler (Windows only)

- API: winmm joyGetNumDevs, joyGetDevCaps, joyGetPosEx (dwSize set, JOY_RETURNALL). Polled also in update_connection.
- Device name: "Joystick #1".. (index+1).
- Buttons: "Button 1" .. "Button 32" (JOY_BUTTON1..32, dwButtons bitmask; 255/0).
- Axes: X, Y always; Z, R, U, V only if JOYCAPS_HASZ/R/U/V. Names "X+","X-","Y+","Y-","Z+","Z-","R+","R-","U+","U-","V+","V-". Scaled via driver min/max (zero deadzone) then split into pos/neg 0-255.
- POV names: "POV Up","POV Right","POV Down","POV Left". Continuous hats (JOYCAPS_POVCTS): angle -> cos/sin * 255; 4-dir hats: pressed when angle within 45 deg of the direction.
- Ranges: thumb_max 255, trigger_min 0, trigger_max 255; thresholds 127. Defaults: anti-deadzone 13%, deadzones 0, trigger threshold 0.
- Default map: left stick X-/Y-/X+/Y+ (left/down/right/up); right stick Z-/R-/Z+/R+; Triangle=Button 1, Circle=Button 2, Cross=Button 3, Square=Button 4; L1=Button 7, L2=Button 5, R1=Button 8, R2=Button 6, L3=Button 11, R3=Button 12, Start=Button 9, Select=Button 10, PS=Button 17; D-pad = POV Left/Down/Right/Up.

---------------------------------------------------------------------

## 7. SDL handler

- SDL3 (includes SDL3/SDL.h; only compiled with HAVE_SDL3). Gamepad API: SDL_OpenGamepad, SDL_GetGamepadPath, sensors, LED, rumble. No SDL_SetHint calls in this file (HIDAPI hints, if any, live in sdl_instance - not read, UNVERIFIED). Optionally loads gamecontrollerdb.txt from input config root when g_cfg.io.load_sdl_mappings.
- No thread: events pumped in process(), get_motion_sensors(), get_next_button_press(); reconnect attempt max once/second.
- Device name: "<SDL gamepad name> <n>" where n counts connected devices with the same name ("%s %d"). Virtual entries for configured but absent devices.
- button_list (exact): "" , "South","East","West","North","Left","Right","Up","Down","LB","RB","LS","RS","Start","Back","Guide","Misc 1".."Misc 6","R Paddle 1","L Paddle 1","R Paddle 2","L Paddle 2","Touchpad","Touch Left","Touch Right","Touch Up","Touch Down","LT","RT","LS X-","LS X+","LS Y+","LS Y-","RS X-","RS X+","RS Y+","RS Y-". Plus DS3-pressure axis entries (Pressure Cross.. etc.; header comment axes 6-15: Cross 6, Circle 7, Square 8, Triangle 9, L1 10, R1 11, Up 12, Down 13, Left 14, Right 15).
- thumb_max = trigger_max = SDL_JOYSTICK_AXIS_MAX (32767); thresholds half; anti-deadzone 13%; stick deadzone 8000; trigger threshold 0.
- DS4/DualSense: no special branches; relies on SDL generic: SDL_SetGamepadLED (RGB or mono), SDL_SetGamepadPlayerIndex, SDL_RumbleGamepad (value*257; trigger rumble disabled), accel/gyro sensors enabled and converted to PS3-style 0-1023, touchpad fingers -> Touch Left/Right/Up/Down + Touchpad button. Battery via SDL_GetGamepadPowerInfo (clamp 0-100). Battery-indicator colours by thresholds 20/40/60/80; <=20 blinks every 500 ms. DS3 with pressure axes detected when 16 axes + 11 buttons (excl. DJ Hero/guitars/drums).
- Default map: sticks LS/RS axes; Start=Start; Select=Back; PS=Guide (alt Start+Back); Square=West, Cross=South, Circle=East, Triangle=North; D-pad Left/Down/Right/Up; L1/R1=LB/RB, L2/R2=LT/RT, L3/R3=LS/RS. Default LED (0,0,20).

---------------------------------------------------------------------

## 8. Keyboard handler

- Key names: Qt QKeySequence::NativeText strings (e.g. "A", "Return", "Space", "Backspace", "Left", "Delete", "End", "Page Down", "Home"); modifiers "Alt","AltGr","Shift","Ctrl","Meta"; side-specific on Windows (scan codes): "Shift Left","Shift Right","Ctrl Left","Ctrl Right","Alt Left","Alt Right","Meta Left","Meta Right"; numpad on Windows: "Num+0".."Num+9","Num+,","Num+/","Num+*","Num+-","Num++","Num+Enter" and alternates ("Num+Ins","Num+End","Num+PgDown","Num+Clear"...). macOS arrow glyphs. Combos supported (config strings parsed by GetKeyCombos; separator not seen - UNVERIFIED).
- Mouse buttons (exact): "Mouse Left","Mouse Right","Mouse Middle","Mouse Back","Mouse Fwd","Mouse Task","Mouse 4".."Mouse 24"; stored as code mouse::button(0x80000000)+Qt button.
- Mouse move: "Mouse MLeft","Mouse MRight","Mouse MUp","Mouse MDown" (codes 0x05555550..53). Wheel: "Wheel Up","Wheel Down","Wheel Left","Wheel Right" (0x05555554..57).
- Default map (exact): LStick left/down/right/up = A / S / D / W; RStick left/down/right/up = Delete / End / Page Down / Home; Start = Return; Select = Space; PS = Backspace; Square/Cross/Circle/Triangle = Z / X / C / V; D-pad = Left/Down/Right/Up arrows; R1/R2/R3 = E / T / G; L1/L2/L3 = Q / R / F. Deadzones 0.
- Behaviour: stick/button updates every 10 ms; mouse-move release 30 ms; wheel release 100 ms; stick output centred 128, clamped 0-255; key press value = 255; stick emulation = max combo - min combo with optional lerp and squircling; mouse deadzone x/y 60, multipliers x 2.0, y 2.5; relative vs absolute mouse mode; Alt+I/U/Y/T/K/J/H/G adjust deadzones/multipliers. Device name constant pad::keyboard_device_name (string value not seen; UNVERIFIED, believed "Keyboard").
- Skateboard-only buttons exist: ir_nose, ir_tail, ir_left, ir_right, tilt_left, tilt_right.

---------------------------------------------------------------------

## 9. Button-name tables (exact strings)

DS3: "", "Triangle","Circle","Cross","Square","Left","Right","Up","Down","R1","R2","R3","Start","Select","PS Button","L1","L2","L3","LS X-","LS X+","LS Y+","LS Y-","RS X-","RS X+","RS Y+","RS Y-".
DS4: "", "Triangle","Circle","Cross","Square","Left","Right","Up","Down","R1","R2","R3","Options","Share","PS Button","Touch Pad","Touch Left","Touch Right","Touch Up","Touch Down","L1","L2","L3","LS X-","LS X+","LS Y+","LS Y-","RS X-","RS X+","RS Y+","RS Y-". (Note "Touch Pad" with a space for DS4.)
DualSense: "", "Triangle","Circle","Cross","Square","Left","Right","Up","Down","R1","R2","R3","Options","Share","PS Button","Mic","Touch Pad" (spelling for DualSense could be "Touchpad"; exact string UNVERIFIED),"Touch Left","Touch Right","Touch Up","Touch Down","L1","L2","L3","LS X-","LS X+","LS Y+","LS Y-","RS X-","RS X+","RS Y+","RS Y-","FN L","FN R","LB","RB". The Edge back paddles are "LB"/"RB" (FN L/R = Fn buttons). No "Create" string: Share is used for the Create button.
XInput/MM/SDL/Keyboard: see sections 5-8.

Per-handler numbers:
| Handler | thumb_max | trigger_max | thumb thr | trig thr | stick deadzone | anti-DZ | trig threshold | default colour |
|---|---|---|---|---|---|---|---|---|
| DS3 | 255 | 255 | 127 | 127 | 40 | 0 | 0 | n/a |
| DS4 | 255 | 255 | 127 | 127 | 40 | 33 | 0 | 0,0,20 |
| DualSense | 255 | 255 | 127 | 127 | 40 | 33 | 0 | 0,0,20 |
| XInput | 32767 | 255 | 16383 | 127 | SDK consts | 4259 | SDK | n/a |
| MMJoy | 255 | 255 | 127 | 127 | 0 | 33 | 0 | n/a |
| SDL | 32767 | 32767 | half | half | 8000 | 13% | 0 | 0,0,20 |
| Keyboard | 255 | - | - | - | 0 | 0 | 0 | n/a |

---------------------------------------------------------------------

## 10. Notable

- No exclusive access on Windows: hidapi opens shared; on macOS exclusive mode is explicitly disabled. DS3/DS4/DualSense handlers do not hide devices, so DS4Windows / Steam Input virtual XInput pads and the raw PS pad can both appear; DS4Windows "Hide DS4 Controller" (HidHide) hides the raw HID device and RPCS3's DS4 handler then finds nothing - users use the XInput handler instead. (General knowledge, UNVERIFIED in RPCS3 source.)
- Steam Input: when Steam is running with PlayStation config support enabled it may claim the device; RPCS3 hid_open then may succeed (shared) but rumble/LED can conflict. UNVERIFIED.
- BT quirks: DS4 over BT starts with short 0x01 reports; feature report 0x02 request is needed to switch to 0x11. DualSense needs feature 0x09 read (and then 0x31 reports flow). CRCs (0xA1 in, 0xA2 out, 0xA3 feature) mandatory on BT. Windows BT report ids are prepended by hidapi like USB.
- DualSense Simple-mode BT (id 0x01, 78 bytes) is handled but pad firmware replies Enhanced normally once 0x09 read succeeds.
- DS3 on Windows is polled via feature reports (not interrupt reads) because the Windows HID stack for Sony/DsHidMini exposes the input as a feature report.
- Output rate: motors/LEDs only resent on change or every 300 ms; keep DS4/DualSense watchdog (they stop rumble after ~5 s without refresh) satisfied by that.
- Gaps (UNVERIFIED): hidapi version; DS4/DualSense name prefix strings; exact DualSense "Touch Pad" spelling; CRC polynomial/endianness (assumed zlib CRC-32, LE); XInput deadzone constants; wiki text (403).

## 6. Lost pads come back (HOST, 2026-12-07; src/input/pad_manager.cpp)

User: "some users are reporting that sometimes if a controller has a partially bad connection the controller gets lost and the
player has to unplug and then replug the controller to fix the issue". Not reproduced here (no pad on this PC at the time); what the
code did:

- The game takes the player's pad from the first slot that has one (main.cpp found_slot) and has no "controller disconnected"
  screen, so a pad that comes back anywhere is picked up. Only the pad manager could lose one for good.
- PlayStation pads (DS4 / DualSense over HID): a read error marked the pad dead and the 2 s scan opened it again, but a read the
  half-dropped link left waiting neither ended nor failed: the pad stayed "connected" with its last state (frozen buttons and
  sticks) until it was unplugged (its device path gone, the scan dropped it, the replug found it). Now a pad seen streaming (200
  reports since it opened) that sends nothing for `hid_silence_reopen_seconds` (2.5 s; DS4 / DualSense report every few ms) is
  closed and opened at the next scan ("PAD ... sent nothing for 2.5 s"). The 200-report gate keeps an idle Bluetooth pad that has
  not switched to its full reports (it may report only on a change) from being taken for a lost one.
- A pad found again at the device path it was lost at keeps its number and its place in the connection order (automatic mode
  fills the slots in that order), so a reopened player 1 is not put behind player 2 ("PAD found ... again, in its place").
- XInput: an empty number is tried again every second (as before), so a dropped Xbox pad comes back by itself in automatic mode.
  In config mode a player is set to "XInput Pad #N", and a pad that dropped out can come back under another number (Windows gives
  the lowest free one): that player read nothing until a replug. Now `xinput_number_for`: the player's own number while it is
  there, else the lowest connected number no player is set to and none took this poll ("PAD player 1: XInput Pad #1 is gone,
  XInput Pad #2 ... takes its place", "... is back").
- New log lines for testers' last_run.log: PAD XInput Pad #N connected / disconnected, the PlayStation pad lines above.
- Checks: pad_input_tests reconnect_tests (the XInput rule); ctest. Not checked with a pad: the silence reopen and the XInput
  stand-in (no controller on this PC); a tester's log with the new lines will show which case they hit.

