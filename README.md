# AASD-15 / S2-SVD15 Advanced Torque-Based Belt Tensioner Guide

**WARNING: USE AT YOUR OWN RISK**

## Acknowledgements & Credits
Special thanks to the pioneers and creators of this hardware architecture:
- **OpenSFX project:** The fundamental root of the 3D-printed linear actuator mechanics.  
  URL: https://opensfx.com
- **Hoernle:** For his brilliant mechanical belt tensioner design and detailed build instructions.  
  URL: https://www.overtake.gg/threads/hoernles-belt-tensioner-detailed-build-instructions.249951
- **Pyronious:** For simplifying the DB25 interface via his open-source Arduino Leonardo breakout shield.  
  URL: https://github.com/Pyronious/SFX-100-Breakout-Board
- **Jonas Lang:** First concept and implementation thread using AC servo torque-based control with an external DAC.  
  URL: https://forum.virtualracing.org/threads/aasd-15-drehmomentsteuerung-fuer-belt-tensioner.139794
- **Jakob (irTactile):** For providing deep protocol insights via his advanced hardware controller.  
  URL: https://github.com/jSchmidt-design/irtactile-belt

---

## Hardware Modification (Torque Mode Transition)
By soldering a tiny **DFRobot GP8413 2-channel I2C DAC module** onto the underside of your original SFX Shield, you can bypass position-based travel entirely and drive your actuators using pure analog **Torque Mode**.

Because the GP8413 module is so compact, it fits perfectly beneath the PCB, allowing you to reuse your original 3D-printed controller housing. Secure the DAC with electrical tape at the bottom right inside the case to guide the wires safely.

*⏱️ **Installation Time:** This modification requires soldering only 8 short jumper wires and takes approximately 15 minutes to complete for anyone with basic soldering skills.*

*🔄 **Reversibility:** No permanent cuts are made to the shield. You can always flash your Arduino Leonardo back to the original SimFeedback firmware to return to position mode.*

### Interfacing & Wiring
![schema](./images/schemafinal.png)

Connect the GP8413 module to the Arduino Leonardo I2C lines and DB25 breakouts as follows:

**Digital I2C Input (Breakout Shield to DAC):**
- **C** ──► Connect to SFX Shield SCL
- **D** ──► Connect to SFX Shield SDA
- **-** ──► Connect to SFX Shield GND
- **+** ──► Connect to SFX Shield +5V

**Analog Output (DAC to DB25 Rails):**
- **VOUT 0 (Channel 0)** ──► Connect to Motor 1 DB25 PIN 25 (Vref Analog Input)
- **VOUT 1 (Channel 1)** ──► Connect to Motor 2 DB25 PIN 25 (Vref Analog Input)
- **GND (Analog)** ──► Connect to BOTH DB25 breakouts PIN 13 (GND/AGND Signal Ground). *(Note: You can bridge Pin 10 to Pin 13 if you are not using an SFX Shield).*

---

## 🛠️ AASD-15 Servo Driver Parameters
Original position-mode parameters (such as electronic gear ratios or pulse scaling) are completely ignored in torque mode.

Configure **both** servo driver displays to the following recommended settings:
- **Pn002 = 0** ──► Control Mode Selection: Hard-locked in Torque Mode
- **Pn008 = 300** ──► Internal Torque Limit (Forward)
- **Pn009 = -300** ──► Internal Torque Limit (Reverse)
- **Pn188 = 5** ──► Analog Input Filter Time (0.1 ms units). Increase up to 20 max if you encounter heavy EMI noise or belt vibrations.
- **Pn189 = 30** ──► Analog Torque Command Gain. Set to 30 to perfectly scale 300% maximum peak torque over the full 10.0V DAC output.
- **Pn191 = 0 (or 1)** ──► Change this parameter if you need to invert your physical motor rotation direction (the Torque Mode equivalent of `Pn097` in Position Mode).
- **Pn198 = 150** ──► Speed Limit During Torque Control: Hard-capped at 150 RPM for essential mechanical safety when unburdened.

*💡 **DEBUG TIP:** Use the monitoring parameter `dn16` (Analog torque command voltage) on the driver's LED display to see the exact incoming analog voltage from the DAC in real time for diagnostic verification.*
> **TESTING NOTE:** Use **Manual Control** to test the individual belt axes rather than the test buttons in the Generic Serial device setup wizard, as the setup wizard sends an initial connection/homing pulse that activates both motors simultaneously.

*\*Note: These parameters have been fully tested and verified for AASD-15 and S2-SVD15 servo drives. If you use any other brand or model of servo drive, cross-reference and match these parameters according to their specific hardware manual. For non-DB25 drives, you cannot use the SFX breakout shield and must wire everything manually by hand—making the installation significantly more complicated compared to adding the 8 short jumper wires required for this shield modification.*

---

## 💻 Arduino Firmware (Sketch)
The required Arduino sketch is included directly in this repository:  
👉 **[Download / View Arduino Sketch (`sketch.ino`)](./sketch.ino)**

### Key Features
- **Official DFRobot Libraries:** Built directly on the official **`DFRobot_GP8XXX`** libraries for reliable I2C communication and full 15-bit hardware DAC control.
- **Seamless SimHub Passthrough:** Acts as a low-latency, direct passthrough bridge that translates incoming SimHub serial telemetry frames straight into smooth analog torque voltages without extra translation layers or middleware.

### Flashing Instructions
1. Open **`sketch.ino`** in the **Arduino IDE**.
2. Install the official **`DFRobot_GP8XXX`** library via the Arduino Library Manager.
3. Go to **Tools > Board** and select **Arduino Leonardo**.
4. Select the correct **COM Port** and click **Upload**.

