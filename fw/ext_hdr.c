/* 052: Kopf des ext-Images (erste 16 Byte ab 0xC3000, link.ld .ext). Länge und CRC trägt ext_pack.py nach dem Linken ein. */
#include <stdint.h>
#include "ext_load.h"
__attribute__((used, section(".ext.hdr")))
const ext_hdr_t EXT_HDR = { EXT_MAGIC, 0u, 0u, 0xFFFFFFFFu };
