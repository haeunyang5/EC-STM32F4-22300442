/*------------------------------------------------------------------------------------\
@ Embedded Controller by Young-Keun Kim - Handong Global University
Author/Partner   : Haeun Yang / Woorim Lee
Created          : 11-09-2026
Modified         : 12-07-2026
Language/ver     : C++ in VS Code

Description      : Final Projeect
                   RC car with a smart lighting system, and a traffic light
/------------------------------------------------------------------------------------*/

#include "ecSTM32F4v2.h"

//==================================================================
// Pin Map
//==================================================================
// [ Timer ]
//  TIM1 : RC car motor PWM (CH1, CH3) + Siren PWM (CH2)       -> 1 ms
//  TIM2 : JADC trigger (IR_L, IR_R, BPM, SOUND)               -> 10 ms
//  TIM3 : Ultrasonic ECHO1 (CH1/CH2), ECHO2 (CH3/CH4) capture -> 10 us tick
//  TIM4 : Ultrasonic TRIG (shared)                            -> 50 ms
//
// [ USART ]
//  USART2 : PC (Tera Term via USB) - commands     PA_2 / PA_3
//  USART6 : Bluetooth (laptop Tera Term) - commands PC_6 / PC_7

// Analog sensors (JADC)
#define IR_L             PA_1     // A1,  ADC IN1  -> JDR1 (Tracking Left)
#define IR_R             PA_4     // A2,  ADC IN4  -> JDR2 (Tracking Right)
#define BPM_SEN          PC_1     // A4,  ADC IN11 -> JDR3 (Heart rate)
//  Sound sensor (SOUNDSM-II) : DO -> not used, + -> 3.3V, G -> GND, AO -> PA_0
#define SOUND            PA_0     // A0,  ADC IN0  -> JDR4 (Sound sensor AO)

// Ultrasonic x2 : shared TRIG, ECHO on TIM3
#define TRIG             PB_9     // D14, TIM4_CH4 (both sensors)
#define ECHO1            PA_6     // D12, TIM3_CH1 -> IC1 rise / IC2 fall
#define ECHO2            PB_0     // A3,  TIM3_CH3 -> IC3 rise / IC4 fall

// RGB LED x2 (Common Anode 5V : LOW = ON, HIGH = OFF, open-drain)
//  LED1, LED2 share the same pins -> always the same color
//  Each LED uses its own 330 ohm resistor array (R1~R3)
//    PB_13 -> array1 R1 -> LED1 R,   PB_13 -> array2 R1 -> LED2 R
//    PB_14 -> array1 R2 -> LED1 G,   PB_14 -> array2 R2 -> LED2 G
//    PB_15 -> array1 R3 -> LED1 B,   PB_15 -> array2 R3 -> LED2 B
//    5V    -> LED1 +,  LED2 +
#define LED_RED          PB_13    // CN10-30, 330 ohm -> R
#define LED_GREEN        PB_14    // CN10-28, 330 ohm -> G
#define LED_BLUE         PB_15    // CN10-26, 330 ohm -> B

// Siren : DC motor PWM, and the two direction pins
#define SIREN_SPEED      PA_9     // D8,  TIM1_CH2
#define SIREN_DIR_A      PB_10    // D6
#define SIREN_DIR_B      PC_12    // CN7-3

// RC Car Motor (L298N)
#define R_IN_A           PA_5     // D13, L298N IN1
#define R_IN_B           PA_7     // D11, L298N IN2
#define R_EN             PA_8     // D7,  L298N ENA, TIM1_CH1
#define L_IN_A           PB_7     // CN7-21, L298N IN3
#define L_IN_B           PB_5     // D4,  L298N IN4
#define L_EN             PA_10    // D2,  L298N ENB, TIM1_CH3

// Bluetooth : USART6 (commands from laptop / traffic light)
#define BT_TX            PC_6     // CN10-4, STM32 TX -> BT RXD
#define BT_RX            PC_7     // D9,     STM32 RX <- BT TXD

