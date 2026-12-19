/* STM32F407VGT6 Register Map & TBS Mambo FreedomTX CCMRAM ABI (0x0103) */
#ifndef MAMBO_REGS_H
#define MAMBO_REGS_H

#include <stdint.h>
#include <stddef.h>

/* Freestanding SRAM-resident memory helpers (implemented in flash_ota.c .ramfunc) */
void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
int   memcmp(const void *a, const void *b, size_t n);

/* ---- Memory Map Constants ---- */
#ifndef MAMBO_ELRS_SECTOR
#define MAMBO_ELRS_SECTOR       11
#endif
#ifndef MAMBO_ELRS_FLASH_BASE
#if MAMBO_ELRS_SECTOR == 8
#define MAMBO_ELRS_FLASH_BASE   0x08080000u
#else
#define MAMBO_ELRS_FLASH_BASE   0x080E0000u
#endif
#endif
#define MAMBO_ELRS_FLASH_SIZE   0x00020000u /* 128 KB (Sector 8 or 11) */
#ifndef MAMBO_ELRS_FLASH_END
#define MAMBO_ELRS_FLASH_END    (MAMBO_ELRS_FLASH_BASE + MAMBO_ELRS_FLASH_SIZE)
#endif
#define MAMBO_CFG_FLASH_BASE    0x080A0000u /* Sector 9 (128 KB, persistent config) */
#define MAMBO_RADIO_SRAM_BASE   0x20015000u
#define MAMBO_RADIO_SRAM_TOP    0x20020000u
#define MAMBO_BKP_ELRS_MAGIC    0x454C5253u /* "ELRS" in RTC->BKP19R */

/* ---- STM32F407 Peripheral Register Structs ---- */
typedef struct {
    volatile uint32_t MODER;
    volatile uint32_t OTYPER;
    volatile uint32_t OSPEEDR;
    volatile uint32_t PUPDR;
    volatile uint32_t IDR;
    volatile uint32_t ODR;
    volatile uint32_t BSRR;
    volatile uint32_t LCKR;
    volatile uint32_t AFR[2];
} GPIO_TypeDef;

typedef struct {
    volatile uint32_t CR1;
    volatile uint32_t CR2;
    volatile uint32_t SR;
    volatile uint32_t DR;
} SPI_TypeDef;

typedef struct {
    volatile uint32_t CR1;
    volatile uint32_t CR2;
    volatile uint32_t SMCR;
    volatile uint32_t DIER;
    volatile uint32_t SR;
    volatile uint32_t EGR;
    volatile uint32_t CCMR1;
    volatile uint32_t CCMR2;
    volatile uint32_t CCER;
    volatile uint32_t CNT;
    volatile uint32_t PSC;
    volatile uint32_t ARR;
} TIM_TypeDef;

typedef struct {
    volatile uint32_t SR;
    volatile uint32_t DR;
    volatile uint32_t BRR;
    volatile uint32_t CR1;
    volatile uint32_t CR2;
    volatile uint32_t CR3;
    volatile uint32_t GTPR;
} USART_TypeDef;

typedef struct {
    volatile uint32_t IMR;
    volatile uint32_t EMR;
    volatile uint32_t RTSR;
    volatile uint32_t FTSR;
    volatile uint32_t SWIER;
    volatile uint32_t PR;
} EXTI_TypeDef;

typedef struct {
    volatile uint32_t MEMRMP;
    volatile uint32_t PMC;
    volatile uint32_t EXTICR[4];
} SYSCFG_TypeDef;

typedef struct {
    volatile uint32_t CR;
    volatile uint32_t NDTR;
    volatile uint32_t PAR;
    volatile uint32_t M0AR;
    volatile uint32_t M1AR;
    volatile uint32_t FCR;
} DMA_Stream_TypeDef;

typedef struct {
    volatile uint32_t ACR;
    volatile uint32_t KEYR;
    volatile uint32_t OPTKEYR;
    volatile uint32_t SR;
    volatile uint32_t CR;
    volatile uint32_t OPTCR;
} FLASH_TypeDef;

/* ---- Base Addresses ---- */
#define RCC_AHB1ENR   (*(volatile uint32_t *)0x40023830u)
#define RCC_APB1ENR   (*(volatile uint32_t *)0x40023840u)
#define RCC_APB2ENR   (*(volatile uint32_t *)0x40023844u)
#define PWR_CR        (*(volatile uint32_t *)0x40007000u)
#define IWDG_KR       (*(volatile uint32_t *)0x40003000u)
#define RTC_BKP19R    (*(volatile uint32_t *)0x4000289Cu)
#define SCB_AIRCR     (*(volatile uint32_t *)0xE000ED0Cu)
#define STM32_UID     ((const volatile uint32_t *)0x1FFF7A10u)

/* NVIC (IRQs 32..63 live in ISER1/ICER1/ICPR1; IRQ 40=EXTI15_10, IRQ 44=TIM8_UP_TIM13) */
#define NVIC_ISER1    (*(volatile uint32_t *)0xE000E104u)
#define NVIC_ICER1    (*(volatile uint32_t *)0xE000E184u)
#define NVIC_ICPR1    (*(volatile uint32_t *)0xE000E284u)
#define NVIC_IPR      ((volatile uint8_t   *)0xE000E400u)

