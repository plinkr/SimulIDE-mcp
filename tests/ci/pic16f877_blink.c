#include <xc.h>

#define _XTAL_FREQ 20000000UL

// Configuration bits for the PIC16F877 (the SimulIDE model used here).
#pragma config FOSC = HS
#pragma config WDTE = OFF
#pragma config PWRTE = ON
#pragma config BOREN = OFF
#pragma config LVP = OFF
#pragma config CPD = OFF
#pragma config WRT = OFF
#pragma config CP = OFF

void main(void)
{
    // RB1 is shown as B1 on the p16F877 package in SimulIDE.
    TRISBbits.TRISB1 = 0;
    PORTBbits.RB1 = 0;

    while (1)
    {
        PORTBbits.RB1 = 1;
        __delay_ms(500);

        PORTBbits.RB1 = 0;
        __delay_ms(500);
    }
}