---

## ⚙️ SimHub Configuration & Tuning

> **💡 Tip:** **It is recommended to start with fresh/reset SimHub profiles** to prevent old conflicting settings from causing unexpected behavior.

### 1. Custom Generic Serial Controller Settings
In the SimHub hardware/serial configuration menu, apply the following communication parameters:
- **Flow Control:** Turn RTS and DTR completely OFF
- **Axis output format:** Binary
- **Axis resolution (Bit range):** 16-bit (standard SimHub default; the sketch automatically scales it down to match the GP8413's native 15-bit range and blocks wrong bit settings for safety)
- **Motion update commands:** `<3><0><Axis1><Axis2>`
- **End / Stop commands:** `<3><255>`

### 2. SimHub Belt Calibration Wizard Settings
To achieve a consistent "No Release" setup—ensuring a stable belt preload on straights without artificial slack or loosening during acceleration—use the following values in the SimHub calibration wizard:

1. **Default Belt Center Position (Step 1):**
   * **Value:** Typically between `2%` and `8%` preload depending on your specific setup *(Note: geared setups like the Hoernle 2:1 ratio multiply torque, so start lower around `2%–5%`)*
   * *Purpose:* In torque mode, the Center Position acts directly as your constant baseline preload against your chest.

2. **Maximum Pull Position (Step 2):**
   * **Value:** Recommended range between `20%` and `50%` (tuning advice: start testing from `20%` and gradually increase in steps of `5%`. Note: exceeding this range or pulling too high can cause serious shoulder pain).
   * *Purpose:* Defines the upper limit of maximum pulling force during heavy braking zones and cornering forces.

3. **Maximum Release Position (Step 3):**
   * **Value:** `0%`
   * *Purpose:* Enforces the **"No Release"** profile. Prevents the belts from slackening or dropping below the baseline during acceleration on straightaways.

4. **Parking Position (Step 4):**
   * **Value:** `0%`
   * *Purpose:* Keeps the system completely relaxed or zeroed when sitting idle in the pit lane.

### 3. Final Working Range Overview
Once the calibration wizard is saved, your SimHub **Working Range** overview will reflect:
* **Center position:** `2%–8%` (acts as preload in torque mode)
* **Minimum position:** `2%–8%` (minimum equals preload, but you can always manually override it to a lower value based on your preference)
* **Maximum position:** `20%~50%`
* **Park position:** `0%`

### 4. Harness Setup & Belt Center Offset (Optional)
In torque mode, the tensioner automatically adapts to your seating position, so live center offset adjustments are not needed:
* **Buckling Up Correctly:** Always sit relaxed in your seat *after* the tensioner is powered on at its baseline preload (`2%–8%`), then adjust the shoulder straps until they rest snugly without pressing hard. Over-tightening the physical straps manually will make even a `2%` preload feel restrictive. If you are using Hoernle's build, avoid over-tightening the waist belts as well—otherwise, they will overpower the shoulder straps and concentrate all the tension around your waist. Keep the waist belts slightly loose and use extra rollers for guidance if possible, so you get the best combined pull across both your shoulders and lap.
* **Belt Center Offset (Optional):** Leave **Belt Center adjustment** at **`+0%`** (and keep **Reset offset at motion startup** turned **ON**) as a simple safeguard so an accidental adjustment doesn't add unintended extra preload on top of your baseline.

---

## 🏎 5. Baseline Telemetry Tuning (Surge & Sway)

*ℹ **Note:** Below is a safe starting baseline that you can adjust to your preference.*

### Surge Effect (Braking & Longitudinal Forces)

- **Effect Gain / Motion Range:** 100% (Primary braking force dominance)
- **Input Limit:** 10.0 to 15.0 m/s² for GT/road cars (increase up to 20.0 m/s² for high-downforce formula cars to prevent early clipping)
- **Smoothing:** `5%` *(Recommended range: `0–10%` — `5%` keeps braking response crisp while rounding off harsh ABS chatter; lower to `0%` for raw feedback or raise to `10%` on rougher tracks)*
- **Belt Release:** No release (maintains consistent baseline preload on straights without slackening under acceleration)
- **Noise Filter:** ON — Strength **45** *(try range 20~50 to reduce possible unnecessary chatter)*, Target frequencies **10** *(Quick shakes)*
- **Limit Behavior:** Both **Soften approach to the limit (last 5%)** and **Keep details beyond the limit** turned **ON** (prevents harsh end-stops and preserves kerb/bump details at peak G-forces)

### Sway Effect (Cornering & Lateral Support)

- **Effect Gain / Motion Range:** 85% *(Recommended range `75%–95%` — in Torque Mode, lateral forces behave differently because there is no fixed physical position and tension is rendered more directly; increase to `95%` if it feels too weak for solid support in fast corners)*
- **Input Limit:** 10.0 to 15.0 m/s² for GT/road cars (increase up to 20.0 m/s² for high-downforce formula cars; lower values give stronger lateral support in fast corners)
- **Smoothing:** `5%` *(Recommended range: `0–15%` — in Torque Mode, `0%` is safe and gives the most direct turn-in response without harsh position steps; increase to `5–15%` only if you want to soften quick chicanes or rough tracks)*
- **Belt Release:** No release (prevents belts from loosening or shifting on straights)
- **Noise Filter:** ON — Strength **20** *(try range 10~30 to reduce possible unnecessary chatter while keeping turn-in sharp)*, Target frequencies **10** *(Quick shakes)*
- **Limit Behavior:** Both **Soften approach to the limit (last 5%)** and **Keep details beyond the limit** turned **ON**


