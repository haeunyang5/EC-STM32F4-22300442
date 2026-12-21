/*----------------------------------------------------------------\
@ Embedded Controller by Young-Keun Kim - Handong Global University
Author           : Woorim-Lee
Created          : 11-08-2026
Modified         : 12-13-2026
Language/ver     : C++ in VS Code

Description      : Final Project (Traffic Light)
                   - Button -> yellow 3 s -> red 10 s -> green
                   - Follows a person with 2 ultrasonic sensors (green only)
                   - Countdown on LCD, temperature/humidity on OLED
                   - Sends G/Y/R to the RC car, receives E/N (emergency)
/----------------------------------------------------------------*/

#include "ecSTM32F4v2.h"
#include "stm32f411xe.h"
#include "ecOLED.h"
#include <stdio.h>

// Define =============================================================
// Traffic LEDs
#define RED_PIN      PB_13
#define YELLOW_PIN   PB_14
#define GREEN_PIN    PB_15

// Pedestrian button (EXTI9 -> EXTI9_5_IRQHandler)
#define PED_BUTTON_PIN    PC_9

// Servo barrier (TIM3_CH1)
#define SERVO_PIN     PC_6
#define SERVO_OPEN  1400        // barrier up   [us]
#define SERVO_CLOSE 300         // barrier down [us]

// DHT11 (temperature, humidity)
#define DHT11         PA_6
#define DHT_OK   0              // DHT11_read() returns 0 when OK

// LED colors
#define OFF 0
#define RED    1
#define GREEN  2
#define WHITE  3
#define YELLOW 4

// Ultrasonic : front, back
#define TRIG1_PIN     PA_4      // front Trig (GPIO)
#define ECHO1_PIN     PA_0      // front Echo : TIM2_CH1

#define TRIG2_PIN     PB_0      // back Trig (GPIO)
#define ECHO2_PIN     PA_1      // back Echo  : TIM2_CH2

#define SENSOR_NUM    2
#define US_PERIOD_US 20000      // TIM2 period = 20 ms

// DC Motor (L9110S)
#define MOTOR_L_PWM   PB_6      // A-IA : TIM4_CH1 (D10)
#define MOTOR_L_DIR   PC_7      // A-IB : GPIO     (D9)
#define MOTOR_R_PWM   PB_7      // B-IA : TIM4_CH2 (CN7-21)
#define MOTOR_R_DIR   PA_8      // B-IB : GPIO     (D7)

#define MOTOR_PERIOD_MS 1       // PWM period 1 ms (1 kHz)

#define MOTOR_SPEED   0.6f      // 0.0 ~ 1.0
#define MOTOR_L_GAIN  1.00f     // speed gain (slower side = 1.0)
#define MOTOR_R_GAIN  1.00f     // faster side < 1.0
#define MOTOR_L_REV   1         // 1 : motor is mounted reversed
#define MOTOR_R_REV   1

// Mode (car's view)
#define MODE_GREEN  0
#define MODE_YELLOW  1
#define MODE_RED 2

// Light time (1 tick = 100 ms)
#define YELLOW_TICKS  30        // 3 s
#define RED_TICKS     100       // 10 s (500 for 50 s)

// TIM2 : which sensor is measured now
#define TURN_FRONT   0
#define TURN_BACK    1

// Tracking
#define TRACK_FAR_CM  30.0f     // closer than this -> move to the person
#define TRACK_STOP_CM  8.0f     // closer than this -> arrived, stop
#define TRACK_GAP_CM   5.0f     // one side must be this much closer to go there

#define CMD_STOP      0
#define CMD_FWD       1
#define CMD_BACK      2

// USART (wired UART to the RC car)
#define CAR_USART    USART1
#define CAR_TX_PIN   PA_9       // traffic light TX -> RC car RX
#define CAR_RX_PIN   PA_10      // traffic light RX <- RC car TX
#define CAR_BAUD     9600

// ===================================================================

// Variables =========================================================
const char *track_msg = "STOP";    // tracking state (for debugging)

// LCD
char line1[17];
char line2[17];

