/*----------------------------------------------------------------\
@ Embedded Controller by Young-Keun Kim - Handong Global University
Author           : Haeun Yang
Created          : 05-03-2021
Modified         : 11-11-2026
Language/ver     : C++ in VS Code

Description      : Measure distance using 
                   Ultrasonic Distance Sensor (HC-SR04)
/----------------------------------------------------------------*/

#include "ecSTM32F4v2.h"

#define ICAP_PIN	          PB_6		 // Input Capture, ECHO
#define PWM_PIN		          PA_6		 // PWM, TRIGGER

uint32_t pwm_period_ms       = 100 ;
uint32_t uTick               = 10 ;
uint32_t timer_arr           = 65536 ;   // ticks per counter wrap (ARR+1)

volatile uint32_t ovf_cnt    = 0 ;       // Counts overflows
volatile uint32_t cap_prev   = 0 ;       // CCR of the previous rising edge
volatile uint32_t cap_curr   = 0 ;       // CCR of the current falling edge
volatile uint32_t counts     = 0 ;       // [pulses]
volatile float timeInterval  = 0.0 ;     // [usec]
volatile float  distance     = 0.0 ; 


void setup(void){
    RCC_PLL_init() ;
    SysTick_init() ;
    USART2_init() ;
    
    GPIO_mode(PWM_PIN, AF) ;
    GPIO_ospeed(PWM_PIN, FAST_SPEED) ;
    GPIO_otype(PWM_PIN, PUSH_PULL) ;
    GPIO_pupd(PWM_PIN, NO_PUPD) ;

    GPIO_mode(ICAP_PIN, AF) ;
    GPIO_pupd(ICAP_PIN, NO_PUPD) ;
              

    // PWM period: 100msec, pulse width: 10usec
    PWM_init(PWM_PIN, pwm_period_ms) ; 
    PWM_duty(PWM_PIN, 0.0001f) ;

    // Input capture rising edge TIn=ICn, tick = uTick usec    
    ICAP_init(ICAP_PIN, IC_RISE) ; 
    ICAP_ICn_init(ICAP_PIN, IC_FALL, IC_2) ; //TI1 -> IC2, falling
    ICAP_tick(ICAP_PIN, uTick) ;          

    timer_arr=TIM4->ARR + 1 ; 
}

int main(void){
    setup();
    printf("LAB_TIMER_ICAP START\n") ;

    while(1){
        distance = timeInterval / 58.0 ;   // Measure the distance by calculating pulse-width of the echo pulse
        printf("distance = %.2f [cm]\r\n", distance) ;  // Display
        delay_ms(2000);
    }
}

void TIM4_IRQHandler(void){
    // Counter overflow 
    if(is_UIF(TIM4)){
        ovf_cnt++;
        clear_UIF(TIM4);
    }

    // Rising edge captured on IC1
    if(is_CCIF(TIM4, IC_1)){    // IC1 : rising edge, SAME pin (TI1)
        cap_prev = ICAP_read(ICAP_PIN, IC_1);
        ovf_cnt    = 0; 
        clear_CCIF(TIM4,IC_1);                                
    }

    // Falling edge captured on IC2
    if(is_CCIF(TIM4, IC_2)){   // IC2 : falling edge, SAME pin (TI1)       
        cap_curr = ICAP_read(ICAP_PIN, IC_2);

        // Ticks between the two edges, then scaled to usec.        
        counts = (cap_curr-cap_prev) + (ovf_cnt*timer_arr);
        timeInterval=counts*uTick;

        clear_CCIF(TIM4, IC_2);
    }   
}