#define IRQ_EXTI15_10      40u
#define IRQ_TIM8_UP_TIM13  44u

#define GPIOA  ((GPIO_TypeDef  *)0x40020000u)
#define GPIOB  ((GPIO_TypeDef  *)0x40020400u)
#define GPIOC  ((GPIO_TypeDef  *)0x40020800u)
#define GPIOD  ((GPIO_TypeDef  *)0x40020C00u)
#define GPIOE  ((GPIO_TypeDef  *)0x40021000u)
#define SPI2   ((SPI_TypeDef   *)0x40003800u)
#define TIM5   ((TIM_TypeDef   *)0x40000C00u)
#define TIM13  ((TIM_TypeDef   *)0x40001C00u)
#define UART4  ((USART_TypeDef *)0x40004C00u)
#define EXTI   ((EXTI_TypeDef  *)0x40013C00u)
#define SYSCFG ((SYSCFG_TypeDef*)0x40013800u)
#define FLASH      ((FLASH_TypeDef      *)0x40023C00u)
#define DMA1_LIFCR (*(volatile uint32_t *)0x40026008u)
#define DMA1_S2    ((DMA_Stream_TypeDef *)0x40026040u)

/* ---- FreedomTX <-> Radio CCMRAM Shared Memory (ABI 0x0103 @ 0x10000000) ---- */
typedef struct {
    volatile uint8_t  data[256];
    volatile uint32_t head;
    volatile uint32_t tail;
} CrsfFifo256;

typedef struct {
    void (*exti15_10_isr)(void);
    void (*tim13_isr)(void);
    void *reserved_08;
    uint32_t (*co_wait_flag)(uint8_t id, uint32_t timeout);
    uint32_t (*co_clear_flag)(uint8_t id);
    void (*dma1_stream2_isr)(void);
} RadioIrqVtable;

typedef struct {
    volatile uint32_t abi_version;         /* +0x000: 0x00000103 */
    RadioIrqVtable   *vtable;              /* +0x004 */
    volatile uint8_t  co_flags[10];        /* +0x008..0x011 */
    uint8_t           pad_12[2];           /* +0x012..0x013 */
    volatile uint32_t ctrl_flags;          /* +0x014: bit1=shutdown */
    uint8_t           reserved_18[0x40];   /* +0x018..0x057 */
    CrsfFifo256       tx_to_host;          /* +0x058..0x15F */
    CrsfFifo256       rx_from_host;        /* +0x160..0x267 */
    uint8_t           reserved_268[0x100]; /* +0x268..0x367 */
    volatile int16_t  aux_status[4];       /* +0x368..0x36F */
    volatile uint8_t  mode_bits;           /* +0x370 */
    uint8_t           pad_371[3];          /* +0x371..0x373 */
    volatile int32_t  channel_outputs[16]; /* +0x374..0x3B3: live -1024..+1024 */
} TbsSharedMem;

_Static_assert(offsetof(TbsSharedMem, tx_to_host)      == 0x058u, "tx_to_host offset");
_Static_assert(offsetof(TbsSharedMem, rx_from_host)    == 0x160u, "rx_from_host offset");
_Static_assert(offsetof(TbsSharedMem, mode_bits)       == 0x370u, "mode_bits offset");
_Static_assert(offsetof(TbsSharedMem, channel_outputs) == 0x374u, "channel_outputs offset");

#define SHARED ((TbsSharedMem *)0x10000000u)

/* ---- Inline GPIO & Timing Helpers ---- */
static inline void gpio_mode(GPIO_TypeDef *g, uint32_t pin, uint32_t mode) {
    uint32_t sh = pin * 2u;
    g->MODER = (g->MODER & ~(3u << sh)) | ((mode & 3u) << sh);
}

static inline void gpio_speed(GPIO_TypeDef *g, uint32_t pin, uint32_t spd) {
    uint32_t sh = pin * 2u;
    g->OSPEEDR = (g->OSPEEDR & ~(3u << sh)) | ((spd & 3u) << sh);
}

static inline void gpio_pupd(GPIO_TypeDef *g, uint32_t pin, uint32_t pupd) {
    uint32_t sh = pin * 2u;
    g->PUPDR = (g->PUPDR & ~(3u << sh)) | ((pupd & 3u) << sh);
}

static inline void gpio_af(GPIO_TypeDef *g, uint32_t pin, uint32_t af) {
    uint32_t idx = (pin >= 8u) ? 1u : 0u;
    uint32_t sh  = (pin & 7u) * 4u;
    g->AFR[idx] = (g->AFR[idx] & ~(0xFu << sh)) | ((af & 0xFu) << sh);
}

static inline uint32_t mambo_micros(void) {
    return TIM5->CNT;
}

static inline void mambo_delay_us(uint32_t us) {
    uint32_t t0 = TIM5->CNT;
    while ((uint32_t)(TIM5->CNT - t0) < us) {
        __asm__ volatile ("nop");
    }
}

#endif /* MAMBO_REGS_H */
