#include <Wire.h>
#include <Adafruit_Sensor.h>
#include <Adafruit_BNO055.h>
#include <utility/imumaths.h>
#include <HijelHID_BLEMouse.h>
#include <math.h>

Adafruit_BNO055 bno = Adafruit_BNO055(55, 0x29);
HijelBLEMouse mouse("ESP32 Air Pointer", "Mohamad", 100);

// ===== USER CONFIG =====
const int SCREEN_WIDTH  = 3440;
const int SCREEN_HEIGHT = 1440;

// ===== ORIENTATION OFFSETS =====
float offsetYaw = 0.0f;
float offsetPitch = 0.0f;
float offsetRoll = 0.0f;

// ===== VIRTUAL CURSOR =====
float virtualX = 0.0f;
float virtualY = 0.0f;

// ===== MAPPING RANGE =====
const float virtualEdgeX = 3500.0f;
const float virtualEdgeY = 1200.0f;

const float yawEdgeDeg = 75.0f;
const float pitchEdgeDeg = 45.0f;

// ===== YAW PROTECTION =====
const float maxValidYawDeg = 90.0f;
const float maxYawJumpDeg = 40.0f;
float lastValidYaw = 0.0f;

// ===== PITCH PROTECTION =====
const float maxValidPitchDeg = 90.0f;
const float maxPitchJumpDeg = 40.0f;
float lastValidPitch = 0.0f;

// ===== DEADZONE =====
const float yawDeadzoneDeg = 0.6f;
const float pitchDeadzoneDeg = 0.6f;

// ===== CURSOR BEHAVIOR =====
const float followGain = 0.18f;
const int maxMoveStep = 45;
const float stopThreshold = 2.0f;

// Calibration factor for macOS mouse scaling
const float virtualMovementScale = 0.45f;

// ===== TIMING =====
const unsigned long updateMs = 3;
unsigned long lastUpdate = 0;
unsigned long lastPrint = 0;

// ===== HELPERS =====
float wrapAngle180(float deg) {
  while (deg > 180.0f) deg -= 360.0f;
  while (deg < -180.0f) deg += 360.0f;
  return deg;
}

float clampFloat(float value, float minVal, float maxVal) {
  if (value < minVal) return minVal;
  if (value > maxVal) return maxVal;
  return value;
}

int clampInt(int value, int minVal, int maxVal) {
  if (value < minVal) return minVal;
  if (value > maxVal) return maxVal;
  return value;
}

float applyDeadzone(float value, float deadzone) {
  if (fabs(value) < deadzone) return 0.0f;
  return value;
}

float filterYaw(float newYaw) {
  if (isnan(newYaw) || isinf(newYaw)) {
    return lastValidYaw;
  }

  if (fabs(newYaw) > maxValidYawDeg) {
    return lastValidYaw;
  }

  if (fabs(newYaw - lastValidYaw) > maxYawJumpDeg) {
    return lastValidYaw;
  }

  lastValidYaw = newYaw;
  return newYaw;
}

float filterPitch(float newPitch) {
  if (isnan(newPitch) || isinf(newPitch)) {
    return lastValidPitch;
  }

  if (fabs(newPitch) > maxValidPitchDeg) {
    return lastValidPitch;
  }

  if (fabs(newPitch - lastValidPitch) > maxPitchJumpDeg) {
    return lastValidPitch;
  }

  lastValidPitch = newPitch;
  return newPitch;
}

// ===== HARD CURSOR CENTERING =====
void moveCursorToCenter() {
  if (!mouse.isPaired()) {
    Serial.println("Mouse not paired. Cursor was not centered.");
    return;
  }

  Serial.println("Centering cursor...");

  // Move far up-left to force cursor into top-left corner
  for (int i = 0; i < 120; i++) {
    mouse.move(-100, -100);
    delay(2);
  }

  int centerX = SCREEN_WIDTH / 2;
  int centerY = SCREEN_HEIGHT / 2;

  // Move right to center
  while (centerX > 0) {
    int step = min(centerX, 100);
    mouse.move(step, 0);
    centerX -= step;
    delay(2);
  }

  // Move down to center
  while (centerY > 0) {
    int step = min(centerY, 100);
    mouse.move(0, step);
    centerY -= step;
    delay(2);
  }

  virtualX = 0.0f;
  virtualY = 0.0f;

  Serial.println("Cursor centered.");
}