//==================================================================
// Constants
//==================================================================
// RC Car Direction 
#define FORWARD          01
#define BACKWARD         10
#define BREAK            11

#define SPMID            50
#define SPHIGH           100

// Thresholds ( MODIFY!! )
#define IR_THRESHOLD     2000     // (white 250 + black 3900) / 2

// Tracking speed ( MODIFY!! )
#define TRACK_FAST       0.5f     // outer wheel
#define TRACK_SLOW       0.2f     // inner wheel

// Ultrasonic detection distance [cm] ( MODIFY!! )
#define OBSTACLE_CM      20.0f    // Front : sudden person / object -> stop, red alarm
#define SIDE_CM          30.0f    // Side  : vehicle beside -> LED dimmer
#define SIDE_HOLD_MS     10000    // Side  : keep dimmer for 10 s after the vehicle is detected

// LED brightness level (0 ~ LED_LEVEL_MAX = 20) ( MODIFY!! )
#define LED_DEFAULT      10       // default white light : 50 %
#define LED_DIM          6        // side vehicle detected : a little dimmer (30 %)

// Bluetooth sign to traffic light ( MODIFY!! : match with traffic light code )
#define SIGN_RED         'E'

// Bluetooth sign from traffic light ( MODIFY!! : match with traffic light code )
#define SIGN_RX_RED      'R'      // red light   -> stop
#define SIGN_RX_GREEN    'G'      // green light -> go again

// Bluetooth driving commands (lowercase, 'R' is reserved for the red light)
#define CMD_TRACK        't'      // tracking mode
#define CMD_FORWARD      'f'      // manual : forward
#define CMD_BACKWARD     'b'      // manual : backward
#define CMD_LEFT         'l'      // manual : turn left
#define CMD_RIGHT        'r'      // manual : turn right
#define CMD_STOP         's'      // manual : stop

// Sound detection ( MODIFY!! )
#define SOUND_THRESHOLD  25       // amplitude (max - min) above this = loud
#define SOUND_WINDOW     20       // 20 samples x 10 ms = 200 ms window
#define SOUND_HOLD_MS    10000    // color show lasts 10 s
#define SOUND_STEP_MS    2000     // each color 2 s
#define SOUND_LEVEL      LED_LEVEL_MAX   // brightness during color show

// Red alarm timing (front obstacle)
#define RED_BLINK_MS     1000     // red LED toggles every 1 s
#define RED_HOLD_MS      5000     // after 5 s, back to the previous lighting
//==================================================================
// Variables
//==================================================================
typedef enum {
	STOP, TRACKING, DEFENSE, LIGHTING 
} StateMode; 

volatile uint8_t  mode        = STOP ;
volatile uint8_t  btCmd       = 0 ;
volatile uint8_t  newCmd      = 0 ;
volatile uint8_t  redSignal   = 0 ;      // 1 : RED light -> STOP

// Bluetooth (USART6)
volatile uint8_t BT_Data = 0 ;           // last received character
volatile uint8_t bt_flag = 0 ;           // 1 : new data received from Bluetooth
uint8_t  drive_cmd        = CMD_STOP ;   // manual driving command (f / b / l / r / s)

// LED brightness (software PWM on TIM5)
#define LED_LEVEL_MAX    20                  // 20 steps x 100 us = 2 ms (500 Hz)
volatile uint8_t led_r = 0, led_g = 0, led_b = 0 ;   // 1 : color ON
volatile uint8_t led_level = LED_LEVEL_MAX ;         // brightness 0 ~ 20
volatile uint8_t led_cnt   = 0 ;

// Ultrasonic detection state
uint8_t front_detected = 0 ;             // 1 : obstacle in front (red sign already sent)

// Red alarm (blink 1 s, hold 5 s)
volatile uint32_t ms_tick  = 0 ;         // [ms] counted in TIM5_IRQHandler
uint8_t  ms_div            = 0 ;         // 10 x 100 us = 1 ms
uint8_t  red_alarm         = 0 ;         // 1 : red alarm running
uint32_t red_start         = 0 ;         // ms_tick when alarm started
uint8_t  saved_r = 0, saved_g = 0, saved_b = 0, saved_level = LED_LEVEL_MAX ;  // lighting before alarm

