/* cp-app: Entune 2.0 MFi authentication chip driver (/dev/i2c2 + GPIO2 bit30).
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Only the Entune 2.0 MFi path is used: OMAP5 GPIO2 bit 30 powers the
 * chip and /dev/i2c2 carries register transfers to 7-bit address 0x10.
 * /dev/i2c4 is never touched.  mfi_shutdown() always powers the chip off.
 */
#ifndef CP_APP_MFI_CHIP_H
#define CP_APP_MFI_CHIP_H

#ifdef __cplusplus
extern "C" {
#endif

/* Reference-compatible chip API used by iAP2 and AirPlay. */
int acp_open(void);
int acp_cert(const unsigned char **cert, unsigned *n);
int acp_sign(const unsigned char *challenge, unsigned clen,
             unsigned char *sig, unsigned *slen);
int acp_major(void);

/* Self-verification result of the last acp_sign(): 1 = fits cert,
 * 0 = does not fit, -1 = not checked. */
int mfi_last_fit(void);
/* Power the chip off and release the I2C/GPIO handles. */
void mfi_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