// ===== RECENTER =====
void recenterFromCurrent() {
  sensors_event_t event;
  bno.getEvent(&event);

  offsetYaw = event.orientation.x;
  offsetPitch = event.orientation.y;
  offsetRoll = event.orientation.z;

  virtualX = 0.0f;
  virtualY = 0.0f;

  lastValidYaw = 0.0f;
  lastValidPitch = 0.0f;

  moveCursorToCenter();

  Serial.println("Recenter complete.");
}

// ===== SETUP =====
void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("BNO055 Absolute Pointer Starting...");

  Wire.begin(21, 22);
  Wire.setClock(400000);

  if (!bno.begin()) {
    Serial.println("BNO055 NOT detected.");
    while (1) {
      delay(100);
    }
  }

  bno.setExtCrystalUse(true);
  mouse.begin();

  delay(300);
  recenterFromCurrent();

  Serial.println("Ready. Press 'c' to recenter.");
}

// ===== LOOP =====
void loop() {
  while (Serial.available()) {
    char input = Serial.read();

    if (input == 'c' || input == 'C') {
      recenterFromCurrent();
    }
  }

  if (millis() - lastUpdate < updateMs) {
    return;
  }
  lastUpdate = millis();

  sensors_event_t event;
  bno.getEvent(&event);

  float yaw = event.orientation.x;
  float pitch = event.orientation.y;
  float roll = event.orientation.z;

  float rawRelYaw = wrapAngle180(yaw - offsetYaw);
  float rawRelPitch = wrapAngle180(pitch - offsetPitch);
  float relRoll = wrapAngle180(roll - offsetRoll);

  // Protection: hold last valid value if invalid/out of range/jump detected
  float relYaw = filterYaw(rawRelYaw);
  float relPitch = filterPitch(rawRelPitch);

  relYaw = applyDeadzone(relYaw, yawDeadzoneDeg);
  relPitch = applyDeadzone(relPitch, pitchDeadzoneDeg);

  // Map angle → virtual target position
  float targetX = (relYaw / yawEdgeDeg) * virtualEdgeX;
  float targetY = (relPitch / pitchEdgeDeg) * virtualEdgeY;

  targetX = clampFloat(targetX, -virtualEdgeX, virtualEdgeX);
  targetY = clampFloat(targetY, -virtualEdgeY, virtualEdgeY);

  float errorX = targetX - virtualX;
  float errorY = targetY - virtualY;

  int dx = 0;
  int dy = 0;

  if (fabs(errorX) > stopThreshold) {
    dx = clampInt((int)lround(errorX * followGain), -maxMoveStep, maxMoveStep);
  }

  if (fabs(errorY) > stopThreshold) {
    dy = clampInt((int)lround(errorY * followGain), -maxMoveStep, maxMoveStep);
  }

  if (mouse.isPaired() && (dx != 0 || dy != 0)) {
    mouse.move(dx, dy);

    virtualX += dx * virtualMovementScale;
    virtualY += dy * virtualMovementScale;

    virtualX = clampFloat(virtualX, -virtualEdgeX, virtualEdgeX);
    virtualY = clampFloat(virtualY, -virtualEdgeY, virtualEdgeY);
  }

  if (millis() - lastPrint > 150) {
    lastPrint = millis();

    Serial.print("RawYaw:");
    Serial.print(rawRelYaw, 1);
    Serial.print(" Yaw:");
    Serial.print(relYaw, 1);

    Serial.print(" RawPitch:");
    Serial.print(rawRelPitch, 1);
    Serial.print(" Pitch:");
    Serial.print(relPitch, 1);

    Serial.print(" Roll:");
    Serial.print(relRoll, 1);

    Serial.print(" | TargetX:");
    Serial.print(targetX, 0);
    Serial.print(" VirtualX:");
    Serial.print(virtualX, 0);

    Serial.print(" | dx:");
    Serial.print(dx);
    Serial.print(" dy:");
    Serial.println(dy);
  }
}