// MODE
volatile uint8_t MODE;

// Ticks
volatile uint32_t env_ticks = 0;    // +1 every 100 ms, never reset (OLED timing)
volatile uint32_t ticks = 0;        // +1 every 100 ms, reset at each mode change
uint32_t uTick = 1;                 // TIM2 tick = 1 us

// TIMER 2
volatile uint8_t  turn = TURN_FRONT;

volatile uint32_t front_rise = 0;    volatile uint32_t back_rise = 0;    // rising-edge time
volatile float    front_dist = 999;  volatile float    back_dist = 999;  // distance [cm], 999 = no echo
volatile uint8_t  front_got  = 0;    volatile uint8_t  back_got  = 0;    // 1 : echo received

// USART
volatile uint8_t emergency = 0;   // 1 : emergency (green fixed, button off)
volatile uint8_t rx_char   = 0;   // last received character
volatile uint8_t rx_flag   = 0;   // 1 : new character received

// ===================================================================

// Function prototypes ===============================================
void Mode_Change();
void Lighting();
void Servo();
void LCD();
void OLED();
void Tracking();
void LED_Color(uint8_t color);
static void Trig_pulse(PinName_t pin);
static void Motor_one(PinName_t pwm, PinName_t dir, float speed, uint8_t forward);
void Motor_forward(void);
void Motor_backward(void);
void Motor_stop(void);
void BT_Send(void);

// ===================================================================

// Setup =============================================================
void setup(void){
    // Clock
    RCC_PLL_init();            // System clock: 84 MHz
    SysTick_init();

    // Pedestrian button : input, pull-down, EXTI rising edge
    GPIO_init(PED_BUTTON_PIN, INPUT);
    GPIO_pupd(PED_BUTTON_PIN, EC_PD);
    EXTI_init(PED_BUTTON_PIN, RISE, 0);

    // Traffic LEDs
    GPIO_init(RED_PIN,    OUTPUT);
    GPIO_init(YELLOW_PIN, OUTPUT);
    GPIO_init(GREEN_PIN,  OUTPUT);

    // TIM1 update interrupt every 100 ms
    TIM_UI_init(TIM1, 100);

    // Temperature, Humidity
    DHT11_init(DHT11);

    PWM_init(SERVO_PIN, 20);   // Servo PWM period 20 ms
    PWM_pulsewidth_us(SERVO_PIN, SERVO_CLOSE);

    // LCD, OLED (I2C1)
    I2C1_init();
    LCD_init();
    OLED_init();

    // USART2 : printf (Tera Term)
    USART_init(USART2, PA_2, PA_3, 9600);
    // USART1 : RC car (wired UART)
    USART_init(CAR_USART, CAR_TX_PIN, CAR_RX_PIN, CAR_BAUD);

    // USART2 : printf (Tera Term)
    USART_init(USART2, PA_2, PA_3, 9600);
    // USART1 : RC car (wired UART)
    USART_init(CAR_USART, CAR_TX_PIN, CAR_RX_PIN, CAR_BAUD);

    // USART1 pins (PA9 TX, PA10 RX) : AF7
    RCC->AHB1ENR  |=  RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER  &= ~((3UL << (9*2)) | (3UL << (10*2)));
    GPIOA->MODER  |=   (2UL << (9*2)) | (2UL << (10*2));             // alternate function
    GPIOA->AFR[1] &= ~((0xFUL << ((9-8)*4)) | (0xFUL << ((10-8)*4)));
    GPIOA->AFR[1] |=   (7UL   << ((9-8)*4)) | (7UL   << ((10-8)*4)); // AF7 = USART1
    GPIOA->PUPDR  &= ~(3UL << (10*2));
    GPIOA->PUPDR  |=  (1UL << (10*2));                               // RX pull-up

    USART1->CR1 |= USART_CR1_RXNEIE;   // RX interrupt enable
    NVIC_EnableIRQ(USART1_IRQn);       // NVIC USART1 enable

    // Ultrasonic Trig : GPIO output, LOW at start
    GPIO_init(TRIG1_PIN, OUTPUT);
    GPIO_init(TRIG2_PIN, OUTPUT);

    GPIO_write(TRIG1_PIN, LOW);
    GPIO_write(TRIG2_PIN, LOW);

    // Motor : PWM (speed) + GPIO (direction), stopped at start
    PWM_init(MOTOR_L_PWM, MOTOR_PERIOD_MS);
    PWM_init(MOTOR_R_PWM, MOTOR_PERIOD_MS);
    PWM_duty(MOTOR_L_PWM, 0);
    PWM_duty(MOTOR_R_PWM, 0);
    GPIO_init(MOTOR_L_DIR, OUTPUT);

    GPIO_write(MOTOR_L_DIR, LOW);
    GPIO_init(MOTOR_R_DIR, OUTPUT);   GPIO_write(MOTOR_R_DIR, LOW);

    // Ultrasonic Echo : TIM2 input capture
    ICAP_init(ECHO1_PIN, IC_RISE);  // TIM2_CH1
    ICAP_init(ECHO2_PIN, IC_RISE);  // TIM2_CH2

    // Capture both rising and falling edges
    TIM2->CCER |= (TIM_CCER_CC1P | TIM_CCER_CC1NP);
    TIM2->CCER |= (TIM_CCER_CC2P | TIM_CCER_CC2NP);

    ICAP_tick(ECHO1_PIN, uTick);    // 1 us tick

    TIM2->ARR = US_PERIOD_US - 1;   // update every 20 ms
    TIM2->DIER |= TIM_DIER_UIE;     // update interrupt : send Trig
}
// ===================================================================