// JADC (seqCHn order : IR_L, IR_R, BPM, SOUND)
PinName_t seqCHn[4] = {IR_L, IR_R, BPM_SEN, SOUND} ;
volatile uint32_t irL_Val     = 0 ;      // JDR1 (Tracking Left)
volatile uint32_t irR_Val     = 0 ;      // JDR2 (Tracking Right)
volatile uint32_t bpmVal      = 0 ;      // JDR3 (Heart rate sensor raw)
volatile uint32_t soundVal    = 0 ;      // JDR4 (Sound sensor raw)

// Sound detection
uint32_t snd_max = 0, snd_min = 4095 ;   // max / min in the current window
uint8_t  snd_cnt          = 0 ;          // samples in the current window
volatile uint32_t snd_amp = 0 ;          // loudness = max - min of the last window
uint8_t  sound_alarm      = 0 ;          // 1 : color show running
uint32_t sound_start      = 0 ;          // ms_tick when color show started
uint8_t  side_detected    = 0 ;          // 1 : dimming active (vehicle beside or within 10 s)
uint32_t side_last        = 0 ;          // ms_tick when the side vehicle was last seen
uint8_t  side_seen        = 0 ;          // 1 : side vehicle has been seen at least once

// Ultrasonic (TIM3 input capture)
uint32_t uTick               = 10 ;      // [us] per tick, same as ICAP_tick()
uint32_t timer_arr           = 65536 ;   // ticks per counter wrap (ARR+1)

// ECHO1 : IC1 rise / IC2 fall
volatile uint32_t ovf_cnt1   = 0 ;       // overflows during ECHO1 pulse
volatile uint32_t cap_prev1  = 0 ;       // CCR1 at rising edge
volatile uint32_t cap_curr1  = 0 ;       // CCR2 at falling edge
volatile float    timeInterval1 = 0.0f ; // [us]
volatile float    distance1  = 0.0f ;    // [cm]

// ECHO2 : IC3 rise / IC4 fall
volatile uint32_t ovf_cnt2   = 0 ;
volatile uint32_t cap_prev2  = 0 ;
volatile uint32_t cap_curr2  = 0 ;
volatile float    timeInterval2 = 0.0f ;
volatile float    distance2  = 0.0f ;

//==================================================================
// Functions 
//==================================================================
void setup(void) ;

// Modes
void Stop(void) ;
void Forward(void) ;
void Backward(void) ;
void Right(void) ;
void Left(void) ;
void Tracking(void) ;
void Track_move(float speedL, float speedR) ;


// LED
void LED_set(int r, int g, int b) ;
void LED_allOFF(void) ;
void LED_bright(uint8_t level) ;

// Ultrasonic
void Front_check(void) ;
void Side_check(void) ;

// Lighting
void Light_default(void) ;

// Sound
void Sound_check(void) ;
void Sound_light(void) ;

