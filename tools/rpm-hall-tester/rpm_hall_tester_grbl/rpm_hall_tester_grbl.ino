// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// RPM Hall Sensor Tester - grblShield v5, Timer1 stepping
// Arduino Uno + grblShield v5
// Crank motor on Z axis, cam motor on X axis, locked 2:1 (crank:cam) in
// the same Timer1 ISR - cam fires every 2nd crank step pulse, so the
// motor-side ratio never drifts even if the ISR timing jitters.
//
// Two real sensors are also read, independent of the motor stepping:
//   CKP (crank position) sensor on D9  - 36-2 trigger wheel, 34 teeth present
//   CAM (cam position)   sensor on D3  - real pulley, 3 tabs per rev
// Their measured RPMs and ratio are the actual proof the rig is doing
// what it's supposed to, since they come from the physical sensors and
// not from how many pulses the firmware thinks it sent.
//
// Pot on A0 sets crank RPM. Serial 115200.

// ---- Settings ----
const int  MOTOR_STEPS      = 200;  // 1.8 deg stepper, both crank and cam motors
const int  MICROSTEPS       = 1;    // MS0 and MS1 off = full step, both axes
const long STEPS_PER_REV    = (long)MOTOR_STEPS * MICROSTEPS;
const int  CAM_STEP_DIVIDER = 2;    // cam motor fires once per this many crank steps
const int  MAX_RPM          = 400;  // crank RPM; cam motor runs at MAX_RPM/2
const int  MIN_RPM          = 5;    // pot below this = motor stopped
const int  RAMP_RPM_STEP    = 3;    // RPM change per ramp tick
const int  RAMP_MS          = 20;   // 3 RPM / 20 ms = 150 RPM/s
const int  CKP_PULSES_PER_REV = 34; // 36-2 wheel: 36 teeth minus 2 missing = 34 present
const int  CAM_PULSES_PER_REV = 3;  // 3 tabs on the real cam pulley
const bool DIRECTION        = HIGH; // crank motor direction; flip to LOW to reverse
const bool CAM_DIRECTION    = HIGH; // cam motor direction; flip to LOW to reverse
const unsigned long PRINT_MS = 250;

// ---- grblShield pins (motors) ----
const int STEP_PIN     = 4;   // Z step (PD4) - crank motor
const int DIR_PIN      = 7;   // Z dir        - crank motor
const int CAM_STEP_PIN = 2;   // X step (PD2) - cam motor
const int CAM_DIR_PIN  = 5;   // X dir        - cam motor
const int ENABLE_PIN   = 8;   // LOW = enabled, shared by all axes on grblShield v5
const int POT_PIN      = A0;

// ---- Sensor pins ----
const int CKP_PIN = 9;   // PB1, pin change interrupt, 3-wire OEM hall, falling edge
const int CAM_PIN = 3;   // INT1 hardware interrupt, 3-wire OEM hall, falling edge

// ---- State ----
volatile unsigned long ckpSensorCount = 0;   // real CKP sensor pulses
volatile unsigned long camSensorCount = 0;   // real CAM sensor pulses
volatile unsigned long stepCount      = 0;   // crank motor steps sent
volatile unsigned long camStepCount   = 0;   // cam motor steps sent
volatile bool stepping = false;

int  targetRpm  = 0;
int  currentRpm = 0;

unsigned long lastRampMs           = 0;
unsigned long lastPrintMs          = 0;
unsigned long lastPrintSteps       = 0;
unsigned long lastPrintCamSteps    = 0;
unsigned long lastPrintCkpSensor   = 0;
unsigned long lastPrintCamSensor   = 0;

// Timer1 fires once per crank step; cam motor steps every CAM_STEP_DIVIDER-th call
ISR(TIMER1_COMPA_vect) {
  if (!stepping) return;

  // parity check uses the count BEFORE this step, so the very first call
  // (stepCount == 0) fires a cam step too - fine, it's just a fixed phase
  // offset, not a drift source
  bool camStepNow = ((stepCount % CAM_STEP_DIVIDER) == 0);

  PORTD |= _BV(PD4);                 // crank motor step pin high
  if (camStepNow) PORTD |= _BV(PD2); // cam motor step pin high, same instant

  __builtin_avr_delay_cycles(48);     // 3 us pulse width, covers both pins

  PORTD &= ~_BV(PD4);
  if (camStepNow) {
    PORTD &= ~_BV(PD2);
    camStepCount++;
  }
  stepCount++;
}

// CKP sensor: count falling edges on D9 (PCINT, level-checked)
ISR(PCINT0_vect) {
  if (!(PINB & _BV(PB1))) ckpSensorCount++;
}

// CAM sensor: count falling edges on D3 (true edge-triggered INT1)
ISR(INT1_vect) {
  camSensorCount++;
}