// main loop =========================================================
int main(void){
    setup();
    while(1){
        Mode_Change();      // change mode by time / emergency
        BT_Send();          // send G/Y/R when the mode changes
        Lighting();         // traffic LEDs
        Servo();            // barrier up/down
        LCD();              // countdown
        OLED();             // temperature, humidity
        Tracking();         // follow a person (green only)
        if (rx_flag){       // print received character (debug)
        rx_flag = 0;
        printf("RX: %c  (emergency = %d)\r\n", rx_char, emergency);
    }
        Mode_Change();
    }
}
// ===================================================================


// Interrupt =========================================================
// TIM1 : time base, every 100 ms
void TIM1_UP_TIM10_IRQHandler(void){
    if(is_UIF(TIM1)){
        ticks++;
        env_ticks++;
        clear_UIF(TIM1);
    }
}

// Pedestrian button : works only in GREEN and not in emergency
void EXTI9_5_IRQHandler(void){
    if (is_pending_EXTI(PED_BUTTON_PIN)) {
        if (MODE == MODE_GREEN && !emergency){
            MODE = MODE_YELLOW;
            ticks = 0;
            LED_Color(YELLOW);
        }
        clear_pending_EXTI(PED_BUTTON_PIN);
    }
}

// USART1 RX : E = emergency on, N = emergency off
void USART1_IRQHandler(void){
    if (is_USART_RXNE(USART1)) {
        uint8_t c = USART_read(USART1);
        rx_char = c;
        rx_flag = 1;
        if      (c == 'E') emergency = 1;
        else if (c == 'N') emergency = 0;
    }
}

// TIM2 : ultrasonic
//   Update (20 ms) : send Trig to front and back in turn
//   Capture        : rising edge = start time, falling edge = distance
void TIM2_IRQHandler(void){
    if (TIM2 -> SR & TIM_SR_UIF){               // 20 ms passed
        if (turn == TURN_FRONT){
            if (front_got == 0) front_dist = 999;   // no echo -> far away
            turn = TURN_BACK;
            back_got = 0;
            Trig_pulse(TRIG2_PIN);
        }
        else {
            if(back_got == 0) back_dist = 999;
            turn = TURN_FRONT;
            front_got = 0;
            Trig_pulse(TRIG1_PIN);
        }
        TIM2 -> SR &= ~TIM_SR_UIF;
    }

    // Front echo (CH1) : reading CCR1 clears the flag
    if(TIM2->SR & TIM_SR_CC1IF){
        uint32_t now = TIM2 -> CCR1;

        if(GPIO_read(ECHO1_PIN)) front_rise = now;      // rising edge
        else if(now > front_rise) {                     // falling edge
            front_dist = (now - front_rise) / 58.0f;    // [cm] = pulse [us] / 58
            front_got = 1;
        }
    }

    // Back echo (CH2)
    if (TIM2->SR & TIM_SR_CC2IF){
        uint32_t now = TIM2 -> CCR2;

        if(GPIO_read(ECHO2_PIN)) back_rise = now;
        else if(now > back_rise){
            back_dist = (now - back_rise) / 58.0f;
            back_got = 1;
        }
    }
}

