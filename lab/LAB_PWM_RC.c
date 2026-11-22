/*------------------------------------------------------------------------------------\
@ Embedded Controller by Young-Keun Kim - Handong Global University
Author           : Haeun Yang
Created          : 05-03-2021
Modified         : 11-02-2026
Language/ver     : C++ in VS Code

Description      : RC Servo motor (sweep 0 <-> 180 deg)
                   - PWM  : PA_15 (TIM2_CH1), period 20 msec (50 Hz)
                   - Timer: TIM3 update interrupt every 500 msec -> angle +/- 10 deg
                   - EXTI : PC_13 button -> reset to 0 deg and start over
/------------------------------------------------------------------------------------*/

#include "ecSTM32F4v2.h"

#define BUTTON     PC_13
#define PWM_LED    PA_15
#define MAX_ANGLE  180 
#define MIN_ANGLE  0
#define STEP       10

volatile uint32_t angle     = 0;	
volatile uint32_t dir       = 0;	// 0:+, 1:-
volatile float    duty      = 0.0;

// Initialiization 
void setup(void) {  
    RCC_PLL_init();
    SysTick_init();

    GPIO_init(BUTTON, INPUT) ;  
    GPIO_pupd(BUTTON, PU) ;
    EXTI_init(BUTTON, FALL, 0);

    // PWM: TIM2_CH1 (PA_15), 20 msec period
    PWM_init(PWM_LED, 20);     // 20 msec period -> 50 Hz 
    duty = (0.5f + 2.0f * angle / 180.0f) / 20.0f;
    PWM_duty(PWM_LED, duty);   // start: 0 deg

    // TIM3 Update-Event Interrupt every 500 msec
    TIM_UI_init(TIM3, 500);           // UEV every 500 msec
}

int main(void){
    setup() ;
    while(1){  

    }
}

// TIM3 update interrupt: every 500 msec, move 10 deg
void TIM3_IRQHandler(void){
    if(is_UIF(TIM3)){
        if (dir == 0){
            angle += 10 ;
            if (angle >= MAX_ANGLE) {
                angle = MAX_ANGLE ;
                dir = 1 ;
            }
        }
        else{
            angle -= 10 ;
            if (angle <= MIN_ANGLE) {
                angle = MIN_ANGLE ;
                dir = 0 ;
            }
        }
        duty = (0.5f + 2.0f * angle / 180.0f) / 20.0f;
        PWM_duty(PWM_LED, duty) ;
        clear_UIF(TIM3);
    }
}

// EXTI Interrupt
void EXTI15_10_IRQHandler(void) {
	if (is_pending_EXTI(BUTTON)) {    
        angle = MIN_ANGLE ; // 0 [degree]
        dir = 0 ;
        duty  = (0.5f + 2.0f * angle / 180.0f) / 20.0f;
        PWM_duty(PWM_LED, duty); 
        TIM3->CNT = 0;      
		clear_pending_EXTI(BUTTON) ;
	}
}
