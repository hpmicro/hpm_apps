/*
* This source file is part of the EtherCAT Slave Stack Code licensed by Beckhoff Automation GmbH & Co KG, 33415 Verl, Germany.
* The corresponding license agreement applies. This hint shall not be removed.
* https://www.beckhoff.com/media/downloads/slave-stack-code/ethercat_ssc_license.pdf
*/

/**
\addtogroup CiA402appl CiA402 Sample Application
@{
*/

/**
\file cia402appl.c
\author EthercatSSC@beckhoff.com
\brief Implementation
This file contains all ciA402 specific functions

\version 5.13

<br>Changes to version V5.12:<br>
V5.13 CIA402 2: write profile info to 0xF010.x bit15-0 (was bit16-31 before)<br>
V5.13 CIA402 3: change define "CIA402_DEVICE" to "CiA402_SAMPLE_APPLICATION"<br>
<br>Changes to version V5.11:<br>
V5.12 COE3: update entry access right handling<br>
<br>Changes to version V5.10:<br>
V5.11 ECAT11: create application interface function pointer, add eeprom emulation interface functions<br>
<br>Changes to version V5.01:<br>
V5.10 CIA402 1: Update complete access handling for 0xF030<br>
V5.10 ECAT6: Add "USE_DEFAULT_MAIN" to enable or disable the main function<br>
<br>Changes to version V5.0:<br>
V5.01 ESC2: Add missed value swapping<br>
<br>Changes to version V4.40:<br>
V5.0 CIA402 1: Syntax bugfix in dummy motion controller<br>
V5.0 CIA402 2: Handle 0xF030/0xF050 in correlation do PDO assign/mapping objects<br>
V5.0 CIA402 3: Trigger dummy motion controller if valid mode of operation is set.<br>
V5.0 CIA402 4: Change Axes structure handling and resources allocation.<br>
V5.0 ECAT2: Create generic application interface functions. Documentation in Application Note ET9300.<br>
<br>Changes to version V4.30:<br>
V4.40 CoE 6: add AL Status code to Init functions<br>
V4.40 CIA402 2: set motion control trigger depending on "Synchronisation", "mode of operation" and "cycle time"<br>
V4.40 CIA402 1: change behaviour and name of bit12 of the status word (0x6041) (WG CIA402 24.02.2010)<br>
V4.30 : create file (state machine; handling state transition options; input feedback)
*/

/*-----------------------------------------------------------------------------------------
------
------    Includes
------
-----------------------------------------------------------------------------------------*/
#include "ecat_def.h"
#include <stdio.h>
#include <string.h>

/*ECATCHANGE_START(V5.13) CIA402 3*/
/*ECATCHANGE_END(V5.13) CIA402 3*/

#include "applInterface.h"


#include "coeappl.h"

#define _CiA402_
#include "cia402appl.h"
#undef _CiA402_

#if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
#include "bldc_foc.h"
#include "motor_ipc_shm.h"
/* HPM_MOD START - deferred diagnostics.  This file's application code runs
 * inside the EtherCAT ISR in the synchronous configurations, so it must not
 * call printf(); it queues lines through diag_log instead.
 * HPM_MOD 起始：延迟诊断。本文件的应用代码在同步配置下运行于 EtherCAT 中断内，
 * 因此不能调用 printf()，只能经 diag_log 入队。 */
#include "diag_log.h"
/* HPM_MOD END */

/* HPM_MOD START - axis-count contract.  MAX_AXES indexes LocalAxes[] and the
 * CiA402 objects; MOTOR_SHIM_MAX_MOTORS indexes the shim state and the shared
 * command block.  They must agree: an axis that exists in one and not the
 * other is a silent out-of-bounds write.  Binding them here turns that into a
 * build failure.  ;轴数契约。两者必须一致，否则单边存在的轴会变成越界写。 */
MOTOR_IPC_STATIC_ASSERT(cia402_max_axes_matches_shim,
                        MAX_AXES == MOTOR_SHIM_MAX_MOTORS);
/* HPM_MOD END */

extern volatile UINT8 gbIsrOutputEventFlag;
#endif


/*--------------------------------------------------------------------------------------
------
------    local types and defines
------
--------------------------------------------------------------------------------------*/

/*-----------------------------------------------------------------------------------------
------
------    local variables and constants
------
-----------------------------------------------------------------------------------------*/
TCiA402Axis       LocalAxes[MAX_AXES];
/*-----------------------------------------------------------------------------------------
------
------    application specific functions
------
-----------------------------------------------------------------------------------------*/

