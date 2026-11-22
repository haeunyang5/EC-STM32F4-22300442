/*------------------------------------------------------------------------------------\
@ Embedded Controller by Young-Keun Kim - Handong Global University
Author/Partner   : Haeun Yang / Seoyoun Sin
Created          : 11-09-2026
Modified         : 11-19-2026
Language/ver     : C++ in VS Code

Description      : Smart Home Project

/------------------------------------------------------------------------------------*/

#include "ecSTM32F4v2.h"
#include <string.h>

#define PUSH_BUTTON      PA_10 
#define LIGHT            PA_0 
#define POTENTIO         PC_1
#define DHT11            PA_6
#define PIR              PB_3
    
#define LED_RED          PB_13
#define LED_GREEN        PB_14
#define LED_BLUE         PB_15

#define VENTILATION_FAN  PB_7
#define WINDOW_SERVO     PC_7 

#define TEMP_HIGH        30 // temperature threshold 
#define TEMP_LOW         28
#define HUMI_HIGH        55 // humidity threshold
#define HUMI_LOW         30

#define ENTERANCE_MS     3000
#define EXIT_DELAY_MS    5000

void Lighting(void) ;
void Ventilation(void) ;
void OpenServoWindow(void) ;
void CloseServoWindow(void) ;
void AWAYCountdown(void) ;
void AlarmMode(void) ;
void ModePrint(void) ;
void LED_allOFF(void) ;
void Message(const char *s) ;

volatile uint32_t mode            = 0 ;
volatile uint32_t lightSensor     = 0 ;
volatile uint32_t potentiometer   = 0 ;
volatile uint32_t temperature     = 0 ;
volatile uint32_t humidity        = 0 ;
volatile uint32_t enterance       = 0 ;   // 0: out, 1: in
volatile uint32_t veltilation     = 0 ;   // 1: ON

volatile uint16_t modeFlag        = 0 ;   // EXTI10
volatile uint16_t pirFlag         = 0 ;   // EXTI3
volatile uint16_t tickFlag        = 0 ;   // TIM1

static volatile uint8_t BT_Data = 0 ;
static volatile uint8_t btFlag  = 0 ;  

volatile uint32_t awayStart     = 0 ;            
uint32_t entranceTime  = 0 ;  
uint32_t dhtFail       = 0 ;  
uint32_t entered       = 0 ;  

PinName_t seqCHn[2] = {LIGHT, POTENTIO} ;
char lcd_line[17] ; 

typedef enum {
	HOME, AWAY, ALARM
} StateMode;   


// Initialiization 
void setup(void) {  

    // System Clock
    RCC_PLL_init() ;
    SysTick_init() ;

    // USART
    USART2_init() ;
    USART_init(USART6, PA_11, PA_12, BAUD_9600) ; 

    // LED
    GPIO_init(LED_RED, OUTPUT) ;
    GPIO_init(LED_GREEN, OUTPUT) ;
    GPIO_init(LED_BLUE, OUTPUT) ;
    LED_allOFF() ;

    // BUTTON
    GPIO_init(PUSH_BUTTON, INPUT) ;  
    GPIO_pupd(PUSH_BUTTON, PD) ;
    EXTI_init(PUSH_BUTTON, RISE, 0) ; 

    // DHT11
    DHT11_init(DHT11) ;

    // PIR
    GPIO_init(PIR, INPUT) ;
    GPIO_pupd(PIR, PU) ;
    EXTI_init(PIR, RISE, 1) ;  // interrupt on rising edge

    // PWM: TIM4 CH2 (PB_7), 1 msec period (1 kHz)
    PWM_init(VENTILATION_FAN, 1) ;
    PWM_duty(VENTILATION_FAN, 0.0f) ;     

    // PWM: TIM3 CH2 (PC_7), 20 msec period (50 Hz)
    PWM_init(WINDOW_SERVO, 20) ;
    CloseServoWindow() ;   

    // TIM1: 250 msec update interrupt
    TIM_UI_init(TIM1, 250) ;

    // LCD
    I2C1_init() ;
    LCD_init() ;

    // JADC (Light & Potentiometer)
    JADC_init(LIGHT) ;
    JADC_init(POTENTIO) ; 
    JADC_sequence(seqCHn, 2) ; 
    JADC_trigger_init(TIM5, 125, ADC_RISE) ;  
}