// Function ==========================================================
// Mode change : YELLOW -> RED -> GREEN by time, emergency -> GREEN
void Mode_Change(void){
    if (emergency) {                    // emergency : keep GREEN
        if (MODE != MODE_GREEN) {
            MODE  = MODE_GREEN;
            ticks = 0;
        }
        return;
    }

    if(MODE == MODE_YELLOW){
        if (ticks >= YELLOW_TICKS){     // 3 s
            MODE = MODE_RED;
            ticks = 0;
        }
    }
    else if (MODE == MODE_RED){
        if (ticks >= RED_TICKS){        // 10 s
            MODE = MODE_GREEN;
            ticks = 0;
        }
    }
}

// Traffic LEDs : yellow blinks every 0.5 s
void Lighting(void){
    if (MODE == MODE_GREEN) LED_Color(GREEN);
    else if (MODE == MODE_RED) LED_Color(RED);
    else if (MODE == MODE_YELLOW) {
        if((ticks / 5) % 2 == 0) LED_Color(YELLOW);
        else LED_Color(OFF);
    }
}

// Turn on one LED color (others off)
void LED_Color(uint8_t color){
    GPIO_write(RED_PIN, LOW);
    GPIO_write(GREEN_PIN, LOW);
    GPIO_write(YELLOW_PIN, LOW);

    switch (color){
    case RED:
        GPIO_write(RED_PIN, HIGH);
        break;
    case GREEN:
        GPIO_write(GREEN_PIN, HIGH);
        break;
    case YELLOW:
        GPIO_write(YELLOW_PIN, HIGH);
        break;
    case OFF:
        break;
    }
}

// Barrier : up in RED (people cross), down in GREEN (block people)
void Servo(){
    if (MODE == MODE_RED) PWM_pulsewidth_us(SERVO_PIN, SERVO_OPEN);
    else if (MODE == MODE_GREEN) PWM_pulsewidth_us(SERVO_PIN, SERVO_CLOSE);
}

// LCD : countdown in YELLOW/RED, "GO" in GREEN
//       update only when the mode or second changes
void LCD(void){
    static uint8_t prev_mode = 0xFF;
    static int     prev_sec  = -1;
    int  sec = -1;

    if      (MODE == MODE_YELLOW) sec = (YELLOW_TICKS  - (int)ticks + 9) / 10;   // round up
    else if (MODE == MODE_RED)    sec = (RED_TICKS - (int)ticks + 9) / 10;
    if (MODE != MODE_GREEN && sec < 0) sec = 0;

    if (MODE == prev_mode && sec == prev_sec) return;
    prev_mode = MODE;
    prev_sec  = sec;

    if (MODE == MODE_GREEN) {
        sprintf(line1, "GREEN           ");
        sprintf(line2, "GO              ");
    } else {
        sprintf(line1, "%-16s", (MODE == MODE_YELLOW) ? "YELLOW" : "RED");
        sprintf(line2, "REMAIN: %2d s    ", sec);
    }
    LCD_setCursor(0, 0);
    LCD_print(line1);
    LCD_setCursor(0, 1);
    LCD_print(line2);
}

