/* Bare-metal NUCLEO-F746ZG. Standalone reset-clock example: HSI 16 MHz,
 * no interrupts, RTOS or data cache. See the display guide before wiring. */
#include "stm32f746xx.h"
#include "pattern.h"

static void alternate(GPIO_TypeDef *port, unsigned pin, unsigned af)
{
    unsigned shift = (pin % 8) * 4;
    port->AFR[pin / 8] = (port->AFR[pin / 8] & ~(15u << shift)) | (af << shift);
    port->OSPEEDR |= 2u << (pin * 2);
    port->MODER = (port->MODER & ~(3u << (pin * 2))) | (2u << (pin * 2));
}

static bool tick(void)
{
    return (SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) != 0;
}

static void start_video(void)
{
    static _Alignas(32) uint8_t image[VIDEO_W * VIDEO_H];
    color_bars(image);
    /* PLLSAI: 16 MHz / 16 * 192 / 4 / 16 = 3 MHz. 480 x 260 total.
     * Leave the CPU clock on HSI. */
    RCC->PLLCFGR = (RCC->PLLCFGR & ~(RCC_PLLCFGR_PLLM | RCC_PLLCFGR_PLLSRC)) | 16u;
    RCC->PLLSAICFGR = (RCC->PLLSAICFGR & ~(RCC_PLLSAICFGR_PLLSAIN | RCC_PLLSAICFGR_PLLSAIR)) |
                      (192u << RCC_PLLSAICFGR_PLLSAIN_Pos) | (4u << RCC_PLLSAICFGR_PLLSAIR_Pos);
    RCC->DCKCFGR1 |= RCC_DCKCFGR1_PLLSAIDIVR;
    RCC->CR |= RCC_CR_PLLSAION;
    while (!(RCC->CR & RCC_CR_PLLSAIRDY)) {}
    RCC->APB2ENR |= RCC_APB2ENR_LTDCEN;
    RCC->APB2LPENR |= RCC_APB2LPENR_LTDCLPEN; /* keep scanning during WFI */

    /* L8 lookup maps each RGB332 byte to the eight green output pins.
     * This avoids splitting bytes across three separate colour channels. */
    alternate(GPIOE, 5, 14);  /* G0 */
    alternate(GPIOE, 6, 14);
    alternate(GPIOA, 6, 14);
    alternate(GPIOE, 11, 14);
    alternate(GPIOB, 10, 14);
    alternate(GPIOB, 11, 14);
    alternate(GPIOC, 7, 14);
    alternate(GPIOD, 3, 14);  /* G7 */
    alternate(GPIOE, 14, 14); /* PCLK */
    alternate(GPIOE, 13, 14); /* DE */
    alternate(GPIOA, 4, 14);  /* VSYNC */

    enum { X = 48, Y = 12, RIGHT = X + VIDEO_W - 1, BOTTOM = Y + VIDEO_H - 1 };
    LTDC->SSCR = (7u << 16) | 1u;
    LTDC->BPCR = ((X - 1u) << 16) | (Y - 1u);
    LTDC->AWCR = (RIGHT << 16) | BOTTOM;
    LTDC->TWCR = (479u << 16) | 259u;
    /* Drive data on falling PCLK, high VSYNC. DE is inverted at the
     * output (ST AN4861), so clear DEPOL for high during active pixels. */
    LTDC->GCR = LTDC_GCR_VSPOL | LTDC_GCR_PCPOL;
    LTDC_Layer1->WHPCR = (RIGHT << 16) | X;
    LTDC_Layer1->WVPCR = (BOTTOM << 16) | Y;
    LTDC_Layer1->PFCR = 5; /* L8 */
    LTDC_Layer1->CACR = 255;
    LTDC_Layer1->BFCR = (4u << 8) | 5u; /* constant alpha, 1 - constant alpha */
    LTDC_Layer1->CFBAR = (uintptr_t)image;
    LTDC_Layer1->CFBLR = (VIDEO_W << 16) | (VIDEO_W + 3);
    LTDC_Layer1->CFBLNR = VIDEO_H;
    for (unsigned i = 0; i < 256; ++i) LTDC_Layer1->CLUTWR = (i << 24) | (i << 8);
    LTDC_Layer1->CR = LTDC_LxCR_LEN | LTDC_LxCR_CLUTEN;
    __DSB();
    LTDC->SRCR = LTDC_SRCR_IMR;
    LTDC->GCR |= LTDC_GCR_LTDCEN;
}

enum { CS = 1u << 12, READY = 1u << 12 }; /* PB12, PE12 */
static void start_spi(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_SPI3EN;
    (void)RCC->APB1ENR;
    GPIOB->BSRR = CS;
    GPIOB->MODER = (GPIOB->MODER & ~(3u << 24)) | (1u << 24);
    GPIOE->PUPDR = (GPIOE->PUPDR & ~(3u << 24)) | (2u << 24);
    alternate(GPIOC, 10, 6); /* SCK */
    alternate(GPIOC, 11, 6); /* MISO */
    alternate(GPIOC, 12, 6); /* MOSI */
    SPI3->CR2 = (7u << SPI_CR2_DS_Pos) | SPI_CR2_FRXTH;
    SPI3->CR1 = SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_MSTR |
                (3u << SPI_CR1_BR_Pos) | SPI_CR1_SPE; /* mode 0, 1 MHz */
}

static bool wait_ready(bool high)
{
    unsigned timeout = 500;
    while (((GPIOE->IDR & READY) != 0) != high)
        if (tick() && !--timeout) return false;
    return true;
}

static bool exchange(const uint8_t *packet, size_t bytes, void *user)
{
    uint8_t reply[FCM_DISPLAY_PACKET];
    if (bytes != sizeof reply || !wait_ready(true)) return false;
    GPIOB->BSRR = CS << 16;
    volatile uint8_t *data = (volatile uint8_t *)&SPI3->DR;
    for (size_t i = 0; i < bytes; ++i) {
        while (!(SPI3->SR & SPI_SR_TXE)) {}
        *data = packet[i];
        while (!(SPI3->SR & SPI_SR_RXNE)) {}
        reply[i] = *data;
    }
    while (SPI3->SR & SPI_SR_BSY) {}
    GPIOB->BSRR = CS;
    return wait_ready(false) && fcm_touch_decode(reply, bytes, user);
}

int main(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN |
                    RCC_AHB1ENR_GPIODEN | RCC_AHB1ENR_GPIOEEN;
    SysTick->LOAD = 16000 - 1;
    SysTick->VAL = 0;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
    if (FCM_INPUT & FCM_DISPLAY_CAPTURE) start_video();
    if (!(FCM_INPUT & FCM_DISPLAY_REMOTE)) for (;;) __WFI();
    start_spi();
    FcmTouch touch = {0};
    FcmDraw controller = {exchange, &touch};
    for (;;) {
        bool ok;
        if (FCM_INPUT & FCM_DISPLAY_CAPTURE) {
            ok = capture_label(controller) &&
                 (!touch.pressed || fcm_draw_text(controller, 40, 132, 4, 0, "PRESSED")) &&
                 fcm_draw_present(controller);
        } else {
            ok = remote_scene(controller, &touch);
        }
        /* Retry with a complete scene on link loss, including a P4 reset. */
        for (unsigned ms = ok ? 25 : 100; ms; )
            if (tick()) --ms;
    }
}
