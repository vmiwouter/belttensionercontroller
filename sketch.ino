/*
 * =========================================================================
 *  Belt Tensioner Controller (v1.5) - SimHub Binary Firmware (400kHz I2C)
 *  Author   : vmiwouter (https://github.com)
 *  Board    : Arduino Leonardo (ATmega32U4) + DFRobot GP8413 15-bit DAC
 *  Protocol : SimHub Motion Generic Serial (Binary, standard 16-bit 0..65535)
 *             Update command : <3><0><Axis1><Axis2>
 *             Stop command   : <3><255>
 *
 *  NOTE: Ports 3 & 4 are unused to keep things simple; feel free to fork or commit PORTB manipulation (D8..D11) for two position-mode axes.
 *  TIP : Don't forget to set Pn191 = 1 on the mirrored (opposite) servo drive to invert its motor rotation direction for Torque Mode!
 * =========================================================================
 */

#include <Wire.h>
#include <DFRobot_GP8XXX.h>

// =========================================================================
// 1. HARDWARE DEFINITIONS & SETTINGS
// =========================================================================
#define DAC_ADDR 0x58                        // Default I2C address of DFRobot GP8413
const int EnablePin = A0;                    // Servo Enable output (HIGH = disabled, LOW = enabled)
const unsigned long WATCHDOG_TIMEOUT = 1000; // Safe shutdown timeout when SimHub stops (ms)
const uint16_t DAC_CENTER = 16384;           // 50% midpoint value (0x7FFF >> 1) used in SimHub's axis wizard (not used during normal driving)
DFRobot_GP8413 GP8413(DAC_ADDR);

// =========================================================================
// 2. ZERO-COPY BINARY PACKET STRUCTURE (6 Bytes: <3><0> + 2x 16-bit)
// =========================================================================
union SimHubPacket {
  struct {
    uint8_t  header;                         // Byte 0: Frame sync header (<3>)
    uint8_t  validation;                     // Byte 1: <0> = Motion update, <255> = Stop Motion
    uint16_t belt1;                          // Bytes 2..3: BELT 1 (16-bit Big-Endian)
    uint16_t belt2;                          // Bytes 4..5: BELT 2 (16-bit Big-Endian)
    // Future expansion: add uint16_t axis3; uint16_t axis4; here for Port 3 & 4 Position Mode
  } data;
  uint8_t raw[6];                            // Raw byte buffer sharing the exact same RAM address
};

SimHubPacket packet;
uint8_t byteCount = 0;
uint8_t validStreak = 0;
bool isMotorEnabled = false;
bool isWizardMode = false;
uint16_t wizardZero1 = 0, wizardZero2 = 0;
unsigned long lastPacketTime = 0;

void stopMotors() {
  if (isMotorEnabled) {
    digitalWrite(EnablePin, HIGH);           // Instantly de-energize servo drives (safe mode)
    isMotorEnabled = false;
    isWizardMode = false;
    GP8413.setDACOutVoltage(0, 0);           // Instantly drop analog signals to 0.00V
    GP8413.setDACOutVoltage(0, 1);
    Wire.clearWireTimeoutFlag();             // Clear hardware flag after resetting DAC outputs
  }
  validStreak = 0;
  byteCount = 0;
}

void handleWizardMode(uint16_t &belt1, uint16_t &belt2, bool checkStart) {
  if (checkStart) {
	// Captures the initial 50% actuator packet SimHub sends during the Axis Configuration Wizard,
    // resets output to 0V, and amplifies the test pulse (also ensures safety in case you forgot to reset the value during manual control testing).
    // Never active during normal driving, since we start at a different value (preload).
    isWizardMode = (abs((int32_t)belt1 - DAC_CENTER) < 100 &&
                    abs((int32_t)belt2 - DAC_CENTER) < 100);
    wizardZero1 = belt1;
    wizardZero2 = belt2;
  }

  if (isWizardMode) {
    belt1 = min(abs((int32_t)belt1 - wizardZero1) * 6, (int32_t)4000);
    belt2 = min(abs((int32_t)belt2 - wizardZero2) * 6, (int32_t)4000);
  }
}

