#pragma once

// Text of esp_pm_dump_locks() with CONFIG_PM_PROFILING, laid out with the exact printf formats of ESP-IDF v5.5.4
// (esp_pm/pm_locks.c esp_pm_dump_locks, esp_pm/pm_impl.c esp_pm_impl_dump_stats; times chosen, not captured on a
// device): the locks list, then the "Mode stats" table.  Data for the native tests of core_cpu_load pm_stats.h.

namespace pmdump
{

// Automatic clock without light sleep (no SLEEP row): three modes summing to 1790122334 us.
constexpr const char *kAutoNoSleep =
    "Time since bootup: 1790122334 us\n"
    "Lock stats:\n"
    "Name            Type            Arg    Active    Total_count    Time(us)        Time(%) \n"
    "wifi            CPU_FREQ_MAX    0      1         15             456789012       25 %\n"
    "\n"
    "Mode stats:\n"
    "Mode      CPU_freq    Time(us)    Time(%)   \n"
    "APB_MIN   80 M        1234567890  68%\n"
    "APB_MAX   80 M        98765432    5 %\n"
    "CPU_MAX   240M        456789012   25%\n";

// Light sleep enabled: four rows and the sleep counters after the table.
constexpr const char *kWithSleep =
    "Time since bootup: 4000000 us\n"
    "Lock stats:\n"
    "Name            Type            Arg    Active    Total_count    Time(us)        Time(%) \n"
    "\n"
    "Mode stats:\n"
    "Mode      CPU_freq    Time(us)    Time(%)   \n"
    "SLEEP     40 M        1000000     25%\n"
    "APB_MIN   40 M        1000000     25%\n"
    "APB_MAX   80 M        0           0 %\n"
    "CPU_MAX   160M        2000000     50%\n"
    "\n"
    "Sleep stats:\n"
    "light_sleep_counts:12  light_sleep_reject_counts:0\n";

// The lock table of an image with the CLU emulation, Ethernet and the clock on automatic: the locks found by static
// analysis of the image (rtos0/rtos1 of esp_pm_impl_init, the UART driver, the AES DMA pair), newest first as the
// list prints them; aes_cpu, aes_sleep and rtos0 held now.  Times chosen (1058 s since boot), not captured.
constexpr const char *kClcLocks =
    "Time since bootup: 1058123456 us\n"
    "Lock stats:\n"
    "Name            Type            Arg    Active    Total_count    Time(us)        Time(%) \n"
    "aes_cpu         CPU_FREQ_MAX    0      1         37             1050234567      100%\n"
    "aes_sleep       NO_LIGHT_SLEEP  0      1         37             1050234567      100%\n"
    "uart_driver     APB_FREQ_MAX    0      0         212            76543           1  %\n"
    "rtos1           CPU_FREQ_MAX    0      0         48211          31744001        4  %\n"
    "rtos0           CPU_FREQ_MAX    0      1         90577          95231987        10 %\n"
    "\n"
    "Mode stats:\n"
    "Mode      CPU_freq    Time(us)    Time(%)   \n"
    "APB_MIN   80 M        81457       1 %\n"
    "APB_MAX   80 M        0           0 %\n"
    "CPU_MAX   240M        1058041999  100%\n";

} // namespace pmdump
