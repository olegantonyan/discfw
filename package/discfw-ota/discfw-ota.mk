################################################################################
#
# discfw-ota
#
################################################################################

DISCFW_OTA_VERSION = 0.1
DISCFW_OTA_SITE = $(BR2_EXTERNAL_DISC_PATH)/src/ota
DISCFW_OTA_SITE_METHOD = local
DISCFW_OTA_LICENSE = GPL-3.0+

define DISCFW_OTA_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/ota $(TARGET_DIR)/usr/libexec/discfw/ota
	$(INSTALL) -D -m 0755 $(@D)/S99ota $(TARGET_DIR)/etc/init.d/S99ota
	mkdir -p $(TARGET_DIR)/usr/share/discfw
	printf 'url=https://github.com/%s/releases\nraw=https://raw.githubusercontent.com/%s\n' '$(call qstrip,$(BR2_DISCFW_REPO))' '$(call qstrip,$(BR2_DISCFW_REPO))' > $(TARGET_DIR)/usr/share/discfw/ota.conf
endef

$(eval $(generic-package))
