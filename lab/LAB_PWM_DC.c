/*------------------------------------------------------------------------------------\
@ Embedded Controller by Young-Keun Kim - Handong Global University
Author           : Haeun Yang
Created          : 05-03-2021
Modified         : 11-02-2026
Language/ver     : C++ in VS Code

Description      : Smart mini-fan (FSM)
                   - Button B1 (PC13, EXTI) : change MODE  OFF -> MID -> HIGH -> OFF
                   - IR sensor              : object detected -> PAUSE, away -> RESUME
                   - PWM  : PA_0 (TIM2_CH1), period 1 msec (1 kHz)
                   - TIM3 : 500 msec -> LED blink in PAUSE
/------------------------------------------------------------------------------------*/

#include "ecSTM32F4v2.h"

#define BUTTON     PC_13
#define DIR_PIN    PC_2
#define PWM_PIN    PA_0
#define LED_PIN    PA_5
#define IR_PIN     PB_0 
#define DIR        0

#define SPOFF      0  // [%]
#define SPMID      50
#define SPHIGH     100

#define BLINK      2  // LED output: LOW(0), HIGH(1), BLINK(2)

volatile uint32_t velocity  = 0;	
volatile float    duty      = 0.0;	
static volatile uint32_t state = 0 ;
volatile uint32_t ledMode = 0;
volatile uint32_t irState = 1;      // IR sensor output: 1 = no object (RUN), 0 = object detected (PAUSE)


typedef struct {
    uint32_t next[4];      // next state
    uint32_t out[4][2];    
} State_t;

static const State_t fsm_Mode[3] = {	
	// state, next state, output
	{{S0, S0, S1, S1},{{SPOFF, LOW}, {SPOFF, LOW}, {SPOFF, HIGH}, {SPMID, HIGH}}},	
 	{{S1, S1, S1, S2},{{SPOFF, BLINK}, {SPMID, HIGH}, {SPOFF, BLINK}, {SPHIGH, HIGH}}},	
 	{{S2, S2, S2, S0},{{SPOFF, BLINK}, {SPHIGH, HIGH}, {SPOFF, BLINK}, {SPOFF, LOW}}},	
};


// Initialiization 
void setup(void) {
    RCC_PLL_init();
    SysTick_init();
    USART2_init();

    // Button B1: EXTI falling edge
    GPIO_init(BUTTON, INPUT);
    GPIO_pupd(BUTTON, PU);
    EXTI_init(BUTTON, FALL, 0);     // highest priority

    // IR proximity sensor
    GPIO_init(IR_PIN, INPUT);
    GPIO_pupd(IR_PIN, PU);

    // LED, DIR
    GPIO_init(LED_PIN, OUTPUT);
    GPIO_init(DIR_PIN, OUTPUT);
    GPIO_write(DIR_PIN, DIR);

    // PWM: TIM2_CH1 (PA_0), 1 msec period (1 kHz)
    PWM_init(PWM_PIN, 1);
    PWM_duty(PWM_PIN, 0.0f);    // start: stop

    // TIM3: 500 msec update interrupt
    TIM_UI_init(TIM3, 500);
    NVIC_SetPriority(TIM3_IRQn, 2);         // lower priority than EXTI
}

int main(void){
    setup() ;
    printf("MCU Initialize\r\n") ;
    uint32_t t_2sec = msTicks ;
    while(1){  
        uint32_t btnPressed = 0;
        irState = GPIO_read(IR_PIN);
        uint32_t input = (btnPressed << 1) | irState;

        velocity = fsm_Mode[state].out[input][0];
        ledMode  = fsm_Mode[state].out[input][1];

        duty = velocity / 100.0f;
        PWM_duty(PWM_PIN, duty);
        if(ledMode != BLINK) GPIO_write(LED_PIN, ledMode);

		if(msTicks - t_2sec >= 2000){
			t_2sec = msTicks ;
			printf("MODE = S%lu, PWM duty ratio = %.1f, IR = %lu\r\n", state, duty, irState) ;
		}
    }
}

// TIM3 update interrupt: every 500 msec → LED blink (1 sec period)
void TIM3_IRQHandler(void){
    if(is_UIF(TIM3)){
        if(ledMode == BLINK) led_toggle(LED_PIN) ;
        clear_UIF(TIM3) ;
    }
}

// EXTI: button pressed → state change
void EXTI15_10_IRQHandler(void) {
	if (is_pending_EXTI(BUTTON)) {    
        uint32_t btnPressed = 1;
        irState = GPIO_read(IR_PIN);
        uint32_t input = (btnPressed << 1) | irState ;

        velocity = fsm_Mode[state].out[input][0] ; 
        ledMode = fsm_Mode[state].out[input][1] ; 
        state = fsm_Mode[state].next[input] ;
		clear_pending_EXTI(BUTTON) ;
	}
}
