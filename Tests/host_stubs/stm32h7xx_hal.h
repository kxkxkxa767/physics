#ifndef STM32H7XX_HAL_H
#define STM32H7XX_HAL_H

#include <stdint.h>

typedef enum
{
    HAL_OK = 0x00U,
    HAL_ERROR = 0x01U,
    HAL_BUSY = 0x02U,
    HAL_TIMEOUT = 0x03U
} HAL_StatusTypeDef;

typedef struct { void *Instance; } ADC_HandleTypeDef;
typedef struct { void *Instance; } TIM_HandleTypeDef;
typedef struct { void *Instance; } UART_HandleTypeDef;

#define ADC_CALIB_OFFSET 0U
#define ADC_SINGLE_ENDED 0U

HAL_StatusTypeDef HAL_ADCEx_Calibration_Start(ADC_HandleTypeDef *hadc,
                                               uint32_t mode,
                                               uint32_t single_diff);
HAL_StatusTypeDef HAL_ADC_Start_DMA(ADC_HandleTypeDef *hadc,
                                    uint32_t *data,
                                    uint32_t length);
HAL_StatusTypeDef HAL_ADC_Stop_DMA(ADC_HandleTypeDef *hadc);
HAL_StatusTypeDef HAL_TIM_Base_Start(TIM_HandleTypeDef *htim);
HAL_StatusTypeDef HAL_TIM_Base_Stop(TIM_HandleTypeDef *htim);
HAL_StatusTypeDef HAL_UART_Transmit_IT(UART_HandleTypeDef *huart,
                                      const uint8_t *data,
                                      uint16_t length);
HAL_StatusTypeDef HAL_UART_Receive_IT(UART_HandleTypeDef *huart,
                                     uint8_t *data,
                                     uint16_t length);

void Exp1Host_RecordInvalidate(void *address, int32_t length);
void Exp1Host_RecordCleanInvalidate(void *address, int32_t length);

static inline void SCB_InvalidateDCache_by_Addr(void *address, int32_t length)
{
    Exp1Host_RecordInvalidate(address, length);
}

static inline void SCB_CleanInvalidateDCache_by_Addr(void *address, int32_t length)
{
    Exp1Host_RecordCleanInvalidate(address, length);
}

#endif
