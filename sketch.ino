/*
 * =========================================================================
 *  Belt Tensioner Controller (v1.4) - SimHub Binary Firmware (400kHz I2C)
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
const uint16_t MAX_STEP_UP = 3000;           // Max voltage rise per packet (~0.9V) to prevent violent 10V snaps (instant 0ms release)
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
bool isMotorEnabled = false;
bool isWizardMode = false;
uint16_t wizardZero1 = 0, wizardZero2 = 0;
unsigned long lastPacketTime = 0;
uint16_t currentBelt1 = 0;
uint16_t currentBelt2 = 0;

// =========================================================================
// 3. SETUP
// =========================================================================
void setup() {
  pinMode(EnablePin, OUTPUT);
  digitalWrite(EnablePin, HIGH);             // Hard lock: keep servo drives disabled at boot

  Serial.begin(115200);
  
  Wire.begin();
  Wire.setClock(400000);                     // 400 kHz Fast-Mode I2C
  Wire.setWireTimeout(3000, true);           // Automatic I2C bus recovery after EMI spikes

  while (GP8413.begin() != 0);               // Wait until DAC module responds on the I2C bus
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
      digitalWrite(EnablePin, HIGH);         // Instantly de-energize servo drives (safe mode)
      isMotorEnabled = false;
	  isWizardMode = false;
      currentBelt1 = 0;
      currentBelt2 = 0;
      
      Wire.clearWireTimeoutFlag();           // Clear hardware flag to allow clean recovery
      GP8413.setDACOutVoltage(0, 0);         // Instantly drop analog signals to 0.00V
      GP8413.setDACOutVoltage(0, 1);
      byteCount = 0;
    }
  }

  // --- ZERO-LATENCY BINARY PROTOCOL PARSER (DRAIN BUFFER, APPLY LATEST) ---
  bool hasNewTargets = false;
  uint16_t targetBelt1 = 0;
  uint16_t targetBelt2 = 0;

  while (Serial.available() > 0) {
    uint8_t c = Serial.read();
    
    // Frame sync: Drop bytes until header <3> is located
    if (byteCount == 0 && c != 3) { continue; }

    packet.raw[byteCount] = c;
    byteCount++;

    // Detect <3><255> Stop Motion command from SimHub for instant release
    if (byteCount == 2 && packet.data.validation == 255) {
      if (isMotorEnabled) {
        digitalWrite(EnablePin, HIGH);
        isMotorEnabled = false;
		isWizardMode = false;
        currentBelt1 = 0;
        currentBelt2 = 0;
        GP8413.setDACOutVoltage(0, 0);
        GP8413.setDACOutVoltage(0, 1);
      }
      hasNewTargets = false;
      byteCount = 0;
      continue;
    }

    // Process complete 6-byte motion update frame
    if (byteCount == 6) {
      // Frame integrity check: if more bytes are queued, the next byte MUST be header <3>
      // (Automatically rejects 8-bit, 24-bit and 32-bit SimHub packets so wrong bit-depths stay safely at 0.00V)
      if (packet.data.validation == 0 && (Serial.available() == 0 || Serial.peek() == 3)) {
        lastPacketTime = millis();

        // Convert Big-Endian 16-bit (0..65535) to Little-Endian and scale down by /2 (>> 1) to match the 15-bit GP8413 DAC range (0..32767 = 0-10V) and prevent overflow wrap-around
        uint16_t raw1 = (packet.data.belt1 >> 8) | (packet.data.belt1 << 8);
        uint16_t raw2 = (packet.data.belt2 >> 8) | (packet.data.belt2 << 8);
        targetBelt1 = raw1 >> 1;
        targetBelt2 = raw2 >> 1;

        // Safe start interlock: Enable servo drives only when valid motion arrives
        if (!isMotorEnabled) { 
          digitalWrite(EnablePin, LOW); 
          isMotorEnabled = true;
          // Legacy SimHub code expects a 50% position actuator stroke upon servo activation during the axis configuration wizard.
          // We capture this initial baseline packet to accurately isolate the Identify pulse (never active during normal driving, where preload ensures different starting values).
          isWizardMode = (abs((int32_t)targetBelt1 - DAC_CENTER) < 100 &&
                          abs((int32_t)targetBelt2 - DAC_CENTER) < 100);
          wizardZero1 = targetBelt1;
          wizardZero2 = targetBelt2;
        }

        if (isWizardMode) {
          // Amplify Identify button test pulse (6x, capped at ~1.2V)
          targetBelt1 = min(abs((int32_t)targetBelt1 - wizardZero1) * 6, (int32_t)4000);
          targetBelt2 = min(abs((int32_t)targetBelt2 - wizardZero2) * 6, (int32_t)4000);
        }
        hasNewTargets = true;
      }
      byteCount = 0;
    }
  }

  // Write continuously on every update (even if values haven't changed) to prevent timing jitter/stutter spikes and auto-recover from EMI glitches
  // Includes slew-rate protection on tension increase (instant 0ms release on tension drop)
  if (hasNewTargets) {
    if (targetBelt1 > currentBelt1 + MAX_STEP_UP) currentBelt1 += MAX_STEP_UP;
    else currentBelt1 = targetBelt1;

    if (targetBelt2 > currentBelt2 + MAX_STEP_UP) currentBelt2 += MAX_STEP_UP;
    else currentBelt2 = targetBelt2;

    GP8413.setDACOutVoltage(currentBelt1, 0);
    GP8413.setDACOutVoltage(currentBelt2, 1);
  }
}