// Initialization 
void setup(void) {  

    // System Clock
    RCC_PLL_init() ;
    SysTick_init() ;

    // USART2 : PC (Tera Term via USB) - command input
    USART2_init() ;                                  // TX: PA_2, RX: PA_3
    // USART6 : Bluetooth (laptop Tera Term) - command input
    USART_init(USART6, BT_TX, BT_RX, BAUD_9600) ;    // TX: PC_6, RX: PC_7

    // LED x2 (Common Anode 5V : LOW = ON, open-drain)
    GPIO_init(LED_RED, OUTPUT) ;
    GPIO_init(LED_GREEN, OUTPUT) ;
    GPIO_init(LED_BLUE, OUTPUT) ;
    GPIO_otype(LED_RED, 1) ;                         // open-drain (check value in ecGPIO2.h)
    GPIO_otype(LED_GREEN, 1) ;
    GPIO_otype(LED_BLUE, 1) ;
    LED_allOFF() ;

    // LED brightness : TIM5 update interrupt every 100 us
    TIM_UI_init(TIM5, 1) ;
    TIM_period_us(TIM5, 100) ;

    // Ultrasonic TRIG (shared by both sensors) : 50 ms period, 10 us pulse
    PWM_init(TRIG, 50) ; 
    PWM_duty(TRIG, 0.0002f) ;                        // 50 ms x 0.0002 = 10 us

    // Ultrasonic ECHO1 : TIM3_CH1 (TI1 -> IC1 rise, IC2 fall)
    ICAP_init(ECHO1, IC_RISE) ; 
    ICAP_ICn_init(ECHO1, IC_FALL, IC_2) ;
    ICAP_tick(ECHO1, 10) ;                           // 10 us tick

    // Ultrasonic ECHO2 : TIM3_CH3 (TI3 -> IC3 rise, IC4 fall)
    //  Library ICAP functions did not work for IC3/IC4 -> set registers directly
    //  (TIM3 clock, tick, ARR are already set by ECHO1 above)
    GPIOB->MODER  &= ~(3UL << (0*2)) ;               // PB0 : alternate function
    GPIOB->MODER  |=  (2UL << (0*2)) ;
    GPIOB->AFR[0] &= ~(0xFUL << (0*4)) ;             // PB0 : AF2 (TIM3_CH3)
    GPIOB->AFR[0] |=  (2UL   << (0*4)) ;

    TIM3->CCER  &= ~(TIM_CCER_CC3E | TIM_CCER_CC4E) ;    // disable before setting
    TIM3->CCMR2 &= ~(TIM_CCMR2_CC3S | TIM_CCMR2_CC4S) ;
    TIM3->CCMR2 |=  (1UL << TIM_CCMR2_CC3S_Pos) ;        // IC3 <- TI3
    TIM3->CCMR2 |=  (2UL << TIM_CCMR2_CC4S_Pos) ;        // IC4 <- TI3

    TIM3->CCER  &= ~(TIM_CCER_CC3P | TIM_CCER_CC3NP) ;   // IC3 : rising
    TIM3->CCER  &= ~(TIM_CCER_CC4NP) ;
    TIM3->CCER  |=  TIM_CCER_CC4P ;                      // IC4 : falling
    TIM3->CCER  |=  (TIM_CCER_CC3E | TIM_CCER_CC4E) ;    // enable capture

    TIM3->DIER  |=  (TIM_DIER_CC3IE | TIM_DIER_CC4IE) ;  // enable interrupt

    // Siren : DC motor
    GPIO_init(SIREN_DIR_A, OUTPUT) ;
    GPIO_init(SIREN_DIR_B, OUTPUT) ;
    GPIO_write(SIREN_DIR_A, HIGH) ;
    GPIO_write(SIREN_DIR_B, LOW) ;

    PWM_init(SIREN_SPEED, 1) ;                       // TIM1_CH2, 1 ms
    PWM_duty(SIREN_SPEED, 0.0f) ;  

    // JADC (IR_L, IR_R, BPM, SOUND) : TIM2 trigger 10 ms
    JADC_init(IR_L) ;
    JADC_init(IR_R) ;
    JADC_init(BPM_SEN) ;
    JADC_init(SOUND) ;
    JADC_sequence(seqCHn, 4) ;
    JADC_trigger_init(TIM2, 10, RISE) ;

    // RC car : direction (GPIO) + speed (TIM1 PWM)
    GPIO_init(R_IN_A, OUTPUT) ;
    GPIO_init(R_IN_B, OUTPUT) ;
    GPIO_init(L_IN_A, OUTPUT) ;
    GPIO_init(L_IN_B, OUTPUT) ;
    PWM_init(R_EN, 1) ;                              // TIM1_CH1, 1 ms
    PWM_init(L_EN, 1) ;                              // TIM1_CH3, 1 ms

    // USART6 pins (PC6 TX, PC7 RX) : library did not set them -> set LAST
    RCC->AHB1ENR  |=  RCC_AHB1ENR_GPIOCEN ;                  // GPIOC clock
    GPIOC->MODER  &= ~((3UL << (6*2)) | (3UL << (7*2))) ;
    GPIOC->MODER  |=   (2UL << (6*2)) | (2UL << (7*2)) ;     // alternate function
    GPIOC->AFR[0] &= ~((0xFUL << (6*4)) | (0xFUL << (7*4))) ;
    GPIOC->AFR[0] |=   (8UL   << (6*4)) | (8UL   << (7*4)) ; // AF8 = USART6
    GPIOC->PUPDR  &= ~(3UL << (7*2)) ;
    GPIOC->PUPDR  |=  (1UL << (7*2)) ;                       // PC7 (RX) : pull-up
    NVIC_EnableIRQ(USART6_IRQn) ;                            // USART6 interrupt ON


    Stop() ;
}