// Main
int main(void){
    setup() ;
    printf("%s \r\n", "System Start") ;
    LCD_clear() ;
    ModePrint() ;

    uint32_t DHTreadTime = 0 ;
    
    while(1){  
        // DHT11: Read temperature and humidity every 2 sec
        if (msTicks - DHTreadTime >= 2000) {
            if (DHT11_read() == DHT11_OK) {
                temperature  = DHT11_temperature() ;
                humidity     = DHT11_humidity() ;
            }
            else {
                dhtFail++ ;
                snprintf(lcd_line, sizeof(lcd_line), "DHT fail %lu", dhtFail) ;
                Message(lcd_line) ;
            }
            DHTreadTime = msTicks ;
        }

        if (modeFlag == 1){
            modeFlag = 0 ;
            if (mode == AWAY) {
                entered = 0 ; 
                enterance = 0 ;
                veltilation = 0 ;
                PWM_duty(VENTILATION_FAN, 0.0f) ;   
                CloseServoWindow() ;
            }
            ModePrint() ;
        }

        if (pirFlag == 1) {
            pirFlag = 0 ;
            if (mode == HOME  && entered == 0) {
                entered = 1 ;
                enterance = 1 ;                    
                entranceTime = msTicks ;
                Message("HOME: entrance detected") ;
            }
            else if (mode == AWAY && msTicks - awayStart >= EXIT_DELAY_MS) {
                mode = ALARM ;
                LCD_setCursor(0, 0) ; 
                ModePrint() ;
            }
        }

        if (btFlag) {
            btFlag = 0 ;
            if (mode == ALARM && (BT_Data == 's' || BT_Data == 'S')) {
                mode = AWAY ;
                Message("Alarm stop") ;
                LCD_setCursor(0, 0) ; 
                LCD_clear_up() ;
                ModePrint() ;
            }
        }

        if (tickFlag) {
            tickFlag = 0 ;
            if      (mode == HOME)  { Ventilation() ; Lighting() ; }
            else if (mode == AWAY)  { AWAYCountdown() ; }
            else if (mode == ALARM) { AlarmMode() ; }
        }
    }
}

//==================================================================
//  EXTI Interrupt Service Routines
//==================================================================
// Mode Selection
void EXTI15_10_IRQHandler(void) {
    if (is_pending_EXTI(PUSH_BUTTON)) {   
        if      (mode == HOME) { mode = AWAY ; awayStart = msTicks ; modeFlag = 1 ; }
        else if (mode == AWAY) { mode = HOME ; modeFlag = 1 ; }
		clear_pending_EXTI(PUSH_BUTTON) ;
	}
}

// PIR 
void EXTI3_IRQHandler(void) {
   if (is_pending_EXTI(PIR)) {  
        pirFlag = 1 ;
	    clear_pending_EXTI(PIR) ;
	}
}

//==================================================================
//  ADC Interrupt Service Routines
//==================================================================
void ADC_IRQHandler(void) {
    if (is_ADC_JEOC()) {
        lightSensor   = ADC1->JDR1 ; 
        potentiometer = ADC1->JDR2 ;
        clear_ADC_JEOC() ;
    }
}

//==================================================================
//  UART Interrupt Service Routines
//==================================================================

// Bluetooth
void USART6_IRQHandler(void){
	if(is_USART_RXNE(USART6)){
        BT_Data = USART_read(USART6) ;   
        btFlag  = 1 ; 
	}
}

// Debug Serial
void USART2_IRQHandler(void){
	if(is_USART2_RXNE()){
        USART2_read() ;
	}
}

//==================================================================
//  Timer Interrupt Service Routines
//==================================================================
// Control loop (update interrupt)
void TIM1_UP_TIM10_IRQHandler(void){
    if(is_UIF(TIM1)){
        tickFlag = 1 ;
        clear_UIF(TIM1) ;
    }
}

//==================================================================
//  Fucntions
//==================================================================
void LED_allOFF(void){
    GPIO_write(LED_RED, LOW) ; 
    GPIO_write(LED_BLUE, LOW) ;
    GPIO_write(LED_GREEN, LOW) ;
}

