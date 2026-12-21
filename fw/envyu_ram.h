/* 052: gemeinsamer RAM-Zustand von Sicherheitsnetz (guard.c), ext-Lader (usbup.c) und loop_boot.
 * Liegt in den letzten 16 Byte des usbup-Bereichs (0x1FFFB000…0x1FFFB3FF), up_t muss davor enden (Prüfung in usbup.c).
 * Nach dem Einschalten zufällig → sn_guard setzt ihn bei JEDEM Start (Lehre aus 043). */
#ifndef ENVYU_RAM_H
#define ENVYU_RAM_H
#include <stdint.h>
#define ENV_RAM       0x1FFFB3F0u
#define ENV_MAIN_BAD  0x4D424144u     /* nur dieser Wert heißt „Hauptbild beschädigt“, zufälliger RAM = gut (Tests) */
typedef struct { uint32_t main_bad, state, res, ms; } env_t;
#ifdef HOST_TEST
extern env_t host_env;
#define ENV (&host_env)
#else
#define ENV ((volatile env_t *)ENV_RAM)
#endif
#endif
