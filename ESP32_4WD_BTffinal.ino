/*
 * ESP32_4WD_BT.ino
 * 4WD robot car: ESP32-S (ESP32 Dev Module) + L298N, controlled over
 * CLASSIC Bluetooth (SPP) from the Android app "Arduino Bluetooth RC Car".
 *
 * Classic Bluetooth stays discoverable/connectable after a disconnect, so no
 * RST press is needed to reconnect. (Android only - iPhone does not support SPP.)
 *
 * ---------------------------------------------------------------------------
 * PINOUT (unchanged)
 *   L298N: ENA->GPIO14  IN1->GPIO27  IN2->GPIO26
 *          IN3->GPIO25  IN4->GPIO33  ENB->GPIO32   (remove ENA/ENB jumpers)
 *   LEDs : Front -> GPIO18, Rear -> GPIO21 (series resistor, cathode to GND)
 *   Left  pair (FL+RL) -> OUT1/OUT2     Right pair (FR+RR) -> OUT3/OUT4
 *   Common GND everywhere. L298N +5V -> ESP32 5V (unplug while uploading).
 *
 * APP COMMANDS (default protocol of "Arduino Bluetooth RC Car")
 *   F forward   B backward   L left    R right
 *   G fwd-left  I fwd-right  H back-left  J back-right
 *   S stop      D stop all
 *   0..9, q     speed level (0 = slowest, q = full speed)
 *   W / w       front LED on / off
 *   U / u       rear  LED on / off
 *   V v X x     ignored (horn / extra)
 *   If your app version uses different letters, change handleCommand().
 *
 * HOW TO CONNECT
 *   1. Upload, then pair the phone with "ESP32_4WD_BT" in Android Bluetooth
 *      settings (PIN, if asked: 1234 or 0000).
 *   2. Open the app, tap the Bluetooth icon, choose ESP32_4WD_BT.
 *
 * DIRECTION CALIBRATION (wheels OFF the ground!)
 *   Open Serial Monitor (115200, "No line ending"), send:
 *     l = spin LEFT  side forward for 1 s     -> left wheels must go FORWARD
 *     r = spin RIGHT side forward for 1 s     -> right wheels must go FORWARD
 *     f = spin BOTH sides forward for 1 s
 *   Then fix what you see with the flags in the "Direction calibration" block:
 *     - Left side spins backward  -> INVERT_LEFT  = true
 *     - Right side spins backward -> INVERT_RIGHT = true
 *     - Wrong side moves (l moves the right wheels) -> SWAP_SIDES = true
 *     - App Forward/Backward are reversed (only those) -> SWAP_FORWARD_BACK = true
 *     - App Left/Right are mirrored (only those)       -> SWAP_STEERING = true
 *     (the last two are independent: use either, both, or neither)
 * ---------------------------------------------------------------------------
 */

#include <BluetoothSerial.h>

#if !defined(CONFIG_BT_ENABLED)
#error "Bluetooth is not enabled. Select board: ESP32 Dev Module."
#endif

BluetoothSerial SerialBT;
const char* BT_DEVICE_NAME = "ESP32_4WD_BT";

// ----------------------------- Pin definitions ------------------------------
const uint8_t PIN_ENA = 14;
const uint8_t PIN_IN1 = 27;
const uint8_t PIN_IN2 = 26;
const uint8_t PIN_IN3 = 25;
const uint8_t PIN_IN4 = 33;
const uint8_t PIN_ENB = 32;

const uint8_t PIN_LED_FRONT = 18;
const uint8_t PIN_LED_REAR  = 21;

// ------------------------- Direction calibration ----------------------------
// All false = wiring exactly as in the pinout above. Change ONE at a time
// after running the l / r / f test described at the top of this file.
const bool INVERT_LEFT   = false;  // left  wheels spin backward when told forward
const bool INVERT_RIGHT  = true;   // right wheels spin backward when told forward
const bool SWAP_SIDES    = false;  // left/right motor pairs are connected the other way round
// Command-level fixes (do not touch wiring logic; they only remap app buttons):
const bool SWAP_FORWARD_BACK = false;  // app Forward/Backward are reversed (F<->B, G<->H, I<->J)
const bool SWAP_STEERING     = false;  // app Left/Right are mirrored       (L<->R, G<->I, H<->J)

// ------------------------------ PWM settings --------------------------------
const uint32_t PWM_FREQ_HZ  = 1000;
const uint8_t  PWM_RES_BITS = 8;
const uint8_t  PWM_CH_LEFT  = 0;   // core 2.x only
const uint8_t  PWM_CH_RIGHT = 1;   // core 2.x only