// HOME: enterance(yellow LED, 3s)-> one time per HOME mode, veltilation(green LED, 1s), darkness(white LED), OFF
void Lighting(void) {
    if (enterance && msTicks - entranceTime >= ENTERANCE_MS) enterance = 0 ;

    if (enterance == 1) {
        // yellow
        GPIO_write(LED_RED, HIGH) ;
        GPIO_write(LED_GREEN, HIGH) ;
        GPIO_write(LED_BLUE, LOW) ;
    }

    else if (veltilation == 1) {
        if ((msTicks / 1000) % 2 == 0) {
            GPIO_write(LED_RED, LOW) ;
            GPIO_write(LED_GREEN, HIGH) ;
            GPIO_write(LED_BLUE, LOW) ;
        }
        else {
            LED_allOFF() ;
        }
    }
    else if (lightSensor > potentiometer) { 
        // white
        GPIO_write(LED_RED, HIGH) ;
        GPIO_write(LED_GREEN, HIGH) ;
        GPIO_write(LED_BLUE, HIGH) ;
    }
    else {
        LED_allOFF() ;
    }
}

void Ventilation(void) {
    if (!veltilation && (temperature >= TEMP_HIGH || humidity >= HUMI_HIGH)) {
        veltilation = 1 ;
        PWM_duty(VENTILATION_FAN, 1.0f) ;   // Fan ON
        OpenServoWindow() ;                 // Open servo window
        Message("VENTILATION ON") ;
        LCD_clear_down() ;
    }
    else if (veltilation && temperature < TEMP_LOW && humidity < HUMI_LOW) {
        veltilation = 0 ;
        PWM_duty(VENTILATION_FAN, 0.0f) ;   // Fan OFF
        CloseServoWindow() ;                // Close servo window
        Message("VENTILATION OFF") ;
    }
    printf("%02lu°, %02lu%%, VENT\r\n", temperature, humidity);
    snprintf(lcd_line, sizeof(lcd_line), "%02lu%c, %02lu%%%s", temperature, 0xDF, humidity, veltilation ? ", VENT" : "") ; // if Veltilation -> VENT
    LCD_setCursor(0, 1) ;
    LCD_print(lcd_line) ;
    LCD_clear_down() ;
}

void OpenServoWindow() { 
    // open the servo window
    PWM_pulsewidth_us(WINDOW_SERVO, 1700) ;   
}

void CloseServoWindow() {
    // Close the servo window
    PWM_pulsewidth_us(WINDOW_SERVO, 1000) ;   // 0 degree
}

void AWAYCountdown(void){
    uint32_t elapsed = msTicks - awayStart ;

    // 5s passed: intrusion monitoring
    if (elapsed >= EXIT_DELAY_MS) {
        LED_allOFF() ;
        LCD_clear_down() ;
        LCD_setCursor(0, 1) ;
        LCD_print("0") ;
        return ;
    }

    // Countdown on LCD (5 to 1)
    uint32_t remain = (EXIT_DELAY_MS - elapsed + 999) / 1000 ;
    LCD_clear_down() ;
    snprintf(lcd_line, sizeof(lcd_line), "%lu", remain) ;
    LCD_setCursor(0, 1) ;                 
    LCD_print(lcd_line) ; 

    if (elapsed < 3000) {
        // yellow led for 3s
        GPIO_write(LED_RED, HIGH) ;
        GPIO_write(LED_GREEN, HIGH) ;
        GPIO_write(LED_BLUE, LOW) ;
    }
    else {
        LED_allOFF() ;
    }
}

void AlarmMode(void){
    int ledBlink = (msTicks / 500)  % 2 ;    // red LED: blink every 0.5 s
    int lcdBlink = (msTicks / 1000) % 2 ;    // LCD: blink every 1 s

    if (ledBlink == 0) {
        GPIO_write(LED_RED, HIGH) ;
        GPIO_write(LED_GREEN, LOW) ;
        GPIO_write(LED_BLUE, LOW) ;
    }
    else {
        LED_allOFF() ;
    }

    if (lcdBlink == 0) { LCD_setCursor(0, 1) ; LCD_print("INTRUDER!!") ; }
    else               { LCD_clear_down() ; }
}

void ModePrint(void){
    LCD_setCursor(0, 0) ; 
    if (mode == HOME)  { LCD_print("HOME") ;  Message("mode = HOME") ; }
    if (mode == AWAY)  { LCD_print("AWAY") ;  Message("mode = AWAY") ; }
    if (mode == ALARM) { LCD_print("ALARM") ; Message("INTRUSION ALARM") ; }
}

void Message(const char *s){
    printf("%s\r\n", s) ;
    USART_write(USART6, (uint8_t *)s, strlen(s)) ;
    USART_write(USART6, (uint8_t *)"\r\n", 2) ;
}