//==================================================================
// Main
//==================================================================
int main(void){
    setup() ;
    while(1){

        // 0. Bluetooth command
        //    t             -> tracking mode
        //    f, b, l, r, s -> manual mode (forward, backward, left, right, stop)
        //    R / G         -> traffic light : red (stop) / green (go)
        if (bt_flag){
            bt_flag = 0 ;
            uint8_t c = BT_Data ;

            if      (c == SIGN_RX_RED)   redSignal = 1 ;
            else if (c == SIGN_RX_GREEN) redSignal = 0 ;
            else if (c == CMD_TRACK || c == 'T') mode = TRACKING ;
            else if (c == CMD_FORWARD  || c == 'F' || c == CMD_BACKWARD || c == 'B' ||
                     c == CMD_LEFT     || c == 'L' || c == CMD_RIGHT    ||
                     c == CMD_STOP     || c == 'S'){
                mode      = STOP ;                           // manual mode
                drive_cmd = c | 0x20 ;                       // to lowercase
            }
        }

        // 1. Front ultrasonic : sudden obstacle -> stop, red LED blink, red sign
        //    (highest priority : while red alarm is running, LED is not touched below)
        Front_check() ;

        // Driving
        if (front_detected || redSignal){
            Stop() ;                                         // obstacle or red light : always stop
        }
        else if (mode == TRACKING){
            Tracking() ;                                     // tracking mode
        }
        else {
            // Manual mode : f / b / l / r / s
            if      (drive_cmd == CMD_FORWARD)  Forward() ;
            else if (drive_cmd == CMD_BACKWARD) Backward() ;
            else if (drive_cmd == CMD_RIGHT)    Right() ;
            else if (drive_cmd == CMD_LEFT)     Left() ;
            else                                Stop() ;
        }

        // Sound : loud sound and no car in front -> start 10 s color show
        Sound_check() ;

        // Lighting priority : red alarm > side vehicle > sound > default
        if (!red_alarm){
            // 2. Default lighting : white LED, 50 %
            Light_default() ;

            // 3. Side ultrasonic : vehicle beside -> LED a little dimmer
            Side_check() ;

            // 4. Sound : color show (only when no side vehicle)
            if (!side_detected && sound_alarm) Sound_light() ;
        }
    }
}

//==================================================================
//  ADC Interrupt Service Routines
//==================================================================
void ADC_IRQHandler(void){
    if (is_ADC_OVR()){
        clear_ADC_OVR() ;
    }
    if (is_ADC_JEOC()){
        irL_Val  = ADC1->JDR1 ;     // IR_L
        irR_Val  = ADC1->JDR2 ;     // IR_R
        bpmVal   = ADC1->JDR3 ;     // BPM
        soundVal = ADC1->JDR4 ;     // SOUND

        // Sound loudness : max - min over SOUND_WINDOW samples
        if (soundVal > snd_max) snd_max = soundVal ;
        if (soundVal < snd_min) snd_min = soundVal ;
        if (++snd_cnt >= SOUND_WINDOW){
            snd_amp = snd_max - snd_min ;
            snd_max = 0 ;  snd_min = 4095 ;  snd_cnt = 0 ;
        }
        clear_ADC_JEOC() ;
    }
}

