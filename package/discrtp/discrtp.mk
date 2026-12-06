################################################################################
#
# discrtp
#
################################################################################

DISCRTP_VERSION = 0.1
DISCRTP_SITE = $(BR2_EXTERNAL_DISC_PATH)/src/discrtp
DISCRTP_SITE_METHOD = local
DISCRTP_LICENSE = GPL-3.0+
DISCRTP_DEPENDENCIES = alsa-lib avahi libdisc

define DISCRTP_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) $(TARGET_CONFIGURE_OPTS) -C $(@D) clean
	$(TARGET_MAKE_ENV) $(MAKE) $(TARGET_CONFIGURE_OPTS) -C $(@D)
endef

define DISCRTP_INSTALL_TARGET_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) $(TARGET_CONFIGURE_OPTS) -C $(@D) DESTDIR=$(TARGET_DIR) install
endef

$(eval $(generic-package))