// ------------------------------ Speed settings ------------------------------
const int SPEED_MIN = 100;
const int SPEED_MAX = 255;
int currentSpeed = 180;

// ------------------------------ State ---------------------------------------
enum Motion {
  MOTION_STOP,
  MOTION_FORWARD, MOTION_BACKWARD, MOTION_LEFT, MOTION_RIGHT,
  MOTION_FWD_LEFT, MOTION_FWD_RIGHT, MOTION_BACK_LEFT, MOTION_BACK_RIGHT
};
Motion currentMotion = MOTION_STOP;
bool   wasConnected  = false;

// ------------------------------ PWM wrappers --------------------------------
void pwmInit() {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  ledcAttach(PIN_ENA, PWM_FREQ_HZ, PWM_RES_BITS);
  ledcAttach(PIN_ENB, PWM_FREQ_HZ, PWM_RES_BITS);
#else
  ledcSetup(PWM_CH_LEFT,  PWM_FREQ_HZ, PWM_RES_BITS);
  ledcSetup(PWM_CH_RIGHT, PWM_FREQ_HZ, PWM_RES_BITS);
  ledcAttachPin(PIN_ENA, PWM_CH_LEFT);
  ledcAttachPin(PIN_ENB, PWM_CH_RIGHT);
#endif
}

void pwmWrite(bool left, uint8_t duty) {
  if (SWAP_SIDES) left = !left;        // logical side -> physical L298N channel
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  ledcWrite(left ? PIN_ENA : PIN_ENB, duty);
#else
  ledcWrite(left ? PWM_CH_LEFT : PWM_CH_RIGHT, duty);
#endif
}

// ------------------------------ Motor helpers -------------------------------
// left = logical side. dir: +1 forward, -1 backward, 0 stop
void setSide(bool left, int dir) {
  if (left  && INVERT_LEFT)  dir = -dir;           // wiring correction
  if (!left && INVERT_RIGHT) dir = -dir;
  const bool driver = SWAP_SIDES ? !left : left;   // which L298N channel
  const uint8_t pinA = driver ? PIN_IN1 : PIN_IN3;
  const uint8_t pinB = driver ? PIN_IN2 : PIN_IN4;
  digitalWrite(pinA, dir > 0 ? HIGH : LOW);
  digitalWrite(pinB, dir < 0 ? HIGH : LOW);
}

// Apply a motion using currentSpeed. Diagonals slow the inner side to 50%.
void setMotion(Motion motion) {
  int leftDir = 0, rightDir = 0;
  int leftPwm = currentSpeed, rightPwm = currentSpeed;
  const int innerPwm = currentSpeed / 2;

  switch (motion) {
    case MOTION_FORWARD:    leftDir = +1; rightDir = +1; break;
    case MOTION_BACKWARD:   leftDir = -1; rightDir = -1; break;
    case MOTION_LEFT:       leftDir = -1; rightDir = +1; break;  // pivot
    case MOTION_RIGHT:      leftDir = +1; rightDir = -1; break;  // pivot
    case MOTION_FWD_LEFT:   leftDir = +1; rightDir = +1; leftPwm  = innerPwm; break;
    case MOTION_FWD_RIGHT:  leftDir = +1; rightDir = +1; rightPwm = innerPwm; break;
    case MOTION_BACK_LEFT:  leftDir = -1; rightDir = -1; leftPwm  = innerPwm; break;
    case MOTION_BACK_RIGHT: leftDir = -1; rightDir = -1; rightPwm = innerPwm; break;
    default:                leftPwm = 0; rightPwm = 0;   break;  // stop
  }

  currentMotion = motion;
  setSide(true,  leftDir);
  setSide(false, rightDir);
  pwmWrite(true,  (uint8_t)(leftDir  ? leftPwm  : 0));
  pwmWrite(false, (uint8_t)(rightDir ? rightPwm : 0));
}

void applySpeed()    { setMotion(currentMotion); }   // re-apply with new speed
void moveForward()   { setMotion(MOTION_FORWARD);  }
void moveBackward()  { setMotion(MOTION_BACKWARD); }
void turnLeft()      { setMotion(MOTION_LEFT);     }
void turnRight()     { setMotion(MOTION_RIGHT);    }

void stopMotors() {
  currentMotion = MOTION_STOP;
  pwmWrite(true,  0);
  pwmWrite(false, 0);
  digitalWrite(PIN_IN1, LOW);
  digitalWrite(PIN_IN2, LOW);
  digitalWrite(PIN_IN3, LOW);
  digitalWrite(PIN_IN4, LOW);
}

