#!/bin/sh
# Invoked in a temporary SDK directory after verification of the v223a ZIP.
# ed line numbers refer to the unmodified v223a file, so edits run bottom-up.
set -eu
export LC_ALL=C

# Wipe each consumed USB RX byte.
ed -s core/HardwareSerial.cpp <<'ED'
515a
    _rx_buffer[_rx_buffer_tail] = 0; // Do not retain consumed USB credentials in the RX ring.
.
w
q
ED

# This firmware uses the data flash only. Bound the FCU waits, restrict the
# writable banks and propagate blank-check and read-mode failures to callers.
ed -s lib/EEPROM/utility/r_flash_api_rx600.c <<'ED'
824,826c
    if (!fcu_ready()) return FLASH_FAILURE;
.
792a
    return status;
.
790a
    FLASH.DFLWE1.WORD = 0xe100;
.
784,787c
    if (!in_read_mode()) return FLASH_FAILURE;
.
755,757c
    uint8_t status = FLASH_SUCCESS;
    if (!fcu_ready()) {
        FLASH.FRESETR.WORD = 0xcc01;
        delayMicroseconds(50);
        FLASH.FRESETR.WORD = 0xcc00;
        g_fcu_pclk_command = 0;
        status = FLASH_FAILURE;
    }
.
752s/static void/static uint8_t/
577,654d
571c
    return result == FLASH_SUCCESS ? blank_status : -1;
.
560c
    if (flash_exit_pe_mode(fcubpOpe) != FLASH_SUCCESS) result = FLASH_FAILURE;
.
557c
    int blank_status = result == FLASH_SUCCESS ? (FLASH.DFLBCSTAT.WORD & 1u) : -1;
.
547c
    if (!fcu_ready()) result = FLASH_FAILURE;
.
521s/^bool /int /
498c
    if (flash_exit_pe_mode(fcubpOpe) != FLASH_SUCCESS) result = FLASH_FAILURE;
.
480,482c
            if (!fcu_ready()) { result = FLASH_FAILURE; break; }
.
452s/0xe1ff/0xe180/
451s/0x1eff/0x1e00/
327,418d
314c
    if (flash_exit_pe_mode(fcubpOpe) != FLASH_SUCCESS) result = FLASH_FAILURE;
.
301,303c
        if (!fcu_ready()) result = FLASH_FAILURE;
.
294s/0xe1ff/0xe180/
293s/0x1eff/0x1e00/
210,268d
169,172c
        if (!in_read_mode()) return FLASH_FAILURE;
.
134a
static bool fcu_ready(void)
{
    volatile uint32_t remaining = WAIT_MAX_ERASE;
    while (!FLASH.FSTATR0.BIT.FRDY && remaining > 0) --remaining;
    return FLASH.FSTATR0.BIT.FRDY != 0;
}

static bool in_read_mode(void)
{
    unsigned remaining = 1000;
    while (FLASH.FENTRYR.WORD && remaining > 0) --remaining;
    return FLASH.FENTRYR.WORD == 0;
}

.
120s/static void/static uint8_t/
117d
w
q
ED
ed -s lib/EEPROM/utility/r_flash_api_rx600.h <<'ED'
39s/^bool /int /
37d
35d
w
q
ED

# T4 handles outbound TCP. The sketch handles UDP and polls the MAC.
ed -s lib/Ethernet/utility/T4_src/t4define.h <<'ED'
11d
7d
5d
w
q
ED
ed -s lib/Ethernet/utility/driver/phy.c <<'ED'
38s/arduino\.h/Arduino.h/
w
q
ED
ed -s lib/Ethernet/utility/driver/r_ether.c <<'ED'
1133d
718s/uint32_t/volatile uint32_t/
572a
            }
.
571,572s/^/    /
570c
            {
.
569s/ether_do_link(\(.*\));/if (ether_do_link(\1) == R_ETHER_OK)/
488,489c
        __asm__ volatile ("" ::: "memory");
        app_tx_desc->status = (app_tx_desc->status & TDLE) | TFP1 | TFP0 | TACT;
.
385,387c
            /* Hand the descriptor back to DMA in one ownership transition. */
            app_rx_desc->status = (app_rx_desc->status & RDLE) | RACT;
.
49,52d
w
q
ED
ed -s lib/Ethernet/utility/driver/r_ether_local.h <<'ED'
132,140s/__evenaccess/volatile/
43s/(1)/(4)/
w
q
ED

# Keep the RTC subclock running across a powered restart.
ed -s rx63n/hardware_setup.cpp <<'ED'
29,31d
w
q
ED

# USB loader entry point and aligned DMA sections in RAM.
ed -s linker_script_bin.ld <<'ED'
105,115s/^\([[:space:]]*\._[A-Z_]*\) :/\1 (NOLOAD) : ALIGN(32)/
10a
        /* The USB loader enters the image at its first instruction. */
        KEEP(*reset_program.o(.text))
.
w
q
ED
