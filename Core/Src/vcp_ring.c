#include "vcp_ring.h"
#include <stdio.h>
#include <string.h>

#define RX_SIZE 65536U
#define TX_SIZE 32768U
#define RX_ERRORS (USART_ISR_ORE|USART_ISR_NE|USART_ISR_FE|USART_ISR_PE)
static uint8_t rx_mem[RX_SIZE], tx_mem[TX_SIZE];
/* Single producer/single consumer. Aligned monotonic counters wrap modulo 2^32. */
static volatile uint32_t rx_in, rx_out, tx_in, tx_out;
static volatile struct {
  uint32_t rx, tx, dropped, ore, frame, noise, parity, rx_peak, tx_peak, stalls, faults;
} vcp_stats;
static uint32_t seen_faults;

void Vcp_Init(void)
{
  HAL_NVIC_SetPriority(USART2_IRQn, 5, 0);
  USART2->ICR=USART_ICR_ORECF|USART_ICR_FECF|USART_ICR_NECF|USART_ICR_PECF;
  SET_BIT(USART2->CR3,USART_CR3_EIE);
  SET_BIT(USART2->CR1,USART_CR1_RXNEIE_RXFNEIE);
  HAL_NVIC_EnableIRQ(USART2_IRQn);
}

void USART2_IRQHandler(void)
{
  uint32_t flags=USART2->ISR;
  if (flags & RX_ERRORS) {
    USART2->ICR=flags & RX_ERRORS;
    if(flags & USART_ISR_ORE) ++vcp_stats.ore;
    if(flags & USART_ISR_NE) ++vcp_stats.noise;
    if(flags & USART_ISR_FE) ++vcp_stats.frame;
    if(flags & USART_ISR_PE) ++vcp_stats.parity;
    ++vcp_stats.faults;
  }
  for (unsigned budget=32; budget && (USART2->ISR & USART_ISR_RXNE_RXFNE); --budget) {
    uint8_t c=(uint8_t)USART2->RDR;
    uint32_t used=rx_in-rx_out;
    ++vcp_stats.rx;
    if (used>=RX_SIZE) {
      ++vcp_stats.dropped;
      ++vcp_stats.faults;
    } else {
      rx_mem[rx_in & (RX_SIZE-1U)]=c;
      __DMB();
      ++rx_in;
      if (used+1U>vcp_stats.rx_peak) vcp_stats.rx_peak=used+1U;
    }
  }
  for (unsigned budget=32; budget && tx_out!=tx_in && (USART2->ISR & USART_ISR_TXE_TXFNF); --budget) {
    __DMB();
    USART2->TDR=tx_mem[tx_out & (TX_SIZE-1U)];
    ++tx_out;
    ++vcp_stats.tx;
  }
  if (tx_out==tx_in) CLEAR_BIT(USART2->CR1,USART_CR1_TXEIE_TXFNFIE);
}

/* -1 invalidates the partial frame after a hardware or software loss. */
int Vcp_Get(uint8_t *byte)
{
  if (seen_faults!=vcp_stats.faults) {
    seen_faults=vcp_stats.faults;
    rx_out=rx_in;
    return -1;
  }
  if (rx_in==rx_out) return 0;
  __DMB();
  *byte=rx_mem[rx_out & (RX_SIZE-1U)];
  __DMB();
  ++rx_out;
  return 1;
}

HAL_StatusTypeDef Vcp_Read(uint8_t *data, uint16_t size, uint32_t timeout)
{
  uint32_t start=HAL_GetTick();
  while (size) {
    int rc=Vcp_Get(data);
    if (rc<0) return HAL_ERROR;
    if (rc) { ++data; --size; }
    else if (HAL_GetTick()-start>=timeout) return HAL_TIMEOUT;
  }
  return HAL_OK;
}

/* Copy complete writes before publishing the head; callers can reuse their buffer. */
static void copy_tx(uint32_t pos, const uint8_t *data, uint32_t size)
{
  if (!size) return;
  uint32_t offset=pos & (TX_SIZE-1U);
  uint32_t first=TX_SIZE-offset;
  if (first>size) first=size;
  memcpy(tx_mem+offset,data,first);
  if(size>first) memcpy(tx_mem,data+first,size-first);
}

HAL_StatusTypeDef Vcp_Write(const uint8_t *data, uint16_t size, uint32_t timeout)
{
  return Vcp_Frame(data,size,NULL,0,timeout);
}

HAL_StatusTypeDef Vcp_Frame(const void *head, uint16_t h, const void *body, uint16_t b, uint32_t timeout)
{
  uint32_t start=HAL_GetTick(), size=(uint32_t)h+b;
  if (size>TX_SIZE || (h && !head) || (b && !body)) return HAL_ERROR;
  while (tx_in-tx_out>TX_SIZE-size) {
    if (HAL_GetTick()-start>=timeout) { ++vcp_stats.stalls; return HAL_TIMEOUT; }
  }
  copy_tx(tx_in,head,h);
  copy_tx(tx_in+h,body,b);
  __DMB();
  tx_in+=size;
  uint32_t used=tx_in-tx_out;
  if(used>vcp_stats.tx_peak) vcp_stats.tx_peak=used;
  SET_BIT(USART2->CR1,USART_CR1_TXEIE_TXFNFIE);
  return HAL_OK;
}

void Vcp_Report(char *out, unsigned size)
{
  snprintf(out,size,"{\"rx\":%lu,\"tx\":%lu,\"drop\":%lu,\"ore\":%lu,\"fe\":%lu,"
    "\"ne\":%lu,\"pe\":%lu,\"rx_peak\":%lu,\"tx_peak\":%lu,\"tx_timeout\":%lu}",
    (unsigned long)vcp_stats.rx,(unsigned long)vcp_stats.tx,(unsigned long)vcp_stats.dropped,
    (unsigned long)vcp_stats.ore,(unsigned long)vcp_stats.frame,(unsigned long)vcp_stats.noise,
    (unsigned long)vcp_stats.parity,(unsigned long)vcp_stats.rx_peak,(unsigned long)vcp_stats.tx_peak,
    (unsigned long)vcp_stats.stalls);
}
