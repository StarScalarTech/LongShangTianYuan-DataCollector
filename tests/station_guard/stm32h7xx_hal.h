#include <stdint.h>
typedef struct {struct {uint32_t BaudRate;} Init;} UART_HandleTypeDef;
typedef int IRQn_Type;
enum { HAL_OK, USART1_IRQn, USART3_IRQn };
static uint32_t tick;
#define HAL_GetTick() tick
#define HAL_NVIC_SetPriority(...)
#define HAL_NVIC_EnableIRQ(...)
#define HAL_NVIC_DisableIRQ(...)
#define HAL_UART_IRQHandler(...)
#define __HAL_UART_SEND_REQ(...)
#define __HAL_UART_CLEAR_FLAG(...)
#define HAL_UART_Receive_IT(...) 0
#define HAL_UART_Transmit_IT(...) 0
#define HAL_RS485Ex_Init(...) 0
#define HAL_UART_Abort(...)
typedef int TIM_HandleTypeDef;
