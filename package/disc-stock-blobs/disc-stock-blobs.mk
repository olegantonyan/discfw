################################################################################
#
# disc-stock-blobs
#
################################################################################

DISC_STOCK_BLOBS_VERSION = v257
DISC_STOCK_BLOBS_SITE = https://fiio-firmware.fiio.net/DISC
DISC_STOCK_BLOBS_SOURCE = SNOWSKY_DISC_update_20260909_$(DISC_STOCK_BLOBS_VERSION).zip
DISC_STOCK_BLOBS_LICENSE = GPL-2.0 (kernel), proprietary (radio nvram and patch)
DISC_STOCK_BLOBS_REDISTRIBUTE = NO
DISC_STOCK_BLOBS_DEPENDENCIES = host-libopenssl host-squashfs
DISC_STOCK_BLOBS_INSTALL_IMAGES = YES

DISC_STOCK_BLOBS_XIMAGE_SHA256 = 1a9484efcb64c391b23910306e867cb628af07e059d0d1ccc13e85269e030ed2
DISC_STOCK_BLOBS_ROOTFS_SHA256 = 111e4dd7ee3d7ff91ba7e61181690be7ffd22bd1bbd13ad513f5f015ffb302ae
DISC_STOCK_BLOBS_DEC = $(HOST_DIR)/bin/openssl enc -d -aes-256-cbc -pbkdf2 -k fo123
DISC_STOCK_BLOBS_FW = $(TARGET_DIR)/lib/firmware/brcm

define DISC_STOCK_BLOBS_EXTRACT_CMDS
	$(UNZIP) -d $(@D)/ota $(DISC_STOCK_BLOBS_DL_DIR)/$(DISC_STOCK_BLOBS_SOURCE)
endef

define DISC_STOCK_BLOBS_BUILD_CMDS
	cd $(@D)/ota/main_os/ota_v* && $(DISC_STOCK_BLOBS_DEC) -in ota_update.in.enc -out $(@D)/manifest.txt
	cd $(@D)/ota/main_os/ota_v* && for f in $$(ls rootfs.squashfs.[0-9]*.enc | sort -t. -k3,3n); do $(DISC_STOCK_BLOBS_DEC) -in $$f || exit 1; done > $(@D)/rootfs.squashfs
	cd $(@D)/ota/main_os/ota_v* && for f in $$(ls xImage.[0-9]*.enc | sort -t. -k2,2n); do $(DISC_STOCK_BLOBS_DEC) -in $$f || exit 1; done > $(@D)/xImage
	echo "$(DISC_STOCK_BLOBS_XIMAGE_SHA256)  $(@D)/xImage" | sha256sum -c -
	echo "$(DISC_STOCK_BLOBS_ROOTFS_SHA256)  $(@D)/rootfs.squashfs" | sha256sum -c -
	$(HOST_DIR)/bin/unsquashfs -n -f -d $(@D)/rootfs $(@D)/rootfs.squashfs lib/firmware/wifi_bcm/nvram_ap6212a.txt lib/firmware/bt_bcm/BCM4343A1_001.002.009.1026.1055.hcd
endef

# the board's Wi-Fi calibration and the Bluetooth patch, under the names brcmfmac and hci_bcm ask for
define DISC_STOCK_BLOBS_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 $(@D)/rootfs/lib/firmware/wifi_bcm/nvram_ap6212a.txt "$(DISC_STOCK_BLOBS_FW)/brcmfmac43430-sdio.fiio,snowsky-disc.txt"
	$(INSTALL) -D -m 0644 $(@D)/rootfs/lib/firmware/bt_bcm/BCM4343A1_001.002.009.1026.1055.hcd $(DISC_STOCK_BLOBS_FW)/BCM43430A1.hcd
endef

define DISC_STOCK_BLOBS_INSTALL_IMAGES_CMDS
	$(INSTALL) -D -m 0644 $(@D)/xImage $(BINARIES_DIR)/xImage-stock-v257
endef

$(eval $(generic-package))