//==================================================================
//  UART Interrupt Service Routines
//==================================================================
void USART2_IRQHandler(void){            // PC (Tera Term) : same commands as Bluetooth
    if (is_USART2_RXNE()){
        uint8_t rx = USART2_read() ;
        USART_write(USART6, &rx, 1) ;        // forward key to traffic light (e.g. 'E')
        USART2_write(&rx, 1) ;               // echo : show typed key on PC (COM5)
        if (rx != '\r' && rx != '\n'){
            BT_Data = rx ;                   // handled the same way as Bluetooth input
            bt_flag = 1 ;
        }
    }
}

void USART6_IRQHandler(void){            // traffic light (wired)
    if (is_USART_RXNE(USART6)){
        uint8_t rx = USART_read(USART6) ;
        USART2_write(&rx, 1) ;               // monitor : show traffic light data on PC (COM5)
        if (rx != '\r' && rx != '\n'){
            BT_Data = rx ;
            bt_flag = 1 ;
        }
    }
}

//==================================================================
//  Input Capture Interrupt Service Routine : ECHO1, ECHO2 pulses
//==================================================================
void TIM3_IRQHandler(void){
    // Counter overflow : count for both sensors
    if (is_UIF(TIM3)){
        ovf_cnt1++ ;
        ovf_cnt2++ ;
        clear_UIF(TIM3) ;
    }

    //----------------------- ECHO1 (TI1) -----------------------
    // Rising edge captured on IC1
    if (is_CCIF(TIM3, IC_1)){
        cap_prev1 = ICAP_read(ECHO1, IC_1) ;
        ovf_cnt1  = 0 ;
        clear_CCIF(TIM3, IC_1) ;
    }

    // Falling edge captured on IC2
    if (is_CCIF(TIM3, IC_2)){
        cap_curr1 = ICAP_read(ECHO1, IC_2) ;

        uint32_t counts1 = (cap_curr1 - cap_prev1) + (ovf_cnt1 * timer_arr) ;
        timeInterval1 = counts1 * uTick ;                 // [us]
        distance1     = timeInterval1 * 0.034f / 2.0f ;   // [cm]

        clear_CCIF(TIM3, IC_2) ;
    }

    //----------------------- ECHO2 (TI3) -----------------------
    // Rising edge captured on IC3
    if (TIM3->SR & TIM_SR_CC3IF){
        cap_prev2 = TIM3->CCR3 ;                    // reading CCR3 also clears CC3IF
        ovf_cnt2  = 0 ;
        TIM3->SR &= ~TIM_SR_CC3IF ;
    }

    // Falling edge captured on IC4
    if (TIM3->SR & TIM_SR_CC4IF){
        cap_curr2 = TIM3->CCR4 ;

        uint32_t counts2 = (cap_curr2 - cap_prev2) + (ovf_cnt2 * timer_arr) ;
        timeInterval2 = counts2 * uTick ;                 // [us]
        distance2     = timeInterval2 * 0.034f / 2.0f ;   // [cm]

        TIM3->SR &= ~TIM_SR_CC4IF ;
    }
}

//==================================================================
//  LED software PWM : TIM5 every 100 us
//==================================================================
void TIM5_IRQHandler(void){
    if (is_UIF(TIM5)){
        // 1 ms time base for red alarm
        if (++ms_div >= 10){ ms_div = 0 ; ms_tick++ ; }

        led_cnt++ ;
        if (led_cnt >= LED_LEVEL_MAX) led_cnt = 0 ;

        uint8_t on = (led_cnt < led_level) ;

        // Common Anode : LOW = ON
        GPIO_write(LED_RED,   !(led_r && on)) ;
        GPIO_write(LED_GREEN, !(led_g && on)) ;
        GPIO_write(LED_BLUE,  !(led_b && on)) ;

        clear_UIF(TIM5) ;
    }
}

