#!/bin/sh
set -eu

fail()
{
  echo "PRE-FLASH CHECK FAILED: $1" >&2
  exit 1
}

channels="$(rg -o 'sConfig\.Channel = ADC_CHANNEL_[0-9]+;' Core/Src/adc.c \
  | sed -E 's/.*ADC_CHANNEL_([0-9]+);/\1/' | paste -sd, -)"
[ "$channels" = "3,4,5,10,16,18" ] \
  || fail "ADC ranks are [$channels], expected [3,4,5,10,16,18]"

sampling_times="$(rg -o 'sConfig\.SamplingTime = ADC_SAMPLETIME_[A-Z0-9_]+' Core/Src/adc.c \
  | sed -E 's/.*= //' | sort -u)"
[ "$sampling_times" = "ADC_SAMPLETIME_64CYCLES_5" ] \
  || fail "ADC sampling settings are [$sampling_times], expected only 64.5 cycles"

rg -q 'hadc1\.Init\.NbrOfConversion = 6;' Core/Src/adc.c \
  || fail "ADC conversion count is not 6"
rg -q 'hadc1\.Init\.ExternalTrigConv = ADC_EXTERNALTRIG_T2_TRGO;' Core/Src/adc.c \
  || fail "ADC trigger is not TIM2 TRGO"
rg -q 'hadc1\.Init\.ClockPrescaler = ADC_CLOCK_ASYNC_DIV1;' Core/Src/adc.c \
  || fail "ADC asynchronous prescaler is not DIV1"
rg -q 'PeriphClkInitStruct\.PLL2\.PLL2M = 5;' Core/Src/adc.c \
  || fail "ADC PLL2M is not 5"
rg -q 'PeriphClkInitStruct\.PLL2\.PLL2N = 50;' Core/Src/adc.c \
  || fail "ADC PLL2N is not 50"
rg -q 'PeriphClkInitStruct\.PLL2\.PLL2P = 25;' Core/Src/adc.c \
  || fail "ADC PLL2P is not 25 (10 MHz ADC kernel required)"
rg -q 'RCC\.ADCFreq_Value=10000000' physics.ioc \
  || fail "CubeMX ADC kernel clock is not 10 MHz"
rg -q 'hdma_adc1\.Init\.Mode = DMA_CIRCULAR;' Core/Src/adc.c \
  || fail "ADC DMA is not circular"
rg -q 'hdma_adc1\.Init\.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;' Core/Src/adc.c \
  || fail "ADC DMA memory width is not half-word"
rg -q 'htim2\.Init\.Prescaler = 0;' Core/Src/tim.c \
  || fail "TIM2 prescaler is not 0"
rg -q 'htim2\.Init\.Period = 44999;' Core/Src/tim.c \
  || fail "TIM2 period is not 44999"
rg -q 'sMasterConfig\.MasterOutputTrigger = TIM_TRGO_UPDATE;' Core/Src/tim.c \
  || fail "TIM2 TRGO is not Update"
rg -q 'huart1\.Init\.BaudRate = 1500000;' Core/Src/usart.c \
  || fail "USART1 baud rate is not 1,500,000"
rg -q '\.dma_buffer 0x24018000' STM32H723xG_flash.ld \
  || fail "linker .dma_buffer is not fixed at 0x24018000"

tool_prefix="/opt/ST/STM32CubeCLT_1.21.0/GNU-tools-for-STM32/bin"
nm_tool="$tool_prefix/arm-none-eabi-nm"
if [ -x "$nm_tool" ]; then
  for elf_path in build/Debug/physics.elf build/Release/physics.elf; do
    if [ -f "$elf_path" ]; then
      dma_symbol="$($nm_tool -n "$elf_path" | awk '$3 == "exp1_adc_dma_buffer" {print $1}')"
      [ "$dma_symbol" = "24018000" ] \
        || fail "$elf_path DMA buffer is 0x$dma_symbol, expected 0x24018000"
    fi
  done
fi

echo "Pre-flash configuration check passed."
echo "ADC: 10 MHz, ranks 3,4,5,10,16,18; TIM2: 6000 Hz; USART1: 1,500,000 baud."
echo "DMA buffer: cacheable D1 AXI SRAM at 0x24018000."
