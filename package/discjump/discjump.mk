################################################################################
#
# discjump
#
################################################################################

DISCJUMP_VERSION = 0.1
DISCJUMP_SITE = $(BR2_EXTERNAL_DISC_PATH)/src/discjump
DISCJUMP_SITE_METHOD = local
DISCJUMP_LICENSE = GPL-2.0

define DISCJUMP_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) CROSS_COMPILE=$(TARGET_CROSS)
endef

define DISCJUMP_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 $(@D)/discjump.ko $(TARGET_DIR)/usr/lib/discfw/kernel/discjump.ko
endef

$(eval $(generic-package))
