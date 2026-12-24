/* SPDX-License-Identifier: MIT */
#include <vitagxm/vitagxm_starter.h>
#include "vgxm_starter_data.h"

VgxmBank *vgxm_starter_bank_open(void) {
    return vgxm_bank_load_mem(kVgxmStarterBankGxb, sizeof(kVgxmStarterBankGxb));
}
