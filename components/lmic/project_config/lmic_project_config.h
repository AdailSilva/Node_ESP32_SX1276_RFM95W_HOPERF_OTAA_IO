/*
 * lmic_project_config.h — region and radio of this LMiC build
 * (was ~/Arduino/libraries/MCCI_LoRaWAN_LMIC_library/project_config/).
 * Only one CFG_<region>.
 */
#define CFG_au915 1
// #define CFG_us915 1
// #define CFG_eu868 1
// #define CFG_as923 1
// #define CFG_kr920 1
// #define CFG_in866 1
#define CFG_sx1276_radio 1      /* RFM95W */

/* DIO0/DIO1 by GPIO interrupt (hal_esp32.c): precise RX windows even when
 * the LoRaWAN task sleeps between jobs. */
#define LMIC_USE_INTERRUPTS

/* Class C (continuous RX on the RX2 channel after the JOIN), switched on and
 * off at run time with LMIC_enableClassC() (page → Uplink → Classe LoRaWAN, or
 * the CLASSE command of the ADAILSILVA_V1 protocol). Class B is not used:
 * beacon and ping-slot code left out, as MCCI recommends with Class C. */
#define LMIC_ENABLE_class_c 1
#define DISABLE_PING
#define DISABLE_BEACONS