// =========================================================================
// 3. SETUP
// =========================================================================
void setup() {
  digitalWrite(EnablePin, HIGH);             // Hard lock: keep servo drives disabled at boot
  pinMode(EnablePin, OUTPUT);

  Serial.begin(115200);

  while (GP8413.begin() != 0);               // Wait until DAC module responds on I2C (also calls Wire.begin())
  Wire.setClock(400000);                     // 400 kHz Fast-Mode I2C (set after begin() so clock isn't reset to 100kHz)
  Wire.setWireTimeout(3000, true);           // Automatic I2C bus recovery after EMI spikes
  GP8413.setDACOutRange(GP8413.eOutputRange10V);
  GP8413.setDACOutVoltage(0, 0);             // Ensure analog belt outputs start at 0.00V
  GP8413.setDACOutVoltage(0, 1);
}

// =========================================================================
// 4. MAIN LOOP
// =========================================================================
void loop() {
  // --- SAFETY WATCHDOG (Serial Timeout or I2C EMI Fault) ---
  if (isMotorEnabled) {
    if ((millis() - lastPacketTime > WATCHDOG_TIMEOUT) || Wire.getWireTimeoutFlag()) {
      stopMotors();
    }
  }

  // --- ZERO-LATENCY BINARY PROTOCOL PARSER (DRAIN BUFFER, APPLY LATEST) ---
  bool hasNewTargets = false;
  uint16_t targetBelt1 = 0;
  uint16_t targetBelt2 = 0;

  while (Serial.available() > 0) {
    uint8_t c = Serial.read();

    // Frame sync: Drop bytes until header <3> is located
    if (byteCount == 0 && c != 3) {
      validStreak = 0;
      continue;
    }

    packet.raw[byteCount] = c;
    byteCount++;

    // Detect <3><255> Stop Motion command from SimHub for instant release
    if (byteCount == 2 && packet.data.validation == 255) {
      stopMotors();
      hasNewTargets = false;
      continue;
    }

    // Fast resync if validation byte is invalid
    if (byteCount == 2 && packet.data.validation != 0) {
      validStreak = 0;
      byteCount = 0;
      continue;
    }

    // Process complete 6-byte motion update frame
    if (byteCount == 6) {
      // Frame integrity check: if more bytes are queued, the next byte MUST be header <3>
      // Requires 2 consecutive valid 6-byte frames to reliably lock out 8-bit, 24-bit and 32-bit SimHub packets
      if (Serial.available() == 0 || Serial.peek() == 3) {
        if (validStreak < 2) validStreak++;

        if (validStreak >= 2) {
          lastPacketTime = millis();

          // Convert Big-Endian 16-bit (0..65535) to Little-Endian and scale down by /2 (>> 1) to match the 15-bit GP8413 DAC range (0..32767 = 0-10V) and prevent overflow wrap-around
          uint16_t raw1 = (packet.data.belt1 >> 8) | (packet.data.belt1 << 8);
          uint16_t raw2 = (packet.data.belt2 >> 8) | (packet.data.belt2 << 8);
          targetBelt1 = raw1 >> 1;
          targetBelt2 = raw2 >> 1;

          // Safe start interlock: Enable servo drives only when valid motion arrives
          bool justStarted = false;
          if (!isMotorEnabled) {
            digitalWrite(EnablePin, LOW);
            isMotorEnabled = true;
            justStarted = true;
          }

          handleWizardMode(targetBelt1, targetBelt2, justStarted);
          hasNewTargets = true;
        }
      } else {
        validStreak = 0;
      }
      byteCount = 0;
    }
  }

  // Write continuously on every update (even if values haven't changed) to prevent timing jitter/stutter spikes and auto-recover from EMI glitches
  if (hasNewTargets) {
    GP8413.setDACOutVoltage(targetBelt1, 0);
    GP8413.setDACOutVoltage(targetBelt2, 1);
  }
}