/////////////////////////////////////////////////////////////////////////////////////////
/**
 \return    0               Init CiA402 device successful
            ALSTATUSCODE_XX Init CiA402 device failed

 \brief    This function initializes the Axes structures
*////////////////////////////////////////////////////////////////////////////////////////
UINT16 CiA402_Init(void)
{
    UINT16 result = 0;
    UINT16 AxisCnt = 0;
    UINT16 j = 0;
    UINT32 ObjectOffset = 0x800;
    UINT8 PDOOffset = 0x10;

    for(AxisCnt = 0; AxisCnt < MAX_AXES ; AxisCnt++)
    {
        /*Reset Axis buffer*/
        HMEMSET(&LocalAxes[AxisCnt],0,SIZEOF(TCiA402Axis));

        LocalAxes[AxisCnt].bAxisIsActive = FALSE;
        LocalAxes[AxisCnt].bBrakeApplied = TRUE;
        LocalAxes[AxisCnt].bLowLevelPowerApplied = TRUE;
        LocalAxes[AxisCnt].bHighLevelPowerApplied = FALSE;
        LocalAxes[AxisCnt].bAxisFunctionEnabled = FALSE;
        LocalAxes[AxisCnt].bConfigurationAllowed = TRUE;

        LocalAxes[AxisCnt].i16State = STATE_NOT_READY_TO_SWITCH_ON;
        LocalAxes[AxisCnt].u16PendingOptionCode = 0x00;

        LocalAxes[AxisCnt].fCurPosition = 0;
        LocalAxes[AxisCnt].u32CycleTime = 0;


        /***********************************
            init objects
        *************************************/

        /*set default values*/
        HMEMCPY(&LocalAxes[AxisCnt].Objects,&DefCiA402ObjectValues,CIA402_OBJECTS_SIZE);

        /***set Object offset to PDO entries***/

        /*csv/csp RxPDO*/
        for (j = 0; j < LocalAxes[AxisCnt].Objects.sRxPDOMap0.u16SubIndex0; j++)
        {
            LocalAxes[AxisCnt].Objects.sRxPDOMap0.aEntries[j] += AxisCnt* (ObjectOffset << 16);
        }

        /*csp RxPDO*/
        for (j = 0; j < LocalAxes[AxisCnt].Objects.sRxPDOMap1.u16SubIndex0; j++)
        {
            LocalAxes[AxisCnt].Objects.sRxPDOMap1.aEntries[j] += AxisCnt* (ObjectOffset << 16);
        }

        /*csv RxPDO*/
        for (j = 0; j < LocalAxes[AxisCnt].Objects.sRxPDOMap2.u16SubIndex0; j++)
        {
            LocalAxes[AxisCnt].Objects.sRxPDOMap2.aEntries[j] += AxisCnt* (ObjectOffset << 16);
        }


        /*csv/csp TxPDO*/
        for (j = 0; j < LocalAxes[AxisCnt].Objects.sTxPDOMap0.u16SubIndex0; j++)
        {
            LocalAxes[AxisCnt].Objects.sTxPDOMap0.aEntries[j] += AxisCnt* (ObjectOffset << 16);
        }

        /*csp TxPDO*/
        for (j = 0; j < LocalAxes[AxisCnt].Objects.sTxPDOMap1.u16SubIndex0; j++)
        {
            LocalAxes[AxisCnt].Objects.sTxPDOMap1.aEntries[j] += AxisCnt* (ObjectOffset << 16);
        }

        /*csv TxPDO*/
        for (j = 0; j < LocalAxes[AxisCnt].Objects.sTxPDOMap2.u16SubIndex0; j++)
        {
            LocalAxes[AxisCnt].Objects.sTxPDOMap2.aEntries[j] += AxisCnt* (ObjectOffset << 16);
        }



        /***********************************
            init objects dictionary entries
        *************************************/
        LocalAxes[AxisCnt].ObjDic = (TOBJECT *) ALLOCMEM(SIZEOF(DefCiA402AxisObjDic));
        HMEMCPY(LocalAxes[AxisCnt].ObjDic,&DefCiA402AxisObjDic,SIZEOF(DefCiA402AxisObjDic));
        {
        TOBJECT OBJMEM *pDiCEntry = LocalAxes[AxisCnt].ObjDic;

        /*adapt Object index and assign Var pointer*/
        while(pDiCEntry->Index != 0xFFFF)
        {
            BOOL bObjectFound = TRUE;

            switch(pDiCEntry->Index)
            {
            case 0x1600:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.sRxPDOMap0;
                break;
            case 0x1601:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.sRxPDOMap1;
                break;
            case 0x1602:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.sRxPDOMap2;
                break;
            case 0x1A00:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.sTxPDOMap0;
                break;
            case 0x1A01:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.sTxPDOMap1;
                break;
            case 0x1A02:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.sTxPDOMap2;
                break;
            case 0x603F:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objErrorCode;
                break;
            case 0x6040:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objControlWord;
                break;
            case 0x6041:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objStatusWord;
                break;
            case 0x605A:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objQuickStopOptionCode;
                break;
            case 0x605B:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objShutdownOptionCode;
                break;
            case 0x605C:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objDisableOperationOptionCode;
                break;
            case 0x605E:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objFaultReactionCode;
                break;
            case 0x6060:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objModesOfOperation;
                break;
            case 0x6061:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objModesOfOperationDisplay;
                break;
            case 0x6064:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objPositionActualValue;
                break;
            case 0x606C:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objVelocityActualValue;
                break;
            case 0x6077:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objTorqueActualValue;
                break;
            case 0x607A:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objTargetPosition;
                break;
            case 0x607D:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objSoftwarePositionLimit;
                break;
            case 0x6085:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objQuickStopDeclaration;
                break;
            case 0x60C2:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objInterpolationTimePeriod;
                break;
            case 0x60FF:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objTargetVelocity;
                break;
            case 0x6502:
                pDiCEntry->pVarPtr = &LocalAxes[AxisCnt].Objects.objSupportedDriveModes;
                break;
            default :
                bObjectFound = FALSE;
            break;
            }//switch(pDiCEntry->Index)

            /*increment object index*/
            if (pDiCEntry->Index >= 0x1400 && pDiCEntry->Index <= 0x1BFF)    //PDO region
            {
                pDiCEntry->Index += AxisCnt* PDOOffset;
            }
            else
            {
                pDiCEntry->Index += AxisCnt* (UINT16)ObjectOffset;
            }

            pDiCEntry++;
        }//while(pDiCEntry->Index != 0xFFFF)

        }
    }// for "all active axes"

    return result;
}
/////////////////////////////////////////////////////////////////////////////////////////
/**
 \brief    CiA402_DeallocateAxis
 \brief    Remove all allocated axes resources
*////////////////////////////////////////////////////////////////////////////////////////
void CiA402_DeallocateAxis(void)
{
    UINT8 cnt = 0;

    for(cnt = 0 ; cnt < MAX_AXES ; cnt++)
    {
    /*Remove object dictionary entries*/
    if(LocalAxes[cnt].ObjDic != NULL)
    {
        TOBJECT OBJMEM *pEntry = LocalAxes[cnt].ObjDic;

        while(pEntry->Index != 0xFFFF)
        {
            COE_RemoveDicEntry(pEntry->Index);

            pEntry++;
        }

        FREEMEM(LocalAxes[cnt].ObjDic);
        /* HPM_MOD - clear the pointer.  Without this a second call to
         * CiA402_DeallocateAxis() frees the same block again, which is a
         * double free, and the loop above walks freed memory.
         * HPM_MOD：清空指针。否则再次调用 CiA402_DeallocateAxis() 会二次释放同一块内存，
         * 且上面的循环会遍历已释放的内存。 */
        LocalAxes[cnt].ObjDic = NULL;
    }
    }

    /* HPM_MOD - these are global, not per-axis: setting them inside the loop
     * just repeated the same two stores MAX_AXES times.
     * HPM_MOD：这两个量是全局的、不是逐轴的，写在循环里只是把同样的两次存储重复了
     * MAX_AXES 遍。 */
    nPdOutputSize = 0;
    nPdInputSize = 0;

}
/////////////////////////////////////////////////////////////////////////////////////////
/**
 \brief    CiA402-Statemachine
        This function handles the state machine for devices using the CiA402 profile.
        called cyclic from MainLoop()
        All described transition numbers are referring to the document
        "ETG Implementation Guideline for the CiA402 Axis Profile" located on the EtherCAT.org download section

*////////////////////////////////////////////////////////////////////////////////////////
void CiA402_StateMachine(void)
{
    TCiA402Axis *pCiA402Axis;
    UINT16 StatusWord = 0;
    UINT16 ControlWord6040 = 0;
    UINT16 counter = 0;

    for(counter = 0; counter < MAX_AXES;counter++)
    {
        if(!LocalAxes[counter].bAxisIsActive)
        {
            continue;
        }

        pCiA402Axis = &LocalAxes[counter];
        StatusWord = pCiA402Axis->Objects.objStatusWord;
        ControlWord6040 = pCiA402Axis->Objects.objControlWord;
#if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
        uint32_t axis_fault = motor_ipc_shm_get()->axis_fault[counter].reason;
        if (axis_fault != MOTOR_AXIS_FAULT_NONE) {
            pCiA402Axis->u16PendingOptionCode = 0U;
            pCiA402Axis->i16State = STATE_FAULT;
            pCiA402Axis->Objects.objErrorCode = MOTOR_AXIS_CIA402_ERROR_BASE | axis_fault;
            motor_disable(counter);
        }
#endif


        /*clear statusword state and controlword processed complete bits*/
        StatusWord &= ~(STATUSWORD_STATE_MASK | STATUSWORD_REMOTE);

        /*skip state state transition if the previous transition is pending*/
        if(pCiA402Axis->u16PendingOptionCode!= 0x0)
        {
            /* FW15: was 'return' which skips ALL remaining axes in multi-axis
             * systems.  Changed to 'continue' so one axis's pending transition
             * does not block state processing for other axes. */
            continue;
        }
        /*skip transition 1 and 2*/
        if (pCiA402Axis->i16State < STATE_READY_TO_SWITCH_ON && nAlStatus == STATE_OP)
        {
            pCiA402Axis->i16State = STATE_READY_TO_SWITCH_ON;
        }

        switch(pCiA402Axis->i16State)
        {
        case STATE_NOT_READY_TO_SWITCH_ON:
            StatusWord |= (STATUSWORD_STATE_NOTREADYTOSWITCHON);
            if(nAlStatus == STATE_OP)
            {
                // Automatic transition -> Communication shall be activated
                pCiA402Axis->i16State = STATE_SWITCH_ON_DISABLED; // Transition 1
            }
            else
            {
                /*
                CiA402 statemachine shall stay in "STATE_NOT_READY_TO_SWITCH_ON" if EtherCAT state is not OP.
                */
                pCiA402Axis->i16State = STATE_NOT_READY_TO_SWITCH_ON; // stay in current state
            }

            break;
        case STATE_SWITCH_ON_DISABLED:
            StatusWord |= (STATUSWORD_STATE_SWITCHEDONDISABLED);
            if ((ControlWord6040 & CONTROLWORD_COMMAND_SHUTDOWN_MASK) == CONTROLWORD_COMMAND_SHUTDOWN)
            {
                pCiA402Axis->i16State = STATE_READY_TO_SWITCH_ON; // Transition 2
            }
            break;
        case STATE_READY_TO_SWITCH_ON:
            StatusWord |= (STATUSWORD_STATE_READYTOSWITCHON);
            if (((ControlWord6040 & CONTROLWORD_COMMAND_QUICKSTOP_MASK) == CONTROLWORD_COMMAND_QUICKSTOP)
                || ((ControlWord6040 & CONTROLWORD_COMMAND_DISABLEVOLTAGE_MASK) == CONTROLWORD_COMMAND_DISABLEVOLTAGE))
            {
                pCiA402Axis->i16State = STATE_SWITCH_ON_DISABLED; // Transition 7
            } 
            else if (((ControlWord6040 & CONTROLWORD_COMMAND_SWITCHON_MASK) == CONTROLWORD_COMMAND_SWITCHON) ||
                    ((ControlWord6040 & CONTROLWORD_COMMAND_SWITCHON_ENABLEOPERATION_MASK) == CONTROLWORD_COMMAND_SWITCHON_ENABLEOPERATION))
                {
                    #if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                    motor_enable(counter);
                    #endif
                    pCiA402Axis->i16State = STATE_SWITCHED_ON;           // Transition 3
                }
                break;
        case STATE_SWITCHED_ON:
            StatusWord |= (STATUSWORD_STATE_SWITCHEDON);

            if ((ControlWord6040 & CONTROLWORD_COMMAND_SHUTDOWN_MASK) == CONTROLWORD_COMMAND_SHUTDOWN)
            {
                #if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                motor_disable(counter);
                #endif
                pCiA402Axis->i16State = STATE_READY_TO_SWITCH_ON; // Transition 6

            } 
            else if (((ControlWord6040 & CONTROLWORD_COMMAND_QUICKSTOP_MASK) == CONTROLWORD_COMMAND_QUICKSTOP
                    || (ControlWord6040 & CONTROLWORD_COMMAND_DISABLEVOLTAGE_MASK) == CONTROLWORD_COMMAND_DISABLEVOLTAGE))
                {
                    #if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                    motor_disable(counter);
                    #endif
                    pCiA402Axis->i16State = STATE_SWITCH_ON_DISABLED; // Transition 10

                } 
            else if ((ControlWord6040 & CONTROLWORD_COMMAND_ENABLEOPERATION_MASK) == CONTROLWORD_COMMAND_ENABLEOPERATION)
                    {
                        #if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                        motor_enable(counter);
                        #endif
                        pCiA402Axis->i16State = STATE_OPERATION_ENABLED;  // Transition 4
                        //The Axis function shall be enabled and all internal set-points cleared.
                    }
                    break;
        case STATE_OPERATION_ENABLED:
            StatusWord |= (STATUSWORD_STATE_OPERATIONENABLED);

            if ((ControlWord6040 & CONTROLWORD_COMMAND_DISABLEOPERATION_MASK) == CONTROLWORD_COMMAND_DISABLEOPERATION)
            {
                if(pCiA402Axis->Objects.objDisableOperationOptionCode!= DISABLE_DRIVE)
                {
                    /*disable operation pending*/
                    pCiA402Axis->u16PendingOptionCode = 0x605C; //STATE_TRANSITION (STATE_OPERATION_ENABLED,STATE_SWITCHED_ON);
                    break; /* FW15: was 'return', changed to 'break' for multi-axis */
                }
                pCiA402Axis->i16State = STATE_SWITCHED_ON;           // Transition 5
            } else
                if ((ControlWord6040 & CONTROLWORD_COMMAND_QUICKSTOP_MASK) == CONTROLWORD_COMMAND_QUICKSTOP)
                {
                    pCiA402Axis->i16State = STATE_QUICK_STOP_ACTIVE;  // Transition 11
                } else
                    if ((ControlWord6040 & CONTROLWORD_COMMAND_SHUTDOWN_MASK) == CONTROLWORD_COMMAND_SHUTDOWN)
                    {
                        if(pCiA402Axis->Objects.objShutdownOptionCode != DISABLE_DRIVE)
                        {
                            /*shutdown operation required*/
                            pCiA402Axis->u16PendingOptionCode = 0x605B; //STATE_TRANSITION (STATE_OPERATION_ENABLED,STATE_READY_TO_SWITCH_ON);
                            break; /* FW15: was 'return', changed to 'break' for multi-axis */
                        }
                        #if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                        motor_disable(counter);
                        #endif
                        pCiA402Axis->i16State = STATE_READY_TO_SWITCH_ON; // Transition 8

                    } else
                        if ((ControlWord6040 & CONTROLWORD_COMMAND_DISABLEVOLTAGE_MASK) == CONTROLWORD_COMMAND_DISABLEVOLTAGE)
                        {
                            #if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                            motor_disable(counter);
                            #endif
                            pCiA402Axis->i16State = STATE_SWITCH_ON_DISABLED; // Transition 9
                        }
                        break;
        case STATE_QUICK_STOP_ACTIVE:
            StatusWord |= STATUSWORD_STATE_QUICKSTOPACTIVE;

            if((pCiA402Axis->Objects.objQuickStopOptionCode != DISABLE_DRIVE) &&
                ((pCiA402Axis->Objects.objStatusWord & STATUSWORD_STATE_MASK)!= STATUSWORD_STATE_QUICKSTOPACTIVE))
            {
                /*Only execute quick stop action in state transition 11*/
                pCiA402Axis->u16PendingOptionCode = 0x605A;//STATE_TRANSITION (STATE_OPERATION_ENABLED,STATE_QUICK_STOP_ACTIVE);
                break; /* FW15: was 'return', changed to 'break' for multi-axis */
            }

            if ((ControlWord6040 & CONTROLWORD_COMMAND_DISABLEVOLTAGE_MASK) == CONTROLWORD_COMMAND_DISABLEVOLTAGE)
            {
                #if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                motor_disable(counter);
                #endif
                pCiA402Axis->i16State = STATE_SWITCH_ON_DISABLED; // Transition 12
            }

            /*NOTE: it is not recommend to support transition 16 */
            break;
        case STATE_FAULT_REACTION_ACTIVE:
            StatusWord |= (STATUSWORD_STATE_FAULTREACTIONACTIVE);
            if(pCiA402Axis->Objects.objFaultReactionCode!= DISABLE_DRIVE)
            {
                /*fault reaction pending*/
                pCiA402Axis->u16PendingOptionCode = 0x605E;
                break; /* FW15: was 'return', changed to 'break' for multi-axis */
            }

            // Automatic transition
            pCiA402Axis->i16State = STATE_FAULT;// Transition 14
            break;
        case STATE_FAULT:
            StatusWord |= (STATUSWORD_STATE_FAULT);

            if ((ControlWord6040 & CONTROLWORD_COMMAND_FAULTRESET_MASK) == CONTROLWORD_COMMAND_FAULTRESET
#if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                && motor_ipc_shm_get()->axis_fault[counter].reason == MOTOR_AXIS_FAULT_NONE
#endif
                )
            {
                #if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                motor_disable(counter);
                #endif
                pCiA402Axis->i16State = STATE_SWITCH_ON_DISABLED;// Transition 15
            }
            break;

        default:    //the sate variable is set to in invalid value => rest Axis
            StatusWord = (STATUSWORD_STATE_NOTREADYTOSWITCHON);
            pCiA402Axis->i16State = STATE_NOT_READY_TO_SWITCH_ON;
            break;

        }// switch(current state)



        /*Update operational functions (the low level power supply is always TRUE*/
        switch(pCiA402Axis->i16State)
        {
        case STATE_NOT_READY_TO_SWITCH_ON:
        case STATE_SWITCH_ON_DISABLED:
        case STATE_READY_TO_SWITCH_ON:
            pCiA402Axis->bBrakeApplied = TRUE;
            pCiA402Axis->bHighLevelPowerApplied =  FALSE;
            pCiA402Axis->bAxisFunctionEnabled = FALSE;
            pCiA402Axis->bConfigurationAllowed = TRUE;
            break;
        case STATE_SWITCHED_ON:
            pCiA402Axis->bBrakeApplied = TRUE;
            pCiA402Axis->bHighLevelPowerApplied =  TRUE;
            pCiA402Axis->bAxisFunctionEnabled = FALSE;
            pCiA402Axis->bConfigurationAllowed = TRUE;
            break;
        case STATE_OPERATION_ENABLED:
        case STATE_QUICK_STOP_ACTIVE:
        case STATE_FAULT_REACTION_ACTIVE:
            pCiA402Axis->bBrakeApplied = FALSE;
            pCiA402Axis->bHighLevelPowerApplied =  TRUE;
            pCiA402Axis->bAxisFunctionEnabled = TRUE;
            pCiA402Axis->bConfigurationAllowed = FALSE;
            break;
        case STATE_FAULT:
            pCiA402Axis->bBrakeApplied = TRUE;
            pCiA402Axis->bHighLevelPowerApplied =  FALSE;
            pCiA402Axis->bAxisFunctionEnabled = FALSE;
            pCiA402Axis->bConfigurationAllowed = TRUE;
            break;
        default:
            pCiA402Axis->bBrakeApplied = TRUE;
            pCiA402Axis->bHighLevelPowerApplied =  FALSE;
            pCiA402Axis->bAxisFunctionEnabled = FALSE;
            pCiA402Axis->bConfigurationAllowed = TRUE;
            break;
        }

        if (pCiA402Axis->bHighLevelPowerApplied == TRUE)
        {
            StatusWord |= STATUSWORD_VOLTAGE_ENABLED;
        }
        else
        {
            StatusWord &= ~STATUSWORD_VOLTAGE_ENABLED;
        }

        /*state transition finished set controlword complete bit and update status object 0x6041*/
        pCiA402Axis->Objects.objStatusWord = (StatusWord | STATUSWORD_REMOTE);
    }
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
 \param ErrorCode

 \brief    CiA402_LocalError
 \brief this function is called if an error was detected
*////////////////////////////////////////////////////////////////////////////////////////
void CiA402_LocalError(UINT16 ErrorCode)
{
    UINT16 counter = 0;
    for(counter = 0; counter < MAX_AXES; counter++)
    {
        if(LocalAxes[counter].bAxisIsActive)
        {
            LocalAxes[counter].i16State = STATE_FAULT_REACTION_ACTIVE;
            LocalAxes[counter].Objects.objErrorCode = ErrorCode;
        }
    }
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
 \brief    CiA402_DummyMotionControl
 \brief this functions provides an simple feedback functionality
*////////////////////////////////////////////////////////////////////////////////////////
#if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
/* ---------------------------------------------------------------------------
 * Software position limit (0x607D) handling.
 *
 * The upstream sample gates the whole setpoint dispatch on 0x607D and simply
 * stops calling the motion hook once the axis leaves the window.  In CSP/CSV
 * that is a runaway latch: the drive stops following, the master keeps ramping
 * 0x607A, and the gate condition never becomes true again - the axis stays
 * dead until the master commands a position back inside the window.  This
 * firmware never writes 0x607D either, so an unconfigured (0/0) limit would
 * even block every positive target outright.
 *
 * New behaviour: only the motion that WORSENS the violation is withheld.  Any
 * motion that brings the axis back towards the window is always forwarded, so
 * the interlock cannot latch - there is no state the axis can get stuck in.
 * In the normal case the drive simply follows its master, which is what a
 * CSP/CSV drive owes the slave; the limit reports itself through statusword
 * bit 11 (INTERNAL_LIMIT) as CiA402 requires.  A limit left at its reset value
 * (min >= max, incl. 0/0) counts as "not configured" and restricts nothing.
 * Set CIA402_SOFTWARE_LIMIT_STOP to 0 to fall back to report-only.
 *
 * 软件位置限位（0x607D）处理。原版样例把整个设定值下发门控在 0x607D 上，轴一旦
 * 越界就不再调用运动钩子。在 CSP/CSV 下这是自带自锁的失控点：从站停止跟随，主站
 * 却继续抬高 0x607A，门控条件再也不会成立——轴就此停死，直到主站下发一个回到窗口
 * 内的位置。本固件也从不写 0x607D，未配置的 0/0 限位甚至会直接拦下所有正向目标。
 *
 * 新行为：只拦下"加剧越限"的那部分运动。任何把轴带回窗口的运动始终下发，因此该联锁
 * 无法自锁——不存在能卡住的状态。正常工况下从站就是跟随主站（CSP/CSV 从站的本分），
 * 限位按 CiA402 要求通过状态字 bit 11（INTERNAL_LIMIT）上报。保持复位值（min >= max，
 * 含 0/0）视为"未配置"，不做任何限制。把 CIA402_SOFTWARE_LIMIT_STOP 置 0 可退回
 * 只上报、不拦截。
 *
 * All comparisons run in 64-bit so a position beyond +-2^31 counts cannot alias
 * back inside the window.  ;所有比较用 64 位，避免 ±2^31 以外的位置回卷进窗口。
 * ------------------------------------------------------------------------- */
#ifndef CIA402_SOFTWARE_LIMIT_STOP
#define CIA402_SOFTWARE_LIMIT_STOP      (0)
#endif

/* 0x607D left at its reset value (0/0) means "no limit configured".
 * 0x607D 保持复位值（0/0）视为"未配置限位"。 */
#define CIA402_LIMIT_CONFIGURED(lim)    ((lim).i32MinLimit < (lim).i32MaxLimit)

/* Numeric validity is checked on the RAW feedback in motor_shim, before PDO
 * conversion can turn NaN/Inf into zero. Do not infer corruption from travel:
 * +/-100000 mm is a legitimate test at 10000 units/mm and slight endpoint
 * error crosses the old +/-1e9 threshold. Configured 0x607D limits are separate.
 * ;数值有效性与行程限位分离，不再把 +/-10 万圈的正常反馈误判成编码器故障。
 * ;有符号 PDO 回绕沿用 shim 规则，未改变位置/速度换算或保护阈值。 */

/* Following-error budget for the anomaly log, in CiA402 user units
 * (10000 units/rev, so 20000 == two revolutions).  Used only to decide when to
 * print; it never alters the motion.
 * 异常日志用的跟随误差预算，单位 CiA402 用户单位（10000 单位/转，故 20000 == 两圈）。
 * 只用于判断是否打印，不改变任何运动行为。 */
#ifndef CIA402_FOLLOW_ERR_UNITS
#define CIA402_FOLLOW_ERR_UNITS         (20000L)
#endif

/* CSV: does the master command motion?  The answer is "tgt_vel != 0", so the
 * threshold is deliberately ZERO.
 *
 * This used to be 2 units, shared with the "is it moving" threshold below.
 * That is the wrong constant for the wrong question: one is "did the master
 * ask for something", the other is "is the measurement above its own noise
 * floor".  A non-zero threshold here silently disables the whole motion
 * watchdog for slow commands - 0.1 r/s is 0.92 units, so a crawling axis that
 * stalls produced no line at all, which is exactly when it is hardest to spot
 * by eye.  Direction is not lost either: cmd_motion only gates the check, the
 * comparison itself is signed.
 * CSV：主站是否下达运动命令？答案是"tgt_vel != 0"，所以阈值刻意取 0。
 *
 * 这里原本是 2 单位，与下方"是否在动"共用同一个常数。那是用错误的常数回答错误的
 * 问题：一个是"主站有没有下命令"，另一个是"测量值有没有超过自身噪声底"。此处的非零
 * 阈值会静默关掉整个运动看门狗的低速部分——0.1 转/s 只有 0.92 单位，于是爬行轴堵转时
 * 一行日志都不会有，而这恰恰是肉眼最难察觉的工况。方向信息也没有丢失：cmd_motion 只
 * 用于门控，符号比较本身仍有符号。 */
#ifndef CIA402_CMD_VEL_UNITS
#define CIA402_CMD_VEL_UNITS            (0L)
#endif

/* Actual velocity magnitude that counts as "the axis really is turning", i.e.
 * the noise floor of the velocity feedback.  Unlike the command threshold this
 * one must stay non-zero, and it must not be tuned down either: below it the
 * quantised feedback can read exactly 0 while the axis is in fact creeping, so
 * the slow case is decided from the multi-turn position probe instead (see
 * act_dir below).  Sharing the value with CIA402_CMD_VEL_UNITS is what used to
 * hide slow faults; keeping them separate is deliberate.
 * 视为"轴确实在转"的实际速度幅值，也就是速度反馈的噪声底。与命令阈值不同，它必须
 * 保持非零，而且也不能调小：低于它时量化的反馈可能恰好读成 0 而轴其实在爬行，故低速
 * 情形改由多圈位置探测判定（见下方 act_dir）。两者曾经共用同一个值，正是它掩盖了低速
 * 故障；现在刻意分开。 */
#ifndef CIA402_ACT_VEL_UNITS
#define CIA402_ACT_VEL_UNITS            (2L)
#endif

/* Low-speed "is it moving" probe.  A crawling axis has a velocity feedback of
 * the same order as its own quantisation, so |act_vel| alone cannot separate
 * "turning slowly" from "standing still".  The multi-turn position counter can:
 * it is 4000 counts/rev, so 0.1 r/s still advances ~40 counts in 100 ms - far
 * above the +/-1 count of encoder noise.  A window of CIA402_POS_WIN_CALLS
 * calls (about 0.4 s at 1 kHz) that moved at least CIA402_POS_WIN_COUNTS marks
 * the axis as moving, and the sign of that motion gives the real direction.
 * 低速"是否在动"探测。爬行中的轴，其速度反馈与自身量化误差同量级，只看 |act_vel|
 * 无法区分"在慢慢转"与"停着不动"。多圈位置计数可以：4000 计数/转，故 0.1 转/s 在
 * 100 ms 内仍前进约 40 计数，远高于编码器 ±1 计数的噪声。一个 CIA402_POS_WIN_CALLS
 * 次调用的窗口（1 kHz 下约 0.4 s）内变化达到 CIA402_POS_WIN_COUNTS 计数即判为在动，
 * 该位移的符号就是真实方向。 */
#ifndef CIA402_POS_WIN_CALLS
#define CIA402_POS_WIN_CALLS            (400U)
#endif
#ifndef CIA402_POS_WIN_COUNTS
#define CIA402_POS_WIN_COUNTS           (8L)
#endif

/* Runaway: |actual| > factor * |target| + margin.  Four times the command is
 * far outside anything the current loop should produce.
 * 失控：|实际| > 倍数 * |目标| + 余量。四倍已远超电流环可能产生的范围。 */
#ifndef CIA402_RUNAWAY_FACTOR
#define CIA402_RUNAWAY_FACTOR           (4L)
#endif
#ifndef CIA402_RUNAWAY_MARGIN
#define CIA402_RUNAWAY_MARGIN           (20L)
#endif

/* Consecutive motion-control calls a condition must persist before it is
 * reported.  An axis is serviced once per PDO cycle (250 Hz..1 kHz in
 * practice), so 2000 calls is roughly 2..8 s - long enough to ride out a
 * legitimate reversal or a ramping start, short enough to catch a real
 * inversion while the operator is still watching.
 * 条件需连续多少个运动控制调用后才上报。轴每个 PDO 周期被服务一次（实际约
 * 250 Hz~1 kHz），故 2000 次约 2~8 s——足以跨过一次正常换向或斜坡起步，又能及时
 * 抓到真正的反向。 */
#ifndef CIA402_STALL_CALLS
#define CIA402_STALL_CALLS              (2000U)
#endif

/* State/mode transition trace.  Enabling and disabling an axis is *normal*
 * operation, so these two lines are the only ones that print while nothing is
 * wrong - every other diagnostic here is edge-triggered on an actual fault and
 * stays silent in a healthy run.  They are worth their noise while the master
 * side is being commissioned (they show which state the drive reached and what
 * the setpoints were at that instant), and worth silencing for a long soak
 * test: set this to 0 and the log becomes strictly anomaly-only.
 * 状态/模式跳变跟踪。使能与失能属于"正常操作"，因此这两行是这里唯一会在一切正常时
 * 输出内容的地方——其余诊断都以真实故障为边沿，健康运行时完全静默。主站侧调试期它们
 * 值得这份噪声（能看出驱动器走到了哪个状态、以及那一刻的设定值是多少）；长时间拷机
 * 则值得关掉：把它置 0，日志就变成严格"仅异常"。
 *
 * Implementation note: deliberately a constant in the condition rather than an
 * #if, so the bookkeeping arrays stay referenced and turning it off cannot
 * introduce an unused-variable warning.
 * ;实现说明：刻意用常量条件而非 #if，使这些记录数组仍被引用，关掉时不会引入
 * ;unused-variable 告警。 */
#ifndef CIA402_LOG_TRANSITIONS
#define CIA402_LOG_TRANSITIONS          (0)
#endif

/* Core1 liveness.  Every position/velocity this file reports comes from the
 * shared monitor snapshot that Core1 republishes continuously, and Core1's
 * 1 ms tick (adc_1ms_tick) is its heartbeat.  A stalled Core1 is otherwise
 * completely invisible to the master: the slave keeps answering with the last
 * sample it received and the statusword still says OPERATION_ENABLED.  This
 * many consecutive motion-control calls without the tick advancing is treated
 * as "Core1 has stopped executing" (about 100 ms at a 1 kHz PDO rate).
 * 轴 1 心跳。本文件回报的位置/速度全部来自 Core1 持续重发布的监控快照，而 Core1 的
 * 1 ms 计数（adc_1ms_tick）就是它的心跳。Core1 僵死对主站是完全不可见的：从站继续用
 * 最后一份样本应答，状态字仍显示 OPERATION_ENABLED。连续这么多次运动控制调用里该计数
 * 都没有前进，即判定"Core1 已停止执行"（1 kHz PDO 下约 100 ms）。 */
#ifndef CIA402_CORE1_STALL_CALLS
#define CIA402_CORE1_STALL_CALLS        (100U)
#endif

/* Motion-watchdog classes.  Class 0 never prints.
 * 运动看门狗分类。0 类永不打印。 */
#define CIA402_ANOM_OK          (0U)
#define CIA402_ANOM_NOT_FOLLOW  (1U)    /* commanded, but the axis is not moving */
#define CIA402_ANOM_AGAINST     (2U)    /* moving against the command            */
#define CIA402_ANOM_RUNAWAY      (3U)    /* moving far beyond the command         */
#define CIA402_ANOM_CLASSES     (4U)

static const char * const s_anom_name[CIA402_ANOM_CLASSES] = {
    "OK", "NOT-FOLLOWING", "MOVING-AGAINST", "RUNAWAY"
};
/* Confirmed-dwell per class, in motion-control calls.  RUNAWAY needs a longer
 * window because a decelerating axis legitimately passes through speeds well
 * above a zero command - that ramp must not be mistaken for a runaway.
 * 各类别确认所需的持续时间（运动控制调用次数）。RUNAWAY 需要更长窗口：制动中的轴
 * 会合法地经过远高于零命令的转速，这段斜坡不能被误判为失控。 */
static const UINT32 s_anom_dwell[CIA402_ANOM_CLASSES] = {
    0U,                         /* OK - never used                     */
    CIA402_STALL_CALLS,         /* NOT-FOLLOWING                       */
    CIA402_STALL_CALLS,         /* MOVING-AGAINST                      */
    CIA402_STALL_CALLS * 4U     /* RUNAWAY - must outlast a decel ramp */
};

/* |v| without the INT32_MIN overflow of a plain negation.
 * 取绝对值，避免直接取负在 INT32_MIN 上溢出。 */
static INT32 CiA402_Abs32(INT32 v)
{
    INT64 a = (v < 0) ? -(INT64)v : (INT64)v;

    return (a > 2147483647LL) ? (INT32)2147483647L : (INT32)a;
}

/* One line per anomaly edge.  Nothing is emitted while the axis behaves, so a
 * long-run log contains only the events that matter.
 * 每个异常边沿产生一行。轴正常时完全不输出，因此长时间日志只包含真正的事件。
 *
 * HPM_MOD: this runs inside the EtherCAT ISR in the synchronous
 * configurations, so it must not call printf() - the UART write would block
 * past the next PDO cycle and delay the next SM event.  The line is formatted
 * here (cheap, and only ever on an already-abnormal edge) and handed to the
 * deferred queue; MainLoop() prints it.
 * HPM_MOD：本函数在同步配置下运行于 EtherCAT 中断内，绝不能调用 printf()——
 * UART 写入会跨过下一个 PDO 周期并推迟下一次 SM 事件。这里只做格式化（开销小，
 * 且只在已经异常的边沿发生）并交给延迟队列，由 MainLoop() 打印。 */
static void CiA402_LogAnomaly(UINT8 axis_id, TCiA402Axis *pCiA402Axis,
                              const char *what, INT32 detail)
{
    char line[DIAG_LOG_LINE_MAX];
    int  n;

    /* Recovery and ordinary transitions are deliberately silent. */
    if (!strcmp(what, "RECOVERED") || !strcmp(what, "CORE1-ALIVE") ||
        !strcmp(what, "POS-SANE") || !strcmp(what, "SW-LIMIT-CLEAR") ||
        !strcmp(what, "SW-LIMIT-BLOCK-CLEAR") || !strcmp(what, "STATE-CHANGE") ||
        !strcmp(what, "MODE-CHANGE")) return;
    const char *why = strstr(what, "NOT-FOLLOWING") ? "command not followed" :
        strstr(what, "MOVING-AGAINST") ? "feedback direction opposes command" :
        strstr(what, "RUNAWAY") ? "feedback speed exceeds commanded motion" :
        !strcmp(what, "CORE1-STALLED") ? "Core1 feedback heartbeat stopped" :
        !strcmp(what, "POS-IMPLAUSIBLE") ? "position feedback invalid or saturated" :
        !strcmp(what, "SW-LIMIT-SET") ? "software position limit active" :
        !strcmp(what, "SW-LIMIT-BLOCK") ? "software limit blocked command" : "motion anomaly";
    diag_log_printf("[FAIL] M%u EtherCAT motion: %s; mode=%s\r\n", (unsigned)axis_id, why,
        pCiA402Axis->Objects.objModesOfOperationDisplay == 9 ? "CSV" :
        pCiA402Axis->Objects.objModesOfOperationDisplay == 8 ? "CSP" : "other");

    n = snprintf(line, sizeof(line),
                 "[CIA402-ANOM] axis=%u %s state=%d mode=0x%X sw=0x%04X "
                 "tgt_vel=%ld act_vel=%ld tgt_pos=%ld act_pos=%ld detail=%ld "
                 "lim=%ld..%ld\r\n",
                 (unsigned)axis_id, what,
                 (int)pCiA402Axis->i16State,
                 (unsigned)pCiA402Axis->Objects.objModesOfOperationDisplay,
                 (unsigned)pCiA402Axis->Objects.objStatusWord,
                 (long)pCiA402Axis->Objects.objTargetVelocity,
                 (long)pCiA402Axis->Objects.objVelocityActualValue,
                 (long)pCiA402Axis->Objects.objTargetPosition,
                 (long)pCiA402Axis->Objects.objPositionActualValue,
                 (long)detail,
                 (long)pCiA402Axis->Objects.objSoftwarePositionLimit.i32MinLimit,
                 (long)pCiA402Axis->Objects.objSoftwarePositionLimit.i32MaxLimit);

    if (n <= 0) {
        return;
    }
    if (n >= (int)sizeof(line)) {
        n = (int)sizeof(line) - 1;
    }
    diag_log_emit(line, (uint32_t)n);
}

static void CiA402_LogRs485Event(unsigned ch, const char *which,
                               const volatile motor_rs485_bad_event_t *e)
{
    if (!e->reason) return;
    diag_log_printf("[FAIL] encoder-ch%u %s RX: %s\r\n", ch, which, diag_log_rs485_reason(e->reason));
    diag_log_printf("[RS485-BAD] ch=%u %s why=%lu cyc=%lu age=%lu prev=%lu cand=%lu d=%ld lim=%lu crc=%02lX/%02lX valid=%lu\r\n",
        ch, which, (unsigned long)e->reason, (unsigned long)e->cycle,
        (unsigned long)e->age_ticks, (unsigned long)e->previous,
        (unsigned long)e->candidate, (long)e->delta, (unsigned long)e->limit,
        (unsigned long)e->crc_calc, (unsigned long)e->crc_rx,
        (unsigned long)e->frame_valid);
    diag_log_printf("[RS485-DMA] ch=%u %s rx/ok=%lu/%lu left=%lu/%lu dst=%08lX/%08lX\r\n",
        ch, which, (unsigned long)e->rx, (unsigned long)e->ok,
        (unsigned long)e->left_before, (unsigned long)e->left_after,
        (unsigned long)e->dst_before, (unsigned long)e->dst_after);
    diag_log_printf("[RS485-RAW] ch=%u %s block=%02X%02X%02X%02X%02X%02X frame=%02X%02X%02X%02X%02X%02X prev=%02X%02X%02X%02X%02X%02X\r\n",
        ch, which,
        e->block[0], e->block[1], e->block[2], e->block[3], e->block[4], e->block[5],
        e->frame[0], e->frame[1], e->frame[2], e->frame[3], e->frame[4], e->frame[5],
        e->previous_frame[0], e->previous_frame[1], e->previous_frame[2],
        e->previous_frame[3], e->previous_frame[4], e->previous_frame[5]);
}

static void CiA402_LogRs485Stop(void)
{
#if MOTOR_RS485_FIRST_BAD_DIAG_ENABLE
    static uint32_t printed_cycle[MOTOR_AXIS_CAPACITY];
    for (unsigned ch = 0U; ch < MOTOR_AXIS_CAPACITY; ch++) {
        const volatile motor_rs485_bad_diag_t *d = &motor_ipc_shm_get()->rs485_bad_diag[ch];
        uint32_t stop_cycle = d->stop_cycle;
        if (!stop_cycle || printed_cycle[ch] == stop_cycle) continue;
        /* Core1 freezes fields before publishing stop_cycle; no live records. */
        MOTOR_IPC_MEM_BARRIER();
        printed_cycle[ch] = stop_cycle;
        diag_log_printf("[RS485-DIAG] ch=%u stop=%lu age=%lu rx/ok=%lu/%lu bad=P%lu/D%lu/R%lu\r\n",
            ch, (unsigned long)stop_cycle, (unsigned long)d->stop_age_ticks,
            (unsigned long)d->rx_at_stop, (unsigned long)d->ok_at_stop,
            (unsigned long)d->protocol_count, (unsigned long)d->delta_count,
            (unsigned long)d->race_count);
        CiA402_LogRs485Event(ch, "first", &d->first);
        if (d->episode.cycle != d->first.cycle || d->episode.reason != d->first.reason)
            CiA402_LogRs485Event(ch, "episode", &d->episode);
    }
#endif
}

static void CiA402_LogIpcFault(UINT8 axis_id, TCiA402Axis *pCiA402Axis)
{
    motor_ipc_fault_snapshot_t fault;
    char line[DIAG_LOG_LINE_MAX];
    int n;

    if (!motor_ipc_shm_fault_take(&fault)) {
        return;
    }
    static const char *const causes[] = {"none", "fresh enabled command timeout",
        "Core1 control/ADC heartbeat stopped", "FOC fault latched",
        "dual-core IPC protocol invalid", "RS485 encoder transport stopped"};
    diag_log_printf("[FAIL] all axes IPC: %s (code=%lu detail=%lu)\r\n",
        fault.code < sizeof(causes)/sizeof(causes[0]) ? causes[fault.code] : "unknown IPC fault",
        (unsigned long)fault.code, (unsigned long)fault.detail);
    diag_log_motor_stop("running", fault.shutdown_reason);
    n = snprintf(line, sizeof(line),
                 "[IPC-FAULT] axis=%u code=%lu detail=%lu count=%lu "
                 "adc_ms=%lu rt=%lu c0cmd=%lu c1cmd=%lu fb=%lu foc=0x%lX "
                 "sw=0x%04X mode=0x%X\r\n",
                 (unsigned)axis_id,
                 (unsigned long)fault.code, (unsigned long)fault.detail,
                 (unsigned long)fault.count, (unsigned long)fault.adc_1ms_tick,
                 (unsigned long)fault.core1_rt_sequence,
                 (unsigned long)fault.core0_cmd_sequence,
                 (unsigned long)fault.core1_cmd_sequence,
                 (unsigned long)fault.feedback_sequence,
                 (unsigned long)fault.foc_fault_mask,
                 (unsigned)pCiA402Axis->Objects.objStatusWord,
                 (unsigned)pCiA402Axis->Objects.objModesOfOperationDisplay);
    if (n > 0) {
        if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
        diag_log_emit(line, (uint32_t)n);
    }
    n = snprintf(line, sizeof(line),
                 "[PWM-FAULT] phase=ipc-snapshot fault=%lX/%lX/%lX/%lX force=%lX/%lX/%lX/%lX\r\n",
                 (unsigned long)fault.pwm_fault_channels[0], (unsigned long)fault.pwm_fault_channels[1],
                 (unsigned long)fault.pwm_fault_channels[2], (unsigned long)fault.pwm_fault_channels[3],
                 (unsigned long)fault.pwm_force_channels[0], (unsigned long)fault.pwm_force_channels[1],
                 (unsigned long)fault.pwm_force_channels[2], (unsigned long)fault.pwm_force_channels[3]);
    if (n > 0) {
        if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
        diag_log_emit(line, (uint32_t)n);
    }
    if (fault.code == MOTOR_IPC_FAULT_ENCODER_TRANSPORT) {
        n = snprintf(line, sizeof(line),
                     "[RS485-STOP] reason=0x%lX cycle=%lu en=0x%lX\r\n",
                     (unsigned long)fault.shutdown_reason, (unsigned long)fault.feedback_cycle,
                     (unsigned long)fault.commanded_enable_mask);
        if (n > 0) {
            if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
            diag_log_emit(line, (uint32_t)n);
        }
        CiA402_LogRs485Stop();
    }
    if (fault.code == MOTOR_IPC_FAULT_COMMAND_TIMEOUT) {
        n = snprintf(line, sizeof(line),
                     "[IPC-COMM] app=%lu pdo=%lu gap_app=%lu gap_pdo=%lu "
                     "al=0x%lX sync=0x%lX drop=%lu slots=0x%lX en=0x%lX\r\n",
                     (unsigned long)fault.ecat_app_count, (unsigned long)fault.ecat_pdo_count,
                     (unsigned long)fault.ecat_app_gap, (unsigned long)fault.ecat_pdo_gap,
                     (unsigned long)fault.ecat_state, (unsigned long)fault.ecat_sync_flags,
                     (unsigned long)fault.cmd_drop_count, (unsigned long)fault.cmd_slot_states,
                     (unsigned long)fault.commanded_enable_mask);
        if (n > 0) {
            if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
            diag_log_emit(line, (uint32_t)n);
        }
    }
    if (fault.code == MOTOR_IPC_FAULT_FOC && fault.detail < MOTOR_IPC_MAX_MOTORS) {
        if (fault.feedback_source & 1U)
            diag_log_printf("[FAIL] M%lu current feedback: SDM sample invalid\r\n", (unsigned long)fault.detail);
        if ((fault.feedback_source & 1U) && (fault.sdm_fault & 128U))
            diag_log_printf("[FAIL] SDM control tick: acquisition/processing exceeded 62.5us; all axes blocked\r\n");
        if ((fault.feedback_source & 1U) && (fault.sdm_fault & 8U))
            diag_log_printf("[FAIL] M%lu SDM: hardware FIFO overflow\r\n", (unsigned long)fault.detail);
        if ((fault.feedback_source & 1U) && (fault.sdm_fault & 16U))
            diag_log_printf("[FAIL] M%lu SDM: CIC saturation\r\n", (unsigned long)fault.detail);
        if ((fault.feedback_source & 1U) && (fault.sdm_fault & 6U))
            diag_log_printf("[FAIL] M%lu SDM: phase sample stale\r\n", (unsigned long)fault.detail);
        if ((fault.feedback_source & 1U) && fault.sdm_bad_mask) {
            diag_log_printf("[SDM-TIMING] bad=0x%lX gap/capture/check_ticks=%lu/%lu/%lu\r\n",
                (unsigned long)fault.sdm_bad_mask, (unsigned long)fault.sdm_gap_ticks,
                (unsigned long)fault.sdm_capture_ticks, (unsigned long)fault.sdm_check_ticks);
            diag_log_printf("[SDM-PREV-ISR] total/ipc_ticks=%lu/%lu\r\n",
                (unsigned long)fault.previous_isr_ticks, (unsigned long)fault.previous_ipc_ticks);
            for (uint32_t ch = 0U; ch < 8U; ch++) {
                if (!(fault.sdm_bad_mask & (1U << ch))) continue;
                const char *reason = fault.sdm_count[ch] == 0U ? "missing PWM-sync sample" :
                    fault.sdm_count[ch] > 1U ? "multiple samples in one acquisition" : "control deadline missed";
                diag_log_printf("[FAIL] M%lu SDM-%c: %s; fifo=%lu status=0x%lX read_tick=%lu\r\n",
                    (unsigned long)(ch / 2U), (ch & 1U) ? 'V' : 'U', reason,
                    (unsigned long)fault.sdm_count[ch], (unsigned long)fault.sdm_status[ch],
                    (unsigned long)fault.sdm_read_ticks[ch]);
            }
        }
        if (fault.feedback_source & 2U)
            diag_log_printf("[FAIL] M%lu current feedback: legacy ADC software guard\r\n", (unsigned long)fault.detail);
        if (fault.feedback_source & 4U)
            diag_log_printf("[FAIL] M%lu PWM: hardware FAULT IRQ latched\r\n", (unsigned long)fault.detail);
        if (!fault.feedback_source)
            diag_log_printf("[FAIL] M%lu FOC: MCL detect fault; inspect loop/encoder/analog/driver status\r\n", (unsigned long)fault.detail);
        n = snprintf(line, sizeof(line),
                     "[FOC-DETAIL] motor=%lu stop=0x%lX src=0x%lX cycle=%lu "
                     "sdm=0x%lX pwm_irq=0x%lX\r\n",
                     (unsigned long)fault.detail, (unsigned long)fault.shutdown_reason,
                     (unsigned long)fault.feedback_source, (unsigned long)fault.feedback_cycle,
                     (unsigned long)fault.sdm_fault, (unsigned long)fault.pwm_irq);
        if (n > 0) {
            if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
            diag_log_emit(line, (uint32_t)n);
        }
        n = snprintf(line, sizeof(line),
                     "[FOC-STATE] motor=%lu adc_valid=%lu adc_ma=%ld/%ld "
                     "loop=%lu enc=%lu analog=%lu drv=%lu\r\n",
                     (unsigned long)fault.detail,
                     (unsigned long)fault.adc_valid, (long)fault.adc_u_ma, (long)fault.adc_v_ma,
                     (unsigned long)fault.loop_status, (unsigned long)fault.encoder_status,
                     (unsigned long)fault.analog_status, (unsigned long)fault.driver_status);
        if (n > 0) {
            if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
            diag_log_emit(line, (uint32_t)n);
        }
    }
}

void CiA402_DummyMotionControl(TCiA402Axis *pCiA402Axis)
{
    uint8_t axis_id = (uint8_t)(pCiA402Axis - &LocalAxes[0]);

    /* Anomaly-only diagnostics state.  The first call is recorded silently:
     * the initial state is a transition too, but it is not an anomaly.
     * 仅异常诊断状态。首次调用只做记录不打印：初始状态也算一次跳变，但它不是异常。
     *
     * These are non-reentrant.  In a synchronous configuration this whole
     * function runs in exactly one context (the EtherCAT ISR, reached through
     * APPL_Application); in FreeRun it runs in the main loop.  Should the
     * firmware ever drive it from both, they must be moved behind the same
     * critical section the shim uses.
     * 这些静态量不可重入。同步配置下本函数只在唯一一个上下文里运行（经
     * APPL_Application 到达的 EtherCAT 中断）；FreeRun 下在主循环里运行。若将来两个
     * 上下文都会调用它，必须把它们挪到 shim 所用的同一个临界区之后。 */
    static BOOL   s_diag_seen[MAX_AXES];
    static INT16  s_diag_state[MAX_AXES];
    static UINT16 s_diag_mode[MAX_AXES];
    static UINT16 s_diag_status[MAX_AXES];
    static UINT8  s_diag_anom[MAX_AXES];
    static UINT32 s_diag_anom_cnt[MAX_AXES];
    static INT32  s_diag_last_pos[MAX_AXES];
    static UINT32 s_diag_pos_cnt[MAX_AXES];
    static BOOL   s_diag_pos_moving[MAX_AXES];
    static INT32  s_diag_pos_dir[MAX_AXES];
    static BOOL   s_diag_limit_blocked[MAX_AXES];
    static BOOL   s_diag_pos_ok[MAX_AXES];


    /* Core1 liveness probe state.  Deliberately not per-axis: the condition
     * is global, so it is evaluated once (on axis 0) and reported once.
     * Core1 心跳探测状态。刻意不做成逐轴：这是全局条件，故只在轴 0 上评估、只上报一次。 */
    static BOOL   s_diag_c1_seen;
    static UINT32 s_diag_c1_tick;
    static UINT32 s_diag_c1_cnt;
    static BOOL   s_diag_c1_stalled;

    BOOL  operational;
    BOOL  limit_configured;
    BOOL  pos_plausible;
    BOOL  inside_window;
    BOOL  limit_blocked;
    INT32 act_now;
    INT32 detail = 0; /* A cleared limit may have no out-of-window distance. */
    INT32 act_dir;
    UINT16 mode;

    if (axis_id >= MAX_AXES) {
        return;
    }

    mode = pCiA402Axis->Objects.objModesOfOperationDisplay;

    operational = (pCiA402Axis->bAxisFunctionEnabled &&
                   pCiA402Axis->bLowLevelPowerApplied &&
                   pCiA402Axis->bHighLevelPowerApplied &&
                   !pCiA402Axis->bBrakeApplied);

    act_now = pCiA402Axis->Objects.objPositionActualValue;

    /* Check raw numeric validity, NOT coordinate magnitude. Invalid numeric
     * feedback cannot justify a software-limit decision. The separate encoder
     * freshness and transport protections are unchanged.
     * ;数值有效性不等于行程范围，也不替代编码器通信/新鲜度检查。 */
    pos_plausible = motor_position_feedback_valid(axis_id);

    /* "Not configured" (min >= max, which includes the 0/0 reset value) counts
     * as unlimited, so a stale 0x607D can never latch an axis off.
     * "未配置"（min >= max，含 0/0 复位值）视为无限位，使过期的 0x607D 永远无法把轴锁死。 */
    limit_configured = CIA402_LIMIT_CONFIGURED(pCiA402Axis->Objects.objSoftwarePositionLimit);
    inside_window = (!limit_configured || !pos_plausible ||
                     (((long long)act_now >
                       (long long)pCiA402Axis->Objects.objSoftwarePositionLimit.i32MinLimit) &&
                      ((long long)act_now <
                       (long long)pCiA402Axis->Objects.objSoftwarePositionLimit.i32MaxLimit)));

    /* Set below only when the limit interlock actually withholds a setpoint.
     * 仅当限位联锁真的拦下了设定值时，才在下方置位。 */
    limit_blocked = FALSE;

    if (operational)
    {
        if (inside_window)
        {
            pCiA402Axis->Objects.objStatusWord &= ~STATUSWORD_INTERNAL_LIMIT;
        }
        else
        {
            /* The axis is outside a configured window: report it through
             * statusword bit 11, and withhold only the component that drives
             * it further out (see the block comment above).  0x6064 keeps
             * reporting the measurement - it is the measurement, not the
             * limit, that says where the axis is.
             * 轴位于已配置窗口之外：通过状态字 bit 11 上报，并只拦下把它推得更远的
             * 那一部分（见上方块注释）。0x6064 仍回报测量值——决定轴在哪的是测量值，
             * 不是限位。 */
            pCiA402Axis->Objects.objStatusWord |= STATUSWORD_INTERNAL_LIMIT;
        }

        switch(pCiA402Axis->Objects.objModesOfOperationDisplay)
        {
        case CYCLIC_SYNC_POSITION_MODE:
            {
                INT32 tgt = pCiA402Axis->Objects.objTargetPosition;

#if CIA402_SOFTWARE_LIMIT_STOP
                if (!inside_window)
                {
                    INT32 act = pCiA402Axis->Objects.objPositionActualValue;

                    if (((long long)act >
                         (long long)pCiA402Axis->Objects.objSoftwarePositionLimit.i32MaxLimit) &&
                        ((long long)tgt > (long long)act))
                    {
                        /* Being pushed further past the upper limit: hold at
                         * the current position.  A target that already turns
                         * back inwards is left alone, so the axis can always
                         * leave the blocked state.
                         * 正被继续推向上限之外：保持当前位置。已经往回走的目标不动，
                         * 因此轴总能离开被拦下的状态。 */
                        tgt = act;
                        limit_blocked = TRUE;
                    }
                    else if (((long long)act <
                              (long long)pCiA402Axis->Objects.objSoftwarePositionLimit.i32MinLimit) &&
                             ((long long)tgt < (long long)act))
                    {
                        tgt = act;
                        limit_blocked = TRUE;
                    }
                }
#endif
                motor_position_loop_set(axis_id, tgt);
            }
            break;
        case CYCLIC_SYNC_VELOCITY_MODE:
            {
                INT32 tgt_vel = 0;

                if (pCiA402Axis->i16State == STATE_OPERATION_ENABLED)
                {
                    tgt_vel = pCiA402Axis->Objects.objTargetVelocity;
                }
#if CIA402_SOFTWARE_LIMIT_STOP
                if (!inside_window && pos_plausible)
                {
                    if (((long long)act_now >
                         (long long)pCiA402Axis->Objects.objSoftwarePositionLimit.i32MaxLimit) &&
                        (tgt_vel > 0))
                    {
                        tgt_vel = 0;
                        limit_blocked = TRUE;
                    }
                    else if (((long long)pCiA402Axis->Objects.objPositionActualValue <
                              (long long)pCiA402Axis->Objects.objSoftwarePositionLimit.i32MinLimit) &&
                             (tgt_vel < 0))
                    {
                        tgt_vel = 0;
                        limit_blocked = TRUE;
                    }
                }
#endif
                motor_speed_loop_set(axis_id, tgt_vel);
            }
            break;
        default:
            break;
        }
    }
    pCiA402Axis->Objects.objVelocityActualValue= motor_get_actual_speed(axis_id);
    pCiA402Axis->Objects.objPositionActualValue = motor_get_actual_position(axis_id);

    /*Accept new mode of operation*/
    pCiA402Axis->Objects.objModesOfOperationDisplay = pCiA402Axis->Objects.objModesOfOperation;

    /* ---------------------------------------------------------------------
     * Anomaly-only diagnostics.  Everything below is read-only with respect to
     * the motion: it observes and prints, and changes no setpoint.
     * 仅异常诊断。以下内容对运动只读：只观察和打印，不改任何设定值。
     * ------------------------------------------------------------------- */
    if (!s_diag_seen[axis_id])
    {
        s_diag_seen[axis_id]   = TRUE;
        s_diag_state[axis_id]  = pCiA402Axis->i16State;
        s_diag_mode[axis_id]   = pCiA402Axis->Objects.objModesOfOperationDisplay;
        s_diag_status[axis_id] = pCiA402Axis->Objects.objStatusWord;
        s_diag_anom[axis_id]     = CIA402_ANOM_OK;
        s_diag_anom_cnt[axis_id] = 0U;
        s_diag_last_pos[axis_id] = pCiA402Axis->Objects.objPositionActualValue;
        s_diag_pos_cnt[axis_id]  = 0U;
        s_diag_pos_moving[axis_id] = FALSE;
        s_diag_pos_dir[axis_id]  = 0;
        s_diag_limit_blocked[axis_id] = FALSE;
        s_diag_pos_ok[axis_id]       = TRUE;
        return;
    }

    /* CiA402 state machine transition (0x6041 low byte).  Set
     * CIA402_LOG_TRANSITIONS to 0 to silence this and the mode trace below.
     * CiA402 状态机跳变（0x6041 低字节）。把 CIA402_LOG_TRANSITIONS 置 0 可连同下方
     * 的模式跟踪一起静音。 */
    if ((CIA402_LOG_TRANSITIONS) && (pCiA402Axis->i16State != s_diag_state[axis_id]))
    {
        s_diag_state[axis_id] = pCiA402Axis->i16State;
        CiA402_LogAnomaly(axis_id, pCiA402Axis, "STATE-CHANGE", 0);
    }

    /* Mode of operation accepted by the drive. */
    if ((CIA402_LOG_TRANSITIONS) &&
        (pCiA402Axis->Objects.objModesOfOperationDisplay != s_diag_mode[axis_id]))
    {
        s_diag_mode[axis_id] = pCiA402Axis->Objects.objModesOfOperationDisplay;
        CiA402_LogAnomaly(axis_id, pCiA402Axis, "MODE-CHANGE", 0);
    }

    /* Software limit window entry/exit - the edge that used to freeze an axis. */
    if ((pCiA402Axis->Objects.objStatusWord ^ s_diag_status[axis_id]) & STATUSWORD_INTERNAL_LIMIT)
    {
        s_diag_status[axis_id] = pCiA402Axis->Objects.objStatusWord;
        detail = 0;
        if (limit_configured)
        {
            if ((long long)pCiA402Axis->Objects.objPositionActualValue >
                (long long)pCiA402Axis->Objects.objSoftwarePositionLimit.i32MaxLimit)
            {
                detail = (INT32)((long long)pCiA402Axis->Objects.objPositionActualValue -
                                 (long long)pCiA402Axis->Objects.objSoftwarePositionLimit.i32MaxLimit);
            }
            else if ((long long)pCiA402Axis->Objects.objPositionActualValue <
                     (long long)pCiA402Axis->Objects.objSoftwarePositionLimit.i32MinLimit)
            {
                detail = (INT32)((long long)pCiA402Axis->Objects.objPositionActualValue -
                                 (long long)pCiA402Axis->Objects.objSoftwarePositionLimit.i32MinLimit);
            }
        }
        CiA402_LogAnomaly(axis_id, pCiA402Axis,
                          (pCiA402Axis->Objects.objStatusWord & STATUSWORD_INTERNAL_LIMIT)
                              ? "SW-LIMIT-SET" : "SW-LIMIT-CLEAR",
                          detail);
    }

    /* Position plausibility.  A saturated or otherwise broken reading must not
     * stay silent.  It is completely invisible from the master - 0x6064 simply
     * reports the number - yet it is what every limit decision above, and the
     * master's own position control, is computed from.  This is the line that
     * explains an axis that is enabled, follows its command, and still never
     * moves: the target is being withheld against a position that does not
     * exist.  One line per edge, silent while the measurement is sane.
     * ;位置可信性。饱和或坏掉的读数绝不能保持静默：主站完全看不出来（0x6064 只是把这个数
     * ;报上去），而上方的每一个限位判断、以及主站自己的位置控制，都基于它计算。正是这一行
     * ;解释了"轴已使能、也在跟随命令、却始终不动"：目标正被一个根本不存在的位置扣住。
     * ;每个边沿一行，测量值正常时保持静默。 */
    if (pos_plausible != s_diag_pos_ok[axis_id])
    {
        s_diag_pos_ok[axis_id] = pos_plausible;
        CiA402_LogAnomaly(axis_id, pCiA402Axis,
                          pos_plausible ? "POS-SANE" : "POS-IMPLAUSIBLE",
                          act_now);
    }

    /* Did the software-limit interlock actually withhold a setpoint?  The
     * window-exit line above says the axis is out of the window; this edge
     * says the interlock is now acting on it.  They are not the same event: a
     * master that commands a return move leaves the axis out of the window
     * without ever being blocked.  Both edges print once, so a normal run
     * stays silent.
     * 软件限位联锁是否真的拦下了设定值？上面的越界行说明轴已在窗口外；本边沿说明联锁
     * 正在对它起作用。二者不是同一个事件：主站下发回程指令时，轴仍在窗口外但从未被拦。
     * 两个边沿各只打一行，正常运行时保持静默。 */
    if (limit_blocked != s_diag_limit_blocked[axis_id])
    {
        s_diag_limit_blocked[axis_id] = limit_blocked;
        CiA402_LogAnomaly(axis_id, pCiA402Axis,
                          limit_blocked ? "SW-LIMIT-BLOCK" : "SW-LIMIT-BLOCK-CLEAR",
                          detail);
    }

    /* Core1 liveness.  Evaluated once, on axis 0: the tick is global.  Nothing
     * is republished while Core1 is stopped, so every value reported above -
     * including objPositionActualValue in 0x6064 - is the last thing Core1
     * ever wrote.  Saying so explicitly is the only way this condition
     * becomes visible, since the statusword can still read OPERATION_ENABLED.
     * 轴 1 心跳。只在轴 0 上评估一次：该计数是全局的。Core1 停止后不再发布任何东西，
     * 因此上方回报的一切——包括 0x6064 里的 objPositionActualValue——都是 Core1 最后
     * 写下的值。而状态字仍可能显示 OPERATION_ENABLED，所以只有显式说出来才能让它可见。 */
    if (axis_id == 0U)
    {
        CiA402_LogIpcFault(axis_id, pCiA402Axis);
        if (motor_ipc_shm_get()->core1_ready == 0U)
        {
            /* Core1 has not published yet (or was restarted): not a stall. */
            s_diag_c1_seen    = FALSE;
            s_diag_c1_cnt     = 0U;
            s_diag_c1_stalled = FALSE;
        }
        else
        {
            UINT32 tick = motor_ipc_shm_get()->adc_1ms_tick;

            if (!s_diag_c1_seen)
            {
                s_diag_c1_seen = TRUE;
                s_diag_c1_tick = tick;
            }
            else if (tick != s_diag_c1_tick)
            {
                s_diag_c1_tick = tick;
                s_diag_c1_cnt  = 0U;
                if (s_diag_c1_stalled)
                {
                    s_diag_c1_stalled = FALSE;
                    CiA402_LogAnomaly(axis_id, pCiA402Axis, "CORE1-ALIVE", (INT32)tick);
                }
            }
            else if (s_diag_c1_cnt < CIA402_CORE1_STALL_CALLS)
            {
                s_diag_c1_cnt++;
                if (s_diag_c1_cnt == CIA402_CORE1_STALL_CALLS)
                {
                    s_diag_c1_stalled = TRUE;
                    CiA402_LogAnomaly(axis_id, pCiA402Axis, "CORE1-STALLED", (INT32)tick);
                }
            }
        }
    }

    /* Motion watchdog.  The slave holds both sides of the command - 0x60FF vs
     * 0x606C in CSV, 0x607A vs 0x6064 (with 0x606C for the direction) in CSP -
     * so a misbehaving axis can be named before the operator notices.  Three
     * independent failures:
     *   NOT-FOLLOWING  the master commands motion and the axis does not move
     *                  (the reported "motor stops while 0x607A keeps rising");
     *   MOVING-AGAINST the axis turns against the command (the reported
     *                  "speed went negative" on a positive setpoint);
     *   RUNAWAY        the axis turns far beyond the command, or keeps turning
     *                  with no command at all.
     * "Is it moving?" is answered from the velocity feedback AND from a window
     * of the multi-turn position, so a slow command - one whose velocity is
     * below the feedback noise floor, e.g. 0.1 r/s - is still monitored instead
     * of being silently read as "no motion requested".
     * One line when a condition is confirmed, one more when it clears, plus a
     * slow re-print while it persists.  Nothing at all while the axis behaves.
     * 运动看门狗。从站同时持有命令与反馈两侧——CSV 是 0x60FF vs 0x606C，CSP 是
     * 0x607A vs 0x6064（外加 0x606C 判方向）——所以能在操作者察觉之前指出异常轴。
     * 三类独立故障：不跟随（主站下命令而轴不动，即现场报告的"电机停止、0x607A 继续
     * 涨"）、反向（轴逆着命令转，即"正设定值下速度变成负的"）、失控（转速远超命令，
     * 或根本没有命令却在转）。确认时打一行、恢复时再打一行，持续期间慢速重打；轴
     * 正常时完全不打印。 */
    {
        UINT8 anom = CIA402_ANOM_OK;
        INT32 tgt_vel = pCiA402Axis->Objects.objTargetVelocity;
        INT32 act_vel = pCiA402Axis->Objects.objVelocityActualValue;
        BOOL  cmd_motion = (tgt_vel > CIA402_CMD_VEL_UNITS) ||
                           (tgt_vel < -CIA402_CMD_VEL_UNITS);
        BOOL  act_motion = (act_vel > CIA402_ACT_VEL_UNITS) ||
                           (act_vel < -CIA402_ACT_VEL_UNITS);
        /* The setpoint is only forwarded while the drive is enabled (see the
         * switch above), so judging "commanded but not moving" outside
         * OPERATION_ENABLED would blame an axis that is merely obeying.  A
         * dropped state is already reported by STATE-CHANGE.
         * 设定值只在驱动器使能时才下发（见上方 switch），因此在 OPERATION_ENABLED
         * 之外判"有命令却不动"等于怪罪一个正在服从命令的轴。状态跌落已由
         * STATE-CHANGE 单独上报。 */
        BOOL  motion_active = operational &&
                              (pCiA402Axis->i16State == STATE_OPERATION_ENABLED);

        /* Low-speed probe: sample the multi-turn position once per window. */
        if (++s_diag_pos_cnt[axis_id] >= CIA402_POS_WIN_CALLS)
        {
            INT64 dpos = (INT64)pCiA402Axis->Objects.objPositionActualValue -
                         (INT64)s_diag_last_pos[axis_id];

            s_diag_pos_dir[axis_id] = (dpos > 0) ? 1 : ((dpos < 0) ? -1 : 0);
            if (dpos < 0)
            {
                dpos = -dpos;
            }
            s_diag_pos_moving[axis_id] = (dpos >= (INT64)CIA402_POS_WIN_COUNTS);
            s_diag_last_pos[axis_id]   = pCiA402Axis->Objects.objPositionActualValue;
            s_diag_pos_cnt[axis_id]    = 0U;
        }
        /* A crawl is slow, not dead: fold the position evidence into the
         * velocity evidence so a small command stays observable.
         * 爬行是慢，不是死：把位置证据并入速度证据，使小命令仍然可观测。 */
        act_motion = act_motion || s_diag_pos_moving[axis_id];

        /* Direction of travel, shared by both modes.  Above the noise floor the
         * velocity feedback is authoritative; below it - which is exactly the
         * slow-command case - the position probe is, because a quantised
         * velocity can read exactly 0 while the axis is in fact creeping
         * forward.  Comparing signs against act_vel alone would then report a
         * healthy slow axis as MOVING-AGAINST.
         * 行进方向，两种模式共用。高于噪声门槛时以速度反馈为准；低于门槛——也就是
         * 低速命令这一情形——以位置探测为准：量化的速度可能恰好读成 0，而轴其实正
         * 在前进，此时只拿 act_vel 比符号会把一个健康的慢速轴报成 MOVING-AGAINST。 */
        act_dir = 0;
        if (act_motion && (CiA402_Abs32(act_vel) > CIA402_ACT_VEL_UNITS))
        {
            act_dir = (act_vel > 0) ? 1 : -1;
        }
        else if (s_diag_pos_moving[axis_id])
        {
            act_dir = s_diag_pos_dir[axis_id];
        }

        if (mode == CYCLIC_SYNC_VELOCITY_MODE)
        {
            /* 0x60FF in, 0x606C out: the following error is the velocity error.
             * 0x60FF 进、0x606C 出：本模式下跟随误差就是速度误差。 */
            INT64 runaway_lim;

            detail = act_vel;

            if (motion_active)
            {
                runaway_lim = (INT64)CIA402_RUNAWAY_FACTOR * CiA402_Abs32(tgt_vel) +
                              CIA402_RUNAWAY_MARGIN;

                if (cmd_motion && (act_dir != 0) && ((tgt_vel > 0) != (act_dir > 0)))
                {
                    anom = CIA402_ANOM_AGAINST;
                }
                else if (cmd_motion && (act_dir == 0))
                {
                    anom = CIA402_ANOM_NOT_FOLLOW;
                }
                else if ((INT64)CiA402_Abs32(act_vel) > runaway_lim)
                {
                    /* Also the "no command but the axis is still turning" case:
                     * with target 0 the limit collapses to the margin.
                     * 也覆盖"没有命令但轴还在转"：目标为 0 时该阈值退化为余量。 */
                    anom = CIA402_ANOM_RUNAWAY;
                }
            }
        }
        else if (mode == CYCLIC_SYNC_POSITION_MODE)
        {
            /* 0x607A in, 0x6064 out for the error, act_dir for the direction.
             * 0x607A 进、0x6064 出算误差、act_dir 判方向。 */
            detail = (INT32)((long long)pCiA402Axis->Objects.objTargetPosition -
                             (long long)pCiA402Axis->Objects.objPositionActualValue);

            if (motion_active)
            {
                BOOL err_big = (detail > CIA402_FOLLOW_ERR_UNITS) ||
                               (detail < -CIA402_FOLLOW_ERR_UNITS);

                if (err_big && (act_dir != 0) && ((detail > 0) != (act_dir > 0)))
                {
                    /* Large error and the axis is moving away from its target:
                     * the loop is following the wrong sign.  act_dir already
                     * falls back to the position probe at low speed.
                     * 误差很大且轴正远离目标：环路跟错了符号。act_dir 在低速时已自动
                     * 退化为位置探测给出的方向。 */
                    anom = CIA402_ANOM_AGAINST;
                }
                else if (err_big)
                {
                    anom = CIA402_ANOM_NOT_FOLLOW;
                }
            }
        }
        else
        {
            /* Not CSP/CSV: there is nothing to judge. */
            /* 非 CSP/CSV：无从判断。 */
            detail = 0;
        }

        {
            UINT8  prev_cls = s_diag_anom[axis_id];
            UINT32 dwell    = s_anom_dwell[anom];

            if (anom == CIA402_ANOM_OK)
            {
                if ((prev_cls != CIA402_ANOM_OK) &&
                    (s_diag_anom_cnt[axis_id] >= s_anom_dwell[prev_cls]))
                {
                    CiA402_LogAnomaly(axis_id, pCiA402Axis, "RECOVERED", detail);
                }
                s_diag_anom[axis_id]     = CIA402_ANOM_OK;
                s_diag_anom_cnt[axis_id] = 0U;
            }
            else
            {
                if (anom != prev_cls)
                {
                    /* New or different condition: restart the dwell window. */
                    /* 新增或换了类别：重新计时。 */
                    s_diag_anom[axis_id]     = anom;
                    s_diag_anom_cnt[axis_id] = 0U;
                }

                if (diag_log_confirm_once(&s_diag_anom_cnt[axis_id], dwell))
                {
                    CiA402_LogAnomaly(axis_id, pCiA402Axis, s_anom_name[anom], detail);
                }
            }
        }
    }
}
#else
void CiA402_DummyMotionControl(TCiA402Axis *pCiA402Axis)
{
    float IncFactor    = (float)0.0010922 * (float) pCiA402Axis->u32CycleTime;

    INT32 i32TargetVelocity = 0;
    /*Motion Controller shall only be triggered if application is trigger by DC Sync Signals,
    and a valid mode of operation is set*/

    /*calculate actual position */
    pCiA402Axis->fCurPosition += ((double)pCiA402Axis->Objects.objVelocityActualValue) * IncFactor;
    pCiA402Axis->Objects.objPositionActualValue = (INT32)(pCiA402Axis->fCurPosition);


    if(pCiA402Axis->bAxisFunctionEnabled &&
    pCiA402Axis->bLowLevelPowerApplied &&
    pCiA402Axis->bHighLevelPowerApplied &&
    !pCiA402Axis->bBrakeApplied)
    {
        if((pCiA402Axis->Objects.objSoftwarePositionLimit.i32MaxLimit> pCiA402Axis->Objects.objPositionActualValue
            || pCiA402Axis->Objects.objPositionActualValue > pCiA402Axis->Objects.objTargetPosition) &&
            (pCiA402Axis->Objects.objSoftwarePositionLimit.i32MinLimit < pCiA402Axis->Objects.objPositionActualValue
            || pCiA402Axis->Objects.objPositionActualValue < pCiA402Axis->Objects.objTargetPosition))
        {
            pCiA402Axis->Objects.objStatusWord &= ~STATUSWORD_INTERNAL_LIMIT;

            switch(pCiA402Axis->Objects.objModesOfOperationDisplay)
            {
            case CYCLIC_SYNC_POSITION_MODE:
                    if (IncFactor != 0)
                    {
                        i32TargetVelocity = (pCiA402Axis->Objects.objTargetPosition - pCiA402Axis->Objects.objPositionActualValue) / ((long)IncFactor);
                    }
                    else
                    {
                        i32TargetVelocity = 0;
                    }
                break;
            case CYCLIC_SYNC_VELOCITY_MODE:
                    if (pCiA402Axis->i16State == STATE_OPERATION_ENABLED)
                    {
                        i32TargetVelocity = pCiA402Axis->Objects.objTargetVelocity;
                    }
                    else
                    {
                        i32TargetVelocity = 0;
                    }
                break;
            default:
                break;
            }
        }
        else
        {
            pCiA402Axis->Objects.objStatusWord |= STATUSWORD_INTERNAL_LIMIT;
        }
    }
    pCiA402Axis->Objects.objVelocityActualValue= i32TargetVelocity;

    /*Accept new mode of operation*/
    pCiA402Axis->Objects.objModesOfOperationDisplay = pCiA402Axis->Objects.objModesOfOperation;

}
#endif

/////////////////////////////////////////////////////////////////////////////////////////
/**
 \return TRUE if moving on predefined ramp is finished

 \brief    CiA402-TransitionAction
 \brief this function shall calculate the desired Axis input values to move on a predefined ramp
 \brief if the ramp is finished return TRUE
*////////////////////////////////////////////////////////////////////////////////////////
BOOL CiA402_TransitionAction(INT16 Characteristic,TCiA402Axis *pCiA402Axis)
{
   switch(Characteristic)
   {

   case SLOW_DOWN_RAMP:
#if _WIN32
      #pragma message ("Warning: Implement slowdown ramp")
#else
      #warning "Implement slowdown ramp"
#endif
      return TRUE;
      break;
   case QUICKSTOP_RAMP:
#if _WIN32
      #pragma message ("Warning: Implement quick stop ramp ramp")
#else
      #warning "Implement quick stop ramp ramp"
#endif
      return TRUE;
      break;
   case STOP_ON_CURRENT_LIMIT:
#if _WIN32
      #pragma message ("Warning: Implement slowdown on current limit ramp")
#else
      #warning "Implement slowdown on current limit ramp"
#endif
      return TRUE;
      break;
   case STOP_ON_VOLTAGE_LIMIT:
#if _WIN32
      #pragma message ("Warning: Implement slowdown on voltage limit ramp")
#else
      #warning "Implement slowdown on voltage limit ramp"
#endif
      return TRUE;
      break;
   default:
      break;
   }
    return FALSE;
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
 \brief    CiA402-Application
 \brief check if a state transition is pending and pass desired ramp-code to CiA402TransitionAction()
 \brief if this functions returns true the state transition is finished.
*////////////////////////////////////////////////////////////////////////////////////////
void CiA402_Application(TCiA402Axis *pCiA402Axis)
{
    /*clear "Drive follows the command value" flag if the target values from the master overwritten by the local application*/
    if(pCiA402Axis->u16PendingOptionCode != 0 &&
        (pCiA402Axis->Objects.objModesOfOperationDisplay == CYCLIC_SYNC_POSITION_MODE ||
        pCiA402Axis->Objects.objModesOfOperationDisplay == CYCLIC_SYNC_VELOCITY_MODE))
    {
        pCiA402Axis->Objects.objStatusWord &= ~ STATUSWORD_DRIVE_FOLLOWS_COMMAND;
    }
    else
    {
        pCiA402Axis->Objects.objStatusWord |= STATUSWORD_DRIVE_FOLLOWS_COMMAND;
    }


    switch(pCiA402Axis->u16PendingOptionCode)
    {
    case 0x605A:
        /*state transition 11 is pending analyse shutdown option code (0x605A)*/
        {
            UINT16 ramp = pCiA402Axis->Objects.objQuickStopOptionCode;


            /*masked and execute specified quick stop ramp characteristic */
            if(pCiA402Axis->Objects.objQuickStopOptionCode > 4 && pCiA402Axis->Objects.objQuickStopOptionCode <9)
            {
                    if (pCiA402Axis->Objects.objQuickStopOptionCode == 5)
                    {
                        ramp = 1;
                    }
                if (pCiA402Axis->Objects.objQuickStopOptionCode == 6)
                {
                    ramp = 2;
                }
                if (pCiA402Axis->Objects.objQuickStopOptionCode == 7)
                {
                    ramp = 3;
                }
                if (pCiA402Axis->Objects.objQuickStopOptionCode == 8)
                {
                    ramp = 4;
                }
            }

            if(CiA402_TransitionAction(ramp,pCiA402Axis))
            {
                /*quick stop ramp is finished complete state transition*/
                pCiA402Axis->u16PendingOptionCode = 0x0;
                if(pCiA402Axis->Objects.objQuickStopOptionCode > 0 && pCiA402Axis->Objects.objQuickStopOptionCode < 5)
                {
                    pCiA402Axis->i16State = STATE_SWITCH_ON_DISABLED;    //continue state transition 12
                }
                else if (pCiA402Axis->Objects.objQuickStopOptionCode > 4 && pCiA402Axis->Objects.objQuickStopOptionCode < 9)
                {
                    pCiA402Axis->Objects.objStatusWord |= STATUSWORD_TARGET_REACHED;
                }
            }
        }
        break;
    case 0x605B:
        /*state transition 8 is pending analyse shutdown option code (0x605B)*/
        {
            if(CiA402_TransitionAction(pCiA402Axis->Objects.objShutdownOptionCode,pCiA402Axis))
            {
                /*shutdown ramp is finished complete state transition*/
                pCiA402Axis->u16PendingOptionCode = 0x0;
                pCiA402Axis->i16State = STATE_READY_TO_SWITCH_ON;    //continue state transition 8
            }
        }
        break;
    case 0x605C:
        /*state transition 5 is pending analyse Disable operation option code (0x605C)*/
        {
            if(CiA402_TransitionAction(pCiA402Axis->Objects.objDisableOperationOptionCode,pCiA402Axis))
            {
                /*disable operation ramp is finished complete state transition*/
                pCiA402Axis->u16PendingOptionCode = 0x0;
                pCiA402Axis->i16State = STATE_SWITCHED_ON;    //continue state transition 5
            }
        }
        break;

    case 0x605E:
        /*state transition 14 is pending analyse Fault reaction option code (0x605E)*/
        {
            if(CiA402_TransitionAction(pCiA402Axis->Objects.objFaultReactionCode,pCiA402Axis))
            {
                /*fault reaction ramp is finished complete state transition*/
                pCiA402Axis->u16PendingOptionCode = 0x0;
                pCiA402Axis->i16State = STATE_FAULT;    //continue state transition 14
            }
        }
        break;
    default:
        //pending transition code is invalid => values from the master are used
        pCiA402Axis->Objects.objStatusWord |= STATUSWORD_DRIVE_FOLLOWS_COMMAND;
        break;
    }
    /* Run the motion controller whenever a valid mode of operation is selected.
     * The original SSC sample gated this on DC sync only, which prevents
     * motion control when TwinCAT uses SM-Sync.  For real motors the cycle time
     * is not required.
     *
     * For CSP/CSV-only modules the ModeOfOperation object (0x6060) is not mapped
     * into the PDO, so TwinCAT cannot change it online.  Fall back to the only
     * supported mode advertised in 0x6502 so that the axis works immediately
     * after entering OP.
     *
     * When both CSV and CSP are advertised (0x180) default to CSV to match the
     * single-motor reference and the ESI default module. */
    if (pCiA402Axis->Objects.objModesOfOperation == 0)
    {
        if ((pCiA402Axis->Objects.objSupportedDriveModes == 0x100) ||
            (pCiA402Axis->Objects.objSupportedDriveModes == 0x180))
        {
            pCiA402Axis->Objects.objModesOfOperation = CYCLIC_SYNC_VELOCITY_MODE;
        }
        else if (pCiA402Axis->Objects.objSupportedDriveModes == 0x80)
        {
            pCiA402Axis->Objects.objModesOfOperation = CYCLIC_SYNC_POSITION_MODE;
        }
    }

    /* FW16: the dispatch used to be additionally gated on the 0x6502
     * supported-mode bit, ((objSupportedDriveModes >> (mode - 1)) & 0x1).  That
     * turned any mode/module mismatch into a dead axis: the setpoint stops
     * being forwarded, the master keeps ramping 0x607A and the axis never comes
     * back.  It is also why APPL_GenerateMapping had been hacked into
     * advertising 0x180 (CSP+CSV) on CSV-only modules, which lies to the master
     * through 0x6502.
     * A valid mode of operation is all that is required: CiA402_DummyMotionControl
     * checks bAxisFunctionEnabled / power / brake itself and only ever acts on
     * CSP or CSV - any other value falls through its default branch.
     * 不再用 0x6502 支持位做二次门控：模式与模块一旦不一致就会变成"轴停死、
     * 主站目标继续涨"且无法自行恢复。 */
    if (pCiA402Axis->Objects.objModesOfOperation != 0)
    {
        CiA402_DummyMotionControl(pCiA402Axis);
    }



}


/////////////////////////////////////////////////////////////////////////////////////////
/**
 \param     index                 index of the requested object.
 \param     subindex                subindex of the requested object.
 \param     dataSize                received data size of the SDO Download
 \param     pObjEntry            handle to the dictionary object returned by
                                     OBJ_GetObjectHandle which was called before
 \param    pData                    Pointer to the buffer where the written data can be copied from
 \param    bCompleteAccess    Indicates if a complete write of all subindices of the
                                     object shall be done or not

 \return    result of the write operation (0 (success) or an abort code (ABORTIDX_.... defined in
            sdosrv.h))

 \brief    This function writes "Configured Modules" Object 0xF030
*////////////////////////////////////////////////////////////////////////////////////////

UINT8 Write0xF030( UINT16 index, UINT8 subindex, UINT32 dataSize, UINT16 MBXMEM * pData, UINT8 bCompleteAccess )
{

    UINT16 i = subindex;
    UINT16 maxSubindex = sConfiguredModuleIdentList.u16SubIndex0;
    OBJCONST TSDOINFOENTRYDESC OBJMEM *pEntry;
    /* lastSubindex is used for complete access to make loop over the requested entries
       to be read, we initialize this variable with the requested subindex that only
       one loop will be done for a single access */
    UINT8 lastSubindex = subindex;

    if ( bCompleteAccess )
    {
        if ( subindex == 0 )
        {
            /* we change the subindex 0 */
            maxSubindex = (UINT8) pData[0];
        }

        /* we write until the maximum subindex */
        lastSubindex = (UINT8)maxSubindex;
    }
    else
        if (subindex > maxSubindex)
        {
            /* the maximum subindex is reached */
            return ABORTIDX_SUBINDEX_NOT_EXISTING;
        }
    else
    {
        /* we check the write access for single accesses here, a complete write access
           is allowed if at least one entry is writable (in this case the values for the
            read only entries shall be ignored) */
        /* we get the corresponding entry description */
        pEntry = &asEntryDesc0xF030[subindex];

        /* check if we have write access (bits 3-5 (PREOP, SAFEOP, OP) of ObjAccess)
           by comparing with the actual state (bits 1-3 (PREOP, SAFEOP, OP) of AL Status) */
        if (0 == (((UINT8) ((pEntry->ObjAccess & ACCESS_WRITE) >> 2)) & (nAlStatus & STATE_MASK) ))
        {
            /* we don't have write access */
            if ( (pEntry->ObjAccess & ACCESS_WRITE) == 0 )
            {
                /* it is a read only entry */
                return ABORTIDX_READ_ONLY_ENTRY;
            }
            else
            {
                /* we don't have write access in this state */
                return ABORTIDX_IN_THIS_STATE_DATA_CANNOT_BE_READ_OR_STORED;
            }
        }
    }

        /* we use the standard write function */
        for (i = subindex; i <= lastSubindex; i++)
        {
            /* we have to copy the entry */
            if (i == 0)
            {
                /*check if the value for subindex0 is valid */
                if(MAX_AXES < (UINT8) pData[0])
                {
                    return ABORTIDX_VALUE_TOO_GREAT;
                }

                sConfiguredModuleIdentList.u16SubIndex0 =  pData[0];

                /* we increment the destination pointer by 2 because the subindex 0 will be
                    transmitted as UINT16 for a complete access */
                pData++;
            }
            else
            {
                UINT32 CurValue = sConfiguredModuleIdentList.aEntries[(i-1)];
                UINT16 MBXMEM *pVarPtr = (UINT16 MBXMEM *) &sConfiguredModuleIdentList.aEntries[(i-1)];

                pVarPtr[0] = pData[0];
                pVarPtr[1] = pData[1];
                pData += 2;

                /*Check if valid value was written*/
                if((sConfiguredModuleIdentList.aEntries[(i-1)] != (UINT32)CSV_CSP_MODULE_ID)
                && (sConfiguredModuleIdentList.aEntries[(i-1)] != (UINT32)CSP_MODULE_ID)
                && (sConfiguredModuleIdentList.aEntries[(i-1)] != (UINT32)CSV_MODULE_ID)
                && (sConfiguredModuleIdentList.aEntries[(i-1)] != 0))
                {
                    /*write previous value*/
                    sConfiguredModuleIdentList.aEntries[(i-1)] = CurValue;

                    /*reset subindex 0 (if required)*/
                    if(sConfiguredModuleIdentList.aEntries[(i-1)] != 0)
                    {
                        sConfiguredModuleIdentList.u16SubIndex0 = i;
                    }
                    else
                    {
                        /*current entry is 0 => set subindex0 value i-1*/
                        sConfiguredModuleIdentList.u16SubIndex0 = (i-1);
                    }


                    return ABORTIDX_VALUE_EXCEEDED;
                }
           }
        }

        /*Update PDO assign objects and 0xF010 (Module Profile List)*/
        {
        UINT8 cnt = 0;

        /*Update 0xF010.0 */
        sModuleProfileInfo.u16SubIndex0 = sConfiguredModuleIdentList.u16SubIndex0;
        
        /*Update PDO assign SI0*/
        sRxPDOassign.u16SubIndex0 = sConfiguredModuleIdentList.u16SubIndex0;
        sTxPDOassign.u16SubIndex0 = sConfiguredModuleIdentList.u16SubIndex0;

        for (cnt = 0 ; cnt < sConfiguredModuleIdentList.u16SubIndex0; cnt++)
        {
            /*all Modules have the same profile number*/
/*ECATCHANGE_START(V5.13) CIA402 2*/
            sModuleProfileInfo.aEntries[cnt] = (DEVICE_PROFILE_TYPE >> 16);
/*ECATCHANGE_END(V5.13) CIA402 2*/

            switch(sConfiguredModuleIdentList.aEntries[cnt])
            {
                case CSV_CSP_MODULE_ID:
                    sRxPDOassign.aEntries[cnt] = (0x1600 +(0x10*cnt));
                    sTxPDOassign.aEntries[cnt] = (0x1A00 +(0x10*cnt));
                break;
                case CSP_MODULE_ID:
                    sRxPDOassign.aEntries[cnt] = (0x1601 +(0x10*cnt));
                    sTxPDOassign.aEntries[cnt] = (0x1A01 +(0x10*cnt));
                break;
                case CSV_MODULE_ID:
                    sRxPDOassign.aEntries[cnt] = (0x1602 +(0x10*cnt));
                    sTxPDOassign.aEntries[cnt] = (0x1A02 +(0x10*cnt));
                break;
                default:
                    sRxPDOassign.aEntries[cnt] = 0;
                    sTxPDOassign.aEntries[cnt] = 0;

                    sModuleProfileInfo.aEntries[cnt] = 0;
                break;
            }
        }
        }

    return 0;
}

/*-----------------------------------------------------------------------------------------
------
------    generic functions
------
-----------------------------------------------------------------------------------------*/
/////////////////////////////////////////////////////////////////////////////////////////
/**
 \brief    The function is called when an error state was acknowledged by the master

*////////////////////////////////////////////////////////////////////////////////////////

void    APPL_AckErrorInd(UINT16 stateTrans)
{
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
 \return    AL Status Code (see ecatslv.h ALSTATUSCODE_....)

 \brief    The function is called in the state transition from INIT to PREOP when
           all general settings were checked to start the mailbox handler. This function
           informs the application about the state transition, the application can refuse
           the state transition when returning an AL Status error code.
           The return code NOERROR_INWORK can be used, if the application cannot confirm
           the state transition immediately, in that case the application need to be complete 
           the transition by calling ECAT_StateChange.

*////////////////////////////////////////////////////////////////////////////////////////

UINT16 APPL_StartMailboxHandler(void)
{
    return ALSTATUSCODE_NOERROR;
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
 \return     0, NOERROR_INWORK

 \brief    The function is called in the state transition from PREEOP to INIT
           to stop the mailbox handler. This functions informs the application
           about the state transition, the application cannot refuse
           the state transition.

*////////////////////////////////////////////////////////////////////////////////////////

UINT16 APPL_StopMailboxHandler(void)
{
    return ALSTATUSCODE_NOERROR;
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
 \param    pIntMask    pointer to the AL Event Mask which will be written to the AL event Mask
                        register (0x204) when this function is succeeded. The event mask can be adapted
                        in this function
 \return    AL Status Code (see ecatslv.h ALSTATUSCODE_....)

 \brief    The function is called in the state transition from PREOP to SAFEOP when
             all general settings were checked to start the input handler. This function
             informs the application about the state transition, the application can refuse
             the state transition when returning an AL Status error code.
            The return code NOERROR_INWORK can be used, if the application cannot confirm
            the state transition immediately, in that case the application need to be complete 
            the transition by calling ECAT_StateChange.
*////////////////////////////////////////////////////////////////////////////////////////

UINT16 APPL_StartInputHandler(UINT16 *pIntMask)
{
    UINT32 Sync0CycleTime = 0;
    if(sConfiguredModuleIdentList.u16SubIndex0 == 0)
    {
        /* Object 0xF030 was not written before 
        * => update object 0xF010 (Module profile list) and 0xF050 (Detected Module List)*/
    
        UINT8 cnt = 0;


        /*Update 0xF010.0 */
        sModuleProfileInfo.u16SubIndex0 = sRxPDOassign.u16SubIndex0;

        /*Update 0xF050.0*/
        sDetectedModuleIdentList.u16SubIndex0 = sRxPDOassign.u16SubIndex0;
        
        for (cnt = 0 ; cnt < sRxPDOassign.u16SubIndex0; cnt++)
        {
            /*all Modules have the same profile number*/
/*ECATCHANGE_START(V5.13) CIA402 2*/
            sModuleProfileInfo.aEntries[cnt] = (DEVICE_PROFILE_TYPE >> 16);
/*ECATCHANGE_END(V5.13) CIA402 2*/

            switch((sRxPDOassign.aEntries[cnt] & 0x000F)) //get only identification of the PDO mapping object
            {
                case 0x0:   //csv/csp PDO selected
                    sDetectedModuleIdentList.aEntries[cnt] = CSV_CSP_MODULE_ID;
                break;
                case 0x1:   //csp PDO selected
                    sDetectedModuleIdentList.aEntries[cnt] = CSP_MODULE_ID;
                break;
                case 0x2:   //csv PDO selected
                    sDetectedModuleIdentList.aEntries[cnt] = CSV_MODULE_ID;
                break;

            }
            
        }
    }

    HW_EscReadDWord(Sync0CycleTime, ESC_DC_SYNC0_CYCLETIME_OFFSET);
    Sync0CycleTime = SWAPDWORD(Sync0CycleTime);

    /*Init CiA402 structure if the device is in SM Sync mode
    the CiA402 structure will be Initialized after calculation of the Cycle time*/
    if(bDcSyncActive == TRUE)
    {
        UINT16 i;
        Sync0CycleTime = Sync0CycleTime / 1000; //get cycle time in us
        for(i = 0; i< MAX_AXES;i++)
        {
                if (LocalAxes[i].bAxisIsActive)
                {
                    LocalAxes[i].u32CycleTime = Sync0CycleTime;
                }
        }
    }

    return ALSTATUSCODE_NOERROR;
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
 \return     0, NOERROR_INWORK

 \brief    The function is called in the state transition from SAFEOP to PREEOP
             to stop the input handler. This functions informs the application
             about the state transition, the application cannot refuse
             the state transition.

*////////////////////////////////////////////////////////////////////////////////////////

UINT16 APPL_StopInputHandler(void)
{
    return ALSTATUSCODE_NOERROR;
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
 \return    AL Status Code (see ecatslv.h ALSTATUSCODE_....)

 \brief    The function is called in the state transition from SAFEOP to OP when
             all general settings were checked to start the output handler. This function
             informs the application about the state transition, the application can refuse
             the state transition when returning an AL Status error code.
           The return code NOERROR_INWORK can be used, if the application cannot confirm
           the state transition immediately, in that case the application need to be complete 
           the transition by calling ECAT_StateChange.
*////////////////////////////////////////////////////////////////////////////////////////

UINT16 APPL_StartOutputHandler(void)
{
    return ALSTATUSCODE_NOERROR;
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
 \return     0, NOERROR_INWORK

 \brief    The function is called in the state transition from OP to SAFEOP
             to stop the output handler. This functions informs the application
             about the state transition, the application cannot refuse
             the state transition.

*////////////////////////////////////////////////////////////////////////////////////////

UINT16 APPL_StopOutputHandler(void)
{
    return ALSTATUSCODE_NOERROR;
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
\return     0(ALSTATUSCODE_NOERROR), NOERROR_INWORK
\param      pInputSize  pointer to save the input process data length
\param      pOutputSize  pointer to save the output process data length

\brief    This function calculates the process data sizes from the actual SM-PDO-Assign
            and PDO mapping
*////////////////////////////////////////////////////////////////////////////////////////
UINT16 APPL_GenerateMapping(UINT16* pInputSize,UINT16* pOutputSize)
{
    UINT16 result = ALSTATUSCODE_NOERROR;
    UINT16 PDOAssignEntryCnt = 0;
    UINT8 AxisIndex = 0;
    UINT16 u16cnt = 0;
    UINT16 InputSize = 0;
    UINT16 OutputSize = 0;
    TOBJECT OBJMEM *pDiCEntry = NULL;


    if (sRxPDOassign.u16SubIndex0 > MAX_AXES)
    {
        return ALSTATUSCODE_NOVALIDOUTPUTS;
    }

    /*Update object dictionary according to activated axis
    which axes are activated is calculated by object 0x1C12*/
    for(PDOAssignEntryCnt = 0; PDOAssignEntryCnt < sRxPDOassign.u16SubIndex0; PDOAssignEntryCnt++)
    {
        /*The PDO mapping objects are specified with an 0x10 offset => get the axis index*/
        AxisIndex = (sRxPDOassign.aEntries[PDOAssignEntryCnt] & 0xF0) >> 4;

        if(AxisIndex == PDOAssignEntryCnt)
        {
            /*Axis is mapped to process data check if axis objects need to be added to the object dictionary*/

            if(!LocalAxes[PDOAssignEntryCnt].bAxisIsActive)
            {
                /*add objects to dictionary*/
                pDiCEntry = LocalAxes[PDOAssignEntryCnt].ObjDic;

                while(pDiCEntry->Index != 0xFFFF)
                {
                    result = COE_AddObjectToDic(pDiCEntry);

                    if(result != 0)
                    {
                        return result;
                    }

                    pDiCEntry++;    //get next entry
                }

                
                LocalAxes[PDOAssignEntryCnt].bAxisIsActive = TRUE;
            }

        }
        else
        {
            /*Axis is not mapped to process data check if axis objects need to be removed from object dictionary*/
            if(LocalAxes[PDOAssignEntryCnt].bAxisIsActive)
            {
                /*add objects to dictionary*/
                pDiCEntry = LocalAxes[PDOAssignEntryCnt].ObjDic;

                while(pDiCEntry->Index != 0xFFFF)
                {
                    COE_RemoveDicEntry(pDiCEntry->Index);

                    pDiCEntry++;    //get next entry
                }

                
                LocalAxes[PDOAssignEntryCnt].bAxisIsActive = FALSE;
            }
        }

    }

    /*Scan object 0x1C12 RXPDO assign*/
    for(PDOAssignEntryCnt = 0; PDOAssignEntryCnt < sRxPDOassign.u16SubIndex0; PDOAssignEntryCnt++)
    {
        switch ((sRxPDOassign.aEntries[PDOAssignEntryCnt] & 0x000F))    //mask Axis type (supported modes)
        {
            case 0:
                /*drive mode supported    csv(cyclic sync velocity) : bit 8
                                        csp (cyclic sync position) : bit 7*/
                LocalAxes[PDOAssignEntryCnt].Objects.objSupportedDriveModes = 0x180;
                for(u16cnt =0 ; u16cnt < LocalAxes[PDOAssignEntryCnt].Objects.sRxPDOMap0.u16SubIndex0;u16cnt++)
                {
                    OutputSize +=(UINT16)(LocalAxes[PDOAssignEntryCnt].Objects.sRxPDOMap0.aEntries[u16cnt] & 0xFF);
                }
                break;
            case 1:
                /*drive mode supported    csp (cyclic sync position) : bit 7*/
                LocalAxes[PDOAssignEntryCnt].Objects.objSupportedDriveModes = 0x80;
                for(u16cnt =0 ; u16cnt < LocalAxes[PDOAssignEntryCnt].Objects.sRxPDOMap1.u16SubIndex0;u16cnt++)
                {
                    OutputSize +=(UINT16)(LocalAxes[PDOAssignEntryCnt].Objects.sRxPDOMap1.aEntries[u16cnt] & 0xFF);
                }
                break;
            case 2:
                    /*drive mode supported    csv(cyclic sync velocity) : bit 8
                     * This module carries no position PDO, so 0x6502 must NOT
                     * advertise CSP.  Keep it at 0x100 - the dispatcher no longer
                     * depends on this bit, so an honest value is safe now.
                     * 本模块没有位置 PDO，0x6502 不得宣称支持 CSP。*/
                LocalAxes[PDOAssignEntryCnt].Objects.objSupportedDriveModes= 0x100;
                for(u16cnt =0 ; u16cnt < LocalAxes[PDOAssignEntryCnt].Objects.sRxPDOMap2.u16SubIndex0;u16cnt++)
                {
                    OutputSize += (UINT16)(LocalAxes[PDOAssignEntryCnt].Objects.sRxPDOMap2.aEntries[u16cnt] & 0xFF);;
                }
                break;
        }
    }

    OutputSize = OutputSize >> 3;

    if(result == 0)
    {
        /*Scan Object 0x1C13 TXPDO assign*/
        for(PDOAssignEntryCnt = 0; PDOAssignEntryCnt < sTxPDOassign.u16SubIndex0; PDOAssignEntryCnt++)
        {
            switch ((sTxPDOassign.aEntries[PDOAssignEntryCnt] & 0x000F))    //mask Axis type (supported modes)
            {
            case 0: /*csp/csv*/
                for(u16cnt =0 ; u16cnt < LocalAxes[PDOAssignEntryCnt].Objects.sTxPDOMap0.u16SubIndex0;u16cnt++)
                {
                    InputSize +=(UINT16)(LocalAxes[PDOAssignEntryCnt].Objects.sTxPDOMap0.aEntries[u16cnt] & 0xFF);
                }
                break;
            case 1: /*csp*/
                for(u16cnt =0 ; u16cnt < LocalAxes[PDOAssignEntryCnt].Objects.sTxPDOMap1.u16SubIndex0;u16cnt++)
                {
                    InputSize +=(UINT16)(LocalAxes[PDOAssignEntryCnt].Objects.sTxPDOMap1.aEntries[u16cnt] & 0xFF);
                }
                break;
            case 2: /*csv*/
                for(u16cnt =0 ; u16cnt < LocalAxes[PDOAssignEntryCnt].Objects.sTxPDOMap2.u16SubIndex0;u16cnt++)
                {
                    InputSize +=(UINT16)(LocalAxes[PDOAssignEntryCnt].Objects.sTxPDOMap2.aEntries[u16cnt] & 0xFF);
                }
                break;
            }
        }
        
        InputSize = InputSize >> 3;
    }

    *pInputSize = InputSize;
    *pOutputSize = OutputSize;
    return result;
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
\param      pData  pointer to input process data
\brief      This function will copies the inputs from the local memory to the ESC memory
            to the hardware
*////////////////////////////////////////////////////////////////////////////////////////
void APPL_InputMapping(UINT16* pData)
{
    UINT16 j = 0;
    UINT8 *pTmpData = (UINT8 *)pData;
    UINT8 AxisIndex;

    for (j = 0; j < sTxPDOassign.u16SubIndex0; j++)
    {
        /*The Axis index is based on the PDO mapping offset (0x10)*/
        AxisIndex = ((sTxPDOassign.aEntries[j] & 0xF0) >> 4);

        /* HPM_MOD START - bounds check, see APPL_OutputMapping(). ;边界检查。 */
        if (AxisIndex >= MAX_AXES)
        {
            continue;
        }
        /* HPM_MOD END */

        switch ((sTxPDOassign.aEntries[j]& 0x000F))
        {
        case 0:    //copy csp/csv TxPDO entries
            {
                TCiA402PDO1A00 *pInputs = (TCiA402PDO1A00 *)pTmpData;

                pInputs->ObjStatusWord = SWAPWORD(LocalAxes[AxisIndex].Objects.objStatusWord);
                #if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                pInputs->ObjPositionActualValue = SWAPDWORD(motor_get_actual_position(AxisIndex));
                pInputs->ObjVelocityActualValue = SWAPDWORD(motor_get_actual_speed(AxisIndex));
                #else
                pInputs->ObjPositionActualValue = SWAPDWORD(LocalAxes[AxisIndex].Objects.objPositionActualValue);
                pInputs->ObjVelocityActualValue = SWAPDWORD(LocalAxes[AxisIndex].Objects.objVelocityActualValue);
                #endif
                pInputs->ObjModesOfOperationDisplay = SWAPWORD((LocalAxes[AxisIndex].Objects.objModesOfOperationDisplay & 0x00FF));

                /*shift pointer PDO mapping object following*/
                if(j < (sTxPDOassign.u16SubIndex0 - 1))
                    pTmpData += SIZEOF(TCiA402PDO1A00);
            }
            break;
        case 1://copy csp TxPDO entries
            {
                TCiA402PDO1A01 *pInputs = (TCiA402PDO1A01 *)pTmpData;

                pInputs->ObjStatusWord = SWAPWORD(LocalAxes[AxisIndex].Objects.objStatusWord);
                #if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                pInputs->ObjPositionActualValue = SWAPDWORD(motor_get_actual_position(AxisIndex));
                #else
                pInputs->ObjPositionActualValue = SWAPDWORD(LocalAxes[AxisIndex].Objects.objPositionActualValue);
                #endif

                /*shift pointer PDO mapping object following*/
                if (j < (sTxPDOassign.u16SubIndex0 - 1))
                {
                    pTmpData += SIZEOF(TCiA402PDO1A01);
                }
            }
            break;
        case 2://copy csv TxPDO entries
            {
                TCiA402PDO1A02 *pInputs = (TCiA402PDO1A02 *)pTmpData;

                pInputs->ObjStatusWord = SWAPWORD(LocalAxes[AxisIndex].Objects.objStatusWord);
                #if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
                pInputs->ObjPositionActualValue = SWAPDWORD(motor_get_actual_position(AxisIndex));
                #else
                pInputs->ObjPositionActualValue = SWAPDWORD(LocalAxes[AxisIndex].Objects.objPositionActualValue);
                #endif
            
                /*shift pointer PDO mapping object following*/
                if (j < (sTxPDOassign.u16SubIndex0 - 1))
                {
                    pTmpData += SIZEOF(TCiA402PDO1A02);
                }
            }
            break;
        }    //switch TXPDO entry
    }
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
\param      pData  pointer to output process data

\brief    This function will copies the outputs from the ESC memory to the local memory
            to the hardware
*////////////////////////////////////////////////////////////////////////////////////////
void APPL_OutputMapping(UINT16* pData)
{
#if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
    motor_ipc_shm_get()->ecat_pdo_count++;
#endif
    UINT16 j = 0;
    UINT8 *pTmpData = (UINT8 *)pData;
    UINT8 AxisIndex;

    for (j = 0; j < sRxPDOassign.u16SubIndex0; j++)
    {
        /*The Axis index is based on the PDO mapping offset (0x10)*/
        AxisIndex = ((sRxPDOassign.aEntries[j] & 0xF0) >> 4);

        /* HPM_MOD START - bounds check.  The axis number is whatever the master
         * wrote into 0x1C12; nothing guarantees it addresses one of the axes
         * this firmware implements.  Skipping the entry is the only safe
         * answer - an unchecked index writes past LocalAxes[] and past every
         * per-axis array in the shim.
         * HPM_MOD 起始：边界检查。轴号来自主站写入 0x1C12 的内容，没有任何东西保证
         * 它对应本固件实现的轴。跳过该条目是唯一安全的选择——不检查就会越过 LocalAxes[]
         * 以及 shim 中所有逐轴数组。 */
        if (AxisIndex >= MAX_AXES)
        {
            continue;
        }
        /* HPM_MOD END */

        switch ((sRxPDOassign.aEntries[j] & 0x000F))
        {
        case 0:    //csp/csv RxPDO    entries
            {
            TCiA402PDO1600 *pOutputs = (TCiA402PDO1600 *)pTmpData;

            LocalAxes[AxisIndex].Objects.objControlWord = SWAPWORD(pOutputs->ObjControlWord);
            LocalAxes[AxisIndex].Objects.objTargetPosition = SWAPDWORD(pOutputs->ObjTargetPosition);
            LocalAxes[AxisIndex].Objects.objTargetVelocity    = SWAPDWORD(pOutputs->ObjTargetVelocity);
            LocalAxes[AxisIndex].Objects.objModesOfOperation = SWAPWORD((pOutputs->ObjModesOfOperation & 0x00FF));

            #if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
            /* HPM_MOD START - select the closed loop on a mode CHANGE only.
             *
             * This callback runs in the EtherCAT PDO ISR, once per axis per
             * cycle, and used to re-select the loop unconditionally every
             * time.  Three problems with that:
             *  1. it took a cross-core critical section plus a command publish
             *     per axis per cycle to send a value that almost never changes;
             *  2. it re-enabled the loop even when the CiA402 state machine had
             *     just disabled the axis, so a disable was undone one cycle
             *     later;
             *  3. it was a second writer of the mutually exclusive
             *     speed/position enable pair, the other being *_loop_set() -
             *     the race that could freeze one axis while driving another
             *     backwards.
             * Edge-triggering removes all three and costs nothing:
             * motor_*_loop_set() re-selects the loop on every setpoint anyway,
             * so an axis can never be left on the wrong loop.
             * HPM_MOD 起始：仅在模式"变化"时选择闭环（详见上方英文注释）。 */
            {
                static UINT16 s_applied_mode[MAX_AXES];
                static BOOL   s_applied_mode_valid[MAX_AXES];
                UINT16 mode_now = LocalAxes[AxisIndex].Objects.objModesOfOperation;

                if ((!s_applied_mode_valid[AxisIndex]) ||
                    (s_applied_mode[AxisIndex] != mode_now))
                {
                    s_applied_mode_valid[AxisIndex] = TRUE;
                    s_applied_mode[AxisIndex] = mode_now;

                    if (mode_now == CYCLIC_SYNC_POSITION_MODE) {
                        motor_postion_loop_init(AxisIndex);
                    } else if (mode_now == CYCLIC_SYNC_VELOCITY_MODE) {
                        motor_speed_loop_init(AxisIndex);
                    }
                }
            }
            /* HPM_MOD END */
            #endif


            /*shift pointer PDO mapping object following*/
            if (j < (sRxPDOassign.u16SubIndex0 - 1))
            {
                pTmpData += SIZEOF(TCiA402PDO1600);
            }
            }
            break;
        case 1:    //csp RxPDO    entries
            {
            TCiA402PDO1601 *pOutputs = (TCiA402PDO1601 *)pTmpData;

            LocalAxes[AxisIndex].Objects.objControlWord = SWAPWORD(pOutputs->ObjControlWord);
            LocalAxes[AxisIndex].Objects.objTargetPosition = SWAPDWORD(pOutputs->ObjTargetPosition);

            /*shift pointer PDO mapping object following*/
            if (j < (sRxPDOassign.u16SubIndex0 - 1))
            {
                pTmpData += SIZEOF(TCiA402PDO1601);
            }
            }
            break;
        case 2:    //csv RxPDO    entries
            {
            TCiA402PDO1602 *pOutputs = (TCiA402PDO1602 *)pTmpData;

            LocalAxes[AxisIndex].Objects.objControlWord = SWAPWORD(pOutputs->ObjControlWord);
            LocalAxes[AxisIndex].Objects.objTargetVelocity    = SWAPDWORD(pOutputs->ObjTargetVelocity);

            /*shift pointer PDO mapping object following*/
            if (j < (sRxPDOassign.u16SubIndex0 - 1))
            {
                pTmpData += SIZEOF(TCiA402PDO1602);
            }
            }
            break;
        }
    }
}
/////////////////////////////////////////////////////////////////////////////////////////
/**
\brief    This function will called from the synchronisation ISR 
            or from the mainloop if no synchronisation is supported
*////////////////////////////////////////////////////////////////////////////////////////
void APPL_Application(void)
{
#if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
    motor_ipc_shared_t *diag_shm = motor_ipc_shm_get();
    diag_shm->ecat_app_count++;
    diag_shm->ecat_state = nAlStatus;
    /* bits: DC sync, ESC sync interrupt, first outputs, outputs running. */
    diag_shm->ecat_sync_flags = (bDcSyncActive ? 1U : 0U) |
        (bEscIntEnabled ? 2U : 0U) | (bEcatFirstOutputsReceived ? 4U : 0U) |
        (bEcatOutputUpdateRunning ? 8U : 0U);
#endif
    UINT16 i;
    for(i = 0; i < MAX_AXES;i++)
    {
            if (LocalAxes[i].bAxisIsActive)
            {
                CiA402_Application(&LocalAxes[i]);
            }
    }
#if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
    /* One EtherCAT application pass produces one complete four-axis command
     * generation.  Individual shim setters only stage their fields; publishing
     * here prevents Core1 from observing a mixture of different PDO passes. */
    motor_ipc_shm_publish_commands();
#endif
}

/////////////////////////////////////////////////////////////////////////////////////////
/**
 \return    The Explicit Device ID of the EtherCAT slave

 \brief     Calculate the Explicit Device ID
*////////////////////////////////////////////////////////////////////////////////////////
UINT16 APPL_GetDeviceID(void)
{
    return 0x0005;
}

#if defined(CONFIG_CIA402_USING_ACTUAL_MOTOR) && CONFIG_CIA402_USING_ACTUAL_MOTOR
/* ---------------------------------------------------------------------------
 * HPM_MOD START - vendor object helpers.
 *
 * The 4-axis port addressed an axis from a CoE index as
 * (Index - 0x6000) / 0x800 and then indexed LocalAxes[] with the result, with
 * no upper bound.  A read of e.g. 0x7064 - or any index the object dictionary
 * happens to route here - walks off the array.  Validate first.
 * 四轴移植用 (Index - 0x6000)/0x800 从 CoE 索引推出轴号，随后直接索引 LocalAxes[]，
 * 没有上界。读取诸如 0x7064 之类的索引——或任何被对象字典路由过来的索引——都会越界。
 * 因此先做校验。
 * ------------------------------------------------------------------------- */
static BOOL CiA402_AxisFromCoEIndex(UINT16 Index, uint8_t *axis_id)
{
    UINT16 a;

    if (Index < 0x6000U) {
        return FALSE;
    }
    a = (UINT16)((Index - 0x6000U) / 0x800U);
    if (a >= (UINT16)MAX_AXES) {
        return FALSE;
    }
    *axis_id = (uint8_t)a;
    return TRUE;
}

/* pData points into the mailbox buffer as a UINT16*, so a 32-bit store through
 * a cast pointer is not guaranteed to be 4-byte aligned and RISC-V may fault on
 * it.  Copy the bytes instead.  ;pData 是邮箱缓冲里的 UINT16*，强制转换后做 32 位
 * 存储不保证 4 字节对齐，RISC-V 可能异常；改为按字节拷贝。 */
static void CiA402_Store32(UINT16 *pData, UINT32 v)
{
    UINT8 *p = (UINT8 *)pData;

    p[0] = (UINT8)(v & 0xFFU);
    p[1] = (UINT8)((v >> 8) & 0xFFU);
    p[2] = (UINT8)((v >> 16) & 0xFFU);
    p[3] = (UINT8)((v >> 24) & 0xFFU);
}
/* HPM_MOD END */

UINT8 ObjRead0x6064( UINT16 Index, UINT8 Subindex, UINT32 Size, UINT16 MBXMEM * pData, UINT8 bCompleteAccess)
{
    uint8_t axis_id;

    if(bCompleteAccess)
    {
        return ABORTIDX_UNSUPPORTED_ACCESS;
    }
    if(!CiA402_AxisFromCoEIndex(Index, &axis_id))
    {
        return ABORTIDX_OBJECT_NOT_EXISTING;
    }
    /* HPM_MOD: refusing a short size keeps a 2-byte request from being
     * answered with a 4-byte store past the end of the buffer.
     * HPM_MOD：拒绝过短的尺寸，避免用 4 字节写越过缓冲末尾去回应 2 字节请求。 */
    if(Size < (UINT32)sizeof(INT32))
    {
        return ABORTIDX_PARAM_LENGTH_TOO_SHORT;
    }

    if(Subindex == 0)
    {
        CiA402_Store32(pData, (UINT32)motor_get_actual_position(axis_id));
    } else {
        return ABORTIDX_SUBINDEX_NOT_EXISTING;
    }
 return 0;
}

UINT8 ObjRead0x606c( UINT16 Index, UINT8 Subindex, UINT32 Size, UINT16 MBXMEM * pData, UINT8 bCompleteAccess)
{
    uint8_t axis_id;

    if(bCompleteAccess)
    {
        return ABORTIDX_UNSUPPORTED_ACCESS;
    }
    if(!CiA402_AxisFromCoEIndex(Index, &axis_id))
    {
        return ABORTIDX_OBJECT_NOT_EXISTING;
    }
    if(Size < (UINT32)sizeof(UINT32))
    {
        return ABORTIDX_PARAM_LENGTH_TOO_SHORT;
    }

    if(Subindex == 0)
    {
            CiA402_Store32(pData, (UINT32)motor_get_actual_speed(axis_id));
    } else {
        return ABORTIDX_SUBINDEX_NOT_EXISTING;
    }
 return 0;
}

UINT8 ObjRead0x6060( UINT16 Index, UINT8 Subindex, UINT32 Size, UINT16 MBXMEM * pData, UINT8 bCompleteAccess)
{
    uint8_t axis_id;

    if(bCompleteAccess)
    {
        return ABORTIDX_UNSUPPORTED_ACCESS;
    }
    if(!CiA402_AxisFromCoEIndex(Index, &axis_id))
    {
        return ABORTIDX_OBJECT_NOT_EXISTING;
    }

    if(Subindex == 0)
    {
        /* HPM_MOD - report the loop that is actually selected in the shim,
         * read back as one consistent snapshot of the mutually exclusive
         * speed/position pair.  Reading g_motor_state[] instead made this a
         * second, independently maintained "current mode": a master doing an
         * SDO read of 0x6060 could be told CSV while the axis was being driven
         * in CSP, because the two were only kept in step by convention.
         * HPM_MOD：回报 shim 中真正被选中的闭环，并按"速度/位置"这对互斥标志的一致
         * 快照读回。原先读 g_motor_state[] 等于维护了第二份"当前模式"：主站用 SDO 读
         * 0x6060 时可能被告知 CSV，而轴正按 CSP 驱动——两者只是靠约定保持一致。 */
        switch (motor_ipc_shm_get_loop_mode(axis_id))
        {
        case MOTOR_IPC_LOOP_SPEED:
            CiA402_Store32(pData, (UINT32)CYCLIC_SYNC_VELOCITY_MODE);
            break;
        case MOTOR_IPC_LOOP_POSITION:
            CiA402_Store32(pData, (UINT32)CYCLIC_SYNC_POSITION_MODE);
            break;
        default:
            /* Torn or unselected: report "no mode" rather than a guess.
             * 撕裂或未选择：报"无模式"，而不是猜一个。 */
            CiA402_Store32(pData, (UINT32)NO_MODE);
            break;
        }
    } else {
        return ABORTIDX_SUBINDEX_NOT_EXISTING;
    }
 return 0;
}

UINT8 ObjWrite0x6060( UINT16 Index, UINT8 Subindex, UINT32 Size, UINT16 MBXMEM * pData, UINT8 bCompleteAccess)
{
    uint8_t axis_id;

   if ( bCompleteAccess )
   {
      /* Complete Access is not supported for object 0x1010 */
      return ABORTIDX_UNSUPPORTED_ACCESS;
   }
   if(!CiA402_AxisFromCoEIndex(Index, &axis_id))
   {
      return ABORTIDX_OBJECT_NOT_EXISTING;
   }

   if ( Subindex == 0 )
   {
      if (*pData == CYCLIC_SYNC_POSITION_MODE) {
          motor_postion_loop_init(axis_id);
          LocalAxes[axis_id].Objects.objModesOfOperation = CYCLIC_SYNC_POSITION_MODE;
      } else if (*pData == CYCLIC_SYNC_VELOCITY_MODE) {
          motor_speed_loop_init(axis_id);
          LocalAxes[axis_id].Objects.objModesOfOperation = CYCLIC_SYNC_VELOCITY_MODE;
      } else
          return ABORTIDX_PARAM_IS_INCOMPATIBLE;
   } else {
      return ABORTIDX_SUBINDEX_NOT_EXISTING;
   }
 return 0;
}
#endif


/** @} */