//==================================================================
//  Fucntions
//==================================================================
void Forward(void){
    PWM_duty(R_EN, 1.0f) ;          // TIM3->CCR1 = 65000
    PWM_duty(L_EN, 1.0f) ;          // TIM4->CCR1 = 65000

    GPIO_write(R_IN_B, LOW) ;       // PA_7 = 0  (IN2)
    GPIO_write(R_IN_A, HIGH) ;      // PA_5 = 1  (IN1)

    GPIO_write(L_IN_A, LOW) ;       // PB_7 = 0  (IN3)
    GPIO_write(L_IN_B, HIGH) ;      // PB_5 = 1  (IN4)
}

void Backward(void){
    PWM_duty(R_EN, 1.0f) ;          // TIM3->CCR1 = 65000
    PWM_duty(L_EN, 1.0f) ;          // TIM4->CCR1 = 65000

    GPIO_write(R_IN_B, HIGH) ;       // PA_7 = 0  (IN2)
    GPIO_write(R_IN_A, LOW) ;      // PA_5 = 1  (IN1)

    GPIO_write(L_IN_A, HIGH) ;       // PB_7 = 0  (IN3)
    GPIO_write(L_IN_B, LOW) ;      // PB_5 = 1  (IN4)
}

void Left(void){
    PWM_duty(R_EN, 0.5f) ;          // Half value of Forward and Backward
    PWM_duty(L_EN, 0.5f) ;          // Half value of Forward and Backward

    GPIO_write(R_IN_B, LOW) ;       // PA_7 = 0  (IN2)
    GPIO_write(R_IN_A, HIGH) ;      // PA_5 = 1  (IN1)

    GPIO_write(L_IN_A, HIGH) ;       // PB_7 = 0  (IN3)
    GPIO_write(L_IN_B, LOW) ;      // PB_5 = 1  (IN4)
}

void Right(void){
    PWM_duty(R_EN, 0.5f) ;          // Half value of Forward and Backward
    PWM_duty(L_EN, 0.5f) ;          // Half value of Forward and Backward

    GPIO_write(R_IN_B, HIGH) ;       // PA_7 = 0  (IN2)
    GPIO_write(R_IN_A, LOW) ;      // PA_5 = 1  (IN1)

    GPIO_write(L_IN_A, LOW) ;       // PB_7 = 0  (IN3)
    GPIO_write(L_IN_B, HIGH) ;      // PB_5 = 1  (IN4)
}

void Stop(void){
    GPIO_write(R_IN_B, LOW) ;       // PA_7 = 0  (IN2)
    GPIO_write(R_IN_A, LOW) ;      // PA_5 = 1  (IN1)

    GPIO_write(L_IN_A, LOW) ;       // PB_7 = 0  (IN3)
    GPIO_write(L_IN_B, LOW) ;      // PB_5 = 1  (IN4)
}

// Forward with different left/right speed
void Track_move(float speedL, float speedR){
    PWM_duty(R_EN, speedR) ;
    PWM_duty(L_EN, speedL) ;

    GPIO_write(R_IN_B, LOW) ;       // Right forward (IN1 = 1, IN2 = 0)
    GPIO_write(R_IN_A, HIGH) ;
    GPIO_write(L_IN_A, LOW) ;       // Left forward  (IN3 = 0, IN4 = 1)
    GPIO_write(L_IN_B, HIGH) ;
}

// Line tracking with 2 IR sensors (line between IR_L and IR_R)
//  Assumes the value goes UP on the black line.
//  If your sensor goes DOWN on black, change '>' to '<'.
void Tracking(void){
    int left  = (irL_Val > IR_THRESHOLD) ;     // 1 : on black line
    int right = (irR_Val > IR_THRESHOLD) ;

    if      (!left && !right) Track_move(TRACK_FAST, TRACK_FAST) ;  // straight
    else if ( left && !right) Track_move(TRACK_SLOW, TRACK_FAST) ;  // turn left
    else if (!left &&  right) Track_move(TRACK_FAST, TRACK_SLOW) ;  // turn right
    else                      Stop() ;                              // both black
}

// Save colors only. Actual output is done in TIM5_IRQHandler (software PWM)
void LED_set(int r, int g, int b){
    led_r = r ;
    led_g = g ;
    led_b = b ;
}

