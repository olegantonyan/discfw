################################################################################
#
# disc-radio-firmware
#
################################################################################

DISC_RADIO_FIRMWARE_VERSION = 20261124
DISC_RADIO_FIRMWARE_SITE = https://gitlab.com/kernel-firmware/linux-firmware/-/raw/$(DISC_RADIO_FIRMWARE_VERSION)/cypress
DISC_RADIO_FIRMWARE_SOURCE = cyfmac43430-sdio.bin
DISC_RADIO_FIRMWARE_EXTRA_DOWNLOADS = cyfmac43430-sdio.clm_blob
DISC_RADIO_FIRMWARE_LICENSE = Cypress firmware licence (linux-firmware LICENCE.cypress)
DISC_RADIO_FIRMWARE_REDISTRIBUTE = NO
DISC_RADIO_FIRMWARE_TARGET = $(TARGET_DIR)/lib/firmware/brcm

define DISC_RADIO_FIRMWARE_EXTRACT_CMDS
	cp $(DISC_RADIO_FIRMWARE_DL_DIR)/cyfmac43430-sdio.bin $(DISC_RADIO_FIRMWARE_DL_DIR)/cyfmac43430-sdio.clm_blob $(@D)/
endef

define DISC_RADIO_FIRMWARE_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 $(@D)/cyfmac43430-sdio.bin $(DISC_RADIO_FIRMWARE_TARGET)/brcmfmac43430-sdio.bin
	$(INSTALL) -D -m 0644 $(@D)/cyfmac43430-sdio.clm_blob $(DISC_RADIO_FIRMWARE_TARGET)/brcmfmac43430-sdio.clm_blob
endef

$(eval $(generic-package))