// ------------------------------ Command parser ------------------------------
void setSpeedLevel(int level) {            // level 0..10
  level = constrain(level, 0, 10);
  currentSpeed = SPEED_MIN + (level * (SPEED_MAX - SPEED_MIN)) / 10;
  applySpeed();
  Serial.printf("Speed: %d\n", currentSpeed);
}

// Remaps app commands according to the two independent command-level flags.
char mapCommand(char cmd) {
  if (SWAP_FORWARD_BACK) {
    switch (cmd) {
      case 'F': cmd = 'B'; break;
      case 'B': cmd = 'F'; break;
      case 'G': cmd = 'H'; break;
      case 'H': cmd = 'G'; break;
      case 'I': cmd = 'J'; break;
      case 'J': cmd = 'I'; break;
      default: break;
    }
  }
  if (SWAP_STEERING) {
    switch (cmd) {
      case 'L': cmd = 'R'; break;
      case 'R': cmd = 'L'; break;
      case 'G': cmd = 'I'; break;
      case 'I': cmd = 'G'; break;
      case 'H': cmd = 'J'; break;
      case 'J': cmd = 'H'; break;
      default: break;
    }
  }
  return cmd;
}

void handleCommand(char cmd) {
  cmd = mapCommand(cmd);
  switch (cmd) {
    case 'F': moveForward();                 break;
    case 'B': moveBackward();                break;
    case 'L': turnLeft();                    break;
    case 'R': turnRight();                   break;
    case 'G': setMotion(MOTION_FWD_LEFT);    break;
    case 'I': setMotion(MOTION_FWD_RIGHT);   break;
    case 'H': setMotion(MOTION_BACK_LEFT);   break;
    case 'J': setMotion(MOTION_BACK_RIGHT);  break;
    case 'S':
    case 'D': stopMotors();                  break;

    case '0': case '1': case '2': case '3': case '4':
    case '5': case '6': case '7': case '8': case '9':
      setSpeedLevel(cmd - '0');              break;
    case 'q': setSpeedLevel(10);             break;

    case 'W': digitalWrite(PIN_LED_FRONT, HIGH); break;
    case 'w': digitalWrite(PIN_LED_FRONT, LOW);  break;
    case 'U': digitalWrite(PIN_LED_REAR,  HIGH); break;
    case 'u': digitalWrite(PIN_LED_REAR,  LOW);  break;

    default: break;   // V, v, X, x, CR, LF and unknown bytes are ignored
  }
}

// ------------------------ Calibration test (USB serial) ---------------------
// Wheels OFF the ground. Runs the chosen side(s) FORWARD for 1 s.
void testSides(bool left, bool right) {
  stopMotors();
  if (left)  { setSide(true,  +1); pwmWrite(true,  150); }
  if (right) { setSide(false, +1); pwmWrite(false, 150); }
  delay(1000);
  stopMotors();
}

void handleSerialTest() {
  while (Serial.available()) {
    const char c = (char)Serial.read();
    if (c == 'l') { Serial.println("TEST: LEFT side forward");  testSides(true,  false); }
    if (c == 'r') { Serial.println("TEST: RIGHT side forward"); testSides(false, true);  }
    if (c == 'f') { Serial.println("TEST: BOTH sides forward"); testSides(true,  true);  }
  }
}

// ----------------------------------- Setup ----------------------------------
void setup() {
  Serial.begin(115200);

  const uint8_t dirPins[] = { PIN_IN1, PIN_IN2, PIN_IN3, PIN_IN4 };
  for (uint8_t pin : dirPins) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
  }
  pinMode(PIN_LED_FRONT, OUTPUT);
  pinMode(PIN_LED_REAR,  OUTPUT);
  digitalWrite(PIN_LED_FRONT, LOW);
  digitalWrite(PIN_LED_REAR,  LOW);

  pwmInit();
  stopMotors();                          // motors stopped on boot

  if (!SerialBT.begin(BT_DEVICE_NAME)) {
    Serial.println("Bluetooth start FAILED");
  } else {
    Serial.printf("Bluetooth ready. Pair with \"%s\"\n", BT_DEVICE_NAME);
  }
}

// ----------------------------------- Loop -----------------------------------
void loop() {
  handleSerialTest();                    // USB calibration test (l / r / f)

  // Read every pending byte (non-blocking)
  while (SerialBT.available()) {
    handleCommand((char)SerialBT.read());
  }

  // Failsafe: stop immediately if the phone disconnects
  const bool connected = SerialBT.hasClient();
  if (connected && !wasConnected) {
    Serial.println("[BT] Phone connected");
  } else if (!connected && wasConnected) {
    Serial.println("[BT] Phone disconnected -> motors stopped");
    stopMotors();
  }
  wasConnected = connected;
}