void setStepRate(int rpm) {
  if (rpm <= 0) {
    stepping = false;
    digitalWrite(ENABLE_PIN, HIGH);   // cut coil current on both motors when stopped
    return;
  }
  // Timer1 at prescaler 64 = 4 us per tick. This interval paces the CRANK motor;
  // the cam motor rate falls out automatically as 1/CAM_STEP_DIVIDER of it.
  unsigned long intervalUs = 60000000UL / ((unsigned long)rpm * STEPS_PER_REV);
  unsigned long ticks = intervalUs / 4;
  if (ticks > 65535) ticks = 65535;
  if (ticks < 2) ticks = 2;

  noInterrupts();
  OCR1A = ticks - 1;
  if (TCNT1 > OCR1A) TCNT1 = 0;     // avoid a full wrap when speeding up
  interrupts();

  if (!stepping) {
    digitalWrite(ENABLE_PIN, LOW);
    stepping = true;
  }
}

void setup() {
  Serial.begin(115200);

  pinMode(STEP_PIN, OUTPUT);
  pinMode(DIR_PIN, OUTPUT);
  pinMode(CAM_STEP_PIN, OUTPUT);
  pinMode(CAM_DIR_PIN, OUTPUT);
  pinMode(ENABLE_PIN, OUTPUT);
  digitalWrite(ENABLE_PIN, HIGH);
  digitalWrite(DIR_PIN, DIRECTION);
  digitalWrite(CAM_DIR_PIN, CAM_DIRECTION);

  // CKP sensor on D9 (PCINT)
  pinMode(CKP_PIN, INPUT_PULLUP);
  PCICR  |= _BV(PCIE0);
  PCMSK0 |= _BV(PCINT1);

  // CAM sensor on D3 (INT1, falling edge)
  pinMode(CAM_PIN, INPUT_PULLUP);
  EICRA |= _BV(ISC11);
  EICRA &= ~_BV(ISC10);
  EIMSK |= _BV(INT1);

  // Timer1 CTC mode, prescaler 64
  noInterrupts();
  TCCR1A = 0;
  TCCR1B = _BV(WGM12) | _BV(CS11) | _BV(CS10);
  OCR1A  = 65535;
  TCNT1  = 0;
  TIMSK1 = _BV(OCIE1A);
  interrupts();

  Serial.println(F("RPM Hall Sensor Tester (grblShield, Timer1, crank+cam 2:1, CKP+CAM sensors) ready"));
}

void loop() {
  unsigned long nowMs = millis();

  // Read pot and ramp toward target (crank RPM; cam motor follows automatically)
  if (nowMs - lastRampMs >= RAMP_MS) {
    lastRampMs = nowMs;
    targetRpm = map(analogRead(POT_PIN), 0, 1023, 0, MAX_RPM);
    if (targetRpm < MIN_RPM) targetRpm = 0;

    int prev = currentRpm;
    if (currentRpm < targetRpm)      currentRpm = min(currentRpm + RAMP_RPM_STEP, targetRpm);
    else if (currentRpm > targetRpm) currentRpm = max(currentRpm - RAMP_RPM_STEP, targetRpm);

    if (currentRpm != prev) setStepRate(currentRpm);
  }

  // Serial report
  if (nowMs - lastPrintMs >= PRINT_MS) {
    unsigned long dt = nowMs - lastPrintMs;
    lastPrintMs = nowMs;

    noInterrupts();
    unsigned long ckpSensor = ckpSensorCount;
    unsigned long camSensor = camSensorCount;
    unsigned long steps     = stepCount;
    unsigned long camSteps  = camStepCount;
    interrupts();

    unsigned long stepsDelta     = steps - lastPrintSteps;
    unsigned long camStepsDelta  = camSteps - lastPrintCamSteps;
    unsigned long ckpSensorDelta = ckpSensor - lastPrintCkpSensor;
    unsigned long camSensorDelta = camSensor - lastPrintCamSensor;
    lastPrintSteps     = steps;
    lastPrintCamSteps  = camSteps;
    lastPrintCkpSensor = ckpSensor;
    lastPrintCamSensor = camSensor;

    float stepsPerSec    = stepsDelta * 1000.0 / dt;
    float camStepsPerSec = camStepsDelta * 1000.0 / dt;
    float crankMotorRpm  = stepsPerSec * 60.0 / STEPS_PER_REV;
    float camMotorRpm    = camStepsPerSec * 60.0 / STEPS_PER_REV;
    float ckpSensorRpm   = ckpSensorDelta * 60000.0 / ((float)CKP_PULSES_PER_REV * dt);
    float camSensorRpm   = camSensorDelta * 60000.0 / ((float)CAM_PULSES_PER_REV * dt);

    Serial.print(F("Set:"));          Serial.print(currentRpm);
    Serial.print(F(" Steps:"));       Serial.print(steps);
    Serial.print(F(" SPS:"));         Serial.print(stepsPerSec, 0);
    Serial.print(F(" CrankMotor:"));  Serial.print(crankMotorRpm, 1);
    Serial.print(F(" CamMotor:"));    Serial.print(camMotorRpm, 1);
    Serial.print(F(" CKP:"));         Serial.print(ckpSensorRpm, 1);
    Serial.print(F(" CAM:"));         Serial.print(camSensorRpm, 1);
    Serial.print(F(" MotorRatio:"));  Serial.print(crankMotorRpm / (camMotorRpm > 0 ? camMotorRpm : 1), 3);
    Serial.print(F(" SensorRatio:")); Serial.println(ckpSensorRpm / (camSensorRpm > 0 ? camSensorRpm : 1), 3);
  }
}