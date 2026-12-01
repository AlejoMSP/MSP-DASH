// RPM Hall Sensor Tester - grblShield v5, Timer1 stepping
// Arduino Uno + grblShield v5, motor on X axis
// Pot on A0 sets RPM. Hall sensor on D9. Serial 115200.

// ---- Settings ----
const int  MOTOR_STEPS     = 200;   // 1.8 deg stepper
const int  MICROSTEPS      = 1;     // MS0 and MS1 off = full step
const long STEPS_PER_REV   = (long)MOTOR_STEPS * MICROSTEPS;
const int  MAX_RPM         = 400;
const int  MIN_RPM         = 5;     // pot below this = motor stopped
const int  RAMP_RPM_STEP   = 3;     // RPM change per ramp tick
const int  RAMP_MS         = 20;    // 3 RPM / 20 ms = 150 RPM/s
const int  PULSES_PER_REV  = 1;     // magnets passing the hall sensor per rev
const bool DIRECTION       = HIGH;  // flip to LOW to reverse
const unsigned long PRINT_MS = 250;

// ---- grblShield pins ----
const int STEP_PIN   = 2;   // X step (PD2)
const int DIR_PIN    = 5;   // X dir
const int ENABLE_PIN = 8;   // LOW = enabled
const int POT_PIN    = A0;
const int HALL_PIN   = 9;   // PB1, pin change interrupt

// ---- State ----
volatile unsigned long hallCount = 0;
volatile unsigned long stepCount = 0;
volatile bool stepping = false;

int  targetRpm  = 0;
int  currentRpm = 0;

unsigned long lastRampMs     = 0;
unsigned long lastPrintMs    = 0;
unsigned long lastPrintSteps = 0;
unsigned long lastPrintHall  = 0;

// Timer1 fires once per step
ISR(TIMER1_COMPA_vect) {
  if (!stepping) return;
  PORTD |= _BV(PD2);
  __builtin_avr_delay_cycles(48);   // 3 us pulse
  PORTD &= ~_BV(PD2);
  stepCount++;
}

// Count falling edges on D9
ISR(PCINT0_vect) {
  if (!(PINB & _BV(PB1))) hallCount++;
}

void setStepRate(int rpm) {
  if (rpm <= 0) {
    stepping = false;
    digitalWrite(ENABLE_PIN, HIGH);   // cut coil current when stopped
    return;
  }
  // Timer1 at prescaler 64 = 4 us per tick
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
  pinMode(ENABLE_PIN, OUTPUT);
  digitalWrite(ENABLE_PIN, HIGH);
  digitalWrite(DIR_PIN, DIRECTION);

  pinMode(HALL_PIN, INPUT_PULLUP);
  PCICR  |= _BV(PCIE0);
  PCMSK0 |= _BV(PCINT1);

  // Timer1 CTC mode, prescaler 64
  noInterrupts();
  TCCR1A = 0;
  TCCR1B = _BV(WGM12) | _BV(CS11) | _BV(CS10);
  OCR1A  = 65535;
  TCNT1  = 0;
  TIMSK1 = _BV(OCIE1A);
  interrupts();

  Serial.println(F("RPM Hall Sensor Tester (grblShield, Timer1) ready"));
}

void loop() {
  unsigned long nowMs = millis();

  // Read pot and ramp toward target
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
    unsigned long hall  = hallCount;
    unsigned long steps = stepCount;
    interrupts();

    unsigned long stepsDelta = steps - lastPrintSteps;
    unsigned long hallDelta  = hall - lastPrintHall;
    lastPrintSteps = steps;
    lastPrintHall  = hall;

    float stepsPerSec = stepsDelta * 1000.0 / dt;
    float motorRpm    = stepsPerSec * 60.0 / STEPS_PER_REV;
    float hallRpm     = hallDelta * 60000.0 / ((float)PULSES_PER_REV * dt);

    Serial.print(F("Set:"));    Serial.print(currentRpm);
    Serial.print(F(" Steps:")); Serial.print(steps);
    Serial.print(F(" SPS:"));   Serial.print(stepsPerSec, 0);
    Serial.print(F(" Motor:")); Serial.print(motorRpm, 1);
    Serial.print(F(" Hall:"));  Serial.println(hallRpm, 1);
  }
}