void LED_allOFF(void){
    LED_set(LOW, LOW, LOW) ;
}

// level : 0 (OFF) ~ 20 (100 %)
void LED_bright(uint8_t level){
    if (level > LED_LEVEL_MAX) level = LED_LEVEL_MAX ;
    led_level = level ;
}

//==================================================================
//  Ultrasonic Functions
//==================================================================
// Front (ECHO1) : sudden person / object closer than OBSTACLE_CM
void Front_check(void){
    if (distance1 > 0.0f && distance1 < OBSTACLE_CM){
        Stop() ;                                     // stop

        if (!front_detected){                        // only once when detected
            // save current lighting
            saved_r = led_r ;  saved_g = led_g ;  saved_b = led_b ;
            saved_level = led_level ;

            // emergency sign to traffic light
            uint8_t sign = SIGN_RED ;                // 'E'
            USART_write(USART6, &sign, 1) ;

            // start red alarm : red, brightest
            LED_set(1, 0, 0) ;
            LED_bright(LED_LEVEL_MAX) ;
            red_alarm = 1 ;
            red_start = ms_tick ;

            front_detected = 1 ;
        }
    }
    else {
        front_detected = 0 ;
    }

    // Red alarm : blink every 1 s, back to previous lighting after 5 s
    if (red_alarm){
        uint32_t t = ms_tick - red_start ;

        if (t >= RED_HOLD_MS){
            red_alarm = 0 ;
            LED_set(saved_r, saved_g, saved_b) ;     // previous color
            LED_bright(saved_level) ;                // previous brightness
        }
        else {
            LED_set(1, 0, 0) ;                       // keep red over the default lighting
            if ((t / RED_BLINK_MS) % 2 == 0) LED_bright(LED_LEVEL_MAX) ;   // ON  (0~1, 2~3, 4~5 s)
            else                             LED_bright(0) ;               // OFF (1~2, 3~4 s)
        }
    }
}

//==================================================================
//  Lighting Function
//==================================================================
// Default lighting : always white (brightness is set in Side_check)
void Light_default(void){
    LED_set(1, 1, 1) ;
}

// Side (ECHO2) : vehicle beside closer than SIDE_CM -> dimmer, hold 10 s
void Side_check(void){
    // vehicle beside now -> restart 10 s hold
    if (distance2 > 0.0f && distance2 < SIDE_CM){
        side_last = ms_tick ;
        side_seen = 1 ;
    }

    // dim while the vehicle is beside, and for SIDE_HOLD_MS after it leaves
    side_detected = side_seen && ((ms_tick - side_last) < SIDE_HOLD_MS) ;

    if (side_detected) LED_bright(LED_DIM) ;         // a little dimmer
    else               LED_bright(LED_DEFAULT) ;     // default 50 %
}

//==================================================================
//  Sound Functions
//==================================================================
// Start color show when loud sound and no car in front
void Sound_check(void){
    if (!sound_alarm && !front_detected && snd_amp > SOUND_THRESHOLD){
        sound_alarm = 1 ;
        sound_start = ms_tick ;
    }
    if (sound_alarm && (ms_tick - sound_start) >= SOUND_HOLD_MS){
        sound_alarm = 0 ;                    // 10 s passed -> back to default
    }
}

// Color show : white -> yellow -> blue -> green -> white (2 s each)
void Sound_light(void){
    uint32_t step = (ms_tick - sound_start) / SOUND_STEP_MS ;

    if      (step == 0) LED_set(1, 1, 1) ;   // 0 ~ 2 s  : white
    else if (step == 1) LED_set(1, 1, 0) ;   // 2 ~ 4 s  : yellow
    else if (step == 2) LED_set(0, 0, 1) ;   // 4 ~ 6 s  : blue
    else if (step == 3) LED_set(0, 1, 0) ;   // 6 ~ 8 s  : green
    else                LED_set(1, 1, 1) ;   // 8 ~ 10 s : white

    LED_bright(SOUND_LEVEL) ;
}