// OLED : temperature, humidity every 2 s
void OLED(void){
    static uint32_t last  = 0;
    static uint8_t  first = 1;
    char buf[12];

    if (!first && (env_ticks - last) < 20) return;   // every 2 s (20 ticks)
    first = 0;
    last  = env_ticks;

    if (DHT11_read() == DHT_OK) {                     // show only when the read is OK
        OLED_clear();
        sprintf(buf, "TEMP %dC", DHT11_temperature());
        OLED_print(0, 8, buf, 2);
        sprintf(buf, "HUMI %d%%", DHT11_humidity());
        OLED_print(0, 40, buf, 2);
        OLED_update();
    }
}

// Tracking : move to the closer person (GREEN only), stop at 8 cm
void Tracking(void){
    if (MODE != MODE_GREEN) {
        Motor_stop();
        track_msg = "STOP(not green)";
        return;
    }

    uint8_t f_seen = (front_dist <= TRACK_FAR_CM);
    uint8_t b_seen = (back_dist  <= TRACK_FAR_CM);

    // Choose a direction
    uint8_t go_front = 0, go_back = 0;
    if (f_seen && b_seen) {                                      // both sides : go to the closer one
        if      (front_dist + TRACK_GAP_CM < back_dist)  go_front = 1;
        else if (back_dist  + TRACK_GAP_CM < front_dist) go_back  = 1;
    }
    else if (f_seen) go_front = 1;
    else if (b_seen) go_back  = 1;

    // Move until TRACK_STOP_CM
    if      (go_front && front_dist > TRACK_STOP_CM) { Motor_forward();  track_msg = "FORWARD";  }
    else if (go_back  && back_dist  > TRACK_STOP_CM) { Motor_backward(); track_msg = "BACKWARD"; }
    else                                             { Motor_stop();     track_msg = "STOP";     }
}

// Send the light color to the RC car only when the mode changes
void BT_Send(void){
    static uint8_t last_sent = 0xFF;
    if (MODE == last_sent) return;
    last_sent = MODE;

    uint8_t ch;
    if      (MODE == MODE_GREEN)  ch = 'G';
    else if (MODE == MODE_YELLOW) ch = 'Y';
    else                          ch = 'R';

    USART_write(USART1, &ch, 1);         // one character to the RC car
    printf("BT send: %c\r\n", ch);       // debug (Tera Term)
}

// Motor
// L9110S : speed and direction from the voltage difference of IA (PWM) and IB (DIR)
//   forward  : IB = LOW,  IA = duty
//   backward : IB = HIGH, IA = 1 - duty
static void Motor_one(PinName_t pwm, PinName_t dir, float speed, uint8_t forward){
    if (forward) { GPIO_write(dir, LOW);  PWM_duty(pwm, speed); }
    else         { GPIO_write(dir, HIGH); PWM_duty(pwm, 1.0f - speed); }
}

void Motor_forward(void){
    Motor_one(MOTOR_L_PWM, MOTOR_L_DIR, MOTOR_SPEED * MOTOR_L_GAIN, !MOTOR_L_REV);
    Motor_one(MOTOR_R_PWM, MOTOR_R_DIR, MOTOR_SPEED * MOTOR_R_GAIN, !MOTOR_R_REV);
}

void Motor_backward(void){
    Motor_one(MOTOR_L_PWM, MOTOR_L_DIR, MOTOR_SPEED * MOTOR_L_GAIN,  MOTOR_L_REV);
    Motor_one(MOTOR_R_PWM, MOTOR_R_DIR, MOTOR_SPEED * MOTOR_R_GAIN,  MOTOR_R_REV);
}

void Motor_stop(void){
    GPIO_write(MOTOR_L_DIR, LOW);  PWM_duty(MOTOR_L_PWM, 0);
    GPIO_write(MOTOR_R_DIR, LOW);  PWM_duty(MOTOR_R_PWM, 0);
}

// Ultrasonic Trig : 10 us HIGH pulse (timed with TIM2 counter, 1 us tick)
static void Trig_pulse(PinName_t pin){
    GPIO_write(pin, HIGH);
    uint32_t start = TIM2->CNT;
    while ((TIM2->CNT - start) < 10);    // wait 10 us
    GPIO_write(pin, LOW);
}

// ===================================================================