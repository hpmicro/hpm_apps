/*
 * EtherCAT FoE service used while bootuser has no valid application to run.
 * This is the bootuser path from hpm5e_ecat_stepper2.0, kept independent of
 * the four-motor CiA402 application so it has no core1 or motor dependency.
 */
#include <stdio.h>

#include "board.h"
#include "applInterface.h"
#include "hpm_ecat_hw.h"
#include "hpm_ecat_foe.h"

#include "ecat_foe.h"
#include "ecat_foe_support.h"
#include "cia402appl.h"

extern bool foe_reset_request;

int hpm_ecat_foe_init(void)
{
    return 0;
}

int hpm_ecat_foe_task(void)
{
    hpm_stat_t stat;

    board_init_ethercat(HPM_ESC);
    board_init_switch_led();
    printf("bootuser: EtherCAT FoE recovery\r\n");

    stat = ecat_hardware_init(HPM_ESC);
    if (stat != status_success) {
        printf("bootuser: ESC/EEPROM/PHY init failed\r\n");
        return -1;
    }

    MainInit();

    stat = foe_support_init();
    if (stat != status_success) {
        printf("bootuser: FoE flash init failed\r\n");
        return -1;
    }

    pAPPL_FoeRead = foe_read;
    pAPPL_FoeReadData = foe_read_data;
    pAPPL_FoeWrite = foe_write;
    pAPPL_FoeWriteData = foe_write_data;

#if defined(ESC_EEPROM_EMULATION) && ESC_EEPROM_EMULATION
    pAPPL_EEPROM_Read = ecat_eeprom_emulation_read;
    pAPPL_EEPROM_Write = ecat_eeprom_emulation_write;
    pAPPL_EEPROM_Reload = ecat_eeprom_emulation_reload;
    pAPPL_EEPROM_Store = ecat_eeprom_emulation_store;
#endif

    APPL_GenerateMapping(&nPdInputSize, &nPdOutputSize);
    bRunApplication = TRUE;

    while (bRunApplication == TRUE) {
        if (foe_reset_request) {
            printf("bootuser: FoE update complete, resetting\r\n");
            foe_support_soc_reset();
        }
        MainLoop();
    }

    return 0;
}


